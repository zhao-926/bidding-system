// Api.h — 本機後端的「路由 → AuctionSystem」層
//
// 這一層完全不碰網路：handle(請求) → 回應。HTTP（cpp-httplib）在 main.cpp，所以整個 API 可以直接在單元測試裡呼叫。
// 並行安全：所有對 AuctionSystem 的存取都在同一把 mutex 之內（見 docs/backend.md）。
// 持久化：每個成功改變狀態的操作之後，用 saveToString 寫到 dataPath（先寫 .tmp 再改名，原子寫入）。

#ifndef SERVER_API_H
#define SERVER_API_H

#include <map>
#include <mutex>
#include <string>

#include "AuctionSystem.h"
#include "Events.h"

struct ApiRequest {
    std::string method;                          // GET / POST …
    std::string path;                            // 已解碼，例如 /api/items/6/bids
    std::map<std::string, std::string> query;    // ?q=…&sort=…
    std::string body;
    std::string clientId;                        // X-Client-Id 標頭（分頁自己產生，用來讓分頁略過自己觸發的 SSE 提示）
};

struct ApiResponse {
    int status = 200;
    std::string contentType = "application/json; charset=utf-8";
    std::string body;
    // ---- 給請求日誌用（錄影時印在終端機）----
    bool ok = true;
    std::string summary;      // 例如「alice 出價 1200」
    std::string ds;           // 用到的資料結構與複雜度，例如「Heap.push O(log n)」
    std::string error;        // 失敗時的中文訊息
    double elapsedMs = -1;    // AuctionSystem 呼叫本身花的時間（毫秒）；沒有量測就是 -1
};

class Api {
public:
    struct Options {
        std::string dataPath;        // 空字串 = 不存檔
        bool useLock = true;         // false 只給「無鎖重現」的實驗使用（--no-lock），正式執行永遠是 true
        std::string sampleFile;      // 預留（目前未使用）
    };

    explicit Api(const Options& options);

    // 啟動：讀存檔；沒有存檔就載入範例資料；存檔壞掉就另存 .broken-時間戳 並改載入範例資料。回傳要印的訊息（可能多行）
    std::string init();

    // 處理一個 /api/... 請求（除了 /api/events，它是長連線，由 main.cpp 處理）
    ApiResponse handle(const ApiRequest& request);

    EventHub& hub() { return hub_; }

    // 目前的狀態版本（每次成功改變狀態就加 1）
    long long version();

    // 目前的存檔文字（測試用）
    std::string saveText();

private:
    Options options_;
    std::mutex mutex_;
    AuctionSystem system_;
    long long version_;
    EventHub hub_;

    ApiResponse dispatch(const ApiRequest& request);
    void persistLocked(ApiResponse& response);
    void publishLocked(const std::string& type, int itemId, const std::string& actor, const std::string& summary,
                       const ApiRequest& request);
};

#endif  // SERVER_API_H
