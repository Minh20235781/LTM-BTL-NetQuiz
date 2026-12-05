-- Run only against a disposable database after db/schema.sql.
-- Fixtures are rolled back, including on success.
BEGIN;
DO $$
DECLARE
<<<<<<< HEAD
    teacher_a uuid;
    teacher_b uuid;
    admin uuid;
=======
    admin_u uuid;
    teacher_u uuid;
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
    student uuid;
    room bigint;
    question bigint;
BEGIN
    INSERT INTO public.users(username, salt, password_hash, full_name, role)
    VALUES ('schema_test_admin', repeat('0',16), repeat('0',64), 'Test Admin', 'ADMIN') RETURNING id INTO admin_u;
    INSERT INTO public.users(username, salt, password_hash, full_name, role)
    VALUES ('schema_test_teacher', repeat('1',16), repeat('1',64), 'Test Teacher', 'TEACHER') RETURNING id INTO teacher_u;
    INSERT INTO public.users(username, salt, password_hash, full_name, role)
<<<<<<< HEAD
    VALUES ('schema_test_admin', repeat('3',16), repeat('3',64), 'Test admin', 'ADMIN') RETURNING id INTO admin;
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
=======
    VALUES ('schema_test_student', repeat('2',16), repeat('2',64), 'Test Student', 'STUDENT') RETURNING id INTO student;
    INSERT INTO public.subjects(code, name) VALUES ('SCHEMA_TEST', 'Temporary subject');
    BEGIN
        INSERT INTO public.questions(subject_code, topic, difficulty, usage_type, content,
            opt_a, opt_b, opt_c, opt_d, correct_opt, status, created_by, approved_by, approved_at)
        VALUES ('SCHEMA_TEST', 'test', 1, 'EXAM', 'test', 'A','B','C','D','A','APPROVED',teacher_u,teacher_u,now());
        RAISE EXCEPTION 'Non-ADMIN approval was accepted' USING ERRCODE = 'P0002';
    EXCEPTION WHEN SQLSTATE 'P0001' THEN NULL;
    END;
    INSERT INTO public.questions(subject_code, topic, difficulty, usage_type, content,
        opt_a, opt_b, opt_c, opt_d, correct_opt, review_note, status, created_by, approved_by, approved_at)
    VALUES
        ('SCHEMA_TEST', 'test', 1, 'EXAM', 'test exam', 'A','B','C','D','A',NULL,'APPROVED',teacher_u,admin_u,now()),
        ('SCHEMA_TEST', 'test', 1, 'PRACTICE', 'test practice', 'A','B','C','D','A','OK','APPROVED',teacher_u,admin_u,now());
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
    BEGIN
        INSERT INTO public.exam_rooms(room_code, name, subject_code, num_questions, duration_min,
            easy_count, med_count, hard_count, created_by)
        VALUES ('SCHEMA_BAD','Bad room','SCHEMA_TEST',3,10,1,1,0,teacher_u);
        RAISE EXCEPTION 'Invalid difficulty sum was accepted';
    EXCEPTION WHEN check_violation THEN NULL;
    END;
    INSERT INTO public.exam_rooms(room_code, name, subject_code, num_questions, duration_min,
        easy_count, med_count, hard_count, created_by)
<<<<<<< HEAD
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
=======
    VALUES ('SCHEMA_OK','Test room','SCHEMA_TEST',3,10,1,1,1,teacher_u) RETURNING id INTO room;
    INSERT INTO public.room_participants(room_id, user_id, assigned_by, join_status)
    VALUES (room, student, teacher_u, 'ASSIGNED');
    UPDATE public.room_participants SET join_status = 'JOINED', joined_at = now()
    WHERE room_id = room AND user_id = student;
    INSERT INTO public.exam_session_snapshots(token, user_id, room_id, question_ids, answers,
        remaining_sec, paused, disconnect_count)
    VALUES (repeat('a',32), student, room, '[1,2,3]', '{"1":"A"}', 1200, true, 1);
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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
<<<<<<< HEAD
    RAISE NOTICE 'Schema tests passed: ADMIN-only review INSERT/UPDATE, question usage, assignment/join, paused snapshot, configuration, result uniqueness and RLS.';
=======
    RAISE NOTICE 'Schema constraints passed: ADMIN approver trigger, usage_type, room assignment, frozen snapshot, duplicate result, repeated practice and RLS.';
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
END $$;
ROLLBACK;
