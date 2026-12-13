#include "ple.h"
#include <stdlib.h>
#include <string.h>

enum { MAX_CALLS = 96, MAX_NODES = 24, MAX_HEIGHT = 4, HISTORY = 30000 };
typedef struct Node {
    int id, height, visits, waiting;
    bool finished, visible[MAX_CALLS+1], keep[MAX_CALLS+1];
    struct Node *parent;
    char *brief, *last[2];
} Node;
typedef struct {
    Provider model;
    Session *session;
    Json *servers, *skills;
    Node nodes[MAX_NODES];
    int count, calls, limit, max_nodes, max_height, interrupted;
    char *memory[MAX_CALLS+1], *guide, *task, *answer;
    bool receipts, audit, reviewing, failed;
    Channel jobs, replies;
} Run;
typedef struct {
    Node *node;
    char *system, *data;
    Reply reply;
} Job;

static int setting(const char *key, int fallback, int low, int high) {
    const char *s = getenv(key);
    char *end;
    long n = s ? strtol(s, &end, 10) : fallback;
    return s && (!*s || *end || n < low || n > high) ? fallback : (int)n;
}

static void *worker(void *arg) {
    Run *r = arg;
    void *p;
    while (channel_receive(&r->jobs, &p)) {
        Job *j = p;
        if (!atomic_load(r->model.cancel))
            j->reply = complete(&r->model, j->system, j->data);
        channel_send(&r->replies, j);
    }
    return NULL;
}

/* Bound on a UTF-8 boundary. A clipped observation remains marked. */
static char *clip(char *s, size_t limit) {
    if (strlen(s) > limit) {
        size_t n = limit - 16;
        while (((unsigned char)s[n] & 192) == 128)
            n--;
        strcpy(s+n, " [clipped]");
    }
    return s;
}

/* Share the history budget across selected records and the two newest.
   Short records release unused bytes to longer ones. Keep source order. */
static void history(Buffer *data, const Run *r, const Node *n) {
    size_t bytes[MAX_CALLS+1]={0}, show[MAX_CALLS+1]={0}, room=HISTORY;
    int pending=0, fresh=0;
    for (int i=r->calls; i>0; --i)
        if (n->visible[i] && (fresh++<2 || n->keep[i])) {
            bytes[i]=strlen(r->memory[i]);
            room-=8;  /* newline, [id], space, newline */
            pending++;
        }
    for (; pending; --pending) {
        int k=0;
        for (int i=1; i<=r->calls; ++i)
            if (bytes[i] && !show[i] && (!k || bytes[i]<bytes[k]))
                k=i;
        size_t share=room/pending;
        show[k]=bytes[k]<share ? bytes[k] : share;
        room-=show[k];
    }
    for (int i=r->calls; i>0; --i)
        if (n->visible[i] && !show[i] && strlen(r->memory[i])+8<=room) {
            show[i]=strlen(r->memory[i]);
            room-=show[i]+8;
        }
    for (int i=1; i<=r->calls; ++i) {
        if (!show[i])
            continue;
        const char *s=r->memory[i];
        if (show[i]>=strlen(s)) {
            addf(data,"\n[%d] %s\n",i,s);
            continue;
        }
        size_t half=(show[i]-16)/2, tail=strlen(s)-half;
        while (((unsigned char)s[half]&192)==128)
            half--;
        while (((unsigned char)s[tail]&192)==128)
            tail++;
        addf(data,"\n[%d] %.*s [omitted] %s\n",i,(int)half,s,s+tail);
    }
}

static Job prompt(Run *r, Node *n, int left) {
    Buffer sys = {0}, data = {0};
    if (left==1 && r->audit)
        append(&sys,"Tools closed. Final review. Report one auditable result from the observations, "
                    "then the answer. Return only {\"check\":\"source IDs, values with units and "
                    "numerical comparison, or the missing input\",\"done\":\"requested final answer\"}. "
                    "A summary does not prove a measurement. Use the requested uncertainty option "
                    "when the evidence is incomplete. Never claim unverified work.");
    else if (left==1)
        append(&sys,"The tools have closed. Resolve the task using the numbered evidence. "
                    "Return only {\"done\":\"answer in the requested format\"}. "
                    "Report uncertainty for missing evidence. Never claim unverified work.");
    else
        addf(&sys, "%s\nAssignment for node %d\n%s", r->guide, n->id, n->brief);
    addf(&data, "%s\nNode %d height %d visit %d. %d calls left across tree. "
         "Max height %d. %d new nodes available.\n", r->task, n->id, n->height,
         n->visits+1, left, r->max_height, r->max_nodes-r->count);
    if (left == 1)
        append(&data, "Final call. Answer with done now. Report any gaps.\n");
    if (!n->parent && r->interrupted)
        addf(&data, "Review required. %d nodes stopped before returning. Treat their "
             "observations as partial. Check unresolved dependencies.\n", r->interrupted);

    history(&data,r,n);
    if (left==1 && r->audit)
        append(&data,"\nGive check first. Honor the task's exact answer format inside done.");
    else if (left==1)
        append(&data,"\nOnly the done field is available. Honor the task's answer format.");
    else if (cJSON_GetArraySize(r->servers))
        addf(&data,"\nUse the MCP action directly for application tools. "
                   "No curl or network commands. Call {\"server\":\"%s\","
                   "\"tool\":\"name\",\"arguments\":{}} or omit tool to discover names.",
                   field(cJSON_GetArrayItem(r->servers,0),"name"));
    if (left>1) {
        if (left<=5 || n->height>=r->max_height || r->count==r->max_nodes)
            append(&data,"\nBranching closed. Use a tool only for missing evidence or unfinished work.");
        if (n->parent) {
            append(&data,"\nChild node. The parent handles the full task. ");
            if (n->visits)
                append(&data,"Return the measured value with its source ID in keep. ");
            addf(&data,"Your assignment only:\n%s",n->brief);
        } else if (n->visits) {
            append(&data,"\nRoot node. Which required facts are still missing? Obtain them before "
                         "answering. Never substitute a guess for an observation.");
            if (n->visits>1 || r->count>1)
                append(&data," When ready, send {\"check\":\"evidence for each requirement\","
                             "\"done\":\"exact requested answer\"}. Keep explanations outside "
                             "done if the task asks for a short answer.");
        }
    }
    return (Job){n,take(&sys),take(&data),{0}};
}

static void record(Run *r, Node *n, const char *action, const char *observation) {
    Buffer b = {0};
    addf(&b,"node %d %s\n%s", n->id, action, observation);
    r->memory[r->calls] = clip(take(&b), 12000);
    n->visible[r->calls] = true;
}

static void join(Run *r, Node *n, const char *finding) {
    Node *parent = n->parent;
    record(r,n,"returned",finding);
    parent->visible[r->calls] = true;
    parent->keep[r->calls] = true;
    if (r->receipts)
        for (int i=1; i<r->calls; ++i)
            if (n->keep[i])
                parent->visible[i] = parent->keep[i] = true;
    n->finished = true;
    parent->waiting--;
}

static char *assignment(Run *r, Json *child) {
    Json *skill = cJSON_GetObjectItemCaseSensitive(r->skills, field(child,"skill"));
    char *brief = cJSON_PrintUnformatted(child);
    Buffer b = {0};
    addf(&b, "Investigate and return findings to your parent. %s\n%s",
         field(skill,"instruction"),clip(brief, 2400));
    free(brief);
    return take(&b);
}

static void handle(Run *r, Job *j) {
    Node *n = j->node;
    Reply *reply = &j->reply;
    ++r->calls;
    ++n->visits;
    Json *a = reply->json;
    Json *kids = cJSON_GetObjectItem(a,"children");
    int nk = cJSON_GetArraySize(kids);
    const char *cmd = field(a,"exec"), *answer = field(a,"done"), *back = field(a,"return");
    if (reply->transport_ok) {
        Json *usage = cJSON_CreateObject();
        cJSON_AddStringToObject(usage,"type","usage");
        cJSON_AddStringToObject(usage,"model",r->model.model);
        cJSON_AddNumberToObject(usage,"input_tokens",reply->input);
        cJSON_AddNumberToObject(usage,"output_tokens",reply->output);
        emit(r->session,usage);
    } else {
        r->failed = true;
        r->answer = strdup("Model request failed. Work incomplete.");
        return;
    }
    bool can_fork = !r->reviewing && cJSON_IsArray(kids) && nk>=1 && nk<=WAVE_WIDTH &&
                    n->height<r->max_height && r->count+nk<=r->max_nodes &&
                    r->limit-r->calls>nk+3;
    const char *kind = *cmd ? "exec" : *field(a,"server") ? "mcp" :
                       *back ? "return" : *answer ? "done" : can_fork ? "fork" : "invalid";
    fprintf(stderr,"call=%d node=%d height=%d visit=%d parent=%d action=%s in=%d out=%d\n",
            r->calls,n->id,n->height,n->visits,n->parent ? n->parent->id : -1,kind,
            reply->input,reply->output);
    Json *keep = cJSON_GetObjectItem(a,"keep"), *item;
    if (cJSON_IsArray(keep)) {
        bool selected[MAX_CALLS+1]={0};
        cJSON_ArrayForEach(item,keep) {
            int i=item->valueint;
            if (!cJSON_IsNumber(item) || item->valuedouble!=i || i<1 || i>=r->calls ||
                !n->visible[i])
                break;
            selected[i]=true;
        }
        if (!item)
            memcpy(n->keep,selected,sizeof selected);
    }
    if (r->calls==r->limit || r->reviewing) {
        if (*answer || *back)
            r->answer = strdup(*answer ? answer : back);
        else
            r->answer = strdup("No final answer. The last action was not executed.");
    } else if (*cmd || *field(a,"server")) {
        char *output;
        if (*cmd) {
            if ((n->last[0] && !strcmp(cmd,n->last[0])) ||
                (n->last[1] && !strcmp(cmd,n->last[1]))) {
                record(r,n,"Repeat skipped","Use the existing result. Change the check or finish.");
                return;
            }
            free(n->last[1]);
            n->last[1] = n->last[0];
            n->last[0] = strdup(cmd);
            Json *frame = cJSON_CreateObject();
            cJSON_AddStringToObject(frame,"type","exec");
            cJSON_AddStringToObject(frame,"command",cmd);
            cJSON_AddNumberToObject(frame,"timeout_sec",300);
            Json *res = request(r->session,frame);
            output = res ? cJSON_PrintUnformatted(res) : strdup("No tool response.");
            cJSON_Delete(res);
        } else {
            output = mcp(r->session,r->servers,a);
        }
        record(r,n,clip(reply->raw,4800),output);
        free(output);
    } else if (*back || *answer) {
        const char *text = *back ? back : answer;
        if (n->parent)
            join(r,n,text);
        else if (r->audit && r->calls>1) {
            record(r,n,"proposed answer, verify independently",text);
            r->reviewing=true;
        } else
            r->answer = strdup(text);
    } else if (can_fork) {
        record(r,n,"assigned",reply->raw);
        cJSON_ArrayForEach(item,kids) {
            Node *child = &r->nodes[r->count];
            child->id = r->count++;
            child->height = n->height+1;
            child->parent = n;
            child->brief = assignment(r,item);
            memcpy(child->visible,n->visible,sizeof n->visible);
            /* The fork record contains every sibling brief. Only the parent needs it. */
            child->visible[r->calls] = false;
            memcpy(child->keep,n->keep,sizeof n->keep);
            n->waiting++;
        }
    } else {
        record(r,n,"Rejected action",nk ? "Branch unavailable. Use a direct tool or finish." :
               "Send exactly one JSON object with exec, server, children, return or done.");
    }
}

/* A wave is a barrier. Siblings infer concurrently, tool effects commit in
   node order. Reserve the last four calls for synthesis even on deep trees. */
static void schedule(Run *r) {
    pthread_t pool[WAVE_WIDTH];
    channel_init(&r->jobs);
    channel_init(&r->replies);
    for (int i=0; i<WAVE_WIDTH; ++i)
        if (pthread_create(&pool[i],NULL,worker,r))
            fail("worker unavailable");
    while (!r->answer && !atomic_load(r->model.cancel) && r->calls<r->limit &&
           now_sec()<r->model.deadline) {
        int left = r->reviewing ? 1 : r->limit-r->calls;
        Job jobs[WAVE_WIDTH];
        int count = 0;
        for (int i=0; i<r->count && count<WAVE_WIDTH && count<left-4; ++i) {
            Node *n = &r->nodes[i];
            if (!n->finished && !n->waiting && (!i || n->visits<5))
                jobs[count++] = prompt(r,n,left);
        }
        if (!count) {
            Node *root = r->nodes;
            for (int i=1; i<r->count; ++i) {
                Node *n = &r->nodes[i];
                if (n->finished)
                    continue;
                int recent=0;
                for (int k=r->calls; r->receipts && k>0; --k)
                    if (n->visible[k] && !root->visible[k] && (recent++<2 || n->keep[k]))
                        root->visible[k] = root->keep[k] = true;
                r->interrupted++;
                n->finished = true;
            }
            root->waiting = 0;
            jobs[count++] = prompt(r,root,left);
        }
        for (int i=0; i<count; ++i)
            channel_send(&r->jobs,&jobs[i]);
        void *p;
        for (int i=0; i<count; ++i)
            channel_receive(&r->replies,&p);
        for (int i=0; i<count; ++i) {
            Job *j = &jobs[i];
            if (!r->answer && !atomic_load(r->model.cancel))
                handle(r,j);
            release_reply(&j->reply);
            free(j->system);
            free(j->data);
        }
    }
    channel_close(&r->jobs);
    for (int i=0; i<WAVE_WIDTH; ++i)
        pthread_join(pool[i],NULL);
    channel_destroy(&r->jobs);
    channel_destroy(&r->replies);
}

void solve(Session *session, Json *task, const atomic_bool *cancel) {
    Run r = {.session=session,.count=1};
    r.limit = setting("HYPERION_CALLS",32,1,MAX_CALLS);
    r.max_nodes = setting("HYPERION_NODES",12,1,MAX_NODES);
    r.max_height = setting("HYPERION_HEIGHT",3,0,MAX_HEIGHT);
    r.receipts = setting("HYPERION_RECEIPTS",1,0,1);
    r.audit = setting("HYPERION_AUDIT",0,0,1);
    r.skills = read_json("catalog.json");
    r.guide = slurp("hyperion_guide.md");
    r.servers = cJSON_GetObjectItem(task,"mcp_servers");
    double seconds = cJSON_GetNumberValue(cJSON_GetObjectItem(cJSON_GetObjectItem(task,"limits"),
                                                               "agent_timeout_sec"));
    double deadline = now_sec()+(seconds>0 ? seconds : 21600)-3;
    Buffer url = {0}, data = {0};
    addf(&url,"%s/chat/completions",getenv("MODEL_BASE_URL"));
    addf(&data,"Task\n%s\nWorking directory %s. MCP servers",field(task,"instruction"),
         field(task,"workdir"));
    Json *server;
    cJSON_ArrayForEach(server,r.servers) {
        Json *list = cJSON_CreateObject();
        cJSON_AddStringToObject(list,"server",field(server,"name"));
        char *tools = mcp(session,r.servers,list);
        addf(&data,"\n%s tools %s",field(server,"name"),clip(tools,3000));
        free(tools);
        cJSON_Delete(list);
    }
    r.task = take(&data);
    r.model = (Provider){.url=url.s,.key=getenv("MODEL_API_KEY"),.model=getenv("MODEL_NAME"),
        .output_tokens=6144,.cancel=cancel,
        .deadline=deadline};
    r.nodes[0].brief = strdup("Root. Own the complete answer and all final writes. "
                              "Choose ponytail, systematic-debugging or verification-before-completion.");
    if (strlen(r.task) < 60000)
        schedule(&r);
    else {
        r.failed = true;
        r.answer = strdup("Task exceeds the input budget.");
    }
    Json *last = cJSON_CreateObject();
    cJSON_AddStringToObject(last,"type",r.failed ? "error" : "done");
    cJSON_AddStringToObject(last,r.failed ? "message" : "final_message",
                            r.answer ? r.answer : "Budget exhausted. Work incomplete.");
    emit(session,last);
    for (int i=0; i<r.count; ++i) {
        free(r.nodes[i].brief);
        free(r.nodes[i].last[0]);
        free(r.nodes[i].last[1]);
    }
    for (int i=1; i<=r.calls; ++i)
        free(r.memory[i]);
    cJSON_Delete(r.skills);
    free(r.answer);
    free(r.task);
    free(r.guide);
    free(url.s);
}
