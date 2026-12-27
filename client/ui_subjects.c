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
    GtkComboBoxText *subjects;
    GtkWidget *status;
} SubjectPage;

static void manage_subject(GtkButton *button, gpointer data) {
    SubjectPage *page = data;
    GtkWidget *parent = GTK_WIDGET(button);
    const char *action = g_object_get_data(G_OBJECT(button), "action");
    const char *code = gtk_combo_box_get_active_id(GTK_COMBO_BOX(page->subjects));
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
        GtkEntry *name = ui_form_entry(&form, "Tên môn", NULL, 100);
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
    if (!error) error = ui_subjects_load(parent, page->session, page->subjects);
    gtk_label_set_text(GTK_LABEL(page->status), error ? error : "Đã cập nhật danh sách môn.");
}

GtkWidget *ui_subjects_create(ClientSession *session) {
    SubjectPage *page = g_new0(SubjectPage, 1);
    page->session = session;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    g_object_set_data_full(G_OBJECT(box), "subjects", page, g_free);
    gtk_container_add(GTK_CONTAINER(box), ui_dashboard_label("Danh mục môn học", "page-title"));
    page->subjects = GTK_COMBO_BOX_TEXT(gtk_combo_box_text_new());
    gtk_container_add(GTK_CONTAINER(box), GTK_WIDGET(page->subjects));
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
    return box;
}
