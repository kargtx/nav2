// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay video: libxsvideo decoder, dma-buf feeding and surface visibility.
#include "evo_video.hpp"

#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "evo_log.hpp"

namespace evo {

static bool xsvCommand(const char* name, int result) {
    ELOG("Video", "%s: %s (result=%d)", name, result < 0 ? "FAILED" : "accepted", result);
    return result >= 0;
}

EvoVideoConfig::EvoVideoConfig(uint32_t panelWidth, uint32_t panelHeight, uint32_t maxFps)
    : display(),
      width(0),
      height(0),
      shownWidth(0),
      shownHeight(0),
      displayWidth(panelWidth),
      displayHeight(panelHeight),
      fps(maxFps),
      surfaceId(kCpSurfaceId),
      layerId(kCpLayerId),
      bufCount(8),
      bufSize(1u << 20) {
    if (cp::displayProfileFor(panelWidth, panelHeight, maxFps, display)) {
        width = shownWidth = display.widthPixels;
        height = shownHeight = display.heightPixels;
        bufSize = (width > 1280) ? (2u << 20) : (1u << 20);
    }
}

EvoVideo::EvoVideo()
    : h_(nullptr),
      running_(false),
      visible_(false),
      opacity_(1.f),
      ready_(false),
      started_(false),
      configSent_(false),
      evStarted_(false),
      seenFirstFrame_(false),
      framesIn_(0),
      framesDropped_(0),
      idrSeen_(0),
      framesAtStart_(0),
      lastReleaseMs_(0),
      stalled_(false),
      stallTaken_(false) {
    pthread_mutex_init(&mu_, nullptr);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&cv_, &attr);
    pthread_condattr_destroy(&attr);
}

EvoVideo::~EvoVideo() {
    stop();
    pthread_cond_destroy(&cv_);
    pthread_mutex_destroy(&mu_);
}

bool EvoVideo::init(const EvoVideoConfig& cfg) {
    if (started_) return false;
    if (!cfg.width || !cfg.height || cfg.width > 1920 || cfg.height > 1080 || !cfg.bufCount || cfg.bufCount > 16 ||
        cfg.bufSize < 65536 || cfg.bufSize > (4u << 20) ||
        !ilm_.validateTarget(cfg.surfaceId, cfg.layerId, cfg.displayWidth, cfg.displayHeight)) {
        ELOG("Video", "REFUSED: target not checked");
        return false;
    }
    pool_.destroy();
    cfg_ = cfg;
    return pool_.init(cfg_.bufCount, cfg_.bufSize);
}

bool EvoVideo::start() {
    if (started_) return true;
    if (!ilm_.validateTarget(cfg_.surfaceId, cfg_.layerId, cfg_.displayWidth, cfg_.displayHeight)) {
        return false;
    }
    h_ = xsv_open(XSV_TYPE_DIGITAL_CAM, cfg_.surfaceId, "cp-entrynav");
    if (!h_) {
        ELOG("Video", "xsv_open failed");
        return false;
    }
    if (!xsvCommand("xsv_configure_stream",
                    xsv_configure_stream(h_, cfg_.width, cfg_.height, static_cast<float>(cfg_.fps))) ||
        !xsvCommand("xsv_set_output_dimension", xsv_set_output_dimension(h_, cfg_.width, cfg_.height)) ||
        !xsvCommand("xsv_enable_frame_events", xsv_enable_frame_events(h_)) ||
        !xsvCommand("xsv_update", xsv_update(h_)) || !xsvCommand("xsv_start", xsv_start(h_))) {
        xsv_close(h_);
        h_ = nullptr;
        return false;
    }
    running_ = true;
    started_ = true;
    configSent_ = false;
    framesAtStart_ = framesIn_;
    pthread_mutex_lock(&mu_);
    lastReleaseMs_ = monoMs();
    stalled_ = stallTaken_ = false;
    pthread_mutex_unlock(&mu_);
    if (pthread_create(&evThread_, nullptr, eventStub, this) == 0) {
        evStarted_ = true;
    } else {
        stop();
        return false;
    }
    if (!ilm_.attachSurface(cfg_.surfaceId, cfg_.layerId, cfg_.displayWidth, cfg_.displayHeight, cfg_.shownWidth,
                            cfg_.shownHeight) ||
        !ilm_.setSurfaceVisibility(cfg_.surfaceId, false)) {
        stop();
        return false;
    }
    opacity_ = 1.f;
    ready_ = true;
    return true;
}

void EvoVideo::stop() {
    if (!started_) {
        pool_.destroy();
        return;
    }
    running_ = false;
    pthread_mutex_lock(&mu_);
    pthread_cond_broadcast(&cv_);
    pthread_mutex_unlock(&mu_);
    if (evStarted_) {
        pthread_join(evThread_, nullptr);
        evStarted_ = false;
    }
    ilm_.setSurfaceVisibility(cfg_.surfaceId, false);
    ilm_.detachSurface(cfg_.surfaceId, cfg_.layerId);
    if (h_) {
        xsv_stop(h_);
        xsv_close(h_);
        h_ = nullptr;
    }
    pool_.destroy();
    started_ = false;
    visible_ = false;
    ready_ = false;
}

void EvoVideo::setVisible(bool visible) {
    if (!started_ || (visible && !ready_) || visible == visible_) return;
    if (ilm_.setSurfaceVisibility(cfg_.surfaceId, visible)) visible_ = visible;
}

bool EvoVideo::setOpacity(float opacity) {
    if (!started_) return false;
    if (opacity == opacity_) return true;
    if (!ilm_.setSurfaceOpacity(cfg_.surfaceId, opacity)) return false;
    opacity_ = opacity;
    return true;
}

bool EvoVideo::firstFrameSeen() {
    pthread_mutex_lock(&mu_);
    bool seen = seenFirstFrame_;
    pthread_mutex_unlock(&mu_);
    return seen;
}

void EvoVideo::postCodecConfig(const uint8_t* annexB, size_t len) {
    if (!annexB || !len) return;
    pthread_mutex_lock(&mu_);
    codecCfg_.assign(annexB, annexB + len);
    configSent_ = false;
    pthread_mutex_unlock(&mu_);
}

bool EvoVideo::isIdr(const uint8_t* d, size_t n) const {
    for (size_t i = 0; i + 4 < n; ++i) {
        if (d[i] == 0 && d[i + 1] == 0) {
            size_t j = (d[i + 2] == 1) ? i + 3 : (d[i + 2] == 0 && d[i + 3] == 1) ? i + 4 : 0;
            if (j && (d[j] & 0x1f) == 5) return true;
        }
    }
    return false;
}

bool EvoVideo::postVideoFrame(const uint8_t* annexB, size_t len, uint64_t pts) {
    (void)pts;
    if (!running_ || !started_ || !annexB || !len) return false;
    pthread_mutex_lock(&mu_);
    const bool idr = isIdr(annexB, len);
    if (idr) ++idrSeen_;
    const bool prependCfg = idr && !configSent_ && !codecCfg_.empty();
    const size_t need = len + (prependCfg ? codecCfg_.size() : 0);

    int bi = pool_.acquireFree();
    if (bi < 0 && !stalled_ && monoMs() - lastReleaseMs_ >= kVideoStallMs) stalled_ = true;
    while (bi < 0 && running_ && !stalled_) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += 20 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        if (pthread_cond_timedwait(&cv_, &mu_, &ts) == ETIMEDOUT) break;
        bi = pool_.acquireFree();
    }
    if (bi < 0 || need > pool_.at(bi).size) {
        ++framesDropped_;
        pthread_mutex_unlock(&mu_);
        return false;
    }
    DmaBufPool::Buf& b = pool_.at(bi);
    size_t off = 0;
    if (prependCfg) {
        memcpy(b.map, &codecCfg_[0], codecCfg_.size());
        off = codecCfg_.size();
        configSent_ = true;
    }
    memcpy(b.map + off, annexB, len);
    b.inFlight = true;
    const int fd = b.fd;
    ++framesIn_;
    pthread_mutex_unlock(&mu_);

    const int rc = xsv_decode_video_frame(h_, fd, static_cast<uint32_t>(need));
    if (rc < 0) {
        pthread_mutex_lock(&mu_);
        b.inFlight = false;
        lastReleaseMs_ = monoMs();
        if (prependCfg) configSent_ = false;
        pthread_cond_signal(&cv_);
        pthread_mutex_unlock(&mu_);
        return false;
    }
    return true;
}

bool EvoVideo::takeStall() {
    pthread_mutex_lock(&mu_);
    const bool now = stalled_ && !stallTaken_;
    stallTaken_ = stallTaken_ || stalled_;
    pthread_mutex_unlock(&mu_);
    return now;
}

void* EvoVideo::eventStub(void* self) {
    static_cast<EvoVideo*>(self)->eventLoop();
    return nullptr;
}

void EvoVideo::eventLoop() {
    int evt[5];
    while (running_) {
        memset(evt, 0, sizeof(evt));
        xsv_receive_event(h_, evt, 200);
        if (evt[0] == XSV_EVENT_FRAME) {
            pthread_mutex_lock(&mu_);
            if (!seenFirstFrame_ && framesIn_ > framesAtStart_) seenFirstFrame_ = true;
            pthread_mutex_unlock(&mu_);
        } else if (evt[0] == XSV_EVENT_DMABUF_COMPLETE) {
            pthread_mutex_lock(&mu_);
            const int bi = pool_.find(evt[1]);
            if (bi >= 0) {
                pool_.at(bi).inFlight = false;
                lastReleaseMs_ = monoMs();
                pthread_cond_signal(&cv_);
            }
            pthread_mutex_unlock(&mu_);
        }
    }
}

}  // namespace evo
