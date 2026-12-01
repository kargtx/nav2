// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Minimal zero-dependency mDNS responder (_airplay._tcp) and browser (_carplay-ctrl._tcp)
// + CarPlay connect-out (GET /ctrl-int/1/connect), ported from lvalen91/carplayd rx_connect.rs.
#ifndef CP_ENTRYNAV_PLATFORM_CP_MDNS_HPP
#define CP_ENTRYNAV_PLATFORM_CP_MDNS_HPP

#include <pthread.h>
#include <stdint.h>

#include <atomic>
#include <string>

namespace evo {

class CpMdnsDiscovery {
public:
    CpMdnsDiscovery();
    ~CpMdnsDiscovery();

    bool start(const std::string& ifName, uint16_t rtspPort = 5000);
    void stop();

private:
    static void* threadStub(void* user);
    void loop();

    std::string ifName_;
    uint16_t rtspPort_;
    std::atomic<bool> running_;
    bool started_;
    pthread_t thread_;
};

}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_CP_MDNS_HPP
