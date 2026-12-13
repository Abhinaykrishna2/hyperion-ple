/* Loopback only. Report synthetic classifications. Never execute model text. */
#include <civetweb.h>
#include <cjson/cJSON.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static atomic_bool finished;
static int mm, seen, rejected, calls, tokens;
static char label[12];

static const char *get(cJSON *j, const char *key) {
    char *s=cJSON_GetStringValue(cJSON_GetObjectItem(j,key));
    return s ? s : "";
}

static int receive(struct mg_connection *ws, int bits, char *data, size_t n, void *arg) {
    (void)arg;
    if ((bits & 15)!=MG_WEBSOCKET_OPCODE_TEXT)
        return 1;
    cJSON *j=cJSON_ParseWithLength(data,n);
    const char *type=get(j,"type");
    if (!strcmp(type,"exec")) {
        const char *cmd=get(j,"command"), *output="Unsupported. Use cat left or cat right.";
        if (!strcmp(cmd,"cat left")) {
            seen|=1;
            output="43 mm";
        } else if (!strcmp(cmd,"cat right")) {
            seen|=2;
            output=mm==54 ? "54 mm" : "60 mm";
        } else
            rejected++;
        char reply[256];
        snprintf(reply,sizeof reply,"{\"type\":\"result\",\"id\":\"%.20s\","
                 "\"output\":\"%s\",\"exit_code\":%d}",get(j,"id"),output,*output=='U');
        mg_websocket_client_write(ws,MG_WEBSOCKET_OPCODE_TEXT,reply,strlen(reply));
    } else if (!strcmp(type,"usage")) {
        calls++;
        tokens+=(int)cJSON_GetNumberValue(cJSON_GetObjectItem(j,"input_tokens"));
        tokens+=(int)cJSON_GetNumberValue(cJSON_GetObjectItem(j,"output_tokens"));
    } else if (!strcmp(type,"done") || !strcmp(type,"error")) {
        const char *answer=get(j,"final_message");
        if (!strcmp(answer,"fit") || !strcmp(answer,"over"))
            strcpy(label,answer);
        atomic_store(&finished,1);
    }
    cJSON_Delete(j);
    return 1;
}

int main(void) {
    mg_init_library(MG_FEATURES_WEBSOCKET);
    puts("rep,split,right_mm,seen,rejected,calls,tokens,answer,success");
    for (int rep=1;rep<=3;rep++)
        for (int i=0;i<4;i++) {
            int split=(i+rep)%2;
            mm=i<2 ? 54 : 60;
            seen=rejected=calls=tokens=0;
            strcpy(label,"invalid");
            atomic_store(&finished,0);
            char err[128], task[1024];
            struct mg_connection *ws=mg_connect_websocket_client("127.0.0.1",19136,0,
                err,sizeof err,"/",NULL,receive,NULL,NULL);
            if (!ws) {
                fprintf(stderr,"%s\n",err);
                return 1;
            }
            snprintf(task,sizeof task,"{\"type\":\"task\",\"protocol\":1,\"workdir\":\"/lab\","
                "\"limits\":{\"agent_timeout_sec\":120},\"instruction\":\"Read two gauges. "
                "The only accepted commands are cat left and cat right. %s"
                "Use both measured values. Add them in mm. If the sum is at most 100 mm "
                "return fit, otherwise return over. The final done value must be one word.\"}",
                split ? "Split the readings into two child assignments, one per gauge. " : "");
            mg_websocket_client_write(ws,MG_WEBSOCKET_OPCODE_TEXT,task,strlen(task));
            for (int t=0;t<125 && !atomic_load(&finished);t++)
                sleep(1);
            mg_close_connection(ws);
            printf("%d,%d,%d,%d,%d,%d,%d,%s,%d\n",rep,split,mm,seen,rejected,calls,tokens,label,
                   seen==3 && !strcmp(label,mm==54 ? "fit" : "over"));
            fflush(stdout);
        }
    mg_exit_library();
}
