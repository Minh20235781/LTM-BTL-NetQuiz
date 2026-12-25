"""PostgreSQL integration regression tests for auth, admin guards, and concurrency.

Run explicitly against a disposable database initialized with db/schema.sql:
    TEST_DATABASE_URL='postgresql://...' python3 tests/test_auth_db.py
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
import secrets
import subprocess
import sys
from helpers import connect, packet, receive, server

REQ_REGISTER = 0x01
RES_REGISTER = 0x02
REQ_LOGIN = 0x03
RES_LOGIN = 0x04
REQ_LOGOUT = 0x05
REQ_CHANGE_PWD = 0x08
RES_CHANGE_PWD = 0x09
REQ_ADM_LIST_USERS = 0x70
RES_ADM_LIST_USERS = 0x71
REQ_ADM_CREATE_USER = 0x72
RES_ADM_CREATE_USER = 0x73
REQ_ADM_UPDATE_USER = 0x74
RES_ADM_UPDATE_USER = 0x75
REQ_ADM_RESET_PWD = 0x76
RES_ADM_RESET_PWD = 0x77
REQ_RECONNECT = 0x06
RES_RECONNECT = 0x07
REQ_UPDATE_ANS = 0x20
RES_UPDATE_ANS = 0x21
REQ_SUBMIT_EXAM = 0x22
RES_SUBMIT_EXAM = 0x23
REQ_PRACTICE = 0x30
RES_PRACTICE = 0x31
REQ_VIEW_HISTORY = 0x42
RES_VIEW_HISTORY = 0x43
RES_ERROR = 0xFF


def pack_fields(*fields):
    escaped = []
    for f in fields:
        s = str(f).replace("\\", "\\\\").replace("|", "\\|").replace("\n", "\\n").replace("\r", "\\r")
        escaped.append(s)
    return "|".join(escaped).encode()


def unpack_fields(payload):
    text = payload.decode()
    out = []
    cur = []
    i = 0
    while i < len(text):
        ch = text[i]
        if ch == "\\":
            i += 1
            nxt = text[i]
            cur.append({"\\": "\\", "|": "|", "n": "\n", "r": "\r"}[nxt])
        elif ch == "|":
            out.append("".join(cur))
            cur = []
        else:
            cur.append(ch)
        i += 1
    out.append("".join(cur))
    return out


def psql_query(db_url, sql):
    env = os.environ.copy()
    env["PGDATABASE"] = db_url
    res = subprocess.run(
        ["psql", "-X", "-t", "-A", "-v", "ON_ERROR_STOP=1", "-d", db_url, "-c", sql],
        env=env,
        capture_output=True,
        text=True,
        check=True,
    )
    return res.stdout.strip()


def insert_admin(db_url, username, password):
    salt = secrets.token_hex(8)
    digest = hashlib.sha256((password + salt).encode()).hexdigest()
    psql_query(
        db_url,
        f"INSERT INTO public.users(username, salt, password_hash, full_name, role, status, must_change_pwd) "
        f"VALUES ('{username}', '{salt}', '{digest}', 'Admin {username}', 'ADMIN', 'ACTIVE', false);",
    )


def login(port, username, password, seq=1):
    sock = connect(port)
    sock.sendall(packet(opcode=REQ_LOGIN, seq=seq, payload=pack_fields(username, password)))
    op, rseq, payload = receive(sock)
    assert op == RES_LOGIN and rseq == seq
    return sock, unpack_fields(payload)


def main():
    db_url = os.environ.get("TEST_DATABASE_URL")
    if not db_url:
        print("Skipped test_auth_db.py (set TEST_DATABASE_URL to a disposable DB to run).")
        return

    prefix = f"reg_{secrets.token_hex(4)}"
    adm1 = f"{prefix}_adm1"
    adm2 = f"{prefix}_adm2"
    stu1 = f"{prefix}_stu1"
    race_u = f"{prefix}_race"
    adm_pwd = "AdminPass123!"

    try:
        insert_admin(db_url, adm1, adm_pwd)
        with server(db_url) as port:
            # 1. Self-registration & login + audit log username/IP preservation (P1 #1).
            with connect(port) as s:
                s.sendall(packet(opcode=REQ_REGISTER, seq=1, payload=pack_fields(stu1, "Student123!", "Test Student")))
                op, _, p = receive(s)
                assert op == RES_REGISTER and unpack_fields(p)[0] == "0"

            sock_stu, fields = login(port, stu1, "Student123!", seq=2)
            assert fields[0] == "0" and len(fields[1]) == 32
            sock_stu.sendall(packet(opcode=REQ_LOGOUT, seq=3, payload=pack_fields(fields[1])))
            op, _, p = receive(sock_stu)
            assert op == 0x61 and p == b"LOGOUT_OK"
            sock_stu.close()

            # Failed login + check audit log has non-empty username and IP.
            bad_sock, bad_f = login(port, stu1, "WrongPass123!", seq=4)
            assert bad_f[0] == "1"
            bad_sock.close()
            logs_ok = psql_query(
                db_url,
                f"SELECT count(*) FROM public.activity_logs "
                f"WHERE username = '{stu1}' AND ip = '127.0.0.1' AND action = 'LOGIN';",
            )
            assert int(logs_ok) >= 2

            # 2. Disconnect mid-login > 256 times must not leak sessions (P1 #2).
            for i in range(280):
                with connect(port) as drop:
                    drop.sendall(packet(opcode=REQ_LOGIN, seq=i + 10, payload=pack_fields(stu1, "Student123!")))
            sock_stu2, fields2 = login(port, stu1, "Student123!", seq=300)
            assert fields2[0] == "0"
            sock_stu2.close()

            # 3. Last active ADMIN protected from lockout after >= 5 wrong passwords (P1 #3).
            active_admins = int(psql_query(
                db_url, "SELECT count(*) FROM public.users WHERE role = 'ADMIN' AND status = 'ACTIVE';"
            ))
            if active_admins == 1:
                for i in range(6):
                    ws, wf = login(port, adm1, "WrongAdmin123!", seq=400 + i)
                    assert wf == ["1", "INVALID_CREDENTIALS"]
                    ws.close()
                st = psql_query(db_url, f"SELECT status FROM public.users WHERE username = '{adm1}';")
                assert st == "ACTIVE"

            # Verify admin session & user management + locking second admin on 5 wrong passwords.
            sock_adm, adm_f = login(port, adm1, adm_pwd, seq=500)
            assert adm_f[0] == "0"
            adm_tok = adm_f[1]

            sock_adm.sendall(packet(opcode=REQ_ADM_CREATE_USER, seq=501,
                                    payload=pack_fields(adm_tok, adm2, "TempAdmin123!", "Second Admin", "ADMIN")))
            op, _, p = receive(sock_adm)
            assert op == RES_ADM_CREATE_USER and unpack_fields(p)[0] == "0"

            # Lock adm2 via 5 wrong passwords when >= 2 active admins exist.
            for i in range(5):
                ws, wf = login(port, adm2, "WrongPass999!", seq=510 + i)
                ws.close()
                if i < 4:
                    assert wf == ["1", "INVALID_CREDENTIALS"]
                else:
                    assert wf == ["2", "ACCOUNT_LOCKED"]
            assert psql_query(db_url, f"SELECT status FROM public.users WHERE username = '{adm2}';") == "LOCKED"

            # 4. Concurrent login vs admin role-change, password-reset, and lock (P2).
            sock_adm.sendall(packet(opcode=REQ_ADM_CREATE_USER, seq=600,
                                    payload=pack_fields(adm_tok, race_u, "RacePass123!", "Race User", "TEACHER")))
            assert receive(sock_adm)[0] == RES_ADM_CREATE_USER
            psql_query(db_url, f"UPDATE public.users SET must_change_pwd = false WHERE username = '{race_u}';")

            def login_spam(pwd="RacePass123!", attempts=25):
                for k in range(attempts):
                    try:
                        rs, _ = login(port, race_u, pwd, seq=700 + k)
                        rs.close()
                    except OSError:
                        pass

            # Concurrent login vs SET_ROLE (TEACHER -> STUDENT)
            with ThreadPoolExecutor(max_workers=2) as pool:
                fut = pool.submit(login_spam)
                sock_adm.sendall(packet(opcode=REQ_ADM_UPDATE_USER, seq=601,
                                        payload=pack_fields(adm_tok, race_u, "SET_ROLE", "STUDENT")))
                op, _, p = receive(sock_adm)
                assert op == RES_ADM_UPDATE_USER and unpack_fields(p)[0] == "0"
                fut.result()
            post_role, post_rf = login(port, race_u, "RacePass123!", seq=602)
            assert post_rf[0] == "0" and post_rf[2] == "2"  # ROLE_STUDENT == 2
            post_role.close()

            # Concurrent login vs ADM_RESET_PWD
            with ThreadPoolExecutor(max_workers=2) as pool:
                # More attempts with the old password would lock the account after reset.
                fut = pool.submit(login_spam, attempts=1)
                sock_adm.sendall(packet(opcode=REQ_ADM_RESET_PWD, seq=603,
                                        payload=pack_fields(adm_tok, race_u, "NewRacePass123!")))
                op, _, p = receive(sock_adm)
                assert op == RES_ADM_RESET_PWD and unpack_fields(p)[0] == "0"
                fut.result()
            old_pw_sock, old_pw_f = login(port, race_u, "RacePass123!", seq=604)
            assert old_pw_f == ["1", "INVALID_CREDENTIALS"]
            old_pw_sock.close()
            new_pw_sock, new_pw_f = login(port, race_u, "NewRacePass123!", seq=605)
            assert new_pw_f[0] == "0" and new_pw_f[3] == "1"  # must_change_pwd == 1
            new_pw_sock.close()

            # Concurrent login vs SET_STATUS LOCKED
            with ThreadPoolExecutor(max_workers=2) as pool:
                fut = pool.submit(login_spam, "NewRacePass123!")
                sock_adm.sendall(packet(opcode=REQ_ADM_UPDATE_USER, seq=606,
                                        payload=pack_fields(adm_tok, race_u, "SET_STATUS", "LOCKED")))
                op, _, p = receive(sock_adm)
                assert op == RES_ADM_UPDATE_USER and unpack_fields(p)[0] == "0"
                fut.result()

            post_lock, post_f = login(port, race_u, "NewRacePass123!", seq=607)
            assert post_f == ["2", "ACCOUNT_LOCKED"]
            post_lock.close()

            # 5. Features 4, 5, 6: RBAC, Practice Mode (PRACTICE-only APPROVED), Frozen Reconnect & History.
            # Ensure ADMIN cannot run REQ_PRACTICE.
            sock_adm.sendall(packet(opcode=REQ_PRACTICE, seq=800, payload=pack_fields(adm_tok, "LIST_SUBJECTS")))
            op, _, p = receive(sock_adm)
            assert op == RES_ERROR and p == b"PERMISSION_DENIED"
            sock_adm.close()

            # Seed one PRACTICE APPROVED, one EXAM APPROVED, and one PRACTICE DRAFT question.
            subj = f"SUBJ_{prefix}"
            psql_query(
                db_url,
                f"INSERT INTO public.subjects(code, name) VALUES ('{subj}', 'Test Subject');"
                f"INSERT INTO public.questions(subject_code, topic, difficulty, usage_type, content, "
                f"opt_a, opt_b, opt_c, opt_d, correct_opt, explanation, status, created_by, approved_by, approved_at) "
                f"SELECT '{subj}', 'T', 1, 'PRACTICE', 'P_OK', 'A1','B1','C1','D1','A','Expl_P','APPROVED', id, "
                f"(SELECT id FROM public.users WHERE username='{adm1}'), now() FROM public.users WHERE username='{adm1}';"
                f"INSERT INTO public.questions(subject_code, topic, difficulty, usage_type, content, "
                f"opt_a, opt_b, opt_c, opt_d, correct_opt, explanation, status, created_by, approved_by, approved_at) "
                f"SELECT '{subj}', 'T', 1, 'EXAM', 'E_NO', 'A1','B1','C1','D1','B','Expl_E','APPROVED', id, "
                f"(SELECT id FROM public.users WHERE username='{adm1}'), now() FROM public.users WHERE username='{adm1}';"
                f"INSERT INTO public.questions(subject_code, topic, difficulty, usage_type, content, "
                f"opt_a, opt_b, opt_c, opt_d, correct_opt, explanation, status, created_by) "
                f"SELECT '{subj}', 'T', 1, 'PRACTICE', 'D_NO', 'A1','B1','C1','D1','C','Expl_D','DRAFT', id "
                f"FROM public.users WHERE username='{adm1}';",
            )

            psock, pf = login(port, stu1, "Student123!", seq=810)
            ptok = pf[1]
            # INVALID_STATE if submitting before starting practice.
            psock.sendall(packet(opcode=REQ_SUBMIT_EXAM, seq=811, payload=pack_fields(ptok, "0", "")))
            op, _, p = receive(psock)
            assert op == RES_ERROR and p == b"INVALID_STATE"

            psock.sendall(packet(opcode=REQ_PRACTICE, seq=812, payload=pack_fields(ptok, subj, "0", "10", "15")))
            op, _, p = receive(psock)
            pf_data = unpack_fields(p)
            assert op == RES_PRACTICE and pf_data[0] == "0" and pf_data[2] == "1"
            assert pf_data[4] == "P_OK"  # Only the APPROVED PRACTICE question returned!

            psock.sendall(packet(opcode=REQ_UPDATE_ANS, seq=813, payload=pack_fields(ptok, "0", "1", "A")))
            assert receive(psock)[0] == RES_UPDATE_ANS

            # Disconnect and reconnect via REQ_RECONNECT -> clock resumes & answers preserved.
            psock.close()
            rsock = connect(port)
            rsock.sendall(packet(opcode=REQ_RECONNECT, seq=814, payload=pack_fields(ptok, "0")))
            op, _, p = receive(rsock)
            rf_data = unpack_fields(p)
            assert op == RES_RECONNECT and rf_data[0] == "0" and int(rf_data[1]) > 0 and rf_data[3] == "A"

            rsock.sendall(packet(opcode=REQ_SUBMIT_EXAM, seq=815, payload=pack_fields(ptok, "0", "A")))
            op, _, p = receive(rsock)
            sf_data = unpack_fields(p)
            assert op == RES_SUBMIT_EXAM and sf_data[0] == "0" and sf_data[2] == "1" and sf_data[7] == "Expl_P"

            rsock.sendall(packet(opcode=REQ_VIEW_HISTORY, seq=816, payload=pack_fields(ptok)))
            op, _, p = receive(rsock)
            hf_data = unpack_fields(p)
            assert op == RES_VIEW_HISTORY and hf_data[0] == "0" and int(hf_data[1]) >= 1
            rsock.close()

        print("Auth/Admin/Practice/Reconnect PostgreSQL regression tests passed.")
    finally:
        psql_query(
            db_url,
            f"DELETE FROM public.exam_results WHERE user_id IN (SELECT id FROM public.users WHERE username LIKE '{prefix}%');"
            f"DELETE FROM public.questions WHERE subject_code = 'SUBJ_{prefix}';"
            f"DELETE FROM public.subjects WHERE code = 'SUBJ_{prefix}';"
            f"DELETE FROM public.activity_logs WHERE username LIKE '{prefix}%' OR detail LIKE '%{prefix}%';"
            f"DELETE FROM public.users WHERE username LIKE '{prefix}%';",
        )


if __name__ == "__main__":
    main()
