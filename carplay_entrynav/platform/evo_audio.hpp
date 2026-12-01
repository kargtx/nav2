// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay sound on the car: main media/Siri stream and navigation alt stream via libasound + vMOST routes 0x315/0x31A.
#ifndef CP_ENTRYNAV_PLATFORM_EVO_AUDIO_HPP
#define CP_ENTRYNAV_PLATFORM_EVO_AUDIO_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "audio_mixer.hpp"
#include "carplay_audio_stream.hpp"
#include "evo_alsa_out.hpp"
#include "prompt_path.hpp"

namespace evo {

struct AudioSettings {
    std::string pcm;
    int gainPercent;
    int duckPercent;
    uint16_t route;
    std::string promptPcm;
    uint16_t promptRoute;
    AudioSettings()
        : pcm("entertainment"),
          gainPercent(100),
          duckPercent(30),
          route(0x315),
          promptPcm("carplay_alt"),
          promptRoute(0x31A) {}
};

bool validPcmName(const std::string& name);
bool loadAudioSettings(const char* path, AudioSettings& settings);

class EvoAudio {
public:
    EvoAudio();
    ~EvoAudio();

    bool start(const AudioSettings& settings);
    void stop();

    void stream(cp::AudioStreamKind kind, bool started, unsigned rate = 44100, unsigned channels = 2);
    void data(cp::AudioStreamKind kind, const uint8_t* pcm, size_t len);
    void sessionEnded();
    AudioMixer::Stats stats();
    bool holdsRoute();

    enum CarSource { kSourceDropped = 0, kSourcePlays = 1, kSourceOther = 2 };
    void carSource(int state);
    void mediaRouteAnswered(uint32_t ask, bool granted);
    void promptRouteAnswered(uint32_t ask, bool granted);
    struct RouteAnswers;
    static void forwardRouteAnswer(void* answers, uint32_t ask, bool granted, bool media = false);

    static void onPcm(cp::AudioStreamKind kind, const uint8_t* pcmLe, size_t len, uint32_t ts, void* user);

private:
    static void* threadStub(void* arg);
    static void* promptStub(void* arg);
    void loop();
    void promptLoop();
    static bool prime(AlsaOut& out, unsigned channels);
    void askMediaRoute(uint32_t nowMs);
    void askPromptRoute(bool build, uint32_t ask, bool wait = false);
    void releaseRoute(bool wait);

    AudioSettings settings_;
    AlsaOut out_;
    pthread_t thread_;
    pthread_mutex_t mu_;
    pthread_cond_t cv_;
    bool started_, quit_;
    AudioMixer mixer_;
    bool routeAsked_, routeGranted_, routeSeen_, routeTried_;
    uint32_t routeAsk_, routeRetryMs_, routeHeldMs_;
    unsigned routeFailures_;
    int carSource_;

    AlsaOut promptOut_;
    pthread_t promptThread_;
    bool promptThreadRunning_;
    pthread_cond_t promptCv_;
    PromptPath path_;
    std::vector<int16_t> prompt_;
    size_t promptHead_;
    unsigned promptRate_;
    bool promptAlt_, promptEnded_, promptPlaying_;
    uint32_t promptPushMs_;
    bool musicOpen_;
    uint32_t musicSoundMs_;
    std::shared_ptr<RouteAnswers> answers_;
};

}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_EVO_AUDIO_HPP
