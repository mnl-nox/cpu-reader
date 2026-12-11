#define _GNU_SOURCE
#include "cpu_process.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pwd.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef struct {
    pid_t pid;
    uint64_t starttime;
    uint64_t cpu_ticks;
    uint64_t seen_generation;
    int used;
} process_sample_t;

struct cpu_process_context {
    char proc_root[PATH_MAX];
    long page_size;
    long clock_ticks;
    long online_cpus;
    uint64_t memory_total_bytes;
    uint64_t previous_total_ticks;
    int previous_total_valid;
    uint64_t generation;
    process_sample_t *samples;
    size_t sample_capacity;
};

static uint64_t monotonic_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void set_error(cpu_process_error_t *error, int code, const char *message) {
    if (!error) return;
    error->code = code;
    snprintf(error->message, sizeof(error->message), "%s", message ? message : "");
}

static void set_errno_error(cpu_process_error_t *error, const char *operation) {
    char message[160];
    int code = errno ? errno : EIO;
    snprintf(message, sizeof(message), "%s: %s", operation, strerror(code));
    set_error(error, code, message);
}

static int parse_u64(const char *text, uint64_t *out) {
    char *end;
    unsigned long long value;
    if (!text || !out || *text == '-' || *text == '+') return -1;
    errno = 0;
    value = strtoull(text, &end, 10);
    if (errno == ERANGE || end == text) return -1;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
    if (*end) return -1;
    *out = (uint64_t)value;
    return 0;
}

static int parse_long_value(const char *text, long *out) {
    char *end;
    long value;
    if (!text || !out) return -1;
    errno = 0;
    value = strtol(text, &end, 10);
    if (errno == ERANGE || end == text) return -1;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
    if (*end) return -1;
    *out = value;
    return 0;
}

static int add_u64(uint64_t a, uint64_t b, uint64_t *out) {
    if (UINT64_MAX - a < b) return -1;
    *out = a + b;
    return 0;
}

static int build_path(char *out, size_t size, const char *root,
                      const char *relative) {
    int n = snprintf(out, size, "%s/%s", root, relative);
    return n < 0 || (size_t)n >= size ? -1 : 0;
}

static void sanitize_text(char *text) {
    size_t i;
    for (i = 0; text[i] != '\0'; ++i) {
        unsigned char ch = (unsigned char)text[i];
        if (ch < 32 || ch == 127) text[i] = ' ';
    }
}

static int read_stat_relative(const char *root, const char *relative,
                               char *line, size_t line_size) {
    char path[PATH_MAX];
    FILE *file;
    if (snprintf(path, sizeof(path), "%s/%s/stat", root, relative) >=
        (int)sizeof(path)) return -1;
    file = fopen(path, "r");
    if (!file) return -1;
    if (!fgets(line, (int)line_size, file)) {
        fclose(file);
        return -1;
    }
    if (!strchr(line, '\n') && !feof(file)) {
        int ch;
        while ((ch = fgetc(file)) != '\n' && ch != EOF) { }
        fclose(file);
        errno = EOVERFLOW;
        return -1;
    }
    fclose(file);
    return 0;
}

static int read_stat_line(const char *root, pid_t pid, char *line,
                          size_t line_size) {
    char relative[32];
    snprintf(relative, sizeof(relative), "%ld", (long)pid);
    return read_stat_relative(root, relative, line, line_size);
}

static int parse_stat(pid_t expected_pid, const char *line,
                      cpu_process_entry_t *entry) {
    const char *left = strchr(line, '(');
    const char *right = strrchr(line, ')');
    char *save = NULL;
    const char *token;
    long parsed_pid;
    int field = 3;
    uint64_t utime = 0, stime = 0, rss_pages = 0;
    long value;

    if (!left || !right || right <= left || right[1] != ' ') return -1;
    {
        char pid_text[32];
        size_t length = (size_t)(left - line);
        if (length == 0 || length >= sizeof(pid_text)) return -1;
        memcpy(pid_text, line, length);
        pid_text[length] = '\0';
        if (parse_long_value(pid_text, &parsed_pid) != 0 ||
            parsed_pid != (long)expected_pid) return -1;
    }

    memset(entry, 0, sizeof(*entry));
    entry->pid = expected_pid;
    entry->tgid = expected_pid;
    entry->uid = (uid_t)-1;
    entry->state = '?';
    {
        size_t name_length = (size_t)(right - left - 1);
        if (name_length >= sizeof(entry->name)) name_length = sizeof(entry->name) - 1;
        memcpy(entry->name, left + 1, name_length);
        entry->name[name_length] = '\0';
        sanitize_text(entry->name);
    }

    token = strtok_r((char *)right + 2, " \t\r\n", &save);
    while (token) {
        switch (field) {
        case 3:
            if (token[0] == '\0') return -1;
            entry->state = token[0];
            break;
        case 4:
            if (parse_long_value(token, &value) != 0 || value < 0 || value > INT_MAX) return -1;
            entry->ppid = (pid_t)value;
            break;
        case 14:
            if (parse_u64(token, &utime) != 0) return -1;
            break;
        case 15:
            if (parse_u64(token, &stime) != 0) return -1;
            break;
        case 19:
            if (parse_long_value(token, &value) != 0 || value < -20 || value > 19) return -1;
            entry->nice_value = (int)value;
            break;
        case 20:
            if (parse_long_value(token, &value) != 0 || value < 0 || value > UINT_MAX) return -1;
            entry->thread_count = (unsigned int)value;
            break;
        case 22:
            if (parse_u64(token, &entry->starttime_ticks) != 0) return -1;
            break;
        case 23:
            if (parse_u64(token, &entry->virtual_bytes) != 0) return -1;
            break;
        case 24:
            if (parse_long_value(token, &value) != 0 || value < 0) return -1;
            rss_pages = (uint64_t)value;
            break;
        default:
            break;
        }
        ++field;
        token = strtok_r(NULL, " \t\r\n", &save);
    }
    if (field < 25 || add_u64(utime, stime, &entry->cpu_time_ticks) != 0) return -1;
    entry->rss_bytes = rss_pages;
    entry->cpu_status = CPU_PROCESS_METRIC_BASELINE;
    entry->memory_status = CPU_PROCESS_METRIC_UNAVAILABLE;
    return 0;
}

static int read_status(const char *root, const char *relative, cpu_process_entry_t *entry) {
    char path[PATH_MAX], line[512];
    FILE *file;
    int have_uid = 0;
    if (snprintf(path, sizeof(path), "%s/%s/status", root, relative) >=
        (int)sizeof(path)) return -1;
    file = fopen(path, "r");
    if (!file) return -1;
    while (fgets(line, sizeof(line), file)) {
        unsigned long value;
        if (strncmp(line, "Uid:", 4) == 0) {
            if (sscanf(line + 4, "%lu", &value) == 1 && value <= (unsigned long)(uid_t)-1) {
                entry->uid = (uid_t)value;
                have_uid = 1;
            }
        } else if (strncmp(line, "Tgid:", 5) == 0) {
            if (sscanf(line + 5, "%lu", &value) == 1 && value <= INT_MAX)
                entry->tgid = (pid_t)value;
        } else if (strncmp(line, "Threads:", 8) == 0) {
            if (sscanf(line + 8, "%lu", &value) == 1 && value <= UINT_MAX)
                entry->thread_count = (unsigned int)value;
        }
    }
    fclose(file);
    return have_uid ? 0 : -1;
}

static void resolve_user(uid_t uid, char *destination, size_t size) {
    struct passwd pwd, *result = NULL;
    long suggested = sysconf(_SC_GETPW_R_SIZE_MAX);
    size_t buffer_size = suggested > 0 && suggested < 65536 ? (size_t)suggested : 16384U;
    char *buffer = (char *)malloc(buffer_size);
    if (buffer && getpwuid_r(uid, &pwd, buffer, buffer_size, &result) == 0 && result) {
        snprintf(destination, size, "%s", result->pw_name);
    } else {
        snprintf(destination, size, "%lu", (unsigned long)uid);
    }
    free(buffer);
    sanitize_text(destination);
}

static int read_command(const char *root, pid_t command_pid,
                        cpu_process_entry_t *entry, int read_command_line) {
    char path[PATH_MAX];
    FILE *file;
    size_t used = 0, i;
    int truncated = 0;
    if (!read_command_line) {
        snprintf(entry->command, sizeof(entry->command), "%s", entry->name);
        return 0;
    }
    if (snprintf(path, sizeof(path), "%s/%ld/cmdline", root, (long)command_pid) >=
        (int)sizeof(path)) return -1;
    file = fopen(path, "rb");
    if (!file) {
        snprintf(entry->command, sizeof(entry->command), "%s", entry->name);
        return -1;
    }
    used = fread(entry->command, 1, sizeof(entry->command) - 1, file);
    truncated = fgetc(file) != EOF;
    fclose(file);
    if (used == 0) {
        snprintf(entry->command, sizeof(entry->command), "%s", entry->name);
        return 0;
    }
    for (i = 0; i < used; ++i) {
        if (entry->command[i] == '\0') entry->command[i] = ' ';
    }
    while (used > 0 && entry->command[used - 1] == ' ') --used;
    entry->command[used] = '\0';
    sanitize_text(entry->command);
    return truncated ? -1 : 0;
}

static int read_total_ticks(const char *root, uint64_t *total) {
    char path[PATH_MAX], line[1024];
    FILE *file;
    const char *cursor;
    uint64_t sum = 0;
    int i;
    if (build_path(path, sizeof(path), root, "stat") != 0) return -1;
    file = fopen(path, "r");
    if (!file) return -1;
    if (!fgets(line, sizeof(line), file)) {
        fclose(file);
        return -1;
    }
    fclose(file);
    if (strncmp(line, "cpu ", 4) != 0) return -1;
    cursor = line + 4;
    for (i = 0; i < 8; ++i) {
        char *end;
        uint64_t value;
        while (*cursor == ' ' || *cursor == '\t') ++cursor;
        if (*cursor == '-' || *cursor == '+') return -1;
        errno = 0;
        value = (uint64_t)strtoull(cursor, &end, 10);
        if (errno || end == cursor || (*end && !isspace((unsigned char)*end))) return -1;
        if (add_u64(sum, value, &sum) != 0) return -1;
        cursor = end;
    }
    *total = sum;
    return 0;
}

static int read_memory_total(const char *root, uint64_t *total_bytes) {
    char path[PATH_MAX], line[256], key[64], unit[16];
    FILE *file;
    unsigned long long value;
    int found = 0;
    if (build_path(path, sizeof(path), root, "meminfo") != 0) return -1;
    file = fopen(path, "r");
    if (!file) return -1;
    while (fgets(line, sizeof(line), file)) {
        key[0] = unit[0] = '\0';
        if (sscanf(line, "%63[^:]: %llu %15s", key, &value, unit) == 3 &&
            strcmp(key, "MemTotal") == 0 && strcmp(unit, "kB") == 0) {
            if (value > UINT64_MAX / 1024ULL) {
                fclose(file);
                return -1;
            }
            *total_bytes = (uint64_t)value * 1024ULL;
            found = 1;
            break;
        }
    }
    fclose(file);
    return found ? 0 : -1;
}

static size_t sample_hash(pid_t pid, size_t capacity) {
    uint64_t value = (uint64_t)(unsigned long)pid;
    value ^= value >> 16;
    value *= 0x7feb352dU;
    value ^= value >> 15;
    return (size_t)(value % capacity);
}

static double update_sample(cpu_process_context_t *context,
                            pid_t pid, uint64_t starttime,
                            uint64_t cpu_ticks, uint64_t total_ticks,
                            int total_valid, cpu_process_metric_status_t *status) {
    size_t start = sample_hash(pid, context->sample_capacity);
    size_t slot = context->sample_capacity;
    size_t oldest = start;
    uint64_t oldest_generation = UINT64_MAX;
    size_t i;
    double result = 0.0;
    for (i = 0; i < context->sample_capacity; ++i) {
        size_t index = (start + i) % context->sample_capacity;
        process_sample_t *sample = &context->samples[index];
        if (!sample->used) {
            slot = index;
            break;
        }
        if (sample->pid == pid) {
            if (sample->starttime == starttime &&
                sample->seen_generation + 1 == context->generation &&
                total_valid && context->previous_total_valid &&
                total_ticks > context->previous_total_ticks &&
                cpu_ticks >= sample->cpu_ticks) {
                uint64_t delta_total = total_ticks - context->previous_total_ticks;
                uint64_t delta_cpu = cpu_ticks - sample->cpu_ticks;
                result = 100.0 * (double)delta_cpu *
                         (double)context->online_cpus / (double)delta_total;
                *status = CPU_PROCESS_METRIC_OK;
            } else {
                *status = CPU_PROCESS_METRIC_BASELINE;
            }
            sample->starttime = starttime;
            sample->cpu_ticks = cpu_ticks;
            sample->seen_generation = context->generation;
            return result;
        }
        if (sample->seen_generation < oldest_generation) {
            oldest_generation = sample->seen_generation;
            oldest = index;
        }
    }
    if (slot == context->sample_capacity) slot = oldest;
    context->samples[slot].pid = pid;
    context->samples[slot].starttime = starttime;
    context->samples[slot].cpu_ticks = cpu_ticks;
    context->samples[slot].seen_generation = context->generation;
    context->samples[slot].used = 1;
    *status = CPU_PROCESS_METRIC_BASELINE;
    return 0.0;
}

static int read_process_relative(cpu_process_context_t *context, pid_t pid,
                                  pid_t tgid, const char *relative,
                                  pid_t command_pid, cpu_process_entry_t *entry,
                                  const cpu_process_options_t *options,
                                  uint64_t total_ticks, int total_valid) {
    char line[4096];
    int partial = 0;
    if (read_stat_relative(context->proc_root, relative, line, sizeof(line)) != 0 ||
        parse_stat(pid, line, entry) != 0) return -1;
    entry->tgid = tgid;

    if (context->page_size > 0) {
        if (entry->rss_bytes > UINT64_MAX / (uint64_t)context->page_size) {
            entry->rss_bytes = 0;
            entry->memory_status = CPU_PROCESS_METRIC_ERROR;
            partial = 1;
        } else {
            entry->rss_bytes *= (uint64_t)context->page_size;
            if (context->memory_total_bytes > 0) {
                entry->memory_percent = 100.0 * (double)entry->rss_bytes /
                                        (double)context->memory_total_bytes;
                entry->memory_status = CPU_PROCESS_METRIC_OK;
            }
        }
    } else {
        entry->rss_bytes = 0;
        entry->memory_status = CPU_PROCESS_METRIC_UNAVAILABLE;
    }

    if (read_status(context->proc_root, relative, entry) != 0) partial = 1;
    if (entry->uid != (uid_t)-1) resolve_user(entry->uid, entry->user, sizeof(entry->user));
    else snprintf(entry->user, sizeof(entry->user), "?");

    if (read_command(context->proc_root, command_pid, entry, options->read_command_line) != 0)
        partial = 1;

    entry->cpu_percent = update_sample(context, pid, entry->starttime_ticks,
                                       entry->cpu_time_ticks, total_ticks,
                                       total_valid, &entry->cpu_status);
    if (!total_valid) entry->cpu_status = CPU_PROCESS_METRIC_UNAVAILABLE;
    return partial ? 1 : 0;
}

static void resize_samples(cpu_process_context_t *context, size_t max_processes) {
    size_t wanted = max_processes * 4U;
    process_sample_t *samples;
    if (wanted < 32768U) wanted = 32768U;
    if (wanted > CPU_PROCESS_MAX_LIMIT * 4U) wanted = CPU_PROCESS_MAX_LIMIT * 4U;
    if (wanted <= context->sample_capacity) return;
    samples = (process_sample_t *)calloc(wanted, sizeof(*samples));
    if (!samples) return;
    free(context->samples);
    context->samples = samples;
    context->sample_capacity = wanted;
    context->previous_total_valid = 0;
}

cpu_process_context_t *cpu_process_context_create(void) {
    cpu_process_context_t *context;
    const char *root = getenv("CPU_READER_PROC_ROOT_PATH");
    context = (cpu_process_context_t *)calloc(1, sizeof(*context));
    if (!context) return NULL;
    if (!root || !root[0]) root = "/proc";
    if (snprintf(context->proc_root, sizeof(context->proc_root), "%s", root) >=
        (int)sizeof(context->proc_root)) {
        free(context);
        errno = ENAMETOOLONG;
        return NULL;
    }
    context->page_size = sysconf(_SC_PAGESIZE);
    context->clock_ticks = sysconf(_SC_CLK_TCK);
    context->online_cpus = sysconf(_SC_NPROCESSORS_ONLN);
    if (context->online_cpus < 1) context->online_cpus = 1;
    if (context->page_size <= 0 || context->clock_ticks <= 0) {
        free(context);
        errno = EINVAL;
        return NULL;
    }
    context->sample_capacity = 32768U;
    context->samples = (process_sample_t *)calloc(context->sample_capacity,
                                                   sizeof(*context->samples));
    if (!context->samples) {
        free(context);
        return NULL;
    }
    (void)read_memory_total(context->proc_root, &context->memory_total_bytes);
    return context;
}

void cpu_process_context_destroy(cpu_process_context_t *context) {
    if (!context) return;
    free(context->samples);
    free(context);
}

void cpu_process_options_init(cpu_process_options_t *options) {
    if (!options) return;
    options->max_processes = CPU_PROCESS_DEFAULT_LIMIT;
    options->read_command_line = 1;
    options->include_threads = 0;
}

void cpu_process_snapshot_destroy(cpu_process_snapshot_t *snapshot) {
    if (!snapshot) return;
    free(snapshot->processes);
    memset(snapshot, 0, sizeof(*snapshot));
}

int cpu_process_collect(cpu_process_context_t *context,
                        const cpu_process_options_t *options,
                        cpu_process_snapshot_t *snapshot) {
    cpu_process_options_t defaults;
    DIR *directory;
    const struct dirent *item;
    uint64_t total_ticks = 0;
    int total_valid;
    int partial = 0;
    if (!context || !snapshot) return -1;
    if (!options) {
        cpu_process_options_init(&defaults);
        options = &defaults;
    }
    if (options->max_processes == 0 ||
        options->max_processes > CPU_PROCESS_MAX_LIMIT ||
        (options->read_command_line != 0 && options->read_command_line != 1) ||
        (options->include_threads != 0 && options->include_threads != 1)) return -1;

    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->abi_version = CPU_PROCESS_ABI_VERSION;
    snapshot->struct_size = sizeof(*snapshot);
    snapshot->timestamp_ns = monotonic_ns();
    snapshot->processes = (cpu_process_entry_t *)calloc(options->max_processes,
                                                         sizeof(*snapshot->processes));
    if (!snapshot->processes) {
        snapshot->status = CPU_PROCESS_SNAPSHOT_ERROR;
        snapshot->error_code = ENOMEM;
        snprintf(snapshot->message, sizeof(snapshot->message), "cannot allocate process snapshot");
        return 0;
    }
    resize_samples(context, options->max_processes);
    ++context->generation;
    if (context->generation == 0) context->generation = 1;
    total_valid = read_total_ticks(context->proc_root, &total_ticks) == 0;
    if (read_memory_total(context->proc_root, &context->memory_total_bytes) != 0)
        context->memory_total_bytes = 0;
    directory = opendir(context->proc_root);
    if (!directory) {
        snapshot->status = CPU_PROCESS_SNAPSHOT_ERROR;
        snapshot->error_code = errno;
        snprintf(snapshot->message, sizeof(snapshot->message), "cannot open procfs root: %s", strerror(errno));
        return 0;
    }

    while ((item = readdir(directory)) != NULL) {
        char *end;
        long value;
        cpu_process_entry_t entry;
        int result;
        if (!isdigit((unsigned char)item->d_name[0])) continue;
        errno = 0;
        value = strtol(item->d_name, &end, 10);
        if (errno || *end || value <= 0 || value > INT_MAX) continue;
        if (snapshot->process_count >= options->max_processes) {
            partial = 1;
            break;
        }
        if (!options->include_threads) {
            char relative[32];
            snprintf(relative, sizeof(relative), "%ld", value);
            result = read_process_relative(context, (pid_t)value, (pid_t)value,
                                            relative, (pid_t)value, &entry,
                                            options, total_ticks, total_valid);
            if (result < 0) {
                ++snapshot->skipped_count;
                partial = 1;
                continue;
            }
            if (result > 0) partial = 1;
            snapshot->processes[snapshot->process_count++] = entry;
        } else {
            char task_path[PATH_MAX];
            DIR *tasks;
            const struct dirent *task;
            if (snprintf(task_path, sizeof(task_path), "%s/%ld/task",
                         context->proc_root, value) >= (int)sizeof(task_path)) {
                partial = 1;
                continue;
            }
            tasks = opendir(task_path);
            if (!tasks) {
                ++snapshot->skipped_count;
                partial = 1;
                continue;
            }
            while ((task = readdir(tasks)) != NULL) {
                char *task_end;
                long tid;
                char relative[64];
                if (!isdigit((unsigned char)task->d_name[0])) continue;
                errno = 0;
                tid = strtol(task->d_name, &task_end, 10);
                if (errno || *task_end || tid <= 0 || tid > INT_MAX) continue;
                if (snapshot->process_count >= options->max_processes) {
                    partial = 1;
                    break;
                }
                snprintf(relative, sizeof(relative), "%ld/task/%ld", value, tid);
                result = read_process_relative(context, (pid_t)tid, (pid_t)value,
                                                relative, (pid_t)value, &entry,
                                                options, total_ticks, total_valid);
                if (result < 0) {
                    ++snapshot->skipped_count;
                    partial = 1;
                    continue;
                }
                if (result > 0) partial = 1;
                snapshot->processes[snapshot->process_count++] = entry;
            }
            closedir(tasks);
            if (snapshot->process_count >= options->max_processes) break;
        }
    }
    closedir(directory);

    if (total_valid) {
        context->previous_total_ticks = total_ticks;
        context->previous_total_valid = 1;
    } else {
        context->previous_total_valid = 0;
        partial = 1;
    }
    snapshot->status = partial ? CPU_PROCESS_SNAPSHOT_PARTIAL : CPU_PROCESS_SNAPSHOT_OK;
    if (snapshot->skipped_count)
        snprintf(snapshot->message, sizeof(snapshot->message),
                 "%lu process entries were inaccessible or changed during collection",
                 (unsigned long)snapshot->skipped_count);
    return 0;
}

static int read_live_starttime(pid_t pid, uint64_t *starttime) {
    char line[4096];
    cpu_process_entry_t entry;
    if (pid <= 0 || read_stat_line("/proc", pid, line, sizeof(line)) != 0 ||
        parse_stat(pid, line, &entry) != 0) return -1;
    *starttime = entry.starttime_ticks;
    return 0;
}

static int verify_live_identity(pid_t pid, uint64_t expected,
                                cpu_process_error_t *error) {
    uint64_t current;
    if (read_live_starttime(pid, &current) != 0) {
        set_errno_error(error, "read process identity");
        return -1;
    }
    if (current != expected) {
        set_error(error, ESTALE, "PID identity changed; action refused");
        return -1;
    }
    return 0;
}

int cpu_process_send_signal(pid_t pid, uint64_t starttime_ticks,
                            int signal_number, cpu_process_error_t *error) {
    if (signal_number <= 0 || pid <= 0) {
        set_error(error, EINVAL, "invalid PID or signal");
        return -1;
    }
    if (verify_live_identity(pid, starttime_ticks, error) != 0) return -1;
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    {
        int pidfd = (int)syscall(SYS_pidfd_open, pid, 0);
        if (pidfd >= 0) {
            int result;
            /* Revalidate after pidfd_open: the PID may have been reused
             * between the initial /proc check and opening the pidfd. Once
             * opened, the pidfd pins the referenced task against PID reuse. */
            if (verify_live_identity(pid, starttime_ticks, error) != 0) {
                close(pidfd);
                return -1;
            }
            result = (int)syscall(SYS_pidfd_send_signal, pidfd,
                                 signal_number, NULL, 0);
            int saved_errno = errno;
            close(pidfd);
            if (result == 0) {
                set_error(error, 0, "");
                return 0;
            }
            set_error(error, saved_errno, strerror(saved_errno));
            return -1;
        }
        if (errno != ENOSYS && errno != EINVAL && errno != EPERM) {
            set_errno_error(error, "pidfd_open");
            return -1;
        }
    }
#endif
    if (verify_live_identity(pid, starttime_ticks, error) != 0) return -1;
    if (kill(pid, signal_number) != 0) {
        set_errno_error(error, "kill");
        return -1;
    }
    set_error(error, 0, "");
    return 0;
}

int cpu_process_set_nice(pid_t pid, uint64_t starttime_ticks, int nice_value,
                         cpu_process_error_t *error) {
    if (pid <= 0 || nice_value < -20 || nice_value > 19) {
        set_error(error, EINVAL, "PID or nice value out of range");
        return -1;
    }
    if (verify_live_identity(pid, starttime_ticks, error) != 0) return -1;
    errno = 0;
    if (setpriority(PRIO_PROCESS, (id_t)pid, nice_value) != 0) {
        set_errno_error(error, "setpriority");
        return -1;
    }
    set_error(error, 0, "");
    return 0;
}

int cpu_process_set_affinity(pid_t pid, uint64_t starttime_ticks,
                             const unsigned int *cpu_ids, size_t cpu_count,
                             cpu_process_error_t *error) {
    cpu_set_t set;
    size_t i;
    if (pid <= 0 || !cpu_ids || cpu_count == 0) {
        set_error(error, EINVAL, "PID and non-empty CPU list are required");
        return -1;
    }
    CPU_ZERO(&set);
    for (i = 0; i < cpu_count; ++i) {
        if (cpu_ids[i] >= CPU_SETSIZE) {
            set_error(error, EINVAL, "CPU ID exceeds CPU_SETSIZE");
            return -1;
        }
        CPU_SET(cpu_ids[i], &set);
    }
    if (verify_live_identity(pid, starttime_ticks, error) != 0) return -1;
    if (sched_setaffinity(pid, sizeof(set), &set) != 0) {
        set_errno_error(error, "sched_setaffinity");
        return -1;
    }
    set_error(error, 0, "");
    return 0;
}