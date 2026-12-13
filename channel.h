#ifndef HYPERION_CHANNEL_H
#define HYPERION_CHANNEL_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

enum { WAVE_WIDTH = 2 };
/* A bounded FIFO. A closed channel still delivers its buffered messages. */
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t readable, writable;
    void *ring[WAVE_WIDTH];
    size_t head, used;
    bool closed;
} Channel;

void channel_init(Channel *c);
bool channel_send(Channel *c, void *message);
bool channel_receive(Channel *c, void **message);
void channel_close(Channel *c);
void channel_destroy(Channel *c);
#endif
