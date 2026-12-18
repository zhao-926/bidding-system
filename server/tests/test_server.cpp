// test_server.cpp — 本機後端 API 層的單元測試（不經網路：直接呼叫 Api::handle）
//
// 執行：make test-server（會先編譯 server/Api.cpp + core/ + 這個檔案）。這個資料夾可以使用 STL。
// 涵蓋：JSON 編碼／解析（含中文、引號、換行、代理對、不合法輸入）、每個路由的成功與錯誤情況、
//       SSE 事件廣播、存檔（原子寫入、讀回、壞檔處理）、多執行緒同時出價的並行安全。

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../../tests/test_framework.h"
#include "../Api.h"
#include "../Json.h"

// ---------------------------------------------------------------- 小工具

static bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

static ApiResponse call(Api& api, const std::string& method, const std::string& path, const std::string& body = "",
                        std::map<std::string, std::string> query = std::map<std::string, std::string>()) {
    ApiRequest req;
    req.method = method;
    req.path = path;
    req.body = body;
    req.query = query;
    req.clientId = "test-client";
    return api.handle(req);
}

static JsonValue parseOk(const ApiResponse& r) {
    JsonValue v;
    std::string error;
    bool ok = JsonValue::parse(r.body, v, error);
    ASSERT_TRUE(ok);
    if (!ok) std::printf("    回應不是合法 JSON：%s\n    %s\n", error.c_str(), r.body.c_str());
    return v;
}

static const JsonValue* field(const JsonValue& v, const std::string& name) {
    const JsonValue* f = v.get(name);
    ASSERT_TRUE(f != nullptr);
    return f;
}

static std::string tempPath(const std::string& name) {
    std::filesystem::create_directories("build");
    return "build/" + name;
}

static Api::Options memoryOnly() {
    Api::Options o;
    o.dataPath = "";
    return o;
}

// 建一個載入範例資料的 Api
static std::unique_ptr<Api> sampleApi() {
    std::unique_ptr<Api> api(new Api(memoryOnly()));
    api->init();
    return api;
}

// ---------------------------------------------------------------- JSON

static void test_json_writer_escapes() {
    JsonWriter w;
    w.beginObject().field("s", std::string("引號\" 反斜線\\ 換行\n 定位\t 控制\x01 emoji😀 中文")).field("n", 42)
        .field("b", true).key("nul").null().key("arr").beginArray().value(1).value("x").endArray().endObject();
    JsonValue v;
    std::string error;
    ASSERT_TRUE(JsonValue::parse(w.str(), v, error));
    ASSERT_EQ(std::string("引號\" 反斜線\\ 換行\n 定位\t 控制\x01 emoji😀 中文"), field(v, "s")->text);
    ASSERT_EQ(42, (int)field(v, "n")->integer);
    ASSERT_TRUE(field(v, "b")->boolean);
    ASSERT_TRUE(field(v, "nul")->type == JsonValue::NUL);
    ASSERT_EQ(2, (int)field(v, "arr")->items.size());
    ASSERT_FALSE(contains(w.str(), "\n"));            // 輸出裡沒有原始換行
}

static void test_json_writer_invalid_utf8_becomes_replacement() {
    JsonWriter w;
    w.beginObject().field("s", std::string("a\xFF" "b\xC3")).endObject();      // 0xFF 不合法；結尾的 0xC3 被截斷
    JsonValue v;
    std::string error;
    ASSERT_TRUE(JsonValue::parse(w.str(), v, error));                          // 輸出仍是合法 JSON
    ASSERT_EQ(std::string("a\xEF\xBF\xBD" "b\xEF\xBF\xBD"), field(v, "s")->text);
}

static void test_json_parse_values() {
    JsonValue v;
    std::string error;
    ASSERT_TRUE(JsonValue::parse("  {\"a\": [1, -2, 3.5, 1e3, true, false, null, \"x\"], \"b\": {\"c\": \"\\u4e2d\\uD83D\\uDE00\\n\"}} ", v, error));
    const JsonValue* a = field(v, "a");
    ASSERT_EQ(8, (int)a->items.size());
    ASSERT_TRUE(a->items[0].isInteger);
    ASSERT_EQ(-2, (int)a->items[1].integer);
    ASSERT_FALSE(a->items[2].isInteger);              // 3.5 不是整數
    ASSERT_FALSE(a->items[3].isInteger);              // 1e3 寫法不算整數
    ASSERT_EQ(std::string("中😀\n"), field(*field(v, "b"), "c")->text);
}

static void test_json_parse_errors() {
    const char* bad[] = {"", "{", "{\"a\":}", "[1,]", "{\"a\" 1}", "\"abc", "tru", "01", "1.", "{\"a\":1} x",
                         "\"\\ud800\"", "\"\\u12G4\"", "{'a':1}", "\"a\nb\"", "\"\xFF\""};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        JsonValue v;
        std::string error;
        bool ok = JsonValue::parse(bad[i], v, error);
        ASSERT_FALSE(ok);
        ASSERT_FALSE(error.empty());
    }
    std::string deep(100, '[');                        // 巢狀太深要擋下來，不能 stack overflow
    JsonValue v;
    std::string error;
    ASSERT_FALSE(JsonValue::parse(deep, v, error));
}

// ---------------------------------------------------------------- 路由

static void test_health_and_state() {
    std::unique_ptr<Api> api = sampleApi();
    ApiResponse h = call(*api, "GET", "/api/health");
    ASSERT_EQ(200, h.status);
    JsonValue v = parseOk(h);
    ASSERT_EQ(std::string("cpp-backend"), field(v, "mode")->text);
    ASSERT_TRUE(field(v, "locking")->boolean);
    ApiResponse s = call(*api, "GET", "/api/state");
    JsonValue sv = parseOk(s);
    ASSERT_EQ(5, (int)field(sv, "users")->items.size());
    ASSERT_EQ(20, (int)field(sv, "itemCount")->integer);
    ASSERT_EQ(60, (int)field(sv, "now")->integer);
    ASSERT_TRUE(field(sv, "version")->integer >= 1);
}

static void test_unknown_routes_and_methods() {
    std::unique_ptr<Api> api = sampleApi();
    ASSERT_EQ(404, call(*api, "GET", "/api/nope").status);
    ASSERT_EQ(404, call(*api, "GET", "/nope").status);
    ASSERT_EQ(405, call(*api, "GET", "/api/users").status);          // 註冊要 POST
    ASSERT_EQ(405, call(*api, "POST", "/api/state").status);
    ASSERT_EQ(404, call(*api, "GET", "/api/items/9999").status);
    ASSERT_EQ(404, call(*api, "GET", "/api/items/abc").status);
    ASSERT_EQ(404, call(*api, "GET", "/api/users/不存在").status);
    ApiResponse r = call(*api, "GET", "/api/items/9999");
    ASSERT_FALSE(r.ok);
    ASSERT_TRUE(contains(r.body, "找不到商品 #9999"));
}

static void test_register_user() {
    std::unique_ptr<Api> api = sampleApi();
    ApiResponse ok = call(*api, "POST", "/api/users", "{\"name\":\"小明\\\"測試\"}");
    ASSERT_EQ(200, ok.status);
    JsonValue v = parseOk(ok);
    ASSERT_EQ(std::string("小明\"測試"), field(v, "name")->text);
    ApiResponse dup = call(*api, "POST", "/api/users", "{\"name\":\"alice\"}");
    ASSERT_EQ(400, dup.status);
    ASSERT_FALSE(dup.ok);
    ApiResponse empty = call(*api, "POST", "/api/users", "{\"name\":\"  \"}");
    ASSERT_EQ(400, empty.status);
    ASSERT_EQ(400, call(*api, "POST", "/api/users", "not json").status);
    ASSERT_EQ(400, call(*api, "POST", "/api/users", "{}").status);
    ASSERT_EQ(400, call(*api, "POST", "/api/users", "{\"name\":5}").status);
    ASSERT_EQ(400, call(*api, "POST", "/api/users", "[1,2]").status);
    ASSERT_TRUE(contains(call(*api, "POST", "/api/users", "not json").body, "不是合法的 JSON"));
}

static void test_user_page() {
    std::unique_ptr<Api> api = sampleApi();
    ApiResponse r = call(*api, "GET", "/api/users/bob");
    ASSERT_EQ(200, r.status);
    JsonValue v = parseOk(r);
    ASSERT_EQ(std::string("bob"), field(v, "username")->text);
    ASSERT_TRUE(field(v, "selling")->items.size() > 0);
    ASSERT_TRUE(field(v, "bidding")->items.size() > 0);
    ASSERT_TRUE(field(v, "won")->items.size() > 0);                    // 範例資料裡 bob 得標了商品 #1 等
    ASSERT_TRUE(field(v, "won")->items[0].get("title") != nullptr);
}

static void test_list_item_and_detail() {
    std::unique_ptr<Api> api = sampleApi();
    std::string body = "{\"seller\":\"alice\",\"title\":\"含\\\"引號\\\"與\\n換行的標題 😀\",\"description\":\"d\\\\x\","
                       "\"startPrice\":100,\"minIncrement\":10,\"durationMinutes\":120}";
    ApiResponse r = call(*api, "POST", "/api/items", body);
    ASSERT_EQ(200, r.status);
    JsonValue v = parseOk(r);
    int id = (int)field(v, "id")->integer;
    ASSERT_EQ(21, id);
    ApiResponse d = call(*api, "GET", "/api/items/21");
    JsonValue dv = parseOk(d);
    const JsonValue* item = field(dv, "item");
    ASSERT_EQ(std::string("含\"引號\"與\n換行的標題 😀"), field(*item, "title")->text);
    ASSERT_EQ(std::string("d\\x"), field(*item, "description")->text);
    ASSERT_EQ(std::string("open"), field(*item, "status")->text);
    ASSERT_EQ(180, (int)field(*item, "endTime")->integer);          // 第 60 分鐘刊登 + 120
    ASSERT_TRUE(field(*item, "top")->type == JsonValue::NUL);
    ASSERT_EQ(0, (int)field(dv, "history")->items.size());
    // 錯誤：缺欄位、型別錯、規則錯
    ASSERT_EQ(400, call(*api, "POST", "/api/items", "{\"seller\":\"alice\"}").status);
    ASSERT_EQ(400, call(*api, "POST", "/api/items",
                        "{\"seller\":\"alice\",\"title\":\"t\",\"startPrice\":1.5,\"minIncrement\":1,\"durationMinutes\":5}").status);
    ApiResponse noUser = call(*api, "POST", "/api/items",
                              "{\"seller\":\"ghost\",\"title\":\"t\",\"startPrice\":1,\"minIncrement\":1,\"durationMinutes\":5}");
    ASSERT_EQ(400, noUser.status);
    ASSERT_TRUE(contains(noUser.body, "找不到使用者"));
}

static void test_bid_and_cancel_flow() {
    std::unique_ptr<Api> api = sampleApi();
    call(*api, "POST", "/api/items",
         "{\"seller\":\"alice\",\"title\":\"測試\",\"description\":\"\",\"startPrice\":100,\"minIncrement\":10,\"durationMinutes\":120}");
    ApiResponse b1 = call(*api, "POST", "/api/items/21/bids", "{\"bidder\":\"bob\",\"amount\":100}");
    ASSERT_EQ(200, b1.status);
    ApiResponse low = call(*api, "POST", "/api/items/21/bids", "{\"bidder\":\"carol\",\"amount\":105}");
    ASSERT_EQ(400, low.status);
    ASSERT_TRUE(contains(low.body, "出價太低"));
    ASSERT_TRUE(call(*api, "POST", "/api/items/21/bids", "{\"bidder\":\"carol\",\"amount\":110}").ok);
    ASSERT_EQ(400, call(*api, "POST", "/api/items/21/bids", "{\"bidder\":\"alice\",\"amount\":500}").status);   // 賣家
    ASSERT_EQ(400, call(*api, "POST", "/api/items/21/bids", "{\"bidder\":\"bob\",\"amount\":\"500\"}").status);
    ASSERT_EQ(400, call(*api, "POST", "/api/items/21/bids", "{\"bidder\":\"bob\"}").status);
    ASSERT_EQ(400, call(*api, "POST", "/api/items/21/bids", "{\"bidder\":\"bob\",\"amount\":99999999999999999999}").status);
    JsonValue d = parseOk(call(*api, "GET", "/api/items/21"));
    ASSERT_EQ(110, (int)field(*field(d, "item"), "currentPrice")->integer);
    ASSERT_EQ(120, (int)field(*field(d, "item"), "minNextBid")->integer);
    ASSERT_EQ(2, (int)field(d, "history")->items.size());
    ASSERT_EQ(std::string("carol"), field(*field(*field(d, "item"), "top"), "bidder")->text);
    // 撤標（剩餘 120 分鐘 > 10，可撤）
    ApiResponse c = call(*api, "POST", "/api/items/21/cancel", "{\"bidder\":\"carol\"}");
    ASSERT_EQ(200, c.status);
    ASSERT_EQ(400, call(*api, "POST", "/api/items/21/cancel", "{\"bidder\":\"carol\"}").status);   // 沒有可撤的
    JsonValue d2 = parseOk(call(*api, "GET", "/api/items/21"));
    ASSERT_EQ(100, (int)field(*field(d2, "item"), "currentPrice")->integer);
    // 結標前 10 分鐘內不可撤標；最後 5 分鐘內出價會延長結標（問題 6）
    call(*api, "POST", "/api/clock/advance", "{\"minutes\":112}");          // 第 172 分鐘，剩 8 分鐘
    ApiResponse locked = call(*api, "POST", "/api/items/21/cancel", "{\"bidder\":\"bob\"}");
    ASSERT_EQ(400, locked.status);
    ASSERT_TRUE(contains(locked.body, "不可撤回出價"));
    call(*api, "POST", "/api/clock/advance", "{\"minutes\":6}");            // 第 178 分鐘，剩 2 分鐘
    ApiResponse ext = call(*api, "POST", "/api/items/21/bids", "{\"bidder\":\"carol\",\"amount\":110}");
    ASSERT_EQ(200, ext.status);
    JsonValue ev = parseOk(ext);
    ASSERT_TRUE(field(ev, "extended")->boolean);
    ASSERT_EQ(183, (int)field(*field(parseOk(call(*api, "GET", "/api/items/21")), "item"), "endTime")->integer);
}

static void test_items_query_and_sort() {
    std::unique_ptr<Api> api = sampleApi();
    std::map<std::string, std::string> q;
    q["sort"] = "price";
    q["order"] = "desc";
    JsonValue v = parseOk(call(*api, "GET", "/api/items", "", q));
    const JsonValue* items = field(v, "items");
    ASSERT_EQ(20, (int)items->items.size());
    for (size_t i = 1; i < items->items.size(); i++) {
        ASSERT_TRUE(field(items->items[i - 1], "currentPrice")->integer >= field(items->items[i], "currentPrice")->integer);
    }
    q.clear();
    q["q"] = "書";
    JsonValue s = parseOk(call(*api, "GET", "/api/items", "", q));
    ASSERT_TRUE(field(s, "items")->items.size() >= 1);
    for (size_t i = 0; i < field(s, "items")->items.size(); i++) {
        ASSERT_TRUE(contains(field(field(s, "items")->items[i], "title")->text, "書"));
    }
    q.clear();
    q["openOnly"] = "1";
    JsonValue o = parseOk(call(*api, "GET", "/api/items", "", q));
    ASSERT_EQ(18, (int)field(o, "items")->items.size());
    q.clear();
    q["sort"] = "bogus";
    ASSERT_EQ(400, call(*api, "GET", "/api/items", "", q).status);
    q["sort"] = "end";
    q["order"] = "sideways";
    ASSERT_EQ(400, call(*api, "GET", "/api/items", "", q).status);
}

static void test_upcoming_and_range() {
    std::unique_ptr<Api> api = sampleApi();
    std::map<std::string, std::string> q;
    q["limit"] = "8";
    JsonValue v = parseOk(call(*api, "GET", "/api/upcoming", "", q));
    ASSERT_EQ(8, (int)field(v, "items")->items.size());
    long long previous = -1;
    for (size_t i = 0; i < field(v, "items")->items.size(); i++) {
        long long t = field(field(v, "items")->items[i], "endTime")->integer;
        ASSERT_TRUE(t >= previous);
        previous = t;
    }
    q["limit"] = "x";
    ASSERT_EQ(400, call(*api, "GET", "/api/upcoming", "", q).status);
    q.clear();
    q["t1"] = "0";
    q["t2"] = "200";
    JsonValue r = parseOk(call(*api, "GET", "/api/range", "", q));
    for (size_t i = 0; i < field(r, "items")->items.size(); i++) {
        long long t = field(field(r, "items")->items[i], "endTime")->integer;
        ASSERT_TRUE(t >= 0 && t <= 200);
    }
    q.clear();
    ASSERT_EQ(400, call(*api, "GET", "/api/range", "", q).status);
}

static void test_clock() {
    std::unique_ptr<Api> api = sampleApi();
    ApiResponse n = call(*api, "POST", "/api/clock/next");
    ASSERT_EQ(200, n.status);
    JsonValue v = parseOk(n);
    ASSERT_TRUE(field(v, "closed")->items.size() >= 1);
    ASSERT_TRUE(field(v, "now")->integer > 60);
    JsonValue a = parseOk(call(*api, "POST", "/api/clock/advance", "{\"minutes\":100000}"));
    ASSERT_TRUE(field(a, "closed")->items.size() >= 1);
    ASSERT_EQ(400, call(*api, "POST", "/api/clock/next").status);              // 沒有進行中商品了
    ASSERT_EQ(400, call(*api, "POST", "/api/clock/advance", "{\"minutes\":0}").status);
    ASSERT_EQ(400, call(*api, "POST", "/api/clock/advance", "{\"minutes\":\"5\"}").status);
    ASSERT_EQ(404, call(*api, "POST", "/api/clock/bogus").status);
}

static void test_save_load_reset() {
    std::unique_ptr<Api> api = sampleApi();
    ApiResponse saved = call(*api, "GET", "/api/save");
    ASSERT_TRUE(contains(saved.contentType, "text/plain"));
    ASSERT_TRUE(saved.body.rfind("AUCTION_V1", 0) == 0);
    ASSERT_EQ(api->saveText(), saved.body);
    call(*api, "POST", "/api/clock/next");
    ASSERT_TRUE(api->saveText() != saved.body);
    ApiResponse loaded = call(*api, "POST", "/api/load", saved.body);                   // 原始文字
    ASSERT_EQ(200, loaded.status);
    ASSERT_EQ(saved.body, api->saveText());
    call(*api, "POST", "/api/clock/next");
    JsonWriter w;
    w.beginObject().field("text", saved.body).endObject();
    ASSERT_EQ(200, call(*api, "POST", "/api/load", w.str()).status);                    // {"text":…}
    ASSERT_EQ(saved.body, api->saveText());
    ApiResponse bad = call(*api, "POST", "/api/load", "AUCTION_V1\nnow|abc\n");
    ASSERT_EQ(400, bad.status);
    ASSERT_EQ(saved.body, api->saveText());                                              // 壞檔不破壞現有資料
    ASSERT_EQ(400, call(*api, "POST", "/api/load", "完全不是存檔").status);
    call(*api, "POST", "/api/clock/next");
    ASSERT_EQ(200, call(*api, "POST", "/api/reset-sample").status);
    ASSERT_EQ(saved.body, api->saveText());
}

static void test_ds_snapshot() {
    std::unique_ptr<Api> api = sampleApi();
    ApiResponse r = call(*api, "GET", "/api/ds");
    ASSERT_EQ(200, r.status);
    JsonValue v = parseOk(r);
    ASSERT_EQ(std::string("cpp"), field(v, "source")->text);
    const JsonValue* table = field(v, "itemTable");
    ASSERT_EQ(20, (int)field(*table, "size")->integer);
    ASSERT_EQ((int)field(*table, "bucketCount")->integer, (int)field(*table, "buckets")->items.size());
    int inBuckets = 0;
    for (size_t i = 0; i < field(*table, "buckets")->items.size(); i++) inBuckets += (int)field(*table, "buckets")->items[i].items.size();
    ASSERT_EQ(20, inBuckets);
    const JsonValue* tree = field(v, "tree");
    ASSERT_EQ(18, (int)field(*tree, "size")->integer);
    ASSERT_EQ(18, (int)field(*tree, "rows")->items.size());
    ASSERT_TRUE(field(*tree, "height")->integer >= 5 && field(*tree, "height")->integer <= 7);
    const JsonValue& root = field(*tree, "rows")->items[0];
    ASSERT_TRUE(field(root, "rank")->integer == 0);
    int roots = 0;
    for (size_t i = 0; i < field(*tree, "rows")->items.size(); i++) {
        const JsonValue& row = field(*tree, "rows")->items[i];
        ASSERT_EQ((int)i, (int)field(row, "rank")->integer);
        if (field(row, "parentRank")->integer == -1) roots++;
    }
    ASSERT_EQ(1, roots);
    ASSERT_EQ(20, (int)field(v, "heaps")->items.size());
    ASSERT_TRUE(field(v, "titleIndex")->get("tokens")->integer > 0);
    ASSERT_EQ(10, (int)field(*field(v, "rules"), "cancelLockMinutes")->integer);
}

// ---------------------------------------------------------------- SSE 事件

static void test_events_are_published() {
    std::unique_ptr<Api> api = sampleApi();
    std::shared_ptr<EventHub::Subscriber> sub = api->hub().subscribe();
    ASSERT_EQ(1, api->hub().count());
    call(*api, "POST", "/api/users", "{\"name\":\"事件測試\"}");
    call(*api, "POST", "/api/items/3/bids", "{\"bidder\":\"carol\",\"amount\":5000}");  // 商品 3 是 bob 賣的，carol 可以出價
    call(*api, "GET", "/api/state");                                                       // 讀取不會產生事件
    call(*api, "POST", "/api/items/3/bids", "{\"bidder\":\"carol\",\"amount\":1}");          // 失敗不會產生事件
    std::string event;
    bool closed = false;
    ASSERT_TRUE(EventHub::wait(*sub, 100, event, closed));
    JsonValue e1;
    std::string error;
    ASSERT_TRUE(JsonValue::parse(event, e1, error));
    ASSERT_EQ(std::string("register"), field(e1, "type")->text);
    ASSERT_EQ(std::string("test-client"), field(e1, "origin")->text);
    ASSERT_TRUE(EventHub::wait(*sub, 100, event, closed));
    JsonValue e2;
    ASSERT_TRUE(JsonValue::parse(event, e2, error));
    ASSERT_EQ(std::string("bid"), field(e2, "type")->text);
    ASSERT_EQ(3, (int)field(e2, "itemId")->integer);
    ASSERT_TRUE(field(e2, "version")->integer > field(e1, "version")->integer);
    ASSERT_FALSE(EventHub::wait(*sub, 50, event, closed));                                // 沒有更多事件
    api->hub().unsubscribe(sub);
    ASSERT_EQ(0, api->hub().count());
    call(*api, "POST", "/api/clock/next");                                                 // 取消訂閱後不會再收到（也不會 crash）
}

// ---------------------------------------------------------------- 持久化

static std::string readAll(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static void test_persistence_roundtrip_and_atomic_write() {
    std::string path = tempPath("test_persist.txt");
    std::filesystem::remove(path);
    Api::Options o;
    o.dataPath = path;
    std::string expected;
    {
        Api api(o);
        std::string msg = api.init();
        ASSERT_TRUE(contains(msg, "範例資料"));
        ASSERT_TRUE(std::filesystem::exists(path));                                // 啟動就會寫入範例資料
        call(api, "POST", "/api/users", "{\"name\":\"持久化\"}");
        call(api, "POST", "/api/items/3/bids", "{\"bidder\":\"持久化\",\"amount\":5000}");
        call(api, "POST", "/api/clock/advance", "{\"minutes\":7}");
        expected = api.saveText();
        ASSERT_EQ(expected, readAll(path));                                         // 每次操作後檔案與記憶體一致
        ASSERT_FALSE(std::filesystem::exists(path + ".tmp"));                       // 沒有殘留暫存檔
    }
    {
        Api again(o);
        std::string msg = again.init();
        ASSERT_TRUE(contains(msg, "已從存檔還原"));
        ASSERT_EQ(expected, again.saveText());                                      // 重啟後逐字相同
        ASSERT_EQ(expected, readAll(path));
    }
    std::filesystem::remove(path);
}

static void test_persistence_failed_operation_does_not_write() {
    std::string path = tempPath("test_persist2.txt");
    std::filesystem::remove(path);
    Api::Options o;
    o.dataPath = path;
    Api api(o);
    api.init();
    std::string before = readAll(path);
    long long v1 = api.version();
    call(api, "POST", "/api/items/3/bids", "{\"bidder\":\"bob\",\"amount\":1}");      // 失敗
    ASSERT_EQ(before, readAll(path));
    ASSERT_EQ(v1, api.version());                                                      // 版本也不變
    std::filesystem::remove(path);
}

static void test_persistence_broken_file_is_kept() {
    std::string path = tempPath("test_persist3.txt");
    for (const auto& entry : std::filesystem::directory_iterator("build")) {
        std::string name = entry.path().filename().string();
        if (name.rfind("test_persist3.txt", 0) == 0) std::filesystem::remove(entry.path());
    }
    {
        std::ofstream out(path, std::ios::binary);
        out << "AUCTION_V1\nnow|這不是數字\n";
    }
    Api::Options o;
    o.dataPath = path;
    Api api(o);
    std::string msg = api.init();
    ASSERT_TRUE(contains(msg, "存檔格式錯誤"));
    ASSERT_TRUE(contains(msg, ".broken-"));
    ASSERT_TRUE(contains(api.saveText(), "alice"));                                    // 改載入範例資料
    bool foundBroken = false;
    for (const auto& entry : std::filesystem::directory_iterator("build")) {
        std::string name = entry.path().filename().string();
        if (name.rfind("test_persist3.txt.broken-", 0) == 0) {
            foundBroken = true;
            ASSERT_TRUE(contains(readAll(entry.path().string()), "這不是數字"));        // 壞檔原樣保留
            std::filesystem::remove(entry.path());
        }
    }
    ASSERT_TRUE(foundBroken);
    std::filesystem::remove(path);
}

// ---------------------------------------------------------------- 並行

static void test_concurrent_bids_are_serialized() {
    std::unique_ptr<Api> api = sampleApi();
    call(*api, "POST", "/api/items",
         "{\"seller\":\"alice\",\"title\":\"搶標\",\"description\":\"\",\"startPrice\":1,\"minIncrement\":1,\"durationMinutes\":100000}");
    const int threads = 8, rounds = 300;
    std::atomic<int> accepted(0);
    std::vector<std::thread> pool;
    const char* names[] = {"bob", "carol", "dave", "eve"};
    for (int t = 0; t < threads; t++) {
        pool.emplace_back([&, t]() {
            for (int i = 0; i < rounds; i++) {
                JsonValue d;
                std::string error;
                JsonValue::parse(call(*api, "GET", "/api/items/21").body, d, error);
                long long minNext = field(*field(d, "item"), "minNextBid")->integer;
                std::string body = std::string("{\"bidder\":\"") + names[t % 4] + "\",\"amount\":" + std::to_string(minNext + (i % 3)) + "}";
                if (call(*api, "POST", "/api/items/21/bids", body).ok) accepted++;
                if (i % 7 == 0) call(*api, "POST", "/api/items/21/cancel", std::string("{\"bidder\":\"") + names[t % 4] + "\"}");
            }
        });
    }
    for (size_t i = 0; i < pool.size(); i++) pool[i].join();
    JsonValue d = parseOk(call(*api, "GET", "/api/items/21"));
    const JsonValue* hist = field(d, "history");
    ASSERT_EQ(accepted.load(), (int)hist->items.size());            // 歷史筆數 = 成功出價數
    long long maxActive = 0;
    for (size_t i = 0; i < hist->items.size(); i++) {
        if (field(hist->items[i], "active")->boolean && field(hist->items[i], "amount")->integer > maxActive) {
            maxActive = field(hist->items[i], "amount")->integer;
        }
    }
    const JsonValue* top = field(*field(d, "item"), "top");
    ASSERT_EQ(maxActive, field(*top, "amount")->integer);           // 最高價 = 所有未撤標出價的最大值
    ASSERT_TRUE(accepted.load() > 0);
}

void run_server_tests() {
    RUN_TEST(test_json_writer_escapes);
    RUN_TEST(test_json_writer_invalid_utf8_becomes_replacement);
    RUN_TEST(test_json_parse_values);
    RUN_TEST(test_json_parse_errors);
    RUN_TEST(test_health_and_state);
    RUN_TEST(test_unknown_routes_and_methods);
    RUN_TEST(test_register_user);
    RUN_TEST(test_user_page);
    RUN_TEST(test_list_item_and_detail);
    RUN_TEST(test_bid_and_cancel_flow);
    RUN_TEST(test_items_query_and_sort);
    RUN_TEST(test_upcoming_and_range);
    RUN_TEST(test_clock);
    RUN_TEST(test_save_load_reset);
    RUN_TEST(test_ds_snapshot);
    RUN_TEST(test_events_are_published);
    RUN_TEST(test_persistence_roundtrip_and_atomic_write);
    RUN_TEST(test_persistence_failed_operation_does_not_write);
    RUN_TEST(test_persistence_broken_file_is_kept);
    RUN_TEST(test_concurrent_bids_are_serialized);
}

// 「為什麼需要鎖」的重現實驗：不屬於 make test-server；執行 build/test_server --no-lock-experiment [有鎖/無鎖]
// 多個執行緒在極短時間內對同一件商品出價／撤標，結束後檢查不變量。useLock=false 時 AuctionSystem 會被同時修改。
static int runNoLockExperiment(bool useLock) {
    Api::Options o;
    o.dataPath = "";
    o.useLock = useLock;
    Api api(o);
    api.init();
    call(api, "POST", "/api/items",
         "{\"seller\":\"alice\",\"title\":\"搶標\",\"description\":\"\",\"startPrice\":1,\"minIncrement\":1,\"durationMinutes\":100000}");
    const int threads = 8, rounds = 2000;
    std::atomic<int> accepted(0), cancelled(0), serverErrors(0);
    std::vector<std::thread> pool;
    const char* names[] = {"bob", "carol", "dave", "eve"};
    for (int t = 0; t < threads; t++) {
        pool.emplace_back([&, t]() {
            for (int i = 0; i < rounds; i++) {
                std::string who = names[t % 4];
                // 不先讀價格（讀取也要鎖，會拖慢）：直接用遞增的金額亂出，成功與否由規則決定
                std::string body = "{\"bidder\":\"" + who + "\",\"amount\":" + std::to_string(2 + i * 2 + t) + "}";
                ApiResponse r = call(api, "POST", "/api/items/21/bids", body);
                if (r.status >= 500) serverErrors++;
                if (r.ok) accepted++;
                if (i % 3 == 0) {
                    ApiResponse c = call(api, "POST", "/api/items/21/cancel", "{\"bidder\":\"" + who + "\"}");
                    if (c.status >= 500) serverErrors++;
                    if (c.ok) cancelled++;
                }
            }
        });
    }
    for (size_t i = 0; i < pool.size(); i++) pool[i].join();
    ApiResponse d = call(api, "GET", "/api/items/21");
    JsonValue v;
    std::string error;
    bool parsed = JsonValue::parse(d.body, v, error);
    bool historyOk = false, topOk = false;
    if (parsed && v.get("history") != nullptr) {
        const JsonValue* hist = v.get("history");
        long long maxActive = 0;
        int active = 0;
        for (size_t i = 0; i < hist->items.size(); i++) {
            if (hist->items[i].get("active")->boolean) {
                active++;
                if (hist->items[i].get("amount")->integer > maxActive) maxActive = hist->items[i].get("amount")->integer;
            }
        }
        historyOk = (int)hist->items.size() == accepted.load() && (int)hist->items.size() - active == cancelled.load();
        const JsonValue* top = v.get("item")->get("top");
        topOk = (top != nullptr && top->type != JsonValue::NUL) ? top->get("amount")->integer == maxActive : maxActive == 0;
    }
    std::cout << (useLock ? "有鎖" : "無鎖") << "：成功出價 " << accepted.load() << "、成功撤標 " << cancelled.load()
              << "、5xx " << serverErrors.load() << "、回應可解析 " << parsed << "、歷史筆數吻合 " << historyOk
              << "、最高價吻合 " << topOk << std::endl;
    return (serverErrors.load() == 0 && parsed && historyOk && topOk) ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) == "--no-lock-experiment") {
        bool useLock = !(argc >= 3 && std::string(argv[2]) == "nolock");
        return runNoLockExperiment(useLock);
    }
    std::cout << "== 本機後端（Json、Api、事件、持久化、並行）==" << std::endl;
    run_server_tests();
    return printTestSummary();
}
