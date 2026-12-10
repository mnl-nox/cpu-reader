#define _POSIX_C_SOURCE 200809L
#include <ncurses.h>
#include "cpu_system_telemetry.h"
#include "cpu_process.h"
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_ROWS CPU_PROCESS_DEFAULT_LIMIT
#define REFRESH_MS 1000

typedef cpu_process_entry_t Proc;

static Proc *rows;
static size_t row_count;
static int sort_mode;
static int selected;
static int first_row;
static char filter_text[96];
static cpu_system_context_t system_context;
static cpu_system_options_t system_options;
static cpu_system_snapshot_t system_snapshot;
static cpu_process_context_t *process_context;
static cpu_process_options_t process_options;
static cpu_process_snapshot_t process_snapshot;

static void hline_at(int y, int width);

static int cmp_proc(const void *a, const void *b)
{
    const Proc *x = (const Proc *)a, *y = (const Proc *)b;
    if (sort_mode == 1)
        return (x->memory_percent < y->memory_percent) -
               (x->memory_percent > y->memory_percent);
    if (sort_mode == 2)
        return (x->pid > y->pid) - (x->pid < y->pid);
    return (x->cpu_percent < y->cpu_percent) -
           (x->cpu_percent > y->cpu_percent);
}

static void collect(void)
{
    cpu_process_snapshot_destroy(&process_snapshot);
    (void)cpu_system_collect(&system_context, &system_options, &system_snapshot);
    if (cpu_process_collect(process_context, &process_options, &process_snapshot) != 0) {
        rows = NULL;
        row_count = 0;
        return;
    }
    rows = process_snapshot.processes;
    row_count = process_snapshot.process_count;
    qsort(rows, row_count, sizeof(rows[0]), cmp_proc);
}

static int matches(const Proc *p)
{
    char pid[24];
    if (!filter_text[0]) return 1;
    snprintf(pid, sizeof(pid), "%ld", (long)p->pid);
    return strstr(p->command, filter_text) || strstr(p->user, filter_text) ||
           strstr(pid, filter_text) || strstr(p->name, filter_text);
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
        if (ram_fill < 0) ram_fill = 0;
        if (ram_fill > 10) ram_fill = 10;
        if (swap_fill < 0) swap_fill = 0;
        if (swap_fill > 10) swap_fill = 10;
        for (k = 0; k < 10; ++k) {
            ram_bar[k] = k < (size_t)ram_fill ? '=' : '.';
            swap_bar[k] = k < (size_t)swap_fill ? '=' : '.';
        }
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
        int written;
        char bar[11];
        size_t k;
        if (system_snapshot.cpus[i].usage.status == CPU_TELEMETRY_OK) {
            int fill = (int)(system_snapshot.cpus[i].usage.value / 10.0);
            if (fill < 0) fill = 0;
            if (fill > 10) fill = 10;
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
                 rows[i].cpu_percent, rows[i].memory_percent, (double)rows[i].rss_bytes / 1048576.0,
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
    cpu_process_error_t error;
    int ch;
    if (!p) return;
    echo(); curs_set(1);
    mvprintw(LINES - 1, 0, "Send SIGTERM to PID %ld (%s)? [y/N] ",
             (long)p->pid, p->name);
    ch = getch();
    noecho(); curs_set(0);
    if (ch != 'y' && ch != 'Y') return;
    if (cpu_process_send_signal(p->pid, p->starttime_ticks, SIGTERM, &error) != 0)
        mvprintw(LINES - 1, 0, "SIGTERM PID %ld: %s", (long)p->pid, error.message);
    else
        mvprintw(LINES - 1, 0, "SIGTERM enviado ao PID %ld", (long)p->pid);
    refresh(); napms(900);
}

int main(void)
{
    (void)cpu_system_context_init(&system_context);
    cpu_system_options_init(&system_options);
    process_context = cpu_process_context_create();
    if (!process_context) {
        fprintf(stderr, "process context: %s\n", strerror(errno));
        return 1;
    }
    cpu_process_options_init(&process_options);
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
    cpu_process_snapshot_destroy(&process_snapshot);
    cpu_process_context_destroy(process_context);
    cpu_system_context_cleanup(&system_context);
    return 0;
}
