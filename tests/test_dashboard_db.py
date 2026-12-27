"""Integration tests. Only run with TEST_DATABASE_URL pointing to a disposable PostgreSQL."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
import os
import secrets
import time
import sys
import subprocess

from helpers import server, packet, receive
from test_auth_db import login, insert_admin, pack_fields, unpack_fields
from test_exam_db import request, psql_query


def main():
    url = os.environ["TEST_DATABASE_URL"]
    prefix = "dash_" + secrets.token_hex(4)
    names = [prefix + str(i) for i in range(5)]
    password = "TestOnly123!"
    roles = ["ADMIN", "ADMIN", "TEACHER", "TEACHER", "STUDENT"]
    users = ",".join(repr(name) for name in names)

    def sql(query):
        return psql_query(url, query)

    try:
        for name, role in zip(names, roles):
            insert_admin(url, name, password)
            sql(f"UPDATE users SET role='{role}' WHERE username='{name}'")
        with server(url) as port, ExitStack() as stack:
            def account(name):
                sock, result = login(port, name, password)
                assert result[0] == "0"
                stack.enter_context(sock)
                return sock, result[1]

            admin, admin2, teacher, other, student = map(account, names)
            sql(f"UPDATE users SET status='PENDING' WHERE username='{names[3]}'")
            accounts = unpack_fields(request(admin[0], 0x70, 0x71, admin[1], "ALL", "ALL", prefix, 50, 0))
            assert names[3] not in accounts and accounts[1:3] == ["4", "4"]
            sql(f"UPDATE users SET status='ACTIVE' WHERE username='{names[3]}'")

            def call(user, op, reply, *fields):
                sock, token = user
                return request(sock, op, reply, token, *fields)

            def questions(user, status="", offset=0):
                return unpack_fields(call(user, 0x52, 0x53, prefix, "tcp", "2", "EXAM", status, offset))

            for op in (0x50, 0x51, 0x52, 0x54, 0x55, 0x58, 0x78, 0x7a, 0x7e):
                assert call(student, op, 0xff) == b"PERMISSION_DENIED"
            assert call(teacher, 0x51, 0xff) == b"PERMISSION_DENIED"
            assert call(teacher, 0x58, 0xff) == b"PERMISSION_DENIED"
            assert call(admin, 0x50, 0xff) == b"PERMISSION_DENIED"
            assert call(admin, 0x58, 0x59, "ADD", prefix, "Mạng").decode() == prefix
            assert call(admin, 0x58, 0xff, "ADD", prefix, "Trùng") == b"SUBJECT_EXISTS"
            call(admin, 0x58, 0x59, "RENAME", prefix, "Lập trình mạng")
            assert prefix in unpack_fields(call(teacher, 0x56, 0x57, 0))
            call(admin, 0x58, 0x59, "HIDE", prefix, "")
            assert prefix not in unpack_fields(call(student, 0x56, 0x57, 0))
            assert prefix not in unpack_fields(call(teacher, 0x12, 0x13, "SUBJECTS"))
            draft = [prefix, "TCP", "2", "EXAM", "A|B?", "a", "b", "c", "d", "A", "Vì A"]
            assert call(teacher, 0x50, 0xff, *draft) == b"UNKNOWN_SUBJECT"
            call(admin, 0x58, 0x59, "SHOW", prefix, "")
            qid = call(teacher, 0x50, 0x59, *draft).decode()
            assert questions(teacher, "DRAFT")[6] == "A|B?"
            assert questions(other) == ["0"]
            assert call(other, 0x55, 0xff, qid, *draft) == b"INVALID_STATE"
            assert call(other, 0x54, 0xff, qid) == b"INVALID_STATE"
            assert call(admin, 0x51, 0xff, qid, "APPROVED", "") == b"INVALID_STATE"
            call(teacher, 0x54, 0x59, qid)
            assert call(teacher, 0x55, 0xff, qid, *draft) == b"INVALID_STATE"
            assert questions(admin, "UNDER_REVIEW")[1] == qid
            assert call(admin, 0x51, 0xff, qid, "REJECTED", " ") == b"INVALID_PAYLOAD"
            call(admin, 0x51, 0x59, qid, "REJECTED", "Sửa đề")
            assert questions(teacher, "DRAFT")[14] == "Sửa đề"
            draft[4] = "Câu đã sửa"
            call(teacher, 0x55, 0x59, qid, *draft)
            call(teacher, 0x54, 0x59, qid)

            def approve(user):
                sock, token = user
                sock.sendall(packet(0x51, 1, pack_fields(token, qid, "APPROVED", "")))
                return receive(sock)[0]

            with ThreadPoolExecutor(max_workers=2) as pool:
                assert sorted(pool.map(approve, [admin, admin2])) == [0x59, 0xff]
            assert questions(other, "APPROVED")[6] == "Câu đã sửa"
            for i in range(5):
                call(teacher, 0x50, 0x59, *draft)
            assert questions(teacher)[0] == "5" and questions(teacher, offset=5)[0] == "1"
            assert questions(other)[0] == "1"
            assert call(teacher, 0x50, 0xff, "SEND", *draft, "missing", *draft[1:]) == b"UNKNOWN_SUBJECT"
            assert questions(admin, "UNDER_REVIEW") == ["0"]
            batch = [value for i in range(50) for value in (draft[:4] + [f"Import {i}"] + draft[5:])]
            ids = unpack_fields(call(teacher, 0x50, 0x59, "SEND", *batch))
            assert len(set(ids)) == 50
            assert questions(admin, "UNDER_REVIEW")[0] == "5"
            assert questions(other, "UNDER_REVIEW") == ["0"]
            assert sql(f"SELECT count(*) FROM questions WHERE subject_code='{prefix}' AND status='UNDER_REVIEW'") == "50"
            assert call(teacher, 0x51, 0xff, "APPROVE_ALL") == b"PERMISSION_DENIED"
            assert call(admin, 0x51, 0x59, "APPROVE_ALL") == b"50"
            assert call(admin, 0x51, 0x59, "APPROVE_ALL") == b"0"
            assert questions(teacher, "DRAFT")[0] == "5"
            inbox = unpack_fields(call(teacher, 0x80, 0x81))
            assert "Đã phê duyệt" in inbox[2] and int(inbox[3]) >= 50
            assert unpack_fields(call(student, 0x80, 0x81, inbox[0]))[3] == "0"
            assert unpack_fields(call(teacher, 0x80, 0x81))[3] == inbox[3]
            assert request(student[0], 0x80, 0xff, teacher[1]) == b"PERMISSION_DENIED"
            assert call(student, 0x80, 0xff, "not-an-id") == b"INVALID_PAYLOAD"
            sql(f"INSERT INTO notifications(recipient,message) SELECT id,'New' FROM users WHERE username='{names[2]}'")
            after = unpack_fields(call(teacher, 0x80, 0x81, inbox[0]))
            assert after[2:4] == ["New", "1"]
            assert unpack_fields(call(teacher, 0x80, 0x81, after[0]))[3] == "0"
            assert "chờ duyệt" in unpack_fields(call(admin, 0x80, 0x81))[2]
            stats = unpack_fields(call(admin, 0x7a, 0x7b))
            assert len(stats) == 7 and int(stats[3]) == 5
            for _ in range(20):
                logs = call(admin, 0x78, 0x79, "", "", names[2], "ADD_QUESTION", "OK", 0)
                if logs:
                    break
                time.sleep(0.05)
            assert logs and unpack_fields(logs)[2] == names[2]
            assert call(admin, 0x78, 0xff, "abc", "", "", "", "", 0) == b"INVALID_DATE"
            assert sql(f"SELECT count(*) FROM activity_logs WHERE username='{names[4]}' AND result='DENIED'") != "0"
            sql(f"""INSERT INTO exam_results(user_id,mode,score,correct_count,total_questions,
                   time_taken_sec,answers_detail,submitted_at)
                   SELECT id,'PRACTICE',10,1,1,i,'{{}}',now()-i*interval '1 day'
                   FROM users,generate_series(1,51) i WHERE username='{names[4]}'""")
            recent = unpack_fields(call(student, 0x42, 0x43))
            old = unpack_fields(call(student, 0x42, 0x43, 50))
            assert recent[1] == "50" and old[1] == "1" and old[4] < recent[4] < recent[-4]
            assert call(admin, 0x7e, 0xff, names[0]) == b"PERMISSION_DENIED"
            assert call(admin, 0x7e, 0x7f, names[4]) == b"0|OK"
            assert student[0].recv(1) == b""
            assert call(admin, 0x7e, 0x7f, names[4]) == b"1|OFFLINE"
            student = account(names[4])
            for _ in range(20):
                inbox = unpack_fields(call(student, 0x80, 0x81))
                if "ngắt phiên" in inbox[2]:
                    break
                time.sleep(0.05)
            assert "ngắt phiên" in inbox[2]
            print("Dashboard passed: roles, subjects, drafts, concurrent review, filters, logs, stats and history.")
        if "--gtk" in sys.argv:
            sql(f"UPDATE users SET status='LOCKED' WHERE username='{names[2]}'")
            sql(f"UPDATE users SET status='ACTIVE' WHERE username='{names[2]}'")
            with server(url) as port:
                subprocess.run(["xvfb-run", "-a", "build/test_exam_gtk", str(port),
                                names[2], names[0], password, prefix], check=True, timeout=45)
            assert sql(f"SELECT status FROM questions WHERE subject_code='{prefix}' AND content='draft-content'") == "APPROVED"
            assert sql(f"SELECT num_questions FROM exam_rooms WHERE subject_code='{prefix}'") == "2"
    finally:
        sql(f"""DELETE FROM exam_results WHERE user_id IN (SELECT id FROM users WHERE username IN ({users}));
            DELETE FROM exam_rooms WHERE subject_code='{prefix}';
            DELETE FROM questions WHERE subject_code='{prefix}';
            DELETE FROM subjects WHERE code='{prefix}';
            DELETE FROM activity_logs WHERE username IN ({users});
            DELETE FROM users WHERE username IN ({users});""")


if __name__ == "__main__":
    main()
