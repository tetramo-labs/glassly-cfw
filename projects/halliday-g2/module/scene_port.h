#ifndef SCENE_PORT_H
#define SCENE_PORT_H
#include "frame_decode.h"
#include "scene_session.h"

#define SCENE_STRIDE (GLF_W / 2u)
#define SCENE_SHADOW_BYTES (SCENE_STRIDE * GLF_H)
#define SCENE_REPLY_MAX 120u
#define SCENE_BUDGET (640u * 1024u)
#define SCENE_HEADROOM (256u * 1024u)

enum { SCENE_RAN = 0, SCENE_MALFORMED = 1, SCENE_NO_LEASE = 2, SCENE_REFUSED = 3, SCENE_TRUNCATED = 4 };

struct scene_os {
    void *user;
    void *(*allocate)(void *, size_t);
    void (*deallocate)(void *, void *);
    uint32_t (*free_bytes)(void *);
    uint32_t (*now_ms)(void *);
    void (*show)(void *);
    void (*settled)(void *, uint16_t);
};

struct scene_port {
    mm_scene_session session;
    struct scene_os os;
    struct glf_page page;
    uint8_t *shadow;
    uint8_t live;
    uint8_t whole;
};

struct scene_result { unsigned done; int status; unsigned reply_len; uint8_t reply[SCENE_REPLY_MAX]; };

int scene_open(struct scene_port *p, const struct scene_os *os, const struct glf_page *page);
void scene_close(struct scene_port *p);
void scene_run(struct scene_port *p, const uint8_t *messages, unsigned bytes, unsigned count, struct scene_result *r);
void scene_pump(struct scene_port *p);
int scene_animating(const struct scene_port *p);
#endif
