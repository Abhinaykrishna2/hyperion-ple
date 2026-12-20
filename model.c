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
static bool stopped(const Provider *p) {
    return (p->cancel && atomic_load(p->cancel)) || (p->deadline && now_sec() >= p->deadline);
}
static int expired(void *arg, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)a; (void)b; (void)c; (void)d;
    return stopped(arg);
}

/* Only dispatch the named function. Never scan commentary for commands. */
const char *action_text(const Json *choice, bool native) {
    Json *msg=cJSON_GetObjectItemCaseSensitive(choice,"message");
    if (!native)
        return field(msg,"content");
    Json *calls=cJSON_GetObjectItemCaseSensitive(msg,"tool_calls");
    if (!cJSON_IsArray(calls) || cJSON_GetArraySize(calls)!=1 ||
        strcmp(field(choice,"finish_reason"),"tool_calls"))
        return "";
    Json *call=cJSON_GetArrayItem(calls,0);
    Json *fn=cJSON_GetObjectItemCaseSensitive(call,"function");
    if (strcmp(field(call,"type"),"function") || strcmp(field(fn,"name"),"hyperion"))
        return "";
    return field(fn,"arguments");
}

Reply complete(const Provider *p, const char *system, const char *data) {
    Reply r = {0};
    bool native = !strcmp(p->model, "gpt-oss-120b");
    const char *protocol = native ?
        "Call the hyperion function exactly once. Pass the JSON action as its arguments. "
        "Even a final answer goes through hyperion with the done field.\n" : "";
    if (strlen(protocol) + strlen(system) + strlen(data) > 100000)
        fail("prompt exceeded its per-call input byte cap");
    Json *req = cJSON_CreateObject(), *msgs = cJSON_CreateArray();
    put(req, "messages", msgs);
    Buffer prompt = {0};
    addf(&prompt, "%s%s", protocol, system);
    message(msgs, "system", prompt.s);
    free(prompt.s);
    message(msgs, "user", data);
    cJSON_AddStringToObject(req, "model", p->model);
    cJSON_AddNumberToObject(req, "temperature", 0);
    cJSON_AddNumberToObject(req, "max_tokens", p->output_tokens);
    if (native) {
        cJSON_AddStringToObject(req,"reasoning_effort","medium");
        put(req,"tools",parse_document(
            "[{\"type\":\"function\",\"function\":{\"name\":\"hyperion\","
            "\"description\":\"Send exactly one JSON action from the system instructions as arguments.\","
            "\"parameters\":{\"type\":\"object\",\"properties\":{"
            "\"exec\":{\"type\":\"string\"},\"purpose\":{\"type\":\"string\"},"
            "\"server\":{\"type\":\"string\"},\"tool\":{\"type\":\"string\"},"
            "\"filter\":{\"type\":\"string\"},\"arguments\":{\"type\":\"object\"},"
            "\"children\":{\"type\":\"array\",\"items\":{\"type\":\"object\"}},"
            "\"keep\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"}},"
            "\"recall\":{\"type\":\"integer\"},\"return\":{\"type\":\"string\"},"
            "\"check\":{\"type\":\"string\"},\"done\":{\"type\":\"string\"}}}}}]",NULL));
    } else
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
    for (int i = 0; i < 3 && !stopped(p); i++) {
        rc = curl_easy_perform(c);
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
        bool retry = rc == CURLE_OK ? status == 408 || status == 429 || (status >= 500 && status < 600)
            : rc == CURLE_OPERATION_TIMEDOUT || rc == CURLE_RECV_ERROR ||
              rc == CURLE_SEND_ERROR || rc == CURLE_GOT_NOTHING || rc == CURLE_PARTIAL_FILE;
        if (!retry || i == 2 || stopped(p))
            break;
        fprintf(stderr,"backoff=%d status=%ld curl=%d\n",i+1,status,(int)rc);
        free(sink.b.s);
        sink.b = (Buffer){0};
        for (int ticks = 40 << i; ticks && !stopped(p); --ticks)
            nanosleep(&(struct timespec){.tv_nsec=100000000}, NULL);
    }
    if (rc != CURLE_OK || status != 200) {
        fprintf(stderr, "completion failed: HTTP %ld, %s\n", status, curl_easy_strerror(rc));
    } else {
        Json *out = parse_document(sink.b.s ? sink.b.s : "", NULL);
        Json *choice = cJSON_GetArrayItem(cJSON_GetObjectItem(out, "choices"), 0);
        Json *msg = cJSON_GetObjectItem(choice, "message");
        Json *usage = cJSON_GetObjectItem(out, "usage");
        const char *raw = action_text(choice,native);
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
