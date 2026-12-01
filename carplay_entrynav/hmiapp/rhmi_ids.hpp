// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// RHMI IDs matching hmiapp/CPEntryNav.xml.
#ifndef CP_ENTRYNAV_HMIAPP_RHMI_IDS_HPP
#define CP_ENTRYNAV_HMIAPP_RHMI_IDS_HPP

namespace evo {
namespace app {

const unsigned kMenuState = 10;
const unsigned kHelpState = 12;
const unsigned kCpState = 13;
const unsigned kAaState = kCpState;
const unsigned kOwnPopupState = 17;

const unsigned kHandlerFocus = 1;
const unsigned kHandlerVisible = 11;

const unsigned kEvGoHome = 50;
const unsigned kEvOpenMenu = 51;
const unsigned kEvHoldCp = 52;
const unsigned kEvHoldAa = kEvHoldCp;
const unsigned kEvOwnPopup = 55;

const unsigned kActEntry = 2;
const unsigned kActStart = 21;
const unsigned kActStop = 22;
const unsigned kActAutostart = 24;
const unsigned kActBtReset = 26;

const unsigned kEntryTextModel = 3;
const unsigned kEntryImageModel = 4;
const unsigned kTextDefault = 1;     // "CarPlay (USB)"
const unsigned kTextConnecting = 2;  // "CarPlay: Connecting..."
const unsigned kTextWaiting = 3;     // "CarPlay: Plug in iPhone"
const unsigned kImgEntryIcon = 56001;
const unsigned kImgSpinFirst = 56010;
const unsigned kSpinFrames = 8;

const unsigned kStartRowModel = 31;
const unsigned kTextStart = 10;          // "Start CarPlay"
const unsigned kTextRowConnecting = 13;  // "Connecting to iPhone..."
const unsigned kTextRowOpen = 14;        // "Open CarPlay"
const unsigned kTextRowWaiting = 17;     // "Plug in iPhone USB cable"
const unsigned kAutostartModel = 34;
const unsigned kStartButton = 61;
const unsigned kStopButton = 62;

const unsigned kPropVisible = 3;
const unsigned kPropWaiting = 8;

}  // namespace app
}  // namespace evo

#endif  // CP_ENTRYNAV_HMIAPP_RHMI_IDS_HPP
