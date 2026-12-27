#include "protocol.h"
#include "protocol_parser.h"
#include "sha256.h"
#include "auth_session.h"
#include "admin_manager.h"
#include "exam_manager.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int packet_count;
static int zero_count;
static int count_packet(void *ctx, const PacketHeader *header, const uint8_t *payload) {
    (void)ctx;
    assert(header->opcode == REQ_PING);
    if (header->payload_len == 0) {
        ++zero_count;
        return 0;
    }
    assert(header->payload_len == 3 && !memcmp(payload, "abc", 3));
    ++packet_count; return 0;
}
int main(void) {
    uint8_t frame[128]; PacketHeader h;
    assert(protocol_checksum("\x00\x01\xf2\x03\xf4\xf5\xf6\xf7", 8) == 0x220d);
    assert(protocol_checksum("abc", 3) == 0x3b9d);
    assert(protocol_checksum(NULL, 0) == 0xffff);
    assert(protocol_encode(frame, sizeof(frame), REQ_PING, 0x01020304, "abc", 3) == 19);
    const uint8_t expected[] = {0x54,0x45,1,0x60,1,2,3,4,0,0,0,3,0x3b,0x9d,0,0,'a','b','c'};
    assert(!memcmp(frame, expected, sizeof(expected)));
    assert(protocol_decode_header(frame, &h) == 0 && h.seq_id == 0x01020304 && h.payload_len == 3);
    assert(protocol_encode(frame, 16, REQ_PING, 0, "abc", 3) == -1);
    frame[2] = 2; assert(protocol_decode_header(frame, &h) == -1); frame[2] = 1;
    frame[14] = 1; assert(protocol_decode_header(frame, &h) == -1); frame[14] = 0;
    ProtocolParser *parser = calloc(1, sizeof(*parser)); assert(parser);
    for (size_t i = 0; i < sizeof(expected); ++i)
        assert(parser_feed(parser, expected + i, 1, count_packet, NULL) == 0);
    assert(packet_count == 1 && parser->used == 0);
    uint8_t joined[sizeof(expected) * 2];
    memcpy(joined, expected, sizeof(expected)); memcpy(joined + sizeof(expected), expected, sizeof(expected));
    assert(parser_feed(parser, joined, sizeof(joined), count_packet, NULL) == 0);
    assert(packet_count == 3 && parser->used == 0 && parser->state == PARSER_STATE_HEADER);
    uint8_t empty_and_abc[PROTOCOL_HEADER_SIZE + sizeof(expected)];
    assert(protocol_encode(empty_and_abc, PROTOCOL_HEADER_SIZE, REQ_PING, 9, NULL, 0) == PROTOCOL_HEADER_SIZE);
    memcpy(empty_and_abc + PROTOCOL_HEADER_SIZE, expected, sizeof(expected));
    assert(parser_feed(parser, empty_and_abc, sizeof(empty_and_abc), count_packet, NULL) == 0);
    assert(zero_count == 1 && packet_count == 4 && parser->used == 0 && parser->state == PARSER_STATE_HEADER);
    assert(parser_feed(parser, expected, 10, count_packet, NULL) == 0 && parser->used == 10);
    parser_reset(parser);
    assert(parser->used == 0 && parser->state == PARSER_STATE_HEADER);
    joined[sizeof(expected) - 1] ^= 1;
    assert(parser_feed(parser, joined, sizeof(expected), count_packet, NULL) == -1);
    free(parser);
    int sp[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sp) == 0);
    assert(protocol_send_frame(sp[0], REQ_PING, 42, "abc", 3) == 0);
    assert(protocol_send_frame(sp[0], REQ_PING, 43, NULL, 0) == 0);
    char rx_buf[16];
    PacketHeader rx_hdr;
    assert(protocol_recv_frame(sp[1], &rx_hdr, rx_buf, sizeof(rx_buf)) == 1);
    assert(rx_hdr.opcode == REQ_PING && rx_hdr.seq_id == 42 && rx_hdr.payload_len == 3);
    assert(!memcmp(rx_buf, "abc", 3));
    assert(protocol_recv_frame(sp[1], &rx_hdr, rx_buf, sizeof(rx_buf)) == 1);
    assert(rx_hdr.opcode == REQ_PING && rx_hdr.seq_id == 43 && rx_hdr.payload_len == 0);
    close(sp[0]);
    assert(protocol_recv_frame(sp[1], &rx_hdr, rx_buf, sizeof(rx_buf)) == 0);
    close(sp[1]);
    char hash[65], salt[17], token[33];
    assert(sha256_hex("abc", 3, hash) == 0);
    assert(!strcmp(hash, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    assert(password_hash("pass", "salt", hash) == 0);
    char expected_hash[65]; assert(sha256_hex("passsalt", 8, expected_hash) == 0);
    assert(secure_equal(hash, expected_hash)); assert(!secure_equal(hash, "wrong"));
    assert(random_hex(8, salt, sizeof(salt)) == 0 && strlen(salt) == 16);
    assert(random_hex(16, token, sizeof(token)) == 0 && strlen(token) == 32);
    assert(auth_can_execute(REQ_CREATE_ROOM, ROLE_TEACHER));
    assert(!auth_can_execute(REQ_CREATE_ROOM, ROLE_ADMIN));
    assert(!auth_can_execute(REQ_CREATE_ROOM, ROLE_STUDENT));
    assert(auth_can_execute(REQ_ASSIGN_STUDENTS, ROLE_TEACHER));
    assert(!auth_can_execute(REQ_ASSIGN_STUDENTS, ROLE_ADMIN));
    assert(!auth_can_execute(REQ_ASSIGN_STUDENTS, ROLE_STUDENT));
    assert(auth_can_execute(REQ_LIST_STUDENTS, ROLE_TEACHER));
    assert(!auth_can_execute(REQ_LIST_STUDENTS, ROLE_STUDENT));
    assert(auth_can_execute(REQ_SUBMIT_REVIEW, ROLE_TEACHER));
    assert(!auth_can_execute(REQ_SUBMIT_REVIEW, ROLE_ADMIN));
    assert(auth_can_execute(REQ_LIST_QUESTIONS, ROLE_TEACHER));
    assert(auth_can_execute(REQ_LIST_QUESTIONS, ROLE_ADMIN));
    assert(!auth_can_execute(REQ_LIST_QUESTIONS, ROLE_STUDENT));
    assert(auth_can_execute(REQ_REVIEW_QUES, ROLE_ADMIN));
    assert(!auth_can_execute(REQ_REVIEW_QUES, ROLE_TEACHER));
    assert(!auth_can_execute(REQ_REVIEW_QUES, ROLE_STUDENT));
    assert(auth_can_execute(REQ_ADM_LIST_USERS, ROLE_ADMIN));
    assert(!auth_can_execute(REQ_ADM_LIST_USERS, ROLE_TEACHER));
    assert(auth_can_execute(REQ_REVIEW_QUES, ROLE_ADMIN));
    assert(!auth_can_execute(REQ_REVIEW_QUES, ROLE_TEACHER));
    assert(!auth_can_execute(REQ_REVIEW_QUES, ROLE_STUDENT));
    assert(auth_can_execute(REQ_SUBMIT_REVIEW, ROLE_TEACHER));
    assert(!auth_can_execute(REQ_SUBMIT_REVIEW, ROLE_ADMIN));
    assert(auth_can_execute(REQ_LIST_QUESTIONS, ROLE_TEACHER));
    assert(auth_can_execute(REQ_LIST_QUESTIONS, ROLE_ADMIN));
    assert(!auth_can_execute(REQ_LIST_QUESTIONS, ROLE_STUDENT));
    assert(auth_can_execute(REQ_ASSIGN_STUDENTS, ROLE_TEACHER));
    assert(auth_can_execute(REQ_LIST_STUDENTS, ROLE_TEACHER));
    assert(!auth_can_execute(REQ_ASSIGN_STUDENTS, ROLE_ADMIN));
    assert(!auth_can_execute(REQ_LIST_STUDENTS, ROLE_STUDENT));
    assert(auth_can_execute(REQ_PRACTICE, ROLE_TEACHER));
    assert(auth_can_execute(REQ_PRACTICE, ROLE_STUDENT));
    assert(!auth_can_execute(REQ_PRACTICE, ROLE_ADMIN));
    assert(!auth_can_execute(0x99, ROLE_ADMIN));
    assert(auth_username_valid("user_01") && !auth_username_valid("ab") && !auth_username_valid("user|name"));
    assert(!admin_may_change_account(1, ROLE_ADMIN, ROLE_STUDENT, 0, 2));
    assert(!admin_may_change_account(0, ROLE_ADMIN, ROLE_ADMIN, 1, 1));
    assert(admin_may_change_account(0, ROLE_ADMIN, ROLE_TEACHER, 0, 2));
    assert(exam_config_valid(20, 30, 10, 7, 3));
    assert(!exam_config_valid(20, 30, -1, 18, 3));
    assert(exam_score(15, 20) == 7.5 && exam_score(1, 0) == -1.0);
    assert(room_visible_to(ROLE_ADMIN, 0, 0));
    assert(room_visible_to(ROLE_TEACHER, 1, 0));
    assert(!room_visible_to(ROLE_TEACHER, 0, 1));
    assert(room_visible_to(ROLE_STUDENT, 0, 1));
    assert(!room_visible_to(ROLE_STUDENT, 1, 0));
    assert(!room_visible_to(ROLE_NONE, 1, 1));
    assert(room_may_join(ROLE_STUDENT, ROOM_WAITING, 1, 0));
    assert(!room_may_join(ROLE_STUDENT, ROOM_WAITING, 0, 1));
    assert(room_may_join(ROLE_STUDENT, ROOM_RUNNING, 1, 1));
    assert(!room_may_join(ROLE_STUDENT, ROOM_RUNNING, 1, 0));
    assert(!room_may_join(ROLE_STUDENT, ROOM_RUNNING, 0, 1));
    assert(!room_may_join(ROLE_STUDENT, ROOM_FINISHED, 1, 1));
    assert(auth_can_execute(REQ_EXAM_READY, ROLE_STUDENT));
    assert(!auth_can_execute(REQ_EXAM_READY, ROLE_TEACHER));
    assert(room_may_assign(ROLE_TEACHER, ROOM_WAITING, 1));
    assert(!room_may_assign(ROLE_TEACHER, ROOM_RUNNING, 1));
    assert(!room_may_assign(ROLE_TEACHER, ROOM_WAITING, 0));
    assert(question_visible_to(ROLE_ADMIN, 0, 0));
    assert(question_visible_to(ROLE_TEACHER, 1, 0));
    assert(question_visible_to(ROLE_TEACHER, 0, 1));
    assert(!question_visible_to(ROLE_TEACHER, 0, 0));
    assert(!question_visible_to(ROLE_STUDENT, 0, 1));
    assert(question_eligible(QUESTION_EXAM, QUESTION_EXAM, 1));
    assert(!question_eligible(QUESTION_EXAM, QUESTION_PRACTICE, 1));
    assert(!question_eligible(QUESTION_PRACTICE, QUESTION_EXAM, 1));
    assert(!question_eligible(QUESTION_PRACTICE, QUESTION_PRACTICE, 0));
    UserSession session = {.exam_status = EXAM_ACTIVE, .socket_fd = 5, .exam_end_at = 1000};
    assert(session_freeze(&session, 100) == 0);
    assert(session.paused && session.remaining_sec == 900 && session.disconnect_count == 1);
    assert(session.socket_fd == -1 && session.dirty);
    assert(session_freeze(&session, 130) == 0 && session.disconnect_count == 1);
    assert(session_remaining(&session, 130) == 900); /* 30 seconds offline not deducted. */
    assert(session_resume(&session, 6, 130) == 900 && session.exam_end_at == 1030);
    assert(!session.paused && session.socket_fd == 6);
    assert(session_resume(&session, 7, 131) == -1); /* Reject takeover of live session. */
    assert(session_freeze(&session, 140) == 0 && session.remaining_sec == 890);
    assert(session_resume(&session, 7, 150) == 890);
    assert(session_freeze(&session, 160) == 0 && session.disconnect_count == 3);
    assert(session_resume(&session, 8, 170) == 880);
    assert(session_freeze(&session, 180) == 1 && session.disconnect_count == 4);
    assert(session_resume(&session, 9, 181) == -1);
    UserSession expired = {.exam_status = EXAM_ACTIVE, .exam_end_at = 1000};
    assert(session_freeze(&expired, 100) == 0);
    assert(!session_autosubmit_due(&expired, 399));
    assert(session_autosubmit_due(&expired, 400));
    assert(session_resume(&expired, 5, 400) == -1);
    UserSession timeout = {.exam_status = EXAM_ACTIVE, .exam_end_at = 100};
    assert(session_autosubmit_due(&timeout, 100));
    assert(session_freeze(&timeout, 101) == 1 && timeout.remaining_sec == 0);
    timeout.exam_status = EXAM_SUBMITTED;
    assert(!session_autosubmit_due(&timeout, 500) && session_freeze(&timeout, 500) == -1);
    unsigned short port;
    assert(!protocol_parse_port("8888", &port) && port == 8888);
    assert(protocol_parse_port("65536", &port) && protocol_parse_port("0", &port));

    /* Test pack/unpack fields with escaping and edge cases. */
    const char *raw_fields[] = {"user|01", "a\\b\nc\rd", ""};
    char packed[256];
    size_t packed_len = 0;
    assert(protocol_pack_fields(packed, sizeof(packed), raw_fields, 3, &packed_len) == 0);
    char scratch[256];
    const char *unpacked[4];
    size_t out_n = 0;
    assert(protocol_unpack_fields((const uint8_t *)packed, packed_len, scratch, sizeof(scratch), unpacked, 4, &out_n) == 0);
    assert(out_n == 3 && !strcmp(unpacked[0], "user|01") && !strcmp(unpacked[1], "a\\b\nc\rd") && !strcmp(unpacked[2], ""));
    assert(protocol_unpack_fields((const uint8_t *)"abc\\", 4, scratch, sizeof(scratch), unpacked, 4, &out_n) == -1);

    /* Test password/fullname validation, role helpers and SessionRegistry. */
    assert(auth_password_valid("12345678") && !auth_password_valid("1234567"));
    assert(auth_password_valid("đăngnhập") && !auth_password_valid("đăngnhề"));
    assert(!auth_password_valid("12345678\xc0\x80"));
    char trimmed[101];
    assert(auth_fullname_valid("  Nguyen Van A \n", trimmed, sizeof(trimmed)) && !strcmp(trimmed, "Nguyen Van A"));
    assert(!auth_fullname_valid("   \t\n ", trimmed, sizeof(trimmed)));
    assert(auth_can_execute(REQ_CHANGE_PWD, ROLE_STUDENT) && !auth_can_execute(REQ_CHANGE_PWD, ROLE_NONE));
    assert(admin_role_from_str("ADMIN") == ROLE_ADMIN && admin_role_from_str("TEACHER") == ROLE_TEACHER &&
           admin_role_from_str("STUDENT") == ROLE_STUDENT && admin_role_from_str("OTHER") == ROLE_NONE);
    assert(!strcmp(admin_role_to_str(ROLE_TEACHER), "TEACHER"));
    assert(admin_may_change_account(0, ROLE_STUDENT, ROLE_STUDENT, 1, 1));
    assert(admin_may_change_account(0, ROLE_TEACHER, ROLE_ADMIN, 0, 1));
    /* Regression P1: Lockout policy must protect the last active ADMIN, but still lock others at 5 failures. */
    assert(!auth_should_lock_on_failure(ROLE_STUDENT, 4, 1));
    assert(auth_should_lock_on_failure(ROLE_STUDENT, 5, 1));
    assert(auth_should_lock_on_failure(ROLE_TEACHER, 5, 1));
    assert(!auth_should_lock_on_failure(ROLE_ADMIN, 5, 1));
    assert(!auth_should_lock_on_failure(ROLE_ADMIN, 10, 1));
    assert(!auth_should_lock_on_failure(ROLE_ADMIN, 4, 2));
    assert(auth_should_lock_on_failure(ROLE_ADMIN, 5, 2));

    SessionRegistry reg;
    session_registry_init(&reg);
    char tok1[33], tok2[33];
    UserSession *s1 = session_registry_create(&reg, "uid-1", "student01", "Student One",
                                              ROLE_STUDENT, 0, 10, 1, 100, tok1);
    UserSession *s2 = session_registry_create(&reg, "uid-1", "student01", "Student One",
                                              ROLE_STUDENT, 0, 11, 2, 100, tok2);
    assert(s1 && s2 && strlen(tok1) == 32 && strcmp(tok1, tok2) != 0);
    assert(session_registry_find_by_fd(&reg, 10, 1) == s1);
    assert(session_registry_find_by_token(&reg, tok2) == s2);
    assert(session_registry_is_user_online(&reg, "uid-1") == 1);
    int rev_fds[4];
    uint64_t rev_gens[4];
    assert(session_registry_revoke_user(&reg, "uid-1", rev_fds, rev_gens, 4) == 2);
    assert(!session_registry_is_user_online(&reg, "uid-1"));
    assert(!session_registry_find_by_token(&reg, tok1));

    /* Tests for Chức năng 4, 5, 6: auth_check_request 2-layer RBAC, restore, update_answer & grading. */
    const char *err = NULL;
    assert(auth_check_request(REQ_LOGIN, NULL, NULL, &err) == 0);
    assert(auth_check_request(REQ_PRACTICE, NULL, NULL, &err) == -1 && !strcmp(err, "PERMISSION_DENIED"));

    char stu_tok[33];
    UserSession *stu = session_registry_create(&reg, "uid-stu", "stu01", "Student", ROLE_STUDENT, 1, 20, 1, 100, stu_tok);
    assert(stu);
    assert(auth_check_request(REQ_LOGIN, stu, stu_tok, &err) == -1 && !strcmp(err, "INVALID_STATE"));
    assert(auth_check_request(REQ_PRACTICE, stu, "wrongtoken0000000000000000000000", &err) == -1 && !strcmp(err, "PERMISSION_DENIED"));
    assert(auth_check_request(REQ_PRACTICE, stu, stu_tok, &err) == -1 && !strcmp(err, "MUST_CHANGE_PWD"));
    assert(auth_check_request(REQ_CHANGE_PWD, stu, stu_tok, &err) == 0);
    stu->must_change_pwd = 0;
    assert(auth_check_request(REQ_UPDATE_ANS, stu, stu_tok, &err) == -1 && !strcmp(err, "INVALID_STATE"));
    assert(auth_check_request(REQ_PRACTICE, stu, stu_tok, &err) == 0);

    char tch_tok[33];
    UserSession *tch = session_registry_create(&reg, "uid-tch", "tch01", "Teacher", ROLE_TEACHER, 0, 21, 1, 100, tch_tok);
    assert(tch);
    tch->exam_status = EXAM_ACTIVE;
    tch->room_id = 0;
    assert(auth_check_request(REQ_UPDATE_ANS, tch, tch_tok, &err) == 0);
    assert(auth_check_request(REQ_SUBMIT_EXAM, tch, tch_tok, &err) == 0);
    tch->room_id = 5;
    assert(auth_check_request(REQ_SUBMIT_EXAM, tch, tch_tok, &err) == -1 && !strcmp(err, "PERMISSION_DENIED"));

    int qids[3] = {10, 20, 30};
    char corr[3] = {'A', 'B', 'C'};
    char rtok[33];
    assert(random_hex(16, rtok, sizeof(rtok)) == 0);
    UserSession *rest = session_registry_restore(&reg, rtok, "uid-r", "stu_r", "Restore", ROLE_STUDENT,
                                                 0, 450, 1, qids, NULL, corr, 3, 200);
    assert(rest && rest->paused && rest->remaining_sec == 450);
    assert(session_update_answer(rest, 1, 'A') == -1); /* Cannot update while paused */
    assert(session_resume(rest, 30, 220) == 450);
    assert(session_update_answer(rest, 1, 'A') == 0 && session_update_answer(rest, 2, 'C') == 0);
    assert(session_update_answer(rest, 3, 'C') == 0 && session_update_answer(rest, 4, 'A') == -1);
    int ccount = 0;
    assert(session_grade_answers(rest, &ccount) == 2 && ccount == 2);

    puts("Core tests passed: protocol/SHA-256, ADMIN review/RBAC, assigned rooms, question usage, paused timer/TTL/disconnect limits, scoring.");
    return 0;
}
