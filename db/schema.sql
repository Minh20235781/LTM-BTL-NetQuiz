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
    name text NOT NULL
);
CREATE TABLE public.questions (
    id bigserial PRIMARY KEY,
    subject_code text NOT NULL REFERENCES public.subjects(code),
    topic text NOT NULL,
    difficulty smallint NOT NULL CHECK (difficulty BETWEEN 1 AND 3),
<<<<<<< HEAD
    usage_type text NOT NULL CHECK (usage_type IN ('PRACTICE','EXAM')),
=======
    usage_type text NOT NULL CHECK (usage_type IN ('PRACTICE', 'EXAM')),
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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
<<<<<<< HEAD
    CHECK (status <> 'APPROVED' OR (approved_by IS NOT NULL AND approved_at IS NOT NULL))
);
CREATE INDEX idx_q_pick ON public.questions(usage_type, subject_code, difficulty) WHERE status = 'APPROVED';
CREATE FUNCTION public.enforce_question_approver() RETURNS trigger AS $$
=======
    -- approved_by must be ADMIN: enforced by trigger trg_question_approver below.
    CHECK (status <> 'APPROVED' OR (approved_by IS NOT NULL AND approved_at IS NOT NULL))
);
CREATE INDEX idx_q_pick ON public.questions(usage_type, subject_code, difficulty) WHERE status = 'APPROVED';

CREATE OR REPLACE FUNCTION public.enforce_question_approver() RETURNS trigger AS $$
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
BEGIN
    IF NEW.status = 'APPROVED' AND NOT EXISTS (
        SELECT 1 FROM public.users WHERE id = NEW.approved_by AND role = 'ADMIN'
    ) THEN
<<<<<<< HEAD
        RAISE EXCEPTION 'Only ADMIN may approve questions' USING ERRCODE = '23514';
    END IF;
    RETURN NEW;
END $$ LANGUAGE plpgsql;
CREATE TRIGGER trg_question_approver BEFORE INSERT OR UPDATE ON public.questions
=======
        RAISE EXCEPTION 'Chỉ ADMIN mới được duyệt câu hỏi';
    END IF;
    RETURN NEW;
END $$ LANGUAGE plpgsql;

CREATE TRIGGER trg_question_approver
    BEFORE INSERT OR UPDATE ON public.questions
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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
<<<<<<< HEAD
    join_status text NOT NULL DEFAULT 'ASSIGNED' CHECK (join_status IN ('ASSIGNED','JOINED')),
=======
    join_status text NOT NULL DEFAULT 'ASSIGNED' CHECK (join_status IN ('ASSIGNED', 'JOINED')),
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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
<<<<<<< HEAD
    -- Maps displayed A-D choices back to original choices for each question.
    option_order jsonb NOT NULL CHECK (jsonb_typeof(option_order) = 'object'),
    remaining_sec integer NOT NULL CHECK (remaining_sec >= 0),
    paused boolean NOT NULL DEFAULT true,
    disconnect_count integer NOT NULL DEFAULT 0 CHECK (disconnect_count >= 0),
    disconnected_at timestamptz,
=======
    remaining_sec integer NOT NULL CHECK (remaining_sec >= 0),
    paused boolean NOT NULL DEFAULT true,
    disconnect_count integer NOT NULL DEFAULT 0 CHECK (disconnect_count >= 0),
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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
COMMIT;
