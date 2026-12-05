#ifndef NETQUIZ_EXAM_MANAGER_H
#define NETQUIZ_EXAM_MANAGER_H
typedef enum { ROOM_WAITING, ROOM_RUNNING, ROOM_FINISHED, ROOM_CANCELLED } RoomState;
int exam_config_valid(int total, int minutes, int easy, int medium, int hard);
double exam_score(int correct, int total);
/* TODO (Minh): room registry, per-user shuffled exams, deadlines, submissions. */
#endif
