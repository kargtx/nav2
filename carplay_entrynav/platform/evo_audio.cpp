// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay sound: mixes main + alt audio streams onto EntryNav2's ALSA entertainment & carplay_alt PCMs.
#include "evo_audio.hpp"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_route.hpp"
#include "evo_log.hpp"

namespace evo {

namespace {
const size_t kPeriodFrames = 441;         // ~10 ms at 44.1 kHz
const unsigned kLatencyUs = 100000;
const uint32_t kCloseAfterMs = 5000;
const uint32_t kRetryOpenAfterMs = 2000;
const uint32_t kMusicRecentMs = 3000;

int percentOr(const std::string& text, int keep) {
    if (text.empty() || text.size() > 3) return keep;
    int v = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] < '0' || text[i] > '9') return keep;
        v = v * 10 + (text[i] - '0');
    }
    return v <= 100 ? v : keep;
}
}  // namespace

struct EvoAudio::RouteAnswers {
    pthread_mutex_t mu;
    EvoAudio* owner;
    RouteAnswers(EvoAudio* o) : owner(o) { pthread_mutex_init(&mu, nullptr); }
    ~RouteAnswers() { pthread_mutex_destroy(&mu); }
};

namespace {
struct RouteCall {
    std::shared_ptr<EvoAudio::RouteAnswers> answers;
    uint32_t ask;
    bool media;
};

void onRouteDone(bool ok, void* user) {
    std::unique_ptr<RouteCall> c(static_cast<RouteCall*>(user));
    if (c && c->answers) {
        EvoAudio::forwardRouteAnswer(&c->answers, c->ask, ok, c->media);
    }
}
}  // namespace

bool validPcmName(const std::string& name) {
    if (name.empty() || name.size() > 63) return false;
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
                        c == '-' || c == '.' || c == ':' || c == ',' || c == '=';
        if (!ok) return false;
    }
    return true;
}

bool loadAudioSettings(const char* path, AudioSettings& settings) {
    settings = AudioSettings();
    FILE* f = path ? fopen(path, "r") : nullptr;
    if (!f) {
        return true;  // CarPlay defaults to direct EntryNav2 audio
    }
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r' || line[n - 1] == ' ')) line[--n] = 0;
        if (!strncmp(line, "pcm=", 4) && validPcmName(line + 4)) {
            settings.pcm = line + 4;
        } else if (!strncmp(line, "gain=", 5)) {
            settings.gainPercent = percentOr(line + 5, settings.gainPercent);
        } else if (!strncmp(line, "duck=", 5)) {
            settings.duckPercent = percentOr(line + 5, settings.duckPercent);
        }
    }
    fclose(f);
    return true;
}

EvoAudio::EvoAudio()
    : started_(false),
      quit_(false),
      routeAsked_(false),
      routeGranted_(false),
      routeSeen_(false),
      routeTried_(false),
      routeAsk_(0),
      routeRetryMs_(0),
      routeHeldMs_(0),
      routeFailures_(0),
      carSource_(-1),
      promptThreadRunning_(false),
      promptHead_(0),
      promptRate_(44100),
      promptAlt_(false),
      promptEnded_(false),
      promptPlaying_(false),
      promptPushMs_(0),
      musicOpen_(false),
      musicSoundMs_(0) {
    pthread_mutex_init(&mu_, nullptr);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&cv_, &attr);
    pthread_cond_init(&promptCv_, &attr);
    pthread_condattr_destroy(&attr);
}

EvoAudio::~EvoAudio() {
    stop();
    pthread_cond_destroy(&promptCv_);
    pthread_cond_destroy(&cv_);
    pthread_mutex_destroy(&mu_);
}

bool EvoAudio::start(const AudioSettings& settings) {
    if (started_) return true;
    settings_ = settings;
    if (!out_.load()) {
        ELOG("Audio", "libasound.so.2 unavailable: %s", out_.lastError().c_str());
        return false;
    }
    mixer_ = AudioMixer(settings_.gainPercent, settings_.duckPercent);
    mixer_.configure(AudioMixer::kMedia, 48000, 2);
    mixer_.configure(AudioMixer::kSpeech, 16000, 1);
    quit_ = false;
    answers_.reset(new RouteAnswers(this));
    if (pthread_create(&thread_, nullptr, threadStub, this) != 0) {
        answers_.reset();
        return false;
    }
    if (!settings_.promptPcm.empty() && pthread_create(&promptThread_, nullptr, promptStub, this) == 0) {
        promptThreadRunning_ = true;
    }
    started_ = true;
    ELOG("Audio", "CarPlay audio ready: PCM '%s', route 0x%x", settings_.pcm.c_str(), settings_.route);
    return true;
}

void EvoAudio::stop() {
    if (!started_) return;
    if (answers_) {
        pthread_mutex_lock(&answers_->mu);
        answers_->owner = nullptr;
        pthread_mutex_unlock(&answers_->mu);
    }
    pthread_mutex_lock(&mu_);
    quit_ = true;
    pthread_cond_broadcast(&cv_);
    pthread_cond_broadcast(&promptCv_);
    pthread_mutex_unlock(&mu_);
    pthread_join(thread_, nullptr);
    if (promptThreadRunning_) {
        pthread_join(promptThread_, nullptr);
        promptThreadRunning_ = false;
    }
    out_.close();
    promptOut_.close();
    releaseRoute(false);
    answers_.reset();
    started_ = false;
}

void EvoAudio::onPcm(cp::AudioStreamKind kind, const uint8_t* pcmLe, size_t len, uint32_t ts, void* user) {
    (void)ts;
    EvoAudio* a = static_cast<EvoAudio*>(user);
    if (a) a->data(kind, pcmLe, len);
}

void EvoAudio::stream(cp::AudioStreamKind kind, bool started, unsigned rate, unsigned channels) {
    if (!started_) return;
    pthread_mutex_lock(&mu_);
    if (kind == cp::kAudioStreamMain) {
        musicOpen_ = started;
        if (started) mixer_.configure(AudioMixer::kMedia, rate, channels);
        else mixer_.end(AudioMixer::kMedia);
    } else {
        if (started) {
            promptRate_ = rate;
            promptEnded_ = false;
            mixer_.configure(AudioMixer::kSpeech, rate, channels);
        } else {
            promptEnded_ = true;
            mixer_.end(AudioMixer::kSpeech);
        }
    }
    pthread_cond_broadcast(&cv_);
    pthread_mutex_unlock(&mu_);
}

void EvoAudio::data(cp::AudioStreamKind kind, const uint8_t* pcm, size_t len) {
    if (!started_ || !pcm || len < 2) return;
    const uint32_t now = monoMs();
    pthread_mutex_lock(&mu_);
    if (kind == cp::kAudioStreamMain) {
        musicOpen_ = true;
        musicSoundMs_ = now ? now : 1;
        mixer_.push(AudioMixer::kMedia, reinterpret_cast<const int16_t*>(pcm), len / 2, now);
        pthread_cond_signal(&cv_);
    } else {
        mixer_.push(AudioMixer::kSpeech, reinterpret_cast<const int16_t*>(pcm), len / 2, now);
        pthread_cond_signal(&cv_);
    }
    pthread_mutex_unlock(&mu_);
}

void EvoAudio::sessionEnded() {
    if (!started_) return;
    pthread_mutex_lock(&mu_);
    mixer_.clear();
    musicOpen_ = false;
    musicSoundMs_ = 0;
    pthread_cond_broadcast(&cv_);
    pthread_mutex_unlock(&mu_);
    releaseRoute(true);
}

AudioMixer::Stats EvoAudio::stats() {
    pthread_mutex_lock(&mu_);
    AudioMixer::Stats s = mixer_.stats();
    pthread_mutex_unlock(&mu_);
    return s;
}

bool EvoAudio::holdsRoute() {
    pthread_mutex_lock(&mu_);
    const bool held = routeAsked_ && routeGranted_;
    pthread_mutex_unlock(&mu_);
    return held;
}

void EvoAudio::carSource(int state) {
    pthread_mutex_lock(&mu_);
    carSource_ = state;
    if (state == kSourcePlays) {
        routeSeen_ = true;
        routeGranted_ = true;
    }
    pthread_mutex_unlock(&mu_);
}

void EvoAudio::mediaRouteAnswered(uint32_t ask, bool granted) {
    pthread_mutex_lock(&mu_);
    if (ask == routeAsk_) {
        routeGranted_ = granted;
        if (granted) routeHeldMs_ = monoMs();
        else ++routeFailures_;
    }
    pthread_mutex_unlock(&mu_);
}

void EvoAudio::promptRouteAnswered(uint32_t ask, bool granted) {
    (void)ask;
    (void)granted;
}

void EvoAudio::forwardRouteAnswer(void* answersPtr, uint32_t ask, bool granted, bool media) {
    std::shared_ptr<RouteAnswers>* sp = static_cast<std::shared_ptr<RouteAnswers>*>(answersPtr);
    if (!sp || !*sp) return;
    pthread_mutex_lock(&(*sp)->mu);
    EvoAudio* owner = (*sp)->owner;
    if (owner) {
        if (media) owner->mediaRouteAnswered(ask, granted);
        else owner->promptRouteAnswered(ask, granted);
    }
    pthread_mutex_unlock(&(*sp)->mu);
}

void EvoAudio::askMediaRoute(uint32_t nowMs) {
    if (!settings_.route || routeAsked_ || (routeRetryMs_ && nowMs < routeRetryMs_)) return;
    routeAsked_ = true;
    routeTried_ = true;
    ++routeAsk_;
    routeRetryMs_ = nowMs + 5000;
    RouteCall* c = new RouteCall{answers_, routeAsk_, true};
    requestAudioRoute(true, settings_.route, false, onRouteDone, c);
}

void EvoAudio::askPromptRoute(bool build, uint32_t ask, bool wait) {
    (void)build;
    (void)ask;
    (void)wait;
}

void EvoAudio::releaseRoute(bool wait) {
    if (!routeAsked_ && !routeTried_) return;
    routeAsked_ = false;
    routeGranted_ = false;
    routeSeen_ = false;
    if (settings_.route) {
        requestAudioRoute(false, settings_.route, wait, nullptr, nullptr);
    }
}

bool EvoAudio::prime(AlsaOut& out, unsigned channels) {
    std::vector<int16_t> zeros(kPeriodFrames * channels, 0);
    return out.write(&zeros[0], kPeriodFrames);
}

void* EvoAudio::threadStub(void* arg) {
    static_cast<EvoAudio*>(arg)->loop();
    return nullptr;
}

void* EvoAudio::promptStub(void* arg) {
    static_cast<EvoAudio*>(arg)->promptLoop();
    return nullptr;
}

void EvoAudio::promptLoop() {
    pthread_mutex_lock(&mu_);
    while (!quit_) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += 100 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        pthread_cond_timedwait(&promptCv_, &mu_, &ts);
    }
    pthread_mutex_unlock(&mu_);
}

void EvoAudio::loop() {
    std::vector<int16_t> mix(kPeriodFrames * 2, 0);
    uint32_t lastSoundMs = 0;
    uint32_t lastOpenFailMs = 0;

    pthread_mutex_lock(&mu_);
    while (!quit_) {
        if (!mixer_.pending()) {
            const uint32_t now = monoMs();
            if (out_.isOpen() && lastSoundMs && now - lastSoundMs >= kCloseAfterMs) {
                pthread_mutex_unlock(&mu_);
                out_.close();
                pthread_mutex_lock(&mu_);
            }
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            ts.tv_nsec += 50 * 1000000L;
            if (ts.tv_nsec >= 1000000000L) {
                ts.tv_sec++;
                ts.tv_nsec -= 1000000000L;
            }
            pthread_cond_timedwait(&cv_, &mu_, &ts);
            continue;
        }

        const uint32_t now = monoMs();
        askMediaRoute(now);
        const bool got = mixer_.mix(&mix[0], kPeriodFrames, now);
        pthread_mutex_unlock(&mu_);

        if (got) {
            if (!out_.isOpen() && (!lastOpenFailMs || now - lastOpenFailMs >= kRetryOpenAfterMs)) {
                if (out_.open(settings_.pcm.c_str(), 48000, 2, kLatencyUs)) {
                    prime(out_, 2);
                } else {
                    lastOpenFailMs = now ? now : 1;
                }
            }
            if (out_.isOpen()) {
                out_.write(&mix[0], kPeriodFrames);
                lastSoundMs = monoMs();
            }
        }
        pthread_mutex_lock(&mu_);
        (void)kMusicRecentMs;
    }
    pthread_mutex_unlock(&mu_);
}

}  // namespace evo
