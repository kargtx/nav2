// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Bridge between EntryNav2 ServiceApp and the ported nbt_carplay wired CarPlay stack.
#ifndef CP_ENTRYNAV_NBT_CARPLAY_RUNNER_HPP
#define CP_ENTRYNAV_NBT_CARPLAY_RUNNER_HPP

#include <signal.h>
#include <stddef.h>
#include <stdint.h>

#include "carplay_hid.hpp"

namespace evo {

class ServiceApp;

// Runs one wired CarPlay session using the nbt_carplay stack (0xC0/0x52, usbmux, lockdown, carkit, iAP2, NCM+lwIP,
// AirPlay). Blocks until the iPhone disconnects, the session ends, or quit/stop is requested.
// Returns true if an iPhone was opened and a session ran, false if no iPhone was ready yet.
bool runNbtCarPlaySession(ServiceApp* app, volatile sig_atomic_t* quit, int width, int height);

// Forwards EntryNav2 controller/steering-wheel/mic events into the active nbt_carplay AirPlay session.
void nbtCarPlaySendController(const cp::ControllerHidState& hid);
void nbtCarPlaySendMediaSkip(int direction);
void nbtCarPlayFeedMicPcm(const uint8_t* pcmLe, size_t len);
void nbtCarPlayRequestStop();
bool nbtCarPlayIsActive();

}  // namespace evo

#endif  // CP_ENTRYNAV_NBT_CARPLAY_RUNNER_HPP
