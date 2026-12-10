#define _POSIX_C_SOURCE 200809L
#include "cpu_process.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <signal.h>

static int write_text(const char *path, const char *text) {
    FILE *file = fopen(path, "w");
    int ok;
    if (!file) return -1;
    ok = fputs(text, file) != EOF;
    if (fclose(file) != 0) ok = 0;
    return ok ? 0 : -1;
}

static int write_stat(const char *root, pid_t pid, const char *name,
                      unsigned long long utime, unsigned long long stime,
                      unsigned long long starttime, long rss_pages,
                      unsigned int threads, pid_t ppid) {
    char path[512], line[1024];
    snprintf(path, sizeof(path), "%s/%ld", root, (long)pid);
    if (mkdir(path, 0700) != 0 && errno != EEXIST) return -1;
    snprintf(path, sizeof(path), "%s/%ld/stat", root, (long)pid);
    snprintf(line, sizeof(line),
             "%ld (%s) R %ld %ld %ld 0 -1 4194304 10 0 0 0 %llu %llu 0 0 20 0 %u 0 %llu 1048576 %ld\n",
             (long)pid, name, (long)ppid, (long)pid, (long)pid,
             utime, stime, threads, starttime, rss_pages);
    return write_text(path, line);
}

static int write_status(const char *root, pid_t pid, uid_t uid,
                        unsigned int threads) {
    char path[512], line[256];
    snprintf(path, sizeof(path), "%s/%ld/status", root, (long)pid);
    snprintf(line, sizeof(line), "Name:\tfixture\nTgid:\t%ld\nUid:\t%lu\t%lu\t%lu\t%lu\nThreads:\t%u\n",
             (long)pid, (unsigned long)uid, (unsigned long)uid,
             (unsigned long)uid, (unsigned long)uid, threads);
    return write_text(path, line);
}

static int write_cmdline(const char *root, pid_t pid) {
    char path[512];
    FILE *file;
    static const char data[] = "worker\0--flag\0value\0";
    snprintf(path, sizeof(path), "%s/%ld/cmdline", root, (long)pid);
    file = fopen(path, "wb");
    if (!file) return -1;
    if (fwrite(data, 1, sizeof(data) - 1, file) != sizeof(data) - 1) {
        fclose(file);
        return -1;
    }
    return fclose(file) == 0 ? 0 : -1;
}

static int write_thread(const char *root, pid_t tgid, pid_t tid,
                         const char *name, unsigned long long utime,
                         unsigned long long stime, unsigned long long starttime,
                         long rss_pages, unsigned int threads, uid_t uid) {
    char path[512], line[1024];
    snprintf(path, sizeof(path), "%s/%ld/task", root, (long)tgid);
    if (mkdir(path, 0700) != 0 && errno != EEXIST) return -1;
    snprintf(path, sizeof(path), "%s/%ld/task/%ld", root, (long)tgid, (long)tid);
    if (mkdir(path, 0700) != 0 && errno != EEXIST) return -1;
    snprintf(path, sizeof(path), "%s/%ld/task/%ld/stat", root, (long)tgid, (long)tid);
    snprintf(line, sizeof(line),
             "%ld (%s) R 1 %ld %ld 0 -1 4194304 10 0 0 0 %llu %llu 0 0 20 0 %u 0 %llu 1048576 %ld\n",
             (long)tid, name, (long)tgid, (long)tgid,
             utime, stime, threads, starttime, rss_pages);
    if (write_text(path, line) != 0) return -1;
    snprintf(path, sizeof(path), "%s/%ld/task/%ld/status", root, (long)tgid, (long)tid);
    snprintf(line, sizeof(line),
             "Name:\t%s\nTgid:\t%ld\nUid:\t%lu\t%lu\t%lu\t%lu\nThreads:\t%u\n",
             name, (long)tgid, (unsigned long)uid, (unsigned long)uid,
             (unsigned long)uid, (unsigned long)uid, threads);
    return write_text(path, line);
}

static int find_process(const cpu_process_snapshot_t *snapshot, pid_t pid) {
    size_t i;
    for (i = 0; i < snapshot->process_count; ++i)
        if (snapshot->processes[i].pid == pid) return (int)i;
    return -1;
}

int main(void) {
    char root_template[] = "/tmp/cpu-reader-process-XXXXXX";
    char *root = mkdtemp(root_template);
    char path[512];
    cpu_process_context_t *context;
    cpu_process_options_t options;
    cpu_process_snapshot_t first, second, third, fourth;
    cpu_process_error_t error;
    int index;
    pid_t own_pid = getpid();

    if (!root) return 1;
    if (setenv("CPU_READER_PROC_ROOT_PATH", root, 1) != 0) return 1;
    snprintf(path, sizeof(path), "%s/stat", root);
    if (write_text(path, "cpu 100 0 50 850 0 0 0 0 0 0\n") != 0) return 1;
    snprintf(path, sizeof(path), "%s/meminfo", root);
    if (write_text(path, "MemTotal: 4096 kB\nMemAvailable: 2048 kB\n") != 0) return 1;
    if (write_stat(root, 100, "worker (db)", 100, 50, 12345, 10, 3, 1) != 0 ||
        write_status(root, 100, 1000, 3) != 0 ||
        write_cmdline(root, 100) != 0) return 1;
    if (write_stat(root, 101, "sleep worker", 10, 5, 54321, 2, 1, 100) != 0 ||
        write_status(root, 101, 1001, 1) != 0 ||
        write_cmdline(root, 101) != 0) return 1;

    context = cpu_process_context_create();
    if (!context) {
        fprintf(stderr, "context create: %s\n", strerror(errno));
        return 1;
    }
    cpu_process_options_init(&options);
    if (cpu_process_collect(context, &options, &first) != 0 ||
        first.status != CPU_PROCESS_SNAPSHOT_OK || first.process_count != 2) {
        fprintf(stderr, "first process snapshot invalid: status=%d count=%lu\n",
                (int)first.status, (unsigned long)first.process_count);
        return 1;
    }
    index = find_process(&first, 100);
    if (index < 0) return 1;
    {
        const cpu_process_entry_t *p = &first.processes[index];
        if (strcmp(p->name, "worker (db)") != 0 || p->ppid != 1 ||
            p->uid != 1000 || p->thread_count != 3 || p->state != 'R' ||
            p->starttime_ticks != 12345 || p->rss_bytes != (uint64_t)10 * (uint64_t)sysconf(_SC_PAGESIZE) ||
            p->virtual_bytes != 1048576 || p->cpu_status != CPU_PROCESS_METRIC_BASELINE ||
            strcmp(p->command, "worker --flag value") != 0 ||
            p->memory_status != CPU_PROCESS_METRIC_OK) {
            fprintf(stderr, "process fields were parsed incorrectly\n");
            return 1;
        }
    }
    cpu_process_snapshot_destroy(&first);

    snprintf(path, sizeof(path), "%s/stat", root);
    if (write_text(path, "cpu 150 0 70 880 0 0 0 0 0 0\n") != 0 ||
        write_stat(root, 100, "worker (db)", 160, 60, 12345, 12, 4, 1) != 0 ||
        write_status(root, 100, 1000, 4) != 0 ||
        write_stat(root, 101, "sleep worker", 20, 10, 54321, 2, 1, 100) != 0 ||
        write_status(root, 101, 1001, 1) != 0) return 1;
    if (cpu_process_collect(context, &options, &second) != 0 ||
        second.status != CPU_PROCESS_SNAPSHOT_OK || second.process_count != 2) return 1;
    index = find_process(&second, 100);
    if (index < 0 || second.processes[index].cpu_status != CPU_PROCESS_METRIC_OK ||
        second.processes[index].cpu_percent <= 0.0) {
        fprintf(stderr, "process CPU delta was not calculated\n");
        return 1;
    }
    cpu_process_snapshot_destroy(&second);

    /* Reused PID with a different starttime must establish a fresh baseline. */
    {
        char long_command[512];
        snprintf(path, sizeof(path), "%s/101/cmdline", root);
        memset(long_command, 'x', sizeof(long_command) - 1);
        long_command[sizeof(long_command) - 1] = '\0';
        if (write_text(path, long_command) != 0) return 1;
    }
    if (write_stat(root, 100, "replacement", 200, 100, 99999, 5, 1, 1) != 0 ||
        write_status(root, 100, 1000, 1) != 0) return 1;
    if (cpu_process_collect(context, &options, &third) != 0 ||
        third.status != CPU_PROCESS_SNAPSHOT_PARTIAL) return 1;
    index = find_process(&third, 100);
    if (index < 0 || third.processes[index].cpu_status != CPU_PROCESS_METRIC_BASELINE) {
        fprintf(stderr, "PID reuse did not reset CPU baseline\n");
        return 1;
    }
    index = find_process(&third, 101);
    if (index < 0 || strlen(third.processes[index].command) != CPU_PROCESS_COMMAND_MAX - 1) {
        fprintf(stderr, "truncated cmdline was not bounded/reported\\n"); return 1;
    }
    cpu_process_snapshot_destroy(&third);

    /* A process disappearing between directory enumeration and stat read is partial, not fatal. */
    snprintf(path, sizeof(path), "%s/101/stat", root);
    unlink(path);
    if (cpu_process_collect(context, &options, &fourth) != 0 ||
        fourth.status != CPU_PROCESS_SNAPSHOT_PARTIAL ||
        fourth.skipped_count != 1 || fourth.process_count != 1) {
        fprintf(stderr, "disappearing process was not isolated in partial snapshot\\n");
        return 1;
    }
    cpu_process_snapshot_destroy(&fourth);

    /* Thread view enumerates task IDs while retaining the process TGID. */
    if (write_cmdline(root, 101) != 0 ||
        write_thread(root, 100, 100, "worker (db)", 200, 100, 99999, 12, 3, 1000) != 0 ||
        write_thread(root, 100, 102, "worker/IO", 40, 20, 22222, 0, 3, 1000) != 0 ||
        write_thread(root, 100, 103, "worker/GC", 30, 10, 33333, 0, 3, 1000) != 0 ||
        write_thread(root, 101, 101, "sleep worker", 20, 10, 54321, 2, 1, 1001) != 0)
        return 1;
    options.include_threads = 1;
    if (cpu_process_collect(context, &options, &fourth) != 0 ||
        fourth.status != CPU_PROCESS_SNAPSHOT_OK || fourth.process_count != 4) {
        fprintf(stderr, "thread enumeration failed: status=%d count=%lu\\n",
                (int)fourth.status, (unsigned long)fourth.process_count);
        return 1;
    }
    index = find_process(&fourth, 102);
    if (index < 0 || fourth.processes[index].tgid != 100 ||
        fourth.processes[index].pid != 102) {
        fprintf(stderr, "TID/TGID identity was not preserved\\n");
        return 1;
    }
    cpu_process_snapshot_destroy(&fourth);
    options.include_threads = 0;

    /* Mutating operations reject stale identities before touching the live PID. */
    if (cpu_process_send_signal(own_pid, 0, SIGTERM, &error) == 0 ||
        error.code != ESTALE) {
        fprintf(stderr, "stale PID identity was not rejected\n");
        return 1;
    }
    if (cpu_process_set_nice(own_pid, 0, 25, &error) == 0 ||
        error.code != EINVAL) return 1;
    if (cpu_process_set_affinity(own_pid, 0, NULL, 0, &error) == 0 ||
        error.code != EINVAL) return 1;

    cpu_process_context_destroy(context);
    snprintf(path, sizeof(path), "%s/100/task/100/stat", root); unlink(path);
    snprintf(path, sizeof(path), "%s/100/task/100/status", root); unlink(path);
    snprintf(path, sizeof(path), "%s/100/task/102/stat", root); unlink(path);
    snprintf(path, sizeof(path), "%s/100/task/102/status", root); unlink(path);
    snprintf(path, sizeof(path), "%s/100/task/103/stat", root); unlink(path);
    snprintf(path, sizeof(path), "%s/100/task/103/status", root); unlink(path);
    snprintf(path, sizeof(path), "%s/100/task/100", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/100/task/102", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/100/task/103", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/100/task", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/101/task/101/stat", root); unlink(path);
    snprintf(path, sizeof(path), "%s/101/task/101/status", root); unlink(path);
    snprintf(path, sizeof(path), "%s/101/task/101", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/101/task", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/100/stat", root); unlink(path);
    snprintf(path, sizeof(path), "%s/100/status", root); unlink(path);
    snprintf(path, sizeof(path), "%s/100/cmdline", root); unlink(path);
    snprintf(path, sizeof(path), "%s/100", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/101/stat", root); unlink(path);
    snprintf(path, sizeof(path), "%s/101/status", root); unlink(path);
    snprintf(path, sizeof(path), "%s/101/cmdline", root); unlink(path);
    snprintf(path, sizeof(path), "%s/101", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/stat", root); unlink(path);
    snprintf(path, sizeof(path), "%s/meminfo", root); unlink(path);
    rmdir(root);
    unsetenv("CPU_READER_PROC_ROOT_PATH");
    puts("process API tests passed");
    return 0;
}
