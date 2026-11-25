// mirrord platform layer: capture, input, wake, Bonjour, agent link. Backends are picked at
// runtime from kCFCoreFoundationVersionNumber (measured rules: docs/spikes/, CLAUDE.md).
#ifndef MIRRORD_PLATFORM_H
#define MIRRORD_PLATFORM_H
#include <stdint.h>
#include <stddef.h>

extern int g_ios6;   // iOS ≤ 6 (CF < 800): global surface, HID direct from the daemon
void mlog(const char *fmt, ...);

// capture.c
int cap_init(int *w, int *h);                          // detects panel size, allocates surface
int cap_grab(const uint8_t **px, size_t *stride, int *black);
void cap_free(void);

// input.c
int in_init(const char *agent_token_path);             // iOS ≥ 7: listens for the SpringBoard agent
void in_touch(int phase, double x, double y);
void in_button(int code);
void in_intent(int code);
void in_wake(void);
int in_agent_connected(void);
int in_front_pid(void);                                 // > 0 app, 0 home screen, -1 unknown

// text.c: typing into the frontmost app through the in-app agents
int tx_init(void);
void tx_text(const uint8_t *p, uint32_t n);
void tx_shutdown(void);
void in_shutdown(void);

// bonjour.c
int bj_register(const char *name, const char *host_id, int port);
void bj_unregister(void);

#endif
