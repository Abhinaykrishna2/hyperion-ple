#include "channel.h"
#include "hyperion.h"

void channel_init(Channel *c) {
    *c = (Channel){0};
    if (pthread_mutex_init(&c->lock, NULL) || pthread_cond_init(&c->readable, NULL) ||
        pthread_cond_init(&c->writable, NULL))
        fail("cannot initialize channel");
}
bool channel_send(Channel *c, void *message) {
    pthread_mutex_lock(&c->lock);
    while (!c->closed && c->used == WAVE_WIDTH)
        pthread_cond_wait(&c->writable, &c->lock);
    bool open = !c->closed;
    if (open) {
        c->ring[(c->head + c->used) % WAVE_WIDTH] = message;
        c->used++;
        pthread_cond_signal(&c->readable);
    }
    pthread_mutex_unlock(&c->lock);
    return open;
}
bool channel_receive(Channel *c, void **message) {
    pthread_mutex_lock(&c->lock);
    while (!c->closed && !c->used)
        pthread_cond_wait(&c->readable, &c->lock);
    bool ready = c->used > 0;
    if (ready) {
        *message = c->ring[c->head];
        c->head = (c->head + 1) % WAVE_WIDTH;
        c->used--;
        pthread_cond_signal(&c->writable);
    }
    pthread_mutex_unlock(&c->lock);
    return ready;
}
void channel_close(Channel *c) {
    pthread_mutex_lock(&c->lock);
    c->closed = true;
    pthread_cond_broadcast(&c->readable);
    pthread_cond_broadcast(&c->writable);
    pthread_mutex_unlock(&c->lock);
}
void channel_destroy(Channel *c) {
    pthread_cond_destroy(&c->readable);
    pthread_cond_destroy(&c->writable);
    pthread_mutex_destroy(&c->lock);
}
