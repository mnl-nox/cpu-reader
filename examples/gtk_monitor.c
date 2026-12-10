#define _POSIX_C_SOURCE 200809L
#include "cpu.h"
#include "cpu_system_telemetry.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <inttypes.h>
#include <sys/statvfs.h>

#ifndef APP_VERSION
#define APP_VERSION "0.1.0"
#endif

#define MAX_CPUS CPU_TELEMETRY_MAX_CPUS

typedef struct {
    GtkWidget *label;
    GtkWidget *bar;
} CoreRow;

typedef struct {
    GtkWidget *model, *usage_value, *usage_bar, *physical_cores;
    GtkWidget *logical_processors, *temperature, *frequency, *processes;
    GtkWidget *memory_label, *memory_bar, *swap_label, *swap_bar;
    GtkWidget *load_label, *disk_label, *network_label, *psi_label, *status;
    GtkWidget *cores_grid;
    CoreRow cores[MAX_CPUS];
    int core_count;
    cpu_system_context_t telemetry_context;
    cpu_system_options_t telemetry_options;
    cpu_system_snapshot_t telemetry;
    guint refresh_source;
} Dashboard;

static void set_value(GtkWidget *label, const char *value) {
    gtk_label_set_text(GTK_LABEL(label), value);
}

static GtkWidget *value_label(const char *initial) {
    GtkWidget *label = gtk_label_new(initial);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_widget_add_css_class(label, "title-2");
    return label;
}

static GtkWidget *card(const char *title, GtkWidget *value) {
    GtkWidget *frame = gtk_frame_new(NULL);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *heading = gtk_label_new(title);
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_widget_add_css_class(heading, "heading");
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 14);
    gtk_widget_set_margin_end(box, 14);
    gtk_box_append(GTK_BOX(box), heading);
    gtk_box_append(GTK_BOX(box), value);
    gtk_frame_set_child(GTK_FRAME(frame), box);
    return frame;
}

static void format_bytes(uint64_t bytes, char *out, size_t size) {
    const char *units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double value = (double)bytes;
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        unit++;
    }
    snprintf(out, size, "%.1f %s", value, units[unit]);
}

static void update_memory(Dashboard *d) {
    const cpu_telemetry_memory_t *m = &d->telemetry.memory;
    const cpu_telemetry_swap_t *sw = &d->telemetry.swap;
    char text[256], used_text[32], total_text[32];
    if (m->metric.status == CPU_TELEMETRY_OK || m->metric.status == CPU_TELEMETRY_PARTIAL) {
        format_bytes(m->used_bytes, used_text, sizeof(used_text));
        format_bytes(m->total_bytes, total_text, sizeof(total_text));
        snprintf(text, sizeof(text), "%.1f%% usado · %s / %s", m->used_percent, used_text, total_text);
        set_value(d->memory_label, text);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(d->memory_bar), m->used_percent / 100.0);
    } else {
        set_value(d->memory_label, "Indisponível");
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(d->memory_bar), 0.0);
    }
    if (sw->metric.status == CPU_TELEMETRY_OK) {
        format_bytes(sw->used_bytes, used_text, sizeof(used_text));
        format_bytes(sw->total_bytes, total_text, sizeof(total_text));
        snprintf(text, sizeof(text), "%.1f%% usado · %s / %s", sw->used_percent, used_text, total_text);
        set_value(d->swap_label, text);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(d->swap_bar), sw->used_percent / 100.0);
    } else {
        set_value(d->swap_label, sw->metric.status == CPU_TELEMETRY_UNAVAILABLE ? "Sem swap ou fonte indisponível" : "Indisponível");
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(d->swap_bar), 0.0);
    }
}

static void update_load(Dashboard *d) {
    char text[256];
    const cpu_telemetry_load_t *load = &d->telemetry.load;
    if (load->metric.status == CPU_TELEMETRY_OK) {
        snprintf(text, sizeof(text),
                 "1 min %.2f · 5 min %.2f · 15 min %.2f · executáveis %u/%u",
                 load->average_1m, load->average_5m, load->average_15m,
                 load->runnable_tasks, load->total_tasks);
    } else {
        snprintf(text, sizeof(text), "Load average indisponível");
    }
    set_value(d->load_label, text);
}

static uint64_t rate_to_bytes(double rate) {
    if (!isfinite(rate) || rate >= (double)UINT64_MAX) return UINT64_MAX;
    if (rate <= 0.0) return 0;
    return (uint64_t)rate;
}

static void update_disk(Dashboard *d) {
    struct statvfs fs;
    if (statvfs("/", &fs) != 0 || fs.f_blocks == 0 || fs.f_frsize == 0 ||
        (uint64_t)fs.f_blocks > UINT64_MAX / (uint64_t)fs.f_frsize ||
        (uint64_t)fs.f_bavail > UINT64_MAX / (uint64_t)fs.f_frsize) {
        set_value(d->disk_label, "Capacidade do filesystem raiz indisponível");
        return;
    }
    {
        char text[256], used_text[32], total_text[32], read_text[32], write_text[32];
        double read_rate = 0.0, write_rate = 0.0;
        size_t i;
        uint64_t total = (uint64_t)fs.f_blocks * fs.f_frsize;
        uint64_t free_bytes = (uint64_t)fs.f_bavail * fs.f_frsize;
        uint64_t used = total > free_bytes ? total - free_bytes : 0;
        format_bytes(used, used_text, sizeof(used_text));
        format_bytes(total, total_text, sizeof(total_text));
        for (i = 0; i < d->telemetry.block_count; ++i) {
            if (d->telemetry.blocks[i].metric.status == CPU_TELEMETRY_OK) {
                read_rate += d->telemetry.blocks[i].read_bytes_per_second;
                write_rate += d->telemetry.blocks[i].written_bytes_per_second;
            }
        }
        format_bytes(rate_to_bytes(read_rate), read_text, sizeof(read_text));
        format_bytes(rate_to_bytes(write_rate), write_text, sizeof(write_text));
        snprintf(text, sizeof(text), "Filesystem /: %s / %s · I/O leitura/escrita: %s/s / %s/s",
                 used_text, total_text, read_text, write_text);
        set_value(d->disk_label, text);
    }
}

static void update_network(Dashboard *d) {
    double rx = 0.0, tx = 0.0;
    char rx_text[32], tx_text[32], text[256];
    size_t i;
    if (d->telemetry.network_metric.status == CPU_TELEMETRY_UNAVAILABLE) {
        set_value(d->network_label, "Estatísticas de rede indisponíveis");
        return;
    }
    for (i = 0; i < d->telemetry.network_count; ++i) {
        if (d->telemetry.network[i].metric.status == CPU_TELEMETRY_OK) {
            rx += d->telemetry.network[i].rx_bytes_per_second;
            tx += d->telemetry.network[i].tx_bytes_per_second;
        }
    }
    format_bytes(rate_to_bytes(rx), rx_text, sizeof(rx_text));
    format_bytes(rate_to_bytes(tx), tx_text, sizeof(tx_text));
    snprintf(text, sizeof(text), "RX: %s/s · TX: %s/s · interfaces: %lu",
             rx_text, tx_text, (unsigned long)d->telemetry.network_count);
    set_value(d->network_label, text);
}

static void update_cores(Dashboard *d) {
    int i;
    char text[128];
    for (i = 0; i < d->core_count; ++i) {
        CoreRow *row = &d->cores[i];
        const cpu_telemetry_cpu_t *cpu = &d->telemetry.cpus[i];
        if (i >= (int)d->telemetry.cpu_count) {
            set_value(row->label, "Offline / indisponível");
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(row->bar), 0.0);
            gtk_progress_bar_set_text(GTK_PROGRESS_BAR(row->bar), "—");
            continue;
        }
        if (cpu->usage.status == CPU_TELEMETRY_OK) {
            if (cpu->frequency.status == CPU_TELEMETRY_OK)
                snprintf(text, sizeof(text), "CPU %u · %.1f%% · %.0f MHz", cpu->id, cpu->usage.value, cpu->frequency.value);
            else
                snprintf(text, sizeof(text), "CPU %u · %.1f%%", cpu->id, cpu->usage.value);
            set_value(row->label, text);
            snprintf(text, sizeof(text), "%.1f%%", cpu->usage.value);
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(row->bar), cpu->usage.value / 100.0);
            gtk_progress_bar_set_text(GTK_PROGRESS_BAR(row->bar), text);
        } else {
            snprintf(text, sizeof(text), "CPU %u · aguardando amostra", cpu->id);
            set_value(row->label, text);
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(row->bar), 0.0);
            gtk_progress_bar_set_text(GTK_PROGRESS_BAR(row->bar), "—");
        }
    }
}

static void sync_core_rows(Dashboard *d) {
    int count = (int)d->telemetry.cpu_count;
    int i;
    GtkWidget *child, *next;
    if (count > MAX_CPUS) count = MAX_CPUS;
    if (count == d->core_count) return;
    child = gtk_widget_get_first_child(d->cores_grid);
    while (child) {
        next = gtk_widget_get_next_sibling(child);
        gtk_grid_remove(GTK_GRID(d->cores_grid), child);
        child = next;
    }
    d->core_count = count;
    for (i = 0; i < d->core_count; ++i) {
        GtkWidget *label = gtk_label_new("Aguardando amostra");
        GtkWidget *bar = gtk_progress_bar_new();
        gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
        gtk_widget_set_hexpand(bar, TRUE);
        gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(bar), TRUE);
        d->cores[i].label = label;
        d->cores[i].bar = bar;
        gtk_grid_attach(GTK_GRID(d->cores_grid), label, 0, i, 1, 1);
        gtk_grid_attach(GTK_GRID(d->cores_grid), bar, 1, i, 1, 1);
    }
    if (d->core_count == 0)
        gtk_grid_attach(GTK_GRID(d->cores_grid),
                        gtk_label_new("Núcleos indisponíveis em /proc/stat"),
                        0, 0, 2, 1);
}

static void update_dashboard(Dashboard *d) {
    cpu_info_t *info;
    char text[320];
    (void)cpu_system_collect(&d->telemetry_context, &d->telemetry_options, &d->telemetry);
    sync_core_rows(d);
    info = cpu_get_info();
    if (info) {
        set_value(d->model, info->model[0] ? info->model : "Modelo indisponível");
        if (info->physical_cores > 0) snprintf(text, sizeof(text), "%d", info->physical_cores);
        else snprintf(text, sizeof(text), "Indisponível");
        set_value(d->physical_cores, text);
        if (info->logical_processors > 0) snprintf(text, sizeof(text), "%d", info->logical_processors);
        else snprintf(text, sizeof(text), "Indisponível");
        set_value(d->logical_processors, text);
        if (info->active_processes >= 0) snprintf(text, sizeof(text), "%d", info->active_processes);
        else snprintf(text, sizeof(text), "Indisponível");
        set_value(d->processes, text);
        cpu_free_info(info);
    } else {
        snprintf(text, sizeof(text), "Falha ao consultar CPU: %s", cpu_get_last_error());
        set_value(d->model, text);
    }
    if (d->telemetry.temperature.status == CPU_TELEMETRY_OK)
        snprintf(text, sizeof(text), "%.1f °C", d->telemetry.temperature.value);
    else snprintf(text, sizeof(text), "Indisponível (sensor/driver não exposto)");
    set_value(d->temperature, text);
    if (d->telemetry.cpu_count > 0 &&
        d->telemetry.cpus[0].frequency.status == CPU_TELEMETRY_OK)
        snprintf(text, sizeof(text), "%.0f MHz", d->telemetry.cpus[0].frequency.value);
    else snprintf(text, sizeof(text), "Indisponível por CPU");
    set_value(d->frequency, text);

    update_cores(d);
    update_memory(d);
    update_load(d);
    update_disk(d);
    update_network(d);
    if (d->psi_label) {
        if (d->telemetry.psi_cpu.metric.status == CPU_TELEMETRY_OK &&
            d->telemetry.psi_memory.metric.status == CPU_TELEMETRY_OK &&
            d->telemetry.psi_io.metric.status == CPU_TELEMETRY_OK)
            snprintf(text, sizeof(text), "PSI avg10 · CPU %.2f%% · Memória %.2f%% · I/O %.2f%%",
                     d->telemetry.psi_cpu.avg10, d->telemetry.psi_memory.avg10,
                     d->telemetry.psi_io.avg10);
        else snprintf(text, sizeof(text), "PSI parcialmente disponível ou não suportado pelo kernel");
        set_value(d->psi_label, text);
    }
    set_value(d->status, "Atualização a cada segundo · snapshots locais do kernel Linux; disponibilidade depende do kernel, driver e ambiente.");
}

static gboolean refresh_dashboard(gpointer data) {
    update_dashboard((Dashboard *)data);
    return G_SOURCE_CONTINUE;
}

static void on_shutdown(GApplication *app, gpointer data) {
    Dashboard *d = (Dashboard *)data;
    (void)app;
    if (d->refresh_source) {
        g_source_remove(d->refresh_source);
        d->refresh_source = 0;
    }
    cpu_cleanup();
    cpu_system_context_cleanup(&d->telemetry_context);
}

static void on_activate(GtkApplication *app, gpointer data) {
    Dashboard *d = (Dashboard *)data;
    GtkWidget *window = gtk_application_window_new(app);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *header = gtk_header_bar_new();
    GtkWidget *title_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *title = gtk_label_new("CPU Reader");
    GtkWidget *subtitle = gtk_label_new("Monitor de hardware e sistema Linux");
    GtkWidget *scroller = gtk_scrolled_window_new();
    GtkWidget *grid = gtk_grid_new();
    GtkWidget *usage_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *cores_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *memory_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *swap_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *system_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *status_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    gtk_window_set_title(GTK_WINDOW(window), "CPU Reader");
    gtk_window_set_default_size(GTK_WINDOW(window), 900, 760);
    gtk_window_set_child(GTK_WINDOW(window), root);
    gtk_widget_add_css_class(title, "title-2");
    gtk_widget_add_css_class(subtitle, "dim-label");
    gtk_box_append(GTK_BOX(title_box), title);
    gtk_box_append(GTK_BOX(title_box), subtitle);
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header), title_box);
    gtk_box_append(GTK_BOX(root), header);

    gtk_widget_set_vexpand(scroller, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), grid);
    gtk_box_append(GTK_BOX(root), scroller);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_widget_set_margin_top(grid, 16);
    gtk_widget_set_margin_bottom(grid, 16);
    gtk_widget_set_margin_start(grid, 16);
    gtk_widget_set_margin_end(grid, 16);

    d->model = gtk_label_new("Consultando…");
    gtk_label_set_xalign(GTK_LABEL(d->model), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(d->model), TRUE);
    gtk_grid_attach(GTK_GRID(grid), card("PROCESSADOR", d->model), 0, 0, 2, 1);

    d->usage_value = value_label("Aguardando amostra");
    d->usage_bar = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(d->usage_bar), TRUE);
    gtk_widget_set_hexpand(d->usage_bar, TRUE);
    gtk_box_append(GTK_BOX(usage_box), d->usage_value);
    gtk_box_append(GTK_BOX(usage_box), d->usage_bar);
    gtk_grid_attach(GTK_GRID(grid), card("USO TOTAL DA CPU", usage_box), 0, 1, 2, 1);

    d->physical_cores = value_label("—");
    d->logical_processors = value_label("—");
    d->processes = value_label("—");
    GtkWidget *topology = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(topology), 6);
    gtk_grid_set_column_spacing(GTK_GRID(topology), 18);
    gtk_grid_attach(GTK_GRID(topology), gtk_label_new("Núcleos físicos"), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(topology), d->physical_cores, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(topology), gtk_label_new("Processadores lógicos"), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(topology), d->logical_processors, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(topology), gtk_label_new("Processos executáveis"), 0, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(topology), d->processes, 1, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), card("TOPOLOGIA", topology), 0, 2, 1, 1);

    d->temperature = value_label("—");
    d->frequency = value_label("—");
    GtkWidget *sensor_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(sensor_box), gtk_label_new("Temperatura"));
    gtk_box_append(GTK_BOX(sensor_box), d->temperature);
    gtk_box_append(GTK_BOX(sensor_box), gtk_label_new("Frequência atual"));
    gtk_box_append(GTK_BOX(sensor_box), d->frequency);
    gtk_grid_attach(GTK_GRID(grid), card("SENSORES DA CPU", sensor_box), 1, 2, 1, 1);

    d->cores_grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(d->cores_grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(d->cores_grid), 10);
    gtk_widget_set_hexpand(d->cores_grid, TRUE);
    gtk_box_append(GTK_BOX(cores_box), d->cores_grid);
    gtk_grid_attach(GTK_GRID(grid), card("UTILIZAÇÃO POR NÚCLEO LÓGICO", cores_box), 0, 3, 2, 1);

    d->memory_label = gtk_label_new("Consultando…");
    d->memory_bar = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(d->memory_bar), TRUE);
    gtk_box_append(GTK_BOX(memory_box), d->memory_label);
    gtk_box_append(GTK_BOX(memory_box), d->memory_bar);
    gtk_grid_attach(GTK_GRID(grid), card("MEMÓRIA RAM", memory_box), 0, 4, 1, 1);

    d->swap_label = gtk_label_new("Consultando…");
    d->swap_bar = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(d->swap_bar), TRUE);
    gtk_box_append(GTK_BOX(swap_box), d->swap_label);
    gtk_box_append(GTK_BOX(swap_box), d->swap_bar);
    gtk_grid_attach(GTK_GRID(grid), card("SWAP", swap_box), 1, 4, 1, 1);

    d->load_label = gtk_label_new("Consultando…");
    d->disk_label = gtk_label_new("Consultando…");
    d->network_label = gtk_label_new("Consultando…");
    gtk_label_set_xalign(GTK_LABEL(d->load_label), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(d->disk_label), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(d->network_label), 0.0f);
    gtk_box_append(GTK_BOX(system_box), d->load_label);
    gtk_box_append(GTK_BOX(system_box), d->disk_label);
    gtk_box_append(GTK_BOX(system_box), d->network_label);
    d->psi_label = gtk_label_new("Consultando PSI…");
    gtk_label_set_xalign(GTK_LABEL(d->psi_label), 0.0f);
    gtk_box_append(GTK_BOX(system_box), d->psi_label);
    gtk_grid_attach(GTK_GRID(grid), card("SISTEMA", system_box), 0, 5, 2, 1);

    (void)cpu_system_collect(&d->telemetry_context, &d->telemetry_options, &d->telemetry);
    d->core_count = -1;
    sync_core_rows(d);

    GtkWidget *separator = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_box_append(GTK_BOX(root), separator);
    gtk_widget_set_margin_top(status_box, 8);
    gtk_widget_set_margin_bottom(status_box, 10);
    gtk_widget_set_margin_start(status_box, 16);
    gtk_widget_set_margin_end(status_box, 16);
    d->status = gtk_label_new("Inicializando…");
    gtk_label_set_xalign(GTK_LABEL(d->status), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(d->status), TRUE);
    gtk_widget_add_css_class(d->status, "dim-label");
    gtk_box_append(GTK_BOX(status_box), d->status);
    gtk_box_append(GTK_BOX(root), status_box);

    update_dashboard(d);
    d->refresh_source = g_timeout_add_seconds(1, refresh_dashboard, d);
    gtk_window_present(GTK_WINDOW(window));
}

int main(int argc, char **argv) {
    GtkApplication *app;
    Dashboard dashboard = {0};
    int result;
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("CPU Reader %s\n", APP_VERSION);
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        printf("Uso: cpu-reader [--version|--help]\n");
        return 0;
    }
    (void)cpu_system_context_init(&dashboard.telemetry_context);
    cpu_system_options_init(&dashboard.telemetry_options);
    if (cpu_init() != 0) {
        fprintf(stderr, "CPU Reader: não foi possível inicializar a biblioteca.\n");
        return 1;
    }
    app = gtk_application_new("io.github.mnl_nox.CPUReader", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), &dashboard);
    g_signal_connect(app, "shutdown", G_CALLBACK(on_shutdown), &dashboard);
    result = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return result;
}
