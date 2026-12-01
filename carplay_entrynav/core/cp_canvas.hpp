// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay display geometry for BMW EntryNav2 screens.
#ifndef CP_ENTRYNAV_CORE_CANVAS_HPP
#define CP_ENTRYNAV_CORE_CANVAS_HPP

#include <stdint.h>

namespace cp {

const uint32_t kDefaultPanelWidth = 1280;
const uint32_t kDefaultPanelHeight = 480;

struct DisplayProfile {
    uint32_t widthPixels;
    uint32_t heightPixels;
    uint32_t widthPhysicalMm;
    uint32_t heightPhysicalMm;
    uint32_t maxFps;
    uint32_t features;  // bit 1 = touch, bit 2 = knob/low-fidelity, bit 4 = hi-res touch
    bool valid;
};

// Selects CarPlay display dimensions matching the EntryNav2 panel.
// EntryNav2 renders CarPlay 1:1 at the panel's native resolution (1280x480, 800x480, 800x400, etc.).
inline bool displayProfileFor(uint32_t panelWidth, uint32_t panelHeight, uint32_t maxFps, DisplayProfile& out) {
    if (panelWidth < 400 || panelHeight < 240 || panelWidth > 1920 || panelHeight > 1080) {
        out = DisplayProfile();
        out.valid = false;
        return false;
    }
    out.widthPixels = panelWidth;
    out.heightPixels = panelHeight;
    // Physical size in mm (~210x79 mm for 8.8" 1280x480 CID, scaled proportionally for smaller CIDs)
    out.widthPhysicalMm = (panelWidth >= 1024) ? 210 : 155;
    out.heightPhysicalMm = (out.widthPhysicalMm * panelHeight) / panelWidth;
    out.maxFps = maxFps ? maxFps : 60;
    out.features = 0x1E;  // touch + knob + high-fidelity
    out.valid = true;
    return true;
}

inline DisplayProfile defaultDisplayProfile() {
    DisplayProfile p;
    displayProfileFor(kDefaultPanelWidth, kDefaultPanelHeight, 60, p);
    return p;
}

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_CANVAS_HPP
