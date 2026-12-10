#ifndef CPU_READER_SYSTEM_TELEMETRY_H
#define CPU_READER_SYSTEM_TELEMETRY_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CPU_TELEMETRY_ABI_VERSION 1U
#define CPU_TELEMETRY_CONTEXT_MAGIC 0x43505552U
#define CPU_TELEMETRY_MAX_CPUS 256U
#define CPU_TELEMETRY_MAX_INTERFACES 128U
#define CPU_TELEMETRY_MAX_BLOCK_DEVICES 128U
#define CPU_TELEMETRY_NAME_MAX 64U

typedef enum {
    CPU_TELEMETRY_OK = 0,
    CPU_TELEMETRY_BASELINE,
    CPU_TELEMETRY_UNAVAILABLE,
    CPU_TELEMETRY_ERROR,
    CPU_TELEMETRY_PARTIAL
} cpu_telemetry_status_t;

typedef enum {
    CPU_TELEMETRY_ERROR_NONE = 0,
    CPU_TELEMETRY_ERROR_UNAVAILABLE = 1,
    CPU_TELEMETRY_ERROR_INVALID_DATA = 2
} cpu_telemetry_error_t;

typedef enum {
    CPU_TELEMETRY_UNIT_NONE = 0,
    CPU_TELEMETRY_UNIT_PERCENT,
    CPU_TELEMETRY_UNIT_BYTES,
    CPU_TELEMETRY_UNIT_BYTES_PER_SECOND,
    CPU_TELEMETRY_UNIT_CELSIUS,
    CPU_TELEMETRY_UNIT_MHZ,
    CPU_TELEMETRY_UNIT_MICROSECONDS
} cpu_telemetry_unit_t;

typedef struct {
    cpu_telemetry_status_t status;
    cpu_telemetry_unit_t unit;
    uint64_t timestamp_ns;
    double value;
    int error_code;
    char source[128];
    char message[160];
} cpu_telemetry_metric_t;

typedef struct {
    unsigned int id;
    cpu_telemetry_metric_t usage;
    cpu_telemetry_metric_t frequency;
} cpu_telemetry_cpu_t;

typedef struct {
    uint64_t total_bytes;
    uint64_t available_bytes;
    uint64_t used_bytes;
    double used_percent;
    cpu_telemetry_metric_t metric;
} cpu_telemetry_memory_t;

typedef struct {
    uint64_t total_bytes;
    uint64_t free_bytes;
    uint64_t used_bytes;
    double used_percent;
    cpu_telemetry_metric_t metric;
} cpu_telemetry_swap_t;

typedef struct {
    double avg10;
    double avg60;
    double avg300;
    uint64_t total_us;
    cpu_telemetry_metric_t metric;
} cpu_telemetry_psi_t;

typedef struct {
    char name[CPU_TELEMETRY_NAME_MAX];
    uint64_t rx_bytes;
    uint64_t tx_bytes;
    double rx_bytes_per_second;
    double tx_bytes_per_second;
    cpu_telemetry_metric_t metric;
} cpu_telemetry_network_t;

typedef struct {
    char name[CPU_TELEMETRY_NAME_MAX];
    uint64_t read_bytes;
    uint64_t written_bytes;
    double read_bytes_per_second;
    double written_bytes_per_second;
    cpu_telemetry_metric_t metric;
} cpu_telemetry_block_t;

typedef struct {
    double average_1m;
    double average_5m;
    double average_15m;
    unsigned int runnable_tasks;
    unsigned int total_tasks;
    uint64_t last_pid;
    cpu_telemetry_metric_t metric;
} cpu_telemetry_load_t;

typedef struct {
    unsigned int abi_version;
    size_t struct_size;
    uint64_t timestamp_ns;
    cpu_telemetry_metric_t cpu_metric;
    cpu_telemetry_load_t load;
    size_t cpu_count;
    cpu_telemetry_cpu_t cpus[CPU_TELEMETRY_MAX_CPUS];
    cpu_telemetry_metric_t temperature;
    cpu_telemetry_memory_t memory;
    cpu_telemetry_swap_t swap;
    cpu_telemetry_psi_t psi_cpu;
    cpu_telemetry_psi_t psi_memory;
    cpu_telemetry_psi_t psi_io;
    cpu_telemetry_metric_t network_metric;
    cpu_telemetry_metric_t block_metric;
    size_t network_count;
    cpu_telemetry_network_t network[CPU_TELEMETRY_MAX_INTERFACES];
    size_t block_count;
    cpu_telemetry_block_t blocks[CPU_TELEMETRY_MAX_BLOCK_DEVICES];
} cpu_system_snapshot_t;

typedef struct {
    uint32_t magic;
    uint64_t timestamp_ns;
    uint64_t aggregate_total;
    uint64_t aggregate_idle;
    int aggregate_valid;
    int include_loopback;
    size_t cpu_count;
    struct {
        unsigned int id;
        uint64_t total;
        uint64_t idle;
    } cpus[CPU_TELEMETRY_MAX_CPUS];
    size_t network_count;
    struct {
        char name[CPU_TELEMETRY_NAME_MAX];
        uint64_t rx;
        uint64_t tx;
    } network[CPU_TELEMETRY_MAX_INTERFACES];
    size_t block_count;
    struct {
        char name[CPU_TELEMETRY_NAME_MAX];
        uint64_t read_bytes;
        uint64_t written_bytes;
    } blocks[CPU_TELEMETRY_MAX_BLOCK_DEVICES];
} cpu_system_context_t;

typedef struct {
    int include_loopback;
} cpu_system_options_t;

/* Initialize a caller-owned sampling context. Do not share it concurrently. */
int cpu_system_context_init(cpu_system_context_t *context);
/* Clear the context. NULL is accepted. */
void cpu_system_context_cleanup(cpu_system_context_t *context);
/* Initialize options; loopback interfaces are excluded by default. */
void cpu_system_options_init(cpu_system_options_t *options);
/*
 * Collect one best-effort system snapshot. Returns 0 when the snapshot is
 * assembled, even if individual domains are unavailable or partial; returns
 * -1 only for invalid arguments or an invalid context. All arrays are fixed
 * capacity and owned by the caller; no destroy function is required.
 * The first sample reports BASELINE for delta-based metrics.
 */
int cpu_system_collect(cpu_system_context_t *context,
                       const cpu_system_options_t *options,
                       cpu_system_snapshot_t *snapshot);

#ifdef __cplusplus
}
#endif
#endif
