-- Upgrade the previous scaffold ONLY when affected tables are empty.
-- If questions/assignments/sessions exist, abort before modifying anything:
-- their purpose, approval identities and paused budgets need explicit mapping.
BEGIN;
LOCK TABLE public.questions, public.room_participants, public.exam_session_snapshots
    IN ACCESS EXCLUSIVE MODE;
DO $$ BEGIN
    IF EXISTS (SELECT 1 FROM public.questions)
       OR EXISTS (SELECT 1 FROM public.room_participants)
       OR EXISTS (SELECT 1 FROM public.exam_session_snapshots) THEN
        RAISE EXCEPTION 'Migration requires empty affected tables. Back up and explicitly map existing question usage/ADMIN approvals/assignments/session budgets first.';
    END IF;
END $$;

ALTER TABLE public.questions ADD COLUMN IF NOT EXISTS usage_type text NOT NULL
    CHECK (usage_type IN ('PRACTICE','EXAM'));
ALTER TABLE public.questions ADD COLUMN IF NOT EXISTS review_note text;
DO $$
DECLARE constraint_name text;
BEGIN
    FOR constraint_name IN SELECT conname FROM pg_constraint
        WHERE conrelid = 'public.questions'::regclass AND contype = 'c'
          AND strpos(pg_get_constraintdef(oid), 'created_by') > 0
          AND strpos(pg_get_constraintdef(oid), 'approved_by') > 0
    LOOP
        EXECUTE format('ALTER TABLE public.questions DROP CONSTRAINT %I', constraint_name);
    END LOOP;
END $$;
DROP INDEX IF EXISTS public.idx_q_pick;
CREATE INDEX idx_q_pick ON public.questions(usage_type, subject_code, difficulty) WHERE status='APPROVED';
CREATE OR REPLACE FUNCTION public.enforce_question_approver() RETURNS trigger AS $$
BEGIN
    IF NEW.status = 'APPROVED' AND NOT EXISTS (
        SELECT 1 FROM public.users WHERE id = NEW.approved_by AND role = 'ADMIN'
    ) THEN
        RAISE EXCEPTION 'Only ADMIN may approve questions' USING ERRCODE = '23514';
    END IF;
    RETURN NEW;
END $$ LANGUAGE plpgsql;
DROP TRIGGER IF EXISTS trg_question_approver ON public.questions;
CREATE TRIGGER trg_question_approver BEFORE INSERT OR UPDATE ON public.questions
    FOR EACH ROW EXECUTE FUNCTION public.enforce_question_approver();

ALTER TABLE public.room_participants ADD COLUMN IF NOT EXISTS assigned_by uuid REFERENCES public.users(id);
ALTER TABLE public.room_participants ADD COLUMN IF NOT EXISTS assigned_at timestamptz NOT NULL DEFAULT now();
ALTER TABLE public.room_participants ADD COLUMN IF NOT EXISTS join_status text NOT NULL DEFAULT 'ASSIGNED'
    CHECK (join_status IN ('ASSIGNED','JOINED'));
ALTER TABLE public.room_participants ALTER COLUMN joined_at DROP NOT NULL;
ALTER TABLE public.room_participants ALTER COLUMN joined_at DROP DEFAULT;
CREATE INDEX IF NOT EXISTS idx_rp_user ON public.room_participants(user_id);
CREATE INDEX IF NOT EXISTS idx_room_creator ON public.exam_rooms(created_by);

ALTER TABLE public.exam_session_snapshots ADD COLUMN IF NOT EXISTS remaining_sec integer NOT NULL CHECK (remaining_sec >= 0);
ALTER TABLE public.exam_session_snapshots ADD COLUMN IF NOT EXISTS paused boolean NOT NULL DEFAULT true;
ALTER TABLE public.exam_session_snapshots ADD COLUMN IF NOT EXISTS disconnect_count integer NOT NULL DEFAULT 0 CHECK (disconnect_count >= 0);
ALTER TABLE public.exam_session_snapshots DROP COLUMN IF EXISTS exam_end_at;
COMMIT;
