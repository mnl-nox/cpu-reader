#define _POSIX_C_SOURCE 200809L
#include <ncurses.h>
#include "cpu_system_telemetry.h"
#include "cpu_process.h"
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <limits.h>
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
static int thread_mode;
static int columns_mode;
static char filter_text[96];
static cpu_system_context_t system_context;
static cpu_system_options_t system_options;
static cpu_system_snapshot_t system_snapshot;
static cpu_process_context_t *process_context;
static cpu_process_options_t process_options;
static cpu_process_snapshot_t process_snapshot;

static void hline_at(int y, int width);
static int matches(const Proc *p);

static int cmp_proc(const void *a, const void *b)
{
    const Proc *x = (const Proc *)a, *y = (const Proc *)b;
    int result = 0;
    switch (sort_mode) {
    case 1:
        result = (x->memory_percent < y->memory_percent) -
                 (x->memory_percent > y->memory_percent);
        break;
    case 2:
        result = (x->pid > y->pid) - (x->pid < y->pid);
        break;
    case 3:
        result = strcmp(x->user, y->user);
        break;
    case 4:
        result = (x->nice_value > y->nice_value) -
                 (x->nice_value < y->nice_value);
        break;
    case 5:
        result = (x->cpu_time_ticks < y->cpu_time_ticks) -
                 (x->cpu_time_ticks > y->cpu_time_ticks);
        break;
    default:
        result = (x->cpu_percent < y->cpu_percent) -
                 (x->cpu_percent > y->cpu_percent);
        break;
    }
    if (result == 0) result = (x->pid > y->pid) - (x->pid < y->pid);
    return result;
}

static void collect(void)
{
    pid_t previous_pid = 0;
    uint64_t previous_start = 0;
    int previous_index = 0;
    size_t i;

    for (i = 0; i < row_count; ++i) {
        if (!matches(&rows[i])) continue;
        if (previous_index++ == selected) {
            previous_pid = rows[i].pid;
            previous_start = rows[i].starttime_ticks;
            break;
        }
    }
    cpu_process_snapshot_destroy(&process_snapshot);
    (void)cpu_system_collect(&system_context, &system_options, &system_snapshot);
    process_options.include_threads = thread_mode;
    if (cpu_process_collect(process_context, &process_options, &process_snapshot) != 0) {
        rows = NULL;
        row_count = 0;
        selected = first_row = 0;
        return;
    }
    rows = process_snapshot.processes;
    row_count = process_snapshot.process_count;
    if (row_count > 1) qsort(rows, row_count, sizeof(rows[0]), cmp_proc);

    if (previous_pid > 0) {
        int index = 0;
        for (i = 0; i < row_count; ++i) {
            if (!matches(&rows[i])) continue;
            if (rows[i].pid == previous_pid &&
                rows[i].starttime_ticks == previous_start) {
                selected = index;
                break;
            }
            ++index;
        }
    }
}

static int matches(const Proc *p)
{
    char pid[24];
    if (!filter_text[0]) return 1;
    snprintf(pid, sizeof(pid), "%ld", (long)p->pid);
    return strstr(p->command, filter_text) || strstr(p->user, filter_text) ||
           strstr(pid, filter_text) || strstr(p->name, filter_text);
}

static size_t filtered_count(void)
{
    size_t i, count = 0;
    for (i = 0; i < row_count; ++i)
        if (matches(&rows[i])) ++count;
    return count;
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
    size_t displayed_count = filtered_count();
    getmaxyx(stdscr, h, w);
    erase();
    mvprintw(0, 0, "CPU READER PRO  |  Linux process monitor");
    if (system_snapshot.cpu_metric.status == CPU_TELEMETRY_OK &&
        system_snapshot.load.metric.status == CPU_TELEMETRY_OK)
        mvprintw(1, 0, "CPU: %.1f%%  Load: %.2f %.2f %.2f  Entries: %lu",
                 system_snapshot.cpu_metric.value, load1, load5, load15,
                 (unsigned long)displayed_count);
    else if (system_snapshot.cpu_metric.status == CPU_TELEMETRY_OK)
        mvprintw(1, 0, "CPU: %.1f%%  Load: unavailable  Processes: %lu",
                 system_snapshot.cpu_metric.value, (unsigned long)row_count);
    else
        mvprintw(1, 0, "CPU: baseline/unavailable  Load: unavailable  Processes: %lu",
                 (unsigned long)row_count);
    mvprintw(2, 0, "View: %s  Sort: %s  Columns: %s  Filter: %s",
             thread_mode ? "THREADS" : "PROCESSES",
             sort_mode == 1 ? "MEM" : sort_mode == 2 ? "PID" :
             sort_mode == 3 ? "USER" : sort_mode == 4 ? "NICE" :
             sort_mode == 5 ? "TIME" : "CPU",
             columns_mode ? "DETAIL" : "DEFAULT",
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

    if (columns_mode)
        mvprintw(7, 0, "%-7s %-8s %1s %6s %6s %8s %7s %5s %4s %10s %s",
                 "PID", "USER", "S", "CPU%", "MEM%", "RSS(MB)", "PPID",
                 "NICE", "THR", "CPU_TICKS", "COMMAND");
    else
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
        if (columns_mode) {
            mvprintw(y, 0, "%-7ld %-8.8s %1c %6.1f %6.1f %8.1f %7ld %5d %4u %10llu ",
                     (long)rows[i].pid, rows[i].user, rows[i].state,
                     rows[i].cpu_percent, rows[i].memory_percent,
                     (double)rows[i].rss_bytes / 1048576.0,
                     (long)rows[i].ppid, rows[i].nice_value,
                     rows[i].thread_count,
                     (unsigned long long)rows[i].cpu_time_ticks);
            if (w > 93) mvaddnstr(y, 92, rows[i].command, w - 93);
        } else {
            mvprintw(y, 0, "%-7ld %-8.8s %1c %6.1f %6.1f %8.1f %7ld ",
                     (long)rows[i].pid, rows[i].user, rows[i].state,
                     rows[i].cpu_percent, rows[i].memory_percent,
                     (double)rows[i].rss_bytes / 1048576.0,
                     (long)rows[i].ppid);
            if (w > 62) mvaddnstr(y, 59, rows[i].command, w - 60);
        }
        if (index - 1 == selected) attroff(A_REVERSE);
        ++shown;
    }
    mvhline(h - 2, 0, ACS_HLINE, w);
    mvprintw(h - 1, 0, "F6 Sort  t Threads  c Columns  / Filter  F7 Nice  F8 Affinity  F9 Signal  q Quit | %d/%lu",
             selected + 1, (unsigned long)displayed_count);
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
    timeout(-1); echo(); curs_set(1);
    mvprintw(h - 1, 0, "Filter: ");
    while ((c = getch()) != '\n' && c != KEY_ENTER && c != 27) {
        if (c == KEY_BACKSPACE || c == 127 || c == 8) { if (n) value[--n] = '\0'; }
        else if (isprint(c) && n < (int)sizeof(value) - 1) value[n++] = (char)c;
        move(h - 1, 8); clrtoeol(); addnstr(value, w - 9); refresh();
    }
    if (c != 27) snprintf(filter_text, sizeof(filter_text), "%s", value);
    noecho(); curs_set(0); timeout(REFRESH_MS); selected = first_row = 0;
}

static int prompt_integer(const char *label, int *value)
{
    char input[32] = {0}, *end;
    long parsed;
    int h = LINES;
    timeout(-1); echo(); curs_set(1);
    mvprintw(h - 1, 0, "%s", label);
    clrtoeol();
    if (getnstr(input, (int)sizeof(input) - 1) == ERR) {
        noecho(); curs_set(0); timeout(REFRESH_MS); return -1;
    }
    noecho(); curs_set(0); timeout(REFRESH_MS);
    if (!input[0]) return -1;
    errno = 0;
    parsed = strtol(input, &end, 10);
    if (errno || *end || parsed < INT_MIN || parsed > INT_MAX) return -1;
    *value = (int)parsed;
    return 0;
}

static int mutating_action_allowed(const Proc *p)
{
    if (!p) return 0;
    if (thread_mode) {
        mvprintw(LINES - 1, 0, "Acoes mutaveis desabilitadas no modo threads.");
        refresh(); napms(900); return 0;
    }
    return 1;
}

static void set_selected_nice(void)
{
    Proc *p = selected_process();
    cpu_process_error_t error;
    int value;
    if (!mutating_action_allowed(p)) return;
    if (prompt_integer("Novo nice (-20..19; Enter cancela): ", &value) != 0) return;
    if (value < -20 || value > 19) {
        mvprintw(LINES - 1, 0, "Nice fora do intervalo permitido.");
    } else if (cpu_process_set_nice(p->pid, p->starttime_ticks, value, &error) != 0) {
        mvprintw(LINES - 1, 0, "Nice PID %ld: %s", (long)p->pid, error.message);
    } else {
        mvprintw(LINES - 1, 0, "Nice atualizado para %d no PID %ld.", value, (long)p->pid);
    }
    refresh(); napms(900);
}

static void set_selected_affinity(void)
{
    Proc *p = selected_process();
    cpu_process_error_t error;
    unsigned int cpus[256];
    size_t count = 0;
    char input[256] = {0}, *end;
    const char *cursor;
    int h = LINES, invalid = 0;
    if (!mutating_action_allowed(p)) return;
    timeout(-1); echo(); curs_set(1);
    mvprintw(h - 1, 0, "CPU IDs separados por virgula (ex.: 0,2; Enter cancela): ");
    clrtoeol();
    if (getnstr(input, (int)sizeof(input) - 1) == ERR || !input[0]) {
        noecho(); curs_set(0); timeout(REFRESH_MS); return;
    }
    noecho(); curs_set(0); timeout(REFRESH_MS);
    cursor = input;
    while (*cursor && count < sizeof(cpus) / sizeof(cpus[0])) {
        unsigned long id;
        while (*cursor == ' ' || *cursor == '\t') ++cursor;
        errno = 0;
        id = strtoul(cursor, &end, 10);
        if (errno || end == cursor || id > UINT_MAX) { invalid = 1; break; }
        cpus[count++] = (unsigned int)id;
        cursor = end;
        while (*cursor == ' ' || *cursor == '\t') ++cursor;
        if (*cursor == ',') {
            ++cursor;
            if (!*cursor) { invalid = 1; break; }
        } else if (*cursor) { invalid = 1; break; }
    }
    if (*cursor || count == 0) invalid = 1;
    if (invalid) {
        mvprintw(LINES - 1, 0, "Lista de CPUs invalida ou excede 256 IDs.");
    } else if (cpu_process_set_affinity(p->pid, p->starttime_ticks,
                                        cpus, count, &error) != 0) {
        mvprintw(LINES - 1, 0, "Affinity PID %ld: %s", (long)p->pid, error.message);
    } else {
        mvprintw(LINES - 1, 0, "Afinidade atualizada para PID %ld.", (long)p->pid);
    }
    refresh(); napms(900);
}

static void terminate_selected(void)
{
    Proc *p = selected_process();
    cpu_process_error_t error;
    int ch, signal_number = SIGTERM;
    if (!mutating_action_allowed(p)) return;
    if (prompt_integer("Sinal: 15=TERM, 2=INT, 9=KILL [15]: ", &signal_number) != 0)
        signal_number = SIGTERM;
    if (signal_number != SIGTERM && signal_number != SIGINT &&
        signal_number != SIGKILL) {
        mvprintw(LINES - 1, 0, "Sinal nao permitido nesta interface.");
        refresh(); napms(900); return;
    }
    timeout(-1); echo(); curs_set(1);
    mvprintw(LINES - 1, 0, "Enviar sinal %d ao PID %ld (%s)? [y/N] ",
             signal_number, (long)p->pid, p->name);
    ch = getch();
    noecho(); curs_set(0); timeout(REFRESH_MS);
    if (ch != 'y' && ch != 'Y') return;
    if (cpu_process_send_signal(p->pid, p->starttime_ticks, signal_number, &error) != 0)
        mvprintw(LINES - 1, 0, "Sinal PID %ld: %s", (long)p->pid, error.message);
    else
        mvprintw(LINES - 1, 0, "Sinal %d enviado ao PID %ld", signal_number, (long)p->pid);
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
    initscr(); cbreak(); noecho(); keypad(stdscr, TRUE); curs_set(0);
    timeout(REFRESH_MS);
    while (1) {
        int key;
        size_t visible_count;
        collect();
        visible_count = filtered_count();
        if (selected >= (int)visible_count)
            selected = visible_count ? (int)visible_count - 1 : 0;
        if (first_row > selected) first_row = selected;
        draw();
        key = getch();
        if (key == 'q' || key == KEY_F(10)) break;
        if (key == KEY_DOWN) { ++selected; if (selected >= first_row + LINES - 12) ++first_row; }
        else if (key == KEY_UP) { if (selected > 0) --selected; if (first_row > 0 && selected < first_row) --first_row; }
        else if (key == KEY_F(6)) sort_mode = (sort_mode + 1) % 6;
        else if (key == 't' || key == 'T') { thread_mode = !thread_mode; selected = first_row = 0; }
        else if (key == 'c' || key == 'C') columns_mode = !columns_mode;
        else if (key == '/') prompt_filter();
        else if (key == KEY_F(7)) set_selected_nice();
        else if (key == KEY_F(8)) set_selected_affinity();
        else if (key == KEY_F(9)) terminate_selected();
    }
    endwin();
    cpu_process_snapshot_destroy(&process_snapshot);
    cpu_process_context_destroy(process_context);
    cpu_system_context_cleanup(&system_context);
    return 0;
}