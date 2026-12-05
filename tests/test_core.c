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

static int packet_count;
static int count_packet(void *ctx, const PacketHeader *header, const uint8_t *payload) {
    (void)ctx;
    assert(header->opcode == REQ_PING);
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
    assert(packet_count == 3 && parser->used == 0);
    joined[sizeof(expected) - 1] ^= 1;
    assert(parser_feed(parser, joined, sizeof(expected), count_packet, NULL) == -1);
    free(parser);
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
    unsigned short port;
    assert(!protocol_parse_port("8888", &port) && port == 8888);
    assert(protocol_parse_port("65536", &port) && protocol_parse_port("0", &port));
    puts("Core tests passed: wire vectors, parser, SHA-256, RBAC, account guards, scoring.");
    return 0;
}
