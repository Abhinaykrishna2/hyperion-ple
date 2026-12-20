#ifndef HYPERION_H
#define HYPERION_H

#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>

typedef cJSON Json;
typedef struct {
    char *s;
    size_t len, cap;
} Buffer;
typedef struct {
    const char *url, *model, *key;
    int output_tokens;
    const atomic_bool *cancel;
    double deadline;
} Provider;
typedef struct {
    Json *json;
    char *raw;
    int input, output;
    bool transport_ok;
} Reply;

void fail(const char *msg);
void *alloc(size_t n);
void append(Buffer *b, const char *s);
void addf(Buffer *b, const char *fmt, ...);
char *take(Buffer *b);
char *slurp(const char *path);
Json *read_json(const char *path);
Json *parse_document(const char *text, const char **end);
Json *decode_action(const char *text);
const char *action_text(const Json *choice, bool native);
const char *field(const Json *j, const char *name);
const char *string(const Json *j);
void put(Json *obj, const char *k, Json *value);
void line_json(FILE *f, const Json *j);
double now_sec(void);
Reply complete(const Provider *p, const char *system, const char *data);
void release_reply(Reply *r);
#endif
