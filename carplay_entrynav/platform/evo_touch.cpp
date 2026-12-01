// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// EntryNav2 touchscreen (UDP 30567) to CarPlay touch events.
#include "evo_touch.hpp"

#include <arpa/inet.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "evo_log.hpp"

#ifndef SO_REUSEPORT
#define SO_REUSEPORT 15
#endif

namespace evo {

static const uint16_t kTouchPort = 30567;

bool parseIpv4Udp(const uint8_t* p, size_t n, UdpView& out) {
    if (!p || n < 20 || (p[0] >> 4) != 4) return false;
    const size_t ihl = static_cast<size_t>(p[0] & 0x0f) * 4;
    const size_t total = (static_cast<size_t>(p[2]) << 8) | p[3];
    if (ihl < 20 || total < ihl + 8 || total > n || p[9] != 17) return false;
    if (((static_cast<unsigned>(p[6]) << 8) | p[7]) & 0x3fff) return false;
    const uint8_t* u = p + ihl;
    const size_t ulen = (static_cast<size_t>(u[4]) << 8) | u[5];
    if (ulen < 8 || ihl + ulen > total) return false;
    out.src = (static_cast<uint32_t>(p[12]) << 24) | (static_cast<uint32_t>(p[13]) << 16) |
              (static_cast<uint32_t>(p[14]) << 8) | p[15];
    out.sport = static_cast<uint16_t>((u[0] << 8) | u[1]);
    out.dport = static_cast<uint16_t>((u[2] << 8) | u[3]);
    out.data = u + 8;
    out.len = ulen - 8;
    return true;
}

bool isTouchPdu(const uint8_t* b, size_t n) {
    return n >= 4 && b[0] == 0xB0 && b[1] == 0x04 && b[2] == 0x80 && b[3] == 0x02;
}

static int clampi(double v, int lo, int hi) {
    const int i = static_cast<int>(v < 0 ? v - 0.5 : v + 0.5);
    return i < lo ? lo : (i > hi ? hi : i);
}

TouchTracker::TouchTracker(double sx, double sy, double ox, double oy, int maxX, int maxY)
    : sx_(sx), sy_(sy), ox_(ox), oy_(oy), maxX_(maxX), maxY_(maxY), pictureStarted_(true) {
    reset();
}

void TouchTracker::reset() {
    for (int j = 0; j < NS; ++j) {
        active_[j] = needDown_[j] = blocked_[j] = false;
        cx_[j] = cy_[j] = 0;
    }
    reasm_ = cp::TouchReassembler();
    haveMsg_ = false;
    prevSeq0_ = prevSeq1_ = 0;
    messages_ = 0;
}

int TouchTracker::activeCount() const {
    int n = 0;
    for (int j = 0; j < NS; ++j) {
        if (active_[j]) ++n;
    }
    return n;
}

cp::TouchEventOut toCanvas(const cp::TouchEventOut& panel, uint32_t panelWidth, uint32_t panelHeight,
                           uint32_t shownWidth, uint32_t shownHeight) {
    cp::TouchEventOut out = panel;
    if (!panelWidth || !panelHeight) return out;
    for (int i = 0; i < panel.n && i < cp::kTouchMaxContacts; ++i) {
        out.p[i].x = panel.p[i].x * static_cast<int>(shownWidth) / static_cast<int>(panelWidth);
        out.p[i].y = panel.p[i].y * static_cast<int>(shownHeight) / static_cast<int>(panelHeight);
    }
    return out;
}

void TouchTracker::fillActive(cp::TouchEventOut& e, int which) const {
    e.n = 0;
    e.index = 0;
    e.action = 2;
    for (int j = 0; j < NS && e.n < NS; ++j) {
        if (active_[j]) {
            if (j == which) e.index = e.n;
            e.p[e.n].id = j;
            e.p[e.n].x = cx_[j];
            e.p[e.n].y = cy_[j];
            ++e.n;
        }
    }
}

void TouchTracker::emitUp(cp::TouchEventOut& e, int k, int x, int y) {
    cx_[k] = x;
    cy_[k] = y;
    const int cnt = activeCount();
    fillActive(e, k);
    e.action = cnt <= 1 ? 1 : 6;
    active_[k] = false;
}

int TouchTracker::releaseAll(cp::TouchEventOut* evs, int max) {
    int ne = 0;
    for (int k = 0; k < NS && ne < max; ++k) {
        if (active_[k]) {
            emitUp(evs[ne++], k, cx_[k], cy_[k]);
            needDown_[k] = true;
        }
    }
    return ne;
}

int TouchTracker::feed(const uint8_t* buf, size_t n, cp::TouchEventOut* evs, int max) {
    if (!isTouchPdu(buf, n)) return -1;
    cp::TouchMsg msgs[cp::kTouchMaxMsgs];
    const int nm = reasm_.feed(buf, n, msgs, cp::kTouchMaxMsgs);
    if (nm < 0) return -1;
    int ne = 0;
    for (int mi = 0; mi < nm; ++mi) {
        if (haveMsg_ && msgs[mi].seq0 == prevSeq0_) continue;
        const bool contiguous = haveMsg_ && msgs[mi].seq0 == static_cast<unsigned char>(prevSeq1_ + 1);
        haveMsg_ = true;
        prevSeq0_ = msgs[mi].seq0;
        prevSeq1_ = msgs[mi].seq1;
        cp::TouchContact c[NS];
        int declared = 0;
        const int nc = cp::parseTouchStream(msgs[mi], c, NS, &declared);
        if (nc < 0) continue;
        ++messages_;
        int nx[NS], ny[NS], st[NS];
        bool seen[NS];
        for (int j = 0; j < NS; ++j) {
            st[j] = 0;
            seen[j] = false;
            nx[j] = cx_[j];
            ny[j] = cy_[j];
        }
        for (int k = 0; k < nc; ++k) {
            const int id = c[k].id;
            seen[id] = true;
            st[id] = c[k].state;
            nx[id] = clampi(c[k].x * sx_ + ox_, 0, maxX_);
            ny[id] = clampi(c[k].y * sy_ + oy_, 0, maxY_);
        }
        for (int k = 0; k < NS; ++k) {
            if (!seen[k] || st[k] == 3) blocked_[k] = false;
            else if (blocked_[k] || !pictureStarted_) {
                blocked_[k] = true;
                seen[k] = false;
            }
        }
        for (int k = 0; k < NS; ++k) {
            if (seen[k] && st[k] == 1 && active_[k] && contiguous) st[k] = 2;
            if (seen[k] && st[k] != 2) needDown_[k] = false;
        }
        for (int k = 0; k < NS && ne < max; ++k) {
            if (active_[k] && (!seen[k] || st[k] == 1)) {
                emitUp(evs[ne++], k, cx_[k], cy_[k]);
                if (!seen[k]) needDown_[k] = true;
            }
        }
        for (int k = 0; k < NS && ne < max; ++k) {
            if (seen[k] && st[k] == 2 && !active_[k] && needDown_[k] && contiguous) continue;
            if (seen[k] && (st[k] == 1 || (st[k] == 2 && !active_[k]))) {
                const int before = activeCount();
                active_[k] = true;
                needDown_[k] = false;
                cx_[k] = nx[k];
                cy_[k] = ny[k];
                cp::TouchEventOut& e = evs[ne++];
                fillActive(e, k);
                e.action = before == 0 ? 0 : 5;
            }
        }
        bool moved = false;
        for (int k = 0; k < NS; ++k) {
            if (seen[k] && st[k] == 2 && active_[k] && (nx[k] != cx_[k] || ny[k] != cy_[k])) {
                cx_[k] = nx[k];
                cy_[k] = ny[k];
                moved = true;
            }
        }
        if (moved && ne < max) {
            fillActive(evs[ne], -1);
            evs[ne++].action = 2;
        }
        for (int k = 0; k < NS && ne < max; ++k) {
            if (seen[k] && st[k] == 3 && active_[k]) emitUp(evs[ne++], k, nx[k], ny[k]);
        }
    }
    return ne;
}

EvoTouch::EvoTouch()
    : mode_(INPUT_OFF),
      cb_(nullptr),
      user_(nullptr),
      started_(false),
      running_(false),
      owned_(false),
      pictureStarted_(true),
      tap_(-1),
      steal_(-1),
      peerIp_(0),
      peerPort_(0),
      havePeer_(false),
      stealRefused_(false),
      tracker_(1.0, 1.0, 0.0, 0.0, 1279, 479),
      touchPdus_(0),
      events_(0),
      sent_(0),
      fingerSent_(false) {}

EvoTouch::~EvoTouch() {
    stop();
}

bool EvoTouch::openTap() {
    tap_ = socket(PF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC, htons(ETH_P_IP));
    if (tap_ < 0) {
        ELOG("Touch", "AF_PACKET open failed: %s", strerror(errno));
        return false;
    }
    struct sock_filter code[] = {
        {BPF_LD | BPF_B | BPF_ABS, 0, 0, 9},
        {BPF_JMP | BPF_JEQ | BPF_K, 0, 6, 17},
        {BPF_LD | BPF_H | BPF_ABS, 0, 0, 6},
        {BPF_JMP | BPF_JSET | BPF_K, 4, 0, 0x3fff},
        {BPF_LDX | BPF_B | BPF_MSH, 0, 0, 0},
        {BPF_LD | BPF_H | BPF_IND, 0, 0, 2},
        {BPF_JMP | BPF_JEQ | BPF_K, 0, 1, kTouchPort},
        {BPF_RET | BPF_K, 0, 0, 0xffff},
        {BPF_RET | BPF_K, 0, 0, 0},
    };
    struct sock_fprog prog;
    prog.len = sizeof(code) / sizeof(code[0]);
    prog.filter = code;
    if (setsockopt(tap_, SOL_SOCKET, SO_ATTACH_FILTER, &prog, sizeof(prog)) != 0) {
        close(tap_);
        tap_ = -1;
        return false;
    }
    return true;
}

bool EvoTouch::start(InputMode mode, Callback cb, void* user) {
    if (started_ || mode == INPUT_OFF) return mode == INPUT_OFF;
    mode_ = mode;
    cb_ = cb;
    user_ = user;
    if (!openTap()) return false;
    running_ = true;
    if (pthread_create(&thread_, nullptr, threadMain, this) != 0) {
        running_ = false;
        close(tap_);
        tap_ = -1;
        return false;
    }
    started_ = true;
    return true;
}

void EvoTouch::setOwned(bool owned) {
    owned_ = owned;
}

void EvoTouch::stop() {
    if (!started_) return;
    running_ = false;
    pthread_join(thread_, nullptr);
    started_ = false;
    updateSteal(false);
    if (tap_ >= 0) {
        close(tap_);
        tap_ = -1;
    }
}

void EvoTouch::summary() const {
    ELOG("Touch", "summary: mode=%s touch_pdus=%u events=%u sent=%u", inputModeName(mode_), touchPdus_, events_, sent_);
}

void* EvoTouch::threadMain(void* self) {
    static_cast<EvoTouch*>(self)->run();
    return nullptr;
}

void EvoTouch::updateSteal(bool want) {
    if (!want || mode_ != INPUT_FORWARD || !havePeer_) {
        if (steal_ >= 0) {
            close(steal_);
            steal_ = -1;
        }
        return;
    }
    if (steal_ >= 0 || stealRefused_) return;
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s < 0) return;
    const int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &on, sizeof(on));
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(kTouchPort);
    a.sin_addr.s_addr = INADDR_ANY;
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        stealRefused_ = true;
        close(s);
        return;
    }
    sockaddr_in peer;
    memset(&peer, 0, sizeof(peer));
    peer.sin_family = AF_INET;
    peer.sin_port = htons(peerPort_);
    peer.sin_addr.s_addr = htonl(peerIp_);
    if (connect(s, reinterpret_cast<sockaddr*>(&peer), sizeof(peer)) != 0) {
        close(s);
        return;
    }
    steal_ = s;
}

void EvoTouch::emit(const cp::TouchEventOut* ev, int n) {
    if (mode_ != INPUT_FORWARD || !cb_) return;
    for (int i = 0; i < n; ++i) {
        if (ev[i].action == 0) fingerSent_ = true;
        else if (ev[i].action == 1) fingerSent_ = false;
        cb_(ev[i], user_);
        ++sent_;
    }
}

void EvoTouch::handle(const UdpView& u) {
    if (!isTouchPdu(u.data, u.len)) return;
    ++touchPdus_;
    if (!havePeer_) {
        peerIp_ = u.src;
        peerPort_ = u.sport;
        havePeer_ = true;
    }
    tracker_.setPictureStarted(pictureStarted_);
    cp::TouchEventOut ev[16];
    const int ne = tracker_.feed(u.data, u.len, ev, 16);
    if (ne > 0) {
        events_ += static_cast<unsigned>(ne);
        if (owned_) emit(ev, ne);
    }
}

void EvoTouch::run() {
    uint8_t buf[2048];
    while (running_) {
        updateSteal(owned_);
        if (!owned_ && fingerSent_) {
            cp::TouchEventOut ev[cp::kTouchMaxContacts];
            const int ne = tracker_.releaseAll(ev, cp::kTouchMaxContacts);
            if (ne > 0) emit(ev, ne);
        }
        struct pollfd p = {tap_, POLLIN, 0};
        if (poll(&p, 1, 50) <= 0) continue;
        const ssize_t n = recv(tap_, buf, sizeof(buf), MSG_DONTWAIT);
        if (n <= 0) continue;
        UdpView u;
        if (parseIpv4Udp(buf, static_cast<size_t>(n), u) && u.dport == kTouchPort) handle(u);
    }
}

}  // namespace evo
