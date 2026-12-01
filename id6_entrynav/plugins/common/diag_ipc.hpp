#ifndef ENTRYNAV_DIAG_IPC_HPP
#define ENTRYNAV_DIAG_IPC_HPP

#include <cstdio>
#include <cstring>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace entrynav {
namespace ipc {

inline void ensureDaemonRunning() {
    if (access("/tmp/entrynav_diag.sock", F_OK) == 0) {
        return;
    }
    if (access("/opt/entrynav_apps/bin/entrynav_diagd", X_OK) == 0) {
        pid_t pid = fork();
        if (pid == 0) {
            setsid();
            execl("/opt/entrynav_apps/bin/entrynav_diagd", "entrynav_diagd", "--daemon", nullptr);
            _exit(127);
        }
        usleep(120000);
    }
}

inline std::string sendCommand(const std::string& cmd) {
    ensureDaemonRunning();

    int sock = socket(AF_UNIX, SOCK_STREAM, 0);
    if (sock >= 0) {
        struct sockaddr_un addr;
        memset(&addr, 0, sizeof(addr));
        addr.sun_family = AF_UNIX;
        strncpy(addr.sun_path, "/tmp/entrynav_diag.sock", sizeof(addr.sun_path) - 1);

        struct timeval tv;
        tv.tv_sec = 4;
        tv.tv_usec = 0;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        if (connect(sock, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0) {
            std::string req = cmd + "\n";
            write(sock, req.c_str(), req.size());
            std::string out;
            char buf[512];
            ssize_t n;
            while ((n = read(sock, buf, sizeof(buf) - 1)) > 0) {
                buf[n] = '\0';
                out += buf;
                if (out.find('\n') != std::string::npos) break;
            }
            close(sock);
            if (!out.empty()) return out;
        } else {
            close(sock);
        }
    }

    // Fallback to direct CLI invocation
    std::string cli;
    if (cmd == "FAULT_READ") cli = "/opt/entrynav_apps/bin/entrynav_diagd --fault-read 2>/dev/null";
    else if (cmd == "FAULT_READ 18") cli = "/opt/entrynav_apps/bin/entrynav_diagd --fault-read-egs 2>/dev/null";
    else if (cmd == "FAULT_CLEAR") cli = "/opt/entrynav_apps/bin/entrynav_diagd --fault-clear 2>/dev/null";
    else if (cmd == "BOOST_LIVE") cli = "/opt/entrynav_apps/bin/entrynav_diagd --boost-live 2>/dev/null";
    else return "";

    FILE* p = popen(cli.c_str(), "r");
    if (!p) return "";
    std::string out;
    char buf[512];
    while (fgets(buf, sizeof(buf), p) != nullptr) {
        out += buf;
    }
    pclose(p);
    return out;
}

inline std::string jsonStr(const std::string& json, const char* key) {
    std::string pat = std::string("\"") + key + "\":\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return "";
    pos += pat.size();
    size_t end = json.find('"', pos);
    if (end == std::string::npos) return "";
    return json.substr(pos, end - pos);
}

inline bool jsonBool(const std::string& json, const char* key) {
    std::string pat = std::string("\"") + key + "\":true";
    return json.find(pat) != std::string::npos;
}

inline int jsonInt(const std::string& json, const char* key, int defVal = 0) {
    std::string pat = std::string("\"") + key + "\":";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return defVal;
    int val = defVal;
    if (sscanf(json.c_str() + pos + pat.size(), "%d", &val) == 1) return val;
    return defVal;
}

inline double jsonDouble(const std::string& json, const char* key, double defVal = 0.0) {
    std::string pat = std::string("\"") + key + "\":";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return defVal;
    double val = defVal;
    if (sscanf(json.c_str() + pos + pat.size(), "%lf", &val) == 1) return val;
    return defVal;
}

} // namespace ipc
} // namespace entrynav

#endif
