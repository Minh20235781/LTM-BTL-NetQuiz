#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include <string.h>

enum { ADMIN_COLUMNS = 6, ADMIN_GROUP = ADMIN_COLUMNS, ADMIN_SEARCH, ADMIN_MODEL_COLUMNS };
static const char *const roles[] = {"Quản trị viên", "Giảng viên", "Sinh viên"};

typedef struct {
    int group;
    const char *cells[ADMIN_COLUMNS];
} AdminRow;

typedef struct {
    int group;
    char *query;
    GtkLabel *count;
} TableFilter;

typedef struct {
    const char *id;
    const char *text;
    const char *metadata;
    const char *answers;
    const char *explanation;
} ReviewQuestion;

typedef struct {
    GtkWidget *feedback;
    GtkWidget *empty_queue;
    GtkWidget *pending_stat;
    GtkWidget *users_stat;
    GtkWidget *running_stat;
    GtkListStore *logs;
    size_t pending;
} ReviewBoard;

static GtkListStore *create_admin_store(void) {
    GType types[ADMIN_MODEL_COLUMNS];
    for (int i = 0; i < ADMIN_MODEL_COLUMNS; ++i) types[i] = i == ADMIN_GROUP ? G_TYPE_INT : G_TYPE_STRING;
    return gtk_list_store_newv(ADMIN_MODEL_COLUMNS, types);
}

static void write_admin_row(GtkListStore *store, GtkTreeIter *iter, const AdminRow *row, int position) {
    GString *combined = g_string_new(NULL);
    for (size_t i = 0; i < ADMIN_COLUMNS; ++i) {
        if (row->cells[i]) {
            g_string_append_c(combined, ' ');
            g_string_append(combined, row->cells[i]);
        }
    }
    char *search = g_utf8_casefold(combined->str, -1);
    int columns[ADMIN_MODEL_COLUMNS];
    GValue values[ADMIN_MODEL_COLUMNS] = {G_VALUE_INIT};
    for (int i = 0; i < ADMIN_MODEL_COLUMNS; ++i) {
        columns[i] = i;
        g_value_init(&values[i], i == ADMIN_GROUP ? G_TYPE_INT : G_TYPE_STRING);
        if (i == ADMIN_GROUP) g_value_set_int(&values[i], row->group);
        else g_value_set_string(&values[i], i == ADMIN_SEARCH ? search : row->cells[i]);
    }
    if (iter) gtk_list_store_set_valuesv(store, iter, columns, values, ADMIN_MODEL_COLUMNS);
    else gtk_list_store_insert_with_valuesv(store, NULL, position, columns, values, ADMIN_MODEL_COLUMNS);
    for (int i = 0; i < ADMIN_MODEL_COLUMNS; ++i) g_value_unset(&values[i]);
    g_free(search);
    g_string_free(combined, TRUE);
}

static void insert_admin_row(GtkListStore *store, const AdminRow *row, int position) {
    write_admin_row(store, NULL, row, position);
}

static gboolean table_visible(GtkTreeModel *model, GtkTreeIter *iter, gpointer data) {
    const TableFilter *filter = data;
    int group;
    gtk_tree_model_get(model, iter, ADMIN_GROUP, &group, -1);
    if (filter->group > 0 && filter->group != group) return FALSE;
    if (!filter->query || !*filter->query) return TRUE;
    char *text;
    gtk_tree_model_get(model, iter, ADMIN_SEARCH, &text, -1);
    gboolean matches = text && strstr(text, filter->query);
    g_free(text);
    return matches;
}

static void free_table_filter(gpointer data) {
    TableFilter *filter = data;
    g_free(filter->query);
    g_free(filter);
}

static void update_table_count(GtkTreeModel *model, TableFilter *filter) {
    int count = gtk_tree_model_iter_n_children(model, NULL);
    char *text = count > 0 ? g_strdup_printf("%d bản ghi", count) : g_strdup("Không có bản ghi phù hợp.");
    gtk_label_set_text(filter->count, text);
    g_free(text);
}

static void on_group_changed(GtkComboBox *combo, gpointer data) {
    GtkTreeModelFilter *model = GTK_TREE_MODEL_FILTER(data);
    TableFilter *filter = g_object_get_data(G_OBJECT(model), "admin-filter");
    filter->group = gtk_combo_box_get_active(combo);
    gtk_tree_model_filter_refilter(model);
    update_table_count(GTK_TREE_MODEL(model), filter);
}

static void on_query_changed(GtkEditable *entry, gpointer data) {
    GtkTreeModelFilter *model = GTK_TREE_MODEL_FILTER(data);
    TableFilter *filter = g_object_get_data(G_OBJECT(model), "admin-filter");
    g_free(filter->query);
    filter->query = g_utf8_casefold(gtk_entry_get_text(GTK_ENTRY(entry)), -1);
    g_strstrip(filter->query);
    gtk_tree_model_filter_refilter(model);
    update_table_count(GTK_TREE_MODEL(model), filter);
}

static void on_table_row_change(GtkTreeModel *model, GtkTreePath *path, GtkTreeIter *iter, gpointer data) {
    (void)path;
    (void)iter;
    update_table_count(model, data);
}

static void on_table_row_removed(GtkTreeModel *model, GtkTreePath *path, gpointer data) {
    (void)path;
    update_table_count(model, data);
}

static GtkWidget *admin_table_page(const char *name, const char *title, const char *placeholder,
                                   const char *const *groups, const char *const *columns,
                                   GtkListStore *store) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_name(page, name);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label(title, "page-title"), FALSE, FALSE, 0);

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *search = gtk_search_entry_new();
    gtk_widget_set_name(search, "admin-table-search");
    gtk_entry_set_placeholder_text(GTK_ENTRY(search), placeholder);
    gtk_box_pack_start(GTK_BOX(toolbar), search, TRUE, TRUE, 0);
    GtkWidget *combo = gtk_combo_box_text_new();
    gtk_widget_set_name(combo, "admin-table-group");
    for (size_t i = 0; groups[i]; ++i)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), groups[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
    gtk_box_pack_start(GTK_BOX(toolbar), combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), toolbar, FALSE, FALSE, 0);

    GtkWidget *card = ui_dashboard_card();
    GtkWidget *count = ui_dashboard_label("", "muted");
    gtk_widget_set_name(count, "admin-table-count");
    TableFilter *filter = g_new0(TableFilter, 1);
    filter->count = GTK_LABEL(count);
    GtkTreeModel *model = gtk_tree_model_filter_new(GTK_TREE_MODEL(store), NULL);
    gtk_tree_model_filter_set_visible_func(GTK_TREE_MODEL_FILTER(model), table_visible, filter, free_table_filter);
    g_object_set_data(G_OBJECT(model), "admin-filter", filter);
    g_signal_connect_object(search, "changed", G_CALLBACK(on_query_changed), model, 0);
    g_signal_connect_object(combo, "changed", G_CALLBACK(on_group_changed), model, 0);
    g_signal_connect(model, "row-inserted", G_CALLBACK(on_table_row_change), filter);
    g_signal_connect(model, "row-deleted", G_CALLBACK(on_table_row_removed), filter);

    GtkWidget *table = gtk_tree_view_new_with_model(model);
    gtk_widget_set_name(table, "admin-table");
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(table), FALSE);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(table)), GTK_SELECTION_NONE);
    g_object_set_data(G_OBJECT(page), "admin-table-widget", table);
    for (int i = 0; columns[i]; ++i) {
        GtkCellRenderer *text = gtk_cell_renderer_text_new();
        g_object_set(text, "xpad", 10, "ypad", 8, NULL);
        GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(columns[i], text, "text", i, NULL);
        gtk_tree_view_column_set_resizable(column, TRUE);
        gtk_tree_view_column_set_expand(column, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(table), column);
    }
    update_table_count(model, filter);
    g_object_unref(model);

    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 410);
    gtk_container_add(GTK_CONTAINER(scroll), table);
    gtk_box_pack_start(GTK_BOX(card), scroll, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), count, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), card, FALSE, FALSE, 0);
    return page;
}

static void free_review_board(gpointer data) {
    ReviewBoard *board = data;
    g_object_unref(board->logs);
    g_free(board);
}

static void update_pending_stat(ReviewBoard *board) {
    char *text = g_strdup_printf("%zu", board->pending);
    gtk_label_set_text(GTK_LABEL(board->pending_stat), text);
    g_free(text);
}

static void record_preview_action(ReviewBoard *board, int group, const char *action,
                                   const char *target, const char *note) {
    GDateTime *now = g_date_time_new_now_local();
    char *timestamp = g_date_time_format(now, "%Y-%m-%d %H:%M:%S");
    g_date_time_unref(now);
    AdminRow log = {.group = group, .cells = {timestamp, "admin01", action, target, note}};
    insert_admin_row(board->logs, &log, 0);
    g_free(timestamp);
}

static void on_review_question(GtkButton *button, gpointer data) {
    GtkWidget *card = data;
    ReviewBoard *board = g_object_get_data(G_OBJECT(card), "review-board");
    const ReviewQuestion *question = g_object_get_data(G_OBJECT(card), "review-question");
    gboolean approve = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "review-approve"));
    GtkWindow *window = GTK_WINDOW(gtk_widget_get_toplevel(card));
    GtkWidget *dialog = gtk_dialog_new_with_buttons(approve ? "Xác nhận phê duyệt" : "Yêu cầu sửa câu hỏi",
        window, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "Hủy", GTK_RESPONSE_CANCEL, approve ? "Phê duyệt" : "Trả về bản nháp", GTK_RESPONSE_ACCEPT, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 485, -1);
    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 18);
    gtk_box_pack_start(GTK_BOX(content), ui_dashboard_label(question->text, "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), ui_dashboard_label("Thao tác áp dụng cho câu hỏi mẫu.", "muted"), FALSE, FALSE, 8);
    GtkWidget *entry = NULL;
    GtkWidget *error = NULL;
    if (!approve) {
        entry = gtk_entry_new();
        gtk_widget_set_name(entry, "admin-review-note");
        gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Ghi chú cần sửa");
        gtk_entry_set_max_length(GTK_ENTRY(entry), 300);
        gtk_box_pack_start(GTK_BOX(content), entry, FALSE, FALSE, 0);
        error = ui_dashboard_label("", "muted");
        gtk_box_pack_start(GTK_BOX(content), error, FALSE, FALSE, 6);
    }
    gtk_widget_show_all(content);
    while (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        char *note = entry ? g_strdup(gtk_entry_get_text(GTK_ENTRY(entry))) : g_strdup("");
        g_strstrip(note);
        if (!approve && !*note) {
            gtk_label_set_text(GTK_LABEL(error), "Nhập lý do để giảng viên biết cần sửa gì.");
            g_free(note);
            continue;
        }
        const char *action = approve ? "Phê duyệt câu hỏi" : "Trả câu về bản nháp";
        const char *decision = approve ? "Đã phê duyệt" : "Đã trả về bản nháp";
        record_preview_action(board, 3, action, question->id, note);
        char *feedback = g_strdup_printf("%s · %s", decision, question->id);
        gtk_label_set_text(GTK_LABEL(board->feedback), feedback);
        gtk_widget_show(board->feedback);
        g_free(feedback);
        g_free(note);
        --board->pending;
        update_pending_stat(board);
        gtk_widget_set_visible(board->empty_queue, board->pending == 0);
        gtk_widget_destroy(card);
        break;
    }
    gtk_widget_destroy(dialog);
}

static GtkWidget *review_card(ReviewBoard *board, const ReviewQuestion *question) {
    GtkWidget *card = ui_dashboard_card();
    g_object_set_data(G_OBJECT(card), "review-board", board);
    g_object_set_data(G_OBJECT(card), "review-question", (gpointer)question);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(question->text, "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(question->metadata, "muted"), FALSE, FALSE, 0);
    GtkWidget *details = gtk_expander_new("Xem đáp án và giải thích");
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_pack_start(GTK_BOX(body), ui_dashboard_label(question->answers, "muted"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(body), ui_dashboard_label(question->explanation, "muted"), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(details), body);
    gtk_box_pack_start(GTK_BOX(card), details, FALSE, FALSE, 0);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *approve = gtk_button_new_with_label("Phê duyệt");
    GtkWidget *return_draft = gtk_button_new_with_label("Yêu cầu sửa");
    gtk_widget_set_name(approve, "admin-review-approve");
    gtk_widget_set_name(return_draft, "admin-review-return");
    gtk_style_context_add_class(gtk_widget_get_style_context(approve), GTK_STYLE_CLASS_SUGGESTED_ACTION);
    g_object_set_data(G_OBJECT(approve), "review-approve", GINT_TO_POINTER(TRUE));
    g_signal_connect(approve, "clicked", G_CALLBACK(on_review_question), card);
    g_signal_connect(return_draft, "clicked", G_CALLBACK(on_review_question), card);
    gtk_box_pack_start(GTK_BOX(actions), approve, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), return_draft, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), actions, FALSE, FALSE, 0);
    return card;
}

static GtkWidget *create_review_page(ReviewBoard *board, const ReviewQuestion *questions, size_t count) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Câu hỏi chờ duyệt", "page-title"), FALSE, FALSE, 0);
    board->feedback = ui_dashboard_label("", "muted");
    gtk_widget_set_name(board->feedback, "admin-review-feedback");
    gtk_widget_set_no_show_all(board->feedback, TRUE);
    gtk_box_pack_start(GTK_BOX(page), board->feedback, FALSE, FALSE, 0);
    board->empty_queue = ui_dashboard_label("Hàng đợi hiện không có câu hỏi.", "muted");
    gtk_widget_set_no_show_all(board->empty_queue, TRUE);
    gtk_widget_set_visible(board->empty_queue, count == 0);
    gtk_box_pack_start(GTK_BOX(page), board->empty_queue, FALSE, FALSE, 0);
    for (size_t i = 0; i < count; ++i)
        gtk_box_pack_start(GTK_BOX(page), review_card(board, &questions[i]), FALSE, FALSE, 0);
    return page;
}

typedef enum { ADD_USER, TOGGLE_LOCK, CHANGE_ROLE, RESET_PASSWORD, KICK_SESSION, CLOSE_ROOM, CANCEL_ROOM } AdminAction;

typedef struct {
    GtkTreeView *table;
    GtkListStore *store;
    GtkLabel *notice;
    ReviewBoard *board;
} AdminActions;

static gboolean has_account(GtkListStore *store, const char *username) {
    GtkTreeModel *model = GTK_TREE_MODEL(store);
    GtkTreeIter row;
    for (gboolean current = gtk_tree_model_get_iter_first(model, &row); current;
         current = gtk_tree_model_iter_next(model, &row)) {
        char *name;
        gtk_tree_model_get(model, &row, 0, &name, -1);
        gboolean same = g_strcmp0(name, username) == 0;
        g_free(name);
        if (same) return TRUE;
    }
    return FALSE;
}

static GtkEntry *admin_temporary_password(UiForm *form) {
    GtkEntry *entry = ui_form_entry(form, "Mật khẩu tạm", NULL, 128);
    gtk_widget_set_name(GTK_WIDGET(entry), "admin-temp-password");
    gtk_entry_set_visibility(entry, FALSE);
    gtk_entry_set_input_purpose(entry, GTK_INPUT_PURPOSE_PASSWORD);
    return entry;
}

static gboolean admin_password_valid(GtkEntry *password) {
    size_t size = strlen(gtk_entry_get_text(password));
    return size >= 8 && size <= 128;
}

static void add_preview_user(GtkWidget *parent, AdminActions *ui) {
    UiForm form = ui_form_create(parent, "Tạo tài khoản mẫu", "Tạo tài khoản");
    GtkEntry *username = ui_form_entry(&form, "Tên đăng nhập", NULL, 32);
    GtkEntry *name = ui_form_entry(&form, "Họ và tên", NULL, 100);
    GtkComboBoxText *role = ui_form_combo(&form, "Vai trò", roles + 1, G_N_ELEMENTS(roles) - 1);
    GtkEntry *password = admin_temporary_password(&form);
    gtk_label_set_text(form.status, "Mật khẩu tạm phải được đổi ở lần đăng nhập đầu.");
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        const char *login = gtk_entry_get_text(username);
        char *display_name = g_strdup(gtk_entry_get_text(name));
        g_strstrip(display_name);
        gboolean valid = ui_username_valid(login) && *display_name && admin_password_valid(password);
        if (!valid || has_account(ui->store, login)) {
            gtk_label_set_text(form.status, valid ? "Tên đăng nhập đã tồn tại." :
                "Nhập tên đăng nhập hợp lệ, họ tên và mật khẩu tạm dài 8–128 byte.");
            g_free(display_name);
            continue;
        }
        int index = gtk_combo_box_get_active(GTK_COMBO_BOX(role)) + 1;
        AdminRow row = {index + 1, {login, display_name, roles[index], "Hoạt động", "Ngoại tuyến", "Cần đổi"}};
        insert_admin_row(ui->store, &row, 0);
        record_preview_action(ui->board, 1, "Tạo tài khoản", login, roles[index]);
        gtk_label_set_text(ui->notice, "Đã thêm tài khoản mẫu.");
        char *count = g_strdup_printf("%d", gtk_tree_model_iter_n_children(GTK_TREE_MODEL(ui->store), NULL));
        gtk_label_set_text(GTK_LABEL(ui->board->users_stat), count);
        g_free(count);
        g_free(display_name);
        break;
    }
    gtk_widget_destroy(form.dialog);
}

static int select_new_role(GtkWidget *parent, int current) {
    UiForm form = ui_form_create(parent, "Đổi vai trò và thu hồi phiên", "Đổi vai trò");
    GtkComboBoxText *role = ui_form_combo(&form, "Vai trò mới", roles, G_N_ELEMENTS(roles));
    gtk_combo_box_set_active(GTK_COMBO_BOX(role), current - 1);
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    int selected = 0;
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        selected = gtk_combo_box_get_active(GTK_COMBO_BOX(role)) + 1;
        if (selected != current) break;
        selected = 0;
        gtk_label_set_text(form.status, "Chọn vai trò khác vai trò đang dùng.");
    }
    gtk_widget_destroy(form.dialog);
    return selected;
}

static gboolean reset_preview_password(GtkWidget *parent) {
    UiForm form = ui_form_create(parent, "Đặt lại mật khẩu và thu hồi phiên", "Đặt lại");
    GtkEntry *password = admin_temporary_password(&form);
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    gboolean accepted = FALSE;
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        if (admin_password_valid(password)) {
            accepted = TRUE;
            break;
        }
        gtk_label_set_text(form.status, "Mật khẩu tạm phải dài 8–128 byte.");
    }
    gtk_widget_destroy(form.dialog);
    return accepted;
}

static const char *update_preview_user(GtkWidget *button, AdminActions *ui, AdminAction action, AdminRow *row) {
    if (!strcmp(row->cells[0], "admin01")) {
        gtk_label_set_text(ui->notice, "Phiên quản trị mẫu hiện tại được bảo vệ.");
        return NULL;
    }
    switch (action) {
    case TOGGLE_LOCK: {
        gboolean locked = !strcmp(row->cells[3], "Đã khóa");
        const char *label = locked ? "Mở khóa tài khoản" : "Khóa tài khoản và thu hồi phiên";
        if (!ui_confirm(button, label, row->cells[0], locked ? "Mở khóa" : "Khóa")) return NULL;
        row->cells[3] = locked ? "Hoạt động" : "Đã khóa";
        row->cells[4] = "Ngoại tuyến";
        return locked ? "Mở khóa tài khoản" : "Khóa tài khoản";
    }
    case CHANGE_ROLE: {
        int role = select_new_role(button, row->group);
        if (!role) return NULL;
        row->group = role;
        row->cells[2] = roles[role - 1];
        row->cells[4] = "Ngoại tuyến";
        return "Đổi vai trò";
    }
    case RESET_PASSWORD:
        if (!reset_preview_password(button)) return NULL;
        row->cells[4] = "Ngoại tuyến";
        row->cells[5] = "Cần đổi";
        return "Đặt lại mật khẩu";
    case KICK_SESSION:
        if (strcmp(row->cells[4], "Đang kết nối")) {
            gtk_label_set_text(ui->notice, "Tài khoản này không có phiên đang kết nối.");
            return NULL;
        }
        if (!ui_confirm(button, "Ngắt phiên", row->cells[0], "Ngắt phiên")) return NULL;
        row->cells[4] = "Ngoại tuyến";
        return "Ngắt phiên";
    default:
        return NULL;
    }
}

static const char *update_preview_room(GtkWidget *button, AdminActions *ui, AdminAction action, AdminRow *row) {
    if (row->group != ROOM_WAITING + 1 && row->group != ROOM_RUNNING + 1) {
        gtk_label_set_text(ui->notice, "Chọn phòng chưa bắt đầu hoặc đang thi.");
        return NULL;
    }
    const char *label = action == CLOSE_ROOM ? "Đóng phòng cưỡng chế" : "Hủy phòng";
    if (!ui_confirm(button, label, row->cells[0], action == CLOSE_ROOM ? "Đóng phòng" : "Hủy phòng")) return NULL;
    row->group = (action == CLOSE_ROOM ? ROOM_FINISHED : ROOM_CANCELLED) + 1;
    row->cells[3] = action == CLOSE_ROOM ? "Đã kết thúc" : "Đã hủy";
    return label;
}

static void update_running_stat(AdminActions *ui) {
    GtkTreeModel *model = GTK_TREE_MODEL(ui->store);
    GtkTreeIter row;
    unsigned running = 0;
    for (gboolean found = gtk_tree_model_get_iter_first(model, &row); found; found = gtk_tree_model_iter_next(model, &row)) {
        int group;
        gtk_tree_model_get(model, &row, ADMIN_GROUP, &group, -1);
        running += group == ROOM_RUNNING + 1;
    }
    char *text = g_strdup_printf("%u", running);
    gtk_label_set_text(GTK_LABEL(ui->board->running_stat), text);
    g_free(text);
}

static void on_admin_action(GtkButton *button, gpointer data) {
    AdminActions *ui = data;
    AdminAction action = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "admin-action"));
    GtkWidget *widget = GTK_WIDGET(button);
    if (action == ADD_USER) {
        add_preview_user(widget, ui);
        return;
    }
    GtkTreeModel *model;
    GtkTreeIter selected, underlying;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(ui->table), &model, &selected)) {
        gtk_label_set_text(ui->notice, "Chọn một dòng trong bảng trước.");
        return;
    }
    gtk_tree_model_filter_convert_iter_to_child_iter(GTK_TREE_MODEL_FILTER(model), &underlying, &selected);
    GtkTreeModel *store = GTK_TREE_MODEL(ui->store);
    AdminRow row;
    char *cells[ADMIN_COLUMNS];
    gtk_tree_model_get(store, &underlying, ADMIN_GROUP, &row.group, -1);
    for (int i = 0; i < ADMIN_COLUMNS; ++i) {
        gtk_tree_model_get(store, &underlying, i, &cells[i], -1);
        row.cells[i] = cells[i];
    }
    gboolean room = action == CLOSE_ROOM || action == CANCEL_ROOM;
    const char *name = room ? update_preview_room(widget, ui, action, &row) : update_preview_user(widget, ui, action, &row);
    if (name) {
        write_admin_row(ui->store, &underlying, &row, 0);
        record_preview_action(ui->board, room ? 2 : 1, name, row.cells[0], room ? row.cells[3] : row.cells[2]);
        char *notice = g_strdup_printf("%s · %s", name, row.cells[0]);
        gtk_label_set_text(ui->notice, notice);
        g_free(notice);
        if (room) update_running_stat(ui);
    }
    for (size_t i = 0; i < G_N_ELEMENTS(cells); ++i) g_free(cells[i]);
}

static void add_admin_actions(GtkWidget *page, GtkListStore *store, ReviewBoard *board, gboolean rooms) {
    static const char *const titles[] = {
        "Tạo tài khoản", "Khóa / Mở khóa", "Đổi vai trò", "Đặt lại mật khẩu", "Ngắt phiên", "Đóng cưỡng chế", "Hủy phòng"
    };
    static const char *const names[] = {
        "admin-add-user", "admin-lock", "admin-role", "admin-reset", "admin-kick", "admin-close-room", "admin-cancel-room"
    };
    AdminActions *ui = g_new0(AdminActions, 1);
    ui->table = g_object_get_data(G_OBJECT(page), "admin-table-widget");
    ui->store = store;
    ui->board = board;
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(ui->table), GTK_SELECTION_SINGLE);
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    for (int action = rooms ? CLOSE_ROOM : ADD_USER; action <= (rooms ? CANCEL_ROOM : KICK_SESSION); ++action) {
        GtkWidget *button = gtk_button_new_with_label(titles[action]);
        gtk_widget_set_name(button, names[action]);
        g_object_set_data(G_OBJECT(button), "admin-action", GINT_TO_POINTER(action));
        g_signal_connect(button, "clicked", G_CALLBACK(on_admin_action), ui);
        gtk_box_pack_start(GTK_BOX(toolbar), button, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(page), toolbar, FALSE, FALSE, 0);
    gtk_box_reorder_child(GTK_BOX(page), toolbar, 2);
    ui->notice = GTK_LABEL(ui_dashboard_label("", "muted"));
    gtk_widget_set_name(GTK_WIDGET(ui->notice), "admin-action-notice");
    gtk_box_pack_start(GTK_BOX(page), GTK_WIDGET(ui->notice), FALSE, FALSE, 0);
    g_object_set_data_full(G_OBJECT(page), "admin-actions", ui, g_free);
}

static GtkWidget *stat_card(const char *title, GtkWidget *value) {
    GtkWidget *card = ui_dashboard_card();
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(title, "muted"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), value, FALSE, FALSE, 0);
    return card;
}

static GtkWidget *create_stats_page(ReviewBoard *board, size_t users, size_t running, gboolean preview) {
    static const double scores[] = {3.5, 5, 5.5, 6, 6.5, 6.5, 7, 7, 7.5, 8, 8, 8.5, 9, 9.5, 10};
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Thống kê hệ thống", "page-title"), FALSE, FALSE, 0);
    if (!preview) {
        gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Chưa có dữ liệu thống kê.", "muted"), FALSE, FALSE, 0);
        return page;
    }
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_set_homogeneous(GTK_BOX(row), TRUE);
    char *user_count = g_strdup_printf("%zu", users);
    char *running_count = g_strdup_printf("%zu", running);
    board->pending_stat = ui_dashboard_label("", "stat-value");
    board->users_stat = ui_dashboard_label(user_count, "stat-value");
    board->running_stat = ui_dashboard_label(running_count, "stat-value");
    gtk_widget_set_name(board->pending_stat, "admin-pending-stat");
    update_pending_stat(board);
    gtk_box_pack_start(GTK_BOX(row), stat_card("Tài khoản", board->users_stat), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), stat_card("Phòng đang thi", board->running_stat), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), stat_card("Câu chờ duyệt", board->pending_stat), TRUE, TRUE, 0);
    g_free(user_count);
    g_free(running_count);
    gtk_box_pack_start(GTK_BOX(page), row, FALSE, FALSE, 0);

    GtkWidget *card = ui_dashboard_card();
    GtkWidget *chart = ui_distribution_create();
    ui_distribution_set_scores(chart, scores, G_N_ELEMENTS(scores));
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Phổ điểm các bài nộp mẫu", "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), chart, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), card, FALSE, FALSE, 0);
    return page;
}

static GtkWidget *create_admin_dashboard(gboolean preview) {
    static const char *const user_groups[] = {"Tất cả vai trò", "Quản trị viên", "Giảng viên", "Sinh viên", NULL};
    static const char *const room_groups[] = {"Tất cả trạng thái", "Chưa bắt đầu", "Đang thi", "Đã kết thúc", "Đã hủy", NULL};
    static const char *const log_groups[] = {"Tất cả hoạt động", "Tài khoản", "Phòng thi", "Duyệt câu hỏi", NULL};
    static const char *const user_columns[] = {"Tài khoản", "Họ và tên", "Vai trò", "Trạng thái", "Phiên", "Mật khẩu tạm", NULL};
    static const char *const room_columns[] = {"Phòng thi", "Môn học", "Giảng viên", "Trạng thái", "Đã nộp", NULL};
    static const char *const log_columns[] = {"Thời điểm", "Tài khoản", "Hoạt động", "Đối tượng", "Ghi chú", NULL};
    static const AdminRow users[] = {
        {1, {"admin01", "Quản trị NetQuiz", "Quản trị viên", "Hoạt động", "Đang kết nối", ""}},
        {2, {"teacher01", "Nguyễn Thu Hà", "Giảng viên", "Hoạt động", "Đang kết nối", ""}},
        {3, {"student01", "Trần Minh Anh", "Sinh viên", "Hoạt động", "Đang kết nối", ""}},
        {3, {"student02", "Lê Hoàng Nam", "Sinh viên", "Đã khóa", "Ngoại tuyến", ""}},
    };
    static const AdminRow rooms[] = {
        {1, {"Kiểm tra giữa kỳ", "Lập trình mạng", "teacher01", "Chưa bắt đầu", "0/2"}},
        {2, {"Kiểm tra chương 3", "Mạng máy tính", "teacher01", "Đang thi", "7/20"}},
        {3, {"Kiểm tra chương 2", "Mạng máy tính", "teacher01", "Đã kết thúc", "14/14"}},
        {4, {"Kiểm tra bổ sung", "Lập trình mạng", "teacher01", "Đã hủy", "0/6"}},
    };
    static const AdminRow activity[] = {
        {3, {"2026-11-09 10:25", "teacher01", "Gửi duyệt câu hỏi", "Q-103", "Chờ quản trị viên duyệt"}},
        {2, {"2026-11-09 10:00", "teacher01", "Bắt đầu phòng", "Kiểm tra chương 3", "Thành công"}},
        {1, {"2026-11-09 09:52", "student01", "Đăng nhập", "student01", "Thành công"}},
        {3, {"2026-11-08 14:20", "admin01", "Phê duyệt câu hỏi", "Q-101", "Đã duyệt"}},
    };
    static const ReviewQuestion questions[] = {
        {"Q-103", "Lời gọi nào giúp theo dõi nhiều socket cùng lúc?",
         "Q-103 · Lập trình mạng · Luyện tập · teacher01",
         "A. select() (đáp án đúng)\nB. listen()\nC. socket()\nD. bind()",
         "select() theo dõi các file descriptor sẵn sàng để thực hiện I/O."},
        {"Q-104", "TCP xác định ranh giới giữa các thông điệp ứng dụng bằng cách nào?",
         "Q-104 · Lập trình mạng · Thi chính thức · teacher01",
         "A. Theo mỗi lần send()\nB. Theo mỗi segment\nC. Ứng dụng tự đóng khung (đáp án đúng)\nD. Theo kích thước bộ đệm",
         "TCP cung cấp dòng byte. Ứng dụng dùng header độ dài hoặc quy tắc đóng khung riêng."},
    };

    GtkListStore *user_store = create_admin_store();
    GtkListStore *room_store = create_admin_store();
    GtkListStore *log_store = create_admin_store();
    size_t running = 0;
    if (preview) {
        for (size_t i = 0; i < G_N_ELEMENTS(users); ++i)
            insert_admin_row(user_store, &users[i], -1);
        for (size_t i = 0; i < G_N_ELEMENTS(rooms); ++i) {
            insert_admin_row(room_store, &rooms[i], -1);
            running += rooms[i].group == ROOM_RUNNING + 1;
        }
        for (size_t i = 0; i < G_N_ELEMENTS(activity); ++i)
            insert_admin_row(log_store, &activity[i], -1);
    }

    GtkStack *stack;
    GtkWidget *dashboard = ui_dashboard_create("Quản trị viên", preview, &stack);
    gtk_widget_set_name(GTK_WIDGET(stack), "admin-pages");
    ReviewBoard *board = g_new0(ReviewBoard, 1);
    board->logs = log_store;
    board->pending = preview ? G_N_ELEMENTS(questions) : 0;
    g_object_set_data_full(G_OBJECT(dashboard), "admin-review-board", board, free_review_board);

    GtkWidget *people = admin_table_page("admin-users", "Quản lý người dùng", "Tìm tài khoản hoặc họ tên", user_groups, user_columns, user_store);
    GtkWidget *exam_rooms = admin_table_page("admin-rooms", "Phòng thi toàn hệ thống", "Tìm phòng thi hoặc môn học", room_groups, room_columns, room_store);
    GtkWidget *logs = admin_table_page("admin-logs", "Nhật ký hoạt động", "Tìm hoạt động, tài khoản hoặc đối tượng", log_groups, log_columns, log_store);
    if (preview) {
        add_admin_actions(people, user_store, board, FALSE);
        add_admin_actions(exam_rooms, room_store, board, TRUE);
    }
    ui_dashboard_add_page(stack, people, "users", "Người dùng");
    ui_dashboard_add_page(stack, exam_rooms, "rooms", "Phòng thi");
    ui_dashboard_add_page(stack, create_review_page(board, questions, board->pending), "review", "Duyệt câu hỏi");
    ui_dashboard_add_page(stack, logs, "logs", "Nhật ký");
    ui_dashboard_add_page(stack, create_stats_page(board, G_N_ELEMENTS(users), running, preview), "stats", "Thống kê");
    g_object_unref(user_store);
    g_object_unref(room_store);
    return dashboard;
}

GtkWidget *ui_admin_create(void) {
    return create_admin_dashboard(FALSE);
}

GtkWidget *ui_admin_preview_create(void) {
    return create_admin_dashboard(TRUE);
}
