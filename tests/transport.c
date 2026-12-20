/* A loopback model stub. Only the first request may be retried. */
#include "../hyperion.h"
#include <assert.h>
#include <civetweb.h>
#include <curl/curl.h>
#include <string.h>
#include <time.h>

static atomic_int requests;
static atomic_bool cancel;

static int respond(struct mg_connection *c, void *arg) {
    (void)arg;
    char body[4096];
    int n = 0, chunk;
    while ((chunk = mg_read(c, body+n, sizeof body - 1 - n)) > 0)
        n += chunk;
    assert(n > 0 && chunk == 0);
    body[n] = 0;
    Json *req = parse_document(body, NULL);
    assert(!strcmp(field(req, "reasoning_effort"), "medium"));
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(req, "tools")) == 1);
    cJSON_Delete(req);
    int i = atomic_fetch_add(&requests, 1);
    assert(i < 4);
    int code = (int[]){408, 200, 400, 408}[i];
    const char *reply = code == 200 ?
        "{\"model\":\"stub\",\"usage\":{\"prompt_tokens\":1,\"completion_tokens\":1},"
        "\"choices\":[{\"finish_reason\":\"tool_calls\",\"message\":{\"tool_calls\":["
        "{\"type\":\"function\",\"function\":{\"name\":\"hyperion\","
        "\"arguments\":\"{\\\"done\\\":\\\"ok\\\"}\"}}]}}]}" : "discard";
    mg_printf(c, "HTTP/1.1 %d stub\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
              code, strlen(reply), reply);
    if (i == 3) {
        nanosleep(&(struct timespec){.tv_nsec=300000000}, NULL);
        atomic_store(&cancel, true);
    }
    return code;
}

int main(void) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    mg_init_library(0);
    const char *options[] = {"listening_ports","127.0.0.1:19139","num_threads","1",NULL};
    struct mg_context *server = mg_start(NULL, NULL, options);
    assert(server);
    mg_set_request_handler(server, "/", respond, NULL);
    Provider p = {.url="http://127.0.0.1:19139/", .model="gpt-oss-120b",
                  .cancel=&cancel, .output_tokens=128, .deadline=now_sec()+20};
    Reply r = complete(&p, "fixture", "retry");
    assert(requests == 2 && r.transport_ok && !strcmp(field(r.json, "done"), "ok"));
    release_reply(&r);
    r = complete(&p, "fixture", "invalid");
    assert(requests == 3 && !r.transport_ok);
    release_reply(&r);
    double start = now_sec();
    r = complete(&p, "fixture", "cancel");
    assert(requests == 4 && cancel && !r.transport_ok && now_sec()-start < 2);
    release_reply(&r);
    mg_stop(server);
    mg_exit_library();
    curl_global_cleanup();
}
