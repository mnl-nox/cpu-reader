#define _POSIX_C_SOURCE 200809L
#include "cpu_system_telemetry.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint64_t monotonic_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void metric_set(cpu_telemetry_metric_t *m, cpu_telemetry_status_t status,
                       cpu_telemetry_unit_t unit, uint64_t stamp,
                       const char *source, const char *message) {
    memset(m, 0, sizeof(*m));
    m->status = status;
    m->unit = unit;
    m->timestamp_ns = stamp;
    m->error_code = status == CPU_TELEMETRY_UNAVAILABLE
                         ? CPU_TELEMETRY_ERROR_UNAVAILABLE
                         : (status == CPU_TELEMETRY_ERROR || status == CPU_TELEMETRY_PARTIAL)
                               ? CPU_TELEMETRY_ERROR_INVALID_DATA
                               : CPU_TELEMETRY_ERROR_NONE;
    if (source) snprintf(m->source, sizeof(m->source), "%s", source);
    if (message) snprintf(m->message, sizeof(m->message), "%s", message);
}

static const char *env_path(const char *name, const char *fallback) {
    const char *value = getenv(name);
    return value && value[0] ? value : fallback;
}

static int parse_u64(const char *s, uint64_t *out) {
    char *end;
    unsigned long long v;
    if (!s || !out || *s == '-' || *s == '+') return -1;
    errno = 0;
    v = strtoull(s, &end, 10);
    if (errno == ERANGE || end == s) return -1;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
    if (*end) return -1;
    *out = (uint64_t)v;
    return 0;
}

static int line_is_complete(FILE *file, const char *line) {
    int ch;
    if (strchr(line, '\n') != NULL || feof(file)) return 1;
    while ((ch = fgetc(file)) != '\n' && ch != EOF) { }
    return 0;
}

static int add_u64(uint64_t a, uint64_t b, uint64_t *out) {
    if (UINT64_MAX - a < b) return -1;
    *out = a + b;
    return 0;
}

int cpu_system_context_init(cpu_system_context_t *context) {
    if (!context) return -1;
    memset(context, 0, sizeof(*context));
    context->magic = CPU_TELEMETRY_CONTEXT_MAGIC;
    return 0;
}

void cpu_system_context_cleanup(cpu_system_context_t *context) {
    if (context) memset(context, 0, sizeof(*context));
}

void cpu_system_options_init(cpu_system_options_t *options) {
    if (options) options->include_loopback = 0;
}

static int cpu_find_previous(const cpu_system_context_t *ctx, unsigned int id,
                             uint64_t *total, uint64_t *idle) {
    size_t i;
    for (i = 0; i < ctx->cpu_count; ++i) {
        if (ctx->cpus[i].id == id) {
            *total = ctx->cpus[i].total;
            *idle = ctx->cpus[i].idle;
            return 0;
        }
    }
    return -1;
}

/* /proc/stat exposes cumulative USER_HZ counters; percentages are derived only
 * from same-identity deltas, with idle+iowait treated as idle time. */
static int read_cpu_domain(cpu_system_context_t *ctx, cpu_system_snapshot_t *s,
                           uint64_t stamp) {
    FILE *f = fopen(env_path("CPU_READER_PROC_STAT_PATH", "/proc/stat"), "r");
    char line[1024];
    size_t count = 0;
    int malformed = 0;
    uint64_t aggregate_total = 0, aggregate_idle = 0;
    int aggregate_seen = 0;
    unsigned int current_ids[CPU_TELEMETRY_MAX_CPUS];
    uint64_t current_totals[CPU_TELEMETRY_MAX_CPUS];
    uint64_t current_idles[CPU_TELEMETRY_MAX_CPUS];
    if (!f) {
        metric_set(&s->cpu_metric, CPU_TELEMETRY_UNAVAILABLE, CPU_TELEMETRY_UNIT_PERCENT,
                   stamp, "/proc/stat", strerror(errno));
        ctx->cpu_count = 0;
        ctx->aggregate_valid = 0;
        return -1;
    }
    while (fgets(line, sizeof(line), f)) {
        char label[32], *end;
        const char *p = line;
        uint64_t v[10] = {0}, total = 0, idle = 0, prev_total, prev_idle;
        unsigned int id;
        int n = 0;
        size_t i;
        if (!line_is_complete(f, line)) { malformed = 1; continue; }
        if (strncmp(line, "cpu ", 4) == 0) {
            const char *q = line + 4; char *qend;
            uint64_t av[8] = {0}, at = 0, ai = 0;
            int j;
            for (j = 0; j < 8; ++j) {
                while (*q == ' ' || *q == '\t') ++q;
                if (*q == '-' || *q == '+') break;
                errno = 0; av[j] = strtoull(q, &qend, 10);
                if (errno || qend == q || (*qend && !isspace((unsigned char)*qend))) break;
                q = qend;
            }
            if (j >= 8) {
                for (j = 0; j < 8; ++j) { if (add_u64(at, av[j], &at) != 0) break; }
                if (j == 8 && add_u64(av[3], av[4], &ai) == 0) {
                    aggregate_total = at; aggregate_idle = ai; aggregate_seen = 1;
                }
            }
            continue;
        }
        if (strncmp(line, "cpu", 3) != 0 || !isdigit((unsigned char)line[3])) continue;
        errno = 0;
        unsigned long parsed_id = strtoul(line + 3, &end, 10);
        if (parsed_id > UINT_MAX) { malformed = 1; continue; }
        id = (unsigned int)parsed_id;
        if (errno || end == line + 3 || (*end != ' ' && *end != '\t')) { malformed = 1; continue; }
        while (*end == ' ' || *end == '\t') ++end;
        p = end;
        while (*p && n < 10) {
            char *next;
            while (*p && isspace((unsigned char)*p)) ++p;
            if (!*p) break;
            unsigned long long value;
            errno = 0;
            if (*p == '-' || *p == '+') { malformed = 1; break; }
            value = strtoull(p, &next, 10);
            if (errno || next == p || (*next && !isspace((unsigned char)*next))) { malformed = 1; break; }
            v[n++] = (uint64_t)value;
            p = next;
            while (*p == ' ' || *p == '\t') ++p;
        }
        if (n < 4) { malformed = 1; continue; }
        for (i = 0; i < 8 && i < (size_t)n; ++i) {
            if (add_u64(total, v[i], &total) != 0) { malformed = 1; break; }
        }
        if (i < (size_t)n && i < 8) continue;
        for (i = 0; i < count; ++i) {
            if (current_ids[i] == id) { malformed = 1; break; }
        }
        if (i < count) continue;
        if (add_u64(v[3], n > 4 ? v[4] : 0, &idle) != 0) { malformed = 1; continue; }
        if (count >= CPU_TELEMETRY_MAX_CPUS) { malformed = 1; continue; }
        current_ids[count] = id;
        current_totals[count] = total;
        current_idles[count] = idle;
        snprintf(label, sizeof(label), "cpu%u", id);
        s->cpus[count].id = id;
        s->cpus[count].usage.unit = CPU_TELEMETRY_UNIT_PERCENT;
        s->cpus[count].usage.timestamp_ns = stamp;
        snprintf(s->cpus[count].usage.source, sizeof(s->cpus[count].usage.source), "/proc/stat:%s", label);
        if (cpu_find_previous(ctx, id, &prev_total, &prev_idle) == 0 &&
            total >= prev_total && idle >= prev_idle && total > prev_total) {
            uint64_t dt = total - prev_total, di = idle - prev_idle;
            if (di <= dt) {
                s->cpus[count].usage.status = CPU_TELEMETRY_OK;
                s->cpus[count].usage.value = 100.0 * (double)(dt - di) / (double)dt;
            } else {
                s->cpus[count].usage.status = CPU_TELEMETRY_ERROR;
                snprintf(s->cpus[count].usage.message, sizeof(s->cpus[count].usage.message), "idle delta exceeds total delta");
            }
        } else {
            s->cpus[count].usage.status = CPU_TELEMETRY_BASELINE;
            snprintf(s->cpus[count].usage.message, sizeof(s->cpus[count].usage.message), "baseline sample");
        }
        {
            char freq_path[256], freq_text[64];
            FILE *ff;
            uint64_t khz;
            snprintf(freq_path, sizeof(freq_path), "%s/cpu%u/cpufreq/scaling_cur_freq",
                     env_path("CPU_READER_CPUFREQ_ROOT_PATH", "/sys/devices/system/cpu"), id);
            ff = fopen(freq_path, "r");
            if (ff && fgets(freq_text, sizeof(freq_text), ff) && parse_u64(freq_text, &khz) == 0 && khz > 0) {
                metric_set(&s->cpus[count].frequency, CPU_TELEMETRY_OK, CPU_TELEMETRY_UNIT_MHZ, stamp, freq_path, "");
                s->cpus[count].frequency.value = (double)khz / 1000.0;
            } else {
                metric_set(&s->cpus[count].frequency, CPU_TELEMETRY_UNAVAILABLE, CPU_TELEMETRY_UNIT_MHZ, stamp, freq_path, "per-CPU cpufreq source unavailable");
            }
            if (ff) fclose(ff);
        }
        ++count;
    }
    fclose(f);
    s->cpu_count = count;
    if (count == 0) {
        metric_set(&s->cpu_metric, CPU_TELEMETRY_ERROR, CPU_TELEMETRY_UNIT_PERCENT,
                   stamp, "/proc/stat", "no valid per-CPU counters");
        ctx->cpu_count = 0;
        ctx->aggregate_valid = 0;
        return -1;
    }
    if (aggregate_seen && ctx->aggregate_valid &&
        aggregate_total >= ctx->aggregate_total &&
        aggregate_idle >= ctx->aggregate_idle &&
        aggregate_total > ctx->aggregate_total) {
        uint64_t dt = aggregate_total - ctx->aggregate_total;
        uint64_t di = aggregate_idle - ctx->aggregate_idle;
        if (di <= dt) {
            metric_set(&s->cpu_metric,
                       malformed ? CPU_TELEMETRY_PARTIAL : CPU_TELEMETRY_OK,
                       CPU_TELEMETRY_UNIT_PERCENT, stamp, "/proc/stat",
                       malformed ? "some CPU records were invalid" : "");
            s->cpu_metric.value = 100.0 * (double)(dt - di) / (double)dt;
        } else {
            metric_set(&s->cpu_metric, CPU_TELEMETRY_ERROR,
                       CPU_TELEMETRY_UNIT_PERCENT, stamp, "/proc/stat",
                       "aggregate idle delta exceeds total delta");
        }
    } else {
        metric_set(&s->cpu_metric, CPU_TELEMETRY_BASELINE,
                   CPU_TELEMETRY_UNIT_PERCENT, stamp, "/proc/stat",
                   "baseline, regressed, or unchanged aggregate counters");
    }
    ctx->cpu_count = count;
    {
        size_t k;
        for (k = 0; k < count; ++k) {
            ctx->cpus[k].id = current_ids[k];
            ctx->cpus[k].total = current_totals[k];
            ctx->cpus[k].idle = current_idles[k];
        }
    }
    if (aggregate_seen) {
        ctx->aggregate_total = aggregate_total;
        ctx->aggregate_idle = aggregate_idle;
        ctx->aggregate_valid = 1;
    } else {
        ctx->aggregate_valid = 0;
    }
    return 0;
}

static void read_memory_domain(cpu_system_snapshot_t *s, uint64_t stamp) {
    FILE *f = fopen(env_path("CPU_READER_MEMINFO_PATH", "/proc/meminfo"), "r");
    char line[256], key[64], unit[16];
    uint64_t total=0, available=0, freev=0, swap_total=0, swap_free=0;
    int have_total=0, have_available=0, have_free=0, have_st=0, have_sf=0, bad=0;
    if (!f) {
        metric_set(&s->memory.metric, CPU_TELEMETRY_UNAVAILABLE, CPU_TELEMETRY_UNIT_BYTES, stamp, "/proc/meminfo", strerror(errno));
        metric_set(&s->swap.metric, CPU_TELEMETRY_UNAVAILABLE, CPU_TELEMETRY_UNIT_BYTES, stamp, "/proc/meminfo", strerror(errno));
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        unsigned long long value;
        if (!line_is_complete(f, line)) { bad = 1; continue; }
        unit[0] = '\0';
        if (sscanf(line, "%63[^:]: %llu %15s", key, &value, unit) < 2) continue;
        if (unit[0] && strcmp(unit, "kB") != 0) continue;
        if (value > UINT64_MAX / 1024ULL) { bad=1; continue; }
        if (!strcmp(key,"MemTotal")) { total=value*1024ULL; have_total=1; }
        else if (!strcmp(key,"MemAvailable")) { available=value*1024ULL; have_available=1; }
        else if (!strcmp(key,"MemFree")) { freev=value*1024ULL; have_free=1; }
        else if (!strcmp(key,"SwapTotal")) { swap_total=value*1024ULL; have_st=1; }
        else if (!strcmp(key,"SwapFree")) { swap_free=value*1024ULL; have_sf=1; }
    }
    fclose(f);
    if (have_total && total > 0 && ((have_available && available <= total) || (!have_available && have_free && freev <= total))) {
        s->memory.total_bytes=total;
        s->memory.available_bytes=have_available ? available : freev;
        s->memory.used_bytes=total-s->memory.available_bytes;
        s->memory.used_percent=100.0*(double)s->memory.used_bytes/(double)total;
        metric_set(&s->memory.metric, have_available ? CPU_TELEMETRY_OK : CPU_TELEMETRY_PARTIAL,
                   CPU_TELEMETRY_UNIT_BYTES, stamp, "/proc/meminfo",
                   have_available ? "" : "MemAvailable missing; MemFree fallback used");
    } else metric_set(&s->memory.metric, CPU_TELEMETRY_ERROR, CPU_TELEMETRY_UNIT_BYTES, stamp, "/proc/meminfo", bad ? "invalid or overflowing memory value" : "required memory fields missing or inconsistent");
    if (have_st && have_sf && swap_free <= swap_total) {
        s->swap.total_bytes=swap_total; s->swap.free_bytes=swap_free;
        s->swap.used_bytes=swap_total-swap_free;
        s->swap.used_percent=swap_total ? 100.0*(double)s->swap.used_bytes/(double)swap_total : 0.0;
        metric_set(&s->swap.metric, CPU_TELEMETRY_OK, CPU_TELEMETRY_UNIT_BYTES, stamp, "/proc/meminfo", "");
    } else metric_set(&s->swap.metric, CPU_TELEMETRY_UNAVAILABLE, CPU_TELEMETRY_UNIT_BYTES, stamp, "/proc/meminfo", "swap fields unavailable or inconsistent");
}

static int parse_nonnegative_double(const char *text, double *value) {
    char *end;
    double parsed;
    if (!text || !value || *text == '-') return -1;
    errno = 0;
    parsed = strtod(text, &end);
    if (errno == ERANGE || end == text || *end != '\0' ||
        !isfinite(parsed) || parsed < 0.0) return -1;
    *value = parsed;
    return 0;
}

static void read_load_domain(cpu_system_snapshot_t *s, uint64_t stamp) {
    const char *path = env_path("CPU_READER_LOADAVG_PATH", "/proc/loadavg");
    FILE *f = fopen(path, "r");
    char line[256], a_text[32], b_text[32], c_text[32], task_text[48], pid_text[32];
    char *slash;
    uint64_t runnable, total, last_pid;
    if (!f) {
        metric_set(&s->load.metric, CPU_TELEMETRY_UNAVAILABLE,
                   CPU_TELEMETRY_UNIT_NONE, stamp, path, strerror(errno));
        return;
    }
    if (!fgets(line, sizeof(line), f) || !line_is_complete(f, line) ||
        sscanf(line, "%31s %31s %31s %47s %31s",
               a_text, b_text, c_text, task_text, pid_text) != 5) {
        fclose(f);
        metric_set(&s->load.metric, CPU_TELEMETRY_ERROR,
                   CPU_TELEMETRY_UNIT_NONE, stamp, path, "loadavg data malformed");
        return;
    }
    fclose(f);
    slash = strchr(task_text, '/');
    if (!slash) {
        metric_set(&s->load.metric, CPU_TELEMETRY_ERROR,
                   CPU_TELEMETRY_UNIT_NONE, stamp, path, "loadavg task count malformed");
        return;
    }
    *slash = '\0';
    if (parse_nonnegative_double(a_text, &s->load.average_1m) != 0 ||
        parse_nonnegative_double(b_text, &s->load.average_5m) != 0 ||
        parse_nonnegative_double(c_text, &s->load.average_15m) != 0 ||
        parse_u64(task_text, &runnable) != 0 ||
        parse_u64(slash + 1, &total) != 0 ||
        parse_u64(pid_text, &last_pid) != 0 ||
        runnable > UINT_MAX || total > UINT_MAX || runnable > total) {
        metric_set(&s->load.metric, CPU_TELEMETRY_ERROR,
                   CPU_TELEMETRY_UNIT_NONE, stamp, path, "loadavg values invalid or inconsistent");
        return;
    }
    s->load.runnable_tasks = (unsigned int)runnable;
    s->load.total_tasks = (unsigned int)total;
    s->load.last_pid = last_pid;
    metric_set(&s->load.metric, CPU_TELEMETRY_OK,
               CPU_TELEMETRY_UNIT_NONE, stamp, path, "");
}

static void read_psi_file(const char *path, cpu_telemetry_psi_t *out,
                           uint64_t stamp) {
    FILE *f = fopen(path, "r");
    char line[256], kind[16], a_text[40], b_text[40], c_text[40], total_text[40];
    uint64_t total;
    if (!f) {
        metric_set(&out->metric, CPU_TELEMETRY_UNAVAILABLE,
                   CPU_TELEMETRY_UNIT_MICROSECONDS, stamp, path, strerror(errno));
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        if (!line_is_complete(f, line)) continue;
        if (sscanf(line, "%15s %39s %39s %39s %39s",
                   kind, a_text, b_text, c_text, total_text) == 5 &&
            strcmp(kind, "some") == 0 &&
            strncmp(a_text, "avg10=", 6) == 0 &&
            strncmp(b_text, "avg60=", 6) == 0 &&
            strncmp(c_text, "avg300=", 7) == 0 &&
            strncmp(total_text, "total=", 6) == 0 &&
            parse_nonnegative_double(a_text + 6, &out->avg10) == 0 &&
            parse_nonnegative_double(b_text + 6, &out->avg60) == 0 &&
            parse_nonnegative_double(c_text + 7, &out->avg300) == 0 &&
            parse_u64(total_text + 6, &total) == 0) {
            out->total_us = total;
            metric_set(&out->metric, CPU_TELEMETRY_OK,
                       CPU_TELEMETRY_UNIT_MICROSECONDS, stamp, path, "");
            fclose(f);
            return;
        }
    }
    fclose(f);
    metric_set(&out->metric, CPU_TELEMETRY_ERROR,
               CPU_TELEMETRY_UNIT_MICROSECONDS, stamp, path,
               "PSI some line missing or malformed");
}

static int find_net_previous(const cpu_system_context_t *ctx,const char *name,uint64_t *rx,uint64_t *tx) {
    size_t i; for(i=0;i<ctx->network_count;i++) if(!strcmp(ctx->network[i].name,name)){*rx=ctx->network[i].rx;*tx=ctx->network[i].tx;return 0;} return -1;
}

/* /proc/net/dev counters are bytes; rates require two samples of one interface. */
static void read_network_domain(const cpu_system_context_t *ctx,
                                const cpu_system_options_t *opt,
                                cpu_system_snapshot_t *s, uint64_t stamp) {
    FILE *f = fopen(env_path("CPU_READER_NET_DEV_PATH", "/proc/net/dev"), "r");
    char line[512];
    int malformed = 0;
    if (!f) {
        metric_set(&s->network_metric, CPU_TELEMETRY_UNAVAILABLE,
                   CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp, "/proc/net/dev",
                   strerror(errno));
        return;
    }
    if (!fgets(line, sizeof(line), f) || !fgets(line, sizeof(line), f)) {
        fclose(f);
        metric_set(&s->network_metric, CPU_TELEMETRY_ERROR,
                   CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp, "/proc/net/dev",
                   "network statistics header is truncated");
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        char *colon = strchr(line, ':');
        if (!line_is_complete(f, line)) { malformed = 1; continue; }
        char name[CPU_TELEMETRY_NAME_MAX], *save = NULL; const char *token;
        uint64_t counters[16];
        size_t n = 0;
        uint64_t previous_rx, previous_tx;
        cpu_telemetry_network_t *v;
        if (!colon) { malformed = 1; continue; }
        *colon = '\0';
        if (sscanf(line, " %63s", name) != 1) { malformed = 1; continue; }
        if (!opt->include_loopback && strcmp(name, "lo") == 0) continue;
        token = strtok_r(colon + 1, " \t\r\n", &save);
        while (token && n < 16) {
            if (parse_u64(token, &counters[n]) != 0) break;
            ++n;
            token = strtok_r(NULL, " \t\r\n", &save);
        }
        if (n != 16 || token != NULL) { malformed = 1; continue; }
        if (s->network_count >= CPU_TELEMETRY_MAX_INTERFACES) { malformed = 1; continue; }
        v = &s->network[s->network_count++];
        memset(v, 0, sizeof(*v));
        snprintf(v->name, sizeof(v->name), "%s", name);
        v->rx_bytes = counters[0];
        v->tx_bytes = counters[8];
        if (find_net_previous(ctx, name, &previous_rx, &previous_tx) == 0 &&
            stamp > ctx->timestamp_ns && v->rx_bytes >= previous_rx &&
            v->tx_bytes >= previous_tx) {
            double seconds = (double)(stamp - ctx->timestamp_ns) / 1e9;
            v->rx_bytes_per_second = (double)(v->rx_bytes - previous_rx) / seconds;
            v->tx_bytes_per_second = (double)(v->tx_bytes - previous_tx) / seconds;
            metric_set(&v->metric, CPU_TELEMETRY_OK,
                       CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp,
                       "/proc/net/dev", "");
        } else {
            metric_set(&v->metric, CPU_TELEMETRY_BASELINE,
                       CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp,
                       "/proc/net/dev", "baseline, interface reset, or new interface");
        }
    }
    fclose(f);
    metric_set(&s->network_metric,
               s->network_count == 0 ? CPU_TELEMETRY_UNAVAILABLE :
               malformed ? CPU_TELEMETRY_PARTIAL : CPU_TELEMETRY_OK,
               CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp, "/proc/net/dev",
               malformed ? "some interface records were invalid or exceeded limits" :
               s->network_count ? "" : "no network interfaces found");
}

static int find_block_previous(const cpu_system_context_t *ctx,const char *name,uint64_t *r,uint64_t *w) {
    size_t i; for(i=0;i<ctx->block_count;i++) if(!strcmp(ctx->blocks[i].name,name)){*r=ctx->blocks[i].read_bytes;*w=ctx->blocks[i].written_bytes;return 0;} return -1;
}

/* Linux diskstats sector counters use 512-byte sectors, independent of device\n * logical block size; stacked devices may overlap and must not be summed blindly. */
static void read_block_domain(const cpu_system_context_t *ctx,
                               cpu_system_snapshot_t *s, uint64_t stamp) {
    FILE *f = fopen(env_path("CPU_READER_DISKSTATS_PATH", "/proc/diskstats"), "r");
    char line[512];
    int malformed = 0;
    if (!f) {
        metric_set(&s->block_metric, CPU_TELEMETRY_UNAVAILABLE,
                   CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp, "/proc/diskstats",
                   strerror(errno));
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        unsigned int major, minor;
        if (!line_is_complete(f, line)) { malformed = 1; continue; }
        char name[CPU_TELEMETRY_NAME_MAX], *save = NULL, *cursor; const char *token;
        uint64_t values[16];
        size_t n = 0;
        int consumed = 0;
        uint64_t read_bytes, written_bytes, previous_read, previous_written;
        cpu_telemetry_block_t *v;
        if (sscanf(line, "%u %u %63s %n", &major, &minor, name, &consumed) != 3 ||
            consumed <= 0) { malformed = 1; continue; }
        (void)major; (void)minor;
        cursor = line + consumed;
        token = strtok_r(cursor, " \t\r\n", &save);
        while (token && n < 16) {
            if (parse_u64(token, &values[n]) != 0) break;
            ++n;
            token = strtok_r(NULL, " \t\r\n", &save);
        }
        if (n < 7 || token != NULL) { malformed = 1; continue; }
        if (values[2] > UINT64_MAX / 512ULL ||
            values[6] > UINT64_MAX / 512ULL) { malformed = 1; continue; }
        if (s->block_count >= CPU_TELEMETRY_MAX_BLOCK_DEVICES) { malformed = 1; continue; }
        read_bytes = values[2] * 512ULL;
        written_bytes = values[6] * 512ULL;
        v = &s->blocks[s->block_count++];
        memset(v, 0, sizeof(*v));
        snprintf(v->name, sizeof(v->name), "%s", name);
        v->read_bytes = read_bytes;
        v->written_bytes = written_bytes;
        if (find_block_previous(ctx, name, &previous_read, &previous_written) == 0 &&
            stamp > ctx->timestamp_ns && read_bytes >= previous_read &&
            written_bytes >= previous_written) {
            double seconds = (double)(stamp - ctx->timestamp_ns) / 1e9;
            v->read_bytes_per_second = (double)(read_bytes - previous_read) / seconds;
            v->written_bytes_per_second = (double)(written_bytes - previous_written) / seconds;
            metric_set(&v->metric, CPU_TELEMETRY_OK,
                       CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp,
                       "/proc/diskstats", "");
        } else {
            metric_set(&v->metric, CPU_TELEMETRY_BASELINE,
                       CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp,
                       "/proc/diskstats", "baseline, device reset, or new device");
        }
    }
    fclose(f);
    metric_set(&s->block_metric,
               s->block_count == 0 ? CPU_TELEMETRY_UNAVAILABLE :
               malformed ? CPU_TELEMETRY_PARTIAL : CPU_TELEMETRY_OK,
               CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp, "/proc/diskstats",
               malformed ? "some device records were invalid or exceeded limits" :
               s->block_count ? "" : "no block devices found");
}

static void save_rate_context(cpu_system_context_t *ctx,
                               const cpu_system_snapshot_t *snapshot,
                               uint64_t stamp, int include_loopback) {
    size_t i;
    ctx->timestamp_ns = stamp;
    ctx->include_loopback = include_loopback;
    ctx->network_count = snapshot->network_count;
    for (i = 0; i < snapshot->network_count; ++i) {
        snprintf(ctx->network[i].name, sizeof(ctx->network[i].name), "%s",
                 snapshot->network[i].name);
        ctx->network[i].rx = snapshot->network[i].rx_bytes;
        ctx->network[i].tx = snapshot->network[i].tx_bytes;
    }
    ctx->block_count = snapshot->block_count;
    for (i = 0; i < snapshot->block_count; ++i) {
        snprintf(ctx->blocks[i].name, sizeof(ctx->blocks[i].name), "%s",
                 snapshot->blocks[i].name);
        ctx->blocks[i].read_bytes = snapshot->blocks[i].read_bytes;
        ctx->blocks[i].written_bytes = snapshot->blocks[i].written_bytes;
    }
}

int cpu_system_collect(cpu_system_context_t *context,const cpu_system_options_t *options,cpu_system_snapshot_t *snapshot) {
    cpu_system_options_t defaults;
    uint64_t stamp;
    if (!context || !snapshot || context->magic != CPU_TELEMETRY_CONTEXT_MAGIC ||
        context->cpu_count > CPU_TELEMETRY_MAX_CPUS ||
        context->network_count > CPU_TELEMETRY_MAX_INTERFACES ||
        context->block_count > CPU_TELEMETRY_MAX_BLOCK_DEVICES) return -1;
    if (!options) { cpu_system_options_init(&defaults); options = &defaults; }
    if (options->include_loopback != 0 && options->include_loopback != 1) return -1;
    memset(snapshot,0,sizeof(*snapshot)); stamp=monotonic_ns();
    snapshot->abi_version=CPU_TELEMETRY_ABI_VERSION; snapshot->struct_size=sizeof(*snapshot); snapshot->timestamp_ns=stamp;
    (void)read_cpu_domain(context,snapshot,stamp);
    read_memory_domain(snapshot,stamp);
    read_load_domain(snapshot,stamp);
    {
        const char *thermal_root = env_path("CPU_READER_THERMAL_PATH", "/sys/class/thermal");
        const char *override = getenv("CPU_READER_CPU_TEMP_PATH");
        char path[512], value[64];
        FILE *tf = NULL, *vf = NULL;
        int found = 0;
        if (override && *override) {
            snprintf(path, sizeof(path), "%s", override);
            vf = fopen(path, "r");
            if (vf && fgets(value, sizeof(value), vf)) {
                uint64_t milli;
                if (parse_u64(value, &milli) == 0 && milli <= 200000ULL) {
                    metric_set(&snapshot->temperature, CPU_TELEMETRY_OK, CPU_TELEMETRY_UNIT_CELSIUS, stamp, path, "explicit override");
                    snapshot->temperature.value = (double)milli / 1000.0; found = 1;
                }
            }
            if (vf) fclose(vf);
        } else {
            char type_path[512], type[128];
            unsigned int zone;
            for (zone = 0; zone < 256 && !found; ++zone) {
                snprintf(type_path, sizeof(type_path), "%s/thermal_zone%u/type", thermal_root, zone);
                tf = fopen(type_path, "r");
                if (!tf) continue;
                if (!fgets(type, sizeof(type), tf)) { fclose(tf); continue; }
                fclose(tf);
                if (!strstr(type, "cpu") && !strstr(type, "CPU") && !strstr(type, "x86_pkg")) continue;
                snprintf(path, sizeof(path), "%s/thermal_zone%u/temp", thermal_root, zone);
                vf = fopen(path, "r");
                if (vf && fgets(value, sizeof(value), vf)) {
                    uint64_t milli;
                    if (parse_u64(value, &milli) == 0 && milli <= 200000ULL) {
                        metric_set(&snapshot->temperature, CPU_TELEMETRY_OK, CPU_TELEMETRY_UNIT_CELSIUS, stamp, path, type);
                        snapshot->temperature.value = (double)milli / 1000.0; found = 1;
                    }
                }
                if (vf) fclose(vf);
            }
        }
        if (!found) metric_set(&snapshot->temperature, CPU_TELEMETRY_UNAVAILABLE, CPU_TELEMETRY_UNIT_CELSIUS, stamp,
                               thermal_root, "no supported CPU thermal zone exposed");
    }
    read_psi_file(env_path("CPU_READER_PSI_CPU_PATH","/proc/pressure/cpu"),&snapshot->psi_cpu,stamp);
    read_psi_file(env_path("CPU_READER_PSI_MEMORY_PATH","/proc/pressure/memory"),&snapshot->psi_memory,stamp);
    read_psi_file(env_path("CPU_READER_PSI_IO_PATH","/proc/pressure/io"),&snapshot->psi_io,stamp);
    read_network_domain(context,options,snapshot,stamp);
    read_block_domain(context,snapshot,stamp);
    save_rate_context(context,snapshot,stamp,options->include_loopback);
    return 0;
}