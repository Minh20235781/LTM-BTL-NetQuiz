#include "exam_network.h"
#include "room_action.h"
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    uint8_t opcode;
    unsigned index;
    char choice;
} ExamCommand;

struct ExamLink {
    /* Sau khi vào sảnh chỉ worker này đọc socket. GTK trao đổi qua hai hàng đợi. */
    int fd;
    char host[64], token[33], room[24];
    char username[33];
    unsigned short port;
    uint32_t seq;
    GAsyncQueue *commands, *events;
    gint refs, stop, finished;
    gboolean resume, preparing;
    ExamEvent *restored;
};

void exam_event_free(ExamEvent *event) {
    if (!event) return;
    g_free(event->paper);
    g_free(event);
}

static void release_link(ExamLink *link) {
    if (!g_atomic_int_dec_and_test(&link->refs)) return;
    if (link->fd >= 0) close(link->fd);
    if (link->restored) exam_event_free(link->restored);
    g_async_queue_unref(link->commands);
    g_async_queue_unref(link->events);
    g_free(link);
}

static void post(ExamLink *link, ExamEventType type, const char *message) {
    ExamEvent *event = g_new0(ExamEvent, 1);
    event->type = type;
    g_strlcpy(event->message, message, sizeof(event->message));
    g_async_queue_push(link->events, event);
}

static unsigned parse_uint(const char *value, unsigned max) {
    if (!*value || strspn(value, "0123456789") != strlen(value)) return 0;
    guint64 n = g_ascii_strtoull(value, NULL, 10);
    return n <= max ? (unsigned)n : 0;
}

static int prepare(ExamLink *link, const char *data, gboolean resumed) {
    g_auto(GStrv) fields = g_strsplit(data, "|", 4);
    if (g_strv_length(fields) != (resumed ? 3u : 2u) ||
        strcmp(fields[0], resumed ? "0" : link->room) ||
        (resumed && strcmp(fields[2], "PREPARING"))) return -2;
    unsigned seconds = parse_uint(fields[1], EXAM_PREP_SEC);
    if (!seconds) return -2;
    link->preparing = TRUE;
    ExamEvent *event = g_new0(ExamEvent, 1);
    event->type = EXAM_PREPARING;
    event->ready_until = g_get_monotonic_time() + seconds * G_TIME_SPAN_SECOND;
    g_async_queue_push(link->events, event);
    return 0;
}

/* Kiểm tra đủ nhóm, chỉ số và UTF-8 trước khi xác nhận đề với server. */
static ClientPaper *decode_paper(const char *room, const char *data, size_t len,
                                 const char *answers, unsigned remaining) {
    ClientPaper *paper = g_new0(ClientPaper, 1);
    const char *fields[3 + 6 * 100];
    size_t count;
    if (protocol_unpack_fields((const uint8_t *)data, len, paper->text, sizeof(paper->text),
                               fields, G_N_ELEMENTS(fields), &count) || count < 3 ||
        strcmp(fields[0], room)) goto invalid;
    paper->count = parse_uint(fields[2], 100);
    paper->seconds = parse_uint(fields[1], G_MAXINT);
    if (!paper->count || !paper->seconds || count != 3 + 6 * paper->count) goto invalid;
    if (answers) {
        if (strlen(answers) != paper->count || strspn(answers, "ABCD-") != paper->count ||
            !remaining || remaining > paper->seconds) goto invalid;
        paper->seconds = remaining;
    }
    for (unsigned i = 0; i < paper->count; ++i) {
        const char **group = fields + 3 + i * 6;
        if (parse_uint(group[0], 100) != i + 1) goto invalid;
        for (int j = 1; j < 6; ++j)
            if (!g_utf8_validate(group[j], -1, NULL)) goto invalid;
        paper->questions[i].prompt = group[1];
        for (int j = 0; j < 4; ++j) paper->questions[i].options[j] = group[j + 2];
        paper->answers[i] = answers && answers[i] != '-' ? answers[i] - 'A' : -1;
    }
    return paper;
invalid:
    g_free(paper);
    return NULL;
}

static int send_request(ExamLink *link, uint8_t opcode, const char *arg1, const char *arg2) {
    const char *fields[] = {link->token, link->room, arg1, arg2};
    char payload[256];
    size_t length;
    if (protocol_pack_fields(payload, sizeof(payload), fields, arg1 ? 4 : 2, &length)) return -1;
    return client_send_frame(link->fd, opcode, ++link->seq, payload, length);
}

static int receive_frame(ExamLink *link, PacketHeader *header, char *data) {
    if (client_recv_frame(link->fd, header, data, MAX_PAYLOAD_SIZE) != 1) return -1;
    data[header->payload_len] = 0;
    return 0;
}

/* Phản hồi có seq của request. Thông báo chủ động dùng seq 0 và có thể đến xen kẽ. */
static int exchange(ExamLink *link, uint8_t request, uint8_t expected,
                    const char *arg1, const char *arg2, char *data) {
    const char *action = room_action(request);
    if (send_request(link, request, arg1, arg2)) {
        client_room_log(ROLE_STUDENT, link->username, action, link->seq, link->room, "NETWORK_ERROR");
        return -1;
    }
    PacketHeader h;
    g_autofree char *start_paper = NULL;
    while (!receive_frame(link, &h, data)) {
        if (request == REQ_LEAVE_ROOM && h.seq_id == 0 && h.opcode == NOTIFY_EXAM_PREP) {
            if (prepare(link, data, FALSE)) return -2;
            continue;
        }
        if (request == REQ_LEAVE_ROOM && h.seq_id == 0 && h.opcode == NOTIFY_START_EXAM) {
            /* Đề có thể đến trước phản hồi từ chối rời phòng. Đọc xong phản hồi rồi mới ACK. */
            if (start_paper || memchr(data, 0, h.payload_len)) return -2;
            start_paper = g_strndup(data, h.payload_len);
            continue;
        }
        if (h.seq_id == link->seq && (h.opcode == expected || h.opcode == RES_ERROR)) {
            client_room_log(ROLE_STUDENT, link->username, action, link->seq, link->room,
                            h.opcode == RES_ERROR ? client_error_status(data) : "OK");
            if (start_paper) {
                if (h.opcode != RES_ERROR) return -2;
                strcpy(data, start_paper);
                return 5;
            }
            return h.opcode == RES_ERROR;
        }
        if (h.seq_id == 0 && h.opcode == NOTIFY_TIME_OUT) {
            post(link, EXAM_COLLECTING, "Đã hết giờ. Đang chờ máy chủ chấm bài…");
        } else if (h.seq_id == 0 && h.opcode == RES_ADM_CLOSE_ROOM) {
            if (!strcmp(data, "CANCELLED")) return 2;
            post(link, EXAM_COLLECTING, "Quản trị viên đã đóng phòng. Đang thu bài…");
        } else if (h.opcode == RES_SUBMIT_EXAM) return 3;
        else return -1;
    }
    return -1;
}

static int accept_paper(ExamLink *link, char *data, size_t length, gboolean resumed) {
    if (resumed && g_str_has_prefix(data, "0|")) {
        const char *phase = strchr(data + 2, '|');
        if (phase && !strcmp(phase, "|PREPARING")) return prepare(link, data, TRUE);
    }
    link->preparing = FALSE;
    const char *answers = NULL;
    unsigned remaining = 0;
    gboolean ack = TRUE;
    if (resumed) {
        char *parts[4];
        for (int i = 0; i < 4; ++i) {
            parts[i] = data;
            char *separator = strchr(data, '|');
            if (!separator) return -2;
            *separator = 0;
            data = separator + 1;
        }
        if (strcmp(parts[0], "0") || (strcmp(parts[2], "WAIT_ACK") && strcmp(parts[2], "ACTIVE"))) return -2;
        remaining = parse_uint(parts[1], G_MAXINT);
        answers = parts[3];
        ack = !strcmp(parts[2], "WAIT_ACK");
        length = strlen(data);
    }
    ClientPaper *paper = decode_paper(link->room, data, length, answers, remaining);
    if (!paper) return -2;
    if (ack) {
        char total[16], checksum[16], reply[MAX_PAYLOAD_SIZE + 1];
        g_snprintf(total, sizeof(total), "%u", paper->count);
        g_snprintf(checksum, sizeof(checksum), "%u", protocol_checksum(data, length));
        int rc = exchange(link, ACK_EXAM_RCV, ACK_EXAM_RCV, total, checksum, reply);
        unsigned left = !rc && g_str_has_prefix(reply, "0|") ? parse_uint(reply + 2, G_MAXINT) : 0;
        if (!rc && !strcmp(reply, "0")) left = paper->seconds;
        if (rc || !left || left > paper->seconds) {
            g_free(paper);
            if (rc == 3 && strlen(reply) <= length) strcpy(data, reply);
            else if (rc == 3) return -2;
            return rc ? rc : -2;
        }
        paper->seconds = left;
    }
    ExamEvent *event = g_new0(ExamEvent, 1);
    event->type = EXAM_READY;
    event->paper = paper;
    if (resumed) {
        if (link->restored) exam_event_free(link->restored);
        link->restored = event;
    } else g_async_queue_push(link->events, event);
    return 0;
}

static int reconnect(ExamLink *link, char *data, gboolean leaving) {
    post(link, EXAM_PAUSED, "Mất kết nối. Đang khôi phục phiên thi…");
    gint64 limit = g_get_monotonic_time() + SESSION_TTL_SEC * G_TIME_SPAN_SECOND;
    while (!g_atomic_int_get(&link->stop) && g_get_monotonic_time() < limit) {
        if (link->fd >= 0) close(link->fd);
        link->fd = client_connect_tcp(link->host, link->port, 5);
        if (link->fd >= 0) {
            int rc = exchange(link, REQ_RECONNECT, RES_RECONNECT, NULL, NULL, data);
            if (!rc && leaving && !strcmp(data, "0|0|LEFT")) return 4;
            if (!rc && !strcmp(data, "0|0|LOBBY")) {
                post(link, EXAM_JOINED, "Đã kết nối lại. Đang chờ giảng viên bắt đầu ca thi…");
                return 0;
            }
            if (rc == 0) return accept_paper(link, data, strlen(data), TRUE);
            gboolean pending_leave = leaving && rc == 1 && !strcmp(data, "ROOM_BUSY_OR_EMPTY");
            if (rc > 0 && !pending_leave) return rc;
        }
        g_usleep(G_TIME_SPAN_SECOND);
    }
    return -1;
}

static int handle_command(ExamLink *link, ExamCommand *command, char *data) {
    if (command->opcode == REQ_EXAM_READY) {
        /* Đề đến qua NOTIFY_START_EXAM, kể cả lúc nút được bấm sát hạn. */
        if (!link->preparing) return 0;
        return send_request(link, REQ_EXAM_READY, NULL, NULL);
    }
    if (command->opcode == REQ_LEAVE_ROOM) {
        if (link->preparing) return 0;
        int rc = exchange(link, REQ_LEAVE_ROOM, RES_LEAVE_ROOM, NULL, NULL, data);
        if (rc == 5) return accept_paper(link, data, strlen(data), FALSE);
        if (!rc) return 4;
        if (rc == 1 && (!strcmp(data, "ROOM_BUSY_OR_EMPTY") || !strcmp(data, "INVALID_STATE"))) {
            if (link->preparing) return 0;
            post(link, EXAM_JOINED, "Phòng đang chuyển trạng thái. Vui lòng chờ.");
            return 0;
        }
        return rc;
    }
    if (command->opcode == REQ_SUBMIT_EXAM) {
        int rc = exchange(link, REQ_SUBMIT_EXAM, RES_SUBMIT_EXAM, NULL, NULL, data);
        return rc ? rc : 3;
    }
    char index[16], choice[] = {command->choice, 0};
    g_snprintf(index, sizeof(index), "%u", command->index);
    int rc = exchange(link, REQ_UPDATE_ANS, RES_UPDATE_ANS, index, choice, data);
    if (!rc) {
        if (strcmp(data, "0")) return -2;
        if (!link->restored && !g_async_queue_length(link->commands))
            post(link, EXAM_SAVED, "Đã lưu đáp án");
    } else if (rc == 1 && (!strcmp(data, "EXAM_INACTIVE") || !strcmp(data, "ROOM_CLOSING"))) {
        post(link, EXAM_COLLECTING, "Đang chờ máy chủ thu bài…");
        return 0;
    }
    return rc;
}

static int listen_for_notice(ExamLink *link, char *data) {
    struct pollfd socket = {link->fd, POLLIN, 0};
    int ready = poll(&socket, 1, 100);
    if (ready <= 0) return ready;
    PacketHeader h;
    if (receive_frame(link, &h, data)) return -1;
    if (h.seq_id && link->preparing && h.opcode == RES_ERROR && h.seq_id == link->seq) {
        if (!strcmp(data, "ROOM_CLOSING")) return 0;
        return 1;
    }
    if (h.seq_id) return -1;
    const char *action = room_action(h.opcode);
    if (h.opcode == RES_SUBMIT_EXAM) action = "AUTO_SUBMIT";
    if (h.opcode == RES_ADM_CLOSE_ROOM) action = !strcmp(data, "CANCELLED") ? "ADM_CANCEL_ROOM" : "ADM_CLOSE_ROOM";
    client_room_log(ROLE_STUDENT, link->username, action, h.seq_id, link->room, "RECEIVED");
    if (h.opcode == NOTIFY_EXAM_PREP) return prepare(link, data, FALSE);
    if (h.opcode == NOTIFY_START_EXAM) return accept_paper(link, data, h.payload_len, FALSE);
    if (h.opcode == RES_SUBMIT_EXAM) return 3;
    if (h.opcode == RES_ADM_CLOSE_ROOM && !strcmp(data, "CANCELLED")) return 2;
    if (h.opcode == NOTIFY_TIME_OUT || h.opcode == RES_ADM_CLOSE_ROOM) {
        post(link, EXAM_COLLECTING, "Đang chờ máy chủ chấm bài…");
        return 0;
    }
    return -2;
}

static void finish(ExamLink *link, int status, const char *data) {
    ExamEvent *event = g_new0(ExamEvent, 1);
    char extra;
    if (status == 3 && sscanf(data, "%lf|%u|%u|%u%c", &event->score, &event->correct,
                              &event->total, &event->elapsed, &extra) == 4 &&
        event->score >= 0 && event->score <= 10 && event->total > 0 &&
        event->total <= 100 && event->correct <= event->total) {
        event->type = EXAM_SCORE;
    } else if (status == 4) {
        event->type = EXAM_LEFT;
    } else if (status == 2) {
        event->type = EXAM_CANCELLED;
        strcpy(event->message, "Quản trị viên đã hủy phòng thi.");
    } else {
        event->type = EXAM_FAILED;
        const char *message = status == -2 ? "Đề thi hoặc phản hồi không hợp lệ."
            : status == 1 && !strcmp(data, "JOIN_DENIED") ? "Bạn chưa được chỉ định, đã nộp bài hoặc đã hết thời gian vào sảnh."
            : status == 1 && !strcmp(data, "ROOM_BUSY_OR_EMPTY") ? "Phòng đang chuyển trạng thái. Hãy thử vào lại."
            : status == 1 && !strcmp(data, "RESTORING") ? "Máy chủ đang khôi phục phiên thi. Hãy thử lại sau."
            : status == 1 && !strcmp(data, "EXAM_IN_PROGRESS") ? "Bạn đang tham gia một phòng thi khác."
            : status == 1 && !strcmp(data, "DB_ERROR") ? "Máy chủ chưa truy cập được cơ sở dữ liệu."
            : status == 1 && !strcmp(data, "RECONNECT_DENIED") ? "Phiên thi đã hết hạn hoặc đã được thu bài."
            : "Không thể tiếp tục phiên thi. Vui lòng đăng nhập lại.";
        g_strlcpy(event->message, message, sizeof(event->message));
    }
    g_atomic_int_set(&link->finished, TRUE);
    g_async_queue_push(link->events, event);
}

static gpointer exam_worker(gpointer data) {
    ExamLink *link = data;
    char payload[MAX_PAYLOAD_SIZE + 1] = {0};
    int rc;
    gboolean replayed_answer = FALSE;
    if (link->resume) {
        rc = exchange(link, REQ_RECONNECT, RES_RECONNECT, NULL, NULL, payload);
        if (!rc) rc = accept_paper(link, payload, strlen(payload), TRUE);
        if (rc == -1) rc = reconnect(link, payload, FALSE);
    } else {
        rc = exchange(link, REQ_JOIN_ROOM, RES_JOIN_ROOM, NULL, NULL, payload);
        if (!rc) post(link, EXAM_JOINED, "Đã vào sảnh. Đang chờ giảng viên bắt đầu ca thi…");
    }
    while (!rc && !g_atomic_int_get(&link->stop)) {
        /* Chỉ hiển thị đề sau khi gửi lại các lựa chọn đang chờ. */
        if (link->restored && !g_async_queue_length(link->commands)) {
            g_async_queue_push(link->events, link->restored);
            link->restored = NULL;
            if (replayed_answer) post(link, EXAM_SAVED, "Đã lưu đáp án");
            replayed_answer = FALSE;
        }
        ExamCommand *command = g_async_queue_try_pop(link->commands);
        rc = command ? handle_command(link, command, payload) : listen_for_notice(link, payload);
        while (rc == -1 && !g_atomic_int_get(&link->stop)) {
            gboolean leaving = command && command->opcode == REQ_LEAVE_ROOM;
            rc = reconnect(link, payload, leaving);
            if (!rc && command && !(leaving && link->restored))
                rc = handle_command(link, command, payload);
        }
        if (link->restored && command && command->opcode == REQ_UPDATE_ANS && !rc) {
            ClientPaper *paper = link->restored->paper;
            if (command->index && command->index <= paper->count) {
                paper->answers[command->index - 1] = command->choice - 'A';
                replayed_answer = TRUE;
            }
        }
        g_free(command);
    }
    if (!g_atomic_int_get(&link->stop)) finish(link, rc, payload);
    release_link(link);
    return NULL;
}

ExamLink *exam_link_start(ClientSession *session, const char *room, gboolean *busy) {
    *busy = pthread_mutex_trylock(&session->io_lock) != 0;
    if (*busy) return NULL;
    if (session->sockfd < 0 || !session->token[0]) {
        pthread_mutex_unlock(&session->io_lock);
        return NULL;
    }
    ExamLink *link = g_new0(ExamLink, 1);
    link->refs = 2;
    link->events = g_async_queue_new_full((GDestroyNotify)exam_event_free);
    link->commands = g_async_queue_new_full(g_free);
    link->fd = session->sockfd;
    session->sockfd = -1;
    link->seq = session->next_seq;
    link->port = session->port;
    g_strlcpy(link->host, session->host, sizeof(link->host));
    g_strlcpy(link->token, session->token, sizeof(link->token));
    g_strlcpy(link->username, session->username, sizeof(link->username));
    g_strlcpy(link->room, room, sizeof(link->room));
    link->resume = session->resume_room[0] != '\0';
    session->resume_room[0] = '\0';
    pthread_mutex_unlock(&session->io_lock);
    GThread *thread = g_thread_new("exam-tcp", exam_worker, link);
    g_thread_unref(thread);
    return link;
}

void exam_link_answer(ExamLink *link, unsigned index, char choice) {
    ExamCommand *cmd = g_new0(ExamCommand, 1);
    *cmd = (ExamCommand){REQ_UPDATE_ANS, index, choice};
    g_async_queue_push(link->commands, cmd);
}

void exam_link_ready(ExamLink *link) {
    ExamCommand *cmd = g_new0(ExamCommand, 1);
    cmd->opcode = REQ_EXAM_READY;
    g_async_queue_push(link->commands, cmd);
}

void exam_link_leave(ExamLink *link) {
    ExamCommand *cmd = g_new0(ExamCommand, 1);
    cmd->opcode = REQ_LEAVE_ROOM;
    g_async_queue_push(link->commands, cmd);
}

void exam_link_submit(ExamLink *link) {
    ExamCommand *cmd = g_new0(ExamCommand, 1);
    cmd->opcode = REQ_SUBMIT_EXAM;
    g_async_queue_push(link->commands, cmd);
}

ExamEvent *exam_link_next(ExamLink *link) {
    return g_async_queue_try_pop(link->events);
}

void exam_link_stop(ExamLink *link, ClientSession *session) {
    if (!link) return;
    g_atomic_int_set(&link->stop, TRUE);
    if (session && g_atomic_int_get(&link->finished)) {
        pthread_mutex_lock(&session->io_lock);
        session->sockfd = link->fd;
        session->next_seq = link->seq;
        link->fd = -1;
        pthread_mutex_unlock(&session->io_lock);
    }
    release_link(link);
}
