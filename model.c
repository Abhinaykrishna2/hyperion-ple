#include "hyperion.h"
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    Buffer b;
    size_t limit;
} Sink;
static size_t receive(char *p, size_t size, size_t count, void *user) {
    Sink *sink = user;
    size_t n = size * count;
    if (sink->b.len + n > sink->limit)
        return 0;
    char *part = alloc(n + 1);
    memcpy(part, p, n);
    append(&sink->b, part);
    free(part);
    return n;
}
static void message(Json *msgs, const char *role, const char *content) {
    Json *m = cJSON_CreateObject();
    cJSON_AddStringToObject(m, "role", role);
    cJSON_AddStringToObject(m, "content", content);
    cJSON_AddItemToArray(msgs, m);
}
static int expired(void *arg, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)a; (void)b; (void)c; (void)d;
    const Provider *p = arg;
    return (p->cancel && atomic_load(p->cancel)) || (p->deadline && now_sec() >= p->deadline);
}
Reply complete(const Provider *p, const char *system, const char *data) {
    Reply r = {0};
    if (strlen(system) + strlen(data) > 100000)
        fail("prompt exceeded its per-call input byte cap");
    Json *req = cJSON_CreateObject(), *msgs = cJSON_CreateArray();
    put(req, "messages", msgs);
    message(msgs, "system", system);
    message(msgs, "user", data);
    cJSON_AddStringToObject(req, "model", p->model);
    cJSON_AddNumberToObject(req, "temperature", 0);
    cJSON_AddNumberToObject(req, "max_tokens", p->output_tokens);
    cJSON_AddStringToObject(cJSON_AddObjectToObject(req, "response_format"), "type", "json_object");
    char *payload = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    CURL *c = curl_easy_init();
    if (!c)
        fail("curl initialization failed");
    struct curl_slist *headers = curl_slist_append(NULL, "Content-Type: application/json");
    if (p->key && *p->key) {
        Buffer auth = {0};
        addf(&auth, "Authorization: Bearer %s", p->key);
        headers = curl_slist_append(headers, auth.s);
        free(auth.s);
    }
    Sink sink = {.limit = 2 * 1024 * 1024};
    curl_easy_setopt(c, CURLOPT_URL, p->url);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, payload);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, p->deadline ? 600L : 75L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    if (p->cancel || p->deadline) {
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, expired);
        curl_easy_setopt(c, CURLOPT_XFERINFODATA, p);
    }
    long status = 0;
    CURLcode rc = CURLE_OK;
    for (int i = 0; i < 3; i++) {
        rc = curl_easy_perform(c);
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
        bool retry = status == 429 || status == 500 || status == 502 || status == 503 || status == 504;
        if (rc != CURLE_OK || !retry || i == 2)
            break;
        free(sink.b.s);
        sink.b = (Buffer){0};
        struct timespec wait = {.tv_sec = (i + 1) * 4};
        nanosleep(&wait, NULL);
    }
    if (rc != CURLE_OK || status != 200) {
        fprintf(stderr, "completion failed: HTTP %ld, %s\n", status, curl_easy_strerror(rc));
    } else {
        Json *out = parse_document(sink.b.s ? sink.b.s : "", NULL);
        Json *choice = cJSON_GetArrayItem(cJSON_GetObjectItem(out, "choices"), 0);
        Json *msg = cJSON_GetObjectItem(choice, "message");
        Json *usage = cJSON_GetObjectItem(out, "usage");
        const char *raw = field(msg, "content");
        r.raw = strdup(raw);
        Json *in = cJSON_GetObjectItem(usage, "prompt_tokens"),
             *gen = cJSON_GetObjectItem(usage, "completion_tokens");
        r.input = cJSON_IsNumber(in) ? in->valueint : -1;
        r.output = cJSON_IsNumber(gen) ? gen->valueint : -1;
        r.transport_ok = cJSON_IsObject(msg) && *field(out, "model") && r.input >= 0 && r.output >= 0;
        r.json = decode_action(raw);
        cJSON_Delete(out);
    }
    free(sink.b.s);
    free(payload);
    curl_slist_free_all(headers);
    curl_easy_cleanup(c);
    return r;
}
void release_reply(Reply *r) {
    free(r->raw);
    cJSON_Delete(r->json);
}
