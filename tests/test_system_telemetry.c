#define _POSIX_C_SOURCE 200809L
#include "cpu_system_telemetry.h"
#include <stdio.h>
#include <string.h>

int main(void) {
    cpu_system_context_t context;
    cpu_system_options_t options;
    cpu_system_snapshot_t snapshot;
    size_t i, j;
    if (cpu_system_context_init(NULL) == 0) {
        fprintf(stderr, "NULL context unexpectedly accepted\n"); return 1;
    }
    if (cpu_system_context_init(&context) != 0) return 1;
    cpu_system_options_init(&options);
    if (cpu_system_collect(&context, &options, &snapshot) != 0) {
        fprintf(stderr, "snapshot collection failed\n"); return 1;
    }
    if (snapshot.abi_version != CPU_TELEMETRY_ABI_VERSION ||
        snapshot.struct_size != sizeof(snapshot) || snapshot.timestamp_ns == 0) {
        fprintf(stderr, "snapshot ABI metadata invalid\n"); return 1;
    }
    if (snapshot.cpu_count == 0 || snapshot.cpu_count > CPU_TELEMETRY_MAX_CPUS) {
        fprintf(stderr, "CPU list is empty or exceeds capacity\n"); return 1;
    }
    for (i = 0; i < snapshot.cpu_count; ++i) {
        if (snapshot.cpus[i].usage.status != CPU_TELEMETRY_BASELINE &&
            snapshot.cpus[i].usage.status != CPU_TELEMETRY_OK &&
            snapshot.cpus[i].usage.status != CPU_TELEMETRY_ERROR) {
            fprintf(stderr, "unexpected per-CPU status\n"); return 1;
        }
        if (snapshot.cpus[i].usage.status == CPU_TELEMETRY_OK &&
            (snapshot.cpus[i].usage.value < 0.0 || snapshot.cpus[i].usage.value > 100.0)) {
            fprintf(stderr, "per-CPU percentage outside range\n"); return 1;
        }
        for (j = i + 1; j < snapshot.cpu_count; ++j) {
            if (snapshot.cpus[i].id == snapshot.cpus[j].id) {
                fprintf(stderr, "duplicate logical CPU ID\n"); return 1;
            }
        }
    }
    if (snapshot.memory.metric.status == CPU_TELEMETRY_OK ||
        snapshot.memory.metric.status == CPU_TELEMETRY_PARTIAL) {
        if (snapshot.memory.total_bytes == 0 ||
            snapshot.memory.available_bytes > snapshot.memory.total_bytes ||
            snapshot.memory.used_percent < 0.0 || snapshot.memory.used_percent > 100.0) {
            fprintf(stderr, "memory values violate invariants\n"); return 1;
        }
    }
    if (snapshot.network_count > CPU_TELEMETRY_MAX_INTERFACES ||
        snapshot.block_count > CPU_TELEMETRY_MAX_BLOCK_DEVICES) {
        fprintf(stderr, "enumeration exceeded fixed capacity\n"); return 1;
    }
    {
        uint64_t first_stamp = snapshot.timestamp_ns;
        if (cpu_system_collect(&context, &options, &snapshot) != 0 ||
            snapshot.timestamp_ns < first_stamp) {
            fprintf(stderr, "second snapshot failed or monotonic timestamp regressed\n"); return 1;
        }
    }
    cpu_system_context_cleanup(&context);
    puts("system telemetry API tests passed");
    return 0;
}
