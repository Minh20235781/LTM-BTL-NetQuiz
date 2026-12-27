#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include "ui_room_rpc.h"
#include "question.h"
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

/* Thứ tự một dòng RES_LIST_QUESTIONS, xem docs/protocol.md. */
enum { ID, SUBJECT, TOPIC, LEVEL, USAGE, CONTENT, A, B, C, D, CORRECT,
       EXPLANATION, STATUS, NOTE, AUTHOR, COLUMNS };

static const char *const difficulty_names[] = {"Dễ", "Trung bình", "Khó"};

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
    if (!row) gtk_dialog_add_button(GTK_DIALOG(form.dialog), "Lưu và gửi duyệt", GTK_RESPONSE_APPLY);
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
    const char *types[] = {"Thi chính thức", "Luyện tập"};
    const char *letters[] = {"A", "B", "C", "D"};
    GtkComboBoxText *level = ui_form_combo(&form, "Độ khó", difficulty_names, 3);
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
    gboolean send = FALSE;
    for (;;) {
        int response = gtk_dialog_run(GTK_DIALOG(form.dialog));
        if (response != GTK_RESPONSE_ACCEPT && response != GTK_RESPONSE_APPLY) break;
        send = response == GTK_RESPONSE_APPLY;
        const char *code = gtk_combo_box_get_active_id(GTK_COMBO_BOX(subject));
        if (!code) {
            gtk_label_set_text(form.status, "Chọn môn đang mở.");
            continue;
        }
        const char *numbers[] = {"1", "2", "3"};
        const char *args[] = {row ? row[ID] : "SEND", code, gtk_entry_get_text(topic),
            numbers[gtk_combo_box_get_active(GTK_COMBO_BOX(level))],
            gtk_combo_box_get_active(GTK_COMBO_BOX(usage)) ? "PRACTICE" : "EXAM",
            gtk_entry_get_text(text), gtk_entry_get_text(choices[0]), gtk_entry_get_text(choices[1]),
            gtk_entry_get_text(choices[2]), gtk_entry_get_text(choices[3]),
            letters[gtk_combo_box_get_active(GTK_COMBO_BOX(correct))], gtk_entry_get_text(explanation)};
        error = ui_query(form.dialog, bank->session, row ? REQ_EDIT_QUESTION : REQ_ADD_QUESTION,
                         RES_SAVED, row || send ? args : args + 1, row || send ? 12 : 11, NULL);
        if (!error) { saved = TRUE; break; }
        gtk_label_set_text(form.status, error);
    }
    gtk_widget_destroy(form.dialog);
    if (saved) {
        gtk_entry_set_text(bank->subject, "");
        gtk_entry_set_text(bank->topic, "");
        gtk_combo_box_set_active(bank->level, 0);
        gtk_combo_box_set_active(bank->usage, 0);
        gtk_combo_box_set_active_id(bank->state, send ? "UNDER_REVIEW" : "DRAFT");
        refresh(bank, 0);
    }
}

static void import_file(GtkButton *source, gpointer data) {
    Bank *bank = data;
    GtkWidget *dialog = gtk_file_chooser_dialog_new("Nhập câu hỏi từ TXT",
        GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(source))), GTK_FILE_CHOOSER_ACTION_OPEN,
        "Hủy", GTK_RESPONSE_CANCEL, "Kiểm tra file", GTK_RESPONSE_ACCEPT, NULL);
    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Văn bản UTF-8 (*.txt)");
    gtk_file_filter_add_pattern(filter, "*.[tT][xX][tT]");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(dialog),
        gtk_label_new("Mỗi dòng một câu, cách nhau bằng Tab\nMã môn · Chủ đề · 1/2/3 · EXAM/PRACTICE · Câu hỏi · A · B · C · D · Đáp án · Giải thích"));
    char *path = gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT ?
        gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog)) : NULL;
    gtk_widget_destroy(dialog);
    if (!path) return;
    FILE *file = g_fopen(path, "rb");
    g_free(path);
    char *text = g_malloc(MAX_PAYLOAD_SIZE + 1);
    size_t size = file ? fread(text, 1, MAX_PAYLOAD_SIZE + 1, file) : 0;
    gboolean valid = file && !ferror(file) && size && size <= MAX_PAYLOAD_SIZE &&
                     g_utf8_validate(text, size, NULL);
    if (file) fclose(file);
    if (!valid) {
        gtk_label_set_text(GTK_LABEL(bank->notice), "Cần file UTF-8 có nội dung và tối đa 64 KiB.");
        g_free(text);
        return;
    }
    text[size] = 0;
    char **lines = g_strsplit(g_str_has_prefix(text, "\xef\xbb\xbf") ? text + 3 : text, "\n", -1);
    GString *request = g_string_new(NULL);
    ui_room_field(request, "SEND");
    int count = 0;
    for (int i = 0; lines[i]; ++i) {
        g_strchomp(lines[i]);
        if (!*lines[i]) continue;
        char **fields = g_strsplit(lines[i], "\t", -1);
        valid = ++count <= Q_BATCH && g_strv_length(fields) == Q_FIELDS &&
                question_valid((const char *const *)fields);
        if (valid) {
            for (int j = 0; j < Q_FIELDS; ++j) ui_room_field(request, fields[j]);
        } else {
            char *message = g_strdup_printf("Dòng %d không hợp lệ. Kiểm tra 11 cột, đáp án và giới hạn 50 câu.", i + 1);
            gtk_label_set_text(GTK_LABEL(bank->notice), message);
            g_free(message);
        }
        g_strfreev(fields);
        if (!valid) break;
    }
    if (valid && !count) gtk_label_set_text(GTK_LABEL(bank->notice), "File chưa có câu hỏi.");
    if (valid && count) {
        char *message = g_strdup_printf("Gửi %d câu hỏi cho quản trị viên xét duyệt?", count);
        if (ui_confirm(bank->cards, "Nhập câu hỏi", message, "Gửi duyệt")) {
            const char *error = ui_room_rpc(bank->cards, bank->session, REQ_ADD_QUESTION, RES_SAVED, request, NULL);
            if (error) gtk_label_set_text(GTK_LABEL(bank->notice), error);
            else {
                gtk_entry_set_text(bank->subject, "");
                gtk_entry_set_text(bank->topic, "");
                gtk_combo_box_set_active(bank->level, 0);
                gtk_combo_box_set_active(bank->usage, 0);
                gtk_combo_box_set_active_id(bank->state, "UNDER_REVIEW");
                refresh(bank, 0);
            }
        }
        g_free(message);
    }
    g_string_free(request, TRUE);
    g_strfreev(lines);
    g_free(text);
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
    int level = r[LEVEL][0] - '1';
    g_autofree char *meta = g_strdup_printf("#%s · %s · %s · %s · %s · %s · %s",
        r[ID], r[SUBJECT], r[TOPIC], level >= 0 && level < 3 ? difficulty_names[level] : "Chưa rõ",
        r[USAGE], r[AUTHOR], r[STATUS]);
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

static gboolean valid_questions(char **fields) {
    return fields[0] && strlen(fields[0]) == 1 && fields[0][0] >= '0' && fields[0][0] <= '5' &&
           g_strv_length(fields) == 1u + COLUMNS * (fields[0][0] - '0');
}

static void sync_questions(gpointer data, char **fields) {
    Bank *bank = data;
    if (!fields || !valid_questions(fields)) {
        gtk_label_set_text(GTK_LABEL(bank->notice), "Không tải được câu hỏi. Đang thử lại…");
        return;
    }
    unsigned offset = bank->offset;
    ui_clear_box(bank->cards);
    g_strfreev(bank->fields);
    bank->fields = g_strdupv(fields);
    for (char **row = bank->fields + 1; *row; row += COLUMNS) show_question(bank, row);
    gtk_widget_show_all(bank->cards);
    g_autofree char *message = g_strdup_printf("Trang %u · %s câu hỏi", offset / 5 + 1, bank->fields[0]);
    gtk_label_set_text(GTK_LABEL(bank->notice), message);
    gtk_widget_set_sensitive(bank->prev, offset > 0);
    gtk_widget_set_sensitive(bank->next, !strcmp(bank->fields[0], "5"));
}

static void refresh(Bank *bank, unsigned offset) {
    char page[16];
    g_snprintf(page, sizeof(page), "%u", offset);
    const char *args[] = {gtk_entry_get_text(bank->subject), gtk_entry_get_text(bank->topic),
        gtk_combo_box_get_active_id(bank->level), gtk_combo_box_get_active_id(bank->usage),
        gtk_combo_box_get_active_id(bank->state), page};
    g_auto(GStrv) fields = NULL;
    const char *error = ui_query(bank->cards, bank->session, REQ_LIST_QUESTIONS, RES_LIST_QUESTIONS, args, 6, &fields);
    if (error || !valid_questions(fields)) {
        gtk_label_set_text(GTK_LABEL(bank->notice), error ? error : "Danh sách không hợp lệ.");
        return;
    }
    if (offset && !fields[1]) {
        gtk_label_set_text(GTK_LABEL(bank->notice), "Đã đến trang cuối.");
        gtk_widget_set_sensitive(bank->next, FALSE);
        return;
    }
    bank->offset = offset;
    ui_live_set(bank->cards, args, 6, fields);
    sync_questions(bank, fields);
}

static void approve_all(GtkButton *button, gpointer data) {
    Bank *bank = data;
    GtkWidget *parent = GTK_WIDGET(button);
    if (!ui_confirm(parent, "Phê duyệt tất cả câu hỏi?",
        "Áp dụng cho mọi câu đang chờ duyệt của người khác, kể cả ngoài bộ lọc hiện tại.", "Phê duyệt tất cả")) return;
    const char *args[] = {"APPROVE_ALL"};
    g_auto(GStrv) fields = NULL;
    const char *error = ui_query(parent, bank->session, REQ_REVIEW_QUES, RES_SAVED, args, 1, &fields);
    if (error || g_strv_length(fields) != 1) {
        gtk_label_set_text(GTK_LABEL(bank->notice), error ? error : "Kết quả duyệt không hợp lệ.");
        return;
    }
    refresh(bank, 0);
    g_autofree char *message = g_strdup_printf("Đã phê duyệt %s câu hỏi.", fields[0]);
    gtk_label_set_text(GTK_LABEL(bank->notice), message);
}

static void browse(GtkButton *button, gpointer data) {
    Bank *bank = data;
    unsigned offset = 0;
    if (GTK_WIDGET(button) == bank->next) offset = bank->offset + 5;
    if (GTK_WIDGET(button) == bank->prev && bank->offset) offset = bank->offset - 5;
    refresh(bank, offset);
}

static GtkComboBox *filter_combo(GtkWidget *box, const char *title, const char **codes,
                                 const char *const *labels) {
    GtkComboBoxText *combo = GTK_COMBO_BOX_TEXT(gtk_combo_box_text_new());
    gtk_combo_box_text_append(combo, "", title);
    for (int i = 0; codes[i]; i++) gtk_combo_box_text_append(combo, codes[i], labels ? labels[i] : codes[i]);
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
    bank->level = filter_combo(filters, "Độ khó", levels, difficulty_names);
    bank->usage = filter_combo(filters, "Mục đích", types, NULL);
    bank->state = filter_combo(filters, "Trạng thái", states, NULL);
    if (session->role == ROLE_ADMIN) gtk_combo_box_set_active_id(bank->state, "UNDER_REVIEW");
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_add(GTK_CONTAINER(page), bar);
    GtkWidget *search = ui_button(bar, "Tải danh sách", G_CALLBACK(browse), bank);
    gtk_widget_set_name(search, "bank-load");
    bank->prev = ui_button(bar, "Trang trước", G_CALLBACK(browse), bank);
    bank->next = ui_button(bar, "Trang sau", G_CALLBACK(browse), bank);
    gtk_widget_set_sensitive(bank->prev, FALSE);
    gtk_widget_set_sensitive(bank->next, FALSE);
    if (session->role == ROLE_ADMIN) {
        GtkWidget *approve = ui_button(bar, "Phê duyệt tất cả", G_CALLBACK(approve_all), bank);
        gtk_widget_set_name(approve, "admin-approve-all");
    }
    if (session->role == ROLE_TEACHER) {
        GtkWidget *add = ui_button(bar, "Soạn câu hỏi", G_CALLBACK(edit_question), bank);
        gtk_widget_set_name(add, "teacher-add-draft");
        GtkWidget *import = ui_button(bar, "Nhập .txt", G_CALLBACK(import_file), bank);
        gtk_widget_set_name(import, "teacher-import");
    }
    bank->notice = ui_dashboard_label("Đang tải danh sách câu hỏi…", "muted");
    bank->cards = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_add(GTK_CONTAINER(page), bank->notice);
    gtk_container_add(GTK_CONTAINER(page), bank->cards);
    const char *initial[] = {"", "", "", "", gtk_combo_box_get_active_id(bank->state), "0"};
    ui_live_bind(bank->cards, session, REQ_LIST_QUESTIONS, RES_LIST_QUESTIONS, sync_questions, bank);
    ui_live_set(bank->cards, initial, 6, NULL);
    return page;
}
