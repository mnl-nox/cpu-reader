#define _POSIX_C_SOURCE 200809L
#include "cpu_system_telemetry.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    int ok;
    if (!f) return -1;
    ok = fputs(text, f) != EOF;
    if (fclose(f) != 0) ok = 0;
    return ok ? 0 : -1;
}

static int set_fixture_env(const char *dir) {
    char path[512];
#define SET_PATH(var, file) do { snprintf(path,sizeof(path),"%s/%s",dir,file); if(setenv(var,path,1)!=0)return -1; } while(0)
    SET_PATH("CPU_READER_PROC_STAT_PATH","stat");
    SET_PATH("CPU_READER_CPUFREQ_ROOT_PATH","cpufreq-root");
    SET_PATH("CPU_READER_MEMINFO_PATH","meminfo");
    SET_PATH("CPU_READER_LOADAVG_PATH","loadavg");
    SET_PATH("CPU_READER_NET_DEV_PATH","netdev");
    SET_PATH("CPU_READER_DISKSTATS_PATH","diskstats");
    SET_PATH("CPU_READER_PSI_CPU_PATH","psi-cpu");
    SET_PATH("CPU_READER_PSI_MEMORY_PATH","psi-memory");
    SET_PATH("CPU_READER_PSI_IO_PATH","psi-io");
    SET_PATH("CPU_READER_CPU_TEMP_PATH","temperature");
#undef SET_PATH
    return 0;
}

static void clear_fixture_env(void) {
    unsetenv("CPU_READER_PROC_STAT_PATH"); unsetenv("CPU_READER_CPUFREQ_ROOT_PATH"); unsetenv("CPU_READER_MEMINFO_PATH");
    unsetenv("CPU_READER_LOADAVG_PATH"); unsetenv("CPU_READER_NET_DEV_PATH"); unsetenv("CPU_READER_DISKSTATS_PATH");
    unsetenv("CPU_READER_PSI_CPU_PATH"); unsetenv("CPU_READER_PSI_MEMORY_PATH");
    unsetenv("CPU_READER_PSI_IO_PATH"); unsetenv("CPU_READER_CPU_TEMP_PATH");
}

int main(void) {
    char dir[] = "/tmp/cpu-reader-telemetry-XXXXXX";
    char path[512];
    cpu_system_context_t context;
    cpu_system_options_t options;
    cpu_system_snapshot_t first, second, loopback_snapshot;
    size_t i;
    int found_cpu0 = 0, found_cpu2 = 0, found_eth = 0, found_sda = 0;
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
    if (set_fixture_env(dir) != 0) return 1;
#define WRITE(file, body) do { snprintf(path,sizeof(path),"%s/%s",dir,file); if(write_text(path,body)!=0){perror(file);return 1;} } while(0)
    WRITE("stat", "cpu 100 0 50 850 0 0 0 0 0 0\ncpu0 50 0 25 425 0 0 0 0 0 0\ncpu2 50 0 25 425 0 0 0 0 0 0\n");
    WRITE("loadavg", "1.25 0.75 0.50 3/120 4567\n");
    WRITE("meminfo", "MemTotal: 1000 kB\nMemAvailable: 400 kB\nMemFree: 300 kB\nSwapTotal: 100 kB\nSwapFree: 60 kB\n");
    WRITE("netdev", "Inter-| Receive | Transmit\n face |bytes packets errs drop fifo frame compressed multicast|bytes packets errs drop fifo colls carrier compressed\n eth0: 1000 1 0 0 0 0 0 0 2000 1 0 0 0 0 0 0\n lo: 100 1 0 0 0 0 0 0 200 1 0 0 0 0 0 0\n");
    WRITE("diskstats", "8 0 sda 1 0 10 0 2 0 20 0 0 0 0\n");
    WRITE("psi-cpu", "some avg10=1.00 avg60=0.50 avg300=0.25 total=1234\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
    WRITE("psi-memory", "some avg10=2.00 avg60=1.00 avg300=0.50 total=2345\n");
    WRITE("psi-io", "some avg10=3.00 avg60=1.50 avg300=0.75 total=3456\n");
    WRITE("temperature", "42000\n");
#undef WRITE
    {
        char root[256], cpu_dir[512], cpufreq_dir[1024], freq_path[2048];
        snprintf(root,sizeof(root),"%s/cpufreq-root",dir);
        if (mkdir(root,0700) != 0) return 1;
        snprintf(cpu_dir,sizeof(cpu_dir),"%s/cpu0",root);
        if (mkdir(cpu_dir,0700) != 0) return 1;
        snprintf(cpufreq_dir,sizeof(cpufreq_dir),"%s/cpufreq",cpu_dir);
        if (mkdir(cpufreq_dir,0700) != 0) return 1;
        snprintf(freq_path,sizeof(freq_path),"%s/scaling_cur_freq",cpufreq_dir);
        if (write_text(freq_path,"2500000\n") != 0) return 1;
    }
    if (cpu_system_context_init(&context) != 0) return 1;
    {
        cpu_system_context_t invalid = {0};
        cpu_system_snapshot_t invalid_snapshot;
        if (cpu_system_collect(&invalid, NULL, &invalid_snapshot) == 0) {
            fprintf(stderr, "uninitialized context accepted\\n"); return 1;
        }
    }
    {
        cpu_system_options_t invalid_options = {2};
        cpu_system_snapshot_t invalid_snapshot;
        if (cpu_system_collect(&context, &invalid_options, &invalid_snapshot) == 0) {
            fprintf(stderr, "invalid options accepted\\n"); return 1;
        }
    }
    cpu_system_options_init(&options);
    if (cpu_system_collect(&context, &options, &first) != 0) return 1;
    if (first.cpu_count != 2 || first.cpus[0].usage.status != CPU_TELEMETRY_BASELINE ||
        first.memory.used_percent < 59.9 || first.memory.used_percent > 60.1 ||
        first.swap.used_percent < 39.9 || first.swap.used_percent > 40.1 ||
        first.load.metric.status != CPU_TELEMETRY_OK || first.load.runnable_tasks != 3 || first.load.total_tasks != 120 || first.load.last_pid != 4567 ||
        first.cpus[0].frequency.status != CPU_TELEMETRY_OK || first.cpus[0].frequency.value < 2499.9 || first.cpus[0].frequency.value > 2500.1 ||
        first.cpus[1].frequency.status != CPU_TELEMETRY_UNAVAILABLE ||
        first.cpus[1].frequency.error_code != CPU_TELEMETRY_ERROR_UNAVAILABLE ||
        first.temperature.status != CPU_TELEMETRY_OK ||
        first.temperature.value < 41.9 || first.temperature.value > 42.1 ||
        first.psi_cpu.metric.status != CPU_TELEMETRY_OK) {
        fprintf(stderr, "first snapshot: cpu_count=%lu cpu0usage=%d mem=%d/%.2f swap=%d/%.2f load=%d tasks=%u/%u pid=%llu freq0=%d/%.2f freq1=%d err1=%d temp=%d/%.2f psi=%d\\n",
            (unsigned long)first.cpu_count, first.cpus[0].usage.status,
            first.memory.metric.status, first.memory.used_percent,
            first.swap.metric.status, first.swap.used_percent,
            first.load.metric.status, first.load.runnable_tasks, first.load.total_tasks,
            (unsigned long long)first.load.last_pid, first.cpus[0].frequency.status,
            first.cpus[0].frequency.value, first.cpus[1].frequency.status,
            first.cpus[1].frequency.error_code, first.temperature.status,
            first.temperature.value, first.psi_cpu.metric.status); return 1;
    }
    snprintf(path,sizeof(path),"%s/stat",dir);
    if (write_text(path,"cpu 150 0 70 880 0 0 0 0 0 0\ncpu0 75 0 35 440 0 0 0 0 0 0\ncpu2 75 0 35 440 0 0 0 0 0 0\n") != 0) return 1;
    snprintf(path,sizeof(path),"%s/netdev",dir);
    if (write_text(path,"Inter-| Receive | Transmit\n face |bytes packets errs drop fifo frame compressed multicast|bytes packets errs drop fifo colls carrier compressed\n eth0: 3000 1 0 0 0 0 0 0 6000 1 0 0 0 0 0 0\n lo: 300 1 0 0 0 0 0 0 600 1 0 0 0 0 0 0\n") != 0) return 1;
    snprintf(path,sizeof(path),"%s/diskstats",dir);
    if (write_text(path,"8 0 sda 2 0 20 0 4 0 40 0 0 0 0\n") != 0) return 1;
    if (cpu_system_collect(&context,&options,&second) != 0) return 1;
    if (second.cpu_metric.status != CPU_TELEMETRY_OK ||
        second.cpu_metric.value < 69.9 || second.cpu_metric.value > 70.1) {
        fprintf(stderr, "aggregate CPU delta invalid: status=%d value=%.3f message=%s\\n", (int)second.cpu_metric.status, second.cpu_metric.value, second.cpu_metric.message); return 1;
    }
    for (i=0;i<second.cpu_count;i++) {
        if(second.cpus[i].id==0) { found_cpu0=1; if(second.cpus[i].usage.status!=CPU_TELEMETRY_OK || second.cpus[i].usage.value<69.9 || second.cpus[i].usage.value>70.1) return 1; }
        if(second.cpus[i].id==2) found_cpu2=1;
    }
    for(i=0;i<second.network_count;i++) if(!strcmp(second.network[i].name,"eth0")) { found_eth=1; if(second.network[i].metric.status!=CPU_TELEMETRY_OK || second.network[i].rx_bytes!=3000 || second.network[i].tx_bytes!=6000 || second.network[i].rx_bytes_per_second<=0.0 || second.network[i].tx_bytes_per_second<=0.0) return 1; }
    for(i=0;i<second.block_count;i++) if(!strcmp(second.blocks[i].name,"sda")) { found_sda=1; if(second.blocks[i].metric.status!=CPU_TELEMETRY_OK || second.blocks[i].read_bytes!=10240 || second.blocks[i].written_bytes!=20480 || second.blocks[i].read_bytes_per_second<=0.0 || second.blocks[i].written_bytes_per_second<=0.0) return 1; }
    if(!found_cpu0||!found_cpu2||!found_eth||!found_sda) { fprintf(stderr,"sparse CPU, network or block fixture was lost\n"); return 1; }

    options.include_loopback = 1;
    if (cpu_system_collect(&context,&options,&loopback_snapshot) != 0 ||
        loopback_snapshot.network_count != 2) {
        fprintf(stderr,"explicit loopback inclusion failed\n"); return 1;
    }
    for (i=0;i<loopback_snapshot.network_count;i++) {
        if (!strcmp(loopback_snapshot.network[i].name,"lo") &&
            loopback_snapshot.network[i].metric.status != CPU_TELEMETRY_BASELINE) return 1;
    }
    options.include_loopback = 0;

    /* Counter regressions establish a new baseline; a hotplugged CPU is new. */
    snprintf(path,sizeof(path),"%s/stat",dir);
    if (write_text(path,"cpu 10 0 5 85 0 0 0 0 0 0\ncpu0 5 0 2 43 0 0 0 0 0 0\ncpu2 5 0 3 42 0 0 0 0 0 0\ncpu3 0 0 0 1 0 0 0 0 0 0\n") != 0) return 1;
    snprintf(path,sizeof(path),"%s/netdev",dir);
    if (write_text(path,"Inter-| Receive | Transmit\n face |bytes packets errs drop fifo frame compressed multicast|bytes packets errs drop fifo colls carrier compressed\n eth0: 10 1 0 0 0 0 0 0 20 1 0 0 0 0 0 0\n") != 0) return 1;
    snprintf(path,sizeof(path),"%s/diskstats",dir);
    if (write_text(path,"8 0 sda 1 0 1 0 1 0 1 0 0 0 0\n") != 0) return 1;
    if (cpu_system_collect(&context,&options,&first) != 0) return 1;
    if (first.cpu_count != 3) { fprintf(stderr,"CPU hotplug was not enumerated\n"); return 1; }
    for (i=0;i<first.cpu_count;i++) {
        if ((first.cpus[i].id==0 || first.cpus[i].id==2 || first.cpus[i].id==3) &&
            first.cpus[i].usage.status!=CPU_TELEMETRY_BASELINE) {
            fprintf(stderr,"counter regression/hotplug must reset CPU baseline\n"); return 1;
        }
    }
    if (first.network_count != 1 || first.network[0].metric.status != CPU_TELEMETRY_BASELINE ||
        first.block_count != 1 || first.blocks[0].metric.status != CPU_TELEMETRY_BASELINE) {
        fprintf(stderr,"network/block counter reset did not establish baseline\n"); return 1;
    }

    /* Removal clears identities; reappearance must start a fresh baseline. */
    snprintf(path,sizeof(path),"%s/netdev",dir);
    if (write_text(path,"Inter-| Receive | Transmit\n face |bytes packets errs drop fifo frame compressed multicast|bytes packets errs drop fifo colls carrier compressed\n lo: 400 1 0 0 0 0 0 0 800 1 0 0 0 0 0 0\n") != 0) return 1;
    snprintf(path,sizeof(path),"%s/diskstats",dir);
    if (write_text(path,"") != 0) return 1;
    if (cpu_system_collect(&context,&options,&second) != 0 ||
        second.network_count != 0 || second.network_metric.status != CPU_TELEMETRY_UNAVAILABLE ||
        second.block_count != 0 || second.block_metric.status != CPU_TELEMETRY_UNAVAILABLE) return 1;
    snprintf(path,sizeof(path),"%s/netdev",dir);
    if (write_text(path,"Inter-| Receive | Transmit\n face |bytes packets errs drop fifo frame compressed multicast|bytes packets errs drop fifo colls carrier compressed\n eth0: 50 1 0 0 0 0 0 0 60 1 0 0 0 0 0 0\n") != 0) return 1;
    snprintf(path,sizeof(path),"%s/diskstats",dir);
    if (write_text(path,"8 0 sda 3 0 3 0 3 0 3 0 0 0 0\n") != 0) return 1;
    if (cpu_system_collect(&context,&options,&first) != 0 ||
        first.network_count != 1 || first.network[0].metric.status != CPU_TELEMETRY_BASELINE ||
        first.block_count != 1 || first.blocks[0].metric.status != CPU_TELEMETRY_BASELINE) return 1;

    snprintf(path,sizeof(path),"%s/meminfo",dir);
    if (write_text(path,"MemTotal: 1000 kB\nMemFree: 300 kB\nSwapTotal: 0 kB\nSwapFree: 0 kB\n") != 0) return 1;
    if (cpu_system_collect(&context,&options,&second) != 0 ||
        second.memory.metric.status != CPU_TELEMETRY_PARTIAL ||
        second.memory.used_percent < 69.9 || second.memory.used_percent > 70.1) {
        fprintf(stderr,"MemFree fallback was not marked partial\\n"); return 1;
    }

    /* Malformed optional PSI and incoherent memory are isolated per domain. */
    snprintf(path,sizeof(path),"%s/psi-cpu",dir);
    if (write_text(path,"some avg10=bad avg60=0 avg300=0 total=1\n") != 0) return 1;
    snprintf(path,sizeof(path),"%s/loadavg",dir);
    if (write_text(path,"nan -1 0 4/2 123\\n") != 0) return 1;
    snprintf(path,sizeof(path),"%s/meminfo",dir);
    if (write_text(path,"MemTotal: 18446744073709551615 kB\nMemAvailable: 1 kB\nSwapTotal: 0 kB\nSwapFree: 0 kB\n") != 0) return 1;
    if (cpu_system_collect(&context,&options,&second) != 0) return 1;
    if (second.memory.metric.status != CPU_TELEMETRY_ERROR ||
        second.memory.metric.error_code != CPU_TELEMETRY_ERROR_INVALID_DATA ||
        second.psi_cpu.metric.status != CPU_TELEMETRY_ERROR ||
        second.load.metric.status != CPU_TELEMETRY_ERROR) {
        fprintf(stderr,"malformed memory/PSI/load fixtures were not reported as errors\n"); return 1;
    }

    snprintf(path,sizeof(path),"%s/stat",dir);
    if (write_text(path,"cpu 18446744073709551615 1 0 0 0 0 0 0\ncpu0 18446744073709551615 1 0 0 0 0 0 0\n") != 0) return 1;
    if (cpu_system_collect(&context,&options,&first) != 0 ||
        first.cpu_metric.status != CPU_TELEMETRY_ERROR || first.cpu_count != 0) {
        fprintf(stderr,"overflowing CPU counters were accepted\\n"); return 1;
    }

    snprintf(path,sizeof(path),"%s/stat",dir);
    {
        char oversized[1400];
        memcpy(oversized, "cpu0 ", 5);
        memset(oversized + 5, '9', sizeof(oversized) - 6);
        oversized[sizeof(oversized) - 1] = '\0';
        if (write_text(path, oversized) != 0) return 1;
    }
    if (cpu_system_collect(&context,&options,&first) != 0 ||
        first.cpu_metric.status != CPU_TELEMETRY_ERROR) {
        fprintf(stderr,"truncated CPU counter line was accepted\\n"); return 1;
    }
    cpu_system_context_cleanup(&context);
    clear_fixture_env();
    {
        const char *files[]={"stat","meminfo","loadavg","netdev","diskstats","psi-cpu","psi-memory","psi-io","temperature"};
        for(i=0;i<sizeof(files)/sizeof(files[0]);i++){snprintf(path,sizeof(path),"%s/%s",dir,files[i]);unlink(path);}
    }
    {
        char path2[512];
        snprintf(path2,sizeof(path2),"%s/cpufreq-root/cpu0/cpufreq/scaling_cur_freq",dir); unlink(path2);
        snprintf(path2,sizeof(path2),"%s/cpufreq-root/cpu0/cpufreq",dir); rmdir(path2);
        snprintf(path2,sizeof(path2),"%s/cpufreq-root/cpu0",dir); rmdir(path2);
        snprintf(path2,sizeof(path2),"%s/cpufreq-root",dir); rmdir(path2);
    }
    rmdir(dir);
    puts("system telemetry fixture tests passed");
    return 0;
}
