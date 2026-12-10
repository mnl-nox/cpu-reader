# API de telemetria do sistema

Cabeçalho: cpu_system_telemetry.h. API beta aditiva; os contratos legados de cpu.h não são alterados.

## Coleta

~~~c
#include <stdio.h>
#include "cpu_system_telemetry.h"

int main(void) {
    cpu_system_context_t context;
    cpu_system_options_t options;
    cpu_system_snapshot_t snapshot;
    size_t i;

    if (cpu_system_context_init(&context) != 0) return 1;
    cpu_system_options_init(&options);
    if (cpu_system_collect(&context, &options, &snapshot) != 0) {
        cpu_system_context_cleanup(&context);
        return 1;
    }

    printf("CPU aggregate: %.1f%% (status %d)\n",
           snapshot.cpu_metric.value, snapshot.cpu_metric.status);
    for (i = 0; i < snapshot.cpu_count; ++i) {
        printf("CPU%u: %.1f%% (status %d)\n",
               snapshot.cpus[i].id,
               snapshot.cpus[i].usage.value,
               snapshot.cpus[i].usage.status);
    }
    printf("RAM: %.1f%%\n", snapshot.memory.used_percent);
    cpu_system_context_cleanup(&context);
    return 0;
}
~~~

Build and link:

~~~sh
make core
cc -std=c99 -Wall -Wextra -Wpedantic -Iinclude app.c -L. -lcpu -o app
~~~

## Snapshot domains

| Field | Meaning | Primary source |
|---|---|---|
| cpu_metric | Aggregate CPU utilization | /proc/stat aggregate row |
| cpus[] | Per-logical-CPU utilization and current frequency when exported | /proc/stat, per-CPU cpufreq sysfs |
| temperature | First recognized CPU/package thermal zone or explicit test override | /sys/class/thermal |
| load | Load average 1/5/15 min, runnable/total scheduling-task counts and last PID | /proc/loadavg |
| memory | RAM total/available/used/percent | /proc/meminfo |
| swap | Swap total/free/used/percent | /proc/meminfo |
| psi_cpu, psi_memory, psi_io | PSI some avg10/60/300 and total microseconds | /proc/pressure/* |
| network[] | RX/TX absolute bytes and per-interface bytes/s | /proc/net/dev |
| blocks[] | Read/write absolute bytes and bytes/s per block device | /proc/diskstats |

The cpu_telemetry_metric_t.value member contains the value for scalar metrics. For compound metrics, use the domain structure fields. Rates are valid only after a prior sample of the same identity.

## States

- CPU_TELEMETRY_OK: validated current observation.
- CPU_TELEMETRY_BASELINE: no previous sample for the same identity, or counters reset.
- CPU_TELEMETRY_UNAVAILABLE: source/capability not exposed.
- CPU_TELEMETRY_ERROR: malformed or inconsistent data.
- CPU_TELEMETRY_PARTIAL: some records were accepted while others were invalid/over limit.

The metric error_code is a cpu_telemetry_error_t category: NONE for valid/baseline data, UNAVAILABLE for absent sources/capabilities, and INVALID_DATA for parser/consistency failures or partial data. message carries a concise diagnostic; consumers should not parse its wording.

An unavailable value is not zero. Check status before using a value. The API assembles a partial snapshot and returns 0 when arguments/context are valid; individual source failures are reported in their metric statuses. It returns -1 for invalid arguments.

## Ownership and concurrency

The caller owns cpu_system_context_t, cpu_system_options_t and cpu_system_snapshot_t. The snapshot uses fixed bounded arrays, so it requires no heap allocation or destroy function. Context initialization/cleanup are explicit; cpu_system_collect rejects a context that was not initialized or whose public element counts exceed the declared capacities. A context and snapshot must not be accessed concurrently without external synchronization. Separate contexts can be used independently by separate threads.

Fixed bounds are 256 logical CPUs, 128 network interfaces and 128 block devices. Data beyond a bound is not silently appended; inspect the domain state and count. A future ABI revision may replace fixed arrays with opaque dynamically allocated snapshots.

## Semantics and caveats

- CPU IDs are retained as reported; do not assume they are contiguous.
- CPU percentages are derived from /proc/stat counter deltas. The first sample is baseline.
- Per-CPU frequency is read from cpuN/cpufreq/scaling_cur_freq; many systems do not expose it.
- Temperature is a CPU/package thermal-zone observation only when the zone type indicates CPU/package. It is not necessarily a per-core sensor or a calibrated measurement.
- RAM uses MemAvailable when available, otherwise a marked MemFree fallback.
- PSI is optional; absence does not invalidate memory or CPU metrics.
- Network loopback is excluded by default. Set options.include_loopback = 1 to include it.
- Block-device sector counters are converted using the Linux 512-byte sector convention. Device mapper, partitions and physical disks can overlap; do not sum them without an explicit deduplication policy.
- /proc is the kernel view visible to the process. Container/cgroup limits are not inferred.
- Filesystem capacity is separate from block I/O throughput and is not represented by the block-device rates.

## Fixture paths

Configure before collection and before starting worker threads:

| Environment variable | Default |
|---|---|
| CPU_READER_PROC_STAT_PATH | /proc/stat |
| CPU_READER_MEMINFO_PATH | /proc/meminfo |
| CPU_READER_LOADAVG_PATH | /proc/loadavg |
| CPU_READER_NET_DEV_PATH | /proc/net/dev |
| CPU_READER_DISKSTATS_PATH | /proc/diskstats |
| CPU_READER_PSI_CPU_PATH | /proc/pressure/cpu |
| CPU_READER_PSI_MEMORY_PATH | /proc/pressure/memory |
| CPU_READER_PSI_IO_PATH | /proc/pressure/io |
| CPU_READER_CPU_TEMP_PATH | No override; if set, file contains millidegrees Celsius |
| CPU_READER_CPUFREQ_ROOT_PATH | /sys/devices/system/cpu |
| CPU_READER_THERMAL_PATH | /sys/class/thermal |

These variables are intended for deterministic tests and diagnostics. Do not point production collectors at attacker-controlled files or change environment variables concurrently with collection.
