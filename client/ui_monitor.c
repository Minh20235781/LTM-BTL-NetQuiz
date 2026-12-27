#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include "ui_room_rpc.h"

typedef struct {
    ClientSession *session;
    GtkEntry *filters[5];
    GtkWidget *rows, *notice, *next, *prev;
    GPtrArray *cursors;
    unsigned page;
} LogView;

static void sync_logs(gpointer data, char **fields) {
    LogView *view = data;
    if (!fields || g_strv_length(fields) % 7) return;
    unsigned page = view->page;
    g_ptr_array_set_size(view->cursors, page);
    ui_clear_box(view->rows);
    const char *last_id = NULL;
    for (char **r = fields; *r; r += 7) {
        GtkWidget *card = ui_dashboard_card();
        gtk_widget_set_name(card, "log-entry");
        g_autofree char *title = g_strdup_printf("%s   ·   %s   ·   %s", r[1], r[4], r[5]);
        g_autofree char *info = g_strdup_printf("%s   ·   %s   ·   %s", *r[2] ? r[2] : "Chưa đăng nhập", r[3], r[6]);
        gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(title, "card-title"));
        gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(info, "muted"));
        gtk_container_add(GTK_CONTAINER(view->rows), card);
        last_id = r[0];
    }
    gtk_widget_show_all(view->rows);
    if (last_id) g_ptr_array_add(view->cursors, g_strdup(last_id));
    unsigned count = g_strv_length(fields) / 7;
    g_autofree char *label = g_strdup_printf("Trang %u · %u bản ghi", page + 1, count);
    gtk_label_set_text(GTK_LABEL(view->notice), count ? label : "Không có bản ghi phù hợp.");
    gtk_widget_set_sensitive(view->prev, page > 0);
    gtk_widget_set_sensitive(view->next, count == 20);
}

static void load_logs(GtkButton *button, gpointer data) {
    LogView *view = data;
    unsigned page = 0;
    if (GTK_WIDGET(button) == view->next) page = view->page + 1;
    if (GTK_WIDGET(button) == view->prev && view->page) page = view->page - 1;
    const char *args[6];
    for (int i = 0; i < 5; i++) args[i] = gtk_entry_get_text(view->filters[i]);
    args[5] = page ? g_ptr_array_index(view->cursors, page - 1) : "0";
    g_auto(GStrv) fields = NULL;
    const char *error = ui_query(GTK_WIDGET(button), view->session, REQ_ADM_VIEW_LOGS,
                                 RES_ADM_VIEW_LOGS, args, 6, &fields);
    if (error || g_strv_length(fields) % 7) {
        gtk_label_set_text(GTK_LABEL(view->notice), error ? error : "Dữ liệu nhật ký không hợp lệ.");
        return;
    }
    if (page && !fields[0]) {
        gtk_widget_set_sensitive(view->next, FALSE);
        gtk_label_set_text(GTK_LABEL(view->notice), "Đã đến trang cuối.");
        return;
    }
    view->page = page;
    ui_live_set(view->rows, args, 6, fields);
    sync_logs(view, fields);
}

static void reset_log_cursor(GtkEditable *entry, gpointer data) {
    (void)entry;
    LogView *view = data;
    gtk_widget_set_sensitive(view->next, FALSE);
    gtk_widget_set_sensitive(view->prev, FALSE);
    gtk_label_set_text(GTK_LABEL(view->notice), "Bấm Tra cứu để áp dụng bộ lọc.");
}

static void free_logs(gpointer data) {
    LogView *view = data;
    g_ptr_array_unref(view->cursors);
    g_free(view);
}

GtkWidget *ui_logs_create(ClientSession *session) {
    LogView *view = g_new0(LogView, 1);
    view->session = session;
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    view->cursors = g_ptr_array_new_with_free_func(g_free);
    g_object_set_data_full(G_OBJECT(page), "log-view", view, free_logs);
    gtk_container_add(GTK_CONTAINER(page), ui_dashboard_label("Nhật ký hoạt động", "page-title"));
    const char *names[] = {"Từ ngày YYYY-MM-DD", "Đến ngày YYYY-MM-DD", "Tài khoản", "Hành động (LOGIN)", "Kết quả (OK)"};
    GtkWidget *line = NULL;
    for (int i = 0; i < 5; i++) {
        if (i == 0 || i == 2) {
            line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            gtk_container_add(GTK_CONTAINER(page), line);
        }
        view->filters[i] = ui_filter(line, names[i], 15);
        g_signal_connect(view->filters[i], "changed", G_CALLBACK(reset_log_cursor), view);
    }
    GtkWidget *search = ui_button(line, "Tra cứu", G_CALLBACK(load_logs), view);
    gtk_widget_set_name(search, "admin-search-logs");
    view->notice = ui_dashboard_label("Đang tải nhật ký mới nhất…", "muted");
    view->rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_add(GTK_CONTAINER(page), nav);
    view->prev = ui_button(nav, "Trang trước", G_CALLBACK(load_logs), view);
    view->next = ui_button(nav, "Trang sau", G_CALLBACK(load_logs), view);
    gtk_widget_set_name(view->prev, "admin-logs-prev");
    gtk_widget_set_name(view->next, "admin-logs-next");
    gtk_widget_set_sensitive(view->prev, FALSE);
    gtk_widget_set_sensitive(view->next, FALSE);
    gtk_container_add(GTK_CONTAINER(nav), view->notice);
    gtk_container_add(GTK_CONTAINER(page), view->rows);
    const char *initial[] = {"", "", "", "", "", "0"};
    ui_live_bind(view->rows, session, REQ_ADM_VIEW_LOGS, RES_ADM_VIEW_LOGS, sync_logs, view);
    ui_live_set(view->rows, initial, 6, NULL);
    return page;
}

static void sync_stats(gpointer data, char **fields) {
    GtkWidget *grid = data;
    const char *titles[] = {"Quản trị viên", "Giảng viên", "Sinh viên", "Phiên online",
        "Phòng đang thi", "Bài nộp hôm nay", "Câu chờ duyệt"};
    ui_clear_box(grid);
    if (!fields || g_strv_length(fields) != G_N_ELEMENTS(titles)) {
        gtk_container_add(GTK_CONTAINER(grid), ui_dashboard_label("Không đọc được thống kê.", "muted"));
    } else {
        for (int i = 0; fields[i]; i++) {
            GtkWidget *card = ui_dashboard_card();
            gtk_widget_set_name(card, "stat-card");
            gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(titles[i], "muted"));
            gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(fields[i], "stat-value"));
            gtk_grid_attach(GTK_GRID(grid), card, i % 3, i / 3, 1, 1);
        }
    }
    gtk_widget_show_all(grid);
}

static void load_stats(GtkButton *button, gpointer data) {
    GtkWidget *grid = g_object_get_data(G_OBJECT(button), "stats-grid");
    g_auto(GStrv) fields = NULL;
    const char *error = ui_query(GTK_WIDGET(button), data, REQ_ADM_STATS, RES_ADM_STATS, NULL, 0, &fields);
    if (error) {
        ui_clear_box(grid);
        gtk_container_add(GTK_CONTAINER(grid), ui_dashboard_label(error, "muted"));
        gtk_widget_show_all(grid);
    } else {
        ui_live_set(grid, NULL, 0, fields);
        sync_stats(grid, fields);
    }
}

GtkWidget *ui_stats_create(ClientSession *session) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_add(GTK_CONTAINER(page), ui_dashboard_label("Thống kê hệ thống", "page-title"));
    GtkWidget *load = ui_button(page, "Cập nhật thống kê", G_CALLBACK(load_stats), session);
    gtk_widget_set_name(load, "admin-load-stats");
    gtk_widget_set_halign(load, GTK_ALIGN_START);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
    gtk_container_add(GTK_CONTAINER(page), grid);
    g_object_set_data(G_OBJECT(load), "stats-grid", grid);
    ui_live_bind(grid, session, REQ_ADM_STATS, RES_ADM_STATS, sync_stats, grid);
    ui_live_set(grid, NULL, 0, NULL);
    gtk_container_add(GTK_CONTAINER(page), ui_dashboard_label(
        "Xem bảng điểm và phổ điểm tại Phòng thi → chọn phòng → Xem kết quả.", "muted"));
    return page;
}
