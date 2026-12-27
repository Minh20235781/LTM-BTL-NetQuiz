#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_room_rpc.h"

/* Cùng một bảng cho ba vai trò. Server quyết định người xem được nhận những bài nào. */
GtkWidget *ui_room_results(GtkWidget *parent, ClientSession *session, const char *id) {
    GtkWidget *card = ui_dashboard_card();
    const char *titles[] = {"Sinh viên", "Ngày nộp", "Đúng / Tổng", "Điểm / 10", "Thời gian"};
    g_autoptr(GtkListStore) store = gtk_list_store_new(5, G_TYPE_STRING, G_TYPE_STRING,
        G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    g_autoptr(GArray) scores = g_array_new(FALSE, FALSE, sizeof(double));
    double sum = 0;
    /* Lấy hết các trang trước khi tính trung bình và phổ điểm của cả phòng. */
    for (unsigned offset = 0;; offset += 50) {
        char page[16];
        g_snprintf(page, sizeof(page), "%u", offset);
        const char *args[] = {id, page};
        g_auto(GStrv) fields = NULL;
        const char *error = ui_query(parent, session, REQ_VIEW_RESULTS, RES_VIEW_RESULTS,
                                     args, 2, &fields);
        if (error || g_strv_length(fields) % 8) {
            gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(
                error ? error : "Bảng điểm không hợp lệ.", "muted"));
            return card;
        }
        for (char **row = fields; *row; row += 8) {
            double score = g_ascii_strtod(row[6], NULL);
            g_array_append_val(scores, score);
            sum += score;
            unsigned sec = (unsigned)g_ascii_strtoull(row[7], NULL, 10);
            char correct[32], time[32];
            g_snprintf(correct, sizeof(correct), "%s/%s", row[4], row[5]);
            g_snprintf(time, sizeof(time), "%02u:%02u", sec / 60, sec % 60);
            gtk_list_store_insert_with_values(store, NULL, -1, 0, row[2], 1, row[3],
                                              2, correct, 3, row[6], 4, time, -1);
        }
        if (g_strv_length(fields) < 8 * 50) break;
    }
    if (!scores->len) {
        gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label("Chưa có kết quả.", "muted"));
        return card;
    }
    GtkWidget *table = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    gtk_widget_set_name(table, "room-results");
    for (int i = 0; i < 5; i++)
        gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(table), -1, titles[i],
                                                    gtk_cell_renderer_text_new(), "text", i, NULL);
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(scroll, 540, MIN(230, 50 + 32 * (int)scores->len));
    gtk_container_add(GTK_CONTAINER(scroll), table);
    if (session->role != ROLE_STUDENT) {
        g_autofree char *summary = g_strdup_printf("%u bài nộp  ·  Điểm trung bình %.2f/10",
                                                  scores->len, sum / scores->len);
        gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(summary, "card-title"));
        GtkWidget *chart = ui_distribution_create();
        ui_distribution_set_scores(chart, (double *)scores->data, scores->len);
        gtk_container_add(GTK_CONTAINER(card), chart);
    }
    gtk_container_add(GTK_CONTAINER(card), scroll);
    return card;
}

void ui_results_dialog(GtkWidget *parent, ClientSession *session, const char *id, const char *name) {
    GtkWidget *content = ui_room_results(parent, session, id);
    GtkWidget *dialog = gtk_dialog_new_with_buttons(name, GTK_WINDOW(gtk_widget_get_toplevel(parent)),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, "Đóng", GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 700, -1);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), content);
    gtk_widget_show_all(dialog);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}
