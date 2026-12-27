#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include "ui_room_rpc.h"
#include <string.h>

/* Nạp lại khi mở form để thấy môn mới mà không cần đăng nhập lại. */
const char *ui_subjects_load(GtkWidget *parent, ClientSession *session, GtkComboBoxText *combo) {
    gtk_combo_box_text_remove_all(combo);
    for (unsigned offset = 0;; offset += 50) {
        char page[16];
        g_snprintf(page, sizeof(page), "%u", offset);
        const char *args[] = {page};
        g_auto(GStrv) fields = NULL;
        const char *error = ui_query(parent, session, REQ_LIST_SUBJECTS, RES_LIST_SUBJECTS, args, 1, &fields);
        if (error) return error;
        if (g_strv_length(fields) % 3) return "Danh sách môn không hợp lệ.";
        for (char **row = fields; *row; row += 3) {
            g_autofree char *label = g_strdup_printf("%s · %s%s", row[0], row[1],
                                                     !strcmp(row[2], "t") ? " (đang ẩn)" : "");
            gtk_combo_box_text_append(combo, row[0], label);
        }
        if (g_strv_length(fields) < 150) break;
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
    return NULL;
}

typedef struct {
    ClientSession *session;
    GtkTreeView *subjects;
    GtkWidget *status;
} SubjectPage;

static void sync_subjects(gpointer data, char **rows) {
    SubjectPage *page = data;
    if (!rows) return;
    GtkTreeSelection *selection = gtk_tree_view_get_selection(page->subjects);
    GtkTreeIter iter;
    GtkTreeModel *model;
    g_autofree char *selected = NULL;
    if (gtk_tree_selection_get_selected(selection, &model, &iter))
        gtk_tree_model_get(model, &iter, 0, &selected, -1);
    g_autoptr(GtkListStore) store = gtk_list_store_new(3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    GtkTreeIter restore;
    gboolean found = FALSE;
    for (char **r = rows; *r; r += 3) {
        gtk_list_store_insert_with_values(store, &iter, -1, 0, r[0], 1, r[1],
                                          2, !strcmp(r[2], "t") ? "Đang ẩn" : "Hiển thị", -1);
        if (!g_strcmp0(selected, r[0])) {
            restore = iter;
            found = TRUE;
        }
    }
    gtk_tree_view_set_model(page->subjects, GTK_TREE_MODEL(store));
    if (found) gtk_tree_selection_select_iter(selection, &restore);
}

static void manage_subject(GtkButton *button, gpointer data) {
    SubjectPage *page = data;
    GtkWidget *parent = GTK_WIDGET(button);
    const char *action = g_object_get_data(G_OBJECT(button), "action");
    g_autofree char *code = NULL;
    g_autofree char *current_name = NULL;
    GtkTreeIter row;
    GtkTreeModel *model;
    if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(page->subjects), &model, &row))
        gtk_tree_model_get(model, &row, 0, &code, 1, &current_name, -1);
    gboolean add = !strcmp(action, "ADD");
    const char *error = NULL;
    if (!add && strcmp(action, "LOAD") && !code) {
        gtk_label_set_text(GTK_LABEL(page->status), "Tải danh sách và chọn môn trước.");
        return;
    }
    if (add || !strcmp(action, "RENAME")) {
        UiForm form = ui_form_create(parent, add ? "Thêm môn học" : "Đổi tên môn học", "Lưu");
        GtkEntry *key = ui_form_entry(&form, "Mã môn", add ? "" : code, 32);
        gtk_widget_set_sensitive(GTK_WIDGET(key), add);
        GtkEntry *name = ui_form_entry(&form, "Tên môn", add ? NULL : current_name, 100);
        gtk_label_set_text(form.status, "Mã môn gồm chữ không dấu, số hoặc dấu chấm, gạch ngang, gạch dưới.");
        gtk_widget_show_all(form.dialog);
        gboolean saved = FALSE;
        while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
            const char *args[] = {action, gtk_entry_get_text(key), gtk_entry_get_text(name)};
            error = ui_query(form.dialog, page->session, REQ_ADM_SAVE_SUBJECT, RES_SAVED, args, 3, NULL);
            if (!error) { saved = TRUE; break; }
            gtk_label_set_text(form.status, error);
        }
        gtk_widget_destroy(form.dialog);
        if (!saved) return;
    } else if (strcmp(action, "LOAD")) {
        if (!ui_confirm(parent, gtk_button_get_label(button), code, "Xác nhận")) return;
        const char *args[] = {action, code, ""};
        error = ui_query(parent, page->session, REQ_ADM_SAVE_SUBJECT, RES_SAVED, args, 3, NULL);
    }
    if (!error) {
        g_autoptr(GPtrArray) all = g_ptr_array_new_with_free_func(g_free);
        for (unsigned offset = 0;; offset += 50) {
            char index[16];
            g_snprintf(index, sizeof(index), "%u", offset);
            const char *args[] = {index};
            g_auto(GStrv) rows = NULL;
            error = ui_query(parent, page->session, REQ_LIST_SUBJECTS, RES_LIST_SUBJECTS, args, 1, &rows);
            if (error) break;
            if (g_strv_length(rows) % 3) {
                error = "Danh sách môn không hợp lệ.";
                break;
            }
            for (char **r = rows; *r; r++) g_ptr_array_add(all, g_strdup(*r));
            if (g_strv_length(rows) < 150) break;
        }
        if (!error) {
            g_ptr_array_add(all, NULL);
            ui_live_set(GTK_WIDGET(page->subjects), NULL, 0, (char **)all->pdata);
            sync_subjects(page, (char **)all->pdata);
        }
    }
    gtk_label_set_text(GTK_LABEL(page->status), error ? error : "Đã cập nhật danh sách môn.");
}

GtkWidget *ui_subjects_create(ClientSession *session) {
    SubjectPage *page = g_new0(SubjectPage, 1);
    page->session = session;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    g_object_set_data_full(G_OBJECT(box), "subjects", page, g_free);
    gtk_container_add(GTK_CONTAINER(box), ui_dashboard_label("Danh mục môn học", "page-title"));
    page->subjects = GTK_TREE_VIEW(gtk_tree_view_new());
    gtk_widget_set_name(GTK_WIDGET(page->subjects), "admin-subject-table");
    gtk_tree_view_set_grid_lines(page->subjects, GTK_TREE_VIEW_GRID_LINES_HORIZONTAL);
    const char *columns[] = {"Mã môn", "Tên môn học", "Trạng thái"};
    for (int i = 0; i < 3; ++i) {
        GtkCellRenderer *text = gtk_cell_renderer_text_new();
        g_object_set(text, "ypad", 8, "xpad", 10, NULL);
        GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(columns[i], text, "text", i, NULL);
        gtk_tree_view_column_set_expand(column, i == 1);
        gtk_tree_view_column_set_sort_column_id(column, i);
        gtk_tree_view_append_column(page->subjects, column);
    }
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(scroll, -1, 320);
    gtk_container_add(GTK_CONTAINER(scroll), GTK_WIDGET(page->subjects));
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_add(GTK_CONTAINER(box), bar);
    const char *labels[] = {"Tải danh sách", "Thêm môn", "Đổi tên", "Ẩn môn", "Hiện lại"};
    const char *actions[] = {"LOAD", "ADD", "RENAME", "HIDE", "SHOW"};
    for (int i = 0; i < 5; i++) {
        GtkWidget *button = ui_button(bar, labels[i], G_CALLBACK(manage_subject), page);
        g_object_set_data(G_OBJECT(button), "action", (gpointer)actions[i]);
        if (i == 0) gtk_widget_set_name(button, "admin-load-subjects");
    }
    page->status = ui_dashboard_label("Môn bị ẩn vẫn giữ các phòng và kết quả đã có.", "muted");
    gtk_container_add(GTK_CONTAINER(box), page->status);
    ui_live_bind(GTK_WIDGET(page->subjects), session, REQ_LIST_SUBJECTS, RES_LIST_SUBJECTS, sync_subjects, page);
    ui_live_set(GTK_WIDGET(page->subjects), NULL, 0, NULL);
    return box;
}
