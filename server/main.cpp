// main.cpp — 本機後端：HTTP（cpp-httplib）→ Api → AuctionSystem（C++ 核心）
//
// 用法：build/auction_server --port 8080 --data data/server_save.txt --web web
//   - 只綁 127.0.0.1（不綁 0.0.0.0，所以不會觸發防火牆對話框，也不會被區網其他電腦連到）
//   - 同一個伺服器提供 web/ 靜態檔案（同源，不需要 CORS）與 /api/...（見 Api.cpp、docs/backend.md）
//   - /api/events 是 SSE 長連線（每個連線占用一條執行緒，所以執行緒池開得比較大）
//   - 每個 API 請求印一行日誌（用了什麼資料結構、AuctionSystem 呼叫花多少時間），錄影時放在畫面下方

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#endif

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>

#include "../third_party/httplib.h"
#include "Api.h"
#include "Json.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

struct Config {
    int port = 8080;
    std::string dataPath = "data/server_save.txt";
    std::string webDir = "web";
    bool useLock = true;
    bool color = true;
    bool logReads = true;
};

httplib::Server* g_server = nullptr;
Api* g_api = nullptr;
std::mutex g_logMutex;
Config g_config;

void onSignal(int) {
    if (g_api != nullptr) g_api->hub().closeAll();
    if (g_server != nullptr) g_server->stop();
}

std::string clockText() {
    std::time_t t = std::time(nullptr);
    std::tm local;
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    char buffer[16];
    std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &local);
    return buffer;
}

const char* paint(const char* code) { return g_config.color ? code : ""; }

void logLine(const std::string& text) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    std::cout << text << std::endl;
}

// [12:03:41] POST /api/items/6/bids  alice 對 #6 出價 1,200  → OK  Heap.push O(log n)  0.042 ms
void logRequest(const ApiRequest& req, const ApiResponse& res, double totalMs) {
    if (!g_config.logReads && req.method == "GET") return;
    if (req.path == "/api/health") return;
    char ms[32];
    if (res.elapsedMs >= 0) {
        std::snprintf(ms, sizeof(ms), "%.3f ms", res.elapsedMs);
    } else {
        std::snprintf(ms, sizeof(ms), "%.3f ms*", totalMs);
    }
    std::string line = std::string(paint("\x1b[90m")) + "[" + clockText() + "]" + paint("\x1b[0m") + " " +
                       req.method + " " + req.path + "  " + res.summary + "  ";
    if (res.ok) {
        line += std::string(paint("\x1b[32m")) + "→ OK" + paint("\x1b[0m");
    } else {
        line += std::string(paint("\x1b[31m")) + "→ FAIL(" + std::to_string(res.status) + ") " + res.error + paint("\x1b[0m");
    }
    if (!res.ds.empty()) line += std::string("  ") + paint("\x1b[36m") + res.ds + paint("\x1b[0m");
    line += std::string("  ") + paint("\x1b[33m") + ms + paint("\x1b[0m");
    logLine(line);
}

bool parseArgs(int argc, char** argv, Config& cfg) {
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&](std::string& out) {
            if (i + 1 >= argc) return false;
            out = argv[++i];
            return true;
        };
        std::string v;
        if (a == "--port") {
            if (!next(v)) return false;
            cfg.port = std::atoi(v.c_str());
            if (cfg.port < 1 || cfg.port > 65535) {
                std::cerr << "--port 必須在 1 到 65535 之間" << std::endl;
                return false;
            }
        } else if (a == "--data") {
            if (!next(cfg.dataPath)) return false;
        } else if (a == "--no-persist") {
            cfg.dataPath.clear();
        } else if (a == "--web") {
            if (!next(cfg.webDir)) return false;
        } else if (a == "--no-lock") {
            cfg.useLock = false;                 // 只給「無鎖重現」實驗用，見 docs/backend.md
        } else if (a == "--no-color") {
            cfg.color = false;
        } else if (a == "--quiet-reads") {
            cfg.logReads = false;                // 日誌只印會改變狀態的請求
        } else if (a == "--help" || a == "-h") {
            return false;
        } else {
            std::cerr << "不認得的參數：" << a << std::endl;
            return false;
        }
    }
    return true;
}

void printUsage() {
    std::cout << "用法：auction_server [--port 8080] [--data data/server_save.txt | --no-persist] [--web web]\n"
                 "                      [--quiet-reads] [--no-color] [--no-lock（只給實驗用）]\n"
                 "只監聽 127.0.0.1。\n";
}

ApiRequest toApiRequest(const httplib::Request& req) {
    ApiRequest out;
    out.method = req.method;
    out.path = req.path;
    out.body = req.body;
    out.clientId = req.get_header_value("X-Client-Id");
    for (auto it = req.params.begin(); it != req.params.end(); ++it) {
        out.query[it->first] = it->second;
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);                  // 讓終端機正確顯示中文日誌
    HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (console != INVALID_HANDLE_VALUE && GetConsoleMode(console, &mode)) {
        SetConsoleMode(console, mode | 0x0004);   // ENABLE_VIRTUAL_TERMINAL_PROCESSING：顏色
    } else {
        g_config.color = false;                   // 輸出被導向檔案或管線時不要印顏色碼
    }
#endif
    if (!parseArgs(argc, argv, g_config)) {
        printUsage();
        return 2;
    }

    if (!std::filesystem::is_directory(g_config.webDir)) {
        std::cerr << "找不到網頁資料夾「" << g_config.webDir << "」（請在 project/ 目錄執行，或用 --web 指定）" << std::endl;
        return 2;
    }
    if (!g_config.dataPath.empty()) {
        std::filesystem::path parent = std::filesystem::path(g_config.dataPath).parent_path();
        if (!parent.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
        }
    }

    Api::Options options;
    options.dataPath = g_config.dataPath;
    options.useLock = g_config.useLock;
    Api api(options);
    g_api = &api;
    std::string startup = api.init();

    httplib::Server server;
    g_server = &server;
    // 每個 SSE 連線占用一條執行緒：基本 16 條、需要時最多長到 256 條
    server.new_task_queue = [] { return new httplib::ThreadPool(16, 256); };
    server.set_payload_max_length(20 * 1024 * 1024);
    server.set_default_headers({{"Cache-Control", "no-store"}});

    // ---- SSE：GET /api/events ----
    server.Get("/api/events", [&api](const httplib::Request&, httplib::Response& res) {
        std::shared_ptr<EventHub::Subscriber> sub = api.hub().subscribe();
        JsonWriter hello;
        hello.beginObject().field("type", "hello").field("version", api.version()).endObject();
        auto first = std::make_shared<bool>(true);
        std::string helloText = "retry: 2000\ndata: " + hello.str() + "\n\n";
        res.set_header("Cache-Control", "no-cache");
        res.set_header("X-Accel-Buffering", "no");
        res.set_chunked_content_provider(
            "text/event-stream",
            [sub, first, helloText](size_t, httplib::DataSink& sink) {
                if (*first) {
                    *first = false;
                    if (!sink.write(helloText.data(), helloText.size())) return false;
                }
                std::string event;
                bool closed = false;
                if (EventHub::wait(*sub, 10000, event, closed)) {
                    std::string frame = "data: " + event + "\n\n";
                    return sink.write(frame.data(), frame.size());
                }
                if (closed) {
                    sink.done();
                    return true;
                }
                static const char ping[] = ": ping\n\n";             // 心跳：也用來偵測客戶端已經斷線
                return sink.write(ping, sizeof(ping) - 1);
            },
            [&api, sub](bool) { api.hub().unsubscribe(sub); });
    });

    // ---- 其他 /api/...：交給 Api::handle ----
    auto handler = [&api](const httplib::Request& req, httplib::Response& res) {
        ApiRequest request = toApiRequest(req);
        auto t0 = std::chrono::steady_clock::now();
        ApiResponse response = api.handle(request);
        double totalMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        res.status = response.status;
        res.set_content(response.body, response.contentType);
        logRequest(request, response, totalMs);
    };
    server.Get(R"(/api/.*)", handler);
    server.Post(R"(/api/.*)", handler);
    server.Put(R"(/api/.*)", handler);
    server.Delete(R"(/api/.*)", handler);

    if (!server.set_mount_point("/", g_config.webDir)) {
        std::cerr << "無法提供網頁資料夾 " << g_config.webDir << std::endl;
        return 2;
    }

    // 只綁 127.0.0.1
    if (!server.bind_to_port("127.0.0.1", g_config.port)) {
        std::cerr << "無法綁定 127.0.0.1:" << g_config.port << "（這個埠可能已被占用，請用 --port 換一個）" << std::endl;
        return 1;
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    logLine(std::string(paint("\x1b[1m")) + "二手交易競標平台｜本機後端（C++）" + paint("\x1b[0m"));
    logLine("  網址      http://127.0.0.1:" + std::to_string(g_config.port) + "/   （只監聽本機，不對外開放）");
    logLine("  網頁      " + g_config.webDir);
    logLine("  存檔      " + (g_config.dataPath.empty() ? std::string("（不存檔）") : g_config.dataPath));
    logLine(std::string("  並行鎖    ") + (g_config.useLock ? "開啟（mutex）" : "⚠ 已關閉（--no-lock，只給實驗用）"));
    logLine("  " + startup);
    logLine("  按 Ctrl+C 結束。以下是每個 API 請求的日誌：[時間] 方法 路徑  摘要  → 結果  資料結構  AuctionSystem 呼叫耗時");
    logLine("");

    server.listen_after_bind();
    g_api = nullptr;
    g_server = nullptr;
    logLine("後端已結束。");
    return 0;
}
