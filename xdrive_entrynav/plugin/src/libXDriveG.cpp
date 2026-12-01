#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <iostream>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace bmw {

// Minimal definitions matching BMW ID6 PluginApp ABI
struct Parcel;
struct TextID {
    uint32_t id;
    explicit TextID(uint32_t i) : id(i) {}
};

struct ImageID {
    uint32_t id;
    explicit ImageID(uint32_t i) : id(i) {}
};

template<typename R, typename... Args>
class Delegate {
public:
    typedef R (*FuncPtr)(void*, Args...);
    Delegate(void* obj, FuncPtr fn) : m_obj(obj), m_fn(fn) {}
    R operator()(Args... args) const {
        return m_fn(m_obj, args...);
    }
private:
    void* m_obj;
    FuncPtr m_fn;
};

class PluginApp {
public:
    virtual ~PluginApp() {}
    virtual void onInit() = 0;
    virtual void onFinalize() = 0;

    void updateModel(uint32_t modelId, bool val);
    void updateModel(uint32_t modelId, const TextID& textId);
    void updateModel(uint32_t modelId, const ImageID& imgId);
    void updateModel(uint32_t modelId, const char* str);
    void triggerEvent(uint32_t eventId);

    void addHandler(uint32_t actionId, const Delegate<bool, const Parcel&>& handler);
};

} // namespace bmw

namespace xdrive {

// IPC Client to communicate with /tmp/xdrive.sock or spawn CLI
class DaemonClient {
public:
    static std::string sendCommand(const std::string& cmd) {
        int sock = socket(AF_UNIX, SOCK_STREAM, 0);
        if (sock < 0) return "";

        struct sockaddr_un addr;
        std::memset(&addr, 0, sizeof(addr));
        addr.sun_family = AF_UNIX;
        strncpy(addr.sun_path, "/tmp/xdrive.sock", sizeof(addr.sun_path) - 1);

        if (connect(sock, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
            close(sock);
            // Fallback: execute /opt/xdrive/bin/xdrive_cli
            std::string cliCmd;
            if (cmd == "STATUS") cliCmd = "/opt/xdrive/bin/xdrive_cli --status --json 2>/dev/null";
            else if (cmd == "DISABLE") cliCmd = "/opt/xdrive/bin/xdrive_cli --disable --json 2>/dev/null";
            else if (cmd == "ENABLE") cliCmd = "/opt/xdrive/bin/xdrive_cli --enable --json 2>/dev/null";
            else return "";

            FILE* pipe = popen(cliCmd.c_str(), "r");
            if (!pipe) return "";
            char buffer[512];
            std::string result = "";
            while (fgets(buffer, sizeof(buffer), pipe) != NULL) {
                result += buffer;
            }
            pclose(pipe);
            return result;
        }

        std::string req = cmd + "\n";
        write(sock, req.c_str(), req.size());

        char buf[512];
        ssize_t n = read(sock, buf, sizeof(buf) - 1);
        close(sock);

        if (n <= 0) return "";
        buf[n] = '\0';
        return std::string(buf);
    }
};

class XDrivePluginApp : public bmw::PluginApp {
public:
    XDrivePluginApp() {}
    virtual ~XDrivePluginApp() {}

    virtual void onInit() override {
        // Register Action Handlers defined in XDriveG.xml
        // Action 2: Entry Button Click
        addHandler(2, bmw::Delegate<bool, const bmw::Parcel&>(this, &XDrivePluginApp::onActionEntry));
        // Action 21: Button "Disable AWD (100% RWD)"
        addHandler(21, bmw::Delegate<bool, const bmw::Parcel&>(this, &XDrivePluginApp::onActionDisableAwd));
        // Action 22: Button "Enable AWD (Stock AWD)"
        addHandler(22, bmw::Delegate<bool, const bmw::Parcel&>(this, &XDrivePluginApp::onActionEnableAwd));
        // Action 23: Button "Refresh Status"
        addHandler(23, bmw::Delegate<bool, const bmw::Parcel&>(this, &XDrivePluginApp::onActionRefreshStatus));

        // Initial UI models setup
        updateModel(40, "Статус: Нажмите 'Обновить статус'");
        updateModel(41, "G-кузов: переключение строго при заглушенном двигателе (3x Start без тормоза)");
    }

    virtual void onFinalize() override {
        // Clean shutdown
    }

private:
    static bool onActionEntry(void* obj, const bmw::Parcel&) {
        auto* app = static_cast<XDrivePluginApp*>(obj);
        app->refreshStatus();
        return true;
    }

    static bool onActionDisableAwd(void* obj, const bmw::Parcel&) {
        auto* app = static_cast<XDrivePluginApp*>(obj);
        app->updateModel(40, "Отключение полного привода... Пожалуйста, подождите.");
        std::string resp = DaemonClient::sendCommand("DISABLE");
        app->handleResponse(resp, "100% RWD режим успешно активирован!");
        return true;
    }

    static bool onActionEnableAwd(void* obj, const bmw::Parcel&) {
        auto* app = static_cast<XDrivePluginApp*>(obj);
        app->updateModel(40, "Включение полного привода... Пожалуйста, подождите.");
        std::string resp = DaemonClient::sendCommand("ENABLE");
        app->handleResponse(resp, "Заводской полный привод (AWD) успешно включен!");
        return true;
    }

    static bool onActionRefreshStatus(void* obj, const bmw::Parcel&) {
        auto* app = static_cast<XDrivePluginApp*>(obj);
        app->refreshStatus();
        return true;
    }

    void refreshStatus() {
        updateModel(40, "Опрос блока VTG (0x29)...");
        std::string resp = DaemonClient::sendCommand("STATUS");
        handleResponse(resp, "");
    }

    void handleResponse(const std::string& jsonResp, const std::string& defaultSuccessMsg) {
        if (jsonResp.empty()) {
            updateModel(40, "Ошибка: демон /opt/xdrive/bin/xdrive_cli не отвечает.");
            updateModel(41, "Убедитесь, что зажигание включено и шлюз доступен.");
            return;
        }

        // Simple JSON parsing
        bool success = (jsonResp.find("\"success\":true") != std::string::npos);
        size_t statePos = jsonResp.find("\"state\":\"");
        std::string state = "UNKNOWN";
        if (statePos != std::string::npos) {
            size_t endQuote = jsonResp.find("\"", statePos + 9);
            if (endQuote != std::string::npos) {
                state = jsonResp.substr(statePos + 9, endQuote - (statePos + 9));
            }
        }

        size_t msgPos = jsonResp.find("\"message\":\"");
        std::string msg = "";
        if (msgPos != std::string::npos) {
            size_t endQuote = jsonResp.find("\"", msgPos + 11);
            if (endQuote != std::string::npos) {
                msg = jsonResp.substr(msgPos + 11, endQuote - (msgPos + 11));
            }
        }

        if (success) {
            if (state == "RWD") {
                updateModel(40, "ТЕКУЩИЙ РЕЖИМ: 100% RWD (xDrive отключен)");
            } else if (state == "AWD") {
                updateModel(40, "ТЕКУЩИЙ РЕЖИМ: AWD Stock (xDrive активен)");
            } else {
                updateModel(40, ("Статус: " + state).c_str());
            }
            updateModel(41, defaultSuccessMsg.empty() ? msg.c_str() : defaultSuccessMsg.c_str());
        } else {
            updateModel(40, "ОШИБКА ВЫПОЛНЕНИЯ ОПЕРАЦИИ!");
            updateModel(41, msg.empty() ? "Проверьте условия: двигатель заглушен, 3x Start без тормоза!" : msg.c_str());
        }
    }
};

} // namespace xdrive

// Plugin entry point symbol expected by BMW HMI loader
extern "C" {
    void* pluginAppInfo() {
        static xdrive::XDrivePluginApp instance;
        return &instance;
    }
}
