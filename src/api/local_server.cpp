#include "api/local_server.hpp"
#include "utils/logger.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

namespace om {

static std::string read_file_str(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

LocalServer::LocalServer(HidppDevice& dev, ProfileManager& pm, OverlayConfig& ov_cfg)
    : dev_(dev), pm_(pm), ov_cfg_(ov_cfg) {}

LocalServer::~LocalServer() {
    stop();
}

bool LocalServer::start(uint16_t port) {
    port_ = port;
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    running_ = true;
    thread_ = std::thread(&LocalServer::run_loop, this);
    Logger::info("API", "Local Web/API server listening on http://127.0.0.1:" + std::to_string(port_));
    return true;
}

void LocalServer::stop() {
    running_ = false;
    if (thread_.joinable()) thread_.join();
    WSACleanup();
}

void LocalServer::run_loop() {
    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (srv == INVALID_SOCKET) return;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port_);

    if (bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(srv, 8) == SOCKET_ERROR) {
        closesocket(srv);
        return;
    }

    u_long nonblock = 1;
    ioctlsocket(srv, FIONBIO, &nonblock);

    while (running_) {
        SOCKET cli = accept(srv, nullptr, nullptr);
        if (cli == INVALID_SOCKET) {
            Sleep(25);
            continue;
        }
        char req[2048]{};
        int r = recv(cli, req, sizeof(req) - 1, 0);
        if (r > 0) {
            std::string req_str(req);
            std::string body;
            std::string ctype = "application/json";
            std::string status = "200 OK";

            if (req_str.find("GET /api/status") != std::string::npos) {
                auto bat = dev_.get_battery();
                auto dpi = dev_.get_dpi();
                auto hz = dev_.get_report_rate_hz();
                std::ostringstream js;
                js << "{\"connected\":" << (dev_.is_connected() ? "true" : "false")
                   << ",\"name\":\"" << dev_.product_name() << "\""
                   << ",\"battery\":" << static_cast<int>(bat.percentage)
                   << ",\"charging\":" << (bat.charging ? "true" : "false")
                   << ",\"dpi\":" << (dpi ? *dpi : 0)
                   << ",\"polling_hz\":" << (hz ? *hz : 0) << "}";
                body = js.str();
            } else if (req_str.find("POST /api/dpi?value=") != std::string::npos) {
                auto pos = req_str.find("value=") + 6;
                uint16_t val = static_cast<uint16_t>(std::atoi(req_str.c_str() + pos));
                bool ok = (val >= 100 && val <= 25600) ? dev_.set_dpi(val) : false;
                body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
            } else if (req_str.find("GET /style.css") != std::string::npos) {
                ctype = "text/css; charset=utf-8";
                body = read_file_str("ui/style.css");
            } else if (req_str.find("GET /app.js") != std::string::npos) {
                ctype = "application/javascript; charset=utf-8";
                body = read_file_str("ui/app.js");
            } else if (req_str.find("GET /assets/logitech-g502-x.svg") != std::string::npos) {
                ctype = "image/svg+xml";
                body = read_file_str("ui/assets/logitech-g502-x.svg");
            } else {
                ctype = "text/html; charset=utf-8";
                body = read_file_str("ui/index.html");
                if (body.empty()) {
                    body = "<h1>Open Mouse</h1><p>ui/index.html not found</p>";
                }
            }

            std::ostringstream resp;
            resp << "HTTP/1.1 " << status << "\r\nContent-Type: " << ctype
                 << "\r\nContent-Length: " << body.size()
                 << "\r\nConnection: close\r\n\r\n" << body;
            std::string s = resp.str();
            send(cli, s.data(), static_cast<int>(s.size()), 0);
        }
        closesocket(cli);
    }
    closesocket(srv);
}

} // namespace om
