#include "exam_rpc.h"
#include "exam_manager.h"
#include <inttypes.h>
#include <limits.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int command(PGconn *conn, const char *sql) {
    PGresult *r = PQexec(conn, sql);
    int ok = PQresultStatus(r) == PGRES_COMMAND_OK;
    PQclear(r);
    return ok;
}

static int rows(PGresult *r) {
    return PQresultStatus(r) == PGRES_TUPLES_OK ? PQntuples(r) : -1;
}

/* Fisher-Yates độc lập cho thứ tự câu và thứ tự A-D của từng thí sinh. */
static int shuffle(char *values, int count) {
    for (int i = count - 1; i > 0; --i) {
        unsigned char value;
        do {
            if (RAND_bytes(&value,1) != 1) return -1;
        } while (value >= 256 - 256 % (i + 1));
        int j = value % (i + 1);
        char temp = values[i];
        values[i] = values[j];
        values[j] = temp;
    }
    return 0;
}

static int build_paper(ExamRecord *record, PGresult *questions, int restore) {
    UserSession *s = &record->session;
    ExamPaper *p = &record->paper;
    int count = rows(questions);
    if (count < 1 || count > 100) return -1;
    s->total_questions = count;
    char indices[100], room[24], duration[16], total[16];
    for (int i = 0; i < count; ++i) indices[i] = (char)i;
    if (!restore && shuffle(indices, count)) return -1;
    snprintf(room, sizeof(room), "%ld", s->room_id);
    snprintf(duration, sizeof(duration), "%d", p->duration);
    snprintf(total, sizeof(total), "%d", count);
    const char *fields[3 + 6 * 100] = {room, duration, total};
    char numbers[100][16];
    for (int i = 0; i < count; ++i) {
        int row = indices[i];
        p->ids[i] = strtoll(PQgetvalue(questions,row,0), NULL, 10);
        memcpy(p->order[i], "ABCD", 5);
        if (restore) {
            const char *order = PQgetvalue(questions,row,7);
            if (strlen(order) != 4 || strspn(order, "ABCD") != 4) return -1;
            memcpy(p->order[i], order, 4);
            s->answers[i] = PQgetvalue(questions,row,8)[0];
        } else if (shuffle(p->order[i], 4)) return -1;
        snprintf(numbers[i], sizeof(numbers[i]), "%d", i + 1);
        fields[3 + i*6] = numbers[i];
        fields[4 + i*6] = PQgetvalue(questions,row,1);
        for (int j = 0; j < 4; ++j) {
            char original = p->order[i][j];
            fields[5 + i*6 + j] = PQgetvalue(questions,row,2 + original - 'A');
            if (original == PQgetvalue(questions,row,6)[0]) p->correct[i] = 'A' + j;
        }
        if (!p->correct[i]) return -1;
    }
    /* Dành chỗ cho trạng thái, số giây và chuỗi đáp án khi gửi lại đề. */
    size_t capacity = sizeof(p->data) - (size_t)count - 32;
    return protocol_pack_fields(p->data, capacity, fields, 3 + 6*count, &p->length);
}

/* Đáp án lưu theo chỉ số hiển thị, option_order lưu theo ID gốc. */
static int save_snapshot(PGconn *conn, const UserSession *s, const ExamPaper *p) {
    char ids[2400] = "[", orders[3600] = "{", answers[1600] = "{";
    char room[24], remaining[16], count[16], disconnected[24];
    for (int i = 0; i < s->total_questions; ++i) {
        const char *comma = i ? "," : "";
        snprintf(ids + strlen(ids), sizeof(ids) - strlen(ids), "%s%" PRId64, comma,p->ids[i]);
        snprintf(orders + strlen(orders), sizeof(orders) - strlen(orders),
                 "%s\"%" PRId64 "\":\"%s\"", comma,p->ids[i],p->order[i]);
        snprintf(answers + strlen(answers), sizeof(answers) - strlen(answers),
                 "%s\"%d\":\"%c\"", comma,i+1,s->answers[i] ? s->answers[i] : '-');
    }
    /* Chỉ có trong snapshot đã phát đề nhưng chưa ACK. Khởi động lại không cộng giờ. */
    if (s->exam_status == EXAM_WAIT_ACK)
        snprintf(answers + strlen(answers),sizeof(answers)-strlen(answers),
                 ",\"issued_at\":%lld",(long long)s->disconnected_at);
    strcat(ids, "]"); strcat(orders, "}"); strcat(answers, "}");
    snprintf(room,sizeof(room),"%ld",s->room_id);
    snprintf(remaining,sizeof(remaining),"%d",s->remaining_sec);
    snprintf(count,sizeof(count),"%d",s->disconnect_count);
    snprintf(disconnected,sizeof(disconnected),"%lld",(long long)s->disconnected_at);
    const char *args[] = {s->token,s->user_id,room,ids,answers,orders,remaining,
                          s->paused ? "true" : "false",count,
                          s->paused && s->exam_status == EXAM_ACTIVE ? disconnected : NULL};
    if (s->exam_status != EXAM_PREPARING) {
        PGresult *update = PQexecParams(conn,
            "UPDATE public.exam_session_snapshots SET answers=$5::jsonb,remaining_sec=$7::int,"
            " paused=$8::boolean,disconnect_count=$9::int,disconnected_at=to_timestamp($10::double precision),"
            " updated_at=now() WHERE token=$1 AND user_id=$2::uuid AND room_id=$3::bigint"
            " AND question_ids=$4::jsonb AND option_order=$6::jsonb",10,NULL,args,NULL,NULL,0);
        int ok = PQresultStatus(update) == PGRES_COMMAND_OK && !strcmp(PQcmdTuples(update),"1");
        PQclear(update);
        return ok;
    }
    PGresult *r = PQexecParams(conn,
        "INSERT INTO public.exam_session_snapshots(token,user_id,room_id,question_ids,answers,"
        "option_order,remaining_sec,paused,disconnect_count,disconnected_at)"
        " VALUES($1,$2::uuid,$3::bigint,$4::jsonb,$5::jsonb,$6::jsonb,$7::int,$8::boolean,"
        " $9::int,to_timestamp($10::double precision))",
        10,NULL,args,NULL,NULL,0);
    int ok = PQresultStatus(r) == PGRES_COMMAND_OK && !strcmp(PQcmdTuples(r),"1");
    PQclear(r);
    return ok;
}

/* Phòng đã bị khóa. Người đến muộn dùng cùng bộ câu, kể cả khi người đầu đã nộp. */
static PGresult *room_questions(PGconn *conn, const char **args, int late) {
    if (late) {
        PGresult *existing = PQexecParams(conn,
            "WITH paper AS (SELECT coalesce("
            " (SELECT question_ids FROM public.exam_session_snapshots WHERE room_id=$1::bigint LIMIT 1),"
            " (SELECT jsonb_agg(id) FROM jsonb_object_keys((SELECT answers_detail FROM public.exam_results"
            " WHERE room_id=$1::bigint LIMIT 1)) AS ids(id))) AS questions)"
            " SELECT q.id,q.content,q.opt_a,q.opt_b,q.opt_c,q.opt_d,q.correct_opt,q.difficulty"
            " FROM paper CROSS JOIN LATERAL jsonb_array_elements_text(questions) AS ids(id)"
            " JOIN public.questions q ON q.id=ids.id::bigint",1,NULL,args,NULL,NULL,0);
        if (rows(existing) != 0) return existing;
        PQclear(existing);
    }
    return PQexecParams(conn,
        "SELECT id,content,opt_a,opt_b,opt_c,opt_d,correct_opt,difficulty FROM ("
        " SELECT q.*,row_number() OVER(PARTITION BY difficulty ORDER BY random()) AS pos,"
        " CASE difficulty WHEN 1 THEN easy_count WHEN 2 THEN med_count ELSE hard_count END AS quota"
        " FROM public.questions q JOIN public.exam_rooms r USING(subject_code)"
        " WHERE r.id=$1::bigint AND q.status='APPROVED' AND q.usage_type='EXAM') bank"
        " WHERE pos<=quota",1,NULL,args,NULL,NULL,0);
}

static const char *prepare_papers(PGconn *conn, const DbJob *job, const char **args,
                                  DbResult *out, int minutes, int total) {
    if (total < 1 || total > 100 || minutes < 1 || minutes > INT_MAX/60) return "INVALID_CONFIG";
    int late = job->opcode == REQ_JOIN_ROOM;
    PGresult *q = room_questions(conn,args,late);
    const char *error = rows(q) < 0 ? "DB_ERROR" : "INSUFFICIENT_QUESTIONS";
    /* Mỗi nhóm bị giới hạn đúng quota và tổng quota bằng num_questions. */
    if (rows(q) != total) goto done;
    const UserSession *lobby = (const UserSession *)job->payload;
    size_t size = job->payload_len / sizeof(*lobby);
    if (!size) {
        PQclear(q);
        return NULL;
    }
    out->payload = calloc(size,sizeof(ExamRecord));
    error = "DB_ERROR";
    if (!out->payload) goto done;
    for (size_t i = 0; i < size; ++i) {
        const char *params[] = {args[0],lobby[i].user_id};
        PGresult *member = PQexecParams(conn,
            "SELECT 1 FROM public.room_participants p JOIN public.users u ON u.id=p.user_id"
            " WHERE p.room_id=$1::bigint AND p.user_id=$2::uuid AND p.join_status='JOINED'"
            " AND u.role='STUDENT' AND u.status='ACTIVE' AND NOT u.must_change_pwd",2,NULL,params,NULL,NULL,0);
        int valid = rows(member);
        PQclear(member);
        if (valid < 0) goto done;
        if (!valid) continue;
        ExamRecord *rec = (ExamRecord *)(out->payload + out->payload_len);
        rec->session = lobby[i];
        rec->paper.duration = minutes * 60;
        rec->session.remaining_sec = rec->paper.duration;
        rec->session.exam_status = EXAM_PREPARING;
        rec->session.ready_until = out->ready_until;
        rec->session.paused = 1;
        if (build_paper(rec,q,0)) {
            error = "PAPER_TOO_LARGE";
            goto done;
        }
        if (!save_snapshot(conn,&rec->session,&rec->paper)) goto done;
        out->payload_len += sizeof(*rec);
    }
    error = late && !out->payload_len ? "JOIN_DENIED" : NULL;
done:
    PQclear(q);
    return error;
}

static const char *start_room(PGconn *conn, const DbJob *job, const char **args, DbResult *out) {
    PGresult *room = PQexecParams(conn,
        "UPDATE public.exam_rooms r SET status='RUNNING',start_time=date_trunc('second',clock_timestamp())"
        " WHERE r.id=$1::bigint AND created_by=$2::uuid AND status='WAITING'"
        " AND EXISTS(SELECT 1 FROM public.room_participants WHERE room_id=r.id)"
        " AND EXISTS(SELECT 1 FROM public.users WHERE id=$2::uuid AND role='TEACHER'"
        " AND status='ACTIVE' AND NOT must_change_pwd)"
        " RETURNING duration_min,num_questions,extract(epoch FROM " EXAM_CUTOFF_SQL ")::bigint",
        2,NULL,args,NULL,NULL,0);
    const char *error = rows(room) < 0 ? "DB_ERROR" : "START_DENIED";
    if (rows(room) == 1) {
        out->ready_until = strtoll(PQgetvalue(room,0,2),NULL,10);
        error = prepare_papers(conn,job,args,out,atoi(PQgetvalue(room,0,0)),atoi(PQgetvalue(room,0,1)));
        snprintf(out->audit_detail,sizeof(out->audit_detail),
                 "state=RUNNING participants=%zu questions=%s duration_min=%s",
                 out->payload_len/sizeof(ExamRecord),PQgetvalue(room,0,1),PQgetvalue(room,0,0));
    }
    PQclear(room);
    return error;
}

static const char *join_room(PGconn *conn, const DbJob *job, const char **args, DbResult *out) {
    /* Đọc hạn sau khi giữ khóa, tránh tranh chấp với chấm vắng và nộp bài. */
    PGresult *room = PQexecParams(conn,
        "SELECT r.name,r.duration_min,r.num_questions,r.status,extract(epoch FROM " EXAM_CUTOFF_SQL ")::bigint"
        " FROM public.exam_rooms r WHERE r.id=$1::bigint AND r.closed_by IS NULL"
        " AND r.status IN ('WAITING','RUNNING') FOR UPDATE",1,NULL,args,NULL,NULL,0);
    const char *error = rows(room) < 0 ? "DB_ERROR" : "JOIN_DENIED";
    if (rows(room) != 1) goto done;
    int running = !strcmp(PQgetvalue(room,0,3),"RUNNING");
    PGresult *r = PQexecParams(conn,
        "UPDATE public.room_participants p SET join_status='JOINED',joined_at=clock_timestamp()"
        " FROM public.exam_rooms r,public.users u WHERE p.room_id=r.id AND r.id=$1::bigint"
        " AND p.user_id=$2::uuid AND u.id=p.user_id AND u.role='STUDENT'"
        " AND u.status='ACTIVE' AND NOT u.must_change_pwd"
        " AND (r.status='WAITING' OR clock_timestamp() < " EXAM_CUTOFF_SQL ")"
        " AND NOT EXISTS(SELECT 1 FROM public.exam_results WHERE room_id=r.id AND user_id=p.user_id)"
        " AND NOT EXISTS(SELECT 1 FROM public.exam_session_snapshots WHERE room_id=r.id AND user_id=p.user_id)"
        " RETURNING p.user_id",2,NULL,args,NULL,NULL,0);
    int n = rows(r);
    PQclear(r);
    if (n < 0) error = "DB_ERROR";
    if (n != 1) goto done;
    const char *fields[] = {"0",PQgetvalue(room,0,0),PQgetvalue(room,0,1),PQgetvalue(room,0,2)};
    out->join_reply = malloc(MAX_PAYLOAD_SIZE);
    error = "ROOM_TOO_LARGE";
    if (!out->join_reply || protocol_pack_fields(out->join_reply,MAX_PAYLOAD_SIZE,fields,4,&out->join_reply_len))
        goto done;
    out->ready_until = strtoll(PQgetvalue(room,0,4),NULL,10);
    error = running ? prepare_papers(conn,job,args,out,atoi(fields[2]),atoi(fields[3])) : NULL;
    snprintf(out->audit_detail,sizeof(out->audit_detail),"state=%s participant=JOINED",PQgetvalue(room,0,3));
done:
    PQclear(room);
    return error;
}

static const char *restore_sessions(PGconn *conn, DbResult *out) {
    PGresult *list = PQexec(conn,
        "SELECT s.token,s.user_id,s.room_id,s.remaining_sec,s.disconnect_count,"
        " extract(epoch FROM coalesce(s.disconnected_at,s.updated_at))::bigint,"
        " r.duration_min,u.username,u.full_name,s.paused,s.disconnected_at IS NULL,"
        " jsonb_array_length(s.question_ids),r.closed_by IS NOT NULL,"
        " u.status='ACTIVE' AND u.role='STUDENT' AND NOT u.must_change_pwd,"
        " extract(epoch FROM " EXAM_CUTOFF_SQL ")::bigint,s.answers->>'issued_at'"
        " FROM public.exam_session_snapshots s JOIN public.exam_rooms r ON r.id=s.room_id"
        " JOIN public.users u ON u.id=s.user_id WHERE r.status='RUNNING'"
        " AND s.option_order IS NOT NULL");
    int n = rows(list);
    const char *error = "DB_ERROR";
    if (n < 0 || n > MAX_SESSIONS) goto done;
    out->payload = calloc(n ? n : 1, sizeof(ExamRecord));
    if (!out->payload) goto done;
    for (int i = 0; i < n; ++i) {
        ExamRecord *rec = (ExamRecord *)out->payload + i;
        UserSession *s = &rec->session;
        s->active = 1;
        s->role = ROLE_STUDENT;
        s->socket_fd = -1;
        s->paused = 1;
        strcpy(s->token,PQgetvalue(list,i,0));
        strcpy(s->user_id,PQgetvalue(list,i,1));
        s->room_id = strtol(PQgetvalue(list,i,2),NULL,10);
        s->remaining_sec = atoi(PQgetvalue(list,i,3));
        s->disconnect_count = atoi(PQgetvalue(list,i,4));
        s->disconnected_at = strtoll(PQgetvalue(list,i,5),NULL,10);
        rec->paper.duration = atoi(PQgetvalue(list,i,6))*60;
        snprintf(s->username,sizeof(s->username),"%s",PQgetvalue(list,i,7));
        snprintf(s->full_name,sizeof(s->full_name),"%s",PQgetvalue(list,i,8));
        int paused = *PQgetvalue(list,i,9) == 't';
        s->exam_status = EXAM_ACTIVE;
        if (paused && *PQgetvalue(list,i,10) == 't') {
            s->ready_until = strtoll(PQgetvalue(list,i,14),NULL,10);
            s->exam_status = PQgetisnull(list,i,15) ? EXAM_PREPARING : EXAM_WAIT_ACK;
            if (s->exam_status == EXAM_WAIT_ACK) {
                s->disconnected_at = strtoll(PQgetvalue(list,i,15),NULL,10);
                s->exam_end_at = s->disconnected_at + s->remaining_sec;
            }
        }
        if (!paused) {
            if (s->disconnect_count < INT_MAX) ++s->disconnect_count;
            s->dirty = 1;
        }
        if (*PQgetvalue(list,i,12) == 't' || *PQgetvalue(list,i,13) == 'f') {
            s->exam_status = EXAM_SUBMITTING;
            s->submit_reason = *PQgetvalue(list,i,12) == 't' ? "ADMIN_CLOSE" : "SESSION_REVOKED";
        }
        const char *args[] = {s->token};
        PGresult *q = PQexecParams(conn,
            "SELECT q.id,q.content,q.opt_a,q.opt_b,q.opt_c,q.opt_d,q.correct_opt,"
            " s.option_order->>item.id,s.answers->>item.pos::text"
            " FROM public.exam_session_snapshots s CROSS JOIN LATERAL"
            " jsonb_array_elements_text(s.question_ids) WITH ORDINALITY item(id,pos)"
            " JOIN public.questions q ON q.id=item.id::bigint WHERE s.token=$1 ORDER BY item.pos",
            1,NULL,args,NULL,NULL,0);
        int ok = rows(q) == atoi(PQgetvalue(list,i,11)) && !build_paper(rec,q,1);
        PQclear(q);
        if (!ok) goto done;
        out->payload_len += sizeof(*rec);
    }
    error = NULL;
done:
    PQclear(list);
    return error;
}

/* Cả nộp bài và chấm vắng đều giữ khóa phòng đến khi commit. */
static int finish_if_complete(PGconn *conn, const char **args, DbResult *out) {
    PGresult *r = PQexecParams(conn,
        "UPDATE public.exam_rooms r SET status='FINISHED',end_time=clock_timestamp()"
        " WHERE r.id=$1::bigint AND r.status='RUNNING'"
        " AND NOT EXISTS(SELECT 1 FROM public.exam_session_snapshots WHERE room_id=r.id)"
        " AND (r.closed_by IS NOT NULL OR NOT EXISTS(SELECT 1 FROM public.room_participants p WHERE p.room_id=r.id"
        " AND NOT EXISTS(SELECT 1 FROM public.exam_results e WHERE e.room_id=r.id AND e.user_id=p.user_id)))",
        1,NULL,args,NULL,NULL,0);
    int ok = PQresultStatus(r) == PGRES_COMMAND_OK;
    out->room_finished = ok && !strcmp(PQcmdTuples(r),"1");
    PQclear(r);
    return ok;
}

static const char *grade_absent(PGconn *conn, const char **args, DbResult *out) {
    PGresult *r = PQexecParams(conn,
        "INSERT INTO public.exam_results(room_id,user_id,mode,score,correct_count,total_questions,"
        " time_taken_sec,answers_detail)"
        " SELECT r.id,p.user_id,'EXAM',0,0,r.num_questions,0,'{}'::jsonb"
        " FROM public.exam_rooms r JOIN public.room_participants p ON p.room_id=r.id"
        " WHERE r.id=$1::bigint AND r.status='RUNNING' AND " EXAM_CUTOFF_SQL " <= coalesce(r.end_time,clock_timestamp())"
        " AND NOT EXISTS(SELECT 1 FROM public.exam_results e WHERE e.room_id=r.id AND e.user_id=p.user_id)"
        " AND NOT EXISTS(SELECT 1 FROM public.exam_session_snapshots s WHERE s.room_id=r.id AND s.user_id=p.user_id)"
        " ON CONFLICT(room_id,user_id) WHERE room_id IS NOT NULL DO NOTHING",1,NULL,args,NULL,NULL,0);
    int ok = PQresultStatus(r) == PGRES_COMMAND_OK;
    PQclear(r);
    return ok && finish_if_complete(conn,args,out) ? NULL : "DB_ERROR";
}

/* Chạy lúc khôi phục và đúng hạn sớm nhất, kể cả khi sảnh không có ai. */
static const char *expire_rooms(PGconn *conn, DbResult *out) {
    PGresult *rooms = PQexec(conn,
        "SELECT r.id FROM public.exam_rooms r WHERE r.status='RUNNING'"
        " AND (" EXAM_CUTOFF_SQL " <= clock_timestamp() OR r.closed_by IS NOT NULL)"
        " ORDER BY r.id FOR UPDATE");
    if (rows(rooms) < 0) {
        PQclear(rooms);
        return "DB_ERROR";
    }
    for (int i = 0; i < rows(rooms); ++i) {
        const char *args[] = {PQgetvalue(rooms,i,0)};
        if (grade_absent(conn,args,out)) {
            PQclear(rooms);
            return "DB_ERROR";
        }
    }
    PQclear(rooms);
    PGresult *next = PQexec(conn,
        "SELECT extract(epoch FROM min(" EXAM_CUTOFF_SQL "))::bigint"
        " FROM public.exam_rooms r WHERE r.status='RUNNING' AND r.closed_by IS NULL"
        " AND EXISTS(SELECT 1 FROM public.room_participants p WHERE p.room_id=r.id"
        " AND NOT EXISTS(SELECT 1 FROM public.exam_results e WHERE e.room_id=r.id AND e.user_id=p.user_id)"
        " AND NOT EXISTS(SELECT 1 FROM public.exam_session_snapshots s WHERE s.room_id=r.id AND s.user_id=p.user_id))");
    int ok = rows(next) == 1;
    if (ok) out->ready_until = strtoll(PQgetvalue(next,0,0),NULL,10);
    PQclear(next);
    return ok ? NULL : "DB_ERROR";
}

static const char *submit_exam(PGconn *conn, const ExamRecord *rec, DbResult *out) {
    const UserSession *s = &rec->session;
    const ExamPaper *p = &rec->paper;
    char room[24], correct[16], total[16], elapsed[16], score[32], detail[4000] = "{";
    int hits = 0;
    for (int i = 0; i < s->total_questions; ++i) {
        char selected = s->answers[i];
        if (selected == p->correct[i]) ++hits;
        char original = selected >= 'A' && selected <= 'D' ? p->order[i][selected-'A'] : '-';
        snprintf(detail + strlen(detail),sizeof(detail)-strlen(detail),
                 "%s\"%" PRId64 "\":\"%c\"",i ? "," : "",p->ids[i],original);
    }
    strcat(detail,"}");
    snprintf(room,sizeof(room),"%ld",s->room_id);
    snprintf(correct,sizeof(correct),"%d",hits);
    snprintf(total,sizeof(total),"%d",s->total_questions);
    snprintf(elapsed,sizeof(elapsed),"%d",p->duration-s->remaining_sec);
    snprintf(score,sizeof(score),"%.2f",exam_score(hits,s->total_questions));
    const char *args[] = {room,s->user_id,score,correct,total,elapsed,detail,s->token};
    /* Khóa phòng trước khi xóa snapshot để hai lượt nộp cuối không bỏ sót FINISHED. */
    PGresult *r = PQexecParams(conn,
        "SELECT status FROM public.exam_rooms WHERE id=$1::bigint FOR UPDATE",1,NULL,args,NULL,NULL,0);
    int running = rows(r) == 1 && !strcmp(PQgetvalue(r,0,0),"RUNNING");
    PQclear(r);
    if (running) {
        r = PQexecParams(conn,
            "INSERT INTO public.exam_results(room_id,user_id,mode,score,correct_count,total_questions,"
            " time_taken_sec,answers_detail) SELECT $1::bigint,$2::uuid,'EXAM',$3::numeric,$4::int,"
            " $5::int,$6::int,$7::jsonb FROM public.exam_session_snapshots"
            " WHERE token=$8 AND room_id=$1::bigint AND user_id=$2::uuid"
            " ON CONFLICT(room_id,user_id) WHERE room_id IS NOT NULL DO NOTHING",8,NULL,args,NULL,NULL,0);
        int ok = PQresultStatus(r) == PGRES_COMMAND_OK;
        PQclear(r);
        if (!ok) return "DB_ERROR";
        r = PQexecParams(conn,
            "DELETE FROM public.exam_session_snapshots WHERE room_id=$1::bigint AND user_id=$2::uuid",
            2,NULL,args,NULL,NULL,0);
        ok = PQresultStatus(r) == PGRES_COMMAND_OK;
        PQclear(r);
        if (!ok) return "DB_ERROR";
        if (!finish_if_complete(conn,args,out)) return "DB_ERROR";
    }
    r = PQexecParams(conn,
        "SELECT score,correct_count,total_questions,time_taken_sec FROM public.exam_results"
        " WHERE room_id=$1::bigint AND user_id=$2::uuid",2,NULL,args,NULL,NULL,0);
    int n = rows(r);
    if (n == 1) {
        snprintf(out->audit_detail, sizeof(out->audit_detail),
                 "reason=%s score=%s correct=%s total=%s elapsed_sec=%s",
                 s->submit_reason ? s->submit_reason : "MANUAL", PQgetvalue(r,0,0),
                 PQgetvalue(r,0,1), PQgetvalue(r,0,2), PQgetvalue(r,0,3));
        out->payload = malloc(80);
        if (out->payload) out->payload_len = snprintf(out->payload,80,"%s|%s|%s|%s",
            PQgetvalue(r,0,0),PQgetvalue(r,0,1),PQgetvalue(r,0,2),PQgetvalue(r,0,3));
    }
    PQclear(r);
    return out->payload ? NULL : n == 0 ? "EXAM_CLOSED" : "DB_ERROR";
}

static const char *close_room(PGconn *conn, const char **args, DbResult *out) {
    PGresult *r = PQexecParams(conn,
        "UPDATE public.exam_rooms SET closed_by=$2::uuid,"
        " status=CASE WHEN $3::boolean OR status='WAITING' THEN 'CANCELLED' ELSE status END,"
        " end_time=clock_timestamp()"
        " WHERE id=$1::bigint AND status IN ('WAITING','RUNNING')"
        " AND EXISTS(SELECT 1 FROM public.users WHERE id=$2::uuid AND role='ADMIN'"
        " AND status='ACTIVE' AND NOT must_change_pwd) RETURNING status",3,NULL,args,NULL,NULL,0);
    int n = rows(r);
    int cancelled = n == 1 && !strcmp(PQgetvalue(r,0,0),"CANCELLED");
    PQclear(r);
    if (n != 1) return n < 0 ? "DB_ERROR" : "CLOSE_DENIED";
    if (cancelled) {
        out->payload = strdup("CANCELLED");
        if (!out->payload) return "DB_ERROR";
        r = PQexecParams(conn,"DELETE FROM public.exam_session_snapshots WHERE room_id=$1::bigint",
                         1,NULL,args,NULL,NULL,0);
        int ok = PQresultStatus(r) == PGRES_COMMAND_OK;
        PQclear(r);
        if (!ok) return "DB_ERROR";
    } else return grade_absent(conn,args,out);
    return NULL;
}

void exam_db_run(PGconn *conn, const DbJob *job, DbResult *out) {
    char room[24];
    snprintf(room,sizeof(room),"%ld",job->exam_room);
    int cancel = job->payload_len == 1 && job->payload[0] == 'C';
    const char *args[] = {room,job->room_user_id,cancel ? "true" : "false"};
    const ExamRecord *rec = (const ExamRecord *)job->payload;
    out->exam_error = "DB_ERROR";
    if (!command(conn,"BEGIN")) return;
    switch (job->opcode) {
    case REQ_LEAVE_ROOM: {
        PGresult *left = PQexecParams(conn,
            "WITH room AS (SELECT id FROM public.exam_rooms WHERE id=$1::bigint AND status='WAITING' FOR UPDATE)"
            " UPDATE public.room_participants p SET join_status='ASSIGNED',joined_at=NULL"
            " FROM room WHERE p.room_id=room.id AND p.user_id=$2::uuid AND p.join_status='JOINED' RETURNING p.user_id",
            2,NULL,args,NULL,NULL,0);
        int n = rows(left);
        PQclear(left);
        out->exam_error = n == 1 ? NULL : n < 0 ? "DB_ERROR" : "INVALID_STATE";
        snprintf(out->audit_detail,sizeof(out->audit_detail),"state=WAITING participant=ASSIGNED");
        break;
    }
    case REQ_JOIN_ROOM:
        out->exam_error = join_room(conn,job,args,out);
        break;
    case REQ_START_ROOM:
        out->exam_error = start_room(conn,job,args,out);
        break;
    case REQ_ADM_CLOSE_ROOM:
        out->exam_error = close_room(conn,args,out);
        snprintf(out->audit_detail,sizeof(out->audit_detail),"state=%s",
                 out->payload ? "CANCELLED" : "COLLECTING");
        break;
    case REQ_SUBMIT_EXAM: out->exam_error = submit_exam(conn,rec,out); break;
    case EXAM_EXPIRE: out->exam_error = expire_rooms(conn,out); break;
    case EXAM_RESTORE:
        out->exam_error = expire_rooms(conn,out);
        if (!out->exam_error) out->exam_error = restore_sessions(conn,out);
        break;
    case EXAM_SAVE:
        out->exam_error = save_snapshot(conn,&rec->session,&rec->paper) ? NULL : "DB_ERROR";
        break;
    }
    if (out->exam_error) command(conn,"ROLLBACK");
    else if (!command(conn,"COMMIT")) out->exam_error = "DB_ERROR";
    out->ok = !out->exam_error;
}
