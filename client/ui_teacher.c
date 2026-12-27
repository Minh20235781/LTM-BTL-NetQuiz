#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include "ui_room_rpc.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;
    const char *subject;
    RoomState state;
    unsigned int questions;
    unsigned int minutes;
    unsigned int assigned;
    const double *scores;
    size_t score_count;
    unsigned roster, easy, medium, hard;
    char *server_id;
    GHashTable *selected;
} TeacherRoom;

typedef struct {
    GPtrArray *rooms;
    GtkStack *tabs;
    GtkListBox *list;
    GtkComboBoxText *report;
    GtkWidget *report_body;
    GtkComboBox *filter;
    ClientSession *session;
    gboolean live;
} TeacherRooms;

typedef enum { QUESTION_DRAFT, QUESTION_UNDER_REVIEW, QUESTION_APPROVED } ReviewState;

typedef struct {
    const char *text;
    const char *subject;
    gboolean practice;
    const char *difficulty;
    const char *answers[4];
    unsigned int correct;
    ReviewState state;
    const char *review_note;
    const char *explanation;
} TeacherQuestion;

static const char *const students[] = {
    "student01 · Trần Minh Anh", "student02 · Lê Hoàng Nam",
    "student03 · Phạm Thu Trang", "student04 · Nguyễn Hải Long"
};
static const char *const difficulty[] = {"Dễ", "Trung bình", "Khó"};

static GtkWidget *filter_list(const char *empty_text) {
    GtkWidget *list = gtk_list_box_new();
    gtk_style_context_add_class(gtk_widget_get_style_context(list), "dashboard-list");
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(list), ui_dashboard_label(empty_text, "muted"));
    return list;
}

static void on_filter_changed(GtkComboBox *combo, gpointer data) {
    (void)combo;
    gtk_list_box_invalidate_filter(GTK_LIST_BOX(data));
}

static gboolean filter_category(GtkListBoxRow *row, gpointer data) {
    int selected = gtk_combo_box_get_active(GTK_COMBO_BOX(data));
    int category = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "category"));
    return selected <= 0 || selected == category;
}

static void bind_filter(GtkListBox *list, GtkComboBox *combo) {
    gtk_combo_box_set_active(combo, 0);
    gtk_list_box_set_filter_func(list, filter_category, g_object_ref(combo), g_object_unref);
    g_signal_connect_object(combo, "changed", G_CALLBACK(on_filter_changed), list, 0);
}

static void fill_card(GtkListBoxRow *existing, GtkWidget *card, int category) {
    GtkWidget *row = GTK_WIDGET(existing);
    GtkWidget *child = gtk_bin_get_child(GTK_BIN(row));
    if (child) gtk_widget_destroy(child);
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
    gtk_widget_set_margin_bottom(row, 10);
    g_object_set_data(G_OBJECT(row), "category", GINT_TO_POINTER(category));
    gtk_container_add(GTK_CONTAINER(row), card);
    gtk_widget_show_all(row);
    gtk_list_box_row_changed(GTK_LIST_BOX_ROW(row));
}

static GtkWidget *card_heading(const char *name, const char *metadata, GtkWidget *status) {
    GtkWidget *heading = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_pack_start(GTK_BOX(text), ui_dashboard_label(name, "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(text), ui_dashboard_label(metadata, "muted"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(heading), text, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(heading), status, FALSE, FALSE, 0);
    return heading;
}

static void free_room(gpointer data) {
    TeacherRoom *room = data;
    g_free((gpointer)room->name);
    g_free((gpointer)room->subject);
    g_free(room->server_id);
    if (room->selected) g_hash_table_unref(room->selected);
    g_free(room);
}

static void free_teacher_rooms(gpointer data) {
    TeacherRooms *board = data;
    g_ptr_array_unref(board->rooms);
    g_free(board);
}

static TeacherRoom *copy_room(const TeacherRoom *room) {
    TeacherRoom *copy = g_new(TeacherRoom, 1);
    *copy = *room;
    copy->name = g_strdup(room->name);
    copy->subject = g_strdup(room->subject);
    return copy;
}

static void show_teacher_room(TeacherRooms *board, GtkListBoxRow *row, TeacherRoom *room);

static const char *read_field(const char **next, const char *end) {
    const char *value = *next;
    const char *zero = memchr(value, 0, (size_t)(end - value));
    if (!zero) return NULL;
    *next = zero + 1;
    return value;
}

static void assign_live_students(GtkButton *button, TeacherRooms *board, TeacherRoom *room) {
    UiForm form = ui_form_create(GTK_WIDGET(button), "Chỉ định thí sinh", "Lưu danh sách");
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(scroll, -1, 270);
    gtk_widget_set_hexpand(scroll, TRUE);
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_add(GTK_CONTAINER(scroll), list);
    gtk_grid_attach(form.grid, scroll, 0, 0, 2, 1);
    gboolean loaded = TRUE;
    /* Lấy từng trang, rồi hiển thị danh sách cuộn với checkbox có sẵn của GTK. */
    for (int offset = 0; loaded; offset += 50) {
        GString *request = g_string_new(NULL);
        GString *reply = g_string_new(NULL);
        char page[16];
        g_snprintf(page, sizeof(page), "%d", offset);
        ui_room_field(request, "");
        ui_room_field(request, page);
        const char *error = ui_room_rpc(form.dialog, board->session,
            REQ_LIST_STUDENTS, RES_LIST_STUDENTS, request, reply);
        g_string_free(request, TRUE);
        int rows = 0;
        if (!error) {
            const char *next = reply->str;
            const char *end = next + reply->len;
            while (next < end) {
                const char *username = read_field(&next, end);
                const char *name = read_field(&next, end);
                if (!username || !name || !ui_username_valid(username)) {
                    error = "Danh sách từ máy chủ không hợp lệ.";
                    break;
                }
                char *label = g_strdup_printf("%s · %s", username, name);
                GtkWidget *check = gtk_check_button_new_with_label(label);
                g_free(label);
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), g_hash_table_contains(room->selected, username));
                g_object_set_data_full(G_OBJECT(check), "username", g_strdup(username), g_free);
                gtk_box_pack_start(GTK_BOX(list), check, FALSE, FALSE, 0);
                ++rows;
            }
        }
        g_string_free(reply, TRUE);
        if (error) {
            gtk_label_set_text(form.status, error);
            gtk_dialog_set_response_sensitive(GTK_DIALOG(form.dialog), GTK_RESPONSE_ACCEPT, FALSE);
            loaded = FALSE;
        }
        if (rows < 50) break;
    }
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        GString *request = g_string_new(NULL);
        ui_room_field(request, room->server_id);
        GHashTable *selected = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        GList *checks = gtk_container_get_children(GTK_CONTAINER(list));
        for (GList *item = checks; item; item = item->next) {
            if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(item->data))) {
                const char *username = g_object_get_data(G_OBJECT(item->data), "username");
                ui_room_field(request, username);
                g_hash_table_add(selected, g_strdup(username));
            }
        }
        g_list_free(checks);
        const char *error = ui_room_rpc(form.dialog, board->session,
            REQ_ASSIGN_STUDENTS, RES_ASSIGN_STUDENTS, request, NULL);
        g_string_free(request, TRUE);
        if (!error) {
            g_hash_table_unref(room->selected);
            room->selected = selected;
            room->assigned = g_hash_table_size(selected);
            break;
        }
        g_hash_table_unref(selected);
        gtk_label_set_text(form.status, error);
        if (board->session->sockfd < 0) {
            gtk_dialog_set_response_sensitive(GTK_DIALOG(form.dialog), GTK_RESPONSE_ACCEPT, FALSE);
        }
    }
    gtk_widget_destroy(form.dialog);
}

static void on_assign_students(GtkButton *button, gpointer data) {
    TeacherRooms *board = data;
    GtkListBoxRow *row = GTK_LIST_BOX_ROW(gtk_widget_get_ancestor(GTK_WIDGET(button), GTK_TYPE_LIST_BOX_ROW));
    TeacherRoom *room = g_object_get_data(G_OBJECT(row), "teacher-room");
    if (board->live) {
        assign_live_students(button, board, room);
        ui_live_set(GTK_WIDGET(board->list), NULL, 0, NULL);
        show_teacher_room(board, row, room);
        return;
    }
    UiForm form = ui_form_create(GTK_WIDGET(button), "Chỉ định thí sinh", "Lưu danh sách");
    GtkWidget *checks[G_N_ELEMENTS(students)];
    for (size_t i = 0; i < G_N_ELEMENTS(students); ++i) {
        checks[i] = gtk_check_button_new_with_label(students[i]);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(checks[i]), (room->roster & (1u << i)) != 0);
        gtk_grid_attach(form.grid, checks[i], 0, (int)i, 2, 1);
    }
    gtk_label_set_text(form.status, room->name);
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    gboolean accepted = gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT;
    if (accepted) {
        room->roster = 0;
        room->assigned = 0;
        for (size_t i = 0; i < G_N_ELEMENTS(checks); ++i) {
            if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(checks[i]))) {
                room->roster |= 1u << i;
                ++room->assigned;
            }
        }
    }
    gtk_widget_destroy(form.dialog);
    if (accepted) show_teacher_room(board, row, room);
}

static void on_start_room(GtkButton *button, gpointer data) {
    TeacherRooms *board = data;
    GtkListBoxRow *row = GTK_LIST_BOX_ROW(gtk_widget_get_ancestor(GTK_WIDGET(button), GTK_TYPE_LIST_BOX_ROW));
    TeacherRoom *room = g_object_get_data(G_OBJECT(row), "teacher-room");
    if (room->state != ROOM_WAITING || !room->assigned) return;
    g_autofree char *message = g_strdup_printf(
        "%s\n\nSinh viên có 5 phút để vào sảnh và chuẩn bị. Hết thời gian này, "
        "người trong sảnh tự động vào thi, người vắng mặt nhận 0 điểm.", room->name);
    if (ui_confirm(GTK_WIDGET(button), board->live ? "Bắt đầu ca thi" : "Bắt đầu phòng thi mẫu",
                   message, "Bắt đầu")) {
        if (board->live) {
            GString *request = g_string_new(NULL);
            ui_room_field(request, room->server_id);
            const char *error = ui_room_rpc(GTK_WIDGET(button), board->session,
                REQ_START_ROOM, REQ_START_ROOM, request, NULL);
            g_string_free(request, TRUE);
            if (error) {
                GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(button))),
                    GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_CLOSE, "%s", error);
                gtk_dialog_run(GTK_DIALOG(dialog));
                gtk_widget_destroy(dialog);
                return;
            }
        }
        room->state = ROOM_RUNNING;
        if (board->live) ui_live_set(GTK_WIDGET(board->list), NULL, 0, NULL);
        gtk_combo_box_set_active(board->filter, 0);
        show_teacher_room(board, row, room);
    }
}

static void load_report(GtkButton *button, gpointer data) {
    TeacherRooms *board = data;
    int index = gtk_combo_box_get_active(GTK_COMBO_BOX(board->report));
    if (index < 0) {
        if (button) gtk_widget_set_tooltip_text(GTK_WIDGET(button), "Chọn một phòng trước.");
        return;
    }
    TeacherRoom *room = g_ptr_array_index(board->rooms, index);
    GtkWidget *report = ui_room_results(board->session, room->server_id);
    GtkWidget *old = gtk_bin_get_child(GTK_BIN(board->report_body));
    if (old) gtk_widget_destroy(old);
    gtk_container_add(GTK_CONTAINER(board->report_body), report);
    gtk_widget_show_all(report);
}

static void open_report(GtkButton *button, gpointer data) {
    TeacherRooms *board = data;
    GtkWidget *row = gtk_widget_get_ancestor(GTK_WIDGET(button), GTK_TYPE_LIST_BOX_ROW);
    gtk_combo_box_set_active(GTK_COMBO_BOX(board->report), gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(row)));
    gtk_stack_set_visible_child_name(board->tabs, "report");
}

static void show_teacher_room(TeacherRooms *board, GtkListBoxRow *row, TeacherRoom *room) {
    char *details = g_strdup_printf("%s  ·  %u câu  ·  %u phút  ·  %u thí sinh được chỉ định",
                                    room->subject, room->questions, room->minutes, room->assigned);
    GtkWidget *card = ui_dashboard_card();
    GtkWidget *heading = card_heading(room->name, details, ui_dashboard_room_status(room->state));
    g_free(details);
    gtk_box_pack_start(GTK_BOX(card), heading, FALSE, FALSE, 0);
    if (room->easy + room->medium + room->hard == room->questions) {
        char *levels = g_strdup_printf("Cơ cấu  %u dễ · %u trung bình · %u khó", room->easy, room->medium, room->hard);
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(levels, "muted"), FALSE, FALSE, 0);
        g_free(levels);
    }
    if (room->state == ROOM_WAITING) {
        GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *assign = gtk_button_new_with_label("Chỉ định thí sinh");
        gtk_widget_set_name(assign, "teacher-assign");
        g_signal_connect(assign, "clicked", G_CALLBACK(on_assign_students), board);
        gtk_box_pack_start(GTK_BOX(actions), assign, FALSE, FALSE, 0);
        {
            GtkWidget *start = gtk_button_new_with_label("Bắt đầu ca thi");
            gtk_widget_set_name(start, "teacher-start");
            gtk_widget_set_sensitive(start, room->assigned > 0);
            gtk_widget_set_tooltip_text(start, "Chọn ít nhất một thí sinh trước khi bắt đầu.");
            g_signal_connect(start, "clicked", G_CALLBACK(on_start_room), board);
            gtk_box_pack_start(GTK_BOX(actions), start, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(card), actions, FALSE, FALSE, 0);
    }
    if (board->live) {
        GtkWidget *view = gtk_button_new_with_label("Xem kết quả");
        gtk_widget_set_name(view, "teacher-results");
        gtk_widget_set_halign(view, GTK_ALIGN_START);
        g_signal_connect(view, "clicked", G_CALLBACK(open_report), board);
        gtk_container_add(GTK_CONTAINER(card), view);
    }
    fill_card(row, card, room->state + 1);
}

static void insert_room_row(TeacherRooms *board, TeacherRoom *room, int position) {
    GtkListBoxRow *row = GTK_LIST_BOX_ROW(gtk_list_box_row_new());
    g_object_set_data(G_OBJECT(row), "teacher-room", room);
    gtk_list_box_insert(board->list, GTK_WIDGET(row), position);
    show_teacher_room(board, row, room);
}

static void on_create_room(GtkButton *button, gpointer data) {
    TeacherRooms *board = data;
    UiForm form = ui_form_create(GTK_WIDGET(button), board->live ? "Tạo phòng thi" : "Tạo phòng thi mẫu", "Tạo phòng");
    const char *subjects[] = {"Lập trình mạng", "Mạng máy tính"};
    GtkEntry *name = ui_form_entry(&form, "Tên phòng", NULL, 100);
    GtkComboBoxText *subject = ui_form_combo(&form, "Môn học", subjects,
                                             board->live ? 0 : G_N_ELEMENTS(subjects));
    if (board->live) {
        const char *error = ui_subjects_load(GTK_WIDGET(button), board->session, subject);
        if (error || gtk_combo_box_get_active(GTK_COMBO_BOX(subject)) < 0) {
            gtk_label_set_text(form.status, error ? error : "Cơ sở dữ liệu chưa có môn học.");
            gtk_dialog_set_response_sensitive(GTK_DIALOG(form.dialog), GTK_RESPONSE_ACCEPT, FALSE);
        }
    }
    GtkSpinButton *minutes = ui_form_spin(&form, "Thời gian (phút)", 1, 180, 30);
    GtkSpinButton *easy = ui_form_spin(&form, "Số câu dễ", 0, 100, board->live ? 1 : 10);
    GtkSpinButton *medium = ui_form_spin(&form, "Số câu trung bình", 0, 100, board->live ? 1 : 7);
    GtkSpinButton *hard = ui_form_spin(&form, "Số câu khó", 0, 100, board->live ? 1 : 3);
    gtk_widget_set_name(GTK_WIDGET(name), "room-name");
    gtk_widget_set_name(GTK_WIDGET(subject), "room-subject");
    gtk_widget_set_name(GTK_WIDGET(easy), "room-easy");
    gtk_widget_set_name(GTK_WIDGET(medium), "room-medium");
    gtk_widget_set_name(GTK_WIDGET(hard), "room-hard");
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        char *title = g_strdup(gtk_entry_get_text(name));
        g_strstrip(title);
        int e = gtk_spin_button_get_value_as_int(easy);
        int m = gtk_spin_button_get_value_as_int(medium);
        int h = gtk_spin_button_get_value_as_int(hard);
        int n = e + m + h;
        if (!*title || n < 1 || n > 100) {
            gtk_label_set_text(form.status, *title ? "Chọn từ 1 đến 100 câu cho cả ba độ khó." : "Nhập tên phòng.");
            g_free(title);
            continue;
        }
        TeacherRoom *room = g_new0(TeacherRoom, 1);
        room->name = title;
        room->subject = gtk_combo_box_text_get_active_text(subject);
        room->state = ROOM_WAITING;
        room->questions = (unsigned)n;
        room->minutes = (unsigned)gtk_spin_button_get_value_as_int(minutes);
        room->easy = (unsigned)e;
        room->medium = (unsigned)m;
        room->hard = (unsigned)h;
        if (board->live) {
            GString *request = g_string_new(NULL);
            GString *reply = g_string_new(NULL);
            ui_room_field(request, room->name);
            ui_room_field(request, gtk_combo_box_get_active_id(GTK_COMBO_BOX(subject)));
            int values[] = {n, (int)room->minutes, e, m, h};
            for (size_t i = 0; i < G_N_ELEMENTS(values); ++i) {
                char value[16];
                g_snprintf(value, sizeof(value), "%d", values[i]);
                ui_room_field(request, value);
            }
            const char *error = ui_room_rpc(form.dialog, board->session,
                REQ_CREATE_ROOM, RES_CREATE_ROOM, request, reply);
            g_string_free(request, TRUE);
            if (!error && reply->len && memchr(reply->str, 0, reply->len)) {
                room->server_id = g_strdup(reply->str);
                room->selected = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
            }
            if (!room->server_id) {
                free_room(room);
                int have_easy, have_medium, have_hard;
                if (error && sscanf(reply->str, "NOT_ENOUGH_QUESTIONS|%d|%d|%d",
                                    &have_easy, &have_medium, &have_hard) == 3) {
                    char *message = g_strdup_printf(
                        "Câu thi đã duyệt (dễ / trung bình / khó)\n"
                        "Hiện có %d / %d / %d. Còn thiếu %d / %d / %d.",
                        have_easy, have_medium, have_hard,
                        MAX(0, e - have_easy), MAX(0, m - have_medium), MAX(0, h - have_hard));
                    gtk_label_set_text(form.status, message);
                    g_free(message);
                } else {
                    gtk_label_set_text(form.status, error ? error : "Phản hồi tạo phòng không hợp lệ.");
                }
                g_string_free(reply, TRUE);
                if (board->session->sockfd < 0)
                    gtk_dialog_set_response_sensitive(GTK_DIALOG(form.dialog), GTK_RESPONSE_ACCEPT, FALSE);
                continue;
            }
            g_string_free(reply, TRUE);
        }
        g_ptr_array_insert(board->rooms, 0, room);
        gtk_combo_box_text_prepend(board->report, room->server_id, room->name);
        gtk_combo_box_set_active(GTK_COMBO_BOX(board->report), 0);
        gtk_combo_box_set_active(board->filter, 0);
        insert_room_row(board, room, 0);
        if (board->live) ui_live_set(GTK_WIDGET(board->list), NULL, 0, NULL);
        GtkWidget *scroll = gtk_widget_get_ancestor(GTK_WIDGET(board->list), GTK_TYPE_SCROLLED_WINDOW);
        if (scroll) gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll)), 0);
        break;
    }
    gtk_widget_destroy(form.dialog);
}

static void load_live_rooms(TeacherRooms *board, const GPtrArray *rooms);

static void replace_rooms(TeacherRooms *board, GPtrArray *rooms) {
    GtkComboBox *combo = GTK_COMBO_BOX(board->report);
    g_autofree char *id = g_strdup(gtk_combo_box_get_active_id(combo));
    ui_clear_box(GTK_WIDGET(board->list));
    gtk_combo_box_text_remove_all(board->report);
    g_ptr_array_set_size(board->rooms, 0);
    load_live_rooms(board, rooms);
    if (id) gtk_combo_box_set_active_id(combo, id);
}

static void sync_rooms(gpointer data, char **fields) {
    if (!fields) return;
    g_autoptr(GPtrArray) rooms = ui_parse_rooms(fields);
    if (rooms) replace_rooms(data, rooms);
}

static void refresh_live_rooms(GtkButton *button, gpointer data) {
    TeacherRooms *board = data;
    const char *error = NULL;
    g_autoptr(GPtrArray) rooms = ui_room_list(GTK_WIDGET(button), board->session, &error);
    gtk_widget_set_tooltip_text(GTK_WIDGET(button), error);
    if (rooms) {
        ui_live_set(GTK_WIDGET(board->list), NULL, 0, NULL);
        replace_rooms(board, rooms);
    }
}

static GtkWidget *create_rooms_page(TeacherRooms *board, gboolean preview) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Phòng thi của tôi", "page-title"), FALSE, FALSE, 0);
    GtkWidget *filter = gtk_combo_box_text_new();
    gtk_widget_set_name(filter, "teacher-room-filter");
    const char *options[] = {"Tất cả trạng thái", "Chưa bắt đầu", "Đang thi", "Đã kết thúc", "Đã hủy"};
    for (size_t i = 0; i < G_N_ELEMENTS(options); ++i)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(filter), options[i]);
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_pack_start(GTK_BOX(controls), filter, FALSE, FALSE, 0);
    if (board->live) {
        GtkWidget *refresh = gtk_button_new_with_label("Làm mới");
        g_signal_connect(refresh, "clicked", G_CALLBACK(refresh_live_rooms), board);
        gtk_box_pack_start(GTK_BOX(controls), refresh, FALSE, FALSE, 0);
    }
    if (preview || board->live) {
        GtkWidget *create = gtk_button_new_with_label("Tạo phòng");
        gtk_widget_set_name(create, "teacher-create-room");
        gtk_style_context_add_class(gtk_widget_get_style_context(create), GTK_STYLE_CLASS_SUGGESTED_ACTION);
        g_signal_connect(create, "clicked", G_CALLBACK(on_create_room), board);
        gtk_box_pack_end(GTK_BOX(controls), create, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(page), controls, FALSE, FALSE, 0);
    GtkWidget *list = filter_list("Không có phòng phù hợp.");
    gtk_widget_set_name(list, "teacher-room-list");
    board->list = GTK_LIST_BOX(list);
    board->filter = GTK_COMBO_BOX(filter);
    bind_filter(board->list, board->filter);
    for (guint i = 0; i < board->rooms->len; ++i)
        insert_room_row(board, g_ptr_array_index(board->rooms, i), -1);
    if (board->live) {
        ui_live_bind(list, board->session, REQ_LIST_ROOMS, RES_LIST_ROOMS, sync_rooms, board);
        ui_live_set(list, NULL, 0, NULL);
    }
    gtk_box_pack_start(GTK_BOX(page), list, FALSE, FALSE, 0);
    return page;
}

static GtkWidget *review_status(ReviewState state) {
    const char *text = "Bản nháp";
    const char *style = "neutral";
    if (state == QUESTION_UNDER_REVIEW) {
        text = "Chờ duyệt";
        style = "pending";
    } else if (state == QUESTION_APPROVED) {
        text = "Đã duyệt";
        style = "positive";
    }
    GtkWidget *label = ui_dashboard_label(text, style);
    gtk_style_context_add_class(gtk_widget_get_style_context(label), "state-label");
    gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
    return label;
}

static void on_edit_draft(GtkButton *button, gpointer data);
static void on_send_review(GtkButton *button, gpointer data);

static void free_question(gpointer data) {
    TeacherQuestion *question = data;
    g_free((gpointer)question->text);
    g_free((gpointer)question->subject);
    g_free((gpointer)question->review_note);
    g_free((gpointer)question->explanation);
    for (size_t i = 0; i < G_N_ELEMENTS(question->answers); ++i)
        g_free((gpointer)question->answers[i]);
    g_free(question);
}

static TeacherQuestion *copy_question(const TeacherQuestion *source) {
    TeacherQuestion *copy = g_new(TeacherQuestion, 1);
    *copy = *source;
    copy->text = g_strdup(source->text);
    copy->subject = g_strdup(source->subject);
    copy->review_note = g_strdup(source->review_note);
    copy->explanation = g_strdup(source->explanation);
    for (size_t i = 0; i < G_N_ELEMENTS(source->answers); ++i)
        copy->answers[i] = g_strdup(source->answers[i]);
    return copy;
}

static void show_question(GtkListBox *list, GtkListBoxRow *row, TeacherQuestion *question) {
    GtkWidget *card = ui_dashboard_card();
    char *metadata = g_strdup_printf("%s  ·  %s  ·  %s", question->subject, question->difficulty,
                                      question->practice ? "Luyện tập" : "Thi chính thức");
    GtkWidget *heading = card_heading(question->text, metadata, review_status(question->state));
    g_free(metadata);
    gtk_box_pack_start(GTK_BOX(card), heading, FALSE, FALSE, 0);
    if (question->review_note) {
        char *text = g_strdup_printf("Ghi chú duyệt · %s", question->review_note);
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(text, "muted"), FALSE, FALSE, 0);
        g_free(text);
    }
    GtkWidget *answers = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    for (size_t i = 0; i < G_N_ELEMENTS(question->answers); ++i) {
        char *text = g_strdup_printf("%c. %s%s", (int)('A' + i), question->answers[i],
                                     i == question->correct ? " (đáp án đúng)" : "");
        gtk_box_pack_start(GTK_BOX(answers), ui_dashboard_label(text, "muted"), FALSE, FALSE, 0);
        g_free(text);
    }
    if (question->explanation && *question->explanation)
        gtk_box_pack_start(GTK_BOX(answers), ui_dashboard_label(question->explanation, "muted"), FALSE, FALSE, 0);
    GtkWidget *details = gtk_expander_new("Xem phương án và giải thích");
    gtk_container_add(GTK_CONTAINER(details), answers);
    gtk_box_pack_start(GTK_BOX(card), details, FALSE, FALSE, 0);
    if (question->state == QUESTION_DRAFT) {
        GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *edit = gtk_button_new_with_label("Sửa bản nháp");
        GtkWidget *send = gtk_button_new_with_label("Gửi duyệt");
        gtk_widget_set_name(edit, "teacher-edit-draft");
        gtk_widget_set_name(send, "teacher-send-review");
        g_signal_connect(edit, "clicked", G_CALLBACK(on_edit_draft), list);
        g_signal_connect(send, "clicked", G_CALLBACK(on_send_review), list);
        gtk_box_pack_start(GTK_BOX(actions), edit, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(actions), send, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(card), actions, FALSE, FALSE, 0);
    }
    if (!row) {
        row = GTK_LIST_BOX_ROW(gtk_list_box_row_new());
        gtk_container_add(GTK_CONTAINER(list), GTK_WIDGET(row));
    }
    if (g_object_get_data(G_OBJECT(row), "teacher-question") != question)
        g_object_set_data_full(G_OBJECT(row), "teacher-question", question, free_question);
    fill_card(row, card, question->practice ? 2 : 1);
}

static gboolean has_text(const char *text) {
    return text[strspn(text, " \t\r\n")] != '\0';
}

static void edit_question(GtkWidget *button, GtkListBox *list, GtkListBoxRow *row) {
    const TeacherQuestion *old = row ? g_object_get_data(G_OBJECT(row), "teacher-question") : NULL;
    if (old && old->state != QUESTION_DRAFT) return;
    UiForm form = ui_form_create(button, old ? "Sửa câu hỏi nháp" : "Soạn câu hỏi nháp", "Lưu bản nháp");
    const char *usage[] = {"Thi chính thức", "Luyện tập"};
    const char *answer_names[] = {"A", "B", "C", "D"};
    GtkEntry *subject = ui_form_entry(&form, "Môn học", old ? old->subject : NULL, 100);
    GtkComboBoxText *mode = ui_form_combo(&form, "Mục đích", usage, G_N_ELEMENTS(usage));
    GtkComboBoxText *level = ui_form_combo(&form, "Độ khó", difficulty, G_N_ELEMENTS(difficulty));
    GtkEntry *question = ui_form_entry(&form, "Câu hỏi", old ? old->text : NULL, 600);
    GtkEntry *answers[G_N_ELEMENTS(answer_names)];
    for (size_t i = 0; i < G_N_ELEMENTS(answers); ++i) {
        char label[20];
        g_snprintf(label, sizeof(label), "Phương án %s", answer_names[i]);
        answers[i] = ui_form_entry(&form, label, old ? old->answers[i] : NULL, 240);
    }
    GtkComboBoxText *correct = ui_form_combo(&form, "Đáp án đúng", answer_names, G_N_ELEMENTS(answer_names));
    GtkEntry *explanation = ui_form_entry(&form, "Giải thích", old ? old->explanation : NULL, 400);
    if (old) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(mode), old->practice);
        gtk_combo_box_set_active(GTK_COMBO_BOX(correct), (int)old->correct);
        for (size_t i = 0; i < G_N_ELEMENTS(difficulty); ++i)
            if (!strcmp(old->difficulty, difficulty[i])) gtk_combo_box_set_active(GTK_COMBO_BOX(level), (int)i);
    }
    gtk_label_set_text(form.status, "Bản nháp được giữ trong cửa sổ xem trước.");
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        TeacherQuestion draft = {
            .text = gtk_entry_get_text(question),
            .subject = gtk_entry_get_text(subject),
            .practice = gtk_combo_box_get_active(GTK_COMBO_BOX(mode)) == 1,
            .difficulty = difficulty[gtk_combo_box_get_active(GTK_COMBO_BOX(level))],
            .correct = (unsigned)gtk_combo_box_get_active(GTK_COMBO_BOX(correct)),
            .state = QUESTION_DRAFT,
            .review_note = old ? old->review_note : NULL,
            .explanation = gtk_entry_get_text(explanation),
        };
        gboolean valid = has_text(draft.text) && has_text(draft.subject) && has_text(draft.explanation);
        for (size_t i = 0; i < G_N_ELEMENTS(answers); ++i) {
            draft.answers[i] = gtk_entry_get_text(answers[i]);
            valid = valid && has_text(draft.answers[i]);
        }
        if (valid) {
            show_question(list, row, copy_question(&draft));
            gtk_combo_box_set_active(g_object_get_data(G_OBJECT(list), "question-filter"), 0);
            break;
        }
        gtk_label_set_text(form.status, "Nhập môn học, câu hỏi, bốn phương án và phần giải thích.");
    }
    gtk_widget_destroy(form.dialog);
}

static void on_create_draft(GtkButton *button, gpointer data) {
    edit_question(GTK_WIDGET(button), GTK_LIST_BOX(data), NULL);
}

static void on_edit_draft(GtkButton *button, gpointer data) {
    GtkWidget *widget = GTK_WIDGET(button);
    GtkListBoxRow *row = GTK_LIST_BOX_ROW(gtk_widget_get_ancestor(widget, GTK_TYPE_LIST_BOX_ROW));
    edit_question(widget, GTK_LIST_BOX(data), row);
}

static void on_send_review(GtkButton *button, gpointer data) {
    GtkWidget *widget = GTK_WIDGET(button);
    GtkListBoxRow *row = GTK_LIST_BOX_ROW(gtk_widget_get_ancestor(widget, GTK_TYPE_LIST_BOX_ROW));
    TeacherQuestion *question = g_object_get_data(G_OBJECT(row), "teacher-question");
    if (question->state == QUESTION_DRAFT &&
        ui_confirm(widget, "Gửi câu hỏi mẫu đi duyệt", question->text, "Gửi duyệt")) {
        question->state = QUESTION_UNDER_REVIEW;
        g_free((gpointer)question->review_note);
        question->review_note = NULL;
        show_question(GTK_LIST_BOX(data), row, question);
    }
}

static GtkWidget *create_questions_page(const TeacherQuestion *questions, size_t count, gboolean preview) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Ngân hàng câu hỏi", "page-title"), FALSE, FALSE, 0);
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *filter = gtk_combo_box_text_new();
    gtk_widget_set_name(filter, "teacher-question-filter");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(filter), "Tất cả mục đích");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(filter), "Thi chính thức");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(filter), "Luyện tập");
    gtk_box_pack_start(GTK_BOX(controls), filter, FALSE, FALSE, 0);
    GtkWidget *list = filter_list("Không có câu hỏi phù hợp.");
    gtk_widget_set_name(list, "teacher-question-list");
    bind_filter(GTK_LIST_BOX(list), GTK_COMBO_BOX(filter));
    g_object_set_data(G_OBJECT(list), "question-filter", filter);
    if (preview) {
        GtkWidget *create = gtk_button_new_with_label("Soạn câu hỏi");
        gtk_widget_set_name(create, "teacher-add-draft");
        gtk_style_context_add_class(gtk_widget_get_style_context(create), GTK_STYLE_CLASS_SUGGESTED_ACTION);
        g_signal_connect_object(create, "clicked", G_CALLBACK(on_create_draft), list, 0);
        gtk_box_pack_end(GTK_BOX(controls), create, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(page), controls, FALSE, FALSE, 0);
    for (size_t i = 0; i < count; ++i)
        show_question(GTK_LIST_BOX(list), NULL, copy_question(&questions[i]));
    gtk_box_pack_start(GTK_BOX(page), list, FALSE, FALSE, 0);
    return page;
}

typedef struct {
    TeacherRooms *board;
    GtkWidget *summary;
    GtkWidget *chart;
} TeacherReport;

static void on_report_room_changed(GtkComboBox *combo, gpointer data) {
    TeacherReport *report = data;
    int selected = gtk_combo_box_get_active(combo);
    const TeacherRoom *room = selected < 0 ? NULL : g_ptr_array_index(report->board->rooms, selected);
    gtk_widget_set_visible(report->chart, room && room->score_count > 0);
    if (!room || room->score_count == 0) {
        gtk_label_set_text(GTK_LABEL(report->summary), room ? "Phòng này chưa có bài nộp." : "Chưa có phòng thi.");
        return;
    }
    double sum = 0;
    for (size_t i = 0; i < room->score_count; ++i)
        sum += room->scores[i];
    char *text = g_strdup_printf("Đã nộp %zu/%u bài  ·  Điểm trung bình %.2f/10",
                                  room->score_count, room->assigned, sum / room->score_count);
    gtk_label_set_text(GTK_LABEL(report->summary), text);
    g_free(text);
    ui_distribution_set_scores(report->chart, room->scores, room->score_count);
}

static void report_selection_changed(GtkComboBox *combo, gpointer data) {
    TeacherRooms *board = data;
    GtkWidget *old = gtk_bin_get_child(GTK_BIN(board->report_body));
    if (old) gtk_widget_destroy(old);
    if (gtk_combo_box_get_active(combo) >= 0) load_report(NULL, board);
}

static GtkWidget *create_report_page(TeacherRooms *board) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Báo cáo và thống kê", "page-title"), FALSE, FALSE, 0);
    GtkWidget *selector = gtk_combo_box_text_new();
    board->report = GTK_COMBO_BOX_TEXT(selector);
    gtk_widget_set_name(selector, "teacher-report-room");
    gtk_widget_set_halign(selector, GTK_ALIGN_START);
    for (guint i = 0; i < board->rooms->len; ++i) {
        const TeacherRoom *room = g_ptr_array_index(board->rooms, i);
        gtk_combo_box_text_append(board->report, room->server_id, room->name);
    }
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *label = ui_dashboard_label("Phòng thi", "muted");
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), selector);
    gtk_box_pack_start(GTK_BOX(controls), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(controls), selector, FALSE, FALSE, 0);
    if (board->live) {
        GtkWidget *view = gtk_button_new_with_label("Tải bảng điểm và phổ điểm");
        g_signal_connect(view, "clicked", G_CALLBACK(load_report), board);
        gtk_container_add(GTK_CONTAINER(controls), view);
        gtk_container_add(GTK_CONTAINER(page), controls);
        board->report_body = gtk_frame_new(NULL);
        gtk_container_add(GTK_CONTAINER(page), board->report_body);
        g_signal_connect(selector, "changed", G_CALLBACK(report_selection_changed), board);
        return page;
    }
    gtk_widget_set_no_show_all(controls, board->rooms->len == 0);
    gtk_box_pack_start(GTK_BOX(page), controls, FALSE, FALSE, 0);

    GtkWidget *card = ui_dashboard_card();
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Phổ điểm", "card-title"), FALSE, FALSE, 0);
    GtkWidget *summary = ui_dashboard_label("Chưa có phòng thi.", "muted");
    gtk_widget_set_name(summary, "teacher-report-summary");
    gtk_box_pack_start(GTK_BOX(card), summary, FALSE, FALSE, 0);
    GtkWidget *chart = ui_distribution_create();
    gtk_widget_set_no_show_all(chart, TRUE);
    gtk_box_pack_start(GTK_BOX(card), chart, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), card, FALSE, FALSE, 0);

    TeacherReport *report = g_new(TeacherReport, 1);
    *report = (TeacherReport){ board, summary, chart };
    g_object_set_data_full(G_OBJECT(selector), "teacher-report", report, g_free);
    g_signal_connect(selector, "changed", G_CALLBACK(on_report_room_changed), report);
    for (guint i = 0; i < board->rooms->len; ++i) {
        const TeacherRoom *room = g_ptr_array_index(board->rooms, i);
        if (room->score_count > 0) {
            gtk_combo_box_set_active(GTK_COMBO_BOX(selector), (int)i);
            break;
        }
    }
    if (board->rooms->len > 0 && gtk_combo_box_get_active(GTK_COMBO_BOX(selector)) < 0)
        gtk_combo_box_set_active(GTK_COMBO_BOX(selector), 0);
    return page;
}

static GtkWidget *create_teacher_dashboard(const TeacherRoom *rooms, size_t room_count,
                                           const TeacherQuestion *questions, size_t question_count,
                                           gboolean preview, ClientSession *session) {
    GtkStack *stack;
    GtkWidget *dashboard = ui_dashboard_create("Giảng viên", preview, &stack);
    TeacherRooms *board = g_new0(TeacherRooms, 1);
    board->tabs = stack;
    board->session = session;
    board->live = session != NULL;
    board->rooms = g_ptr_array_new_with_free_func(free_room);
    for (size_t i = 0; i < room_count; ++i)
        g_ptr_array_add(board->rooms, copy_room(&rooms[i]));
    g_object_set_data_full(G_OBJECT(dashboard), "teacher-rooms", board, free_teacher_rooms);
    gtk_widget_set_name(GTK_WIDGET(stack), "teacher-pages");
    ui_dashboard_add_page(stack, create_rooms_page(board, preview), "rooms", "Quản lý phòng thi");
    ui_dashboard_add_page(stack, session ? ui_questions_create(session) : create_questions_page(questions, question_count, preview), "questions", "Ngân hàng câu hỏi");
    ui_dashboard_add_page(stack, create_report_page(board), "report", "Báo cáo và thống kê");
    return dashboard;
}

GtkWidget *ui_teacher_create(void) {
    return create_teacher_dashboard(NULL, 0, NULL, 0, FALSE, NULL);
}

static void load_live_rooms(TeacherRooms *board, const GPtrArray *rooms) {
    for (guint i = 0; i < rooms->len; ++i) {
        const UiLiveRoom *source = g_ptr_array_index(rooms, i);
        TeacherRoom *room = g_new0(TeacherRoom, 1);
        room->server_id = g_strdup(source->id);
        room->name = g_strdup(source->name);
        room->subject = g_strdup(source->subject);
        room->questions = source->questions;
        room->minutes = source->minutes;
        room->easy = source->easy;
        room->medium = source->medium;
        room->hard = source->hard;
        room->state = source->state;
        room->selected = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        char **names = g_strsplit(source->roster, ",", -1);
        for (char **name = names; *name; ++name) g_hash_table_add(room->selected, g_strdup(*name));
        g_strfreev(names);
        room->assigned = g_hash_table_size(room->selected);
        g_ptr_array_add(board->rooms, room);
        gtk_combo_box_text_append(board->report, room->server_id, room->name);
        if (board->live && board->rooms->len == 1)
            gtk_combo_box_set_active(GTK_COMBO_BOX(board->report), 0);
        insert_room_row(board, room, -1);
    }
}

GtkWidget *ui_teacher_live_create(ClientSession *session, const GPtrArray *rooms) {
    GtkWidget *dashboard = create_teacher_dashboard(NULL, 0, NULL, 0, FALSE, session);
    TeacherRooms *board = g_object_get_data(G_OBJECT(dashboard), "teacher-rooms");
    load_live_rooms(board, rooms);
    GtkStack *flow = GTK_STACK(gtk_stack_new());
    gtk_stack_add_named(flow, dashboard, "dashboard");
    ui_dashboard_add_page(board->tabs,
        ui_practice_launcher_create(session, flow, dashboard, NULL, NULL),
        "practice", "Luyện tập");
    return GTK_WIDGET(flow);
}

GtkWidget *ui_teacher_preview_create(void) {
    static const double chapter2[] = {3.5, 5, 5.5, 6, 6.5, 7, 7, 7.5, 8, 8, 8.5, 9, 9.5, 10};
    static const double chapter3[] = {5.5, 6, 6.5, 6.5, 7, 8, 9};
    static const TeacherRoom rooms[] = {
        {"Kiểm tra giữa kỳ", "Lập trình mạng", ROOM_WAITING, 30, 45, 2, NULL, 0, 3, 12, 12, 6, NULL, NULL},
        {"Kiểm tra chương 3", "Mạng máy tính", ROOM_RUNNING, 20, 30, 20, chapter3, G_N_ELEMENTS(chapter3), 0, 10, 7, 3, NULL, NULL},
        {"Kiểm tra chương 2", "Mạng máy tính", ROOM_FINISHED, 20, 30, 14, chapter2, G_N_ELEMENTS(chapter2), 0, 10, 7, 3, NULL, NULL},
        {"Kiểm tra bổ sung", "Lập trình mạng", ROOM_CANCELLED, 15, 25, 6, NULL, 0, 0, 8, 5, 2, NULL, NULL},
    };
    static const TeacherQuestion questions[] = {
        {"Trường nào dùng để xác định độ dài dữ liệu sau header?", "Lập trình mạng", FALSE, "Trung bình",
         {"Sequence ID", "Payload length", "Checksum", "Opcode"}, 1, QUESTION_APPROVED, NULL,
         "Payload length giúp bên nhận đọc đủ dữ liệu của thông điệp."},
        {"Lời gọi nào giúp theo dõi nhiều socket cùng lúc?", "Lập trình mạng", TRUE, "Dễ",
         {"select()", "listen()", "socket()", "bind()"}, 0, QUESTION_UNDER_REVIEW, NULL,
         "select() theo dõi các file descriptor sẵn sàng cho I/O."},
        {"Khi nào nên đóng socket phía client?", "Mạng máy tính", FALSE, "Trung bình",
         {"Khi đã dùng xong kết nối", "Ngay sau socket()", "Trước khi gửi dữ liệu", "Chỉ khi hết cổng"},
         0, QUESTION_DRAFT, "Bổ sung bối cảnh kết thúc phiên trước khi gửi duyệt lại.", NULL},
    };
    return create_teacher_dashboard(rooms, G_N_ELEMENTS(rooms), questions, G_N_ELEMENTS(questions), TRUE, NULL);
}
