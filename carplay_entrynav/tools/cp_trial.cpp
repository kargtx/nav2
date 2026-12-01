// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Wired CarPlay supervisor (/opt/cp/cp-trial):
//   --service   started by libCPEntryNav.so: runs cp-entrynav, protects AuxInUCM/udev on exit
//   --compat    dry-run compatibility check for setup.sh (MFi I2C, USB, ILM, vMOST, ALSA)
//   --recover   restores AuxInUCM and removes udev rule after an unexpected exit
#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "cp_canvas.hpp"
#include "evo_alsa_out.hpp"
#include "evo_ilm.hpp"
#include "evo_irq_guard.hpp"
#include "evo_log.hpp"
#include "mfi_auth.hpp"
#include "service_contract.hpp"
#include "usb_carplay.hpp"
#include "vmost_client.hpp"

extern char** environ;

namespace {

volatile sig_atomic_t stopRequested = 0;

void onSignal(int) { stopRequested = 1; }

int runCompatCheck() {
    int stops = 0;
    evo::EvoIlm ilm;
    uint32_t w = 0, h = 0;
    cp::DisplayProfile dp;
    if (!ilm.screenSize(w, h) || !cp::displayProfileFor(w, h, 60, dp)) {
        printf("  STOP  video: screen unreadable or unsupported\n");
        ++stops;
    } else if (!ilm.validateTarget(0x7ecb0001, 0x80000000, w, h)) {
        printf("  STOP  video: LayerManager target 0x7ecb0001/0x80000000 refused\n");
        ++stops;
    } else {
        printf("  ok    video: %ux%u CarPlay surface validated\n", w, h);
    }

    evo::VmostClient vmost;
    if (vmost.load() != evo::VmostClient::kLoaded) {
        printf("  STOP  vmost: libvmostclient.so.1 or vmostd unavailable\n");
        ++stops;
    } else {
        printf("  ok    vmost: controller and audio route interface available\n");
    }

    evo::AlsaOut alsa;
    if (!alsa.load()) {
        printf("  warn  audio: libasound.so.2 unavailable (%s)\n", alsa.lastError().c_str());
    } else {
        printf("  ok    audio: libasound.so.2 ready\n");
    }

    cp::I2cMfiAuthProvider mfi;
    cp::MfiDeviceInfo mfiInfo;
    std::string mfiErr;
    if (mfi.probe(mfiInfo, mfiErr)) {
        printf("  ok    mfi: Apple MFi coprocessor at %s\n", mfiInfo.backend.c_str());
    } else {
        printf("  warn  mfi: %s (use /var/local/data/CP/mfi-device for external socket proxy if needed)\n",
               mfiErr.c_str());
    }

    return stops == 0 ? 0 : 1;
}

int runRecover() {
    evo::removeCpUdevRule(evo::kCpUdevRuleDir);
    evo::LinuxSystemOps ops;
    evo::resumeAuxInUcm(ops, true);
    ELOG("Supervisor", "recovery complete: udev rule removed and AuxInUCM resumed");
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    bool service = false, compat = false, recover = false;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--service")) service = true;
        else if (!strcmp(argv[i], "--compat")) compat = true;
        else if (!strcmp(argv[i], "--recover")) recover = true;
        else {
            fprintf(stderr, "Usage: %s --service | --compat | --recover\n", argv[0]);
            return 2;
        }
    }
    if (static_cast<int>(service) + compat + recover != 1) {
        fprintf(stderr, "Usage: %s --service | --compat | --recover\n", argv[0]);
        return 2;
    }
    if (compat) return runCompatCheck();
    if (recover) return runRecover();

    const char* proto = getenv(evo::contract::kProtocolVar);
    if (!evo::contract::appProtocolMatches(proto)) {
        ELOG("Supervisor", "protocol mismatch (%s): restart head unit after update", proto ? proto : "unset");
        return 1;
    }

    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
    signal(SIGHUP, onSignal);

    char* childArgv[] = {const_cast<char*>(evo::contract::kService),
                         const_cast<char*>("--run"),
                         const_cast<char*>("--service"),
                         const_cast<char*>("--input"),
                         const_cast<char*>("forward"),
                         nullptr};

    pid_t child = -1;
    if (posix_spawn(&child, evo::contract::kService, nullptr, nullptr, childArgv, environ) != 0) {
        ELOG("Supervisor", "failed to spawn %s", evo::contract::kService);
        return 1;
    }
    ELOG("Supervisor", "started %s pid %d", evo::contract::kService, static_cast<int>(child));

    int status = 0;
    while (!stopRequested) {
        const pid_t r = waitpid(child, &status, WNOHANG);
        if (r == child) {
            child = -1;
            break;
        }
        if (access(evo::contract::kServiceStop, F_OK) == 0) {
            unlink(evo::contract::kServiceStop);
            stopRequested = 1;
            break;
        }
        usleep(200000);
    }

    if (child > 0) {
        kill(child, SIGTERM);
        for (int i = 0; i < 25; ++i) {
            if (waitpid(child, &status, WNOHANG) == child) {
                child = -1;
                break;
            }
            usleep(200000);
        }
        if (child > 0) {
            kill(child, SIGKILL);
            waitpid(child, &status, 0);
        }
    }

    runRecover();
    return 0;
}
