#ifndef CPU_READER_PROCESS_H
#define CPU_READER_PROCESS_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CPU_PROCESS_ABI_VERSION 1U
#define CPU_PROCESS_NAME_MAX 64U
#define CPU_PROCESS_USER_MAX 32U
#define CPU_PROCESS_COMMAND_MAX 256U
#define CPU_PROCESS_DEFAULT_LIMIT 8192U
#define CPU_PROCESS_MAX_LIMIT 65536U

typedef enum {
    CPU_PROCESS_SNAPSHOT_OK = 0,
    CPU_PROCESS_SNAPSHOT_PARTIAL,
    CPU_PROCESS_SNAPSHOT_UNAVAILABLE,
    CPU_PROCESS_SNAPSHOT_ERROR
} cpu_process_status_t;

typedef enum {
    CPU_PROCESS_METRIC_OK = 0,
    CPU_PROCESS_METRIC_BASELINE,
    CPU_PROCESS_METRIC_UNAVAILABLE,
    CPU_PROCESS_METRIC_ERROR
} cpu_process_metric_status_t;

typedef struct {
    pid_t pid;
    pid_t ppid;
    pid_t tgid;
    uid_t uid;
    char state;
    int nice_value;
    unsigned int thread_count;
    uint64_t starttime_ticks;
    uint64_t cpu_time_ticks;
    uint64_t virtual_bytes;
    uint64_t rss_bytes;
    double cpu_percent;
    double memory_percent;
    cpu_process_metric_status_t cpu_status;
    cpu_process_metric_status_t memory_status;
    char name[CPU_PROCESS_NAME_MAX];
    char user[CPU_PROCESS_USER_MAX];
    char command[CPU_PROCESS_COMMAND_MAX];
} cpu_process_entry_t;

typedef struct {
    unsigned int abi_version;
    size_t struct_size;
    uint64_t timestamp_ns;
    cpu_process_status_t status;
    size_t process_count;
    cpu_process_entry_t *processes;
    size_t skipped_count;
    int error_code;
    char message[160];
} cpu_process_snapshot_t;

typedef struct {
    size_t max_processes;
    int read_command_line;
    int include_threads; /* Enumerate each TID; pid is TID and tgid is its leader. */
} cpu_process_options_t;

typedef struct {
    int code;
    char message[160];
} cpu_process_error_t;

typedef struct cpu_process_context cpu_process_context_t;

/*
 * Context captures procfs root, page size and USER_HZ at creation time.
 * Configure CPU_READER_PROC_ROOT_PATH before creating it. A context is
 * caller-owned and must not be shared concurrently.
 */
cpu_process_context_t *cpu_process_context_create(void);
void cpu_process_context_destroy(cpu_process_context_t *context);
void cpu_process_options_init(cpu_process_options_t *options);

/*
 * Collects a best-effort process snapshot. Individual processes may disappear
 * or become inaccessible while scanning; those records are counted in
 * skipped_count and the snapshot is PARTIAL. When include_threads is enabled, each task is returned separately; pid is TID and tgid is the process leader. The returned process array is
 * owned by the snapshot and must be released with cpu_process_snapshot_destroy.
 */
int cpu_process_collect(cpu_process_context_t *context,
                        const cpu_process_options_t *options,
                        cpu_process_snapshot_t *snapshot);
void cpu_process_snapshot_destroy(cpu_process_snapshot_t *snapshot);

/*
 * Mutating operations always use the live /proc identity check (PID +
 * starttime_ticks), not a fixture root. Signal delivery uses pidfd when
 * available; fallback identity checks are best-effort and retain a small
 * PID-reuse race on older kernels.
 */
int cpu_process_send_signal(pid_t pid, uint64_t starttime_ticks,
                            int signal_number, cpu_process_error_t *error);
int cpu_process_set_nice(pid_t pid, uint64_t starttime_ticks, int nice_value,
                         cpu_process_error_t *error);
int cpu_process_set_affinity(pid_t pid, uint64_t starttime_ticks,
                             const unsigned int *cpu_ids, size_t cpu_count,
                             cpu_process_error_t *error);

#ifdef __cplusplus
}
#endif

#endif
