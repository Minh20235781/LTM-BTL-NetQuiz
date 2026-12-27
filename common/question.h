#ifndef NETQUIZ_QUESTION_H
#define NETQUIZ_QUESTION_H
#include <string.h>

enum {
    Q_SUBJECT, Q_TOPIC, Q_LEVEL, Q_USAGE, Q_TEXT, Q_A, Q_B, Q_C, Q_D, Q_KEY, Q_EXPLANATION,
    Q_FIELDS, Q_ID = Q_FIELDS, Q_STATUS, Q_NOTE, Q_AUTHOR, Q_SUBJECT_NAME, Q_ROW,
    Q_BATCH = 50, Q_PAGE = 8
};

static inline int question_valid(const char *const *fields) {
    static const size_t limits[] = {128, 400, 1, 8, 2400, 960, 960, 960, 960, 1, 1600};
    for (int i = 0; i < Q_FIELDS; ++i) {
        if (strlen(fields[i]) > limits[i] || !fields[i][strspn(fields[i], " \t\r\n")])
            return 0;
    }
    if (!strchr("123", *fields[Q_LEVEL]) || !strchr("ABCD", *fields[Q_KEY]) ||
        (strcmp(fields[Q_USAGE], "EXAM") && strcmp(fields[Q_USAGE], "PRACTICE"))) return 0;
    for (int i = Q_A; i <= Q_D; ++i)
        for (int j = Q_A; j < i; ++j)
            if (!strcmp(fields[i], fields[j])) return 0;
    return 1;
}
#endif
