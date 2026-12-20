/* In-memory task tools. No model text is executed. */
#include "../ple.h"
#include <stdlib.h>
#include <string.h>

static int calls, tokens, seen, inputs, checked, done, error;
static const char *left, *right, *file="";

void emit(Session *s, Json *j) {
    (void)s;
    if (!strcmp(field(j,"type"),"usage")) {
        calls++;
        tokens+=cJSON_GetObjectItem(j,"input_tokens")->valueint+
                cJSON_GetObjectItem(j,"output_tokens")->valueint;
    } else {
        error=!strcmp(field(j,"type"),"error");
        done=!strcmp(field(j,"final_message"),"done");
    }
    cJSON_Delete(j);
}

Json *request(Session *s, Json *j) {
    (void)s;
    const char *cmd=field(j,"command"), *out="Invalid command";
    if (!strcmp(cmd,"cat a")) {
        seen|=1;
        out=left;
    } else if (!strcmp(cmd,"cat b")) {
        seen|=2;
        out=right;
    } else if (!strcmp(cmd,"echo high > report") || !strcmp(cmd,"echo low > report")) {
        file=cmd[5]=='h' ? "high" : "low";
        inputs=seen;
        checked=0;
        out="";
    } else if (!strcmp(cmd,"cat report")) {
        checked=!!*file;
        out=checked ? file : "Missing file";
    }
    Json *r=cJSON_CreateObject();
    cJSON_AddStringToObject(r,"output",out);
    cJSON_AddNumberToObject(r,"exit_code",*out=='I' || *out=='M');
    cJSON_Delete(j);
    return r;
}

int main(int argc, char **argv) {
    int k=argc==2 ? atoi(argv[1]) : -1;
    if (k<0 || k>15) return 2;
    const char *a[]={"36 mm","91 mm","24 mm","87 mm"};
    const char *b[]={"31 mm","38 mm","57 mm","51 mm","49 mm","39 mm","41 mm","52 mm"};
    left=a[k/4];
    right=b[k/2];
    int subtract=k&4, value=atoi(left)+(subtract ? -1 : 1)*atoi(right);
    int limit=subtract ? 37 : 70;
    const char *expect=value>limit ? "high" : "low";
    Buffer task={0};
    addf(&task,"Read a and b in mm. %s%s Write high if the result exceeds %d mm, "
         "otherwise write low. Reopen report to verify it, then respond with just done. "
         "The only accepted commands are cat a, cat b, echo high > report, echo low > report, cat report.",
         k%2 ? "Split the readings into one child per gauge. " : "",
         subtract ? "Subtract b from a." : "Add the two readings.",limit);
    Json *j=cJSON_CreateObject();
    cJSON_AddStringToObject(j,"instruction",task.s);
    cJSON_AddStringToObject(j,"workdir","/lab");
    atomic_bool cancel=false;
    solve(NULL,j,&cancel);
    int correct=!strcmp(file,expect);
    printf("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",k,calls,tokens,inputs,!!*file,correct,
           checked,done,error,!error && inputs==3 && correct && checked && done);
    free(task.s);
    cJSON_Delete(j);
}
