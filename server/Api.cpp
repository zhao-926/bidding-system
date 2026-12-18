// Api.cpp — 路由 → AuctionSystem（見 Api.h）。這裡可以使用 STL（server/ 不受 core/ 的限制）。

#include "Api.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#include "Json.h"

static const char* const kAppVersion = "1.0.0";

// ---------------------------------------------------------------- 小工具

namespace {

using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

std::string withCommas(long long n) {
    std::string digits = std::to_string(n < 0 ? -n : n);
    std::string out;
    int count = 0;
    for (int i = static_cast<int>(digits.size()) - 1; i >= 0; i--) {
        out.insert(out.begin(), digits[static_cast<size_t>(i)]);
        if (++count % 3 == 0 && i > 0) out.insert(out.begin(), ',');
    }
    return (n < 0 ? "-" : "") + out;
}

ApiResponse errorResponse(int status, const std::string& message) {
    JsonWriter w;
    w.beginObject().field("ok", false).field("message", message).endObject();
    ApiResponse r;
    r.status = status;
    r.body = w.str();
    r.ok = false;
    r.error = message;
    return r;
}

// 去掉前後空白（網頁表單送出前也會 trim，API 與前端行為一致）
std::string trim(const std::string& text) {
    size_t b = text.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = text.find_last_not_of(" \t\r\n");
    return text.substr(b, e - b + 1);
}

std::vector<std::string> splitPath(const std::string& path) {
    std::vector<std::string> parts;
    std::string current;
    for (size_t i = 0; i < path.size(); i++) {
        if (path[i] == '/') {
            if (!current.empty()) parts.push_back(current);
            current.clear();
        } else {
            current += path[i];
        }
    }
    if (!current.empty()) parts.push_back(current);
    return parts;
}

// 嚴格解析整數（不接受小數、空字串、多餘字元）
bool parseInt(const std::string& text, long long& out) {
    if (text.empty() || text.size() > 18) return false;
    size_t i = 0;
    if (text[0] == '-') i = 1;
    if (i >= text.size()) return false;
    for (size_t k = i; k < text.size(); k++) {
        if (text[k] < '0' || text[k] > '9') return false;
    }
    out = std::strtoll(text.c_str(), nullptr, 10);
    return true;
}

// 從請求內容（JSON 物件）取欄位
struct Body {
    JsonValue root;
    bool valid = false;
    std::string error;

    explicit Body(const std::string& text) {
        if (!JsonValue::parse(text, root, error)) {
            error = "請求內容不是合法的 JSON：" + error;
            return;
        }
        if (root.type != JsonValue::OBJECT) {
            error = "請求內容必須是 JSON 物件";
            return;
        }
        valid = true;
    }

    bool getString(const std::string& name, std::string& out, std::string& err) const {
        const JsonValue* v = root.get(name);
        if (v == nullptr || v->type == JsonValue::NUL) {
            err = "缺少欄位「" + name + "」";
            return false;
        }
        if (v->type != JsonValue::STRING) {
            err = "欄位「" + name + "」必須是文字";
            return false;
        }
        out = v->text;
        return true;
    }

    bool getOptionalString(const std::string& name, std::string& out, std::string& err) const {
        const JsonValue* v = root.get(name);
        if (v == nullptr || v->type == JsonValue::NUL) {
            out.clear();
            return true;
        }
        if (v->type != JsonValue::STRING) {
            err = "欄位「" + name + "」必須是文字";
            return false;
        }
        out = v->text;
        return true;
    }

    bool getInt(const std::string& name, long long& out, std::string& err) const {
        const JsonValue* v = root.get(name);
        if (v == nullptr || v->type == JsonValue::NUL) {
            err = "缺少欄位「" + name + "」";
            return false;
        }
        if (v->type != JsonValue::NUMBER || !v->isInteger) {
            err = "欄位「" + name + "」必須是整數";
            return false;
        }
        out = v->integer;
        return true;
    }
};

// ---------------------------------------------------------------- 把資料轉成 JSON（欄位名稱與前端本機模式 LocalBackend.js 一致）

void writeBid(JsonWriter& w, const Bid& b) {
    w.beginObject()
        .field("bidId", b.bidId).field("itemId", b.itemId).field("bidder", b.bidder)
        .field("amount", b.amount).field("time", b.time).field("active", b.active)
        .endObject();
}

void writeItem(JsonWriter& w, const AuctionSystem& system, const Item& item) {
    const Bid* top = system.highestBid(item.itemId);
    w.beginObject()
        .field("itemId", item.itemId).field("title", item.title).field("seller", item.seller)
        .field("description", item.description).field("startPrice", item.startPrice)
        .field("minIncrement", item.minIncrement).field("endTime", item.endTime)
        .field("status", item.status == Item::OPEN ? "open" : "closed")
        .field("winner", item.winner).field("finalPrice", item.finalPrice)
        .field("currentPrice", AuctionSystem::currentPrice(item))
        .field("minNextBid", AuctionSystem::minNextBid(item))
        .field("bidCount", item.bidHeap.size()).field("historyCount", item.bidHistory.size());
    w.key("top");
    if (top == nullptr) {
        w.null();
    } else {
        writeBid(w, *top);
    }
    w.endObject();
}

void writeItems(JsonWriter& w, const AuctionSystem& system, const DynArray<int>& ids) {
    w.beginArray();
    for (int i = 0; i < ids.size(); i++) {
        const Item* item = system.findItem(ids.get(i));
        if (item != nullptr) writeItem(w, system, *item);
    }
    w.endArray();
}

std::string nowClock() {
    std::time_t t = std::time(nullptr);
    std::tm local;
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &local);
    return buffer;
}

bool readFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

// 原子寫入：先寫 path.tmp、確認成功，再改名覆蓋 path
bool writeFileAtomic(const std::string& path, const std::string& content, std::string& error) {
    std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "無法建立暫存檔 " + tmp;
            return false;
        }
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out) {
            error = "寫入暫存檔失敗 " + tmp;
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);                    // 某些環境改名不能覆蓋既有檔案
        std::error_code ec2;
        std::filesystem::rename(tmp, path, ec2);
        if (ec2) {
            error = "改名失敗：" + ec2.message();
            return false;
        }
    }
    return true;
}

}  // namespace

// ---------------------------------------------------------------- Api

Api::Api(const Options& options) : options_(options), version_(1) {}

long long Api::version() {
    std::unique_lock<std::mutex> lock(mutex_, std::defer_lock);
    if (options_.useLock) lock.lock();
    return version_;
}

std::string Api::saveText() {
    std::unique_lock<std::mutex> lock(mutex_, std::defer_lock);
    if (options_.useLock) lock.lock();
    return system_.saveToString();
}

std::string Api::init() {
    std::string message;
    std::unique_lock<std::mutex> lock(mutex_, std::defer_lock);
    if (options_.useLock) lock.lock();
    bool loaded = false;
    if (!options_.dataPath.empty()) {
        std::string text;
        if (std::filesystem::exists(options_.dataPath) && readFile(options_.dataPath, text)) {
            Result r = system_.loadFromString(text);
            if (r.ok) {
                loaded = true;
                message = "已從存檔還原：" + options_.dataPath + "（模擬時間第 " + std::to_string(system_.now()) +
                          " 分鐘、" + std::to_string(system_.allItemIds().size()) + " 件商品）";
            } else {
                std::string broken = options_.dataPath + ".broken-" + nowClock();
                std::error_code ec;
                std::filesystem::rename(options_.dataPath, broken, ec);
                message = "⚠ 存檔格式錯誤（" + r.message + "），已另存為 " + broken + "，改載入範例資料";
            }
        }
    }
    if (!loaded) {
        system_.loadSampleData();
        if (message.empty()) message = "沒有存檔，已載入範例資料";
        if (!options_.dataPath.empty()) {
            std::string error;
            if (!writeFileAtomic(options_.dataPath, system_.saveToString(), error)) {
                message += "\n⚠ 無法寫入存檔：" + error;
            }
        }
    }
    return message;
}

// 成功改變狀態之後：版本 +1、寫檔
void Api::persistLocked(ApiResponse& response) {
    version_++;
    if (options_.dataPath.empty()) return;
    std::string error;
    if (!writeFileAtomic(options_.dataPath, system_.saveToString(), error)) {
        response.summary += "（⚠ 存檔失敗：" + error + "）";
    }
}

void Api::publishLocked(const std::string& type, int itemId, const std::string& actor, const std::string& summary,
                        const ApiRequest& request) {
    JsonWriter w;
    w.beginObject().field("type", type).field("itemId", itemId).field("version", version_)
        .field("actor", actor).field("origin", request.clientId).field("summary", summary)
        .field("now", system_.now()).endObject();
    hub_.publish(w.str());
}

ApiResponse Api::handle(const ApiRequest& request) {
    try {
        if (request.path == "/api/health") {
            JsonWriter w;
            w.beginObject().field("ok", true).field("mode", "cpp-backend").field("version", kAppVersion)
                .field("locking", options_.useLock).endObject();
            ApiResponse r;
            r.body = w.str();
            r.summary = "健康檢查";
            return r;
        }
        std::unique_lock<std::mutex> lock(mutex_, std::defer_lock);
        if (options_.useLock) lock.lock();
        return dispatch(request);
    } catch (const std::exception& e) {
        return errorResponse(500, std::string("伺服器內部錯誤：") + e.what());
    } catch (...) {
        return errorResponse(500, "伺服器內部錯誤");
    }
}

// 呼叫端已持有鎖
ApiResponse Api::dispatch(const ApiRequest& req) {
    std::vector<std::string> seg = splitPath(req.path);
    const std::string& m = req.method;
    // seg[0] == "api"
    if (seg.size() < 2 || seg[0] != "api") return errorResponse(404, "找不到這個路徑");
    const std::string& a = seg[1];

    // 回應共同的尾巴：now、version、serverMs
    auto tail = [this](JsonWriter& w, double ms) {
        w.field("now", system_.now()).field("version", version_);
        if (ms >= 0) w.field("serverMs", ms);
    };
    auto badMethod = []() { return errorResponse(405, "這個路徑不支援這種 HTTP 方法"); };
    // 失敗的操作（Result.ok == false）：HTTP 400 + 明確的中文訊息
    auto failResult = [](const Result& r, double ms, const std::string& summary, const std::string& ds) {
        ApiResponse out = errorResponse(400, r.message);
        out.summary = summary;
        out.ds = ds;
        out.elapsedMs = ms;
        return out;
    };

    // ---------------- GET /api/state
    if (a == "state") {
        if (m != "GET") return badMethod();
        JsonWriter w2;
        w2.beginObject().field("ok", true);
        w2.key("users").beginArray();
        for (int i = 0; i < system_.userNames().size(); i++) w2.value(system_.userNames().get(i));
        w2.endArray();
        w2.field("itemCount", system_.allItemIds().size()).field("openCount", system_.endTimeTreeSize());
        tail(w2, -1);
        w2.endObject();
        ApiResponse r;
        r.body = w2.str();
        r.summary = "查詢狀態";
        r.ds = "DynArray O(1) + AVL.size O(1)";
        return r;
    }

    // ---------------- 使用者
    if (a == "users") {
        if (seg.size() == 2) {
            if (m != "POST") return badMethod();
            Body body(req.body);
            if (!body.valid) return errorResponse(400, body.error);
            std::string name, err;
            if (!body.getString("name", name, err)) return errorResponse(400, err);
            name = trim(name);
            auto t0 = Clock::now();
            Result r = system_.registerUser(name);
            double ms = msSince(t0);
            std::string summary = "註冊使用者 " + name;
            std::string ds = "HashTable.insert O(1) average";
            if (!r.ok) return failResult(r, ms, summary, ds);
            ApiResponse out;
            out.summary = summary;
            out.ds = ds;
            out.elapsedMs = ms;
            persistLocked(out);
            publishLocked("register", 0, name, summary, req);
            JsonWriter w;
            w.beginObject().field("ok", true).field("message", r.message).field("name", name);
            tail(w, ms);
            w.endObject();
            out.body = w.str();
            return out;
        }
        if (seg.size() == 3) {
            if (m != "GET") return badMethod();
            auto t0 = Clock::now();
            const User* user = system_.findUser(seg[2]);
            double ms = msSince(t0);
            if (user == nullptr) {
                ApiResponse out = errorResponse(404, "找不到使用者「" + seg[2] + "」");
                out.summary = "我的頁面 " + seg[2];
                return out;
            }
            JsonWriter w;
            w.beginObject().field("ok", true).field("username", user->username);
            w.key("selling");
            writeItems(w, system_, user->sellingItems);
            w.key("bidding");
            writeItems(w, system_, user->biddingItems);
            w.key("won");
            writeItems(w, system_, user->wonItems);
            tail(w, ms);
            w.endObject();
            ApiResponse out;
            out.body = w.str();
            out.summary = "我的頁面 " + seg[2];
            out.ds = "HashTable.find O(1) + DynArray 走訪 O(k)";
            out.elapsedMs = ms;
            return out;
        }
        return errorResponse(404, "找不到這個路徑");
    }

    // ---------------- 商品
    if (a == "items") {
        // GET /api/items?q=&sort=&order=&openOnly=    POST /api/items
        if (seg.size() == 2) {
            if (m == "GET") {
                std::string q, sort = "listing", order = "asc";
                bool openOnly = false;
                auto it = req.query.find("q");
                if (it != req.query.end()) q = it->second;
                it = req.query.find("sort");
                if (it != req.query.end() && !it->second.empty()) sort = it->second;
                it = req.query.find("order");
                if (it != req.query.end() && !it->second.empty()) order = it->second;
                it = req.query.find("openOnly");
                if (it != req.query.end()) openOnly = (it->second == "1" || it->second == "true");
                if (order != "asc" && order != "desc") return errorResponse(400, "order 只能是 asc 或 desc");
                if (sort != "listing" && sort != "price" && sort != "bids" && sort != "end") {
                    return errorResponse(400, "sort 只能是 listing、price、bids 或 end");
                }
                // 前後空白去掉（與網頁的 state.search 一致）
                size_t b = q.find_first_not_of(" \t\r\n");
                size_t e = q.find_last_not_of(" \t\r\n");
                q = (b == std::string::npos) ? "" : q.substr(b, e - b + 1);
                auto t0 = Clock::now();
                DynArray<int> ids;
                if (sort == "listing") {
                    ids = system_.searchItems(q, openOnly);
                    if (order == "desc") {
                        DynArray<int> reversed;
                        for (int i = ids.size() - 1; i >= 0; i--) reversed.pushBack(ids.get(i));
                        ids = reversed;
                    }
                } else {
                    SortField field = sort == "price" ? SORT_BY_PRICE : (sort == "bids" ? SORT_BY_BID_COUNT : SORT_BY_END_TIME);
                    ids = system_.sortedSearch(q, field, order == "asc", openOnly);
                }
                double ms = msSince(t0);
                JsonWriter w;
                w.beginObject().field("ok", true);
                w.key("items");
                writeItems(w, system_, ids);
                tail(w, ms);
                w.endObject();
                ApiResponse out;
                out.body = w.str();
                out.summary = "商品列表 q=「" + q + "」排序 " + sort + "/" + order + "，共 " + std::to_string(ids.size()) + " 件";
                out.ds = sort == "listing" ? "倒排索引 searchItems（取最短 posting list 求交集）"
                                           : "倒排索引 + mergeSort（只排序符合的 k 件）";
                out.elapsedMs = ms;
                return out;
            }
            if (m == "POST") {
                Body body(req.body);
                if (!body.valid) return errorResponse(400, body.error);
                std::string seller, title, description, err;
                long long startPrice = 0, minIncrement = 0, duration = 0;
                if (!body.getString("seller", seller, err) || !body.getString("title", title, err) ||
                    !body.getOptionalString("description", description, err) ||
                    !body.getInt("startPrice", startPrice, err) || !body.getInt("minIncrement", minIncrement, err) ||
                    !body.getInt("durationMinutes", duration, err)) {
                    return errorResponse(400, err);
                }
                title = trim(title);
                description = trim(description);
                auto t0 = Clock::now();
                Result r = system_.listItem(seller, title, description, startPrice, minIncrement, duration);
                double ms = msSince(t0);
                std::string summary = seller + " 刊登「" + title + "」";
                std::string ds = "HashTable.insert O(1) + AVL.insert O(log n) + 倒排索引 O(L)";
                if (!r.ok) return failResult(r, ms, summary, ds);
                ApiResponse out;
                out.summary = summary;
                out.ds = ds;
                out.elapsedMs = ms;
                persistLocked(out);
                publishLocked("list", r.id, seller, summary, req);
                JsonWriter w;
                w.beginObject().field("ok", true).field("message", r.message).field("id", r.id);
                tail(w, ms);
                w.endObject();
                out.body = w.str();
                return out;
            }
            return badMethod();
        }
        long long id = 0;
        if (!parseInt(seg[2], id) || id < 1 || id > 2147483647LL) {
            return errorResponse(404, "找不到商品「" + seg[2] + "」");
        }
        int itemId = static_cast<int>(id);
        // GET /api/items/:id
        if (seg.size() == 3) {
            if (m != "GET") return badMethod();
            auto t0 = Clock::now();
            const Item* item = system_.findItem(itemId);
            DynArray<Bid> history;
            if (item != nullptr) history = system_.bidHistory(itemId);
            double ms = msSince(t0);
            if (item == nullptr) {
                ApiResponse out = errorResponse(404, "找不到商品 #" + std::to_string(itemId));
                out.summary = "查看商品 #" + std::to_string(itemId);
                return out;
            }
            JsonWriter w;
            w.beginObject().field("ok", true);
            w.key("item");
            writeItem(w, system_, *item);
            w.key("history").beginArray();
            for (int i = 0; i < history.size(); i++) writeBid(w, history.get(i));
            w.endArray();
            tail(w, ms);
            w.endObject();
            ApiResponse out;
            out.body = w.str();
            out.summary = "查看商品 #" + std::to_string(itemId);
            out.ds = "HashTable.find O(1) + Heap 堆頂 O(1) + LinkedList 走訪 O(m)";
            out.elapsedMs = ms;
            return out;
        }
        if (seg.size() == 4 && seg[3] == "bids") {
            if (m != "POST") return badMethod();
            Body body(req.body);
            if (!body.valid) return errorResponse(400, body.error);
            std::string bidder, err;
            long long amount = 0;
            if (!body.getString("bidder", bidder, err) || !body.getInt("amount", amount, err)) return errorResponse(400, err);
            auto t0 = Clock::now();
            Result r = system_.placeBid(bidder, itemId, amount);
            double ms = msSince(t0);
            std::string summary = bidder + " 對 #" + std::to_string(itemId) + " 出價 " + withCommas(amount);
            std::string ds = "Heap.push O(log n) + LinkedList.pushFront O(1) + HashTable 索引 O(1)";
            if (!r.ok) return failResult(r, ms, summary, ds);
            bool extended = r.message.find("延長") != std::string::npos;
            if (extended) ds += " + AVL.remove/insert（自動延長結標）";
            ApiResponse out;
            out.summary = summary + (extended ? "（延長結標）" : "");
            out.ds = ds;
            out.elapsedMs = ms;
            persistLocked(out);
            publishLocked("bid", itemId, bidder, summary, req);
            JsonWriter w;
            w.beginObject().field("ok", true).field("message", r.message).field("id", r.id).field("extended", extended);
            tail(w, ms);
            w.endObject();
            out.body = w.str();
            return out;
        }
        if (seg.size() == 4 && seg[3] == "cancel") {
            if (m != "POST") return badMethod();
            Body body(req.body);
            if (!body.valid) return errorResponse(400, body.error);
            std::string bidder, err;
            if (!body.getString("bidder", bidder, err)) return errorResponse(400, err);
            auto t0 = Clock::now();
            Result r = system_.cancelBid(bidder, itemId);
            double ms = msSince(t0);
            std::string summary = bidder + " 撤回 #" + std::to_string(itemId) + " 的出價";
            std::string ds = "HashTable 有效出價索引 O(1) + Heap.removeById O(log n)";
            if (!r.ok) return failResult(r, ms, summary, ds);
            ApiResponse out;
            out.summary = summary;
            out.ds = ds;
            out.elapsedMs = ms;
            persistLocked(out);
            publishLocked("cancel", itemId, bidder, summary, req);
            JsonWriter w;
            w.beginObject().field("ok", true).field("message", r.message).field("id", r.id);
            tail(w, ms);
            w.endObject();
            out.body = w.str();
            return out;
        }
        return errorResponse(404, "找不到這個路徑");
    }

    // ---------------- 即將結標／範圍查詢
    if (a == "upcoming") {
        if (m != "GET") return badMethod();
        long long limit = 8;
        auto it = req.query.find("limit");
        if (it != req.query.end() && !parseInt(it->second, limit)) return errorResponse(400, "limit 必須是整數");
        if (limit < 0 || limit > 100000) return errorResponse(400, "limit 必須在 0 到 100000 之間（0 = 全部）");
        auto t0 = Clock::now();
        DynArray<int> ids = system_.upcomingItems(static_cast<int>(limit));
        double ms = msSince(t0);
        JsonWriter w;
        w.beginObject().field("ok", true);
        w.key("items");
        writeItems(w, system_, ids);
        tail(w, ms);
        w.endObject();
        ApiResponse out;
        out.body = w.str();
        out.summary = "即將結標前 " + std::to_string(limit) + " 件";
        out.ds = "AVL.inorderWhile 取夠就停 O(log n + k)";
        out.elapsedMs = ms;
        return out;
    }
    if (a == "range") {
        if (m != "GET") return badMethod();
        long long t1 = 0, t2 = 0;
        auto i1 = req.query.find("t1");
        auto i2 = req.query.find("t2");
        if (i1 == req.query.end() || i2 == req.query.end() || !parseInt(i1->second, t1) || !parseInt(i2->second, t2)) {
            return errorResponse(400, "t1、t2 必須是整數");
        }
        auto t0 = Clock::now();
        DynArray<int> ids = system_.itemsEndingBetween(t1, t2);
        double ms = msSince(t0);
        JsonWriter w;
        w.beginObject().field("ok", true).field("t1", t1).field("t2", t2);
        w.key("items");
        writeItems(w, system_, ids);
        tail(w, ms);
        w.endObject();
        ApiResponse out;
        out.body = w.str();
        out.summary = "範圍查詢第 " + std::to_string(t1) + "～" + std::to_string(t2) + " 分";
        out.ds = "AVL.rangeQuery 剪枝走訪 O(log n + k)";
        out.elapsedMs = ms;
        return out;
    }

    // ---------------- 時鐘
    if (a == "clock") {
        if (seg.size() != 3) return errorResponse(404, "找不到這個路徑");
        if (m != "POST") return badMethod();
        Result r = Result::fail("");
        auto t0 = Clock::now();
        std::string summary;
        if (seg[2] == "advance") {
            Body body(req.body);
            if (!body.valid) return errorResponse(400, body.error);
            long long minutes = 0;
            std::string err;
            if (!body.getInt("minutes", minutes, err)) return errorResponse(400, err);
            t0 = Clock::now();
            r = system_.advanceTime(minutes);
            summary = "時鐘快轉 " + std::to_string(minutes) + " 分鐘";
        } else if (seg[2] == "next") {
            t0 = Clock::now();
            r = system_.advanceToNextEnd();
            summary = "跳到下一個結標時間";
        } else {
            return errorResponse(404, "找不到這個路徑");
        }
        double ms = msSince(t0);
        std::string ds = "AVL.peekMin/popMin O(log n) × 結標件數 + Heap 堆頂決定得標者";
        if (!r.ok) return failResult(r, ms, summary, ds);
        const DynArray<int>& closed = system_.lastClosedItems();
        ApiResponse out;
        out.summary = summary + "，結標 " + std::to_string(closed.size()) + " 件";
        out.ds = ds;
        out.elapsedMs = ms;
        persistLocked(out);
        publishLocked("clock", 0, "", out.summary, req);
        JsonWriter w;
        w.beginObject().field("ok", true).field("message", r.message).field("id", r.id);
        w.key("closed").beginArray();
        for (int i = 0; i < closed.size(); i++) {
            const Item* item = system_.findItem(closed.get(i));
            if (item == nullptr) continue;
            w.beginObject().field("itemId", item->itemId).field("title", item->title)
                .field("winner", item->winner).field("finalPrice", item->finalPrice).endObject();
        }
        w.endArray();
        tail(w, ms);
        w.endObject();
        out.body = w.str();
        return out;
    }

    // ---------------- 存檔／讀檔／重設
    if (a == "save") {
        if (m != "GET") return badMethod();
        auto t0 = Clock::now();
        std::string text = system_.saveToString();
        double ms = msSince(t0);
        ApiResponse out;
        out.contentType = "text/plain; charset=utf-8";
        out.body = text;
        out.summary = "匯出存檔（" + std::to_string(text.size()) + " bytes）";
        out.ds = "saveToString O(n log n)";
        out.elapsedMs = ms;
        return out;
    }
    if (a == "load") {
        if (m != "POST") return badMethod();
        std::string text = req.body;
        size_t first = text.find_first_not_of(" \t\r\n");
        if (first != std::string::npos && text[first] == '{') {      // 也接受 {"text":"…"}
            Body body(text);
            if (!body.valid) return errorResponse(400, body.error);
            std::string err;
            if (!body.getString("text", text, err)) return errorResponse(400, err);
        }
        auto t0 = Clock::now();
        Result r = system_.loadFromString(text);
        double ms = msSince(t0);
        std::string ds = "loadFromString：重播出價並重建索引 O(n log n)";
        if (!r.ok) return failResult(r, ms, "讀檔", ds);     // 格式錯誤時不破壞現有資料（核心保證）
        ApiResponse out;
        out.summary = "讀檔還原";
        out.ds = ds;
        out.elapsedMs = ms;
        persistLocked(out);
        publishLocked("load", 0, "", "存檔已還原", req);
        JsonWriter w;
        w.beginObject().field("ok", true).field("message", r.message);
        tail(w, ms);
        w.endObject();
        out.body = w.str();
        return out;
    }
    if (a == "reset-sample") {
        if (m != "POST") return badMethod();
        auto t0 = Clock::now();
        Result r = system_.loadSampleData();
        double ms = msSince(t0);
        ApiResponse out;
        out.summary = "重設為範例資料";
        out.ds = "批次刊登與出價 O(n log n)";
        out.elapsedMs = ms;
        persistLocked(out);
        publishLocked("reset", 0, "", out.summary, req);
        JsonWriter w;
        w.beginObject().field("ok", true).field("message", r.message);
        tail(w, ms);
        w.endObject();
        out.body = w.str();
        return out;
    }

    // ---------------- 資料結構快照
    if (a == "ds") {
        if (m != "GET") return badMethod();
        auto t0 = Clock::now();
        JsonWriter w;
        w.beginObject().field("ok", true).field("source", "cpp");
        const HashTable<int, Item>& table = system_.itemTable();
        int collisions = 0;
        w.key("itemTable").beginObject()
            .field("size", table.size()).field("bucketCount", table.bucketCount())
            .field("loadFactor", table.loadFactor()).field("maxChain", table.maxChainLength());
        w.key("buckets").beginArray();
        for (int i = 0; i < table.bucketCount(); i++) {
            int length = table.bucketLength(i);
            if (length > 1) collisions += length - 1;
            w.beginArray();
            table.forEachInBucket(i, [&w](const int& key, const Item&) { w.value(key); });
            w.endArray();
        }
        w.endArray().field("collisions", collisions).endObject();
        const HashTable<std::string, User>& users = system_.userTable();
        w.key("userTable").beginObject().field("size", users.size()).field("bucketCount", users.bucketCount())
            .field("loadFactor", users.loadFactor()).field("maxChain", users.maxChainLength()).endObject();
        const AVLTree<ItemKey, int>& tree = system_.endTimeTree();
        w.key("tree").beginObject().field("size", tree.size()).field("height", tree.height());
        w.key("rows").beginArray();
        DynArray<AVLTree<ItemKey, int>::LayoutEntry> rows = tree.layout();
        for (int i = 0; i < rows.size(); i++) {
            const AVLTree<ItemKey, int>::LayoutEntry& e = rows.get(i);
            w.beginObject().field("endTime", e.key.endTime).field("itemId", e.value).field("depth", e.depth)
                .field("rank", e.rank).field("parentRank", e.parentRank).endObject();
        }
        w.endArray().endObject();
        w.key("heaps").beginArray();
        const DynArray<int>& all = system_.allItemIds();
        for (int i = 0; i < all.size(); i++) {
            const Item* item = system_.findItem(all.get(i));
            if (item == nullptr) continue;
            w.beginObject().field("itemId", item->itemId).field("title", item->title)
                .field("status", item->status == Item::OPEN ? "open" : "closed").field("size", item->bidHeap.size());
            w.key("bids").beginArray();
            for (int k = 0; k < item->bidHeap.size(); k++) {
                const Bid& b = item->bidHeap.at(k);
                w.beginObject().field("bidId", b.bidId).field("bidder", b.bidder).field("amount", b.amount)
                    .field("time", b.time).endObject();
            }
            w.endArray().endObject();
        }
        w.endArray();
        w.key("titleIndex").beginObject().field("tokens", system_.titleIndexTokenCount()).endObject();
        w.key("rules").beginObject().field("cancelLockMinutes", AuctionSystem::CANCEL_LOCK_MINUTES)
            .field("softCloseWindow", AuctionSystem::SOFT_CLOSE_WINDOW).endObject();
        double ms = msSince(t0);
        tail(w, ms);
        w.endObject();
        ApiResponse out;
        out.body = w.str();
        out.summary = "資料結構快照";
        out.ds = "HashTable.forEachInBucket + AVL.layout + Heap 陣列";
        out.elapsedMs = ms;
        return out;
    }

    return errorResponse(404, "找不到這個路徑");
}
