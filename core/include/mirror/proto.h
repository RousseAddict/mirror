// mirror wire protocol v1 constants. Spec: docs/protocol.md (this header is the source of truth).
#ifndef MIRROR_PROTO_H
#define MIRROR_PROTO_H

#define M_PROTO_VERSION 1
#define M_PORT 5959
#define M_LOCAL_PORT 5960
#define M_AGENT_PORT 5961
// Text agents (one per UIKit app) connect to this root-only port (< 1024: nobody but root can
// listen there, which authenticates mirrord to them). Loopback only.
#define M_TEXT_PORT 959
#define M_BONJOUR_TYPE "_mirror._tcp"

#define M_HDR_LEN 8
#define M_PREAUTH_MAX 4096u
#define M_POSTAUTH_MAX (1024u * 1024u)
#define M_AUTH_DEADLINE_MS 60000

enum { M_CH_CONTROL = 0, M_CH_VIDEO = 1, M_CH_INPUT = 2 };

// channel 0
enum {
    M_HELLO = 0x01, M_AUTH_START = 0x02, M_CHALLENGE = 0x03, M_PROOF = 0x04, M_PROOF_OK = 0x05,
    M_GRANTED = 0x06, M_ERROR = 0x07, M_PING = 0x08, M_PONG = 0x09, M_BYE = 0x0A,
    M_FRAME_ACK = 0x0B, M_KEYFRAME_REQ = 0x0C,
};
// channel 1
enum { M_FRAME = 0x01 };
// channel 2
enum { M_TOUCH = 0x01, M_BUTTON = 0x02, M_TEXT = 0x03, M_INTENT = 0x04 };
// M_TEXT payload: UTF-8, 1..M_TEXT_MAX bytes, typed into the host's frontmost app. Control
// characters: 0x08 = delete backward, 0x0A = return, 0x09 = tab.
#define M_TEXT_MAX 512
// Liveness: the client pings every M_PING_MS; either side drops a silent peer.
#define M_PING_MS 2000
// After user input the client pings this often for M_WARM_MS: keeps both Wi-Fi radios out of
// power-save so the next touch isn't delayed by a radio wake-up (measured on the 4S: idle-link
// RTT median ~250 ms, up to 1.8 s; 5-20 ms while traffic flows).
#define M_PING_WARM_MS 250
#define M_WARM_MS 10000
#define M_CLIENT_DEAD_MS 8000
#define M_HOST_DEAD_MS 10000

// HELLO tags
enum { T_PROTO = 1, T_NAME = 2, T_MODEL = 3, T_OS = 4, T_WANT = 5, T_HOSTID = 6, T_METHODS = 7 };
// want / method
enum { M_AUTH_TRUSTED = 1, M_AUTH_PIN = 2, M_AUTH_PASSWORD = 3 };
// host methods bitmask
enum { M_METH_TRUSTED = 1, M_METH_PIN = 2, M_METH_PASSWORD = 4 };
// AUTH_START / CHALLENGE / PROOF tags
enum { T_METHOD = 1 };
enum { T_SALT = 1, T_B = 2, T_KDF = 3, T_KDF_M = 4, T_KDF_T = 5 };
enum { T_A = 1, T_M1 = 2, T_REMEMBER = 3 };
enum { T_M2 = 1 };
// GRANTED tags
enum { T_ROLE = 1, T_TRUSTED = 2, T_WIDTH = 3, T_HEIGHT = 4, T_GHOSTID = 5 };
enum { M_ROLE_VIEW = 1, M_ROLE_CONTROL = 2 };
// ERROR tags + codes
enum { T_CODE = 1, T_RETRY = 2, T_TEXT = 3 };
enum {
    M_E_AUTH = 1, M_E_NOMETHOD = 2, M_E_WINDOW = 3, M_E_RATE = 4, M_E_UNKNOWN = 5,
    M_E_HOSTKEY = 6, M_E_DENIED = 7, M_E_PROTO = 8,
};
// PING/PONG, BYE, FRAME_ACK
enum { T_TS = 1, T_REASON = 1, T_FRAMEID = 1 };

// video codecs
enum { M_CODEC_RAW = 1, M_CODEC_ZLIB = 2, M_CODEC_JPEG = 3 };
// input
enum { M_PHASE_DOWN = 0, M_PHASE_MOVE = 1, M_PHASE_UP = 2 };
enum { M_BTN_HOME = 1, M_BTN_LOCK = 2, M_BTN_VOLUP = 3, M_BTN_VOLDOWN = 4 };
enum { M_INTENT_WAKE = 1, M_INTENT_WAKE_HOME = 2 };

// KDF
enum { M_KDF_PIN = 0, M_KDF_ARGON2ID = 1 };
#define M_ARGON2_MIN_M_KIB (16u * 1024u)
#define M_ARGON2_MIN_T 2u
#define M_PIN_WINDOW_S 120
#define M_PIN_TRIES 3

#endif
