#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include "ui_room_rpc.h"
#include "question.h"
#include <glib/gstdio.h>
#include <stdio.h>

typedef struct {
    ClientSession *session;
    const GString *subjects;
    GtkWidget *page, *cards, *previous, *next;
    GtkLabel *notice;
    int offset;
} Bank;

static void load_bank(Bank *bank, int offset);

static GtkWidget *button(const char *title, const char *name, GCallback callback, gpointer data) {
    GtkWidget *widget = gtk_button_new_with_label(title);
    gtk_widget_set_name(widget, name);
    g_signal_connect(widget, "clicked", callback, data);
    return widget;
}

static const char *save(Bank *bank, GtkWidget *parent, GString *request) {
    if (request->len + 33 > MAX_PAYLOAD_SIZE)
        return "Dữ liệu quá lớn. Hãy chia file thành các phần nhỏ hơn.";
    return ui_room_rpc(parent, bank->session, REQ_ADD_QUESTION, REQ_ADD_QUESTION, request, NULL);
}

static void compose(GtkButton *source, gpointer data) {
    Bank *bank = data;
    char **old = g_object_get_data(G_OBJECT(source), "question");
    UiForm form = ui_form_create(GTK_WIDGET(source), old ? "Sửa bản nháp" : "Soạn câu hỏi",
                                 old ? "Lưu thay đổi" : "Lưu và gửi duyệt");
    if (!old) gtk_dialog_add_button(GTK_DIALOG(form.dialog), "Lưu nháp", GTK_RESPONSE_APPLY);
    gtk_widget_set_name(GTK_WIDGET(form.grid), "question-form");
    GtkComboBoxText *subject = ui_form_combo(&form, "Môn học", NULL, 0);
    const char *p = bank->subjects->str;
    while (p < bank->subjects->str + bank->subjects->len) {
        const char *code = p;
        p += strlen(p) + 1;
        gtk_combo_box_text_append(subject, code, p);
        p += strlen(p) + 1;
    }
    if (old) gtk_combo_box_set_active_id(GTK_COMBO_BOX(subject), old[Q_SUBJECT]);
    else gtk_combo_box_set_active(GTK_COMBO_BOX(subject), 0);
    const char *levels[] = {"Dễ", "Trung bình", "Khó"};
    const char *modes[] = {"Thi chính thức", "Luyện tập"};
    const char *keys[] = {"A", "B", "C", "D"};
    GtkEntry *entries[Q_FIELDS] = {0};
    entries[Q_TOPIC] = ui_form_entry(&form, "Chủ đề", old ? old[Q_TOPIC] : NULL, 100);
    GtkComboBoxText *level = ui_form_combo(&form, "Độ khó", levels, 3);
    GtkComboBoxText *mode = ui_form_combo(&form, "Mục đích", modes, 2);
    entries[Q_TEXT] = ui_form_entry(&form, "Câu hỏi", old ? old[Q_TEXT] : NULL, 600);
    for (int i = Q_A; i <= Q_D; ++i)
        entries[i] = ui_form_entry(&form, keys[i-Q_A], old ? old[i] : NULL, 240);
    GtkComboBoxText *key = ui_form_combo(&form, "Đáp án đúng", keys, 4);
    entries[Q_EXPLANATION] = ui_form_entry(&form, "Giải thích", old ? old[Q_EXPLANATION] : NULL, 400);
    if (old) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(level), *old[Q_LEVEL] - '1');
        gtk_combo_box_set_active(GTK_COMBO_BOX(mode), !strcmp(old[Q_USAGE], "PRACTICE"));
        gtk_combo_box_set_active(GTK_COMBO_BOX(key), *old[Q_KEY] - 'A');
    }
    gtk_widget_show_all(form.dialog);
    gboolean saved = FALSE;
    for (;;) {
        int response = gtk_dialog_run(GTK_DIALOG(form.dialog));
        if (response != GTK_RESPONSE_ACCEPT && response != GTK_RESPONSE_APPLY) break;
        const char *fields[Q_FIELDS] = {0};
        fields[Q_SUBJECT] = gtk_combo_box_get_active_id(GTK_COMBO_BOX(subject));
        fields[Q_LEVEL] = (const char *[]){"1","2","3"}[gtk_combo_box_get_active(GTK_COMBO_BOX(level))];
        fields[Q_USAGE] = gtk_combo_box_get_active(GTK_COMBO_BOX(mode)) ? "PRACTICE" : "EXAM";
        fields[Q_KEY] = keys[gtk_combo_box_get_active(GTK_COMBO_BOX(key))];
        for (int i = 0; i < Q_FIELDS; ++i)
            if (entries[i]) fields[i] = gtk_entry_get_text(entries[i]);
        if (!fields[Q_SUBJECT] || !question_valid(fields)) {
            gtk_label_set_text(form.status, "Điền đủ thông tin và bốn phương án khác nhau.");
            continue;
        }
        GString *request = g_string_new(NULL);
        ui_room_field(request, old ? old[Q_ID] : response == GTK_RESPONSE_APPLY ? "0" : "SEND");
        for (int i = 0; i < Q_FIELDS; ++i) ui_room_field(request, fields[i]);
        const char *error = save(bank, form.dialog, request);
        g_string_free(request, TRUE);
        if (!error) {
            saved = TRUE;
            break;
        }
        gtk_label_set_text(form.status, error);
    }
    gtk_widget_destroy(form.dialog);
    if (saved) load_bank(bank, old ? bank->offset : 0);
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
        gtk_label_set_text(bank->notice, "Cần file UTF-8 có nội dung và tối đa 64 KiB.");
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
            gtk_label_set_text(bank->notice, message);
            g_free(message);
        }
        g_strfreev(fields);
        if (!valid) break;
    }
    if (valid && !count) gtk_label_set_text(bank->notice, "File chưa có câu hỏi.");
    if (valid && count) {
        char *message = g_strdup_printf("Gửi %d câu hỏi cho quản trị viên xét duyệt?", count);
        if (ui_confirm(bank->page, "Nhập câu hỏi", message, "Gửi duyệt")) {
            const char *error = save(bank, bank->page, request);
            if (error) gtk_label_set_text(bank->notice, error);
            else load_bank(bank, 0);
        }
        g_free(message);
    }
    g_string_free(request, TRUE);
    g_strfreev(lines);
    g_free(text);
}

static void review(GtkButton *source, gpointer data) {
    Bank *bank = data;
    char **q = g_object_get_data(G_OBJECT(source), "question");
    const char *decision = g_object_get_data(G_OBJECT(source), "decision");
    char *note = NULL;
    if (!strcmp(decision, "DRAFT")) {
        UiForm form = ui_form_create(GTK_WIDGET(source), "Trả về bản nháp", "Trả lại");
        GtkEntry *entry = ui_form_entry(&form, "Lý do", NULL, 400);
        gtk_widget_show_all(form.dialog);
        while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
            note = g_strdup(gtk_entry_get_text(entry));
            if (*g_strstrip(note)) break;
            g_clear_pointer(&note, g_free);
            gtk_label_set_text(form.status, "Nhập lý do để giảng viên chỉnh sửa.");
        }
        gtk_widget_destroy(form.dialog);
        if (!note) return;
    } else if (!ui_confirm(bank->page, "Xác nhận", q[Q_TEXT], !strcmp(decision, "APPROVED") ? "Duyệt" : "Gửi duyệt")) {
        return;
    }
    GString *request = g_string_new(NULL);
    ui_room_field(request, q[Q_ID]);
    uint8_t opcode = REQ_SUBMIT_REVIEW;
    if (*decision) {
        opcode = REQ_REVIEW_QUES;
        ui_room_field(request, decision);
        ui_room_field(request, note ? note : "");
    }
    const char *error = ui_room_rpc(bank->page, bank->session, opcode, opcode, request, NULL);
    g_free(note);
    g_string_free(request, TRUE);
    if (error) gtk_label_set_text(bank->notice, error);
    else load_bank(bank, 0);
}

static void add_action(Bank *bank, GtkWidget *box, char **q, const char *title,
                       const char *name, const char *decision) {
    GtkWidget *action = button(title, name, decision ? G_CALLBACK(review) : G_CALLBACK(compose), bank);
    g_object_set_data(G_OBJECT(action), "question", q);
    g_object_set_data(G_OBJECT(action), "decision", (gpointer)decision);
    gtk_box_pack_start(GTK_BOX(box), action, FALSE, FALSE, 0);
}

static void show_card(Bank *bank, char **q) {
    GtkWidget *card = ui_dashboard_card();
    g_object_set_data_full(G_OBJECT(card), "question", q, (GDestroyNotify)g_strfreev);
    gboolean pending = !strcmp(q[Q_STATUS], "UNDER_REVIEW");
    gboolean draft = !strcmp(q[Q_STATUS], "DRAFT");
    const char *levels[] = {"Dễ", "Trung bình", "Khó"};
    char *meta = g_strdup_printf("%s · %s · %s · %s · %s · %s", q[Q_SUBJECT_NAME], q[Q_TOPIC],
        levels[*q[Q_LEVEL] - '1'], !strcmp(q[Q_USAGE], "EXAM") ? "Thi chính thức" : "Luyện tập",
        q[Q_AUTHOR], pending ? "Chờ duyệt" : draft ? "Bản nháp" : "Đã duyệt");
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(meta, "muted"), FALSE, FALSE, 0);
    g_free(meta);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(q[Q_TEXT], "card-title"), FALSE, FALSE, 0);
    for (int i = Q_A; i <= Q_D; ++i) {
        char letter = 'A' + i - Q_A;
        char *option = g_strdup_printf("%c. %s%s", letter, q[i], letter == *q[Q_KEY] ? "  ✓ Đáp án đúng" : "");
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(option, "muted"), FALSE, FALSE, 0);
        g_free(option);
    }
    if (*q[Q_EXPLANATION])
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(q[Q_EXPLANATION], "muted"), FALSE, FALSE, 0);
    if (*q[Q_NOTE]) {
        char *note = g_strdup_printf("Ghi chú duyệt · %s", q[Q_NOTE]);
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(note, "pending"), FALSE, FALSE, 0);
        g_free(note);
    }
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    if (draft && bank->session->role == ROLE_TEACHER) {
        add_action(bank, actions, q, "Sửa", "teacher-edit-draft", NULL);
        add_action(bank, actions, q, "Gửi duyệt", "teacher-send-review", "");
    } else if (pending && bank->session->role == ROLE_ADMIN) {
        add_action(bank, actions, q, "Duyệt", "admin-review-approve", "APPROVED");
        add_action(bank, actions, q, "Trả về bản nháp", "admin-review-return", "DRAFT");
    }
    gtk_box_pack_start(GTK_BOX(card), actions, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bank->cards), card, FALSE, FALSE, 0);
}

static void destroy_card(GtkWidget *widget, gpointer data) {
    (void)data;
    gtk_widget_destroy(widget);
}

static void load_bank(Bank *bank, int offset) {
    GString *request = g_string_new(NULL), *reply = g_string_new(NULL);
    char page[16];
    g_snprintf(page, sizeof(page), "%d", offset);
    ui_room_field(request, page);
    const char *error = ui_room_rpc(bank->page, bank->session, REQ_LIST_QUESTIONS, RES_LIST_QUESTIONS, request, reply);
    g_string_free(request, TRUE);
    if (error || (!reply->len && offset)) {
        gtk_label_set_text(bank->notice, error ? error : "Đã đến cuối danh sách.");
        if (!error) gtk_widget_set_sensitive(bank->next, FALSE);
        g_string_free(reply, TRUE);
        return;
    }
    gtk_container_foreach(GTK_CONTAINER(bank->cards), destroy_card, NULL);
    const char *p = reply->str, *end = p + reply->len;
    int count = 0;
    while (p < end) {
        char **q = g_new0(char *, Q_ROW + 1);
        for (int i = 0; i < Q_ROW && p < end; ++i) {
            q[i] = g_strdup(p);
            p += strlen(p) + 1;
        }
        if (!q[Q_SUBJECT_NAME] || strlen(q[Q_LEVEL]) != 1 || !strchr("123", *q[Q_LEVEL])) {
            g_strfreev(q);
            error = "Dữ liệu câu hỏi không hợp lệ.";
            break;
        }
        show_card(bank, q);
        ++count;
    }
    g_string_free(reply, TRUE);
    bank->offset = offset;
    gtk_widget_set_sensitive(bank->previous, offset > 0);
    gtk_widget_set_sensitive(bank->next, count == Q_PAGE);
    gtk_label_set_text(bank->notice, error ? error : count ? "" : "Chưa có câu hỏi.");
    gtk_widget_show_all(bank->cards);
}

static void navigate(GtkButton *source, gpointer data) {
    Bank *bank = data;
    int offset = GTK_WIDGET(source) == bank->previous ? bank->offset - Q_PAGE :
                 GTK_WIDGET(source) == bank->next ? bank->offset + Q_PAGE : 0;
    load_bank(bank, offset);
}

static void on_map(GtkWidget *widget, gpointer data) {
    (void)widget;
    load_bank(data, 0);
}

GtkWidget *ui_question_bank(ClientSession *session, const GString *subjects) {
    Bank *bank = g_new0(Bank, 1);
    bank->session = session;
    bank->subjects = subjects;
    bank->page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    g_object_set_data_full(G_OBJECT(bank->page), "bank", bank, g_free);
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    if (session->role == ROLE_TEACHER) {
        gtk_box_pack_start(GTK_BOX(controls), button("Soạn câu hỏi", "teacher-add-draft", G_CALLBACK(compose), bank), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(controls), button("Nhập .txt", "teacher-import", G_CALLBACK(import_file), bank), FALSE, FALSE, 0);
    }
    bank->previous = button("Trang trước", "bank-prev", G_CALLBACK(navigate), bank);
    bank->next = button("Trang sau", "bank-next", G_CALLBACK(navigate), bank);
    gtk_box_pack_end(GTK_BOX(controls), bank->next, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(controls), bank->previous, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(controls), button("Làm mới", "bank-refresh", G_CALLBACK(navigate), bank), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bank->page), controls, FALSE, FALSE, 0);
    bank->notice = GTK_LABEL(ui_dashboard_label("", "muted"));
    gtk_box_pack_start(GTK_BOX(bank->page), GTK_WIDGET(bank->notice), FALSE, FALSE, 0);
    bank->cards = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(bank->page), bank->cards, FALSE, FALSE, 0);
    g_signal_connect(bank->page, "map", G_CALLBACK(on_map), bank);
    return bank->page;
}
