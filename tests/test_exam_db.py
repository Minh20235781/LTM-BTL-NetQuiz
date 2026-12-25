"""Run against a disposable PostgreSQL database with db/schema.sql and a built server."""
import hashlib
import os
import secrets
import subprocess
import sys
import time
from contextlib import ExitStack

from helpers import checksum, connect, packet, receive, server
from test_auth_db import login, pack_fields, unpack_fields


def psql_query(url, sql):
    return subprocess.check_output(
        ["psql", "-XqAt", "-v", "ON_ERROR_STOP=1", "-d", url, "-c", sql], text=True
    ).strip()


def request(sock, opcode, expected, *fields):
    sock.sendall(packet(opcode, 1, pack_fields(*fields)))
    op, seq, body = receive(sock)
    assert (op, seq) == (expected, 1), (op, seq, body)
    return body


def main():
    url = os.getenv("TEST_DATABASE_URL")
    if not url:
        print("Skipped test_exam_db.py (set TEST_DATABASE_URL to a disposable DB).")
        return

    prefix = "exam_" + secrets.token_hex(5)
    password = "ExamTest123!"
    salt = secrets.token_hex(8)
    digest = hashlib.sha256((password + salt).encode()).hexdigest()
    names = [prefix + suffix for suffix in ("_teacher", "_admin", "_a", "_b", "_other", "_owner2")]
    roles = ("TEACHER", "ADMIN", "STUDENT", "STUDENT", "STUDENT", "TEACHER")
    users = ",".join(f"('{name}','{salt}','{digest}','Test','{role}')" for name, role in zip(names, roles))
    try:
        room = psql_query(url, f"""
            INSERT INTO users(username,salt,password_hash,full_name,role) VALUES {users};
            INSERT INTO subjects VALUES ('{prefix}','Test');
            INSERT INTO questions(subject_code,topic,difficulty,usage_type,content,
                opt_a,opt_b,opt_c,opt_d,correct_opt,status,created_by,approved_by,approved_at)
            SELECT '{prefix}','TCP',i,'EXAM','Q'||i,'right','wrong','wrong','wrong',
                'A','APPROVED',t.id,a.id,now()
            FROM generate_series(1,3) i,users t,users a
            WHERE t.username='{names[0]}' AND a.username='{names[1]}';
            INSERT INTO exam_rooms(room_code,name,subject_code,num_questions,duration_min,
                easy_count,med_count,hard_count,created_by)
            SELECT '{prefix}','Test','{prefix}',3,5,1,1,1,id FROM users
            WHERE username='{names[0]}' RETURNING id;
        """).splitlines()[-1]
        psql_query(url, f"""INSERT INTO room_participants(room_id,user_id)
            SELECT {room},id FROM users WHERE username IN ('{names[2]}','{names[3]}')""")
        if "--gtk" in sys.argv:
            with server(url) as port:
                subprocess.run(["xvfb-run", "-a", "build/test_exam_gtk", str(port),
                                names[0], names[2], password], check=True, timeout=40)
            assert psql_query(url, f"SELECT score FROM exam_results WHERE room_id={room}") == "3.33"
            psql_query(url, f"""DELETE FROM exam_results WHERE room_id={room};
                UPDATE exam_rooms SET status='WAITING',start_time=NULL,end_time=NULL WHERE id={room};
                UPDATE room_participants SET join_status='ASSIGNED',joined_at=NULL WHERE room_id={room}""")
        with server(url) as port, ExitStack() as stack:
            def connect_user(index):
                sock, fields = login(port, names[index], password)
                assert fields[0] == "0"
                return stack.enter_context(sock), fields[1]

            teacher, owner = connect_user(0)
            first, token = connect_user(2)
            second, other = connect_user(3)
            outsider, denied = connect_user(4)
            teacher2, other_owner = connect_user(5)
            admin, admin_token = connect_user(1)
            assert not request(teacher2, 0x12, 0x13, other_owner, 0)
            assert not request(outsider, 0x12, 0x13, denied, 0)
            assert unpack_fields(request(admin, 0x12, 0x13, admin_token, 0))[0] == room
            assert unpack_fields(request(first, 0x12, 0x13, token, 0))[9] == ""
            request(teacher2, 0x19, 0xff, other_owner, room, names[4])
            request(first, 0x7c, 0xff, token, room, "CANCEL")
            request(teacher, 0x14, 0xff, owner, room)
            request(outsider, 0x14, 0xff, denied, room)
            request(first, 0x14, 0x15, token, room)
            request(second, 0x14, 0x15, other, room)
            request(teacher2, 0x16, 0xff, other_owner, room)
            request(teacher, 0x19, 0xff, owner, room, names[2])
            request(teacher, 0x16, 0x16, owner, room)
            for sock, key in [(first, token), (second, other)]:
                op, _, paper = receive(sock)
                assert op == 0x17
                fields = unpack_fields(paper)
                assert fields[:3] == [room, "300", "3"]
                assert set(fields[4::6]) == {"Q1", "Q2", "Q3"}
                request(sock, 0x18, 0xff, key, room, 3, checksum(paper) ^ 1)
                request(sock, 0x20, 0xff, key, room, 1, "A")
                request(sock, 0x18, 0x18, key, room, 3, checksum(paper))
                correct = "ABCD"[fields[5:9].index("right")]
                request(sock, 0x20, 0x21, key, room, 1, "B" if correct == "A" else "A")
                request(sock, 0x20, 0x21, key, room, 1, correct)

            request(outsider, 0x20, 0xff, token, room, 1, "A")
            request(first, 0x22, 0xff, other, room)
            request(first, 0x20, 0xff, token, int(room) + 1, 1, "A")
            second.close()
            deadline = time.monotonic() + 5
            while psql_query(url, f"SELECT count(*) FROM exam_session_snapshots WHERE room_id={room} AND paused") != "1":
                assert time.monotonic() < deadline, "Expected a frozen session"
                time.sleep(0.1)
            result = request(first, 0x22, 0x23, token, room)
            assert result.startswith(b"3.33|1|3|")
            assert request(first, 0x22, 0x23, token, room) == result
            request(first, 0x20, 0xff, token, room, 1, "A")
            assert psql_query(url, f"SELECT status FROM exam_rooms WHERE id={room}") == "RUNNING"
            assert not request(first, 0x42, 0x43, token)
            resumed = stack.enter_context(connect(port))
            restored = request(resumed, 0x06, 0x07, other, room).split(b"|", 4)
            assert restored[2:] == [b"ACTIVE", (correct + "--").encode(), paper]
            assert request(resumed, 0x22, 0x23, other, room).startswith(b"3.33|1|3|")
            assert psql_query(url, f"""SELECT status,count(e.id) FROM exam_rooms r
                JOIN exam_results e ON e.room_id=r.id WHERE r.id={room} GROUP BY r.id""") == "FINISHED|2"
            assert not request(teacher2, 0x40, 0x41, other_owner, room)
            assert len(unpack_fields(request(teacher, 0x40, 0x41, owner, room))) == 16
            assert len(unpack_fields(request(admin, 0x40, 0x41, admin_token, room))) == 16
            history = unpack_fields(request(first, 0x42, 0x43, token))
            assert len(history) == 8 and history[2] == names[2]
            for action in ("CLOSE", "CANCEL"):
                forced = psql_query(url, f"""INSERT INTO exam_rooms(room_code,name,subject_code,
                    num_questions,duration_min,easy_count,med_count,hard_count,created_by)
                    SELECT '{prefix}_{action}','Test','{prefix}',3,5,1,1,1,id FROM users
                    WHERE username='{names[0]}' RETURNING id""")
                psql_query(url, f"""INSERT INTO room_participants(room_id,user_id)
                    SELECT {forced},id FROM users WHERE username='{names[2]}'""")
                request(first, 0x14, 0x15, token, forced)
                request(teacher, 0x16, 0x16, owner, forced)
                op, _, paper = receive(first)
                assert op == 0x17
                request(first, 0x18, 0x18, token, forced, 3, checksum(paper))
                request(admin, 0x7c, 0x7d, admin_token, forced, action)
                assert receive(first) == (0x7d, 0, b"CLOSED" if action == "CLOSE" else b"CANCELLED")
                if action == "CLOSE":
                    assert receive(first)[0] == 0x23
                state = psql_query(url, f"""SELECT status,count(e.id) FROM exam_rooms r
                    LEFT JOIN exam_results e ON e.room_id=r.id WHERE r.id={forced} GROUP BY r.id""")
                assert state == ("FINISHED|1" if action == "CLOSE" else "CANCELLED|0")
        print("Exam tests passed: RBAC, assignment, ACK, answer mapping, reconnect, scoring, history and admin actions.")
    finally:
        psql_query(url, f"""
            DELETE FROM exam_session_snapshots WHERE room_id IN (SELECT id FROM exam_rooms WHERE subject_code='{prefix}');
            DELETE FROM exam_results WHERE room_id IN (SELECT id FROM exam_rooms WHERE subject_code='{prefix}');
            DELETE FROM exam_rooms WHERE subject_code='{prefix}';
            DELETE FROM questions WHERE subject_code='{prefix}';
            DELETE FROM subjects WHERE code='{prefix}';
            DELETE FROM users WHERE username IN ({",".join(repr(name) for name in names)});
        """)


if __name__ == "__main__":
    main()
