// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// EntryNav2 touchscreen (UDP 30567) to CarPlay touch events.
#ifndef CP_ENTRYNAV_PLATFORM_EVO_TOUCH_HPP
#define CP_ENTRYNAV_PLATFORM_EVO_TOUCH_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "cp_input.hpp"
#include "evo_touch_frame.hpp"
#include "input_mode.hpp"

namespace evo {

struct UdpView {
    uint32_t src;
    uint16_t sport;
    uint16_t dport;
    const uint8_t* data;
    size_t len;
};

bool parseIpv4Udp(const uint8_t* p, size_t n, UdpView& out);
bool isTouchPdu(const uint8_t* b, size_t n);

cp::TouchEventOut toCanvas(const cp::TouchEventOut& panel, uint32_t panelWidth, uint32_t panelHeight,
                           uint32_t shownWidth, uint32_t shownHeight);

class TouchTracker {
public:
    enum { NS = cp::kTouchMaxContacts };
    TouchTracker(double sx = 1.0, double sy = 1.0, double ox = 0.0, double oy = 0.0, int maxX = 1279, int maxY = 479);
    int feed(const uint8_t* buf, size_t n, cp::TouchEventOut* out, int max);
    int releaseAll(cp::TouchEventOut* out, int max);
    int activeCount() const;
    unsigned messages() const { return messages_; }
    void reset();
    void setPictureStarted(bool started) { pictureStarted_ = started; }

private:
    void fillActive(cp::TouchEventOut& e, int which) const;
    void emitUp(cp::TouchEventOut& e, int k, int x, int y);
    double sx_, sy_, ox_, oy_;
    int maxX_, maxY_;
    bool active_[NS], needDown_[NS], blocked_[NS], pictureStarted_;
    int cx_[NS], cy_[NS];
    cp::TouchReassembler reasm_;
    bool haveMsg_;
    unsigned char prevSeq0_, prevSeq1_;
    unsigned messages_;
};

class EvoTouch {
public:
    typedef void (*Callback)(const cp::TouchEventOut&, void*);
    EvoTouch();
    ~EvoTouch();

    bool start(InputMode mode, Callback cb, void* user);
    void setOwned(bool owned);
    void setPictureStarted(bool started) { pictureStarted_ = started; }
    void stop();
    void summary() const;

private:
    static void* threadMain(void* self);
    void run();
    bool openTap();
    void updateSteal(bool want);
    void handle(const UdpView& u);
    void emit(const cp::TouchEventOut* ev, int n);

    InputMode mode_;
    Callback cb_;
    void* user_;
    pthread_t thread_;
    bool started_;
    std::atomic<bool> running_, owned_, pictureStarted_;
    int tap_, steal_;
    uint32_t peerIp_;
    uint16_t peerPort_;
    bool havePeer_, stealRefused_;
    TouchTracker tracker_;
    unsigned touchPdus_, events_, sent_;
    bool fingerSent_;
};

}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_EVO_TOUCH_HPP
