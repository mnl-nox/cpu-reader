#define _POSIX_C_SOURCE 200809L
#include <ncurses.h>
#include "cpu_system_telemetry.h"
#include <dirent.h>
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <pwd.h>

#define MAX_ROWS 4096
#define SAMPLE_CACHE_SIZE 32768U
#define REFRESH_MS 1000

typedef struct {
    pid_t pid;
    pid_t ppid;
    uid_t uid;
    char state;
    unsigned long long ticks;
    unsigned long long starttime;
    long rss_kb;
    double cpu;
    double mem;
    char user[24];
    char command[160];
} Proc;

static Proc rows[MAX_ROWS];
static size_t row_count;
typedef struct {
    pid_t pid;
    unsigned long long starttime;
    unsigned long long ticks;
    unsigned long long total_ticks;
    int used;
} ProcSample;

static ProcSample sample_cache[SAMPLE_CACHE_SIZE];
static size_t sample_cursor;
static long online_cpus = 1;
static unsigned long long mem_total_kb;
static unsigned long long mem_available_kb;
static unsigned long long swap_total_kb;
static unsigned long long swap_free_kb;
static int sort_mode;
static int selected;
static int first_row;
static char filter_text[96];
static cpu_system_context_t system_context;
static cpu_system_options_t system_options;
static cpu_system_snapshot_t system_snapshot;

static void hline_at(int y, int width);

static int read_cpu_total(unsigned long long *out)
{
    FILE *f = fopen("/proc/stat", "r");
    char line[512];
    unsigned long long v[10] = {0};
    int n, i;
    if (!f) return -1;
    if (!fgets(line, sizeof(line), f)) { fclose(f); return -1; }
    fclose(f);
    n = sscanf(line, "cpu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
               &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]);
    if (n < 4) return -1;
    *out = 0;
    for (i = 0; i < n && i < 8; ++i) *out += v[i];
    return 0;
}

static void read_memory(void)
{
    if (system_snapshot.memory.metric.status == CPU_TELEMETRY_OK ||
        system_snapshot.memory.metric.status == CPU_TELEMETRY_PARTIAL) {
        mem_total_kb = (unsigned long long)(system_snapshot.memory.total_bytes / 1024ULL);
        mem_available_kb = (unsigned long long)(system_snapshot.memory.available_bytes / 1024ULL);
    } else {
        mem_total_kb = mem_available_kb = 0;
    }
    if (system_snapshot.swap.metric.status == CPU_TELEMETRY_OK) {
        swap_total_kb = (unsigned long long)(system_snapshot.swap.total_bytes / 1024ULL);
        swap_free_kb = (unsigned long long)(system_snapshot.swap.free_bytes / 1024ULL);
    } else {
        swap_total_kb = swap_free_kb = 0;
    }
}

static double update_process_sample(pid_t pid, unsigned long long starttime,
                                     unsigned long long ticks,
                                     unsigned long long total_ticks)
{
    size_t start = (size_t)((unsigned long)pid % SAMPLE_CACHE_SIZE);
    size_t slot_index = SAMPLE_CACHE_SIZE;
    size_t i;
    double usage = 0.0;

    if (total_ticks == 0) return 0.0;

    for (i = 0; i < SAMPLE_CACHE_SIZE; ++i) {
        size_t index = (start + i) % SAMPLE_CACHE_SIZE;
        ProcSample *sample = &sample_cache[index];
        if (!sample->used) {
            slot_index = index;
            break;
        }
        if (sample->pid == pid) {
            if (sample->starttime == starttime &&
                total_ticks > sample->total_ticks && ticks >= sample->ticks) {
                unsigned long long interval = total_ticks - sample->total_ticks;
                usage = 100.0 * (double)(ticks - sample->ticks) *
                        (double)online_cpus / (double)interval;
            }
            sample->starttime = starttime;
            sample->ticks = ticks;
            sample->total_ticks = total_ticks;
            return usage;
        }
    }

    if (slot_index == SAMPLE_CACHE_SIZE) {
        slot_index = sample_cursor++ % SAMPLE_CACHE_SIZE;
    }
    sample_cache[slot_index].pid = pid;
    sample_cache[slot_index].starttime = starttime;
    sample_cache[slot_index].ticks = ticks;
    sample_cache[slot_index].total_ticks = total_ticks;
    sample_cache[slot_index].used = 1;
    return usage;
}

static int read_process(pid_t pid, Proc *p, unsigned long long total_ticks)
{
    char path[64], line[4096], *right, *save = NULL;
    const char *tok;
    FILE *f;
    unsigned long long utime = 0, stime = 0, start = 0;
    long rss_pages = 0;
    int field = 3;
    const struct passwd *pw;

    snprintf(path, sizeof(path), "/proc/%ld/stat", (long)pid);
    f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(line, sizeof(line), f)) { fclose(f); return -1; }
    fclose(f);

    right = strrchr(line, ')');
    if (!right || right[1] != ' ') return -1;
    memset(p, 0, sizeof(*p));
    p->pid = pid;
    tok = strtok_r(right + 2, " ", &save);
    while (tok) {
        switch (field) {
        case 3: p->state = tok[0]; break;
        case 4: p->ppid = (pid_t)strtol(tok, NULL, 10); break;
        case 14: utime = strtoull(tok, NULL, 10); break;
        case 15: stime = strtoull(tok, NULL, 10); break;
        case 22: start = strtoull(tok, NULL, 10); break;
        case 24: rss_pages = strtol(tok, NULL, 10); break;
        default: break;
        }
        ++field;
        tok = strtok_r(NULL, " ", &save);
    }
    if (field < 25) return -1;
    p->ticks = utime + stime;
    p->starttime = start;
    p->rss_kb = rss_pages > 0 ? (long)((double)rss_pages * (double)sysconf(_SC_PAGESIZE) / 1024.0) : 0;
    p->cpu = update_process_sample(pid, p->starttime, p->ticks, total_ticks);
    if (mem_total_kb > 0) p->mem = 100.0 * (double)p->rss_kb / (double)mem_total_kb;

    snprintf(path, sizeof(path), "/proc/%ld/status", (long)pid);
    f = fopen(path, "r");
    if (f) {
        uid_t uid = (uid_t)-1;
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "Uid:", 4) == 0) {
                unsigned long value;
                if (sscanf(line + 4, "%lu", &value) == 1) uid = (uid_t)value;
                break;
            }
        }
        fclose(f);
        p->uid = uid;
    } else p->uid = (uid_t)-1;
    pw = getpwuid(p->uid);
    snprintf(p->user, sizeof(p->user), "%s", pw ? pw->pw_name : "?");
    {
        size_t j;
        for (j = 0; p->user[j] != '\0'; ++j) {
            unsigned char ch = (unsigned char)p->user[j];
            if (ch < 32 || ch == 127) p->user[j] = '?';
        }
    }

    snprintf(path, sizeof(path), "/proc/%ld/comm", (long)pid);
    f = fopen(path, "r");
    if (f) {
        if (fgets(p->command, sizeof(p->command), f))
            p->command[strcspn(p->command, "\n")] = '\0';
        fclose(f);
    }
    if (!p->command[0]) snprintf(p->command, sizeof(p->command), "[process]");
    snprintf(path, sizeof(path), "/proc/%ld/cmdline", (long)pid);
    f = fopen(path, "r");
    if (f) {
        size_t used = fread(p->command, 1, sizeof(p->command) - 1, f);
        fclose(f);
        if (used > 0) {
            size_t j;
            for (j = 0; j < used; ++j)
                if (p->command[j] == '\0') p->command[j] = ' ';
            while (used > 0 && p->command[used - 1] == ' ') --used;
            p->command[used] = '\0';
        }
    }
    {
        size_t j;
        for (j = 0; p->command[j] != '\0'; ++j) {
            unsigned char ch = (unsigned char)p->command[j];
            if (ch < 32 || ch == 127) p->command[j] = ' ';
        }
    }
    return 0;
}

static int cmp_proc(const void *a, const void *b)
{
    const Proc *x = (const Proc *)a, *y = (const Proc *)b;
    if (sort_mode == 1) return (x->mem < y->mem) - (x->mem > y->mem);
    if (sort_mode == 2) return (x->pid > y->pid) - (x->pid < y->pid);
    return (x->cpu < y->cpu) - (x->cpu > y->cpu);
}

static void collect(void)
{
    DIR *dir = opendir("/proc");
    const struct dirent *entry;
    unsigned long long total = 0;
    int total_valid = read_cpu_total(&total) == 0;
    size_t n = 0;
    (void)cpu_system_collect(&system_context, &system_options, &system_snapshot);
    read_memory();
    if (!dir) return;
    while ((entry = readdir(dir)) != NULL && n < MAX_ROWS) {
        char *end;
        long value;
        Proc p;
        if (!isdigit((unsigned char)entry->d_name[0])) continue;
        errno = 0; value = strtol(entry->d_name, &end, 10);
        if (errno || *end || value <= 0 || value > INT_MAX) continue;
        if (read_process((pid_t)value, &p, total_valid ? total : 0) == 0) rows[n++] = p;
    }
    closedir(dir);
    row_count = n;
    qsort(rows, row_count, sizeof(rows[0]), cmp_proc);
}

static int matches(const Proc *p)
{
    char pid[24];
    if (!filter_text[0]) return 1;
    snprintf(pid, sizeof(pid), "%ld", (long)p->pid);
    return strstr(p->command, filter_text) || strstr(p->user, filter_text) ||
           strstr(pid, filter_text);
}

static void format_rate(double bytes_per_second, char *out, size_t size)
{
    const char *units[] = {"B/s", "KiB/s", "MiB/s", "GiB/s"};
    int unit = 0;
    while (bytes_per_second >= 1024.0 && unit < 3) {
        bytes_per_second /= 1024.0;
        ++unit;
    }
    snprintf(out, size, "%.1f %s", bytes_per_second, units[unit]);
}

static void draw(void)
{
    int h, w, y = 9, visible, index = 0, shown = 0;
    double load1 = system_snapshot.load.average_1m;
    double load5 = system_snapshot.load.average_5m;
    double load15 = system_snapshot.load.average_15m;
    double net_rx = 0, net_tx = 0, disk_read = 0, disk_write = 0;
    char cpu_line[1024], net_rx_text[32], net_tx_text[32];
    char disk_read_text[32], disk_write_text[32];
    size_t i, used = 0;
    getmaxyx(stdscr, h, w);
    erase();
    mvprintw(0, 0, "CPU READER PRO  |  Linux process monitor");
    if (system_snapshot.cpu_metric.status == CPU_TELEMETRY_OK &&
        system_snapshot.load.metric.status == CPU_TELEMETRY_OK)
        mvprintw(1, 0, "CPU: %.1f%%  Load: %.2f %.2f %.2f  Processes: %lu",
                 system_snapshot.cpu_metric.value, load1, load5, load15,
                 (unsigned long)row_count);
    else if (system_snapshot.cpu_metric.status == CPU_TELEMETRY_OK)
        mvprintw(1, 0, "CPU: %.1f%%  Load: unavailable  Processes: %lu",
                 system_snapshot.cpu_metric.value, (unsigned long)row_count);
    else
        mvprintw(1, 0, "CPU: baseline/unavailable  Load: unavailable  Processes: %lu",
                 (unsigned long)row_count);
    mvprintw(2, 0, "Sort: %s  Filter: %s",
             sort_mode == 1 ? "MEM" : sort_mode == 2 ? "PID" : "CPU",
             filter_text[0] ? filter_text : "(none)");
    if (system_snapshot.memory.metric.status == CPU_TELEMETRY_OK ||
        system_snapshot.memory.metric.status == CPU_TELEMETRY_PARTIAL) {
        char ram_bar[11], swap_bar[11];
        int ram_fill = (int)(system_snapshot.memory.used_percent / 10.0);
        int swap_fill = system_snapshot.swap.metric.status == CPU_TELEMETRY_OK
                            ? (int)(system_snapshot.swap.used_percent / 10.0) : 0;
        size_t k;
        if (ram_fill < 0) ram_fill = 0; if (ram_fill > 10) ram_fill = 10;
        if (swap_fill < 0) swap_fill = 0; if (swap_fill > 10) swap_fill = 10;
        for (k = 0; k < 10; ++k) { ram_bar[k] = k < (size_t)ram_fill ? '=' : '.'; swap_bar[k] = k < (size_t)swap_fill ? '=' : '.'; }
        ram_bar[10] = '\0'; swap_bar[10] = '\0';
        if (system_snapshot.swap.metric.status == CPU_TELEMETRY_OK)
            mvprintw(3, 0, "RAM [%s] %5.1f%%  Swap [%s] %5.1f%%",
                     ram_bar, system_snapshot.memory.used_percent,
                     swap_bar, system_snapshot.swap.used_percent);
        else
            mvprintw(3, 0, "RAM [%s] %5.1f%%  Swap unavailable",
                     ram_bar, system_snapshot.memory.used_percent);
    } else {
        mvprintw(3, 0, "RAM unavailable  Swap unavailable");
    }

    cpu_line[0] = '\0';
    used = (size_t)snprintf(cpu_line, sizeof(cpu_line), "Per-CPU:");
    for (i = 0; i < system_snapshot.cpu_count && used < sizeof(cpu_line); ++i) {
        int written, fill = 0;
        char bar[11];
        size_t k;
        if (system_snapshot.cpus[i].usage.status == CPU_TELEMETRY_OK) {
            fill = (int)(system_snapshot.cpus[i].usage.value / 10.0);
            if (fill < 0) fill = 0; if (fill > 10) fill = 10;
            for (k = 0; k < 10; ++k) bar[k] = k < (size_t)fill ? '=' : '.';
            bar[10] = '\0';
            written = snprintf(cpu_line + used, sizeof(cpu_line) - used,
                               " CPU%u [%s] %3.0f%%", system_snapshot.cpus[i].id,
                               bar, system_snapshot.cpus[i].usage.value);
        } else {
            for (k = 0; k < 10; ++k) bar[k] = '.';
            bar[10] = '\0';
            written = snprintf(cpu_line + used, sizeof(cpu_line) - used,
                               " CPU%u [%s] --", system_snapshot.cpus[i].id, bar);
        }
        if (written < 0 || (size_t)written >= sizeof(cpu_line) - used) break;
        used += (size_t)written;
    }
    mvaddnstr(4, 0, cpu_line, w > 1 ? w - 1 : 0);

    for (i = 0; i < system_snapshot.network_count; ++i) {
        net_rx += system_snapshot.network[i].rx_bytes_per_second;
        net_tx += system_snapshot.network[i].tx_bytes_per_second;
    }
    for (i = 0; i < system_snapshot.block_count; ++i) {
        disk_read += system_snapshot.blocks[i].read_bytes_per_second;
        disk_write += system_snapshot.blocks[i].written_bytes_per_second;
    }
    format_rate(net_rx, net_rx_text, sizeof(net_rx_text));
    format_rate(net_tx, net_tx_text, sizeof(net_tx_text));
    format_rate(disk_read, disk_read_text, sizeof(disk_read_text));
    format_rate(disk_write, disk_write_text, sizeof(disk_write_text));
    if (system_snapshot.temperature.status == CPU_TELEMETRY_OK)
        mvprintw(5, 0, "Temp: %.1f C  Net RX/TX: %s / %s  Block R/W: %s / %s",
                 system_snapshot.temperature.value, net_rx_text, net_tx_text,
                 disk_read_text, disk_write_text);
    else
        mvprintw(5, 0, "Temp: unavailable  Net RX/TX: %s / %s  Block R/W: %s / %s",
                 net_rx_text, net_tx_text, disk_read_text, disk_write_text);

    if (system_snapshot.psi_cpu.metric.status == CPU_TELEMETRY_OK &&
        system_snapshot.psi_memory.metric.status == CPU_TELEMETRY_OK &&
        system_snapshot.psi_io.metric.status == CPU_TELEMETRY_OK)
        mvprintw(6, 0, "PSI avg10 CPU %.2f%%  MEM %.2f%%  IO %.2f%%",
                 system_snapshot.psi_cpu.avg10, system_snapshot.psi_memory.avg10,
                 system_snapshot.psi_io.avg10);
    else
        mvprintw(6, 0, "PSI: indisponível ou parcialmente suportado pelo kernel");

    mvprintw(7, 0, "%-7s %-8s %1s %6s %6s %8s %7s %s",
             "PID", "USER", "S", "CPU%", "MEM%", "RSS(MB)", "PPID", "COMMAND");
    hline_at(8, w);
    visible = h - 12;
    if (visible < 1) visible = 1;
    for (i = 0; i < row_count && y < h - 3; ++i) {
        if (!matches(&rows[i])) continue;
        if (index++ < first_row) continue;
        if (shown >= visible) break;
        y = 9 + shown;
        if (index - 1 == selected) attron(A_REVERSE);
        mvprintw(y, 0, "%-7ld %-8.8s %1c %6.1f %6.1f %8.1f %7ld ",
                 (long)rows[i].pid, rows[i].user, rows[i].state,
                 rows[i].cpu, rows[i].mem, (double)rows[i].rss_kb / 1024.0,
                 (long)rows[i].ppid);
        if (w > 62) mvaddnstr(y, 59, rows[i].command, w - 60);
        if (index - 1 == selected) attroff(A_REVERSE);
        ++shown;
    }
    mvhline(h - 2, 0, ACS_HLINE, w);
    mvprintw(h - 1, 0, "F6 Sort  / Filter  F9 TERM  F10/q Quit  ↑↓ Select  |  %d/%lu",
             selected + 1, (unsigned long)row_count);
    refresh();
}

static void hline_at(int y, int width)
{
    if (width > 0) mvhline(y, 0, ACS_HLINE, width);
}

static Proc *selected_process(void)
{
    int index = 0;
    for (size_t i = 0; i < row_count; ++i) {
        if (!matches(&rows[i])) continue;
        if (index++ == selected) return &rows[i];
    }
    return NULL;
}

static void prompt_filter(void)
{
    int h, w, c, n = 0;
    char value[sizeof(filter_text)] = {0};
    getmaxyx(stdscr, h, w);
    echo(); curs_set(1);
    mvprintw(h - 1, 0, "Filter: ");
    while ((c = getch()) != '\n' && c != KEY_ENTER && c != 27) {
        if (c == KEY_BACKSPACE || c == 127 || c == 8) { if (n) value[--n] = '\0'; }
        else if (isprint(c) && n < (int)sizeof(value) - 1) value[n++] = (char)c;
        move(h - 1, 8); clrtoeol(); addnstr(value, w - 9); refresh();
    }
    if (c != 27) snprintf(filter_text, sizeof(filter_text), "%s", value);
    noecho(); curs_set(0); selected = first_row = 0;
}

static void terminate_selected(void)
{
    Proc *p = selected_process();
    char path[64], line[4096], *right;
    FILE *f;
    unsigned long long start = 0;
    int field = 3, ch;
    char *save = NULL;
    const char *tok;
    if (!p) return;
    echo(); curs_set(1);
    mvprintw(LINES - 1, 0, "Send SIGTERM to PID %ld? [y/N] ", (long)p->pid);
    ch = getch();
    noecho(); curs_set(0);
    if (ch != 'y' && ch != 'Y') return;

    /* Guard against PID reuse between collection and the signal operation. */
    snprintf(path, sizeof(path), "/proc/%ld/stat", (long)p->pid);
    f = fopen(path, "r");
    if (!f || !fgets(line, sizeof(line), f)) { if (f) fclose(f); return; }
    fclose(f);
    right = strrchr(line, ')');
    if (!right || right[1] != ' ') return;
    tok = strtok_r(right + 2, " ", &save);
    while (tok) {
        if (field == 22) { start = strtoull(tok, NULL, 10); break; }
        ++field; tok = strtok_r(NULL, " ", &save);
    }
    if (start != p->starttime) return;
    if (kill(p->pid, SIGTERM) != 0)
        mvprintw(LINES - 1, 0, "kill(%ld): %s", (long)p->pid, strerror(errno));
    else mvprintw(LINES - 1, 0, "SIGTERM enviado ao PID %ld", (long)p->pid);
    refresh(); napms(900);
}

int main(void)
{
    (void)cpu_system_context_init(&system_context);
    cpu_system_options_init(&system_options);
    online_cpus = sysconf(_SC_NPROCESSORS_ONLN);
    if (online_cpus < 1) online_cpus = 1;
    initscr(); cbreak(); noecho(); keypad(stdscr, TRUE); curs_set(0);
    timeout(REFRESH_MS);
    while (1) {
        int key;
        collect();
        if (selected >= (int)row_count) selected = row_count ? (int)row_count - 1 : 0;
        draw();
        key = getch();
        if (key == 'q' || key == KEY_F(10)) break;
        if (key == KEY_DOWN) { ++selected; if (selected >= first_row + LINES - 12) ++first_row; }
        else if (key == KEY_UP) { if (selected > 0) --selected; if (first_row > 0 && selected < first_row) --first_row; }
        else if (key == KEY_F(6)) sort_mode = (sort_mode + 1) % 3;
        else if (key == '/') prompt_filter();
        else if (key == KEY_F(9)) terminate_selected();
    }
    endwin();
    cpu_system_context_cleanup(&system_context);
    return 0;
}
