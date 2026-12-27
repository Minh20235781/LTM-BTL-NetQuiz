#ifndef NETQUIZ_EXAM_NETWORK_H
#define NETQUIZ_EXAM_NETWORK_H
#include "client_network.h"
#include <glib.h>

typedef struct {
    int difficulty;
    const char *prompt;
    const char *options[4];
    unsigned correct;
    const char *explanation;
} ExamQuestion;

typedef struct {
    unsigned count, seconds;
    ExamQuestion questions[100];
    int answers[100];
    char text[MAX_PAYLOAD_SIZE + 1];
} ClientPaper;

typedef enum {
    EXAM_LEFT, EXAM_JOINED, EXAM_PREPARING, EXAM_READY, EXAM_PAUSED, EXAM_SAVED, EXAM_COLLECTING,
    EXAM_SCORE, EXAM_CANCELLED, EXAM_FAILED
} ExamEventType;

typedef struct {
    ExamEventType type;
    ClientPaper *paper;
    char message[128];
    unsigned correct, total, elapsed;
    double score;
    gint64 ready_until;
} ExamEvent;

typedef struct ExamLink ExamLink;
ExamLink *exam_link_start(ClientSession *session, const char *room, gboolean *busy);
void exam_link_answer(ExamLink *link, unsigned index, char choice);
void exam_link_ready(ExamLink *link);
void exam_link_leave(ExamLink *link);
void exam_link_submit(ExamLink *link);
ExamEvent *exam_link_next(ExamLink *link);
void exam_event_free(ExamEvent *event);
void exam_link_stop(ExamLink *link, ClientSession *session);
#endif
