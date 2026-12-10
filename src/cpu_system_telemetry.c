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

static int add_u64(uint64_t a, uint64_t b, uint64_t *out) {
    if (UINT64_MAX - a < b) return -1;
    *out = a + b;
    return 0;
}

int cpu_system_context_init(cpu_system_context_t *context) {
    if (!context) return -1;
    memset(context, 0, sizeof(*context));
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

static int read_cpu_domain(const cpu_system_context_t *ctx, cpu_system_snapshot_t *s,
                           uint64_t stamp) {
    FILE *f = fopen(env_path("CPU_READER_PROC_STAT_PATH", "/proc/stat"), "r");
    char line[1024];
    size_t count = 0;
    int malformed = 0;
    uint64_t aggregate_total = 0, aggregate_idle = 0;
    int aggregate_seen = 0;
    if (!f) {
        metric_set(&s->cpu_metric, CPU_TELEMETRY_UNAVAILABLE, CPU_TELEMETRY_UNIT_PERCENT,
                   stamp, "/proc/stat", strerror(errno));
        return -1;
    }
    while (fgets(line, sizeof(line), f)) {
        char label[32], *end;\n        const char *p = line;
        uint64_t v[10] = {0}, total = 0, idle = 0, prev_total, prev_idle;
        unsigned int id;
        int n = 0, i;
        if (strncmp(line, "cpu ", 4) == 0) {
            char *q = line + 4, *qend;
            uint64_t av[8] = {0}, at = 0, ai = 0;
            int j;
            for (j = 0; j < 8; ++j) {
                while (*q == ' ' || *q == '\t') ++q;
                errno = 0; av[j] = strtoull(q, &qend, 10);
                if (errno || qend == q) break;
                q = qend;
            }
            if (j >= 4) {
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
        for (i = 0; i < 8 && i < n; ++i) {
            if (add_u64(total, v[i], &total) != 0) { malformed = 1; break; }
        }
        if (add_u64(v[3], n > 4 ? v[4] : 0, &idle) != 0) { malformed = 1; continue; }
        if (count >= CPU_TELEMETRY_MAX_CPUS) { malformed = 1; continue; }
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
            snprintf(freq_path, sizeof(freq_path), "/sys/devices/system/cpu/cpu%u/cpufreq/scaling_cur_freq", id);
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
        return -1;
    }
    if (aggregate_seen && ctx->aggregate_valid && aggregate_total >= ctx->aggregate_total &&
        aggregate_idle >= ctx->aggregate_idle && aggregate_total > ctx->aggregate_total) {
        uint64_t dt = aggregate_total - ctx->aggregate_total;
        uint64_t di = aggregate_idle - ctx->aggregate_idle;
        if (di <= dt) {
            s->cpu_metric.value = 100.0 * (double)(dt - di) / (double)dt;
            metric_set(&s->cpu_metric, malformed ? CPU_TELEMETRY_PARTIAL : CPU_TELEMETRY_OK,
                       CPU_TELEMETRY_UNIT_PERCENT, stamp, "/proc/stat", malformed ? "some CPU records were invalid" : "");
            s->cpu_metric.value = 100.0 * (double)(dt - di) / (double)dt;
        }
    } else {
        metric_set(&s->cpu_metric, CPU_TELEMETRY_BASELINE, CPU_TELEMETRY_UNIT_PERCENT, stamp,
                   "/proc/stat", "baseline aggregate sample");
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

static void read_psi_file(const char *path, cpu_telemetry_psi_t *out, uint64_t stamp) {
    FILE *f=fopen(path,"r"); char line[256], kind[16]; double a,b,c; unsigned long long total;
    if (!f) { metric_set(&out->metric, CPU_TELEMETRY_UNAVAILABLE, CPU_TELEMETRY_UNIT_MICROSECONDS, stamp, path, strerror(errno)); return; }
    while (fgets(line,sizeof(line),f)) {
        if (sscanf(line,"%15s avg10=%lf avg60=%lf avg300=%lf total=%llu",kind,&a,&b,&c,&total)==5 && !strcmp(kind,"some")) {
            if (isfinite(a)&&isfinite(b)&&isfinite(c)&&a>=0&&b>=0&&c>=0) {
                out->avg10=a; out->avg60=b; out->avg300=c; out->total_us=(uint64_t)total;
                metric_set(&out->metric,CPU_TELEMETRY_OK,CPU_TELEMETRY_UNIT_MICROSECONDS,stamp,path,""); fclose(f); return;
            }
        }
    }
    fclose(f); metric_set(&out->metric,CPU_TELEMETRY_ERROR,CPU_TELEMETRY_UNIT_MICROSECONDS,stamp,path,"PSI some line missing or malformed");
}

static int find_net_previous(const cpu_system_context_t *ctx,const char *name,uint64_t *rx,uint64_t *tx) {
    size_t i; for(i=0;i<ctx->network_count;i++) if(!strcmp(ctx->network[i].name,name)){*rx=ctx->network[i].rx;*tx=ctx->network[i].tx;return 0;} return -1;
}

static void read_network_domain(const cpu_system_context_t *ctx,const cpu_system_options_t *opt,cpu_system_snapshot_t *s,uint64_t stamp) {
    FILE *f=fopen(env_path("CPU_READER_NET_DEV_PATH","/proc/net/dev"),"r"); char line[512];
    if(!f){metric_set(&s->network_metric,CPU_TELEMETRY_UNAVAILABLE,CPU_TELEMETRY_UNIT_BYTES_PER_SECOND,stamp,"/proc/net/dev",strerror(errno));return;}
    (void)fgets(line,sizeof(line),f); (void)fgets(line,sizeof(line),f);
    while(fgets(line,sizeof(line),f)) {
        char *colon=strchr(line,':'), name[CPU_TELEMETRY_NAME_MAX]; unsigned long long rx,tx,discard[14];
        uint64_t prx,ptx; int n;
        if(!colon) continue; *colon='\0';
        if(sscanf(line," %63s",name)!=1 || (!opt->include_loopback && !strcmp(name,"lo"))) continue;
        n=sscanf(colon+1," %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
          &rx,&discard[0],&discard[1],&discard[2],&discard[3],&discard[4],&discard[5],&discard[6],
          &tx,&discard[7],&discard[8],&discard[9],&discard[10],&discard[11],&discard[12],&discard[13]);
        if(n!=16 || s->network_count>=CPU_TELEMETRY_MAX_INTERFACES) continue;
        cpu_telemetry_network_t *v=&s->network[s->network_count++];
        memset(v,0,sizeof(*v)); snprintf(v->name,sizeof(v->name),"%s",name); v->rx_bytes=rx; v->tx_bytes=tx;
        if(find_net_previous(ctx,name,&prx,&ptx)==0 && stamp>ctx->timestamp_ns && rx>=prx && tx>=ptx) {
            double sec=(double)(stamp-ctx->timestamp_ns)/1e9;
            v->rx_bytes_per_second=(double)(rx-prx)/sec; v->tx_bytes_per_second=(double)(tx-ptx)/sec;
            metric_set(&v->metric,CPU_TELEMETRY_OK,CPU_TELEMETRY_UNIT_BYTES_PER_SECOND,stamp,"/proc/net/dev","");
        } else metric_set(&v->metric,CPU_TELEMETRY_BASELINE,CPU_TELEMETRY_UNIT_BYTES_PER_SECOND,stamp,"/proc/net/dev","baseline, interface reset, or interface newly observed");
    }
    fclose(f);
    metric_set(&s->network_metric, s->network_count ? CPU_TELEMETRY_OK : CPU_TELEMETRY_UNAVAILABLE, CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp, "/proc/net/dev", s->network_count ? "" : "no network interfaces found");
}

static int find_block_previous(const cpu_system_context_t *ctx,const char *name,uint64_t *r,uint64_t *w) {
    size_t i; for(i=0;i<ctx->block_count;i++) if(!strcmp(ctx->blocks[i].name,name)){*r=ctx->blocks[i].read_bytes;*w=ctx->blocks[i].written_bytes;return 0;} return -1;
}

static void read_block_domain(const cpu_system_context_t *ctx,cpu_system_snapshot_t *s,uint64_t stamp) {
    FILE *f=fopen(env_path("CPU_READER_DISKSTATS_PATH","/proc/diskstats"),"r"); char line[512];
    if(!f){metric_set(&s->block_metric,CPU_TELEMETRY_UNAVAILABLE,CPU_TELEMETRY_UNIT_BYTES_PER_SECOND,stamp,"/proc/diskstats",strerror(errno));return;}
    while(fgets(line,sizeof(line),f)) {
        unsigned int major,minor; char name[CPU_TELEMETRY_NAME_MAX];
        unsigned long long reads, sectors_read, writes, sectors_written, rest[8];
        int n=sscanf(line,"%u %u %63s %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
          &major,&minor,name,&reads,&rest[0],&sectors_read,&rest[1],&writes,&rest[2],&sectors_written,
          &rest[3],&rest[4],&rest[5],&rest[6]);
        uint64_t rb,wb,pr,pw;
        (void)major;(void)minor;
        if(n<10 || s->block_count>=CPU_TELEMETRY_MAX_BLOCK_DEVICES) continue;
        if(sectors_read>UINT64_MAX/512ULL || sectors_written>UINT64_MAX/512ULL) continue;
        rb=(uint64_t)sectors_read*512ULL; wb=(uint64_t)sectors_written*512ULL;
        cpu_telemetry_block_t *v=&s->blocks[s->block_count++]; memset(v,0,sizeof(*v));
        snprintf(v->name,sizeof(v->name),"%s",name); v->read_bytes=rb; v->written_bytes=wb;
        if(find_block_previous(ctx,name,&pr,&pw)==0 && stamp>ctx->timestamp_ns && rb>=pr && wb>=pw) {
            double sec=(double)(stamp-ctx->timestamp_ns)/1e9;
            v->read_bytes_per_second=(double)(rb-pr)/sec; v->written_bytes_per_second=(double)(wb-pw)/sec;
            metric_set(&v->metric,CPU_TELEMETRY_OK,CPU_TELEMETRY_UNIT_BYTES_PER_SECOND,stamp,"/proc/diskstats","");
        } else metric_set(&v->metric,CPU_TELEMETRY_BASELINE,CPU_TELEMETRY_UNIT_BYTES_PER_SECOND,stamp,"/proc/diskstats","baseline, device reset, or device newly observed");
    }
    fclose(f);
    metric_set(&s->block_metric, s->block_count ? CPU_TELEMETRY_OK : CPU_TELEMETRY_UNAVAILABLE, CPU_TELEMETRY_UNIT_BYTES_PER_SECOND, stamp, "/proc/diskstats", s->block_count ? "" : "no block devices found");
}

static void save_context(cpu_system_context_t *ctx,const cpu_system_snapshot_t *s,uint64_t stamp,int include_loopback) {
    size_t i; FILE *f;
    ctx->timestamp_ns=stamp; ctx->include_loopback=include_loopback;
    f=fopen(env_path("CPU_READER_PROC_STAT_PATH","/proc/stat"),"r");
    if(f){char line[1024];ctx->cpu_count=0;while(fgets(line,sizeof(line),f)){unsigned int id;unsigned long long v[8]={0};char *p=line+3,*end;int j;
      if(strncmp(line,"cpu",3)||!isdigit((unsigned char)line[3]))continue;
      unsigned long parsed_id=strtoul(line+3,&end,10);if(parsed_id>UINT_MAX)continue;id=(unsigned int)parsed_id;p=end;
      for(j=0;j<8;j++){while(*p==' '||*p=='\t')p++;if(*p=='-'||*p=='+')break;errno=0;v[j]=strtoull(p,&end,10);if(errno||end==p)break;p=end;}
      if(j<4||ctx->cpu_count>=CPU_TELEMETRY_MAX_CPUS)continue;
      uint64_t total=0,idle=v[3]+(j>4?v[4]:0);for(j=0;j<8;j++){if(add_u64(total,v[j],&total)!=0)break;}
      if(j<8)continue;ctx->cpus[ctx->cpu_count].id=id;ctx->cpus[ctx->cpu_count].total=total;ctx->cpus[ctx->cpu_count].idle=idle;ctx->cpu_count++;
    }fclose(f);}
    ctx->network_count=0;
    f=fopen(env_path("CPU_READER_NET_DEV_PATH","/proc/net/dev"),"r");
    if(f){char line[512];fgets(line,sizeof(line),f);fgets(line,sizeof(line),f);while(fgets(line,sizeof(line),f)){char *colon=strchr(line,':'),name[64];unsigned long long rx,tx,d[14];if(!colon)continue;*colon='\0';if(sscanf(line," %63s",name)!=1||(!include_loopback&&!strcmp(name,"lo")))continue;if(sscanf(colon+1," %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",&rx,&d[0],&d[1],&d[2],&d[3],&d[4],&d[5],&d[6],&tx,&d[7],&d[8],&d[9],&d[10],&d[11],&d[12],&d[13])!=16||ctx->network_count>=CPU_TELEMETRY_MAX_INTERFACES)continue;snprintf(ctx->network[ctx->network_count].name,CPU_TELEMETRY_NAME_MAX,"%s",name);ctx->network[ctx->network_count].rx=rx;ctx->network[ctx->network_count].tx=tx;ctx->network_count++;}fclose(f);}
    ctx->block_count=0;
    f=fopen(env_path("CPU_READER_DISKSTATS_PATH","/proc/diskstats"),"r");
    if(f){char line[512];while(fgets(line,sizeof(line),f)){unsigned int ma,mi;char name[64];unsigned long long r,sr,w,sw,d[8];if(sscanf(line,"%u %u %63s %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",&ma,&mi,name,&r,&d[0],&sr,&d[1],&w,&d[2],&sw,&d[3],&d[4],&d[5],&d[6])<10||ctx->block_count>=CPU_TELEMETRY_MAX_BLOCK_DEVICES||sr>UINT64_MAX/512ULL||sw>UINT64_MAX/512ULL)continue;snprintf(ctx->blocks[ctx->block_count].name,CPU_TELEMETRY_NAME_MAX,"%s",name);ctx->blocks[ctx->block_count].read_bytes=sr*512ULL;ctx->blocks[ctx->block_count].written_bytes=sw*512ULL;ctx->block_count++;}fclose(f);}
    (void)s; (void)i;
}

int cpu_system_collect(cpu_system_context_t *context,const cpu_system_options_t *options,cpu_system_snapshot_t *snapshot) {
    cpu_system_options_t defaults;
    uint64_t stamp;
    if(!context||!snapshot)return -1;
    if(!options){cpu_system_options_init(&defaults);options=&defaults;}
    memset(snapshot,0,sizeof(*snapshot)); stamp=monotonic_ns();
    snapshot->abi_version=CPU_TELEMETRY_ABI_VERSION; snapshot->struct_size=sizeof(*snapshot); snapshot->timestamp_ns=stamp;
    (void)read_cpu_domain(context,snapshot,stamp);
    read_memory_domain(snapshot,stamp);
    {
        const char *thermal_root = env_path("CPU_READER_THERMAL_PATH", "/sys/class/thermal");
        const char *override = getenv("CPU_READER_CPU_TEMP_PATH");
        char path[512], type_path[512], type[128], value[64];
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
    save_context(context,stamp,options->include_loopback);
    {
        FILE *af = fopen(env_path("CPU_READER_PROC_STAT_PATH", "/proc/stat"), "r");
        if (af) {
            char al[1024];
            if (fgets(al, sizeof(al), af) && strncmp(al, "cpu ", 4) == 0) {
                char *q = al + 4, *qe;
                uint64_t v[8] = {0}, total = 0, idle = 0;
                int j;
                for (j = 0; j < 8; ++j) { while (*q == ' ' || *q == '\t') ++q; errno=0; v[j]=strtoull(q,&qe,10); if(errno||qe==q)break; q=qe; }
                if (j == 8) {
                    for (j=0;j<8;j++) if(add_u64(total,v[j],&total)!=0)break;
                    if(j==8 && add_u64(v[3],v[4],&idle)==0) {
                        context->aggregate_total=total; context->aggregate_idle=idle; context->aggregate_valid=1;
                    }
                }
            }
            fclose(af);
        }
    }
    return 0;
}
