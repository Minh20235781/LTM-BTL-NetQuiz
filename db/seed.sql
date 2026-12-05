-- Idempotent subject data only: no default users, passwords or fake approvals.
BEGIN;
INSERT INTO public.subjects(code, name) VALUES
    ('IT4062', 'Lập trình mạng'),
    ('IT3080', 'Mạng máy tính')
ON CONFLICT (code) DO NOTHING;
COMMIT;
