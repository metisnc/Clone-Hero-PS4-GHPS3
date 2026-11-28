// GH Dongle Tester - lit le dongle USB d'une guitare Guitar Hero PS3 (12ba:0100)
// directement via sceUsbd, affiche les rapports HID bruts et les journalise
// dans /data/GH/dongle_test.log (recuperable par FTP).
//
// Objectif : valider l'acces USB et cartographier frettes / strum / whammy / tilt
// avant d'integrer la lecture dans Clone Hero PS4.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <pthread.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>
#include <orbis/VideoOut.h>
#include <orbis/UserService.h>
#include <orbis/_types/libusb.h>
#include "font8x16.h"

unsigned int sceLibcHeapExtendedAlloc = 1;
size_t sceLibcHeapSize = (size_t)-1;

int sceSystemServiceHideSplashScreen(void);

// Absente de orbis/_types/libusb.h (seulement declaree) : disposition standard libusb.
struct libusb_endpoint_descriptor {
    uint8_t  bLength;
    uint8_t  bDescriptorType;
    uint8_t  bEndpointAddress;
    uint8_t  bmAttributes;
    uint16_t wMaxPacketSize;
    uint8_t  bInterval;
    uint8_t  bRefresh;
    uint8_t  bSynchAddress;
    const unsigned char *extra;
    int      extra_length;
};

// libSceUsbd.sprx n'est pas chargee d'office pour une application : un appel direct
// plante en PRX_NOT_RESOLVED_FUNCTION. On la charge a la main et on resout chaque
// fonction avec sceKernelDlsym (signatures type libusb).
int sceSysmoduleLoadModule(uint16_t id);
#define SYSMODULE_USBD 0x00B7

static int32_t (*sceUsbdInit)(void);
static int32_t (*sceUsbdGetDeviceList)(libusb_device ***list);
static int32_t (*sceUsbdFreeDeviceList)(libusb_device **list);
static int32_t (*sceUsbdGetDeviceDescriptor)(libusb_device *dev, struct libusb_device_descriptor *desc);
static int32_t (*sceUsbdOpen)(libusb_device *dev, libusb_device_handle **h);
static void    (*sceUsbdClose)(libusb_device_handle *h);
static int32_t (*sceUsbdGetActiveConfigDescriptor)(libusb_device *dev, struct libusb_config_descriptor **cfg);
static int32_t (*sceUsbdFreeConfigDescriptor)(struct libusb_config_descriptor *cfg);
static int32_t (*sceUsbdKernelDriverActive)(libusb_device_handle *h, int32_t iface);
static int32_t (*sceUsbdDetachKernelDriver)(libusb_device_handle *h, int32_t iface);
static int32_t (*sceUsbdClaimInterface)(libusb_device_handle *h, int32_t iface);
static int32_t (*sceUsbdInterruptTransfer)(libusb_device_handle *h, unsigned char ep, unsigned char *data,
                                           int32_t len, int32_t *transferred, uint32_t timeout);
static int32_t (*sceUsbdControlTransfer)(libusb_device_handle *h, uint8_t reqType, uint8_t req, uint16_t value,
                                         uint16_t index, unsigned char *data, uint16_t len, uint32_t timeout);
static int32_t (*sceUsbdCheckConnected)(libusb_device_handle *h);

#define W 1920
#define H 1080
#define GH_VID 0x12ba
#define GH_PID 0x0100
#define REPORT_MAX 64
#define LOG_PATH "/data/GH/dongle_test.log"

// ------------------------------------------------------------------ journal
static FILE *g_log;
static uint64_t g_t0;

static uint64_t now_us(void) { return sceKernelGetProcessTime(); }

static void logf_(const char *fmt, ...) {
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(g_log, "[%8.3f] ", (double)(now_us() - g_t0) / 1e6);
    vfprintf(g_log, fmt, ap);
    fputc('\n', g_log);
    fflush(g_log);
    va_end(ap);
}

// ------------------------------------------------------------------ etat partage
#define STATUS_LINES 14
static char g_status[STATUS_LINES][120];
static int g_statusCount;
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;

static uint8_t g_report[REPORT_MAX];
static int g_reportLen;
static uint32_t g_reportCount;
static int g_readMode;            // 0 = aucun, 1 = interrupt, 2 = GET_REPORT
static int g_lastErr;

static void status(const char *fmt, ...) {
    char buf[120];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&g_mx);
    if (g_statusCount == STATUS_LINES) {
        memmove(g_status[0], g_status[1], sizeof(g_status[0]) * (STATUS_LINES - 1));
        g_statusCount--;
    }
    snprintf(g_status[g_statusCount++], sizeof g_status[0], "%s", buf);
    pthread_mutex_unlock(&g_mx);
    logf_("%s", buf);
}

// ------------------------------------------------------------------ USB
static libusb_device_handle *open_dongle(int *ifaceOut, unsigned char *epOut, int *epSizeOut) {
    libusb_device **list = NULL;
    int n = sceUsbdGetDeviceList(&list);
    if (n < 0) { status("sceUsbdGetDeviceList: erreur 0x%08x", n); return NULL; }

    libusb_device_handle *h = NULL;
    for (int i = 0; i < n; i++) {
        struct libusb_device_descriptor d;
        if (sceUsbdGetDeviceDescriptor(list[i], &d) != 0) continue;
        logf_("  peripherique USB %d : %04x:%04x", i, d.idVendor, d.idProduct);
        if (d.idVendor != GH_VID || d.idProduct != GH_PID) continue;

        int r = sceUsbdOpen(list[i], &h);
        if (r != 0 || !h) { status("Dongle trouve mais sceUsbdOpen: 0x%08x", r); h = NULL; continue; }
        status("Dongle Guitar Hero PS3 ouvert (12ba:0100)");

        *ifaceOut = 0; *epOut = 0x81; *epSizeOut = 27;
        struct libusb_config_descriptor *cfg = NULL;
        if (sceUsbdGetActiveConfigDescriptor(list[i], &cfg) == 0 && cfg) {
            for (int f = 0; f < cfg->bNumInterfaces; f++) {
                const struct libusb_interface *it = &cfg->interface[f];
                for (int a = 0; a < it->num_altsetting; a++) {
                    const struct libusb_interface_descriptor *id = &it->altsetting[a];
                    logf_("  interface %d alt %d classe 0x%02x, %d endpoints",
                          id->bInterfaceNumber, id->bAlternateSetting, id->bInterfaceClass, id->bNumEndpoints);
                    for (int e = 0; e < id->bNumEndpoints; e++) {
                        const struct libusb_endpoint_descriptor *ep = &id->endpoint[e];
                        logf_("    endpoint 0x%02x attr 0x%02x taille %d",
                              ep->bEndpointAddress, ep->bmAttributes, ep->wMaxPacketSize);
                        if ((ep->bEndpointAddress & 0x80) && (ep->bmAttributes & 3) == 3) {
                            *ifaceOut = id->bInterfaceNumber;
                            *epOut = ep->bEndpointAddress;
                            *epSizeOut = ep->wMaxPacketSize;
                        }
                    }
                }
            }
            sceUsbdFreeConfigDescriptor(cfg);
        } else {
            status("Descripteur de config illisible, valeurs par defaut");
        }
        break;
    }
    sceUsbdFreeDeviceList(list);
    return h;
}

// Charge libSceUsbd et resout ses fonctions. Renvoie 1 si tout est disponible.
static int usbd_load(void) {
    int r = sceSysmoduleLoadModule(SYSMODULE_USBD);
    status("sceSysmoduleLoadModule(USBD) : 0x%08x", r);

    static const char *paths[] = {
        "libSceUsbd.sprx",
        "/system/common/lib/libSceUsbd.sprx",
        "/system/priv/lib/libSceUsbd.sprx",
    };
    int handle = -1;
    for (unsigned i = 0; i < sizeof paths / sizeof paths[0] && handle < 0; i++) {
        int res = 0;
        handle = sceKernelLoadStartModule(paths[i], 0, NULL, 0, NULL, &res);
        status("LoadStartModule(%s) : 0x%08x", paths[i], handle);
    }
    if (handle < 0) return 0;

    int ok = 1;
#define RESOLVE(fn)                                                         \
    do {                                                                    \
        int e = sceKernelDlsym(handle, #fn, (void **)&fn);                  \
        if (e != 0 || !fn) { status("Fonction absente : %s (0x%08x)", #fn, e); ok = 0; } \
    } while (0)
    RESOLVE(sceUsbdInit);
    RESOLVE(sceUsbdGetDeviceList);
    RESOLVE(sceUsbdFreeDeviceList);
    RESOLVE(sceUsbdGetDeviceDescriptor);
    RESOLVE(sceUsbdOpen);
    RESOLVE(sceUsbdClose);
    RESOLVE(sceUsbdGetActiveConfigDescriptor);
    RESOLVE(sceUsbdFreeConfigDescriptor);
    RESOLVE(sceUsbdKernelDriverActive);
    RESOLVE(sceUsbdDetachKernelDriver);
    RESOLVE(sceUsbdClaimInterface);
    RESOLVE(sceUsbdInterruptTransfer);
    RESOLVE(sceUsbdControlTransfer);
    RESOLVE(sceUsbdCheckConnected);
#undef RESOLVE
    if (ok) status("libSceUsbd chargee, toutes les fonctions resolues");
    return ok;
}

static void *usb_thread(void *arg) {
    (void)arg;
    if (!usbd_load()) {
        status("echec : impossible d'utiliser libSceUsbd - test arrete");
        return NULL;
    }
    int r = sceUsbdInit();
    status("sceUsbdInit: 0x%08x", r);

    for (;;) {
        int iface = 0, epSize = 27;
        unsigned char ep = 0x81;
        libusb_device_handle *h = open_dongle(&iface, &ep, &epSize);
        if (!h) {
            status("Dongle 12ba:0100 introuvable - nouvel essai dans 2 s");
            sceKernelUsleep(2000000);
            continue;
        }
        if (epSize <= 0 || epSize > REPORT_MAX) epSize = REPORT_MAX;
        status("Interface %d, endpoint 0x%02x, taille %d", iface, ep, epSize);

        r = sceUsbdKernelDriverActive(h, iface);
        status("Pilote systeme actif sur l'interface : %d", r);
        if (r == 1) {
            r = sceUsbdDetachKernelDriver(h, iface);
            status("Detachement du pilote systeme : 0x%08x", r);
        }
        r = sceUsbdClaimInterface(h, iface);
        status("Prise de l'interface : 0x%08x", r);

        uint8_t prev[REPORT_MAX] = {0};
        int prevLen = -1, fails = 0, mode = 1;
        for (;;) {
            uint8_t buf[REPORT_MAX];
            int got = 0;
            if (mode == 1) {
                r = sceUsbdInterruptTransfer(h, ep, buf, epSize, &got, 100);
                if (r != 0 && r != -7 /* timeout */) {
                    if (++fails == 20) {
                        status("Lecture interrupt en echec (0x%08x) -> essai GET_REPORT", r);
                        mode = 2; fails = 0;
                    }
                }
            } else {
                // HID GET_REPORT (Input, ID 0) sur le canal de controle
                r = sceUsbdControlTransfer(h, 0xA1, 0x01, 0x0100, (uint16_t)iface, buf, (uint16_t)epSize, 100);
                got = r > 0 ? r : 0;
                if (r < 0 && ++fails == 50) status("GET_REPORT en echec aussi : 0x%08x", r);
                sceKernelUsleep(4000);
            }
            if (got > 0) {
                fails = 0;
                pthread_mutex_lock(&g_mx);
                memcpy(g_report, buf, got);
                g_reportLen = got;
                g_reportCount++;
                g_readMode = mode;
                pthread_mutex_unlock(&g_mx);
                if (got != prevLen || memcmp(buf, prev, got) != 0) {
                    char hex[REPORT_MAX * 3 + 1];
                    for (int i = 0; i < got; i++) sprintf(hex + i * 3, "%02x ", buf[i]);
                    logf_("RAPPORT %s", hex);
                    memcpy(prev, buf, got);
                    prevLen = got;
                }
            } else {
                g_lastErr = r;
            }
            if (sceUsbdCheckConnected(h) != 0 && fails > 0) {
                status("Dongle deconnecte");
                break;
            }
        }
        sceUsbdClose(h);
        sceKernelUsleep(1000000);
    }
    return NULL;
}

// ------------------------------------------------------------------ video
static int g_video;
static OrbisKernelEqueue g_flipQ;
static uint32_t *g_fb[2];
static uint32_t *g_work;
static int g_cur, g_frameId = 1;

static int video_init(void) {
    g_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (g_video < 0) return 0;
    if (sceKernelCreateEqueue(&g_flipQ, "flip") < 0) return 0;
    sceVideoOutAddFlipEvent(g_flipQ, g_video, 0);
    size_t fbBytes = (size_t)W * H * 4;
    size_t total = ((2 * fbBytes + 0x1FFFFF) / 0x200000) * 0x200000;
    off_t off = 0;
    void *mem = NULL;
    if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), total, 0x200000, 3, &off) < 0) return 0;
    if (sceKernelMapDirectMemory(&mem, total, 0x33, 0, off, 0x200000) < 0) return 0;
    g_fb[0] = (uint32_t *)mem;
    g_fb[1] = (uint32_t *)((char *)mem + fbBytes);
    g_work = (uint32_t *)malloc(fbBytes);
    if (!g_work) return 0;
    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, W, H, W);
    if (sceVideoOutRegisterBuffers(g_video, 0, (void **)g_fb, 2, &attr) != 0) return 0;
    sceVideoOutSetFlipRate(g_video, 0);
    return 1;
}

static void flip(void) {
    memcpy(g_fb[g_cur], g_work, (size_t)W * H * 4);
    __asm__ volatile("sfence" ::: "memory");
    sceVideoOutSubmitFlip(g_video, g_cur, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_frameId);
    OrbisKernelEvent evt;
    int cnt = 0;
    unsigned int timeout = 25000;
    sceKernelWaitEqueue(g_flipQ, &evt, 1, &cnt, &timeout);
    g_frameId++;
    g_cur ^= 1;
}

static void fill(int x, int y, int w, int h, uint32_t c) {
    for (int j = y; j < y + h && j < H; j++)
        for (int i = x; i < x + w && i < W; i++) g_work[j * W + i] = c;
}

static void text(int x, int y, int scale, uint32_t c, const char *s) {
    for (; *s; s++, x += 8 * scale) {
        const uint8_t *g = g_font8x16[(uint8_t)*s];
        for (int row = 0; row < 16; row++)
            for (int col = 0; col < 8; col++)
                if (g[row] & (0x80 >> col)) fill(x + col * scale, y + row * scale, scale, scale, c);
    }
}

static void textf(int x, int y, int scale, uint32_t c, const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    text(x, y, scale, c, buf);
}

#define WHITE  0xFFFFFFFF
#define GREY   0xFF8090A0
#define YELLOW 0xFFFFD040
#define GREEN  0xFF40E070
#define RED    0xFFFF5050

int main(void) {
    OrbisUserServiceInitializeParams up;
    up.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&up);

    mkdir("/data/GH", 0777);
    g_log = fopen(LOG_PATH, "w");
    g_t0 = now_us();
    logf_("GH Dongle Tester demarre");

    if (!video_init()) { logf_("video_init a echoue"); for (;;) sceKernelUsleep(1000000); }
    sceSystemServiceHideSplashScreen();

    pthread_t th;
    pthread_create(&th, NULL, usb_thread, NULL);

    uint8_t prev[REPORT_MAX] = {0};
    uint32_t changedAt[REPORT_MAX] = {0};
    uint32_t frame = 0;

    for (;; frame++) {
        fill(0, 0, W, H, 0xFF101820);
        text(80, 50, 4, YELLOW, "GH DONGLE TESTER - guitare PS3 (12ba:0100)");
        text(80, 130, 2, GREY, "Journal : /data/GH/dongle_test.log   |   Bouton PS pour quitter");

        text(80, 190, 2, WHITE, "Appuie dans l'ordre, une touche a la fois, ~2 s chacune :");
        text(80, 230, 2, GREEN,
             "VERT, ROUGE, JAUNE, BLEU, ORANGE, STRUM HAUT, STRUM BAS, WHAMMY (a fond),");
        text(80, 266, 2, GREEN,
             "LEVER LA GUITARE (tilt), SELECT/STAR POWER, START, BOUTON PS (au centre)");

        uint8_t rep[REPORT_MAX];
        int len, mode, err;
        uint32_t count;
        char lines[STATUS_LINES][120];
        int nlines;
        pthread_mutex_lock(&g_mx);
        memcpy(rep, g_report, sizeof rep);
        len = g_reportLen; count = g_reportCount; mode = g_readMode; err = g_lastErr;
        nlines = g_statusCount;
        memcpy(lines, g_status, sizeof lines);
        pthread_mutex_unlock(&g_mx);

        textf(80, 340, 3, WHITE, "Rapports recus : %u   (mode : %s, longueur %d, derniere erreur 0x%08x)",
              count, mode == 1 ? "interrupt" : mode == 2 ? "GET_REPORT" : "-", len, err);

        // Octets du rapport : surlignes en jaune pendant ~1 s apres un changement
        for (int i = 0; i < len && i < 32; i++) {
            if (rep[i] != prev[i]) { changedAt[i] = frame; prev[i] = rep[i]; }
            int col = i % 16, row = i / 16;
            int x = 80 + col * 110, y = 420 + row * 120;
            uint32_t c = (frame - changedAt[i] < 60 && changedAt[i]) ? YELLOW : WHITE;
            textf(x, y, 2, GREY, "%2d", i);
            textf(x, y + 36, 3, c, "%02x", rep[i]);
        }

        for (int i = 0; i < nlines; i++)
            text(80, 680 + i * 26, 2, strstr(lines[i], "echec") || strstr(lines[i], "introuvable") ? RED : GREY,
                 lines[i]);

        flip();
    }
    return 0;
}
