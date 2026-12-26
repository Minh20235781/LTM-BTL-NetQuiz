BEGIN;

-- Giữ nguyên snapshot cũ vì không thể suy ra thứ tự đáp án đã hiển thị.
ALTER TABLE public.exam_session_snapshots
    ADD COLUMN IF NOT EXISTS disconnected_at timestamptz,
    ADD COLUMN IF NOT EXISTS option_order jsonb;

DO $$
BEGIN
    IF NOT EXISTS (
        SELECT 1 FROM pg_constraint
        WHERE conrelid = 'public.exam_session_snapshots'::regclass
          AND conname = 'exam_session_snapshots_option_order_check'
    ) THEN
        ALTER TABLE public.exam_session_snapshots
            ADD CONSTRAINT exam_session_snapshots_option_order_check
            CHECK (option_order IS NOT NULL AND jsonb_typeof(option_order) = 'object') NOT VALID;
    END IF;
END $$;

COMMIT;
