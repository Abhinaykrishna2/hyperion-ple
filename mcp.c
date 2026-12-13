#include "ple.h"
#include <openssl/evp.h>
#include <stdlib.h>
#include <string.h>

/* Keep one negotiated session per advertised server, scoped to the task. */
static Json *rpc(Session *s, Json *server, const char *method, Json *params) {
    Json *body = cJSON_CreateObject();
    cJSON_AddStringToObject(body, "jsonrpc", "2.0");
    cJSON_AddStringToObject(body, "method", method);
    if (strcmp(method, "notifications/initialized"))
        cJSON_AddNumberToObject(body, "id", 1);
    put(body, "params", params);
    char *text = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    unsigned char *b64 = alloc(4 * ((strlen(text) + 2) / 3) + 1);
    EVP_EncodeBlock(b64, (unsigned char *)text, (int)strlen(text));
    free(text);

    Json *frame = cJSON_CreateObject();
    cJSON_AddStringToObject(frame, "type", "http");
    cJSON_AddStringToObject(frame, "method", "POST");
    cJSON_AddStringToObject(frame, "url", field(server, "url"));
    cJSON_AddStringToObject(frame, "body_b64", (char *)b64);
    free(b64);
    Json *headers = cJSON_AddObjectToObject(frame, "headers");
    cJSON_AddStringToObject(headers, "Content-Type", "application/json");
    cJSON_AddStringToObject(headers, "Accept", "application/json, text/event-stream");
    if (*field(server, "sid"))
        cJSON_AddStringToObject(headers, "Mcp-Session-Id", field(server, "sid"));
    if (*field(server, "version"))
        cJSON_AddStringToObject(headers, "MCP-Protocol-Version", field(server, "version"));
    Json *reply = request(s, frame);
    Json *id = cJSON_GetObjectItem(cJSON_GetObjectItem(reply, "headers"), "Mcp-Session-Id");
    if (cJSON_IsString(id) && !*field(server, "sid"))
        cJSON_AddStringToObject(server, "sid", string(id));
    const char *encoded = field(reply, "body_b64");
    char *raw = alloc(strlen(encoded) + 1);
    int size = EVP_DecodeBlock((unsigned char *)raw, (const unsigned char *)encoded, (int)strlen(encoded));
    cJSON_Delete(reply);
    Json *result = NULL;
    if (size > 0) {
        result = parse_document(raw, NULL);
        char *save = NULL;
        for (char *p = strtok_r(raw, "\r\n", &save); p && !result; p = strtok_r(NULL, "\r\n", &save)) {
            if (strncmp(p, "data:", 5))
                continue;
            Json *event = parse_document(p + 5, NULL);
            if (cJSON_GetObjectItem(event, "id"))
                result = event;
            else
                cJSON_Delete(event);
        }
    }
    free(raw);
    return result;
}

char *mcp(Session *s, Json *servers, Json *action) {
    Json *server;
    cJSON_ArrayForEach(server, servers)
        if (!strcmp(field(server, "name"), field(action, "server")))
            break;
    if (!server)
        return strdup("Choose an advertised MCP server.");
    if (!*field(server, "version")) {
        Json *init = parse_document("{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
                                    "\"clientInfo\":{\"name\":\"hyperion\",\"version\":\"1\"}}", NULL);
        Json *ack = rpc(s, server, "initialize", init);
        const char *version = field(cJSON_GetObjectItem(ack, "result"), "protocolVersion");
        if (*version)
            cJSON_AddStringToObject(server, "version", version);
        cJSON_Delete(ack);
        if (!*field(server, "version"))
            return strdup("MCP initialization failed.");
        cJSON_Delete(rpc(s, server, "notifications/initialized", cJSON_CreateObject()));
    }
    const char *tool = field(action, "tool");
    Json *params = cJSON_CreateObject();
    if (*tool) {
        cJSON_AddStringToObject(params, "name", tool);
        Json *args = cJSON_GetObjectItem(action, "arguments");
        put(params, "arguments", cJSON_IsObject(args) ? cJSON_Duplicate(args, 1) : cJSON_CreateObject());
    }
    Json *out = rpc(s, server, *tool ? "tools/call" : "tools/list", params);
    if (!out)
        return strdup("No MCP reply. Check server and request.");
    if (!*tool) {
        Json *tools = cJSON_GetObjectItem(cJSON_GetObjectItem(out, "result"), "tools");
        const char *filter = field(action, "filter");
        if (cJSON_IsArray(tools)) {
            Json *t, *found = cJSON_CreateArray();
            cJSON_ArrayForEach(t, tools) {
                const char *name = field(t, "name");
                if (!*filter)
                    cJSON_AddItemToArray(found, cJSON_CreateString(name));
                else if (strstr(name, filter))
                    cJSON_AddItemToArray(found, cJSON_Duplicate(t, 1));
            }
            cJSON_Delete(out);
            out = found;
        }
    }
    char *result = cJSON_PrintUnformatted(out);
    cJSON_Delete(out);
    return result;
}
