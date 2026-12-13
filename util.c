#include "hyperion.h"
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <pthread.h>
#include <time.h>

void fail(const char *msg) {
    fprintf(stderr, "hyperion: %s\n", msg);
    exit(1);
}
void *alloc(size_t n) {
    void *p = calloc(1, n ? n : 1);
    if (!p)
        fail("out of memory");
    return p;
}
static void reserve(Buffer *b, size_t extra) {
    size_t need = b->len + extra + 1;
    if (need <= b->cap)
        return;
    b->cap = need * 2;
    char *p = realloc(b->s, b->cap);
    if (!p)
        fail("out of memory");
    b->s = p;
}
void append(Buffer *b, const char *s) {
    size_t n = strlen(s);
    reserve(b, n);
    memcpy(b->s + b->len, s, n + 1);
    b->len += n;
}
void addf(Buffer *b, const char *fmt, ...) {
    if (!fmt)
        fail("missing format");
    va_list args, copy;
    va_start(args, fmt);
    va_copy(copy, args);
    int n = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (n < 0)
        fail("formatting failed");
    reserve(b, (size_t)n);
    vsnprintf(b->s + b->len, (size_t)n + 1, fmt, args);
    va_end(args);
    b->len += (size_t)n;
}
char *take(Buffer *b) {
    char *s = b->s;
    *b = (Buffer){0};
    return s ? s : strdup("");
}
char *slurp(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        exit(1);
    }
    Buffer b = {0};
    char chunk[8193];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk) - 1, f))) {
        chunk[n] = 0;
        append(&b, chunk);
    }
    if (ferror(f))
        fail("file read failed");
    fclose(f);
    return take(&b);
}
Json *read_json(const char *p) {
    char *s = slurp(p);
    Json *j = parse_document(s, NULL);
    free(s);
    if (!j)
        fail("invalid JSON file");
    return j;
}
const char *string(const Json *j) {
    return cJSON_IsString(j) ? j->valuestring : "";
}
const char *field(const Json *j, const char *k) {
    return string(cJSON_GetObjectItemCaseSensitive(j, k));
}
void put(Json *obj, const char *k, Json *v) {
    if (!v || !cJSON_AddItemToObject(obj, k, v))
        fail("JSON allocation failed");
}
void line_json(FILE *f, const Json *j) {
    char *s = cJSON_PrintUnformatted(j);
    if (!s || fprintf(f, "%s\n", s) < 0 || fflush(f))
        fail("output write failed");
    free(s);
}
double now_sec(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
/* cJSON has process-wide parser error state. Sibling replies can arrive together. */
Json *parse_document(const char *text, const char **end) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&lock);
    Json *j = cJSON_ParseWithOpts(text, end, end == NULL);
    pthread_mutex_unlock(&lock);
    return j;
}
static const char *skip_space(const char *p) {
    return p + strspn(p, " \t\r\n");
}
Json *decode_action(const char *raw) {
    const char *p = skip_space(raw), *end = NULL;
    bool fenced = !strncmp(p, "```", 3);
    if (fenced) {
        p += 3;
        if (!strncmp(p, "json", 4))
            p += 4;
        p = skip_space(p);
    }
    if (*p == '{') {
        Json *j = parse_document(p, &end);
        if (!j)
            return NULL;
        end = skip_space(end);
        if (fenced && !strncmp(end, "```", 3))
            end = skip_space(end + 3);
        else if (fenced) {
            cJSON_Delete(j);
            return NULL;
        }
        if (!*end)
            return j;
        cJSON_Delete(j);
        return NULL;
    }
    return NULL;
}
