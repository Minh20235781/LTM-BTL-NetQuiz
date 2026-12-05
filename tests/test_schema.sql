-- Run only against a disposable database after db/schema.sql.
-- Fixtures are rolled back, including on success.
BEGIN;
DO $$
DECLARE
    teacher_a uuid;
    teacher_b uuid;
    admin uuid;
    student uuid;
    room bigint;
    question bigint;
BEGIN
    INSERT INTO public.users(username, salt, password_hash, full_name, role)
    VALUES ('schema_test_admin', repeat('0',16), repeat('0',64), 'Test Admin', 'ADMIN') RETURNING id INTO admin;
    INSERT INTO public.users(username, salt, password_hash, full_name, role)
    VALUES ('schema_test_teacher', repeat('1',16), repeat('1',64), 'Test Teacher', 'TEACHER') RETURNING id INTO teacher_a;
    INSERT INTO public.users(username, salt, password_hash, full_name, role)
    VALUES ('schema_test_teacher_b', repeat('3',16), repeat('3',64), 'Test Teacher B', 'TEACHER') RETURNING id INTO teacher_b;
    INSERT INTO public.users(username, salt, password_hash, full_name, role)
    VALUES ('schema_test_student', repeat('2',16), repeat('2',64), 'Test student', 'STUDENT') RETURNING id INTO student;
    INSERT INTO public.subjects(code, name) VALUES ('SCHEMA_TEST', 'Temporary subject');
    BEGIN
        INSERT INTO public.questions(subject_code, topic, difficulty, usage_type, content, opt_a, opt_b, opt_c, opt_d,
            correct_opt, status, created_by, approved_by, approved_at)
        VALUES ('SCHEMA_TEST', 'test', 1, 'EXAM', 'test', 'A','B','C','D','A','APPROVED',teacher_a,teacher_b,now());
        RAISE EXCEPTION 'Teacher approval was accepted';
    EXCEPTION WHEN check_violation THEN NULL;
    END;
    INSERT INTO public.questions(subject_code, topic, difficulty, usage_type, content, opt_a, opt_b, opt_c, opt_d,
        correct_opt, status, created_by)
    VALUES ('SCHEMA_TEST', 'test', 1, 'EXAM', 'test', 'A','B','C','D','A','UNDER_REVIEW',teacher_a)
    RETURNING id INTO question;
    BEGIN
        UPDATE public.questions SET status='APPROVED',approved_by=teacher_b,approved_at=now() WHERE id=question;
        RAISE EXCEPTION 'Teacher approval via UPDATE was accepted';
    EXCEPTION WHEN check_violation THEN NULL;
    END;
    UPDATE public.questions SET status='APPROVED',approved_by=admin,approved_at=now() WHERE id=question;
    BEGIN
        INSERT INTO public.questions(subject_code, topic, difficulty, usage_type, content, opt_a, opt_b, opt_c, opt_d,
            correct_opt, created_by)
        VALUES ('SCHEMA_TEST','test',1,'BOTH','test','A','B','C','D','A',teacher_a);
        RAISE EXCEPTION 'Invalid question usage was accepted';
    EXCEPTION WHEN check_violation THEN NULL;
    END;
    BEGIN
        INSERT INTO public.exam_rooms(room_code, name, subject_code, num_questions, duration_min,
            easy_count, med_count, hard_count, created_by)
        VALUES ('SCHEMA_BAD','Bad room','SCHEMA_TEST',3,10,1,1,0,teacher_a);
        RAISE EXCEPTION 'Invalid difficulty sum was accepted';
    EXCEPTION WHEN check_violation THEN NULL;
    END;
    INSERT INTO public.exam_rooms(room_code, name, subject_code, num_questions, duration_min,
        easy_count, med_count, hard_count, created_by)
    VALUES ('SCHEMA_OK','Test room','SCHEMA_TEST',3,10,1,1,1,teacher_a) RETURNING id INTO room;
    INSERT INTO public.room_participants(room_id,user_id,assigned_by) VALUES (room,student,teacher_a);
    IF NOT EXISTS (SELECT 1 FROM public.room_participants WHERE room_id=room AND user_id=student
        AND join_status='ASSIGNED' AND joined_at IS NULL) THEN
        RAISE EXCEPTION 'Assignment should not imply joining';
    END IF;
    UPDATE public.room_participants SET join_status='JOINED',joined_at=now() WHERE room_id=room AND user_id=student;
    INSERT INTO public.exam_session_snapshots(token,user_id,room_id,question_ids,answers,option_order,
        remaining_sec,paused,disconnect_count,disconnected_at)
    VALUES (repeat('f',32),student,room,'[]','{}','{}',900,true,1,now());
    BEGIN
        UPDATE public.exam_session_snapshots SET remaining_sec=-1 WHERE token=repeat('f',32);
        RAISE EXCEPTION 'Negative remaining time was accepted';
    EXCEPTION WHEN check_violation THEN NULL;
    END;
    INSERT INTO public.exam_results(room_id,user_id,mode,score,correct_count,total_questions,time_taken_sec,answers_detail)
    VALUES (room,student,'EXAM',10,3,3,60,'{}');
    BEGIN
        INSERT INTO public.exam_results(room_id,user_id,mode,score,correct_count,total_questions,time_taken_sec,answers_detail)
        VALUES (room,student,'EXAM',10,3,3,60,'{}');
        RAISE EXCEPTION 'Duplicate result was accepted';
    EXCEPTION WHEN unique_violation THEN NULL;
    END;
    INSERT INTO public.exam_results(room_id,user_id,mode,score,correct_count,total_questions,time_taken_sec,answers_detail)
    VALUES (NULL,student,'PRACTICE',10,3,3,60,'{}'),(NULL,student,'PRACTICE',10,3,3,60,'{}');
    IF (SELECT count(*) FROM pg_class c JOIN pg_namespace n ON n.oid=c.relnamespace
        WHERE n.nspname='public' AND c.relrowsecurity AND c.relname IN
        ('users','subjects','questions','exam_rooms','room_participants','exam_results','exam_session_snapshots','activity_logs')) <> 8 THEN
        RAISE EXCEPTION 'RLS not enabled on all eight tables';
    END IF;
    RAISE NOTICE 'Schema tests passed: ADMIN-only review INSERT/UPDATE, question usage, assignment/join, paused snapshot, configuration, result uniqueness and RLS.';
END $$;
ROLLBACK;
