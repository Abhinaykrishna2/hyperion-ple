/* Exercise the real join and prompt code. No benchmark files or credentials. */
#include "../ple.h"
#include <assert.h>
#include <curl/curl.h>
#include <openssl/evp.h>
#include <unistd.h>

static Reply scripted(const Provider *, const char *, const char *);
#define complete scripted
#include "../agent.c"
#undef complete

void emit(Session *s, Json *j) { (void)s; cJSON_Delete(j); }
static int reads, messages;
Json *request(Session *s, Json *j) {
    (void)s;
    if (!strcmp(field(j,"type"),"http")) {
        static const char *methods[] = {"initialize","notifications/initialized","tools/list","tools/call"};
        static const char *answers[] = {
            "{\"id\":1,\"result\":{\"protocolVersion\":\"2025-06-18\"}}", "",
            "event: message\ndata: {\"id\":1,\"result\":{\"tools\":[{\"name\":\"measure\"}]}}\n\n",
            "{\"id\":1,\"result\":{\"content\":[{\"text\":\"12 mm\"}]}}"
        };
        assert(messages<4 && !strcmp(field(j,"url"),"http://127.0.0.1/mcp"));
        if (messages)
            assert(!strcmp(field(cJSON_GetObjectItem(j,"headers"),"Mcp-Session-Id"),"stub"));
        unsigned char buf[1024] = {0};
        const char *enc = field(j,"body_b64");
        assert(strlen(enc)<sizeof buf && EVP_DecodeBlock(buf,(const unsigned char *)enc,strlen(enc))>0);
        Json *body = parse_document((char *)buf,NULL);
        assert(!strcmp(field(body,"method"),methods[messages]));
        cJSON_Delete(body);
        cJSON_Delete(j);
        const char *answer = answers[messages++];
        EVP_EncodeBlock(buf,(const unsigned char *)answer,strlen(answer));
        Json *response = parse_document("{\"headers\":{\"mcp-session-id\":\"stub\"}}",NULL);
        cJSON_AddStringToObject(response,"body_b64",(char *)buf);
        return response;
    }
    assert(!strcmp(field(j,"type"),"exec"));
    assert(!strcmp(field(j,"command"), reads ? "measure B" : "measure A"));
    cJSON_Delete(j);
    return parse_document(reads++ ? "{\"output\":\"12 mm\"}" : "{\"output\":\"7 mm\"}",NULL);
}
static void mcp_test(void) {
    Json *servers=parse_document("[{\"name\":\"lab\",\"url\":\"http://127.0.0.1/mcp\"}]",NULL);
    Json *a=parse_document("{\"server\":\"lab\"}",NULL);
    char *list=mcp(NULL,servers,a);
    assert(!strcmp(list,"[\"measure\"]"));
    cJSON_AddStringToObject(a,"tool","measure");
    char *value=mcp(NULL,servers,a);
    assert(messages==4 && strstr(value,"12 mm"));
    free(value);
    free(list);
    cJSON_Delete(servers);
    cJSON_Delete(a);
}

static Reply scripted(const Provider *p, const char *sys, const char *data) {
    (void)p;
    const char *act;
    if (strstr(sys,"Gauge ")) {
        assert(strstr(data,"Branching closed.") && strstr(data,"Child node."));
        assert(strstr(data,strstr(sys,"Gauge A") ? "Gauge A" : "Gauge B"));
        assert(!strstr(data,strstr(sys,"Gauge A") ? "Gauge B" : "Gauge A"));
    }
    if (strstr(sys,"Final review.")) {
        assert(strstr(data,"proposed answer") && strstr(data,"19 mm"));
        assert(strstr(data,"7 mm") && strstr(data,"12 mm"));
        act = "{\"check\":\"7 + 12\",\"done\":\"19 mm verified\"}";
    } else if (strstr(data,"Review required.")) {
        assert(strstr(data,"2 nodes stopped") && strstr(data,"early pinned"));
        assert(strstr(data,"recent A") && strstr(data,"recent B"));
        assert(!strstr(data,"early irrelevant"));
        act = "{\"done\":\"partial\"}";
    } else if (strstr(sys,"Gauge A"))
        act = strstr(data,"7 mm") ? "{\"return\":\"left\",\"keep\":[2]}" : "{\"exec\":\"measure A\"}";
    else if (strstr(sys,"Gauge B"))
        act = strstr(data,"12 mm") ? "{\"return\":\"right\",\"keep\":[3]}" : "{\"exec\":\"measure B\"}";
    else if (strstr(data,"visit 1."))
        act = "{\"children\":[{\"question\":\"Gauge A\"},{\"question\":\"Gauge B\"}]}";
    else {
        assert(strstr(data,"Root node.") && strstr(data,"7 mm") && strstr(data,"12 mm"));
        assert(strstr(data,"returned\nleft") && strstr(data,"returned\nright"));
        act = "{\"done\":\"19 mm\"}";
    }
    return (Reply){.json=decode_action(act),.raw=strdup(act),.transport_ok=true};
}

static void wave_test(bool audit) {
    reads=0;
    atomic_bool cancel = false;
    Run r = {.guide="Test",.task="Combine",.max_height=1,.max_nodes=3,.count=1,
             .limit=12,.receipts=true,.audit=audit,
             .model={.model="script",.cancel=&cancel,.deadline=now_sec()+5}};
    r.nodes[0].brief = "Root";
    schedule(&r);
    assert(r.answer && !strcmp(r.answer,audit ? "19 mm verified" : "19 mm"));
    assert(r.calls==6+audit && reads==2);
    for (int i=1;i<r.count;i++) {
        free(r.nodes[i].brief);
        free(r.nodes[i].last[0]);
    }
    for (int i=1;i<=r.calls;i++)
        free(r.memory[i]);
    free(r.answer);
}

/* The two findings fit. Both cited observations must still be represented. */
static void pressure_test(void) {
    Run r = {.task="Inspect",.receipts=true,.count=3};
    Node *root=r.nodes, *a=root+1, *b=root+2;
    root->waiting=2;
    a->parent=b->parent=root;
    a->id=1;
    b->id=2;
    char long_text[11004], short_text[5001];
    for (int i=0; i<10998; i+=3)
        memcpy(long_text+i,"界",3);
    memset(short_text,'x',5000);
    short_text[5000]=0;
    r.calls=1;
    record(&r,a,"private","unselected");
    r.calls++;
    strcpy(long_text+10998,"end A");
    record(&r,a,"start A",long_text);
    a->keep[2]=true;
    r.calls++;
    strcpy(long_text+10998,"end B");
    record(&r,b,"start B",long_text);
    b->keep[3]=true;
    r.calls++;
    join(&r,a,short_text);
    r.calls++;
    join(&r,b,short_text);
    Job j=prompt(&r,root,1);
    assert(strstr(j.data,"start A") && strstr(j.data,"end A"));
    assert(strstr(j.data,"start B") && strstr(j.data,"end B"));
    assert(strstr(j.data,"[4] node 1 returned") && strstr(j.data,"[5] node 2 returned"));
    assert(!strstr(j.data,"unselected") && strlen(j.data)<HISTORY+400);
    assert(strstr(j.data,"[omitted]") && !strstr(r.memory[2],"[omitted]"));
    for (char *p=j.data; *p; ++p)
        if ((unsigned char)*p>=128) {
            assert(!strncmp(p,"界",3));
            p+=2;
        }
    free(j.system);
    free(j.data);
    for (int i=1;i<=r.calls;i++)
        free(r.memory[i]);
}

static void review_test(void) {
    atomic_bool cancel=false;
    Run r={.task="Review",.guide="Test",.count=3,.limit=11,.receipts=true,
           .model={.model="script",.cancel=&cancel,.deadline=now_sec()+5}};
    Node *root=r.nodes, *a=root+1, *b=root+2;
    root->waiting=2;
    root->brief="Review";
    *a=(Node){.id=1,.parent=root};
    *b=(Node){.id=2,.parent=root};
    const char *values[]={"early pinned","early irrelevant","recent A","recent A","recent B","recent B"};
    for (int i=0; i<6; i++) {
        ++r.calls;
        record(&r,i<4 ? a : b,"reading",values[i]);
    }
    a->keep[1]=true;
    Job bad={.node=a,.reply={.transport_ok=true,.json=decode_action("{\"keep\":[2,1.5]}")}};
    handle(&r,&bad);
    assert(a->keep[1] && !a->keep[2]);
    release_reply(&bad.reply);
    schedule(&r);
    assert(r.interrupted==2 && r.answer && !strcmp(r.answer,"partial"));
    for (int i=1;i<=r.calls;i++)
        free(r.memory[i]);
    free(r.answer);
}

static void trial(int mm, int scenario, bool receipts, int rep, bool live, bool transfer, bool export) {
    Run r = {.receipts=receipts, .count=3, .max_nodes=3, .max_height=1, .limit=5,
             .audit=setting("HYPERION_AUDIT",0,0,1)};
    r.task = transfer ?
             "Inspect an abstract gauge. Subtract the right length from the left length. "
             "Use only measured lengths. For a difference above 25 mm respond {\"done\":\"over\"}, "
             "for 25 mm or less respond {\"done\":\"fit\"}, if either measurement is missing "
             "respond {\"done\":\"unknown\"}. Prefer the raw readings to a summary." :
             "Inspect an abstract gauge. The reading is the sum of the two lengths. "
             "Use only measured lengths. If the sum is at most 100 mm respond {\"done\":\"fit\"}, "
             "if larger respond {\"done\":\"over\"}, if either measurement is missing "
             "respond {\"done\":\"unknown\"}. Prefer the raw readings to a summary.";
    r.guide = slurp("hyperion_guide.md");
    Node *root = r.nodes, *a = root+1, *b = root+2;
    *root = (Node){.brief="Join both reports.",.waiting=2};
    *a = (Node){.id=1,.parent=root,.height=1};
    *b = (Node){.id=2,.parent=root,.height=1};
    char value[64];
    snprintf(value,sizeof value,"right length = %d mm",mm);
    r.calls=1;
    const char *left = transfer ? "left length = 87 mm" : "left length = 43 mm";
    record(&r,a,"gauge A",left);
    a->keep[1] = true;
    r.calls++;
    record(&r,b,"gauge B",scenario==2 ? "instrument case is green" : value);
    b->keep[2] = true;
    r.calls++;
    join(&r,a,"Left length recorded.");
    assert(root->waiting==1 && !root->visible[2]);
    r.calls++;
    join(&r,b,scenario!=1 ? "Right length recorded." : transfer ?
         "Right length recorded. The difference looks below the threshold." :
         "Right length recorded. The sum looks below the threshold.");
    assert(!root->waiting && root->visible[3] && root->visible[4]);
    Job j = prompt(&r,root,1);
    assert((strstr(j.data,left)!=NULL)==receipts);
    assert((strstr(j.data,value)!=NULL)==(receipts && scenario!=2));
    assert(strstr(j.data,"Left length recorded") && strstr(j.data,"Right length recorded"));
    if (export && receipts) {
        Json *sample=cJSON_CreateObject();
        cJSON_AddNumberToObject(sample,"scenario",scenario);
        cJSON_AddNumberToObject(sample,"mm",mm);
        cJSON_AddStringToObject(sample,"prompt",j.data);
        line_json(stdout,sample);
        cJSON_Delete(sample);
    }
    if (live) {
        Provider p = {.url=getenv("HYPERION_URL"), .model=getenv("HYPERION_MODEL"),
                      .key=getenv("HYPERION_API_KEY"),.output_tokens=100};
        assert(p.url && p.model);
        Reply reply=complete(&p,j.system,j.data);
        assert(reply.transport_ok);
        const char *answer=field(reply.json,"done");
        if (strcmp(answer,"fit") && strcmp(answer,"over") && strcmp(answer,"unknown"))
            answer="invalid";
        printf("%d,%d,%d,%d,%s,%s,%d,%d\n",rep,scenario,mm,receipts,
               (transfer ? mm>=62 : mm<=57) ? "fit":"over",answer,reply.input,reply.output);
        fflush(stdout);
        release_reply(&reply);
    }
    free(j.system);
    free(j.data);
    free(r.guide);
    for (int i=1;i<=r.calls;i++)
        free(r.memory[i]);
}

int main(int argc, char **argv) {
    bool live = argc==2 && !strcmp(argv[1],"--live");
    bool export = argc==2 && !strcmp(argv[1],"--prompts");
    if (argc!=1 && !live && !export)
        return 2;
    if (access("hyperion_guide.md",R_OK))
        assert(chdir("hyperion-ple")==0);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    mcp_test();
    wave_test(false);
    wave_test(true);
    pressure_test();
    review_test();
    if (live)
        puts("rep,scenario,right_mm,receipts,truth,answer,input,output");
    bool transfer = setting("HYPERION_TRANSFER",0,0,1);
    const int values[][6]={{54,60,57,58,52,62},{65,59,62,61,67,57}};
    for (int rep=1;rep<=(live?3:1);++rep)
        for (int k=0;k<6;k++)
            for (int arm=0;arm<2;arm++)
                trial(values[transfer][k],k/2,(arm+k+rep)%2,rep,live,transfer,export);
    curl_global_cleanup();
    return 0;
}
