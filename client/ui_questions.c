#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include "ui_room_rpc.h"
#include <string.h>

/* Thứ tự một dòng RES_LIST_QUESTIONS, xem docs/protocol.md. */
enum { ID, SUBJECT, TOPIC, LEVEL, USAGE, CONTENT, A, B, C, D, CORRECT,
       EXPLANATION, STATUS, NOTE, AUTHOR, COLUMNS };

typedef struct {
    ClientSession *session;
    GtkWidget *cards, *notice, *prev, *next;
    GtkEntry *subject, *topic;
    GtkComboBox *level, *usage, *state;
    unsigned offset;
    char **fields;
} Bank;

static void free_bank(gpointer data) {
    Bank *bank = data;
    g_strfreev(bank->fields);
    g_free(bank);
}

static void refresh(Bank *bank, unsigned offset);

/* Form soạn và sửa giống nhau. Khi sửa, gửi thêm ID ở đầu gói tin. */
static void edit_question(GtkButton *button, gpointer data) {
    Bank *bank = data;
    char **row = g_object_get_data(G_OBJECT(button), "row");
    UiForm form = ui_form_create(GTK_WIDGET(button), row ? "Sửa bản nháp" : "Soạn câu hỏi", "Lưu nháp");
    GtkComboBoxText *subject = ui_form_combo(&form, "Môn học", NULL, 0);
    gtk_widget_set_name(GTK_WIDGET(subject), "draft-subject");
    const char *error = ui_subjects_load(GTK_WIDGET(button), bank->session, subject);
    if (error || gtk_combo_box_get_active(GTK_COMBO_BOX(subject)) < 0) {
        gtk_label_set_text(GTK_LABEL(bank->notice), error ? error : "Chưa có môn học đang mở.");
        gtk_widget_destroy(form.dialog);
        return;
    }
    if (row && !gtk_combo_box_set_active_id(GTK_COMBO_BOX(subject), row[SUBJECT]))
        gtk_combo_box_set_active(GTK_COMBO_BOX(subject), -1);
    GtkEntry *topic = ui_form_entry(&form, "Chủ đề", row ? row[TOPIC] : NULL, 100);
    const char *levels[] = {"1 · Dễ", "2 · Trung bình", "3 · Khó"};
    const char *types[] = {"Thi chính thức", "Luyện tập"};
    const char *letters[] = {"A", "B", "C", "D"};
    GtkComboBoxText *level = ui_form_combo(&form, "Độ khó", levels, 3);
    GtkComboBoxText *usage = ui_form_combo(&form, "Mục đích", types, 2);
    GtkEntry *text = ui_form_entry(&form, "Câu hỏi", row ? row[CONTENT] : NULL, 400);
    GtkEntry *choices[4];
    for (int i = 0; i < 4; i++)
        choices[i] = ui_form_entry(&form, letters[i], row ? row[A+i] : NULL, 130);
    GtkComboBoxText *correct = ui_form_combo(&form, "Đáp án đúng", letters, 4);
    gtk_widget_set_name(GTK_WIDGET(topic), "draft-topic");
    gtk_widget_set_name(GTK_WIDGET(text), "draft-content");
    for (int i = 0; i < 4; ++i) gtk_widget_set_name(GTK_WIDGET(choices[i]), letters[i]);
    GtkEntry *explanation = ui_form_entry(&form, "Giải thích", row ? row[EXPLANATION] : NULL, 400);
    if (row) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(level), row[LEVEL][0] - '1');
        gtk_combo_box_set_active(GTK_COMBO_BOX(usage), !strcmp(row[USAGE], "PRACTICE"));
        gtk_combo_box_set_active(GTK_COMBO_BOX(correct), row[CORRECT][0] - 'A');
    }
    gtk_widget_show_all(form.dialog);
    gboolean saved = FALSE;
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        const char *code = gtk_combo_box_get_active_id(GTK_COMBO_BOX(subject));
        if (!code) {
            gtk_label_set_text(form.status, "Chọn môn đang mở.");
            continue;
        }
        const char *numbers[] = {"1", "2", "3"};
        const char *args[] = {row ? row[ID] : "", code, gtk_entry_get_text(topic),
            numbers[gtk_combo_box_get_active(GTK_COMBO_BOX(level))],
            gtk_combo_box_get_active(GTK_COMBO_BOX(usage)) ? "PRACTICE" : "EXAM",
            gtk_entry_get_text(text), gtk_entry_get_text(choices[0]), gtk_entry_get_text(choices[1]),
            gtk_entry_get_text(choices[2]), gtk_entry_get_text(choices[3]),
            letters[gtk_combo_box_get_active(GTK_COMBO_BOX(correct))], gtk_entry_get_text(explanation)};
        error = ui_query(form.dialog, bank->session, row ? REQ_EDIT_QUESTION : REQ_ADD_QUESTION,
                         RES_SAVED, row ? args : args + 1, row ? 12 : 11, NULL);
        if (!error) { saved = TRUE; break; }
        gtk_label_set_text(form.status, error);
    }
    gtk_widget_destroy(form.dialog);
    if (saved) {
        gtk_entry_set_text(bank->subject, "");
        gtk_entry_set_text(bank->topic, "");
        gtk_combo_box_set_active(bank->level, 0);
        gtk_combo_box_set_active(bank->usage, 0);
        gtk_combo_box_set_active_id(bank->state, "DRAFT");
        refresh(bank, 0);
    }
}

static void change_state(GtkButton *button, gpointer data) {
    Bank *bank = data;
    char **row = g_object_get_data(G_OBJECT(button), "row");
    const char *action = g_object_get_data(G_OBJECT(button), "action");
    g_autofree char *note = NULL;
    if (!strcmp(action, "REJECTED")) {
        UiForm form = ui_form_create(GTK_WIDGET(button), "Trả lại bản nháp", "Từ chối");
        GtkEntry *reason = ui_form_entry(&form, "Lý do", NULL, 200);
        gtk_widget_show_all(form.dialog);
        while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
            note = g_strdup(gtk_entry_get_text(reason));
            if (*g_strstrip(note)) break;
            g_clear_pointer(&note, g_free);
            gtk_label_set_text(form.status, "Cần ghi rõ lý do để giảng viên sửa.");
        }
        gtk_widget_destroy(form.dialog);
        if (!note) return;
    } else if (!ui_confirm(GTK_WIDGET(button), gtk_button_get_label(button), row[CONTENT], "Xác nhận")) {
        return;
    }
    const char *args[] = {row[ID], action, note ? note : ""};
    gboolean submit = !strcmp(action, "SUBMIT");
    const char *error = ui_query(GTK_WIDGET(button), bank->session,
        submit ? REQ_SUBMIT_REVIEW : REQ_REVIEW_QUES, RES_SAVED, args, submit ? 1 : 3, NULL);
    if (error) gtk_label_set_text(GTK_LABEL(bank->notice), error);
    else refresh(bank, 0);
}

static void question_action(GtkWidget *bar, Bank *bank, char **row, const char *label, const char *action) {
    GtkWidget *button = ui_button(bar, label, action ? G_CALLBACK(change_state) : G_CALLBACK(edit_question), bank);
    g_object_set_data(G_OBJECT(button), "row", row);
    g_object_set_data(G_OBJECT(button), "action", (gpointer)action);
    gtk_widget_set_name(button, action ? action : "edit-draft");
}

static void show_question(Bank *bank, char **r) {
    GtkWidget *card = ui_dashboard_card();
    g_autofree char *meta = g_strdup_printf("#%s · %s · %s · Mức %s · %s · %s · %s",
        r[ID], r[SUBJECT], r[TOPIC], r[LEVEL], r[USAGE], r[AUTHOR], r[STATUS]);
    g_autofree char *choices = g_strdup_printf("A. %s\nB. %s\nC. %s\nD. %s\nĐáp án %s · %s",
        r[A], r[B], r[C], r[D], r[CORRECT], r[EXPLANATION]);
    gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(meta, "muted"));
    gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(r[CONTENT], "card-title"));
    gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(choices, "muted"));
    if (*r[NOTE]) {
        g_autofree char *note = g_strdup_printf("Lý do trả lại · %s", r[NOTE]);
        gtk_container_add(GTK_CONTAINER(card), ui_dashboard_label(note, "pending"));
    }
    gboolean mine = !strcmp(bank->session->username, r[AUTHOR]);
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_add(GTK_CONTAINER(card), bar);
    if (bank->session->role == ROLE_TEACHER && mine && !strcmp(r[STATUS], "DRAFT")) {
        question_action(bar, bank, r, "Sửa nháp", NULL);
        question_action(bar, bank, r, "Gửi duyệt", "SUBMIT");
    }
    if (bank->session->role == ROLE_ADMIN && !mine && !strcmp(r[STATUS], "UNDER_REVIEW")) {
        question_action(bar, bank, r, "Phê duyệt", "APPROVED");
        question_action(bar, bank, r, "Từ chối", "REJECTED");
    }
    gtk_container_add(GTK_CONTAINER(bank->cards), card);
}

static void refresh(Bank *bank, unsigned offset) {
    char page[16];
    g_snprintf(page, sizeof(page), "%u", offset);
    const char *args[] = {gtk_entry_get_text(bank->subject), gtk_entry_get_text(bank->topic),
        gtk_combo_box_get_active_id(bank->level), gtk_combo_box_get_active_id(bank->usage),
        gtk_combo_box_get_active_id(bank->state), page};
    g_auto(GStrv) fields = NULL;
    const char *error = ui_query(bank->cards, bank->session, REQ_LIST_QUESTIONS, RES_LIST_QUESTIONS, args, 6, &fields);
    if (error || !fields[0] || strlen(fields[0]) != 1 || fields[0][0] < '0' || fields[0][0] > '5' ||
        g_strv_length(fields) != 1u + COLUMNS * (fields[0][0] - '0')) {
        gtk_label_set_text(GTK_LABEL(bank->notice), error ? error : "Danh sách không hợp lệ.");
        return;
    }
    if (offset && !fields[1]) {
        gtk_label_set_text(GTK_LABEL(bank->notice), "Đã đến trang cuối.");
        gtk_widget_set_sensitive(bank->next, FALSE);
        return;
    }
    ui_clear_box(bank->cards);
    g_strfreev(bank->fields);
    bank->fields = g_steal_pointer(&fields);
    bank->offset = offset;
    for (char **row = bank->fields + 1; *row; row += COLUMNS) show_question(bank, row);
    gtk_widget_show_all(bank->cards);
    g_autofree char *message = g_strdup_printf("Trang %u · %s câu hỏi", offset / 5 + 1, bank->fields[0]);
    gtk_label_set_text(GTK_LABEL(bank->notice), message);
    gtk_widget_set_sensitive(bank->prev, offset > 0);
    gtk_widget_set_sensitive(bank->next, !strcmp(bank->fields[0], "5"));
}

static void browse(GtkButton *button, gpointer data) {
    Bank *bank = data;
    unsigned offset = 0;
    if (GTK_WIDGET(button) == bank->next) offset = bank->offset + 5;
    if (GTK_WIDGET(button) == bank->prev && bank->offset) offset = bank->offset - 5;
    refresh(bank, offset);
}

static GtkComboBox *filter_combo(GtkWidget *box, const char *title, const char **codes) {
    GtkComboBoxText *combo = GTK_COMBO_BOX_TEXT(gtk_combo_box_text_new());
    gtk_combo_box_text_append(combo, "", title);
    for (int i = 0; codes[i]; i++) gtk_combo_box_text_append(combo, codes[i], codes[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
    gtk_container_add(GTK_CONTAINER(box), GTK_WIDGET(combo));
    return GTK_COMBO_BOX(combo);
}

GtkWidget *ui_questions_create(ClientSession *session) {
    Bank *bank = g_new0(Bank, 1);
    bank->session = session;
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    g_object_set_data_full(G_OBJECT(page), "bank", bank, free_bank);
    GtkWidget *filters = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_container_add(GTK_CONTAINER(page), filters);
    bank->subject = ui_filter(filters, "Mã môn", 10);
    gtk_widget_set_name(GTK_WIDGET(bank->subject), "bank-subject");
    bank->topic = ui_filter(filters, "Chủ đề", 12);
    const char *levels[] = {"1", "2", "3", NULL};
    const char *types[] = {"EXAM", "PRACTICE", NULL};
    const char *states[] = {"DRAFT", "UNDER_REVIEW", "APPROVED", NULL};
    bank->level = filter_combo(filters, "Độ khó", levels);
    bank->usage = filter_combo(filters, "Mục đích", types);
    bank->state = filter_combo(filters, "Trạng thái", states);
    if (session->role == ROLE_ADMIN) gtk_combo_box_set_active_id(bank->state, "UNDER_REVIEW");
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_add(GTK_CONTAINER(page), bar);
    GtkWidget *search = ui_button(bar, "Tải danh sách", G_CALLBACK(browse), bank);
    gtk_widget_set_name(search, "bank-load");
    bank->prev = ui_button(bar, "Trang trước", G_CALLBACK(browse), bank);
    bank->next = ui_button(bar, "Trang sau", G_CALLBACK(browse), bank);
    gtk_widget_set_sensitive(bank->prev, FALSE);
    gtk_widget_set_sensitive(bank->next, FALSE);
    if (session->role == ROLE_TEACHER) {
        GtkWidget *add = ui_button(bar, "Soạn câu hỏi", G_CALLBACK(edit_question), bank);
        gtk_widget_set_name(add, "teacher-add-draft");
    }
    bank->notice = ui_dashboard_label("Chọn bộ lọc rồi bấm Tải danh sách.", "muted");
    bank->cards = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_add(GTK_CONTAINER(page), bank->notice);
    gtk_container_add(GTK_CONTAINER(page), bank->cards);
    return page;
}
