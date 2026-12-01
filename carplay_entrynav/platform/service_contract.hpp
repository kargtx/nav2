// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Shared contract between the iDrive app (libCPEntryNav.so), supervisor (cp-trial), and service (cp-entrynav).
#ifndef CP_ENTRYNAV_PLATFORM_SERVICE_CONTRACT_HPP
#define CP_ENTRYNAV_PLATFORM_SERVICE_CONTRACT_HPP

#include <string.h>

namespace evo {
namespace contract {

// ---- programs, on the system partition ----------------------------------------------------------------------------
constexpr char kSupervisor[] = "/opt/cp/cp-trial";
constexpr char kService[] = "/opt/cp/cp-entrynav";

// ---- settings and logs, on the data partition (kept across restarts) ----------------------------------------------
constexpr char kDataDir[] = "/var/local/data/CP";
constexpr char kAutostart[] = "/var/local/data/CP/autostart";
constexpr char kEntryDirect[] = "/var/local/data/CP/entry-direct";
constexpr char kMaintenance[] = "/var/local/data/CP/maintenance";
constexpr char kMfiDeviceFile[] = "/var/local/data/CP/mfi-device";  // optional: "/dev/i2c-2:0x10" or "unix:/tmp/mfi.sock"
constexpr char kUsbGadgetFile[] = "/var/local/data/CP/usb-gadget";  // present: enable 48890000.usb g_ffs_ncm switch
constexpr char kKeepAuxInUcm[] = "/var/local/data/CP/keep-auxinucm";
constexpr char kNoIrqIsolation[] = "/var/local/data/CP/no-irq-isolation";
constexpr char kAudioPcmFile[] = "/var/local/data/CP/audio-pcm";
constexpr char kAppLog[] = "/var/local/data/CP/app.log";
constexpr char kAppLogOld[] = "/var/local/data/CP/app.old.log";
constexpr char kAppDisable[] = "/var/local/data/CP/app.disable";
constexpr char kAppGuard[] = "/var/local/data/CP/app-guard";
constexpr char kBootGuard[] = "/var/local/data/CP/bootguard";

// ---- run time, in /tmp (memory, gone at the next start) -----------------------------------------------------------
constexpr char kServiceDir[] = "/tmp/cp-entrynav-service";
constexpr char kServiceStop[] = "/tmp/cp-entrynav-service/STOP";
constexpr char kServiceLog[] = "/tmp/cp-entrynav-service.log";
constexpr char kServiceLogOld[] = "/tmp/cp-entrynav-service.old.log";
constexpr char kStateFile[] = "/tmp/cp-entrynav-state";
constexpr char kAppKeyFile[] = "/tmp/cp-entrynav-appkey";
constexpr char kMediaJumpFile[] = "/tmp/cp-entrynav-media";
constexpr char kDayNightFile[] = "/tmp/cp-entrynav-daynight";
constexpr char kTrackFile[] = "/tmp/cp-entrynav-track";
constexpr char kCoverFile[] = "/tmp/cp-entrynav-cover";
constexpr char kCarFile[] = "/tmp/cp-entrynav-car";
constexpr char kUsbUdevRuleFile[] = "/run/udev/rules.d/99-zz-cp-entrynav-usb.rules";

// ---- control messages from the app to the service -----------------------------------------------------------------
constexpr char kControlName[] = "cp-entrynav-control";
constexpr char kProtocolVar[] = "CP_ENTRYNAV_PROTOCOL";
constexpr char kProtocol[] = "1";
constexpr char kProtocolEnv[] = "CP_ENTRYNAV_PROTOCOL=1";

inline bool appProtocolMatches(const char* value) {
    return value && !strcmp(value, kProtocol);
}

}  // namespace contract
}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_SERVICE_CONTRACT_HPP
