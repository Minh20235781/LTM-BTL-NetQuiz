#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include "ui_room_rpc.h"

typedef struct {
    ClientSession *session;
    GtkEntry *filters[5];
    GtkWidget *rows, *notice, *more;
    char last_id[24];
} LogView;

static void load_logs(GtkButton *button, gpointer data) {
    LogView *view = data;
    gboolean more = GTK_WIDGET(button) == view->more;
    const char *args[6];
    for (int i = 0; i < 5; i++) args[i] = gtk_entry_get_text(view->filters[i]);
    args[5] = more ? view->last_id : "0";
    g_auto(GStrv) fields = NULL;
    const char *error = ui_query(GTK_WIDGET(button), view->session, REQ_ADM_VIEW_LOGS,
                                 RES_ADM_VIEW_LOGS, args, 6, &fields);
    if (error || g_strv_length(fields) % 7) {
        gtk_label_set_text(GTK_LABEL(view->notice), error ? error : "Dữ liệu nhật ký không hợp lệ.");
        return;
    }
    if (!more) ui_clear_box(view->rows);
    for (char **r = fields; *r; r += 7) {
        GtkWidget *card = ui_dashboard_card();
        gtk_widget_set_name(card, "log-entry");
        g_autofree char *title = g_strdup_printf("%s   ·   %s   ·   %s", r[1], r[4], r[5]);
        g_autofree char *info = g_strdup_printf("%s   ·   %s   ·   %s", *r[2] ? r[2] : "Chưa đăng nhập", r[3], r[6]);
        gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(title, "card-title"));
        gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(info, "muted"));
        gtk_container_add(GTK_CONTAINER(view->rows), card);
        g_strlcpy(view->last_id, r[0], sizeof(view->last_id));
    }
    gtk_widget_show_all(view->rows);
    gtk_label_set_text(GTK_LABEL(view->notice), fields[0] ? "" : "Không còn bản ghi phù hợp.");
    gtk_widget_set_sensitive(view->more, g_strv_length(fields) == 20 * 7);
}

static void reset_log_cursor(GtkEditable *entry, gpointer data) {
    (void)entry;
    LogView *view = data;
    gtk_widget_set_sensitive(view->more, FALSE);
}

GtkWidget *ui_logs_create(ClientSession *session) {
    LogView *view = g_new0(LogView, 1);
    view->session = session;
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    g_object_set_data_full(G_OBJECT(page), "log-view", view, g_free);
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
    view->notice = ui_dashboard_label("Để trống bộ lọc và bấm Tra cứu để xem nhật ký mới nhất.", "muted");
    view->rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_add(GTK_CONTAINER(page), view->rows);
    gtk_container_add(GTK_CONTAINER(page), view->notice);
    view->more = ui_button(page, "Xem thêm", G_CALLBACK(load_logs), view);
    gtk_widget_set_sensitive(view->more, FALSE);
    return page;
}

static void load_stats(GtkButton *button, gpointer data) {
    GtkWidget *grid = g_object_get_data(G_OBJECT(button), "stats-grid");
    g_auto(GStrv) fields = NULL;
    const char *error = ui_query(GTK_WIDGET(button), data, REQ_ADM_STATS, RES_ADM_STATS, NULL, 0, &fields);
    const char *titles[] = {"Quản trị viên", "Giảng viên", "Sinh viên", "Phiên online",
        "Phòng đang thi", "Bài nộp hôm nay", "Câu chờ duyệt"};
    ui_clear_box(grid);
    if (error || g_strv_length(fields) != G_N_ELEMENTS(titles)) {
        gtk_container_add(GTK_CONTAINER(grid), ui_dashboard_label(error ? error : "Không đọc được thống kê.", "muted"));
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

GtkWidget *ui_stats_create(ClientSession *session) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_add(GTK_CONTAINER(page), ui_dashboard_label("Thống kê hệ thống", "page-title"));
    GtkWidget *load = ui_button(page, "Cập nhật thống kê", G_CALLBACK(load_stats), session);
    gtk_widget_set_name(load, "admin-load-stats");
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
    gtk_container_add(GTK_CONTAINER(page), grid);
    g_object_set_data(G_OBJECT(load), "stats-grid", grid);
    gtk_container_add(GTK_CONTAINER(page), ui_dashboard_label(
        "Xem bảng điểm và phổ điểm tại Phòng thi → chọn phòng → Xem kết quả.", "muted"));
    return page;
}
