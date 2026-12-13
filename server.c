#include "ple.h"
#include <civetweb.h>
#include <curl/curl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct Session {
    struct mg_connection *ws;
    pthread_t worker;
    atomic_bool cancel;
    Channel inbox;
    Json *task;
    unsigned seq;
    Buffer partial;
};

void emit(Session *s, Json *msg) {
    char *wire = cJSON_PrintUnformatted(msg);
    if (!atomic_load(&s->cancel) &&
        mg_websocket_write(s->ws, MG_WEBSOCKET_OPCODE_TEXT, wire, strlen(wire)) <= 0) {
        atomic_store(&s->cancel, true);
        channel_close(&s->inbox);
    }
    free(wire);
    cJSON_Delete(msg);
}

/* Only the scheduler issues tool requests. Models can never supply envelope fields. */
Json *request(Session *s, Json *msg) {
    char id[32];
    snprintf(id, sizeof id, "%u", ++s->seq);
    cJSON_AddStringToObject(msg, "id", id);
    emit(s, msg);
    void *item;
    while (channel_receive(&s->inbox, &item)) {
        if (!strcmp(field(item, "id"), id))
            return item;
        cJSON_Delete(item);
    }
    return NULL;
}

static void *run(void *arg) {
    Session *s = arg;
    solve(s, s->task, &s->cancel);
    return NULL;
}

static void ready(struct mg_connection *ws, void *ctx) {
    (void)ctx;
    Session *s = alloc(sizeof *s);
    atomic_init(&s->cancel, false);
    channel_init(&s->inbox);
    s->ws = ws;
    mg_set_user_connection_data(ws, s);
}

static int read_frame(struct mg_connection *ws, int bits, char *data, size_t n, void *ctx) {
    (void)ctx;
    Session *s = mg_get_user_connection_data(ws);
    if ((bits & 15) == MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE)
        return 0;
    if ((bits & 15) > MG_WEBSOCKET_OPCODE_TEXT)
        return 1;
    if (n + s->partial.len > 16u << 20 || memchr(data, 0, n))
        return 0;
    char *part = strndup(data, n);
    append(&s->partial, part);
    free(part);
    if (!(bits & 128))
        return 1;
    char *wire = take(&s->partial);
    Json *msg = parse_document(wire, NULL);
    free(wire);
    const char *type = field(msg, "type");
    if (!strcmp(type, "task") && !s->task && *field(msg, "instruction") &&
        cJSON_GetNumberValue(cJSON_GetObjectItem(msg, "protocol")) == 1) {
        s->task = msg;
        if (!pthread_create(&s->worker, NULL, run, s))
            return 1;
        s->task = NULL;
    } else if (!strcmp(type, "cancel")) {
        if (!atomic_exchange(&s->cancel, true)) {
            channel_close(&s->inbox);
            const char done[] = "{\"type\":\"done\",\"final_message\":\"Cancelled. Work incomplete.\"}";
            mg_websocket_write(ws, MG_WEBSOCKET_OPCODE_TEXT, done, sizeof done - 1);
        }
    } else if (!strcmp(type, "result") && s->task && channel_send(&s->inbox, msg))
        return 1;
    cJSON_Delete(msg);
    return 1;
}

static void closed(const struct mg_connection *ws, void *ctx) {
    (void)ctx;
    Session *s = mg_get_user_connection_data(ws);
    if (!s)
        return;
    atomic_store(&s->cancel, true);
    channel_close(&s->inbox);
    if (s->task)
        pthread_join(s->worker, NULL);
    void *item;
    while (channel_receive(&s->inbox, &item))
        cJSON_Delete(item);
    channel_destroy(&s->inbox);
    cJSON_Delete(s->task);
    free(s->partial.s);
    free(s);
}

int main(void) {
    if (!getenv("PORT") || !getenv("MODEL_NAME") || !getenv("MODEL_BASE_URL") ||
        !getenv("MODEL_API_KEY"))
        fail("missing evaluator configuration");
    signal(SIGPIPE, SIG_IGN);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    mg_init_library(MG_FEATURES_WEBSOCKET);
    const char *options[] = {"listening_ports", getenv("PORT"), "num_threads", "3",
                             "websocket_timeout_ms", "22000000", NULL};
    struct mg_context *ctx = mg_start(NULL, NULL, options);
    if (!ctx)
        fail("WebSocket listener failed");
    mg_set_websocket_handler(ctx, "/", NULL, ready, read_frame, closed, NULL);
    for (;;)
        pause();
}
