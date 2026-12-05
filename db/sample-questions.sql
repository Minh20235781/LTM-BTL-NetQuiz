<<<<<<< HEAD
-- Optional psql seed after an active TEACHER and ADMIN exist.
-- Usage: psql -v creator=teacher01 -v reviewer=admin01 -f db/sample-questions.sql
-- Run once: 60 APPROVED demo questions, 10 per difficulty for EACH usage type.
BEGIN;
CREATE TEMP TABLE seed_authors ON COMMIT DROP AS
SELECT c.id AS creator_id, r.id AS reviewer_id
FROM public.users c CROSS JOIN public.users r
WHERE c.username = :'creator' AND r.username = :'reviewer'
  AND c.role = 'TEACHER' AND r.role = 'ADMIN'
  AND c.status = 'ACTIVE' AND r.status = 'ACTIVE' AND c.id <> r.id;
DO $$ BEGIN
    IF (SELECT count(*) FROM seed_authors) <> 1 THEN
        RAISE EXCEPTION 'Need an active TEACHER creator and ADMIN reviewer';
=======
-- Optional psql seed after an active TEACHER and an active ADMIN exist.
-- Usage: psql -v creator=teacher01 -v approver=admin01 -f db/sample-questions.sql
-- Run once: adds 60 APPROVED questions (10 per difficulty for both EXAM and PRACTICE) to IT4062.
BEGIN;
CREATE TEMP TABLE seed_actors ON COMMIT DROP AS
SELECT c.id AS creator_id, a.id AS approver_id
FROM public.users c CROSS JOIN public.users a
WHERE c.username = :'creator' AND a.username = :'approver'
  AND c.role = 'TEACHER' AND a.role = 'ADMIN'
  AND c.status = 'ACTIVE' AND a.status = 'ACTIVE';
DO $$ BEGIN
    IF (SELECT count(*) FROM seed_actors) <> 1 THEN
        RAISE EXCEPTION 'Need one active TEACHER (creator) and one active ADMIN (approver)';
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
    END IF;
END $$;
-- These synthetic questions are for development only, not real assessment.
INSERT INTO public.questions(subject_code, topic, difficulty, usage_type, content,
    opt_a, opt_b, opt_c, opt_d, correct_opt, explanation, status,
    created_by, approved_by, approved_at)
SELECT 'IT4062', 'TCP framing (demo)', difficulty, usage_type,
    format('[DEMO %s %s-%s] Header NetQuiz có kích thước bao nhiêu byte?', usage_type, difficulty, n),
    '16 byte', '4 byte', '8 byte', '32 byte', 'A',
    'Header của giao thức NetQuiz gồm 16 byte; dùng câu mẫu này chỉ để kiểm thử.',
<<<<<<< HEAD
    'APPROVED', creator_id, reviewer_id, now()
FROM seed_authors CROSS JOIN generate_series(1, 3) difficulty CROSS JOIN generate_series(1, 10) n
CROSS JOIN (VALUES ('PRACTICE'), ('EXAM')) AS modes(usage_type);
=======
    'APPROVED', creator_id, approver_id, now()
FROM seed_actors
CROSS JOIN (VALUES ('EXAM'), ('PRACTICE')) AS u(usage_type)
CROSS JOIN generate_series(1, 3) difficulty
CROSS JOIN generate_series(1, 10) n;
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
COMMIT;
