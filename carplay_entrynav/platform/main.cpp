// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// cp-entrynav service: standalone wired Apple CarPlay daemon for BMW EntryNav2.
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <unistd.h>

#include "audio_route.hpp"
#include "evo_ilm.hpp"
#include "evo_irq_guard.hpp"
#include "evo_log.hpp"
#include "mfi_auth.hpp"
#include "service_app.hpp"
#include "service_contract.hpp"

namespace {

volatile sig_atomic_t quit = 0;

void onSignal(int) {
    quit = 1;
}

void usage(const char* argv0) {
    printf(
        "Usage: %s --run [options] | --check-mfi | --bt-reset\n"
        "  --run                        start wired CarPlay service\n"
        "  --check-mfi                  probe /dev/i2c-* (0x10/0x11) for Apple MFi coprocessor\n"
        "  --bt-reset                   hardware reset Bluetooth module via GPIO 219\n"
        "Options of --run:\n"
        "  --input forward|observe|off  controller and touchscreen mode (default off)\n"
        "  --mfi <spec>                 /dev/i2c-N[:0x10] or unix:/path/to/mfi.sock\n"
        "  --no-video                   disable video surface output\n"
        "  --service                    run as iDrive-managed service\n",
        argv0);
}

std::unique_ptr<cp::MfiAuthProvider> makeMfiProvider(const std::string& spec) {
    std::string chosen = spec;
    if (chosen.empty()) {
        std::ifstream f(evo::contract::kMfiDeviceFile);
        if (f.is_open()) {
            std::getline(f, chosen);
            while (!chosen.empty() && (chosen.back() == '\r' || chosen.back() == '\n' || chosen.back() == ' ')) {
                chosen.pop_back();
            }
        }
    }
    if (chosen.rfind("unix:", 0) == 0) {
        return std::unique_ptr<cp::MfiAuthProvider>(new cp::SocketMfiAuthProvider(chosen.substr(5)));
    }
    if (!chosen.empty()) {
        std::string bus = chosen;
        uint8_t addr = 0;
        const size_t colon = chosen.find(':');
        if (colon != std::string::npos) {
            bus = chosen.substr(0, colon);
            addr = static_cast<uint8_t>(strtoul(chosen.substr(colon + 1).c_str(), nullptr, 0));
        }
        return std::unique_ptr<cp::MfiAuthProvider>(new cp::I2cMfiAuthProvider(bus, addr));
    }
    return std::unique_ptr<cp::MfiAuthProvider>(new cp::I2cMfiAuthProvider());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 4 && !strcmp(argv[1], "--audio-route")) {
        return evo::audioRouteMain(argv[2], argv[3]);
    }

    bool run = false, checkMfi = false, btReset = false, video = true;
    const char* inputArg = nullptr;
    std::string mfiSpec;

    for (int i = 1; i < argc; ++i) {
        const char* val = (i + 1 < argc) ? argv[i + 1] : nullptr;
        if (!strcmp(argv[i], "--run")) {
            run = true;
        } else if (!strcmp(argv[i], "--check-mfi")) {
            checkMfi = true;
        } else if (!strcmp(argv[i], "--bt-reset")) {
            btReset = true;
        } else if (!strcmp(argv[i], "--no-video")) {
            video = false;
        } else if (!strcmp(argv[i], "--service")) {
            // accepted from cp-trial
        } else if (!strcmp(argv[i], "--input") && val) {
            inputArg = val;
            ++i;
        } else if (!strcmp(argv[i], "--mfi") && val) {
            mfiSpec = val;
            ++i;
        } else {
            usage(argv[0]);
            return !strcmp(argv[i], "--help") ? 0 : 2;
        }
    }

    if (static_cast<int>(run) + checkMfi + btReset != 1) {
        usage(argv[0]);
        return 2;
    }

    if (btReset) {
        evo::LinuxSystemOps ops;
        const bool ok = evo::resetBluetoothGpio219(ops);
        printf("GPIO 219 Bluetooth reset: %s\n", ok ? "OK" : "FAILED");
        return ok ? 0 : 1;
    }

    if (checkMfi) {
        std::unique_ptr<cp::MfiAuthProvider> mfi = makeMfiProvider(mfiSpec);
        cp::MfiDeviceInfo info;
        std::string err;
        if (mfi->probe(info, err)) {
            printf("MFi coprocessor found: %s (dev=0x%02x fw=0x%02x proto=%u.%u id=0x%08x)\n",
                   info.backend.c_str(), info.deviceVersion, info.firmwareVersion, info.protoMajor, info.protoMinor,
                   info.deviceId);
            return 0;
        }
        printf("MFi coprocessor NOT found: %s\n", err.c_str());
        return 1;
    }

    evo::InputMode input = evo::INPUT_OFF;
    if (!evo::parseInputMode(inputArg, input)) {
        ELOG("Main", "invalid --input mode");
        return 2;
    }

    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
    signal(SIGHUP, onSignal);
    setenv("XDG_RUNTIME_DIR", "/run/system/0", 0);

    evo::ServiceApp app(video, &quit);
    app.mfi = makeMfiProvider(mfiSpec);

    cp::MfiDeviceInfo mfiInfo;
    std::string mfiErr;
    if (app.mfi->probe(mfiInfo, mfiErr)) {
        ELOG("MFi", "coprocessor ready: %s", mfiInfo.backend.c_str());
    } else {
        ELOG("MFi", "warning: %s (iAP2 auth will fail until MFi chip or socket proxy is present)", mfiErr.c_str());
    }

    if (video) {
        evo::EvoIlm ilm;
        uint32_t w = 0, h = 0;
        cp::DisplayProfile dp;
        if (ilm.screenSize(w, h) && cp::displayProfileFor(w, h, 60, dp)) {
            app.panelWidth = w;
            app.panelHeight = h;
        }
    }
    app.videoConfig = evo::EvoVideoConfig(app.panelWidth, app.panelHeight, 60);
    app.cpConfig.display = app.videoConfig.display;

    evo::AudioSettings audioCfg;
    evo::loadAudioSettings(evo::contract::kAudioPcmFile, audioCfg);
    app.audio.start(audioCfg);
    app.mic.start(&evo::ServiceApp::onMicData, &app);

    app.knob.setVolumeCallback(&evo::ServiceApp::onVolume, &app);
    app.knob.setVolumeLevelCallback(&evo::ServiceApp::onVolumeLevel, &app);
    app.knob.setHardKeyCallback(&evo::ServiceApp::onHardKey, &app);
    app.knob.setAppKeyCallback(&evo::ServiceApp::onAppKey, &app);
    app.knob.setAsideKeyCallback(&evo::ServiceApp::onAsideKey, &app);
    app.knob.setWheelSkipCallback(&evo::ServiceApp::onWheelSkip, &app);

    if (!app.control.start(evo::contract::kControlName, evo::contract::kStateFile, &evo::ServiceApp::onCommand, &app)) {
        return 1;
    }
    app.touch.start(input, &evo::ServiceApp::onTouch, &app);
    app.knob.start(input, &evo::ServiceApp::onKnob, &app);

    pthread_t usbThread;
    if (pthread_create(&usbThread, nullptr, &evo::ServiceApp::usbLoopThread, &app) != 0) {
        return 1;
    }

    app.markReady();
    while (!quit) {
        const evo::ServiceApp::Turn t = app.turn();
        app.touch.setOwned(t.shown);
        app.touch.setPictureStarted(t.pictureStarted);
        app.knob.setOwned(t.shown);
        const char* state = t.streaming ? "connected" : (t.active ? "connecting" : "waiting");
        const int overlay = t.onScreen ? 1 : (t.asks ? 2 : 0);
        app.control.writeState(state, overlay);
        usleep(100000);
    }

    app.requestStop();
    pthread_join(usbThread, nullptr);
    app.touch.stop();
    app.knob.stop();
    app.control.stop();
    return 0;
}
