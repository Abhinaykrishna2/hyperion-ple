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
    if (!strcmp(field(j,"command"),"read log")) {
        Buffer b={0};
        for (int i=0;i<2000;i++)
            append(&b,"reading unchanged\n");
        append(&b,"reading unchanged \n界\n界\nlast value");
        cJSON_Delete(j);
        Json *result=cJSON_CreateObject();
        cJSON_AddStringToObject(result,"output",b.s);
        free(b.s);
        return result;
    }
    assert(!strcmp(field(j,"command"), reads%2 ? "measure B" : "measure A"));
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
    assert(r.calls==7 && reads==2 && r.proposed && r.reviewing==audit);
    assert(r.source[2]==r.nodes+1 && r.source[3]==r.nodes+2);
    assert(!r.source[1] && !r.source[4] && !r.source[5]);
    for (int i=1;i<r.count;i++) {
        free(r.nodes[i].brief);
        free(r.nodes[i].last);
    }
    for (int i=1;i<=r.calls;i++)
        free(r.memory[i]);
    free(r.answer);
}

static void check_multibyte(const char *p) {
    for (; *p; ++p)
        if ((unsigned char)*p>=128) {
            assert(!strncmp(p,"界",3));
            p+=2;
        }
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
    check_multibyte(j.data);
    free(j.system);
    free(j.data);
    for (int i=1;i<=r.calls;i++)
        free(r.memory[i]);
}

static void recheck_test(void) {
    const char *actions[]={"{\"done\":\"draft\"}","{\"return\":\"draft\"}",
                           "{\"done\":\"draft\",\"keep\":[]}"};
    for (int i=0;i<5;i++) {
        Run r={.guide="Test",.task="Verify",.count=2,.max_nodes=2,.max_height=1,
               .limit=i==3 ? 5 : 9,.audit=i!=4};
        Node *n=r.nodes+1;
        *n=(Node){.id=1,.height=1,.parent=r.nodes,.brief="Inspect"};
        r.nodes->waiting=1;
        Job j={.node=n,.reply={.transport_ok=true,.json=decode_action(actions[i<3 ? i : 0])}};
        handle(&r,&j);
        release_reply(&j.reply);
        if (!i) {
            assert(n->recheck && r.nodes->waiting==1 && !r.memory[1]);
            j=prompt(&r,n,8);
            assert(strstr(j.data,"missing observation") && !strstr(j.data,"draft"));
            free(j.system);
            free(j.data);
            j.reply=(Reply){.transport_ok=true,.json=decode_action(actions[0])};
            handle(&r,&j);
            release_reply(&j.reply);
        }
        assert(n->finished && !n->recheck && !r.nodes->waiting && r.calls==1+!i);
        free(r.memory[r.calls]);
    }
}

static void cue_test(void) {
    Run r={.count=2};
    Node *root=r.nodes, *child=root+1;
    *child=(Node){.id=1,.parent=root,.brief="Check maple"};
    const char *labels[]={"cat pool/maple.txt","cat pool/cedar.txt","cat maplewood.txt",
                          "cat private.txt","cedar","cat oak.txt"};
    for (int i=0;i<6;i++) {
        r.calls++;
        record(&r,root,labels[i],"maple private contents");
        if (i!=4)
            r.source[r.calls]=root;
    }
    r.task="Find MAPLE";
    assert(unique_record(&r,root)==1);
    r.task="maple and cedar";
    assert(!unique_record(&r,root));
    r.task="pool contents oak";
    assert(!unique_record(&r,root));
    r.task="private";
    assert(unique_record(&r,root)==4);
    child->visible[1]=true;
    assert(unique_record(&r,child)==1);
    child->brief="private";
    assert(!unique_record(&r,child));
    for (int i=1;i<=r.calls;i++)
        free(r.memory[i]);
}

static void passage_test(void) {
    Run r={.task="Look up HARBOR",.count=5,.receipts=1};
    Node *root=r.nodes;
    root->waiting=4;
    for (int i=1;i<=4;i++) {
        Node *n=&r.nodes[i];
        *n=(Node){.id=i,.parent=root};
        Buffer b={0};
        for (int j=0;j<3200;j++) {
            if (j==1600)
                append(&b,i==1 ? "\\nharbor 7654 " : i==2 ? " delta 8271 " :
                          i==3 ? " delta 3642 " : " harbor 9010 harbor ");
            append(&b,"界");
        }
        r.calls++;
        record(&r,n,"read",b.s);
        free(b.s);
        r.source[r.calls]=n;
        n->keep[r.calls]=true;
        r.calls++;
        join(&r,n,i==2 ? "Inspect Delta" : "Reading attached");
    }
    for (int k=0;k<3;k++) {
        Buffer b={0};
        root->visible[4]=k!=2;
        history(&b,&r,root,k!=1);
        assert(b.len<=HISTORY && strstr(b.s,"7654") && !!strstr(b.s,"8271")== (k!=2));
        assert(!strstr(b.s,"3642") && !strstr(b.s,"9010"));
        check_multibyte(b.s);
        free(b.s);
    }
    Buffer line={0};
    r.calls++;
    record(&r,root,"read","before 3412\\nharbor 8427\\nafter 7123");
    r.source[r.calls]=root;
    size_t at=passage(&r,root,r.calls);
    assert(at);
    line_view(&line,&r,r.calls,at);
    assert(strstr(line.s,"harbor 8427") && !strstr(line.s,"3412") && !strstr(line.s,"7123"));
    free(line.s);
    for (int i=1;i<=r.calls;i++)
        free(r.memory[i]);
}

static void recall_test(void) {
    Run r={.task="Survey",.guide="Test",.limit=MAX_CALLS,.count=3,.receipts=1};
    Node *root=r.nodes, *n=root+1;
    *n=(Node){.id=1,.brief="Check",.parent=root};
    root->waiting=1;
    char log[11001];
    memset(log,'x',sizeof log-1);
    log[11000]=0;
    for (int i=1; i<=90; ++i) {
        Node *owner=i==2 ? root+2 : n;
        r.calls=i;
        memcpy(log+5500,i==1 ? "hidden value" : "more samples",12);
        record(&r,owner,i==2 ? "private" : "survey",log);
        if (i!=4)
            r.source[i]=owner;
    }
    n->keep[3]=true;
    Job j=prompt(&r,n,6);
    assert(strstr(j.data,"[1] node 1 survey") && strstr(j.data,"\"recall\""));
    assert(!strstr(j.data,"hidden value") && !strstr(j.data,"private"));
    free(j.system);
    free(j.data);
    const char *actions[]={"{\"recall\":2}","{\"recall\":1.5}","{\"recall\":4}",
                          "{\"recall\":1,\"exec\":\"never\"}","{\"recall\":1}"};
    int before=reads;
    for (int i=0; i<5; ++i) {
        n->visits=0; /* Independent recall inputs, all with another visit available. */
        j.reply=(Reply){.transport_ok=true,.json=decode_action(actions[i])};
        handle(&r,&j);
        release_reply(&j.reply);
        assert(n->recall==(i==4) && n->keep[3] && !n->keep[1] && reads==before);
    }
    Buffer view={0};
    history(&view,&r,n,true);
    assert(view.len<=HISTORY && strstr(view.s,"hidden value") && !strstr(view.s,"private"));
    free(view.s);
    j=prompt(&r,n,1);
    assert(strstr(j.data,"hidden value") && !strstr(j.data,"\"recall\""));
    free(j.data);
    free(j.system);
    j.reply=(Reply){.transport_ok=true,.json=decode_action("{\"recall\":1}")};
    handle(&r,&j);
    release_reply(&j.reply);
    assert(!n->recall && !root->visible[1] && r.answer && reads==before);
    free(r.answer);
    for (int i=1;i<=r.calls;i++)
        free(r.memory[i]);
}

static void selection_test(int mode, int observations, const char *action, int expected) {
    Run r={.receipts=mode};
    Node *root=r.nodes, *child=root+1;
    root->waiting=1;
    child->parent=root;
    child->id=1;
    for (int i=1;i<=observations;i++) {
        r.calls=i;
        record(&r,child,"read","source");
        r.source[i]=child;
    }
    Job job={.node=child,.reply={.transport_ok=true,.json=decode_action(action)}};
    handle(&r,&job);
    assert(!root->waiting && root->visible[r.calls]);
    for (int i=1;i<=observations;i++)
        assert(root->visible[i]==(i==expected) && root->keep[i]==(i==expected));
    for (int i=1;i<=r.calls;i++)
        free(r.memory[i]);
    release_reply(&job.reply);
}

static void response_test(void) {
    Json *choice=parse_document(
        "{\"finish_reason\":\"tool_calls\",\"message\":{\"content\":\"ignore this\","
        "\"tool_calls\":[{\"type\":\"function\",\"function\":{\"name\":\"hyperion\","
        "\"arguments\":\"{\\\"done\\\":\\\"ok\\\"}\"}}]}}",NULL);
    Json *msg=cJSON_GetObjectItem(choice,"message");
    Json *calls=cJSON_GetObjectItem(msg,"tool_calls");
    Json *call=cJSON_GetArrayItem(calls,0);
    Json *fn=cJSON_GetObjectItem(call,"function");
    assert(!strcmp(action_text(choice,false),"ignore this"));
    Json *a=decode_action(action_text(choice,true));
    assert(!strcmp(field(a,"done"),"ok"));
    cJSON_Delete(a);
    cJSON_SetValuestring(cJSON_GetObjectItem(choice,"finish_reason"),"length");
    assert(!*action_text(choice,true));
    cJSON_SetValuestring(cJSON_GetObjectItem(choice,"finish_reason"),"tool_calls");
    cJSON_SetValuestring(cJSON_GetObjectItem(fn,"name"),"other");
    assert(!*action_text(choice,true));
    cJSON_SetValuestring(cJSON_GetObjectItem(fn,"name"),"hyperion");
    cJSON_AddItemToArray(calls,cJSON_Duplicate(call,1));
    assert(!*action_text(choice,true));
    cJSON_DeleteItemFromObject(msg,"tool_calls");
    assert(!*action_text(choice,true));
    cJSON_Delete(choice);
}

static void repeat_test(void) {
    Run r={.limit=12};
    reads=0;
    for (int i=0;i<4;i++) {
        char *cmd=i==2 ? "{\"exec\":\"measure B\"}" : "{\"exec\":\"measure A\"}";
        Job j={.node=r.nodes,.reply={.transport_ok=true,.raw=strdup(cmd),.json=decode_action(cmd)}};
        handle(&r,&j);
        assert(!!r.source[i+1]==(i!=1));
        free(r.memory[i+1]);
        release_reply(&j.reply);
    }
    assert(reads==3);
    free(r.nodes->last);
}

static void reserve_test(void) {
    for (int left=11;left<=12;left++) {
        Run r={.task="Report",.guide="Explore",.limit=32,.calls=32-left,.count=1,
               .max_height=3,.max_nodes=12};
        r.nodes->brief="Root";
        Job j=prompt(&r,r.nodes,left);
        assert(reserve(&r)==10 && !!strstr(j.system,"Explore")==(left==12));
        assert(!!strstr(j.data,"0 new nodes")==(left==11));
        char *fork="{\"children\":[{\"question\":\"Read\"}]}";
        j.reply=(Reply){.transport_ok=true,.raw=strdup(fork),.json=decode_action(fork)};
        handle(&r,&j);
        assert(r.nodes->waiting==left-11 && r.count==left-10);
        free(r.nodes[1].brief);
        free(r.memory[r.calls]);
        free(j.system); free(j.data);
        release_reply(&j.reply);
    }
}

static void last_visit_test(void) {
    const char *actions[]={"{\"exec\":\"never\"}","{\"recall\":1}",
                           "{\"children\":[{\"question\":\"never\"}]}","{}",
                           "{\"return\":\"measured\",\"keep\":[1]}","{\"keep\":[]}","bad JSON"};
    for (int i=0;i<7;i++) {
        Run r={.task="Survey",.guide="General",.count=3,.limit=32,.max_nodes=6,.max_height=3,.receipts=1};
        Node *root=r.nodes, *n=root+1;
        *n=(Node){.parent=root,.id=1,.height=1,.brief="Inspect",.visits=4};
        root->waiting=2;
        for (int k=1;k<=4;k++) {
            r.calls=k;
            record(&r,n,"tool","reading");
            r.source[k]=n;
        }
        Job j=prompt(&r,n,28);
        assert(strstr(j.system,"return") && !strstr(j.system,"General") && !strstr(j.data,"Open {"));
        int before=reads;
        j.reply=(Reply){.transport_ok=true,.json=decode_action(actions[i])};
        handle(&r,&j);
        assert(n->finished && root->waiting==1 && !r.answer && reads==before && r.count==3);
        assert(root->visible[5] && strstr(r.memory[5],i==4 ? "measured" : "Incomplete"));
        for (int k=1;k<=4;k++)
            assert(root->visible[k]==(i==4 ? k==1 : i!=5 && k>=3) && !r.nodes[2].visible[k]);
        free(j.system); free(j.data);
        release_reply(&j.reply);
        for (int k=1;k<=r.calls;k++) free(r.memory[k]);
    }
}

static void denied_fork_test(void) {
    Run r={.task="Survey",.guide="Test",.max_height=1,.max_nodes=5,.count=2,.limit=12};
    Node *root=r.nodes, *n=root+1;
    *n=(Node){.id=1,.height=1,.parent=root,.brief="Inspect"};
    root->waiting=1;
    const char *fork="{\"children\":[{\"question\":\"Check depth\",\"exec\":\"never\"},"
                     "{\"question\":\"Check slope\"}]}";
    Job j={.node=n,.reply={.transport_ok=true,.json=decode_action(fork)}};
    int before=reads;
    handle(&r,&j);
    release_reply(&j.reply);
    assert(r.count==2 && r.calls==1 && n->plan==1 && !n->visible[1] && !n->waiting);
    j=prompt(&r,n,11);
    assert(strstr(j.data,"Check depth") && strstr(j.data,"Check slope"));
    assert(!strstr(j.data,"never") && strstr(j.data,"height 1 visit 2"));
    free(j.data);
    free(j.system);
    j.reply=(Reply){.transport_ok=true,.json=decode_action("{\"return\":\"unknown\",\"keep\":[1]}")};
    handle(&r,&j);
    release_reply(&j.reply);
    assert(!n->plan && !root->visible[1] && !root->waiting && reads==before);
    j=prompt(&r,root,1);
    assert(!strstr(j.data,"Check depth") && strstr(j.data,"unknown"));
    free(j.data);
    free(j.system);
    free(r.memory[1]);
    free(r.memory[2]);
}

static void fold_test(void) {
    Run r={.limit=3};
    char *cmd=strdup("{\"exec\":\"read log\"}");
    Job j={.node=r.nodes,.reply={.transport_ok=true,.raw=cmd,.json=decode_action(cmd)}};
    handle(&r,&j);
    release_reply(&j.reply);
    assert(r.source[1]==r.nodes && r.nodes->visible[1]);
    assert(strstr(r.memory[1],"reading unchanged\\n[additional copies of previous line: 1999]\\n"
                              "reading unchanged \\n界\\n界\\nlast value"));
    assert(!strstr(r.memory[1],"[clipped]"));
    free(r.nodes->last);
    free(r.memory[1]);
    char literal[]="[additional copies of previous line: 1]\n"
                   "01234567890123456789012345678901234567890\n"
                   "01234567890123456789012345678901234567890\n";
    fold_lines(literal);
    assert(strlen(literal)==sizeof literal-1);

    Buffer log={0};
    for (int i=0;i<3000;i++)
        addf(&log,"界%d\n",i);
    r.calls++;
    record(&r,r.nodes,"read",log.s);
    const char *view=r.memory[2];
    assert(strlen(view)<=RECORD && strstr(view,"界0\n") && strstr(view,"界2999\n"));
    assert(strstr(view," [omitted] "));
    check_multibyte(view);
    free(r.memory[2]);
    free(log.s);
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
    r.source[1]=a;
    a->keep[1] = true;
    r.calls++;
    record(&r,b,"gauge B",scenario==2 ? "instrument case is green" : value);
    r.source[2]=b;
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
    if (argc==2 && (!strcmp(argv[1],"--fold") || !strcmp(argv[1],"--prompt") ||
                    !strcmp(argv[1],"--answer"))) {
        Run r={.task=slurp("/dev/stdin"),.count=1,.max_nodes=1};
        if (!strcmp(argv[1],"--fold")) {
            fold_lines(r.task);
            int rc=fputs(r.task,stdout);
            free(r.task);
            return rc==EOF;
        }
        Job j=prompt(&r,r.nodes,1);
        if (!strcmp(argv[1],"--prompt"))
            fputs(j.data,stdout);
        else {
            Provider p={.url=getenv("HYPERION_URL"),.model=getenv("HYPERION_MODEL"),.output_tokens=100};
            if (!p.url || !p.model)
                fail("set HYPERION_URL and HYPERION_MODEL for the synthetic server");
            curl_global_init(CURL_GLOBAL_DEFAULT);
            Reply answer=complete(&p,j.system,j.data);
            Json *out=cJSON_CreateObject();
            cJSON_AddStringToObject(out,"pred",field(answer.json,"done"));
            cJSON_AddNumberToObject(out,"input",answer.input);
            cJSON_AddNumberToObject(out,"output",answer.output);
            cJSON_AddBoolToObject(out,"ok",answer.transport_ok);
            line_json(stdout,out);
            cJSON_Delete(out);
            release_reply(&answer);
            curl_global_cleanup();
        }
        free(r.task);
        free(j.system);
        free(j.data);
        return ferror(stdout)!=0;
    }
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
    cue_test();
    passage_test();
    recall_test();
    recheck_test();
    fold_test();
    selection_test(2,0,"{\"return\":\"inference\"}",0);
    selection_test(0,1,"{\"return\":\"ok\",\"keep\":[1]}",0);
    selection_test(1,1,"{\"return\":\"ok\"}",0);
    selection_test(2,1,"{\"return\":\"ok\"}",1);
    selection_test(2,1,"{\"return\":\"ok\",\"keep\":[]}",0);
    selection_test(2,1,"{\"return\":\"ok\",\"keep\":[8]}",1);
    selection_test(2,2,"{\"return\":\"ok\"}",0);
    selection_test(2,2,"{\"return\":\"ok\",\"keep\":[2]}",2);
    review_test();
    last_visit_test();
    reserve_test();
    response_test();
    repeat_test();
    denied_fork_test();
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
