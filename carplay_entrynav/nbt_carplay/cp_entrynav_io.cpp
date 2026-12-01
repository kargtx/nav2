// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// EntryNav2 ServiceApp I/O adapter for nbt_carplay (video, audio, mic, HID).
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>

#include "nbt_carplay_runner.hpp"
#include "../platform/service_app.hpp"

extern "C" {
#include "cp.h"
#include "cp_bplist.h"
#include "cp_crypto.h"
}

namespace evo {
extern ServiceApp* g_nbtServiceApp;
}

namespace {

static void* g_app() {
    return static_cast<void*>(evo::g_nbtServiceApp);
}

// ---- Screen (AirPlay H.264 TCP stream -> EvoVideo Annex-B) ----

static pthread_t g_scr_thread;
static pthread_mutex_t g_scr_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_scr_on = 0;
static int g_scr_listen = -1;
static int g_scr_conn = -1;
static volatile int g_scr_closing = 0;
static unsigned char g_scr_key[32];
static unsigned char g_scr_params[512];
static unsigned g_scr_params_n = 0;
static unsigned g_scr_nal_len = 4;
static unsigned long long g_scr_frames = 0;

static void scr_parse_config(const unsigned char* b, unsigned n) {
    unsigned i, at, count, k, out = 0;
    const unsigned char* c = 0;
    unsigned cn = 0;
    for (i = 0; i + 4 <= n; ++i) {
        if (!memcmp(b + i, "avcC", 4)) {
            c = b + i + 4;
            cn = n - i - 4;
            break;
        }
    }
    if (!c) {
        c = b;
        cn = n;
    }
    if (cn < 7 || c[0] != 1) {
        say("screen: configuration without an avcC record (%u bytes)", n);
        return;
    }
    g_scr_nal_len = (c[4] & 3) + 1u;
    at = 5;
    for (k = 0; k < 2 && at < cn; ++k) {
        count = k == 0 ? (c[at] & 0x1f) : c[at];
        ++at;
        for (i = 0; i < count && at + 2 <= cn; ++i) {
            const unsigned len = get16(c + at);
            at += 2;
            if (at + len > cn || out + 4 + len > sizeof(g_scr_params)) break;
            memcpy(g_scr_params + out, "\0\0\0\1", 4);
            memcpy(g_scr_params + out + 4, c + at, len);
            out += 4 + len;
            at += len;
        }
    }
    g_scr_params_n = out;
    say("screen: H.264 profile %u level %u, %u-byte NAL lengths, %u bytes of SPS/PPS",
        c[1], c[3], g_scr_nal_len, out);
    if (g_app() && g_scr_params_n) {
        evo::ServiceApp::onCodecConfig(g_scr_params, g_scr_params_n, g_app());
    }
}

static unsigned scr_annexb(const unsigned char* in, unsigned n, unsigned char* out, int* key) {
    unsigned at = 0, o = 0;
    *key = 0;
    while (at + g_scr_nal_len <= n) {
        unsigned len = 0, i;
        for (i = 0; i < g_scr_nal_len; ++i) len = (len << 8) | in[at + i];
        at += g_scr_nal_len;
        if (!len || at + len > n) break;
        if ((in[at] & 0x1f) == 5) *key = 1;
        memcpy(out + o, "\0\0\0\1", 4);
        memcpy(out + o + 4, in + at, len);
        o += 4 + len;
        at += len;
    }
    return o;
}

static int scr_read_all(int s, unsigned char* b, unsigned n) {
    while (n) {
        const int r = net_recv(s, b, (int)n, 1000);
        if (r == -2) {
            if (g_scr_closing || g_stop) return -1;
            continue;
        }
        if (r <= 0) return -1;
        b += r;
        n -= (unsigned)r;
    }
    return 0;
}

static void* scr_thread(void* arg) {
    (void)arg;
    unsigned char head[128];
    unsigned char *body = 0, *plain = 0, *out = 0;
    unsigned cap = 0;
    unsigned long long counter = 0, bytes = 0, last_frames = 0;
    long long last = ms_now(), first = 0, last_frame = ms_now(), asked = 0;
    int heartbeats = 0;
    struct net_addr peer;
    int c = -1;

    while (!g_scr_closing && !g_stop) {
        c = net_accept(g_scr_listen, &peer, 1000);
        if (c >= 0 || c == -1) break;
    }
    if (c < 0) return 0;

    pthread_mutex_lock(&g_scr_mu);
    g_scr_conn = c;
    pthread_mutex_unlock(&g_scr_mu);
    say("screen: the iPhone connected");

    while (!g_scr_closing && !g_stop) {
        unsigned size, op;
        if (scr_read_all(c, head, sizeof(head))) break;
        size = get32le(head);
        op = head[4];
        if (size > 8 * 1024 * 1024) {
            say("screen: message of %u bytes: stopping", size);
            break;
        }
        if (size + 64 > cap) {
            cap = size + 65536;
            free(body);
            free(plain);
            free(out);
            body = (unsigned char*)malloc(cap);
            plain = (unsigned char*)malloc(cap);
            out = (unsigned char*)malloc(cap * 2);
            if (!body || !plain || !out) break;
        }
        if (size && scr_read_all(c, body, size)) break;
        if (op != 0 && ms_now() - last_frame >= 3000 && ms_now() - asked >= 3000) {
            asked = ms_now();
            airplay_key_frame();
        }
        if (op == 1) {
            scr_parse_config(body, size);
            continue;
        }
        if (op != 0) {
            if (op != 2 || !heartbeats++) {
                say("screen: message type %u (%u bytes) ignored", op, size);
            }
            continue;
        }
        last_frame = ms_now();
        {
            unsigned char nonce[12];
            const unsigned char* frame = body;
            unsigned fn = size, on;
            int key = 0;
            if (size >= 16) {
                nonce_counter(nonce, counter++);
                if (aead_open(g_scr_key, nonce, head, sizeof(head), body, size, plain)) {
                    say("screen: frame %llu not authentic: stopping", counter - 1);
                    break;
                }
                frame = plain;
                fn = size - 16;
            }
            on = scr_annexb(frame, fn, out, &key);
            if (g_app()) {
                if (key && g_scr_params_n) {
                    evo::ServiceApp::onCodecConfig(g_scr_params, g_scr_params_n, g_app());
                }
                if (on) {
                    const uint64_t pts = (uint64_t)ms_now() * 1000ULL;
                    evo::ServiceApp::onVideoFrame(out, on, pts, g_app());
                }
            }
            ++g_scr_frames;
            bytes += on;
            if (!first) {
                first = ms_now();
                say("screen: first frame (%u bytes, %s)", on, key ? "key frame" : "not a key frame");
                if (g_app()) evo::ServiceApp::onSessionState(true, true, g_app());
            }
        }
        if (ms_now() - last >= 10000) {
            say("screen: %llu frames (%.1f/s), %.1f Mbit/s", g_scr_frames,
                (double)(g_scr_frames - last_frames) * 1000.0 / (double)(ms_now() - last),
                (double)bytes * 8 / 1000.0 / (double)(ms_now() - last));
            last = ms_now();
            last_frames = g_scr_frames;
            bytes = 0;
        }
    }
    say("screen: stream ended after %llu frames", g_scr_frames);
    free(body);
    free(plain);
    free(out);
    pthread_mutex_lock(&g_scr_mu);
    g_scr_conn = -1;
    pthread_mutex_unlock(&g_scr_mu);
    net_close(c);
    return 0;
}

// ---- Audio (AirPlay RTP LPCM -> EvoAudio) ----

struct CpAudioStream {
    int on;
    int type;
    char audio_type[24];
    unsigned long long format, connection;
    unsigned rate;
    int channels;
    cp::AudioStreamKind kind;
    unsigned char key[32];
    int data, control;
    unsigned short data_port, control_port;
    pthread_t thread;
    volatile int closing;
    int started;
    unsigned seq;
    unsigned long long packets, bad, lost;
    unsigned first_sample;
    long long origin_ms;
};

static struct CpAudioStream g_aud[3];

static void* aud_stream_thread(void* arg) {
    struct CpAudioStream* s = (struct CpAudioStream*)arg;
    unsigned char p[4096], pcm[4096], nonce[12];
    struct net_addr from;
    long long last_log = ms_now();
    while (!s->closing && !g_stop) {
        const int n = net_recvfrom(s->data, p, sizeof(p), 500, &from);
        unsigned m, i;
        if (n == -2) continue;
        if (n < 0) break;
        if (n < 12 + 16 + 8) continue;
        memset(nonce, 0, 4);
        memcpy(nonce + 4, p + n - 8, 8);
        m = (unsigned)n - 12 - 8;
        if (aead_open(s->key, nonce, p + 4, 8, p + 12, m, pcm)) {
            if (!s->bad++) say("audio %d: packet not authentic", s->type);
            continue;
        }
        m -= 16;
        if (s->packets && get16(p + 2) != ((s->seq + 1) & 0xffff)) {
            s->lost += (get16(p + 2) - s->seq - 1) & 0xffff;
        }
        s->seq = get16(p + 2);
        ++s->packets;
        if (!s->started) {
            s->started = 1;
            s->first_sample = get32(p + 4);
            s->origin_ms = ms_now();
            say("audio %d (%s): first packet, %u Hz %u ch, %u bytes",
                s->type, s->audio_type, s->rate, s->channels, m);
        }
        for (i = 0; i + 1 < m; i += 2) {
            const unsigned char t = pcm[i];
            pcm[i] = pcm[i + 1];
            pcm[i + 1] = t;
        }
        if (g_app() && (m & ~1u) > 0) {
            // Resample on the fly to 48kHz stereo LE if needed, or pass 48kHz stereo directly
            if (s->rate == 48000 && s->channels == 2) {
                evo::ServiceApp::onAudioPcm(s->kind, pcm, m & ~1u, get32(p + 4), g_app());
            } else {
                const unsigned inFrames = (m & ~1u) / (2u * (unsigned)s->channels);
                const unsigned maxOut = (inFrames * 48000u / (s->rate ? s->rate : 48000u)) + 16u;
                int16_t outBuf[8192];
                unsigned outFrames = 0;
                const int16_t* inPcm = (const int16_t*)pcm;
                static unsigned posAcc[3] = {0, 0, 0};
                static int16_t prevL[3] = {0, 0, 0};
                static int16_t prevR[3] = {0, 0, 0};
                const int idx = (s->type >= 100 && s->type <= 102) ? (s->type - 100) : 0;
                for (unsigned f = 0; f < inFrames && outFrames < (sizeof(outBuf) / 4); ++f) {
                    const int16_t l = inPcm[f * s->channels];
                    const int16_t r = s->channels > 1 ? inPcm[f * s->channels + 1] : l;
                    while (posAcc[idx] < 48000u && outFrames < (sizeof(outBuf) / 4)) {
                        const int32_t ol = prevL[idx] + (int32_t)((int64_t)(l - prevL[idx]) * posAcc[idx] / 48000);
                        const int32_t orr = prevR[idx] + (int32_t)((int64_t)(r - prevR[idx]) * posAcc[idx] / 48000);
                        outBuf[outFrames * 2] = (int16_t)ol;
                        outBuf[outFrames * 2 + 1] = (int16_t)orr;
                        ++outFrames;
                        posAcc[idx] += s->rate;
                    }
                    posAcc[idx] -= 48000u;
                    prevL[idx] = l;
                    prevR[idx] = r;
                }
                (void)maxOut;
                if (outFrames > 0) {
                    evo::ServiceApp::onAudioPcm(s->kind, reinterpret_cast<const uint8_t*>(outBuf),
                                                outFrames * 4u, get32(p + 4), g_app());
                }
            }
        }
        if (ms_now() - last_log > 30000) {
            last_log = ms_now();
            say("audio %d: %llu packets, %llu bad, %llu lost", s->type, s->packets, s->bad, s->lost);
        }
    }
    return 0;
}

// ---- Mic (EvoMic 16kHz mono LE -> AirPlay RTP LPCM) ----

static pthread_mutex_t g_mic_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_mic_on = 0;
static int g_mic_sock = -1;
static struct net_addr g_mic_to;
static unsigned char g_mic_key[32];
static int g_mic_rate = 16000;
static int g_mic_channels = 1;
static unsigned g_mic_per_packet = 320;
static unsigned g_mic_pos = 0;
static int g_mic_prev = 0;
static unsigned g_mic_n = 0;
static unsigned g_mic_seq = 0;
static unsigned g_mic_ts = 0;
static unsigned long long g_mic_counter = 0;
static int16_t g_mic_pkt[8192];

}  // namespace

extern "C" {

int screen_open(const unsigned char key[32], unsigned short* port) {
    screen_close();
    memcpy(g_scr_key, key, 32);
    g_scr_listen = net_tcp_listen(0, port);
    if (g_scr_listen < 0) {
        say("screen: no port");
        return -1;
    }
    signal(SIGPIPE, SIG_IGN);
    g_scr_closing = 0;
    g_scr_frames = 0;
    g_scr_params_n = 0;
    g_scr_nal_len = 4;
    if (pthread_create(&g_scr_thread, 0, scr_thread, 0)) {
        net_close(g_scr_listen);
        g_scr_listen = -1;
        return -1;
    }
    g_scr_on = 1;
    return 0;
}

void screen_close(void) {
    if (!g_scr_on) return;
    g_scr_closing = 1;
    pthread_join(g_scr_thread, 0);
    g_scr_on = 0;
    net_close(g_scr_listen);
    g_scr_listen = -1;
}

int audio_rate(unsigned long long format, int* channels) {
    static const int rates[5] = {8000, 16000, 24000, 32000, 44100};
    int bit;
    for (bit = 2; bit < 16; ++bit) {
        if ((format >> bit) & 1) break;
    }
    if (bit <= 11) {
        *channels = (bit % 2) ? 2 : 1;
        return rates[(bit - 2) / 2];
    }
    if (bit == 14 || bit == 15) {
        *channels = (bit == 15) ? 2 : 1;
        return 48000;
    }
    *channels = 0;
    return 0;
}

int audio_start(void) {
    return 0;
}

void audio_stop(void) {
    audio_stream_close(-1);
}

int audio_stream_open(int type, const char* audio_type, unsigned long long format, unsigned long long connection,
                      const unsigned char key[32], unsigned short* data_port, unsigned short* control_port) {
    struct CpAudioStream* s;
    if (type < 100 || type > 102) return -1;
    audio_stream_close(type);
    s = &g_aud[type - 100];
    memset(s, 0, sizeof(*s));
    s->type = type;
    snprintf(s->audio_type, sizeof(s->audio_type), "%s", audio_type ? audio_type : "media");
    s->format = format;
    s->connection = connection;
    s->rate = (unsigned)audio_rate(format, &s->channels);
    if (!s->rate) {
        say("audio %d (%s): format 0x%llx not taken (not LPCM)", type, s->audio_type, format);
        return -1;
    }
    s->kind = (type == 100 && !strcmp(s->audio_type, "media")) ? cp::kAudioStreamMain : cp::kAudioStreamAlt;
    memcpy(s->key, key, 32);
    s->data = net_udp(0, &s->data_port);
    s->control = net_udp(0, &s->control_port);
    if (s->data < 0 || s->control < 0) {
        net_close(s->data);
        net_close(s->control);
        return -1;
    }
    if (pthread_create(&s->thread, 0, aud_stream_thread, s)) {
        net_close(s->data);
        net_close(s->control);
        return -1;
    }
    s->on = 1;
    *data_port = s->data_port;
    *control_port = s->control_port;
    say("audio %d (%s): %u Hz, %d ch, ports %u / %u",
        s->type, s->audio_type, s->rate, s->channels, s->data_port, s->control_port);
    return 0;
}

void audio_stream_close(int type) {
    for (int i = 0; i < 3; ++i) {
        struct CpAudioStream* s = &g_aud[i];
        if (!s->on || (type >= 0 && s->type != type)) continue;
        s->closing = 1;
        pthread_join(s->thread, 0);
        net_close(s->data);
        net_close(s->control);
        say("audio %d (%s): closed after %llu packets", s->type, s->audio_type, s->packets);
        s->on = 0;
    }
}

void audio_feedback(struct bp* streams, unsigned long long ntp) {
    for (int i = 0; i < 3; ++i) {
        const struct CpAudioStream* s = &g_aud[i];
        if (!s->on) continue;
        struct bp* e = bp_add(streams, bp_dict());
        bp_set(e, "type", bp_int(s->type));
        bp_set(e, "sampleRate", bp_int((int)s->rate));
        if (s->started) {
            const long long elapsed = ms_now() - s->origin_ms;
            bp_set(e, "streamConnectionID", bp_uint(s->connection));
            bp_set(e, "timestamp", bp_uint(ntp));
            bp_set(e, "timestampRawNs", bp_int(ms_now() * 1000000LL));
            bp_set(e, "sampleTime",
                   bp_uint((s->first_sample + (unsigned long long)elapsed * s->rate / 1000ULL) & 0xffffffffULL));
        }
    }
}

void mic_start(const struct net_addr* to, const unsigned char key[32], int rate, int channels, int payload_type,
               int frames_per_packet) {
    (void)payload_type;
    mic_stop();
    if (rate < 8000 || channels < 1 || channels > 2) {
        say("mic: format %d Hz %d ch not taken", rate, channels);
        return;
    }
    pthread_mutex_lock(&g_mic_mu);
    g_mic_sock = net_udp(0, 0);
    if (g_mic_sock >= 0) {
        g_mic_to = *to;
        memcpy(g_mic_key, key, 32);
        g_mic_rate = rate;
        g_mic_channels = channels;
        g_mic_per_packet = (frames_per_packet > 0 && frames_per_packet <= 4096) ? (unsigned)frames_per_packet
                                                                               : (unsigned)rate / 50u;
        g_mic_pos = 0;
        g_mic_prev = 0;
        g_mic_n = 0;
        g_mic_seq = 0;
        g_mic_ts = 0;
        g_mic_counter = 0;
        g_mic_on = 1;
    }
    pthread_mutex_unlock(&g_mic_mu);
    if (g_app()) evo::ServiceApp::onMicRequested(true, g_app());
}

void mic_stop(void) {
    pthread_mutex_lock(&g_mic_mu);
    const int wasOn = g_mic_on;
    g_mic_on = 0;
    if (g_mic_sock >= 0) {
        net_close(g_mic_sock);
        g_mic_sock = -1;
    }
    pthread_mutex_unlock(&g_mic_mu);
    if (wasOn && g_app()) evo::ServiceApp::onMicRequested(false, g_app());
}

void input_start(void) {
    // Handled directly by ServiceApp::onKnob / onWheelSkip
}

}  // extern "C"

namespace evo {

void nbtCarPlaySendController(const cp::ControllerHidState& hid) {
    if (!airplay_connected()) return;
    if (hid.siri) {
        airplay_siri();
        return;
    }
    if (hid.playPause) {
        unsigned char r = 3;
        airplay_hid(HID_MEDIA, &r, 1);
        r = 0;
        airplay_hid(HID_MEDIA, &r, 1);
    }
    if (hid.nextTrack) {
        unsigned char r = 4;
        airplay_hid(HID_MEDIA, &r, 1);
        r = 0;
        airplay_hid(HID_MEDIA, &r, 1);
    }
    if (hid.prevTrack) {
        unsigned char r = 5;
        airplay_hid(HID_MEDIA, &r, 1);
        r = 0;
        airplay_hid(HID_MEDIA, &r, 1);
    }
    const int x = hid.dpadLeft ? -1 : (hid.dpadRight ? 1 : 0);
    const int y = hid.dpadUp ? -1 : (hid.dpadDown ? 1 : 0);
    unsigned char r[4];
    r[0] = (unsigned char)((hid.select ? 1 : 0) | (hid.home || hid.menu ? 2 : 0) | (hid.back ? 4 : 0));
    r[1] = (unsigned char)(signed char)x;
    r[2] = (unsigned char)(signed char)y;
    r[3] = (unsigned char)(signed char)hid.knobSteps;
    airplay_hid(HID_KNOB, r, 4);
    if (x != 0 || y != 0 || hid.knobSteps != 0) {
        r[1] = 0;
        r[2] = 0;
        r[3] = 0;
        airplay_hid(HID_KNOB, r, 4);
    }
}

void nbtCarPlaySendMediaSkip(int direction) {
    if (!airplay_connected()) return;
    unsigned char r = (direction > 0) ? 4 : 5;
    airplay_hid(HID_MEDIA, &r, 1);
    r = 0;
    airplay_hid(HID_MEDIA, &r, 1);
}

void nbtCarPlayFeedMicPcm(const uint8_t* pcmLe, size_t len) {
    if (!pcmLe || len < 2) return;
    pthread_mutex_lock(&g_mic_mu);
    if (!g_mic_on || g_mic_sock < 0) {
        pthread_mutex_unlock(&g_mic_mu);
        return;
    }
    const unsigned inRate = 16000u;
    const size_t count = len / 2;
    const int16_t* sm = reinterpret_cast<const int16_t*>(pcmLe);
    unsigned char wire[12 + 4096 * 4 + 16 + 8];
    for (size_t f = 0; f < count; ++f) {
        const int cur = sm[f];
        while (g_mic_pos < (unsigned)g_mic_rate) {
            int v = g_mic_prev + (int)((long long)(cur - g_mic_prev) * g_mic_pos / g_mic_rate);
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            for (int k = 0; k < g_mic_channels; ++k) {
                g_mic_pkt[g_mic_n * (unsigned)g_mic_channels + (unsigned)k] = (int16_t)v;
            }
            if (++g_mic_n == g_mic_per_packet) {
                const unsigned bytes = g_mic_per_packet * 2u * (unsigned)g_mic_channels;
                unsigned char* body = reinterpret_cast<unsigned char*>(g_mic_pkt);
                for (unsigned i = 0; i + 1 < bytes; i += 2) {
                    const unsigned char t = body[i];
                    body[i] = body[i + 1];
                    body[i + 1] = t;
                }
                wire[0] = 0x80;
                wire[1] = 100 & 0x7f;
                put16(wire + 2, g_mic_seq & 0xffff);
                put32(wire + 4, g_mic_ts);
                memset(wire + 8, 0, 4);
                unsigned char nonce[12];
                nonce_counter(nonce, g_mic_counter);
                aead_seal(g_mic_key, nonce, wire + 4, 8, body, bytes, wire + 12);
                put64le(wire + 12 + bytes + 16, g_mic_counter);
                net_sendto(g_mic_sock, wire, (int)(12 + bytes + 16 + 8), &g_mic_to);
                ++g_mic_counter;
                ++g_mic_seq;
                g_mic_ts += g_mic_per_packet;
                g_mic_n = 0;
            }
            g_mic_pos += inRate;
        }
        g_mic_pos -= (unsigned)g_mic_rate;
        g_mic_prev = cur;
    }
    pthread_mutex_unlock(&g_mic_mu);
}

}  // namespace evo
