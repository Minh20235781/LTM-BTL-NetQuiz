-- Initial schema, applied once to an empty database/project.
-- Transactional: an error rolls back the entire migration. No DROP/TRUNCATE.
BEGIN;
CREATE EXTENSION IF NOT EXISTS pgcrypto;

CREATE TABLE public.users (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    username text UNIQUE NOT NULL CHECK (username ~ '^[A-Za-z0-9_.-]{3,32}$'),
    salt text NOT NULL CHECK (salt ~ '^[0-9a-f]{16}$'),
    password_hash char(64) NOT NULL CHECK (password_hash ~ '^[0-9a-f]{64}$'),
    full_name text NOT NULL CHECK (length(trim(full_name)) > 0),
    role text NOT NULL CHECK (role IN ('ADMIN', 'TEACHER', 'STUDENT')),
    status text NOT NULL DEFAULT 'ACTIVE' CHECK (status IN ('ACTIVE', 'PENDING', 'LOCKED')),
    failed_attempts integer NOT NULL DEFAULT 0 CHECK (failed_attempts >= 0),
    must_change_pwd boolean NOT NULL DEFAULT false,
    created_at timestamptz NOT NULL DEFAULT now(),
    last_login_at timestamptz
);
CREATE TABLE public.subjects (
    code text PRIMARY KEY,
    name text NOT NULL,
    hidden boolean NOT NULL DEFAULT false
);
CREATE TABLE public.questions (
    id bigserial PRIMARY KEY,
    subject_code text NOT NULL REFERENCES public.subjects(code),
    topic text NOT NULL,
    difficulty smallint NOT NULL CHECK (difficulty BETWEEN 1 AND 3),
    usage_type text NOT NULL CHECK (usage_type IN ('PRACTICE','EXAM')),
    content text NOT NULL,
    opt_a text NOT NULL, opt_b text NOT NULL, opt_c text NOT NULL, opt_d text NOT NULL,
    correct_opt char(1) NOT NULL CHECK (correct_opt IN ('A','B','C','D')),
    explanation text,
    review_note text,
    status text NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT','UNDER_REVIEW','APPROVED')),
    created_by uuid NOT NULL REFERENCES public.users(id),
    approved_by uuid REFERENCES public.users(id),
    created_at timestamptz NOT NULL DEFAULT now(),
    approved_at timestamptz,
    CHECK (status <> 'APPROVED' OR (approved_by IS NOT NULL AND approved_at IS NOT NULL))
);
CREATE INDEX idx_q_pick ON public.questions(usage_type, subject_code, difficulty) WHERE status = 'APPROVED';
CREATE FUNCTION public.enforce_question_approver() RETURNS trigger AS $$
BEGIN
    IF NEW.status = 'APPROVED' AND NOT EXISTS (
        SELECT 1 FROM public.users WHERE id = NEW.approved_by AND role = 'ADMIN'
    ) THEN
        RAISE EXCEPTION 'Only ADMIN may approve questions' USING ERRCODE = '23514';
    END IF;
    RETURN NEW;
END $$ LANGUAGE plpgsql;
CREATE TRIGGER trg_question_approver BEFORE INSERT OR UPDATE ON public.questions
    FOR EACH ROW EXECUTE FUNCTION public.enforce_question_approver();
CREATE TABLE public.exam_rooms (
    id bigserial PRIMARY KEY,
    room_code text UNIQUE NOT NULL,
    name text NOT NULL,
    subject_code text NOT NULL REFERENCES public.subjects(code),
    num_questions integer NOT NULL CHECK (num_questions > 0),
    duration_min integer NOT NULL CHECK (duration_min > 0),
    easy_count integer NOT NULL DEFAULT 0 CHECK (easy_count >= 0),
    med_count integer NOT NULL DEFAULT 0 CHECK (med_count >= 0),
    hard_count integer NOT NULL DEFAULT 0 CHECK (hard_count >= 0),
    status text NOT NULL DEFAULT 'WAITING' CHECK (status IN ('WAITING','RUNNING','FINISHED','CANCELLED')),
    start_time timestamptz,
    end_time timestamptz,
    created_by uuid NOT NULL REFERENCES public.users(id),
    closed_by uuid REFERENCES public.users(id),
    CHECK (easy_count::bigint + med_count + hard_count = num_questions)
);
CREATE TABLE public.room_participants (
    room_id bigint REFERENCES public.exam_rooms(id) ON DELETE CASCADE,
    user_id uuid REFERENCES public.users(id),
    assigned_by uuid REFERENCES public.users(id),
    assigned_at timestamptz NOT NULL DEFAULT now(),
    join_status text NOT NULL DEFAULT 'ASSIGNED' CHECK (join_status IN ('ASSIGNED','JOINED')),
    joined_at timestamptz,
    PRIMARY KEY (room_id, user_id)
);
CREATE INDEX idx_rp_user ON public.room_participants(user_id);
CREATE INDEX idx_room_creator ON public.exam_rooms(created_by);
CREATE TABLE public.exam_results (
    id bigserial PRIMARY KEY,
    room_id bigint REFERENCES public.exam_rooms(id),
    user_id uuid NOT NULL REFERENCES public.users(id),
    mode text NOT NULL CHECK (mode IN ('EXAM','PRACTICE')),
    score numeric(4,2) NOT NULL CHECK (score BETWEEN 0 AND 10),
    correct_count integer NOT NULL CHECK (correct_count >= 0),
    total_questions integer NOT NULL CHECK (total_questions > 0),
    time_taken_sec integer NOT NULL CHECK (time_taken_sec >= 0),
    submitted_at timestamptz NOT NULL DEFAULT now(),
    answers_detail jsonb NOT NULL CHECK (jsonb_typeof(answers_detail) = 'object'),
    CHECK (correct_count <= total_questions),
    CHECK ((mode = 'PRACTICE' AND room_id IS NULL) OR (mode = 'EXAM' AND room_id IS NOT NULL))
);
CREATE UNIQUE INDEX uq_result_room_user ON public.exam_results(room_id, user_id) WHERE room_id IS NOT NULL;
CREATE INDEX idx_result_user_time ON public.exam_results(user_id, submitted_at);
CREATE TABLE public.exam_session_snapshots (
    token char(32) PRIMARY KEY CHECK (token ~ '^[0-9a-f]{32}$'),
    user_id uuid NOT NULL REFERENCES public.users(id),
    room_id bigint NOT NULL REFERENCES public.exam_rooms(id),
    question_ids jsonb NOT NULL CHECK (jsonb_typeof(question_ids) = 'array'),
    answers jsonb NOT NULL CHECK (jsonb_typeof(answers) = 'object'),
    -- Maps displayed A-D choices back to original choices for each question.
    option_order jsonb NOT NULL CHECK (jsonb_typeof(option_order) = 'object'),
    remaining_sec integer NOT NULL CHECK (remaining_sec >= 0),
    paused boolean NOT NULL DEFAULT true,
    disconnect_count integer NOT NULL DEFAULT 0 CHECK (disconnect_count >= 0),
    disconnected_at timestamptz,
    updated_at timestamptz NOT NULL DEFAULT now()
);
CREATE TABLE public.activity_logs (
    id bigserial PRIMARY KEY,
    ts timestamptz NOT NULL DEFAULT now(),
    ip text,
    username text,
    action text NOT NULL,
    result text NOT NULL,
    detail text
);
CREATE INDEX idx_log_ts ON public.activity_logs(ts DESC);

ALTER TABLE public.users ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.subjects ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.questions ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.exam_rooms ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.room_participants ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.exam_results ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.exam_session_snapshots ENABLE ROW LEVEL SECURITY;
ALTER TABLE public.activity_logs ENABLE ROW LEVEL SECURITY;
-- API roles exist on Supabase but may be absent on a local PostgreSQL instance.
DO $$
DECLARE api_role text;
BEGIN
    FOREACH api_role IN ARRAY ARRAY['anon', 'authenticated'] LOOP
        IF EXISTS (SELECT 1 FROM pg_roles WHERE rolname = api_role) THEN
            EXECUTE format('REVOKE ALL ON TABLE public.users, public.subjects, public.questions, public.exam_rooms, public.room_participants, public.exam_results, public.exam_session_snapshots, public.activity_logs FROM %I', api_role);
            EXECUTE format('REVOKE ALL ON SEQUENCE public.questions_id_seq, public.exam_rooms_id_seq, public.exam_results_id_seq, public.activity_logs_id_seq FROM %I', api_role);
        END IF;
    END LOOP;
END $$;
CREATE TABLE IF NOT EXISTS public.notifications (
    id bigserial PRIMARY KEY,
    recipient uuid NOT NULL REFERENCES public.users(id) ON DELETE CASCADE,
    message text NOT NULL,
    created_at timestamptz NOT NULL DEFAULT now(),
    read_at timestamptz
);
CREATE INDEX IF NOT EXISTS idx_notification_inbox ON public.notifications(recipient, id DESC);
ALTER TABLE public.notifications ENABLE ROW LEVEL SECURITY;
REVOKE ALL ON public.notifications, public.notifications_id_seq FROM PUBLIC;

CREATE OR REPLACE FUNCTION public.notify_account() RETURNS trigger LANGUAGE plpgsql AS $$
DECLARE
    room_title text;
    owner_id uuid;
    actor text;
    notice text;
BEGIN
    IF TG_TABLE_NAME = 'activity_logs' THEN
        INSERT INTO public.notifications(recipient,message)
        SELECT id, 'Quản trị viên đã ngắt phiên đăng nhập của bạn.'
        FROM public.users WHERE username=NEW.detail;
    ELSIF TG_TABLE_NAME = 'users' THEN
        IF TG_OP = 'INSERT' THEN
            notice := 'Tài khoản đã được tạo với vai trò ' || NEW.role;
        ELSIF NEW.role <> OLD.role OR NEW.status <> OLD.status THEN
            notice := 'Tài khoản đã cập nhật · ' || NEW.role || ' · ' || NEW.status;
        ELSIF NEW.must_change_pwd AND NEW.password_hash <> OLD.password_hash THEN
            notice := 'Quản trị viên đã đặt lại mật khẩu tạm.';
        END IF;
        IF notice IS NOT NULL THEN
            INSERT INTO public.notifications(recipient,message) VALUES (NEW.id,notice);
        END IF;
    ELSIF TG_TABLE_NAME = 'questions' THEN
        IF NEW.status = 'UNDER_REVIEW' THEN
            INSERT INTO public.notifications(recipient,message)
            SELECT id, format('Câu hỏi #%s · %s đang chờ duyệt',NEW.id,NEW.subject_code)
            FROM public.users WHERE role='ADMIN' AND status='ACTIVE' AND id<>NEW.created_by;
        ELSIF NEW.status = 'APPROVED' OR (TG_OP='UPDATE' AND OLD.status='UNDER_REVIEW') THEN
            INSERT INTO public.notifications(recipient,message) VALUES (NEW.created_by,
                format('Câu hỏi #%s · %s',NEW.id,CASE WHEN NEW.status='APPROVED'
                    THEN 'Đã phê duyệt' ELSE 'Đã trả lại bản nháp' END));
        END IF;
    ELSIF TG_TABLE_NAME = 'room_participants' THEN
        SELECT name,created_by INTO room_title,owner_id FROM public.exam_rooms
            WHERE id=COALESCE(NEW.room_id,OLD.room_id);
        IF room_title IS NULL THEN RETURN NULL; END IF;
        IF TG_OP = 'UPDATE' THEN
            SELECT username INTO actor FROM public.users WHERE id=NEW.user_id;
            INSERT INTO public.notifications(recipient,message) VALUES (owner_id,
                format('%s %s phòng %s',actor,CASE WHEN NEW.join_status='JOINED' THEN 'đã vào' ELSE 'đã rời' END,room_title));
        ELSE
            INSERT INTO public.notifications(recipient,message) VALUES (COALESCE(NEW.user_id,OLD.user_id),
                format('%s phòng %s',CASE WHEN TG_OP='INSERT' THEN 'Bạn được phân vào' ELSE 'Bạn đã được gỡ khỏi' END,room_title));
        END IF;
    ELSIF TG_TABLE_NAME = 'exam_rooms' THEN
        notice := format('Phòng %s · %s',NEW.name,CASE NEW.status
            WHEN 'RUNNING' THEN 'Đã bắt đầu' WHEN 'FINISHED' THEN 'Đã kết thúc'
            WHEN 'CANCELLED' THEN 'Đã hủy' END);
        INSERT INTO public.notifications(recipient,message)
        SELECT user_id,notice FROM public.room_participants WHERE room_id=NEW.id;
        IF NEW.closed_by IS NOT NULL OR NEW.status='FINISHED' THEN
            INSERT INTO public.notifications(recipient,message) VALUES (NEW.created_by,notice);
        END IF;
    ELSIF TG_TABLE_NAME = 'exam_results' THEN
        SELECT name,created_by INTO room_title,owner_id FROM public.exam_rooms WHERE id=NEW.room_id;
        SELECT username INTO actor FROM public.users WHERE id=NEW.user_id;
        -- Bài có đề luôn lưu một khóa cho mỗi câu, kể cả câu bỏ trống.
        IF NEW.score = 0 AND NEW.time_taken_sec = 0 AND NEW.answers_detail = '{}'::jsonb THEN
            INSERT INTO public.notifications(recipient,message) VALUES
                (owner_id,format('%s vắng mặt · %s · 0 điểm',actor,room_title)),
                (NEW.user_id,format('Phòng %s · Bạn không vào sảnh đúng hạn và nhận 0 điểm.',room_title));
        ELSE
            INSERT INTO public.notifications(recipient,message) VALUES
                (owner_id,format('%s đã nộp bài · %s',actor,room_title));
        END IF;
    END IF;
    RETURN NULL;
END $$;

DROP TRIGGER IF EXISTS notify_kick ON public.activity_logs;
CREATE TRIGGER notify_kick AFTER INSERT ON public.activity_logs
    FOR EACH ROW WHEN (NEW.action='ADM_KICK_SESSION' AND NEW.result='OK')
    EXECUTE FUNCTION public.notify_account();
DROP TRIGGER IF EXISTS notify_user ON public.users;
CREATE TRIGGER notify_user AFTER INSERT OR UPDATE OF role,status,password_hash ON public.users
    FOR EACH ROW EXECUTE FUNCTION public.notify_account();
DROP TRIGGER IF EXISTS notify_question ON public.questions;
CREATE TRIGGER notify_question AFTER INSERT OR UPDATE OF status ON public.questions
    FOR EACH ROW EXECUTE FUNCTION public.notify_account();
DROP TRIGGER IF EXISTS notify_participant ON public.room_participants;
CREATE TRIGGER notify_participant AFTER INSERT OR DELETE OR UPDATE OF join_status ON public.room_participants
    FOR EACH ROW EXECUTE FUNCTION public.notify_account();
DROP TRIGGER IF EXISTS notify_room ON public.exam_rooms;
CREATE TRIGGER notify_room AFTER UPDATE OF status ON public.exam_rooms
    FOR EACH ROW WHEN (OLD.status IS DISTINCT FROM NEW.status) EXECUTE FUNCTION public.notify_account();
DROP TRIGGER IF EXISTS notify_submission ON public.exam_results;
CREATE TRIGGER notify_submission AFTER INSERT ON public.exam_results
    FOR EACH ROW WHEN (NEW.mode='EXAM') EXECUTE FUNCTION public.notify_account();
COMMIT;
