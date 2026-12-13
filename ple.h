#ifndef PLE_H
#define PLE_H
#include "hyperion.h"
#include "channel.h"

typedef struct Session Session;
void emit(Session *, Json *frame);
Json *request(Session *, Json *frame);
void solve(Session *, Json *task, const atomic_bool *cancel);
char *mcp(Session *, Json *servers, Json *action);
#endif
