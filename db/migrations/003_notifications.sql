BEGIN;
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
