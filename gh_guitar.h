// ==============================================================================
// gh_guitar.h - Guitares Guitar Hero PS3 (dongle USB 12ba:0100) pour Clone Hero PS4
//
// Le service manettes de la PS4 refuse ces dongles ("unknown device") : ils ne sont
// pas visibles via scePad. On les lit donc directement avec libSceUsbd :
//   - la bibliotheque n'est pas chargee d'office pour une appli -> chargement manuel
//     + resolution des fonctions par sceKernelDlsym ;
//   - on detache le pilote HID systeme puis on lit l'endpoint interrupt IN.
//
// Le decodage est pilote par une table (octet + masque par commande). Les valeurs
// par defaut viennent d'une guitare Warriors of Rock PS3 relevee avec
// tools/dongle_tester ; elles sont communes aux guitares GH PS3 (GH3, World Tour,
// GH5, Band Hero, WoR) et aux guitares maison qui les imitent. Chaque entree peut
// etre surchargee dans /data/GH/guitar.ini (voir ghGuitarLoadConfig).
// ==============================================================================
#ifndef GH_GUITAR_H
#define GH_GUITAR_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <atomic>
#include <algorithm>
#include <orbis/libkernel.h>
#include <orbis/_types/libusb.h>

extern "C" int sceSysmoduleLoadModule(uint16_t id);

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
    const unsigned char* extra;
    int      extra_length;
};

// ------------------------------------------------------------------ etat public
enum {
    GH_BTN_SELECT = 1 << 0,  // Star Power
    GH_BTN_START  = 1 << 1,
    GH_BTN_PS     = 1 << 2,
};
enum {
    GH_HAT_NONE = 0, GH_HAT_UP, GH_HAT_DOWN, GH_HAT_LEFT, GH_HAT_RIGHT
};

struct GhGuitarState {
    bool    connected;
    int     frets;     // bit 0..4 = vert, rouge, jaune, bleu, orange
    int     buttons;   // GH_BTN_*
    int     hat;       // GH_HAT_* (strum = haut / bas)
    float   whammy;    // 0 (repos) .. 1 (enfonce)
    int     tiltRaw;   // valeur brute de l'accelerometre
    bool    tilted;    // tilt au-dela du seuil (Star Power)
};

// ------------------------------------------------------------------ configuration
struct GhBit { int byte; int mask; };

struct GhGuitarConfig {
    uint16_t vid[4], pid[4];
    int      numIds;
    GhBit    fret[5];
    GhBit    select, start, ps;
    int      hatByte;
    int      whammyByte;       // 0x80 = repos .. 0xff = a fond
    int      tiltByteLo;       // accelerometre 10 bits little-endian (lo, lo+1)
    int      tiltRest;         // valeur au repos ; -1 = apprise a la connexion
    int      tiltThreshold;    // ecart declenchant le Star Power
    int      tiltDirection;    // +1, -1 ou 0 (= dans les deux sens)
};

static GhGuitarConfig g_ghCfg = {
    {0x12ba}, {0x0100}, 1,
    {{0, 0x02}, {0, 0x04}, {0, 0x01}, {0, 0x08}, {0, 0x10}},
    {1, 0x01}, {1, 0x02}, {1, 0x10},
    2, 5, 19,
    -1, 80, 0,
};

static bool ghParseBit(const char* v, GhBit& out) {
    // format "octet:masque" en hexadecimal, ex. "0:02"
    unsigned b = 0, m = 0;
    if (sscanf(v, "%x:%x", &b, &m) != 2 || b >= 64 || m == 0 || m > 0xff) return false;
    out.byte = (int)b; out.mask = (int)m;
    return true;
}

// /data/GH/guitar.ini (facultatif), une cle par ligne :
//   device=12ba:0100          (ajoute un identifiant USB, 4 max)
//   green=0:02 red=0:04 yellow=0:01 blue=0:08 orange=0:10
//   select=1:01 start=1:02 ps=1:10
//   hat_byte=2 whammy_byte=5 tilt_byte=19
//   tilt_rest=470 tilt_threshold=80 tilt_direction=-1
static void ghGuitarLoadConfig() {
    FILE* f = fopen("/data/GH/guitar.ini", "rb");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof line, f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char* k = line; char* v = eq + 1;
        while (*k == ' ' || *k == '\t') k++;
        for (char* e = k + strlen(k); e > k && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        v[strcspn(v, "\r\n")] = 0;
        static const char* fretKeys[5] = {"green", "red", "yellow", "blue", "orange"};
        bool done = false;
        for (int i = 0; i < 5 && !done; i++)
            if (!strcmp(k, fretKeys[i])) { ghParseBit(v, g_ghCfg.fret[i]); done = true; }
        if (done) continue;
        if (!strcmp(k, "select")) ghParseBit(v, g_ghCfg.select);
        else if (!strcmp(k, "start")) ghParseBit(v, g_ghCfg.start);
        else if (!strcmp(k, "ps")) ghParseBit(v, g_ghCfg.ps);
        else if (!strcmp(k, "hat_byte")) g_ghCfg.hatByte = atoi(v);
        else if (!strcmp(k, "whammy_byte")) g_ghCfg.whammyByte = atoi(v);
        else if (!strcmp(k, "tilt_byte")) g_ghCfg.tiltByteLo = atoi(v);
        else if (!strcmp(k, "tilt_rest")) g_ghCfg.tiltRest = atoi(v);
        else if (!strcmp(k, "tilt_threshold")) g_ghCfg.tiltThreshold = atoi(v);
        else if (!strcmp(k, "tilt_direction")) g_ghCfg.tiltDirection = atoi(v);
        else if (!strcmp(k, "device") && g_ghCfg.numIds < 4) {
            unsigned vv = 0, pp = 0;
            if (sscanf(v, "%x:%x", &vv, &pp) == 2) {
                g_ghCfg.vid[g_ghCfg.numIds] = (uint16_t)vv;
                g_ghCfg.pid[g_ghCfg.numIds] = (uint16_t)pp;
                g_ghCfg.numIds++;
            }
        }
    }
    fclose(f);
    // Valeurs du fichier bornees : un index negatif lisait hors du rapport, un seuil <= 0 rendait
    // la guitare "toujours inclinee".
    g_ghCfg.hatByte = std::clamp(g_ghCfg.hatByte, 0, 63);
    g_ghCfg.whammyByte = std::clamp(g_ghCfg.whammyByte, 0, 63);
    g_ghCfg.tiltByteLo = std::clamp(g_ghCfg.tiltByteLo, 0, 62);
    g_ghCfg.tiltThreshold = std::clamp(g_ghCfg.tiltThreshold, 5, 500);
}

// ------------------------------------------------------------------ libSceUsbd
static int32_t (*ghUsbdInit)(void);
static int32_t (*ghUsbdGetDeviceList)(libusb_device*** list);
static int32_t (*ghUsbdFreeDeviceList)(libusb_device** list);
static int32_t (*ghUsbdGetDeviceDescriptor)(libusb_device* dev, struct libusb_device_descriptor* desc);
static int32_t (*ghUsbdOpen)(libusb_device* dev, libusb_device_handle** h);
static void    (*ghUsbdClose)(libusb_device_handle* h);
static int32_t (*ghUsbdGetActiveConfigDescriptor)(libusb_device* dev, struct libusb_config_descriptor** cfg);
static int32_t (*ghUsbdFreeConfigDescriptor)(struct libusb_config_descriptor* cfg);
static int32_t (*ghUsbdKernelDriverActive)(libusb_device_handle* h, int32_t iface);
static int32_t (*ghUsbdDetachKernelDriver)(libusb_device_handle* h, int32_t iface);
static int32_t (*ghUsbdClaimInterface)(libusb_device_handle* h, int32_t iface);
static int32_t (*ghUsbdInterruptTransfer)(libusb_device_handle* h, unsigned char ep, unsigned char* data,
                                          int32_t len, int32_t* transferred, uint32_t timeout);

static bool ghUsbdLoad() {
    sceSysmoduleLoadModule(0x00B7); // ORBIS_SYSMODULE_USBD
    int res = 0;
    int handle = sceKernelLoadStartModule("libSceUsbd.sprx", 0, NULL, 0, NULL, &res);
    if (handle < 0) handle = sceKernelLoadStartModule("/system/common/lib/libSceUsbd.sprx", 0, NULL, 0, NULL, &res);
    if (handle < 0) return false;
    bool ok = true;
#define GH_RESOLVE(var, sym) \
    if (sceKernelDlsym(handle, sym, (void**)&var) != 0 || !var) ok = false
    GH_RESOLVE(ghUsbdInit, "sceUsbdInit");
    GH_RESOLVE(ghUsbdGetDeviceList, "sceUsbdGetDeviceList");
    GH_RESOLVE(ghUsbdFreeDeviceList, "sceUsbdFreeDeviceList");
    GH_RESOLVE(ghUsbdGetDeviceDescriptor, "sceUsbdGetDeviceDescriptor");
    GH_RESOLVE(ghUsbdOpen, "sceUsbdOpen");
    GH_RESOLVE(ghUsbdClose, "sceUsbdClose");
    GH_RESOLVE(ghUsbdGetActiveConfigDescriptor, "sceUsbdGetActiveConfigDescriptor");
    GH_RESOLVE(ghUsbdFreeConfigDescriptor, "sceUsbdFreeConfigDescriptor");
    GH_RESOLVE(ghUsbdKernelDriverActive, "sceUsbdKernelDriverActive");
    GH_RESOLVE(ghUsbdDetachKernelDriver, "sceUsbdDetachKernelDriver");
    GH_RESOLVE(ghUsbdClaimInterface, "sceUsbdClaimInterface");
    GH_RESOLVE(ghUsbdInterruptTransfer, "sceUsbdInterruptTransfer");
#undef GH_RESOLVE
    return ok && ghUsbdInit() == 0;
}

// ------------------------------------------------------------------ decodage
static std::atomic<bool>     g_ghConnected{false};
static std::atomic<int>      g_ghFrets{0}, g_ghButtons{0}, g_ghHat{GH_HAT_NONE}, g_ghTiltRaw{0};
static std::atomic<float>    g_ghWhammy{0.0f};
static std::atomic<int>      g_ghTiltRest{-1};
static std::atomic<uint32_t> g_ghReports{0};
static std::atomic<uint32_t> g_ghStrumCount{0}; // +1 a chaque coup de mediator (haut ou bas)
static std::atomic<uint32_t> g_ghStrumLastDir{0}; // direction du dernier coup : 1 haut, 2 bas (journal)

static inline bool ghBit(const uint8_t* r, int len, GhBit b) {
    return b.byte < len && (r[b.byte] & b.mask) == b.mask;
}

static int ghDecodeHat(int v) {
    switch (v & 0x0f) {
        case 0: case 1: case 7: return GH_HAT_UP;     // haut (+ diagonales)
        case 3: case 4: case 5: return GH_HAT_DOWN;   // bas (+ diagonales)
        case 2: return GH_HAT_RIGHT;
        case 6: return GH_HAT_LEFT;
        default: return GH_HAT_NONE;                  // 0x0f = repos
    }
}

static void ghDecode(const uint8_t* r, int len) {
    const GhGuitarConfig& c = g_ghCfg;
    int frets = 0;
    for (int i = 0; i < 5; i++) if (ghBit(r, len, c.fret[i])) frets |= 1 << i;
    int btn = 0;
    if (ghBit(r, len, c.select)) btn |= GH_BTN_SELECT;
    if (ghBit(r, len, c.start))  btn |= GH_BTN_START;
    if (ghBit(r, len, c.ps))     btn |= GH_BTN_PS;
    g_ghFrets.store(frets);
    g_ghButtons.store(btn);
    int hat = c.hatByte < len ? ghDecodeHat(r[c.hatByte]) : GH_HAT_NONE;
    // Compteur de coups de mediator : le jeu lit l'etat toutes les ~10,7 ms alors que le dongle
    // envoie un rapport toutes les ~8 ms ; un strum tres bref peut tomber entre deux lectures.
    // On compte donc chaque nouvelle pression haut/bas ici, au rythme du dongle.
    static int s_prevHat = GH_HAT_NONE;
    if ((hat == GH_HAT_UP || hat == GH_HAT_DOWN) && hat != s_prevHat) {
        g_ghStrumLastDir.store(hat == GH_HAT_UP ? 1 : 2);
        g_ghStrumCount.fetch_add(1);
    }
    s_prevHat = hat;
    g_ghHat.store(hat);
    if (c.whammyByte < len) {
        int w = (int)r[c.whammyByte] - 0x80;
        g_ghWhammy.store(w <= 6 ? 0.0f : (float)w / 127.0f);
    }
    if (c.tiltByteLo + 1 < len)
        g_ghTiltRaw.store((int)r[c.tiltByteLo] | ((int)(r[c.tiltByteLo + 1] & 0x03) << 8));
    g_ghReports.fetch_add(1);
}

static libusb_device_handle* ghOpen(unsigned char* ep, int* epSize, int* iface) {
    libusb_device** list = NULL;
    int n = ghUsbdGetDeviceList(&list);
    if (n < 0) return NULL;
    libusb_device_handle* h = NULL;
    for (int i = 0; i < n && !h; i++) {
        struct libusb_device_descriptor d;
        if (ghUsbdGetDeviceDescriptor(list[i], &d) != 0) continue;
        bool known = false;
        for (int k = 0; k < g_ghCfg.numIds; k++)
            if (d.idVendor == g_ghCfg.vid[k] && d.idProduct == g_ghCfg.pid[k]) known = true;
        if (!known || ghUsbdOpen(list[i], &h) != 0) { h = NULL; continue; }

        *ep = 0x81; *epSize = 27; *iface = 0;
        struct libusb_config_descriptor* cfg = NULL;
        if (ghUsbdGetActiveConfigDescriptor(list[i], &cfg) == 0 && cfg) {
            for (int f = 0; f < cfg->bNumInterfaces; f++) {
                const libusb_interface& it = cfg->interface[f];
                for (int a = 0; a < it.num_altsetting; a++) {
                    const libusb_interface_descriptor& id = it.altsetting[a];
                    for (int e = 0; e < id.bNumEndpoints; e++) {
                        const libusb_endpoint_descriptor& epd = id.endpoint[e];
                        if ((epd.bEndpointAddress & 0x80) && (epd.bmAttributes & 3) == 3) {
                            *ep = epd.bEndpointAddress;
                            *epSize = epd.wMaxPacketSize;
                            *iface = id.bInterfaceNumber;
                        }
                    }
                }
            }
            ghUsbdFreeConfigDescriptor(cfg);
        }
    }
    ghUsbdFreeDeviceList(list);
    return h;
}

static void* ghGuitarThread(void*) {
    if (!ghUsbdLoad()) return nullptr;
    for (;;) {
        unsigned char ep; int epSize, iface;
        libusb_device_handle* h = ghOpen(&ep, &epSize, &iface);
        if (!h) { sceKernelUsleep(2000000); continue; }
        if (epSize <= 0 || epSize > 64) epSize = 64;
        if (ghUsbdKernelDriverActive(h, iface) == 1) ghUsbdDetachKernelDriver(h, iface);
        if (ghUsbdClaimInterface(h, iface) != 0) { ghUsbdClose(h); sceKernelUsleep(2000000); continue; }

        g_ghTiltRest.store(g_ghCfg.tiltRest);
        g_ghConnected.store(true);
        int fails = 0;
        long restSum = 0; int restN = 0;
        while (fails < 50) {
            uint8_t buf[64];
            int got = 0;
            int r = ghUsbdInterruptTransfer(h, ep, buf, epSize, &got, 100);
            if (r == 0 && got > 0) {
                fails = 0;
                ghDecode(buf, got);
                // Pas de tilt_rest configure : moyenne des 64 premiers rapports (guitare tenue normalement)
                if (g_ghTiltRest.load() < 0) {
                    restSum += g_ghTiltRaw.load();
                    if (++restN == 64) g_ghTiltRest.store((int)(restSum / restN));
                }
            } else if (r != -7) { // -7 = timeout : aucune touche, normal
                fails++;
            }
        }
        // Debranche ou erreur persistante : on relache tout et on reessaie
        g_ghConnected.store(false);
        g_ghFrets.store(0); g_ghButtons.store(0); g_ghHat.store(GH_HAT_NONE); g_ghWhammy.store(0.0f);
        ghUsbdClose(h);
        sceKernelUsleep(1000000);
    }
    return nullptr;
}

static void ghGuitarStart() { // ghGuitarLoadConfig() est appele avant loadUserSettings()
    pthread_t th;
    pthread_create(&th, NULL, ghGuitarThread, NULL);
}

static GhGuitarState ghGuitarRead() {
    GhGuitarState s;
    s.connected = g_ghConnected.load();
    s.frets = g_ghFrets.load();
    s.buttons = g_ghButtons.load();
    s.hat = g_ghHat.load();
    s.whammy = g_ghWhammy.load();
    s.tiltRaw = g_ghTiltRaw.load();
    int rest = g_ghTiltRest.load();
    int d = s.tiltRaw - rest;
    int dir = g_ghCfg.tiltDirection;
    s.tilted = s.connected && rest >= 0 &&
               (dir > 0 ? d > g_ghCfg.tiltThreshold
                        : dir < 0 ? -d > g_ghCfg.tiltThreshold
                                  : (d > g_ghCfg.tiltThreshold || -d > g_ghCfg.tiltThreshold));
    return s;
}

#endif // GH_GUITAR_H
