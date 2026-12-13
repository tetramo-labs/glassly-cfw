/* The retained scene that the NIMO and MemoMind runtimes run (../../nimo/runtime/portable), drawn into the Halliday
 * page. It calls no firmware: the owner supplies memory, the clock and the pan, so the host test runs this code. */
#ifndef SCENE_PORT_H
#define SCENE_PORT_H
#include "frame_decode.h"
#include "scene_session.h"

#define SCENE_STRIDE (GLF_W / 2u)
#define SCENE_SHADOW_BYTES (SCENE_STRIDE * GLF_H)
/* A cache reply travels to the phone as hex inside a status JSON, so a MISSING reply lists at most 27 ids at a time. */
#define SCENE_REPLY_MAX 120u
/* The scene may take SCENE_BUDGET from the heap and must leave SCENE_HEADROOM of it free for the stock firmware. */
#define SCENE_BUDGET (640u * 1024u)
#define SCENE_HEADROOM (256u * 1024u)

/* status of a batch: every message ran, or why it stopped at message `done`. */
enum { SCENE_RAN = 0, SCENE_MALFORMED = 1, SCENE_NO_LEASE = 2, SCENE_REFUSED = 3, SCENE_TRUNCATED = 4 };

struct scene_os {
    void *user;
    void *(*allocate)(void *, size_t);
    void (*deallocate)(void *, void *);
    uint32_t (*free_bytes)(void *);
    uint32_t (*now_ms)(void *);
    /* The page changed and should reach the panel. */
    void (*show)(void *);
    /* The animations of the SHOW that carried this tag have ended. */
    void (*settled)(void *, uint16_t);
};

struct scene_port {
    mm_scene_session session;
    struct scene_os os;
    struct glf_page page;
    /* Gray4, even x in the high nibble: the canvas the scene core draws. */
    uint8_t *shadow;
    /* Cleared by the owner when it no longer holds the page; the next pump then drops the retained scene. */
    uint8_t live;
    uint8_t whole;
};

struct scene_result { unsigned done; int status; unsigned reply_len; uint8_t reply[SCENE_REPLY_MAX]; };

/* p is zeroed storage the caller keeps until scene_close. Clears the page. Returns -1 when memory is short. */
int scene_open(struct scene_port *p, const struct scene_os *os, const struct glf_page *page);
void scene_close(struct scene_port *p);
/* Runs `count` length-prefixed messages in order and stops at the first one that is not applied. */
void scene_run(struct scene_port *p, const uint8_t *messages, unsigned bytes, unsigned count, struct scene_result *r);
/* Advances animations; the owner calls it every few milliseconds while scene_animating. */
void scene_pump(struct scene_port *p);
int scene_animating(const struct scene_port *p);
#endif
