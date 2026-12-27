"""Run against a disposable PostgreSQL database with db/schema.sql and a built server."""
import hashlib
import os
import secrets
import subprocess
import sys
import tempfile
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


def countdown(sock, room):
    op, seq, body = receive(sock)
    assert (op, seq) == (0x1f, 0), (op, seq, body)
    number, left = unpack_fields(body)
    assert number == room and 0 < int(left) <= 300
    return int(left)


def ready(sock, token, room):
    sock.sendall(packet(0x25, 1, pack_fields(token, room)))
    op, seq, paper = receive(sock)
    assert (op, seq) == (0x17, 0), (op, seq, paper)
    return paper


def check_room_logs(url, names, terminal, tokens):
    expected = [
        ("CREATE_ROOM", "OK", 0, "state=WAITING"),
        ("LIST_STUDENTS", "OK", 0, "scope=ACTIVE_STUDENT"),
        ("ASSIGN_STUDENTS", "OK", 0, "assigned=1"),
        ("ASSIGN_STUDENTS", "DENIED", 5, "reason=PERMISSION_DENIED"),
        ("LIST_ROOMS", "OK", 0, "scope=OWNED"),
        ("LIST_ROOMS", "OK", 1, "scope=ALL"),
        ("LIST_ROOMS", "OK", 2, "scope=ASSIGNED"),
        ("JOIN_ROOM", "DENIED", 4, "reason=JOIN_DENIED"),
        ("JOIN_ROOM", "OK", 2, "participant=JOINED"),
        ("START_ROOM", "DENIED", 5, "reason=START_DENIED"),
        ("START_ROOM", "OK", 0, "state=RUNNING"),
        ("NOTIFY_START_EXAM", "OK", 2, "unicast=QUEUED"),
        ("ACK_EXAM_RCV", "FAIL", 2, "reason=INVALID_ACK"),
        ("ACK_EXAM_RCV", "OK", 2, "state=ACTIVE"),
        ("UPDATE_ANS", "OK", 2, "change=REPLACED"),
        ("UPDATE_ANS", "DENIED", 4, "reason=INVALID_TOKEN"),
        ("SUBMIT_EXAM", "OK", 2, "score=3.33"),
        ("SUBMIT_EXAM", "OK", 2, "duplicate=true"),
        ("ADM_CLOSE_ROOM", "DENIED", 2, "reason=PERMISSION_DENIED"),
        ("ADM_CLOSE_ROOM", "OK", 1, "state=COLLECTING"),
        ("ADM_CANCEL_ROOM", "OK", 1, "state=CANCELLED"),
        ("AUTO_SUBMIT", "OK", 2, "reason=ADMIN_CLOSE"),
        ("FINISH_ROOM", "OK", 3, "state=FINISHED"),
    ]
    roles = ("TEACHER", "ADMIN", "STUDENT", "STUDENT", "STUDENT", "TEACHER")
    deadline = time.monotonic() + 10
    while True:
        rows = psql_query(url, f"""SELECT action,result,username,ip,detail FROM activity_logs
            WHERE username IN ({','.join(repr(name) for name in names)}) AND detail LIKE 'role=%'""")
        entries = [row.split("|", 4) for row in rows.splitlines()]
        missing = [(action, result, names[i], detail) for action, result, i, detail in expected
                   if not any(row[:3] == [action, result, names[i]] and detail in row[4] and
                              f"role={roles[i]}" in row[4] for row in entries)]
        if not missing:
            break
        assert time.monotonic() < deadline, missing
        time.sleep(0.1)
    terminal.seek(0)
    output = terminal.read().decode()
    for action, result, name, ip, detail in entries:
        assert ip == "127.0.0.1"
        assert f"[{result}] {action} ip={ip} user={name} {detail}" in output
        assert action not in {"VIEW_HISTORY", "VIEW_RESULTS", "RECONNECT"}
        assert "answer=" not in detail and "choice=" not in detail
    assert all(token not in rows and token not in output for token in tokens)
    assert "ExamTest123!" not in rows and "ExamTest123!" not in output
    print("Room audit passed: role, IP, outcome, terminal/DB parity and secret redaction.")


def check_preparation(url, names, password, subject):
    def connect_user(index):
        sock, fields = login(port, names[index], password)
        assert fields[0] == "0"
        return stack.enter_context(sock), fields[1]

    def can_join(sock, key):
        fields = unpack_fields(request(sock, 0x12, 0x13, key, 0))
        return any(fields[i] == room and fields[i+11] == "OPEN" for i in range(0, len(fields), 12))

    with server(url) as port, ExitStack() as stack:
        teacher, owner = connect_user(0)
        first, token = connect_user(2)
        second, other = connect_user(3)
        absent, missing = connect_user(4)
        room = unpack_fields(request(teacher, 0x10, 0x11, owner, "Late", subject, 3, 5, 1, 1, 1))[0]
        request(teacher, 0x19, 0x1a, owner, room, *names[2:5])
        request(first, 0x14, 0x15, token, room)
        # Chỉ một trong ba thí sinh đã vào sảnh khi giảng viên bắt đầu.
        request(teacher, 0x16, 0x16, owner, room)
        seconds = countdown(first, room)
        assert 285 <= seconds <= 300
        assert can_join(second, other) and can_join(absent, missing)
        paper = ready(first, token, room)
        fields = unpack_fields(paper)
        # Bấm hai lần không phát lại đề hay đặt lại thời gian.
        first.sendall(packet(0x25, 2, pack_fields(token, room)))
        request(first, 0x18, 0x18, token, room, 3, checksum(paper))
        answers = "".join("ABCD"[fields[i:i+4].index("right")] for i in (5, 11, 17))
        assert request(first, 0x22, 0x23, token, room, answers).startswith(b"10.00|")
        assert not can_join(first, token) and can_join(second, other)
        assert request(first, 0x14, 0xff, token, room) == b"JOIN_DENIED"
        time.sleep(1.1)
        request(second, 0x14, 0x15, other, room)
        left = countdown(second, room)
        assert 0 < left < seconds
        assert can_join(absent, missing)

        empty = unpack_fields(request(teacher, 0x10, 0x11, owner, "Empty", subject, 3, 5, 1, 1, 1))[0]
        request(teacher, 0x19, 0x1a, owner, empty, names[4])
        request(teacher, 0x16, 0x16, owner, empty)  # Sảnh trống

    # Đưa hai mốc về sát hạn trong DB tạm, rồi khởi động lại server thật.
    psql_query(url, f"""UPDATE exam_rooms SET start_time=date_trunc('second',now()) -
        CASE WHEN id={room} THEN interval '294 seconds' ELSE interval '301 seconds' END
        WHERE id IN ({room},{empty})""")
    with server(url) as port, ExitStack() as stack:
        resumed = stack.enter_context(connect(port))
        deadline = time.monotonic() + 5
        while True:
            resumed.sendall(packet(0x06, 1, pack_fields(other, room)))
            op, _, body = receive(resumed)
            if op == 0x07:
                break
            assert body == b"RESTORING" and time.monotonic() < deadline, body
            time.sleep(0.05)
        status, left, phase = unpack_fields(body)
        assert (status, phase) == ("0", "PREPARING") and 0 < int(left) <= 6
        absent, missing = connect_user(4)
        assert can_join(absent, missing)
        assert psql_query(url, f"""SELECT r.status,e.score FROM exam_rooms r
            JOIN exam_results e ON r.id=e.room_id WHERE r.id={empty}""") == "FINISHED|0.00"
        resumed.settimeout(10)
        op, seq, automatic = receive(resumed)
        assert (op, seq) == (0x17, 0) and set(unpack_fields(automatic)[4::6]) == set(fields[4::6])
        assert not can_join(absent, missing)
        assert request(absent, 0x14, 0xff, missing, room) == b"JOIN_DENIED"
        # Không thể kéo dài bài thi bằng cách chậm xác nhận đã nhận đề.
        time.sleep(1.1)
        ack = request(resumed, 0x18, 0x18, other, room, 3, checksum(automatic))
        assert 285 < int(ack.split(b"|")[1]) < 300
        assert psql_query(url, f"""SELECT e.score,e.correct_count,e.total_questions,e.time_taken_sec
            FROM exam_results e JOIN users u ON u.id=e.user_id
            WHERE room_id={room} AND u.username='{names[4]}'""") == "0.00|0|3|0"
        request(resumed, 0x22, 0x23, other, room)
        assert psql_query(url, f"""SELECT status,count(e.id),max(score) FROM exam_rooms r
            JOIN exam_results e ON e.room_id=r.id WHERE r.id={room}
            GROUP BY r.id""") == "FINISHED|3|10.00"
        assert unpack_fields(request(absent, 0x40, 0x41, missing, room))[4:] == ["0", "3", "0.00", "0"]
        assert psql_query(url, f"""SELECT count(*) FROM notifications n JOIN users u ON n.recipient=u.id
            WHERE (u.username='{names[4]}' AND message LIKE 'Phòng Late%0 điểm%')
               OR (u.username='{names[0]}' AND message LIKE '{names[4]} vắng mặt · Late%')""") == "2"
    if "--gtk" in sys.argv:
        late = psql_query(url, f"""INSERT INTO exam_rooms(room_code,name,subject_code,num_questions,
            duration_min,easy_count,med_count,hard_count,created_by,status,start_time)
            SELECT '{subject}_auto','Auto','{subject}',3,5,1,1,1,id,'RUNNING',now()-interval '292 seconds'
            FROM users WHERE username='{names[0]}' RETURNING id""")
        psql_query(url, f"""INSERT INTO room_participants(room_id,user_id)
            SELECT {late},id FROM users WHERE username='{names[4]}'""")
        with server(url) as port:
            subprocess.run(["xvfb-run", "-a", "build/test_exam_gtk", str(port), "auto",
                            names[4], password], check=True, timeout=25)
        assert psql_query(url, f"SELECT status FROM exam_rooms WHERE id={late}") == "FINISHED"
    print("Preparation passed: empty lobby, late entry, early finish, restart, auto-start, no-shows.")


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
            # Một thí sinh duy nhất để nộp xong là mở ngay lịch sử điểm.
            psql_query(url, f"""DELETE FROM room_participants WHERE room_id={room}
                AND user_id=(SELECT id FROM users WHERE username='{names[3]}')""")
            psql_query(url, f"""INSERT INTO questions(subject_code,topic,difficulty,usage_type,content,
                opt_a,opt_b,opt_c,opt_d,correct_opt,status,created_by,approved_by,approved_at)
                SELECT '{prefix}','TCP',1,'PRACTICE','Practice '||i,'a','b','c','d','A','APPROVED',t.id,a.id,now()
                FROM generate_series(1,10) i,users t,users a
                WHERE t.username='{names[0]}' AND a.username='{names[1]}'""")
            # Phát thông báo riêng khi sinh viên đang dùng socket của sảnh.
            psql_query(url, f"""CREATE FUNCTION {prefix}_notice() RETURNS trigger LANGUAGE plpgsql AS $$
                BEGIN
                    INSERT INTO notifications(recipient,message) VALUES (NEW.user_id,'Lobby test');
                    RETURN NEW;
                END $$;
                CREATE TRIGGER {prefix}_notice AFTER UPDATE OF join_status ON room_participants
                FOR EACH ROW WHEN (NEW.room_id={room} AND NEW.join_status='JOINED')
                EXECUTE FUNCTION {prefix}_notice()""")
            with server(url) as port:
                subprocess.run(["xvfb-run", "-a", "build/test_exam_gtk", str(port),
                                names[0], names[2], password], check=True, timeout=40)
            assert psql_query(url, f"SELECT score FROM exam_results WHERE room_id={room}") == "3.33"
            psql_query(url, f"""DELETE FROM exam_results WHERE room_id={room} OR user_id=(SELECT id FROM users WHERE username='{names[2]}');
                DELETE FROM activity_logs WHERE username IN ('{names[0]}','{names[2]}');
                UPDATE exam_rooms SET status='WAITING',start_time=NULL,end_time=NULL WHERE id={room};
                UPDATE room_participants SET join_status='ASSIGNED',joined_at=NULL WHERE room_id={room};
                INSERT INTO room_participants(room_id,user_id) SELECT {room},id FROM users WHERE username='{names[3]}'""")
        with tempfile.TemporaryFile() as terminal, server(url, stderr=terminal) as port, ExitStack() as stack:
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
            request(teacher, 0x12, 0x13, owner, 0)
            request(teacher, 0x1b, 0x1c, owner, prefix, 0)
            created = unpack_fields(request(teacher, 0x10, 0x11, owner, "Audit", prefix, 3, 5, 1, 1, 1))[0]
            request(teacher, 0x19, 0x1a, owner, created, names[4])
            request(teacher2, 0x19, 0xff, other_owner, room, names[4])
            request(first, 0x7c, 0xff, token, room, "CANCEL")
            request(teacher, 0x14, 0xff, owner, room)
            request(outsider, 0x14, 0xff, denied, room)
            request(first, 0x14, 0x15, token, room)
            request(second, 0x14, 0x15, other, room)
            assert request(second, 0x1d, 0x1e, other, room) == b"0"
            assert request(second, 0x1d, 0xff, other, room) == b"INVALID_STATE"
            assert psql_query(url, f"SELECT count(*) FROM room_participants WHERE room_id={room} AND join_status='JOINED'") == "1"
            request(second, 0x14, 0x15, other, room)
            # Đóng socket ngay sau khi gửi, trước khi đọc phản hồi rời sảnh.
            second.sendall(packet(0x1d, 1, pack_fields(other, room)))
            second.close()
            deadline = time.monotonic() + 5
            while True:
                second = stack.enter_context(connect(port))
                second.sendall(packet(0x06, 1, pack_fields(other, room)))
                op, _, result = receive(second)
                if op == 0x07:
                    break
                assert result in (b"ROOM_BUSY_OR_EMPTY", b"RECONNECT_DENIED")
                second.close()
                assert time.monotonic() < deadline
                time.sleep(0.05)
            assert result == b"0|0|LEFT"
            with connect(port) as duplicate:
                assert request(duplicate, 0x06, 0xff, other, room) == b"RECONNECT_DENIED"
            request(second, 0x14, 0x15, other, room)
            request(teacher2, 0x16, 0xff, other_owner, room)
            request(teacher, 0x19, 0xff, owner, room, names[2])
            request(teacher, 0x16, 0x16, owner, room)
            for sock, key in [(first, token), (second, other)]:
                assert countdown(sock, room) >= 285
                assert request(sock, 0x18, 0xff, key, room, 3, 0) == b"INVALID_ACK"
                assert request(sock, 0x22, 0xff, key, room) == b"EXAM_INACTIVE"
                paper = ready(sock, key, room)
                assert request(sock, 0x1d, 0xff, key, room) == b"INVALID_STATE"
                fields = unpack_fields(paper)
                assert fields[:3] == [room, "300", "3"]
                assert set(fields[4::6]) == {"Q1", "Q2", "Q3"}
                request(sock, 0x18, 0xff, key, room, 3, checksum(paper) ^ 1)
                request(sock, 0x20, 0xff, key, room, 1, "A")
                if key == other:
                    # Mất kết nối trước ACK: đăng nhập lại phải nhận đúng đề đang chờ.
                    sock.close()
                    deadline = time.monotonic() + 5
                    while True:
                        sock = connect(port)
                        sock.sendall(packet(0x03, 1, pack_fields(names[3], password)))
                        op, _, response = receive(sock)
                        if op == 0x04:
                            relogin = unpack_fields(response)
                            break
                        assert op == 0xff and response == b"EXAM_IN_PROGRESS"
                        sock.close()
                        assert time.monotonic() < deadline, "Expected disconnected session"
                        time.sleep(0.1)
                    second = stack.enter_context(sock)
                    assert relogin[1] == key and relogin[5] == room
                    pending = request(sock, 0x06, 0x07, key, room).split(b"|", 4)
                    assert 0 < int(pending[1]) <= 300
                    assert pending[2:] == [b"WAIT_ACK", b"---", paper]
                request(sock, 0x18, 0x18, key, room, 3, checksum(paper))
                correct = "ABCD"[fields[5:9].index("right")]
                request(sock, 0x20, 0x21, key, room, 1, "B" if correct == "A" else "A")
                request(sock, 0x20, 0x21, key, room, 1, correct)

            request(outsider, 0x20, 0xff, token, room, 1, "A")
            request(first, 0x22, 0xff, other, room)
            request(first, 0x20, 0xff, token, int(room) + 1, 1, "A")
            second.close()
            deadline = time.monotonic() + 5
            while psql_query(url, f"SELECT count(*) FROM exam_session_snapshots WHERE room_id={room} AND paused AND disconnected_at IS NOT NULL") != "1":
                assert time.monotonic() < deadline, "Expected a frozen session"
                time.sleep(0.1)
            result = request(first, 0x22, 0x23, token, room)
            assert result.startswith(b"3.33|1|3|")
            assert request(first, 0x22, 0x23, token, room) == result
            request(first, 0x20, 0xff, token, room, 1, "A")
            assert psql_query(url, f"SELECT status FROM exam_rooms WHERE id={room}") == "RUNNING"
            assert unpack_fields(request(first, 0x42, 0x43, token)) == ["0", "0"]
            assert not request(first, 0x40, 0x41, token, room)
            resumed = stack.enter_context(connect(port))
            frozen = psql_query(url, f"SELECT remaining_sec FROM exam_session_snapshots WHERE room_id={room} AND paused AND disconnected_at IS NOT NULL")
            time.sleep(1.1)
            restored = request(resumed, 0x06, 0x07, other, room).split(b"|", 4)
            assert int(restored[1]) == int(frozen)
            assert restored[2:] == [b"ACTIVE", (correct + "--").encode(), paper]
            assert request(resumed, 0x22, 0x23, other, room).startswith(b"3.33|1|3|")
            assert psql_query(url, f"""SELECT status,count(e.id) FROM exam_rooms r
                JOIN exam_results e ON e.room_id=r.id WHERE r.id={room} GROUP BY r.id""") == "FINISHED|2"
            assert not request(teacher2, 0x40, 0x41, other_owner, room)
            assert len(unpack_fields(request(teacher, 0x40, 0x41, owner, room))) == 16
            assert len(unpack_fields(request(admin, 0x40, 0x41, admin_token, room))) == 16
            mine = unpack_fields(request(first, 0x40, 0x41, token, room, 0))
            assert len(mine) == 8 and mine[2] == names[2]
            assert not request(first, 0x40, 0x41, token, room, 50)
            assert not request(teacher, 0x40, 0x41, owner, room, 50)
            assert len(unpack_fields(request(teacher, 0x40, 0x41, owner, room, 1))) == 8
            history = unpack_fields(request(first, 0x42, 0x43, token))
            assert len(history) == 8 and history[:4] == ["0", "1", "Test", "EXAM"]
            assert history[5:] == ["1", "3", "3.33"]
            for action in ("CLOSE", "CANCEL"):
                forced = psql_query(url, f"""INSERT INTO exam_rooms(room_code,name,subject_code,
                    num_questions,duration_min,easy_count,med_count,hard_count,created_by)
                    SELECT '{prefix}_{action}','Test','{prefix}',3,5,1,1,1,id FROM users
                    WHERE username='{names[0]}' RETURNING id""")
                psql_query(url, f"""INSERT INTO room_participants(room_id,user_id)
                    SELECT {forced},id FROM users WHERE username='{names[2]}'""")
                request(first, 0x14, 0x15, token, forced)
                request(teacher, 0x16, 0x16, owner, forced)
                countdown(first, forced)
                paper = ready(first, token, forced)
                request(first, 0x18, 0x18, token, forced, 3, checksum(paper))
                request(admin, 0x7c, 0x7d, admin_token, forced, action)
                assert receive(first) == (0x7d, 0, b"CLOSED" if action == "CLOSE" else b"CANCELLED")
                if action == "CLOSE":
                    assert receive(first)[0] == 0x23
                state = psql_query(url, f"""SELECT status,count(e.id) FROM exam_rooms r
                    LEFT JOIN exam_results e ON e.room_id=r.id WHERE r.id={forced} GROUP BY r.id""")
                assert state == ("FINISHED|1" if action == "CLOSE" else "CANCELLED|0")
            check_room_logs(url, names, terminal, (owner, token, other, denied, other_owner, admin_token))
        check_preparation(url, names, password, prefix)
        print("Exam tests passed: RBAC, assignment, ACK, answer mapping, reconnect, scoring, history and admin actions.")
    finally:
        psql_query(url, f"""
            DROP TRIGGER IF EXISTS {prefix}_notice ON room_participants;
            DROP FUNCTION IF EXISTS {prefix}_notice();
            DELETE FROM exam_session_snapshots WHERE room_id IN (SELECT id FROM exam_rooms WHERE subject_code='{prefix}');
            DELETE FROM exam_results WHERE room_id IN (SELECT id FROM exam_rooms WHERE subject_code='{prefix}')
                OR user_id IN (SELECT id FROM users WHERE username IN ({",".join(repr(name) for name in names)}));
            DELETE FROM exam_rooms WHERE subject_code='{prefix}';
            DELETE FROM questions WHERE subject_code='{prefix}';
            DELETE FROM subjects WHERE code='{prefix}';
            DELETE FROM activity_logs WHERE username IN ({",".join(repr(name) for name in names)});
            DELETE FROM users WHERE username IN ({",".join(repr(name) for name in names)});
        """)


if __name__ == "__main__":
    main()
