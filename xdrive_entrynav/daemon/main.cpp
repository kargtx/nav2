#include "vtg_client.h"

#include <iostream>
#include <string>
#include <cstring>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <signal.h>

using namespace xdrive;

static bool g_running = true;

static void sigHandler(int) {
    g_running = false;
}

static std::string stateToString(AwdState state) {
    switch (state) {
        case AwdState::AwdEnabled: return "AWD";
        case AwdState::RwdOnly:    return "RWD";
        default:                   return "UNKNOWN";
    }
}

static void printUsage(const char* prog) {
    std::cout << "xDrive Control Daemon & CLI for BMW G-Series (EntryNav2 / ID6)\n"
              << "Usage: " << prog << " [options]\n\n"
              << "Options:\n"
              << "  --status          Запросить текущий статус полного привода (DID 0xDBE1)\n"
              << "  --disable         Отключить полный привод (100% RWD режим)\n"
              << "  --enable          Включить полный привод (заводской AWD режим)\n"
              << "  --gateway <ip>    Указать IP-адрес шлюза (по умолч. автоопределение или 169.254.21.3)\n"
              << "  --port <port>     Диагностический порт (по умолч. 6801)\n"
              << "  --daemon          Запустить фоновый сервис с Unix-сокетом /tmp/xdrive.sock\n"
              << "  --json            Вывод результата в формате JSON\n"
              << "  --help            Показать эту справку\n";
}

static void runDaemon(const std::string& gatewayIp, int port) {
    const char* sockPath = "/tmp/xdrive.sock";
    unlink(sockPath);

    int serverFd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (serverFd < 0) {
        std::cerr << "Failed to create Unix socket\n";
        return;
    }

    struct sockaddr_un addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, sockPath, sizeof(addr.sun_path) - 1);

    if (bind(serverFd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        std::cerr << "Failed to bind Unix socket to " << sockPath << "\n";
        close(serverFd);
        return;
    }

    if (listen(serverFd, 5) < 0) {
        std::cerr << "Failed to listen on Unix socket\n";
        close(serverFd);
        return;
    }

    signal(SIGINT, sigHandler);
    signal(SIGTERM, sigHandler);

    std::cout << "xDrive daemon started on " << sockPath << " (Gateway: " << (gatewayIp.empty() ? "auto" : gatewayIp) << ")\n";

    VtgClient client(gatewayIp, port);

    while (g_running) {
        struct sockaddr_un clientAddr;
        socklen_t clientLen = sizeof(clientAddr);
        int clientFd = accept(serverFd, (struct sockaddr*)&clientAddr, &clientLen);
        if (clientFd < 0) {
            if (!g_running) break;
            continue;
        }

        char buffer[256];
        ssize_t bytesRead = read(clientFd, buffer, sizeof(buffer) - 1);
        if (bytesRead > 0) {
            buffer[bytesRead] = '\0';
            std::string cmd(buffer);
            // Trim whitespace
            while (!cmd.empty() && (cmd.back() == '\n' || cmd.back() == '\r' || cmd.back() == ' ')) {
                cmd.pop_back();
            }

            VtgOperationResult res;
            if (cmd == "STATUS") {
                res = client.queryStatus();
            } else if (cmd == "DISABLE") {
                res = client.disableAwd();
            } else if (cmd == "ENABLE") {
                res = client.enableAwd();
            } else {
                res.success = false;
                res.state = AwdState::Unknown;
                res.message = "Unknown command: " + cmd;
            }

            std::string jsonResp = "{\"success\":" + std::string(res.success ? "true" : "false") +
                                   ",\"state\":\"" + stateToString(res.state) + "\"" +
                                   ",\"nrc\":" + std::to_string(res.nrc) +
                                   ",\"message\":\"" + res.message + "\"}\n";

            write(clientFd, jsonResp.c_str(), jsonResp.size());
        }
        close(clientFd);
    }

    close(serverFd);
    unlink(sockPath);
    std::cout << "xDrive daemon stopped cleanly.\n";
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        printUsage(argv[0]);
        return 1;
    }

    std::string gatewayIp = "";
    int port = 6801;
    bool isStatus = false;
    bool isDisable = false;
    bool isEnable = false;
    bool isDaemon = false;
    bool isJson = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--status") {
            isStatus = true;
        } else if (arg == "--disable") {
            isDisable = true;
        } else if (arg == "--enable") {
            isEnable = true;
        } else if (arg == "--daemon") {
            isDaemon = true;
        } else if (arg == "--json") {
            isJson = true;
        } else if (arg == "--gateway" && i + 1 < argc) {
            gatewayIp = argv[++i];
        } else if (arg == "--port" && i + 1 < argc) {
            port = std::stoi(argv[++i]);
        } else if (arg == "--help" || arg == "-h") {
            printUsage(argv[0]);
            return 0;
        } else {
            std::cerr << "Неизвестный параметр: " << arg << "\n";
            printUsage(argv[0]);
            return 1;
        }
    }

    if (isDaemon) {
        runDaemon(gatewayIp, port);
        return 0;
    }

    VtgClient client(gatewayIp, port);
    VtgOperationResult res;

    if (isStatus) {
        res = client.queryStatus();
    } else if (isDisable) {
        res = client.disableAwd();
    } else if (isEnable) {
        res = client.enableAwd();
    } else {
        printUsage(argv[0]);
        return 1;
    }

    if (isJson) {
        std::cout << "{\"success\":" << (res.success ? "true" : "false")
                  << ",\"state\":\"" << stateToString(res.state) << "\""
                  << ",\"nrc\":" << (int)res.nrc
                  << ",\"message\":\"" << res.message << "\"}\n";
    } else {
        std::cout << "====================================================\n"
                  << "  xDrive Control BMW G-Series Result\n"
                  << "====================================================\n"
                  << "Статус:       " << (res.success ? "УСПЕХ" : "ОШИБКА") << "\n"
                  << "Текущий режим: " << stateToString(res.state) << "\n"
                  << "Сообщение:    " << res.message << "\n";
        if (res.nrc != 0) {
            std::cout << "Код ошибки NRC: 0x" << std::hex << (int)res.nrc << std::dec << "\n";
        }
        std::cout << "====================================================\n";
    }

    return res.success ? 0 : 2;
}
