-- Ẩn môn khi tạo bài mới, giữ nguyên lịch sử phòng và kết quả cũ.
ALTER TABLE public.subjects ADD COLUMN IF NOT EXISTS hidden boolean NOT NULL DEFAULT false;
