#include "exam_rpc.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int reply(NetworkServer *srv, int fd, uint64_t gen, uint8_t op, uint32_t seq, const char *text) {
    return network_send_packet(srv,fd,gen,op,seq,text,strlen(text));
}

static long number(const char *text) {
    if (!*text || strspn(text,"0123456789") != strlen(text)) return -1;
    errno = 0;
    long n = strtol(text,NULL,10);
    return errno ? -1 : n;
}

static void submit(UserSession *s, time_t now, uint32_t seq, const char *reason) {
    if (s->exam_status == EXAM_ACTIVE) s->remaining_sec = session_remaining(s,now);
    if (s->exam_status == EXAM_WAIT_ACK)
        s->remaining_sec = now < s->exam_end_at ? (int)(s->exam_end_at - now) : 0;
    s->exam_status = EXAM_SUBMITTING;
    s->submit_seq = seq;
    s->dirty = 1;
    s->submit_reason = reason;
}

static int queue_record(DbEngine *db, UserSession *s, uint8_t opcode) {
    ExamRecord record = {.session = *s, .paper = *s->paper};
    record.session.paper = NULL;
    DbJob job = {.type=DB_JOB_EXAM, .opcode=opcode, .client_fd=s->socket_fd,
                 .client_generation=s->socket_gen, .exam_room=s->room_id,
                 .seq_id=s->submit_seq, .payload=(char *)&record, .payload_len=sizeof(record)};
    memcpy(job.exam_token,s->token,sizeof(job.exam_token));
    if (opcode == REQ_SUBMIT_EXAM) {
        job.audit = room_audit_context(s, NULL, opcode, s->submit_seq);
        job.audit.room_id = s->room_id;
        if (s->submit_reason) job.audit.action = "AUTO_SUBMIT";
    }
    if (db_engine_submit(db,&job)) return -1;
    s->saving = 1;
    s->dirty = 0;
    return 0;
}

/* Chỉ phát đề một lần. Chậm ACK hoặc kết nối lại không kéo dài giờ thi. */
static void release_paper(NetworkServer *srv, DbEngine *db, UserSession *s, time_t now) {
    time_t issued = now < s->ready_until ? now : s->ready_until;
    s->exam_status = EXAM_WAIT_ACK;
    s->disconnected_at = issued;
    s->exam_end_at = issued + s->remaining_sec;
    s->dirty = 1;
    if (!s->saving) queue_record(db,s,EXAM_SAVE);
    if (s->socket_fd < 0 || now >= s->exam_end_at) return;
    RoomAudit delivery = room_audit_context(s,NULL,NOTIFY_START_EXAM,0);
    delivery.room_id = s->room_id;
    int queued = !network_send_packet(srv,s->socket_fd,s->socket_gen,
                                      NOTIFY_START_EXAM,0,s->paper->data,s->paper->length);
    room_audit_write(db,&delivery,queued ? "OK" : "FAIL",queued ? "unicast=QUEUED" : "unicast=FAILED");
    if (!queued) network_close_client(srv,s->socket_fd,s->socket_gen);
}

static int reconnect(NetworkServer *srv, UserSession *s, int fd, uint64_t gen, uint32_t seq, time_t now) {
    if (s && s->exam_status == EXAM_IDLE && s->room_id && s->socket_fd < 0 && !s->pending &&
        s->role == ROLE_STUDENT && difftime(now,s->disconnected_at) < SESSION_TTL_SEC) {
        s->socket_fd = fd;
        s->socket_gen = gen;
        return reply(srv,fd,gen,RES_RECONNECT,seq,"0|0|LOBBY");
    }
    if (s && s->exam_status == EXAM_PREPARING && s->socket_fd < 0 && s->ready_until > now) {
        char info[48];
        snprintf(info,sizeof(info),"0|%ld|PREPARING",(long)(s->ready_until-now));
        s->socket_fd = fd;
        s->socket_gen = gen;
        return reply(srv,fd,gen,RES_RECONNECT,seq,info);
    }
    if (!s || s->socket_fd >= 0 || !s->paused ||
        (s->exam_status == EXAM_WAIT_ACK && now >= s->exam_end_at) ||
        (s->exam_status != EXAM_WAIT_ACK && s->exam_status != EXAM_ACTIVE) ||
        difftime(now,s->disconnected_at) >= SESSION_TTL_SEC || session_autosubmit_due(s,now))
        return reply(srv,fd,gen,RES_ERROR,seq,"RECONNECT_DENIED");
    char data[MAX_PAYLOAD_SIZE];
    int remaining = s->exam_status == EXAM_WAIT_ACK ? (int)(s->exam_end_at-now) : s->remaining_sec;
    int prefix = snprintf(data,sizeof(data),"0|%d|%s|",remaining,
                          s->exam_status == EXAM_WAIT_ACK ? "WAIT_ACK" : "ACTIVE");
    size_t length = (size_t)prefix + s->total_questions + 1 + s->paper->length;
    if (length > sizeof(data)) return reply(srv,fd,gen,RES_ERROR,seq,"PAPER_TOO_LARGE");
    for (int i = 0; i < s->total_questions; ++i)
        data[prefix+i] = s->answers[i] ? s->answers[i] : '-';
    data[prefix+s->total_questions] = '|';
    memcpy(data+prefix+s->total_questions+1,s->paper->data,s->paper->length);
    if (network_send_packet(srv,fd,gen,RES_RECONNECT,seq,data,length)) return -1;
    if (s->exam_status == EXAM_ACTIVE) session_resume(s,fd,now);
    s->socket_fd = fd;
    s->socket_gen = gen;
    return 0;
}

static int room_job(DbEngine *db, SessionRegistry *reg, UserSession *s, const RoomAudit *audit,
                    const PacketHeader *h, const char *action) {
    long room = audit->room_id;
    DbJob job = {.type=DB_JOB_EXAM, .opcode=h->opcode, .client_fd=s->socket_fd,
                 .client_generation=s->socket_gen, .seq_id=h->seq_id, .exam_room=room};
    memcpy(job.exam_token,s->token,sizeof(job.exam_token));
    memcpy(job.room_user_id,s->user_id,sizeof(job.room_user_id));
    job.audit = *audit;
    UserSession lobby[MAX_SESSIONS];
    size_t count = 0;
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        UserSession *member = &reg->items[i];
        if (!member->active || member->room_id != room) continue;
        if (h->opcode == REQ_JOIN_ROOM) {
            if (member->pending == REQ_ADM_CLOSE_ROOM || member->pending == REQ_START_ROOM) return -1;
            continue;
        }
        if (member->pending || member->exam_status == EXAM_SUBMITTING) return -1;
        if (member->role == ROLE_STUDENT && member->exam_status == EXAM_IDLE &&
            (member->socket_fd >= 0 || difftime(time(NULL),member->disconnected_at) < SESSION_TTL_SEC))
            lobby[count++] = *member;
    }
    if (h->opcode == REQ_START_ROOM) {
        job.payload = (char *)lobby;
        job.payload_len = count * sizeof(*lobby);
    } else if (h->opcode == REQ_JOIN_ROOM) {
        lobby[0] = *s;
        lobby[0].room_id = room;
        job.payload = (char *)lobby;
        job.payload_len = sizeof(*lobby);
    } else if (h->opcode == REQ_ADM_CLOSE_ROOM && !strcmp(action,"CANCEL")) {
        job.audit.action = "ADM_CANCEL_ROOM";
        job.payload = "C";
        job.payload_len = 1;
    }
    if (db_engine_submit(db,&job)) return -1;
    s->pending = h->opcode;
    s->room_id = room;
    return 0;
}

static int reject(NetworkServer *srv, DbEngine *db, const RoomAudit *audit,
                  int fd, uint64_t gen, const char *code) {
    room_audit_error(db, audit, code);
    return reply(srv, fd, gen, RES_ERROR, audit->seq, code);
}

int exam_request(NetworkServer *srv, DbEngine *db, SessionRegistry *reg, UserSession *s,
                 int fd, uint64_t gen, const PacketHeader *h, const uint8_t *payload, RoomAudit *audit) {
    char scratch[256];
    const char *f[4];
    size_t n;
    uint32_t seq = h->seq_id;
    time_t now = time(NULL);
    if (protocol_unpack_fields(payload,h->payload_len,scratch,sizeof(scratch),f,4,&n) ||
        n < 2 || number(f[1]) <= 0)
        return reject(srv,db,audit,fd,gen,"INVALID_PAYLOAD");
    long room = number(f[1]);
    audit->room_id = room;
    if (h->opcode == REQ_RECONNECT) {
        s = session_registry_find_by_token(reg,f[0]);
        if (n != 2 || !s) return reject(srv,db,audit,fd,gen,"RECONNECT_DENIED");
        if (s->left_room_id == room && s->exam_status == EXAM_IDLE && !s->room_id &&
            !s->pending && s->socket_fd < 0 && difftime(now,s->disconnected_at) < SESSION_TTL_SEC) {
            s->socket_fd = fd;
            s->socket_gen = gen;
            s->last_active_time = now;
            memcpy(s->ip, audit->ip, sizeof(s->ip));
            return reply(srv,fd,gen,RES_RECONNECT,seq,"0|0|LEFT");
        }
        if (s->room_id != room) return reject(srv,db,audit,fd,gen,"RECONNECT_DENIED");
        if (s->pending == REQ_LEAVE_ROOM && s->socket_fd < 0)
            return reject(srv,db,audit,fd,gen,"ROOM_BUSY_OR_EMPTY");
        if (s->exam_status == EXAM_PREPARING && now >= s->ready_until)
            release_paper(srv,db,s,now);
        int rc = reconnect(srv,s,fd,gen,seq,now);
        if (!rc && s->socket_fd == fd && s->socket_gen == gen)
            memcpy(s->ip, audit->ip, sizeof(s->ip));
        if (!rc && s->socket_fd == fd && s->socket_gen == gen && s->dirty && !s->saving)
            queue_record(db,s,EXAM_SAVE);
        return rc;
    }
    if (!s || strcmp(f[0],s->token)) return reject(srv,db,audit,fd,gen,"INVALID_TOKEN");
    memcpy(s->ip, audit->ip, sizeof(s->ip));
    if (h->opcode == REQ_LEAVE_ROOM) {
        if (n != 2 || s->room_id != room || s->exam_status != EXAM_IDLE || s->paper)
            return reject(srv,db,audit,fd,gen,"INVALID_STATE");
        if (s->pending || room_job(db,reg,s,audit,h,"LEAVE"))
            return reject(srv,db,audit,fd,gen,"ROOM_BUSY_OR_EMPTY");
        return 0;
    }
    if (h->opcode == REQ_JOIN_ROOM || h->opcode == REQ_START_ROOM || h->opcode == REQ_ADM_CLOSE_ROOM) {
        const char *action = n == 3 ? f[2] : "CLOSE";
        if (n > 2 && (h->opcode != REQ_ADM_CLOSE_ROOM || n != 3 ||
                      (strcmp(action,"CLOSE") && strcmp(action,"CANCEL"))))
            return reject(srv,db,audit,fd,gen,"INVALID_PAYLOAD");
        if (h->opcode == REQ_JOIN_ROOM && s->exam_status == EXAM_SUBMITTED) {
            free(s->paper);
            s->paper = NULL;
            s->room_id = 0;
            s->exam_status = EXAM_IDLE;
            s->paused = s->disconnect_count = s->dirty = 0;
            s->submit_seq = 0;
            s->submit_reason = NULL;
            memset(s->answers,0,sizeof(s->answers));
        }
        for (size_t i = 0; i < MAX_SESSIONS; ++i) {
            UserSession *other = &reg->items[i];
            if (other != s && other->active && other->room_id && !strcmp(other->user_id,s->user_id) &&
                other->exam_status != EXAM_SUBMITTED)
                return reject(srv,db,audit,fd,gen,"EXAM_IN_PROGRESS");
        }
        if (s->pending || s->room_id || s->exam_status == EXAM_ACTIVE || room_job(db,reg,s,audit,h,action))
            return reject(srv,db,audit,fd,gen,"ROOM_BUSY_OR_EMPTY");
        return 0;
    }
    if (s->room_id != room || !s->paper) return reject(srv,db,audit,fd,gen,"EXAM_DENIED");
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        UserSession *admin = &reg->items[i];
        if (admin->room_id == room && admin->pending == REQ_ADM_CLOSE_ROOM)
            return reject(srv,db,audit,fd,gen,"ROOM_CLOSING");
    }
    if (h->opcode == REQ_EXAM_READY) {
        if (n != 2) return reject(srv,db,audit,fd,gen,"INVALID_PAYLOAD");
        /* Bấm đúng lúc hết giờ có thể đến sau gói phát đề tự động. */
        if (s->exam_status == EXAM_WAIT_ACK || s->exam_status == EXAM_ACTIVE) return 0;
        if (s->exam_status != EXAM_PREPARING) return reject(srv,db,audit,fd,gen,"INVALID_STATE");
        room_audit_write(db,audit,"OK","state=READY");
        release_paper(srv,db,s,now);
        return 0;
    }
    if (h->opcode == ACK_EXAM_RCV) {
        if (s->exam_status != EXAM_WAIT_ACK || now >= s->exam_end_at || n != 4 || number(f[2]) != s->total_questions ||
            number(f[3]) != protocol_checksum(s->paper->data,s->paper->length) ||
            difftime(now,s->disconnected_at) >= SESSION_TTL_SEC)
            return reject(srv,db,audit,fd,gen,"INVALID_ACK");
        s->exam_status = EXAM_ACTIVE;
        s->paused = 0;
        s->saved_at = 0;
        s->remaining_sec = session_remaining(s,now);
        s->dirty = 1;
        if (!s->saving && !queue_record(db,s,EXAM_SAVE)) s->saved_at = now;
        char detail[80];
        snprintf(detail,sizeof(detail),"state=ACTIVE questions=%d duration_sec=%d",s->total_questions,s->remaining_sec);
        room_audit_write(db,audit,"OK",detail);
        char response[24];
        snprintf(response,sizeof(response),"0|%d",s->remaining_sec);
        return reply(srv,fd,gen,ACK_EXAM_RCV,seq,response);
    }
    if (h->opcode == REQ_SUBMIT_EXAM && s->exam_status == EXAM_SUBMITTED) {
        room_audit_write(db,audit,"OK","duplicate=true cached_result=true");
        return reply(srv,fd,gen,RES_SUBMIT_EXAM,seq,s->result);
    }
    if (s->exam_status != EXAM_ACTIVE || s->paused || session_autosubmit_due(s,now))
        return reject(srv,db,audit,fd,gen,"EXAM_INACTIVE");
    if (h->opcode == REQ_UPDATE_ANS) {
        long index = n == 4 ? number(f[2]) : -1;
        if (index < 1 || index > s->total_questions || strlen(f[3]) != 1 || !strchr("ABCD",f[3][0]))
            return reject(srv,db,audit,fd,gen,"INVALID_ANSWER");
        char previous = s->answers[index-1];
        s->answers[index-1] = f[3][0];
        s->dirty = 1;
        char detail[80];
        snprintf(detail,sizeof(detail),"question_index=%ld change=%s",index,
                 !previous || previous == '-' ? "FIRST" : previous == f[3][0] ? "UNCHANGED" : "REPLACED");
        room_audit_write(db,audit,"OK",detail);
        return reply(srv,fd,gen,RES_UPDATE_ANS,seq,"0");
    }
    if (n > 3 || (n == 3 && (strlen(f[2]) != (size_t)s->total_questions ||
        strspn(f[2],"ABCD-") != (size_t)s->total_questions)))
        return reject(srv,db,audit,fd,gen,"INVALID_ANSWER");
    if (n == 3) memcpy(s->answers,f[2],s->total_questions);
    submit(s,now,seq,NULL);
    if (!s->saving) queue_record(db,s,REQ_SUBMIT_EXAM);
    return 0;
}

void exam_disconnect(SessionRegistry *reg, UserSession *s) {
    if (!s) return;
    if (s->exam_status == EXAM_ACTIVE) session_freeze(s,time(NULL));
    else if (s->exam_status == EXAM_IDLE && s->room_id && s->role == ROLE_STUDENT) {
        s->socket_fd = -1;
        s->disconnected_at = time(NULL);
    } else if (s->exam_status == EXAM_PREPARING || s->exam_status == EXAM_WAIT_ACK ||
               s->exam_status == EXAM_SUBMITTING || s->pending)
        s->socket_fd = -1;
    else session_registry_remove(reg,s);
}

static void schedule_cutoff(SessionRegistry *reg, time_t deadline) {
    if (deadline && (!reg->next_cutoff || deadline < reg->next_cutoff))
        reg->next_cutoff = deadline;
}

void exam_tick(NetworkServer *srv, DbEngine *db, SessionRegistry *reg, time_t now) {
    if (!db) return;
    if (!reg->restored && !reg->restoring) {
        DbJob job = {.type=DB_JOB_EXAM, .opcode=EXAM_RESTORE, .client_fd=-1};
        reg->restoring = !db_engine_submit(db,&job);
    }
    if (reg->restored && !reg->expiring && reg->next_cutoff && now >= reg->next_cutoff) {
        DbJob job = {.type=DB_JOB_EXAM, .opcode=EXAM_EXPIRE, .client_fd=-1};
        if (!db_engine_submit(db,&job)) {
            reg->expiring = 1;
            reg->next_cutoff = 0;
        }
    }
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        UserSession *s = &reg->items[i];
        if (s->active && s->exam_status == EXAM_IDLE && !s->pending && s->socket_fd < 0 &&
            difftime(now,s->disconnected_at) >= SESSION_TTL_SEC)
            session_registry_remove(reg,s);
        if (!s->active || !s->paper) continue;
        if (s->exam_status == EXAM_PREPARING && now >= s->ready_until)
            release_paper(srv,db,s,now);
        if (session_autosubmit_due(s,now) ||
            (s->exam_status == EXAM_WAIT_ACK && (now >= s->exam_end_at ||
             difftime(now,s->disconnected_at) >= SESSION_TTL_SEC))) {
            char room[24];
            snprintf(room,sizeof(room),"%ld",s->room_id);
            if (s->socket_fd >= 0) reply(srv,s->socket_fd,s->socket_gen,NOTIFY_TIME_OUT,0,room);
            const char *reason = s->exam_status == EXAM_WAIT_ACK ? "ACK_TIMEOUT" :
                s->disconnect_count > MAX_EXAM_DISCONNECTS ? "DISCONNECT_LIMIT" :
                s->paused ? "GRACE_EXPIRED" : "TIMEOUT";
            submit(s,now,0,reason);
        }
        if (s->saving) continue;
        if (s->exam_status == EXAM_SUBMITTING) queue_record(db,s,REQ_SUBMIT_EXAM);
        else if (s->exam_status == EXAM_WAIT_ACK && s->dirty) queue_record(db,s,EXAM_SAVE);
        else if (s->exam_status == EXAM_ACTIVE && (s->dirty || !s->paused) &&
                 (s->paused || difftime(now,s->saved_at) >= SNAPSHOT_INTERVAL_SEC)) {
            s->remaining_sec = session_remaining(s,now);
            if (!queue_record(db,s,EXAM_SAVE)) s->saved_at = now;
        }
    }
}

static int install_papers(NetworkServer *srv, DbEngine *db, SessionRegistry *reg, const DbResult *res) {
    size_t count = res->payload_len / sizeof(ExamRecord);
    const ExamRecord *records = (const ExamRecord *)res->payload;
    for (size_t i = 0; i < count; ++i) {
        const ExamRecord *rec = &records[i];
        UserSession *s = session_registry_find_by_token(reg,rec->session.token);
        if (!s) {
            for (size_t j = 0; j < MAX_SESSIONS; ++j) {
                if (!reg->items[j].active) {
                    s = &reg->items[j];
                    *s = rec->session;
                    s->socket_fd = -1;
                    break;
                }
            }
        }
        if (!s) return -1;
        if (s->paper) continue;
        s->paper = malloc(sizeof(*s->paper));
        if (!s->paper) return -1;
        *s->paper = rec->paper;
        s->exam_status = rec->session.exam_status;
        s->remaining_sec = rec->session.remaining_sec;
        s->total_questions = rec->session.total_questions;
        s->paused = 1;
        s->disconnected_at = rec->session.disconnected_at;
        s->ready_until = rec->session.ready_until;
        s->exam_end_at = rec->session.exam_end_at;
        if (s->exam_status == EXAM_PREPARING && s->socket_fd >= 0) {
            time_t now = time(NULL);
            if (s->ready_until <= now) {
                release_paper(srv,db,s,now);
                continue;
            }
            char info[56];
            snprintf(info,sizeof(info),"%ld|%ld",s->room_id,(long)(s->ready_until-now));
            if (reply(srv,s->socket_fd,s->socket_gen,NOTIFY_EXAM_PREP,0,info))
                network_close_client(srv,s->socket_fd,s->socket_gen);
        }
    }
    return 0;
}

void exam_result(NetworkServer *srv, DbEngine *db, SessionRegistry *reg, const DbResult *res) {
    UserSession *s = session_registry_find_by_token(reg,res->exam_token);
    if (res->ok) schedule_cutoff(reg,res->ready_until);
    if (res->opcode == EXAM_EXPIRE) {
        reg->expiring = 0;
        if (!res->ok) schedule_cutoff(reg,time(NULL)+1);
        return;
    }
    if (res->opcode == EXAM_RESTORE) {
        reg->restoring = 0;
        reg->restored = res->ok && !install_papers(srv,db,reg,res);
        return;
    }
    if (res->audit.action) {
        if (!res->ok) room_audit_error(db,&res->audit,res->exam_error ? res->exam_error : "DB_ERROR");
        else room_audit_write(db,&res->audit,"OK",res->audit_detail);
        if (res->ok && res->room_finished) {
            RoomAudit finished = res->audit;
            finished.action = "FINISH_ROOM";
            room_audit_write(db,&finished,"OK","state=FINISHED");
        }
    }
    if (res->opcode == EXAM_SAVE || res->opcode == REQ_SUBMIT_EXAM) {
        if (!s || !s->paper || s->room_id != res->exam_room) return;
        s->saving = 0;
        if (!res->ok) {
            s->dirty = 1;
            if (res->exam_error && !strcmp(res->exam_error,"EXAM_CLOSED"))
                session_registry_remove(reg,s);
            return;
        }
        if (res->opcode == REQ_SUBMIT_EXAM) {
            s->exam_status = EXAM_SUBMITTED;
            memcpy(s->result,res->payload,res->payload_len+1);
            if (s->socket_fd >= 0)
                reply(srv,s->socket_fd,s->socket_gen,RES_SUBMIT_EXAM,s->submit_seq,s->result);
            else session_registry_remove(reg,s);
        }
        return;
    }
    if (s) {
        s->pending = 0;
        int in_lobby = res->opcode == REQ_LEAVE_ROOM ? !res->ok :
                       res->opcode == REQ_JOIN_ROOM && res->ok;
        if (!in_lobby) s->room_id = 0;
        if (res->opcode == REQ_LEAVE_ROOM && res->ok) s->left_room_id = res->exam_room;
        if (s->socket_fd < 0 && !in_lobby && !s->left_room_id) {
            session_registry_remove(reg,s);
            s = NULL;
        }
    }
    if (!res->ok) {
        if (s) reply(srv,s->socket_fd,s->socket_gen,RES_ERROR,res->seq_id,
                     res->exam_error ? res->exam_error : "DB_ERROR");
        return;
    }
    if (res->opcode == REQ_LEAVE_ROOM) {
        if (s) reply(srv,s->socket_fd,s->socket_gen,RES_LEAVE_ROOM,res->seq_id,"0");
    } else if (res->opcode == REQ_JOIN_ROOM) {
        if (s && s->socket_fd >= 0) network_send_packet(srv,s->socket_fd,s->socket_gen,RES_JOIN_ROOM,
                                   res->seq_id,res->join_reply,res->join_reply_len);
        if (res->payload_len && install_papers(srv,db,reg,res)) reg->restored = 0;
    } else if (res->opcode == REQ_START_ROOM) {
        if (install_papers(srv,db,reg,res)) reg->restored = 0;
        for (size_t i = 0; i < MAX_SESSIONS; ++i) {
            UserSession *member = &reg->items[i];
            if (member->room_id == res->exam_room && member->exam_status == EXAM_IDLE &&
                member->socket_fd < 0 && !member->pending) session_registry_remove(reg,member);
        }
        if (s) reply(srv,s->socket_fd,s->socket_gen,REQ_START_ROOM,res->seq_id,"0");
    } else if (res->opcode == REQ_ADM_CLOSE_ROOM) {
        for (size_t i = 0; i < MAX_SESSIONS; ++i) {
            UserSession *member = &reg->items[i];
            if (!member->active || member->room_id != res->exam_room ||
                member->exam_status == EXAM_SUBMITTED) continue;
            if (member->socket_fd >= 0)
                reply(srv,member->socket_fd,member->socket_gen,RES_ADM_CLOSE_ROOM,0,
                      res->payload ? "CANCELLED" : "CLOSED");
            if (member->paper && !res->payload) submit(member,time(NULL),0,"ADMIN_CLOSE");
            else if (member->socket_fd < 0) session_registry_remove(reg,member);
            else {
                free(member->paper);
                member->paper = NULL;
                member->saving = member->dirty = member->paused = 0;
                member->room_id = 0;
                member->exam_status = EXAM_IDLE;
            }
        }
        if (s) reply(srv,s->socket_fd,s->socket_gen,RES_ADM_CLOSE_ROOM,res->seq_id,"0");
    }
}
