// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay video: H.264 Annex B decoded by libxsvideo onto an IVI surface, shown and hidden through LayerManager.
#ifndef CP_ENTRYNAV_PLATFORM_EVO_VIDEO_HPP
#define CP_ENTRYNAV_PLATFORM_EVO_VIDEO_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <vector>

#include "cp_canvas.hpp"
#include "evo_ilm.hpp"
#include "omap_dmabuf.hpp"
#include "xsv_api.h"

namespace evo {

const uint32_t kCpSurfaceId = 0x7ecb0001;
const uint32_t kCpPillSurfaceId = 0x7ecb0002;
const uint32_t kCpLayerId = 0x80000000;

struct EvoVideoConfig {
    cp::DisplayProfile display;
    uint32_t width, height;
    uint32_t shownWidth, shownHeight;
    uint32_t displayWidth, displayHeight;
    uint32_t fps;
    uint32_t surfaceId;
    uint32_t layerId;
    unsigned bufCount;
    uint32_t bufSize;

    explicit EvoVideoConfig(uint32_t panelWidth = cp::kDefaultPanelWidth,
                            uint32_t panelHeight = cp::kDefaultPanelHeight, uint32_t maxFps = 60);
};

const uint32_t kVideoStatsMs = 10000;
const uint32_t kVideoStallMs = 3000;

class EvoVideo {
public:
    EvoVideo();
    ~EvoVideo();

    bool init(const EvoVideoConfig& cfg);
    bool start();
    void stop();

    void setVisible(bool visible);
    bool setOpacity(float opacity);
    bool isVisible() const { return visible_; }
    bool isReady() const { return ready_; }
    bool firstFrameSeen();

    void postCodecConfig(const uint8_t* annexB, size_t len);
    bool postVideoFrame(const uint8_t* annexB, size_t len, uint64_t pts);
    bool takeStall();

private:
    static void* eventStub(void* self);
    void eventLoop();
    bool isIdr(const uint8_t* data, size_t len) const;

    EvoVideoConfig cfg_;
    EvoIlm ilm_;
    DmaBufPool pool_;
    xsv_handle h_;
    std::atomic<bool> running_;
    std::atomic<bool> visible_;
    float opacity_;
    bool ready_;
    bool started_;
    bool configSent_;
    pthread_t evThread_;
    bool evStarted_;
    pthread_mutex_t mu_;
    pthread_cond_t cv_;
    std::vector<uint8_t> codecCfg_;
    bool seenFirstFrame_;
    uint64_t framesIn_, framesDropped_, idrSeen_, framesAtStart_;
    uint32_t lastReleaseMs_;
    bool stalled_, stallTaken_;
};

}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_EVO_VIDEO_HPP
