// Bonjour advertisement of _mirror._tcp with TXT v=1, id=<host id>. Removed on shutdown so
// the kill switch's "not advertised" check (G5) passes.
#include "platform.h"
#include <dns_sd.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <string.h>
#include <sys/select.h>

static DNSServiceRef g_ref;
static pthread_t g_thr;
static volatile int g_run;

static void reg_cb(DNSServiceRef r, DNSServiceFlags f, DNSServiceErrorType e, const char *name,
                   const char *type, const char *domain, void *ctx) {
    (void)r; (void)f; (void)type; (void)domain; (void)ctx;
    mlog("bonjour: %s as \"%s\"", e == kDNSServiceErr_NoError ? "registered" : "registration error", name);
}

// Poll with a timeout so bj_unregister can stop us before deallocating the ref.
static void *pump(void *a) {
    (void)a;
    int fd = DNSServiceRefSockFD(g_ref);
    while (g_run) {
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(fd, &rs);
        struct timeval tv = {0, 500000};
        if (select(fd + 1, &rs, NULL, NULL, &tv) > 0 && g_run)
            if (DNSServiceProcessResult(g_ref) != kDNSServiceErr_NoError) break;
    }
    return NULL;
}

int bj_register(const char *name, const char *host_id, int port) {
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    TXTRecordSetValue(&txt, "v", 1, "1");
    TXTRecordSetValue(&txt, "id", (uint8_t)strlen(host_id), host_id);
    DNSServiceErrorType e = DNSServiceRegister(&g_ref, 0, 0, name, "_mirror._tcp", NULL, NULL, htons((uint16_t)port),
                                               TXTRecordGetLength(&txt), TXTRecordGetBytesPtr(&txt), reg_cb, NULL);
    TXTRecordDeallocate(&txt);
    if (e != kDNSServiceErr_NoError) { mlog("bonjour: DNSServiceRegister failed %d", e); g_ref = NULL; return -1; }
    g_run = 1;
    pthread_create(&g_thr, NULL, pump, NULL);
    return 0;
}

void bj_unregister(void) {
    if (!g_ref) return;
    g_run = 0;
    pthread_join(g_thr, NULL);
    DNSServiceRefDeallocate(g_ref);  // sends the goodbye packet
    g_ref = NULL;
}
