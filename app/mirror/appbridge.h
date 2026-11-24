// C helpers for the Swift app (exposed through mirror-Bridging-Header.h).
#ifndef MIRROR_APPBRIDGE_H
#define MIRROR_APPBRIDGE_H
#include <stdint.h>
#include <CoreGraphics/CoreGraphics.h>
#include "mirror/client.h"

// Run a program from the app bundle (e.g. mirrorctl) with up to 3 args; stdout+stderr into out.
// Returns its exit status, or -1 if it couldn't be spawned (sandbox, missing file).
int mb_run(const char *path, const char *a1, const char *a2, const char *a3, char *out, int cap);
// `su root -c <command>` over a pty, answering the password prompt (vpnold's RootFix pattern).
int mb_run_as_root(const char *password, const char *command, char *out, int outlen);
int mb_port_open(int port);                 // 1 if something accepts on 127.0.0.1:port
void mb_machine(char *out, int cap);        // hw.machine, e.g. "iPhone4,1"

// ---- client session glue: runs mclient_run on a detached thread and hands frames to Swift
// img is a +1 retained CGImageRef passed as a raw pointer: Swift takes ownership
// (Unmanaged<CGImage>.fromOpaque(img).takeRetainedValue()).
typedef void (*mb_frame_fn)(void *ctx, const void *img, int w, int h);
typedef void (*mb_closed_fn)(void *ctx, const char *reason);
// Starts the receive loop for an already-connected client. Frames are throttled so the app
// never has more than one undrawn image in flight (mb_frame_done re-arms delivery).
int mb_session_start(mclient *c, void *ctx, mb_frame_fn on_frame, mb_closed_fn on_closed);
void mb_frame_done(void);
void mb_crumb(const char *s);              // launch breadcrumb (Documents/mirror-launch.log)

#endif
