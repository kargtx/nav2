// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Orchestrates one nbt_carplay wired CarPlay session inside EntryNav2's cp-entrynav daemon.
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>

#include "nbt_carplay_runner.hpp"
#include "../platform/service_app.hpp"

extern "C" {
#include "psa/crypto.h"
#include "cp.h"
#include "cp_usb.h"
#include "cp_lockdown.h"

struct cp_options g_opt;
volatile int g_stop = 0;

void cp_reached(int step) {
    (void)step;
}
}

namespace evo {

ServiceApp* g_nbtServiceApp = nullptr;
static std::atomic<bool> g_nbtActive(false);

bool nbtCarPlayIsActive() {
    return g_nbtActive.load();
}

void nbtCarPlayRequestStop() {
    g_stop = 1;
}

static int ncm_usb_send(void* ctx, const unsigned char* block, unsigned n) {
    struct usb* u = static_cast<struct usb*>(ctx);
    unsigned actual = 0;
    const int r = usb_xfer(&u->ncm_out, (void*)block, n, 1000, &actual);
    return r == 0 ? 0 : -1;
}

static void* ncm_rx_thread(void* arg) {
    struct usb* u = static_cast<struct usb*>(arg);
    unsigned char buf[16384];
    while (!g_stop && !usb_gone()) {
        unsigned actual = 0;
        const int r = usb_xfer(&u->ncm_in, buf, sizeof(buf), 100, &actual);
        if (r == 0 && actual > 0) {
            ncm_input(buf, actual);
        } else if (r < 0) {
            break;
        }
    }
    return nullptr;
}

bool runNbtCarPlaySession(ServiceApp* app, volatile sig_atomic_t* quit, int width, int height) {
    if (!app) return false;
    g_nbtServiceApp = app;

    memset(&g_opt, 0, sizeof(g_opt));
    g_opt.width = width > 0 ? width : 1280;
    g_opt.height = height > 0 ? height : 480;
    g_opt.fps = 60;
    g_opt.width_mm = 211;
    g_opt.height_mm = 79;
    g_opt.state_dir = "/var/local/data/CP/nbt_state";
    g_opt.audio = 1;
    g_opt.mic = 1;

    mkdir("/var/local/data/CP", 0755);
    mkdir(g_opt.state_dir, 0755);
    g_stop = 0;

    static bool cryptoInit = false;
    if (!cryptoInit) {
        if (cp_random_init() != 0) {
            say("nbt_carplay: cp_random_init failed");
            return false;
        }
        const psa_status_t st = psa_crypto_init();
        if (st != PSA_SUCCESS) {
            say("nbt_carplay: psa_crypto_init failed (%d)", (int)st);
            return false;
        }
        cryptoInit = true;
    }

    if (acp_open() != 0) {
        say("nbt_carplay: acp_open failed (no MFi auth)");
        return false;
    }
    if (airplay_identity() != 0) {
        say("nbt_carplay: airplay_identity failed");
        return false;
    }

    struct usb u;
    memset(&u, 0, sizeof(u));
    if (usb_open(&u, 5) != 0) {
        return false;
    }

    g_nbtActive.store(true);
    ServiceApp::onSessionState(true, false, app);

    if (net_init() != 0) {
        say("nbt_carplay: net_init failed");
        usb_close(&u);
        g_nbtActive.store(false);
        ServiceApp::onSessionState(false, false, app);
        return true;
    }

    static const unsigned char fallbackMac[6] = {0x02, 0x00, 0x6e, 0x62, 0x74, 0x01};
    const unsigned char* mac = u.have_mac ? u.mac : fallbackMac;
    if (ncm_start(mac, ncm_usb_send, &u) != 0) {
        say("nbt_carplay: ncm_start failed");
        usb_close(&u);
        g_nbtActive.store(false);
        ServiceApp::onSessionState(false, false, app);
        return true;
    }

    pthread_t rxThread;
    const bool rxStarted = (pthread_create(&rxThread, nullptr, ncm_rx_thread, &u) == 0);

    if (airplay_start(AIRPLAY_PORT) != 0) {
        say("nbt_carplay: airplay_start failed");
        g_stop = 1;
        if (rxStarted) pthread_join(rxThread, nullptr);
        usb_close(&u);
        g_nbtActive.store(false);
        ServiceApp::onSessionState(false, false, app);
        return true;
    }

    struct stream* ck = nullptr;
    if (carkit_connect(&u, &ck) == 0 && ck) {
        struct iap2_carplay cp;
        memset(&cp, 0, sizeof(cp));
        char macStr[24];
        snprintf(macStr, sizeof(macStr), "%02x:%02x:%02x:%02x:%02x:%02x",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        cp.address = ncm_address();
        cp.port = AIRPLAY_PORT;
        cp.mac = macStr;
        cp.public_key = airplay_public_hex();
        cp.source_version = SOURCE_VERSION;
        cp.ncm_interface = u.ncm_ctrl;

        while (!app->stopping && !(quit && *quit) && !usb_gone()) {
            const int r = iap2_run(ck, &cp);
            if (r == 0 || usb_gone() || app->stopping || (quit && *quit)) break;
            usleep(100000);
        }
        carkit_close();
    } else {
        say("nbt_carplay: carkit_connect failed");
    }

    g_stop = 1;
    screen_close();
    audio_stop();
    mic_stop();
    if (rxStarted) pthread_join(rxThread, nullptr);
    usb_close(&u);
    g_nbtActive.store(false);
    ServiceApp::onSessionState(false, false, app);
    return true;
}

}  // namespace evo
