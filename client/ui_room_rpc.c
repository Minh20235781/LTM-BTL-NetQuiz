#include "ui_room_rpc.h"
#include "ui_manager.h"
#include <string.h>

typedef struct {
    ClientSession *session;
    uint8_t request, opcode;
    GString *payload;
    char response[MAX_PAYLOAD_SIZE + 1];
    size_t length;
    int status;
    GtkDialog *progress;
    gboolean done;
} UiRoomCall;

void ui_room_field(GString *payload, const char *value) {
    g_string_append_len(payload, value, strlen(value) + 1);
}

static void request_worker(GTask *task, gpointer source, gpointer data, GCancellable *cancel) {
    (void)source;
    (void)cancel;
    UiRoomCall *call = data;
    GPtrArray *fields = g_ptr_array_new();
    g_ptr_array_add(fields, call->session->token);
    for (size_t offset = 0; offset < call->payload->len;) {
        char *value = call->payload->str + offset;
        g_ptr_array_add(fields, value);
        offset += strlen(value) + 1;
    }
    call->status = client_session_request(call->session, call->request,
        (const char *const *)fields->pdata, fields->len, &call->opcode,
        call->response, sizeof(call->response), &call->length);
    g_ptr_array_unref(fields);
    g_task_return_boolean(task, TRUE);
}

static void request_done(GObject *source, GAsyncResult *result, gpointer data) {
    (void)source;
    (void)result;
    UiRoomCall *call = data;
    call->done = TRUE;
    gtk_dialog_response(call->progress, GTK_RESPONSE_OK);
}

static const char *error_text(uint8_t request, const char *code) {
    if (!strcmp(code, "INVALID_DATE")) return "Kiểm tra ngày bắt đầu và kết thúc (YYYY-MM-DD).";
    if (!strcmp(code, "SUBJECT_EXISTS")) return "Mã môn học đã tồn tại.";
    if (!strcmp(code, "NOT_IMPLEMENTED"))
        return "Máy chủ chưa hỗ trợ yêu cầu này. Hãy kiểm tra phiên bản máy chủ.";
    if (!strcmp(code, "RESTORING")) return "Máy chủ đang khôi phục phiên thi. Hãy thử lại sau ít phút.";
    if (!strcmp(code, "RESPONSE_TOO_LARGE")) return "Danh sách vượt quá giới hạn dữ liệu của máy chủ.";
    if (!strcmp(code, "ROOM_TOO_LARGE")) return "Số thí sinh trong phòng vượt quá giới hạn của máy chủ.";
    if (!strcmp(code, "INVALID_CONFIG")) return "Cấu hình phòng thi không hợp lệ. Hãy kiểm tra số câu và thời gian thi.";
    if (!strcmp(code, "INVALID_PAYLOAD")) {
        if (request == REQ_CREATE_ROOM) return "Kiểm tra tên phòng, môn học, thời gian và số câu theo từng mức độ.";
        if (request == REQ_ASSIGN_STUDENTS) return "Kiểm tra danh sách thí sinh và tải lại phòng trước khi lưu.";
        return "Dữ liệu gửi lên không hợp lệ. Hãy tải lại danh sách và thử lại.";
    }
    if (!strcmp(code, "INTERNAL_ERROR")) return "Máy chủ gặp lỗi khi xử lý yêu cầu. Hãy thử lại sau.";
    if (!strcmp(code, "JOIN_DENIED")) return "Phòng đã đổi trạng thái hoặc bạn chưa được chỉ định vào phòng.";
    if (!strcmp(code, "ROOM_BUSY_OR_EMPTY") || !strcmp(code, "EMPTY_LOBBY"))
        return "Phòng đang xử lý yêu cầu hoặc chưa có thí sinh trong sảnh.";
    if (!strcmp(code, "START_DENIED")) return "Chỉ chủ phòng đang chờ mới có thể bắt đầu ca thi.";
    if (!strcmp(code, "CLOSE_DENIED")) return "Phòng đã kết thúc hoặc đã bị hủy.";
    if (!strcmp(code, "INSUFFICIENT_QUESTIONS")) return "Ngân hàng câu hỏi chưa đủ theo cơ cấu phòng.";
    if (!strcmp(code, "PAPER_TOO_LARGE")) return "Đề thi vượt giới hạn một khung TCP.";
    if (!strcmp(code, "EXAM_IN_PROGRESS")) return "Tài khoản đang tham gia một phòng thi khác.";
    if (!strcmp(code, "INVALID_CREDENTIALS")) return "Tên tài khoản hoặc mật khẩu không đúng.";
    if (!strcmp(code, "PASSWORD_CHANGE_REQUIRED") || !strcmp(code, "MUST_CHANGE_PWD"))
        return "Tài khoản cần đổi mật khẩu tạm trước khi tiếp tục.";
    if (!strcmp(code, "NOT_ENOUGH_QUESTIONS")) return "Chưa đủ câu thi đã duyệt theo từng mức độ khó.";
    if (!strcmp(code, "UNKNOWN_SUBJECT")) return "Mã môn học chưa có trong cơ sở dữ liệu.";
    if (!strcmp(code, "INVALID_STUDENTS")) return "Danh sách có thí sinh không còn hoạt động hoặc bị trùng.";
    if (!strcmp(code, "INVALID_STATE")) {
        if (request == REQ_ASSIGN_STUDENTS)
            return "Chỉ sửa danh sách khi phòng đang chờ và phải giữ thí sinh đã vào sảnh.";
        return "Trạng thái hiện tại không cho phép thao tác này. Hãy tải lại danh sách.";
    }
    if (!strcmp(code, "PERMISSION_DENIED")) return "Tài khoản không có quyền thực hiện thao tác này.";
    if (!strcmp(code, "DB_DISABLED") || !strcmp(code, "DB_ERROR")) return "Máy chủ chưa truy cập được cơ sở dữ liệu.";
    if (!strcmp(code, "SERVER_BUSY")) return "Máy chủ đang bận. Thử lại sau.";
    if (!strcmp(code, "INVALID_TOKEN") || !strcmp(code, "SESSION_REVOKED"))
        return "Phiên không còn hiệu lực. Hãy đăng nhập lại.";
    return NULL;
}

const char *ui_room_rpc(GtkWidget *parent, ClientSession *session,
                       uint8_t request, uint8_t expected, GString *payload, GString *reply) {
    if (payload->len > MAX_PAYLOAD_SIZE) return "Yêu cầu vượt quá kích thước cho phép.";
    UiRoomCall call = {.session = session, .request = request, .payload = payload};
    GtkWidget *progress = gtk_message_dialog_new(GTK_WINDOW(gtk_widget_get_toplevel(parent)),
        GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_NONE, "Đang chờ máy chủ…");
    gtk_window_set_deletable(GTK_WINDOW(progress), FALSE);
    call.progress = GTK_DIALOG(progress);
    GTask *task = g_task_new(NULL, NULL, request_done, &call);
    g_task_set_task_data(task, &call, NULL);
    g_task_run_in_thread(task, request_worker);
    g_object_unref(task);
    /* GTK tiếp tục xử lý sự kiện trong lúc worker chờ phản hồi TCP. */
    while (!call.done) gtk_dialog_run(call.progress);
    gtk_widget_destroy(progress);

    if (call.status < 0) return "Mất kết nối hoặc không nhận được phản hồi. Hãy đăng nhập lại.";
    call.response[call.length] = '\0';
    if (call.opcode == RES_ERROR) {
        if (reply && request == REQ_CREATE_ROOM && g_str_has_prefix(call.response, "NOT_ENOUGH_QUESTIONS|")) {
            g_string_assign(reply, call.response);
            return error_text(request, "NOT_ENOUGH_QUESTIONS");
        }
        const char *message = error_text(request, call.response);
        if (message) return message;
        /* Chỉ ghi mã lỗi dạng định danh, tránh ghi nội dung phản hồi tùy ý. */
        if (call.length && call.length <= 48 &&
            strspn(call.response, "ABCDEFGHIJKLMNOPQRSTUVWXYZ_") == call.length)
            g_warning("NetQuiz: opcode=0x%02x error=%s", request, call.response);
        return "Máy chủ trả về lỗi chưa nhận diện. Hãy kiểm tra nhật ký client.";
    }
    if (call.opcode != expected) return "Phản hồi từ máy chủ không hợp lệ.";
    if (reply && call.length) {
        char scratch[MAX_PAYLOAD_SIZE + 1];
        const char *fields[12 * 50];
        size_t count;
        if (protocol_unpack_fields((const uint8_t *)call.response, call.length, scratch, sizeof(scratch),
                                   fields, G_N_ELEMENTS(fields), &count)) {
            return "Phản hồi từ máy chủ không hợp lệ.";
        }
        for (size_t i = 0; i < count; ++i) ui_room_field(reply, fields[i]);
    }
    return NULL;
}

static void free_room(gpointer data) {
    UiLiveRoom *room = data;
    g_free(room->id);
    g_free(room->name);
    g_free(room->subject);
    g_free(room->roster);
    g_free(room->owner);
    g_free(room->submitted);
    g_free(room);
}

static UiLiveRoom *read_room(const char **next, const char *end) {
    const char *fields[12];
    for (size_t i = 0; i < G_N_ELEMENTS(fields); ++i) {
        fields[i] = *next;
        const char *zero = memchr(*next, 0, (size_t)(end - *next));
        if (!zero) return NULL;
        *next = zero + 1;
    }
    const char *states[] = {"WAITING", "RUNNING", "FINISHED", "CANCELLED"};
    guint state = 0;
    while (state < G_N_ELEMENTS(states) && strcmp(states[state], fields[8])) ++state;
    if (state == G_N_ELEMENTS(states)) return NULL;
    UiLiveRoom *room = g_new0(UiLiveRoom, 1);
    room->id = g_strdup(fields[0]);
    room->name = g_strdup(fields[1]);
    room->subject = g_strdup(fields[2]);
    room->questions = (unsigned)g_ascii_strtoull(fields[3], NULL, 10);
    room->minutes = (unsigned)g_ascii_strtoull(fields[4], NULL, 10);
    room->easy = (unsigned)g_ascii_strtoull(fields[5], NULL, 10);
    room->medium = (unsigned)g_ascii_strtoull(fields[6], NULL, 10);
    room->hard = (unsigned)g_ascii_strtoull(fields[7], NULL, 10);
    room->state = (RoomState)state;
    room->roster = g_strdup(fields[9]);
    room->owner = g_strdup(fields[10]);
    room->submitted = g_strdup(fields[11]);
    return room;
}

GPtrArray *ui_room_list(GtkWidget *parent, ClientSession *session, const char **error) {
    GPtrArray *rooms = g_ptr_array_new_with_free_func(free_room);
    for (int offset = 0;; offset += 50) {
        GString *request = g_string_new(NULL);
        GString *reply = g_string_new(NULL);
        char page[16];
        g_snprintf(page, sizeof(page), "%d", offset);
        ui_room_field(request, page);
        *error = ui_room_rpc(parent, session, REQ_LIST_ROOMS, RES_LIST_ROOMS, request, reply);
        const char *next = reply->str;
        const char *end = next + reply->len;
        guint first = rooms->len;
        while (!*error && next < end) {
            UiLiveRoom *room = read_room(&next, end);
            if (!room) {
                *error = "Danh sách phòng từ máy chủ không hợp lệ.";
                break;
            }
            g_ptr_array_add(rooms, room);
        }
        g_string_free(request, TRUE);
        g_string_free(reply, TRUE);
        if (*error) {
            g_ptr_array_unref(rooms);
            return NULL;
        }
        if (rooms->len - first < 50) return rooms;
    }
}

/* Tiện ích cho các màn hình dùng chung. ui_room_rpc đã thêm token và giải escape.
 * Mỗi phần tử trả về là một trường, kể cả chuỗi rỗng. Giải phóng bằng g_strfreev. */
const char *ui_query(GtkWidget *parent, ClientSession *session, uint8_t request, uint8_t response,
                     const char *const *args, size_t count, char ***values) {
    g_autoptr(GString) input = g_string_new(NULL);
    g_autoptr(GString) output = g_string_new(NULL);
    for (size_t i = 0; i < count; i++) ui_room_field(input, args[i]);
    const char *error = ui_room_rpc(parent, session, request, response, input, output);
    if (error || !values) return error;
    GPtrArray *fields = g_ptr_array_new();
    for (const char *p = output->str; p < output->str + output->len; p += strlen(p) + 1)
        g_ptr_array_add(fields, g_strdup(p));
    g_ptr_array_add(fields, NULL);
    *values = (char **)g_ptr_array_free(fields, FALSE);
    return NULL;
}
