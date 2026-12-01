#include "diag_client.hpp"

#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace entrynav;

static volatile sig_atomic_t g_running = 1;

static void sigHandler(int) {
    g_running = 0;
}

static std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (c != '\n' && c != '\r') out += c;
    }
    return out;
}

static std::string formatFaultReadJson(const FaultReadResult& res) {
    std::ostringstream os;
    os << "{\"ok\":" << (res.success ? "true" : "false")
       << ",\"ecu\":" << static_cast<int>(res.ecuAddr)
       << ",\"count\":" << res.dtcs.size()
       << ",\"err\":\"" << jsonEscape(res.errorMessage) << "\""
       << ",\"dtcs\":[";
    for (size_t i = 0; i < res.dtcs.size(); ++i) {
        if (i > 0) os << ",";
        const auto& d = res.dtcs[i];
        os << "{\"code\":\"" << d.hexCode << "\""
           << ",\"active\":" << (d.active ? "true" : "false")
           << ",\"desc\":\"" << jsonEscape(d.description) << "\"}";
    }
    os << "]}\n";
    return os.str();
}

static std::string formatBoostJson(const BoostLiveData& d) {
    char buf[512];
    snprintf(buf, sizeof(buf),
             "{\"ok\":%s,\"err\":\"%s\",\"bar\":%.2f,\"psi\":%.1f,\"rpm\":%d,"
             "\"oil\":%d,\"has_oil\":%s,\"coolant\":%d,\"iat\":%d,\"volt\":%.1f,\"load\":%d}\n",
             d.success ? "true" : "false",
             jsonEscape(d.errorMessage).c_str(),
             d.boostBar, d.boostPsi, d.rpm,
             d.oilTempC, d.hasOilTemp ? "true" : "false",
             d.coolantTempC, d.iatTempC, d.voltage, d.loadPct);
    return std::string(buf);
}

static std::string handleCommand(DiagClient& client, const std::string& cmd) {
    if (cmd == "PING") {
        return "{\"ok\":true,\"msg\":\"entrynav_diagd ready\"}\n";
    }
    if (cmd.rfind("FAULT_READ", 0) == 0) {
        uint8_t ecu = ADDR_DME;
        if (cmd.size() > 11) {
            unsigned val = 0;
            if (sscanf(cmd.c_str() + 11, "%x", &val) == 1) {
                ecu = static_cast<uint8_t>(val & 0xFF);
            }
        }
        return formatFaultReadJson(client.readFaults(ecu));
    }
    if (cmd.rfind("FAULT_CLEAR", 0) == 0) {
        uint8_t ecu = ADDR_DME;
        if (cmd.size() > 12) {
            unsigned val = 0;
            if (sscanf(cmd.c_str() + 12, "%x", &val) == 1) {
                ecu = static_cast<uint8_t>(val & 0xFF);
            }
        }
        std::string msg;
        bool ok = client.clearFaults(ecu, msg);
        return std::string("{\"ok\":") + (ok ? "true" : "false") +
               ",\"msg\":\"" + jsonEscape(msg) + "\"}\n";
    }
    if (cmd == "BOOST_LIVE") {
        return formatBoostJson(client.readBoostLive());
    }
    return "{\"ok\":false,\"err\":\"Unknown command\"}\n";
}

static int runDaemon(const std::string& gatewayIp, int port) {
    const char* sockPath = "/tmp/entrynav_diag.sock";
    unlink(sockPath);

    int serverFd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (serverFd < 0) {
        std::cerr << "Failed to create Unix socket\n";
        return 1;
    }

    struct sockaddr_un addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, sockPath, sizeof(addr.sun_path) - 1);

    if (bind(serverFd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0 ||
        listen(serverFd, 8) < 0) {
        std::cerr << "Failed to bind/listen on " << sockPath << "\n";
        close(serverFd);
        return 1;
    }

    signal(SIGINT, sigHandler);
    signal(SIGTERM, sigHandler);

    DiagClient client(gatewayIp, port);

    while (g_running) {
        int clientFd = accept(serverFd, nullptr, nullptr);
        if (clientFd < 0) {
            if (!g_running) break;
            continue;
        }
        char buf[256];
        ssize_t n = read(clientFd, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            std::string cmd(buf);
            while (!cmd.empty() && (cmd.back() == '\n' || cmd.back() == '\r' || cmd.back() == ' ')) {
                cmd.pop_back();
            }
            std::string resp = handleCommand(client, cmd);
            write(clientFd, resp.c_str(), resp.size());
        }
        close(clientFd);
    }

    close(serverFd);
    unlink(sockPath);
    return 0;
}

int main(int argc, char* argv[]) {
    std::string gatewayIp;
    int port = 6801;
    std::string cmd;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--daemon") {
            return runDaemon(gatewayIp, port);
        } else if (a == "--fault-read") {
            cmd = "FAULT_READ";
        } else if (a == "--fault-read-egs") {
            cmd = "FAULT_READ 18";
        } else if (a == "--fault-clear") {
            cmd = "FAULT_CLEAR";
        } else if (a == "--boost-live") {
            cmd = "BOOST_LIVE";
        } else if (a == "--gateway" && i + 1 < argc) {
            gatewayIp = argv[++i];
        } else if (a == "--port" && i + 1 < argc) {
            port = std::stoi(argv[++i]);
        }
    }

    if (cmd.empty()) {
        std::cout << "entrynav_diagd [--daemon | --fault-read | --fault-read-egs | --fault-clear | --boost-live]\n";
        return 1;
    }

    DiagClient client(gatewayIp, port);
    std::cout << handleCommand(client, cmd);
    return 0;
}
