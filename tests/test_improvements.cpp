// test_improvements.cpp — 「發現問題」6 題改進的測試（問題 1～6）
//
// 共同做法：新做法（核心程式）與「舊做法／暴力解」隨機比對，結果必須逐筆相同。
// 測試檔可以自由使用 STL（限制只針對 core/）。
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_random.h"
#include "../core/AuctionSystem.h"
#include "../core/BST.h"
#include "../core/MaxHeap.h"
#include "../bench/legacy/LegacyMaxHeap.h"

static bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

// ======================================================================
// 問題 4：出價與撤標改用雜湊索引（biddingSet、activeBidsOf）
// ======================================================================

namespace {

// 暴力解用的出價紀錄（單純的 std::vector，每筆一個欄位）
struct ModelBid {
    int bidId;
    std::string bidder;
    long long amount;
    long long time;
    bool active;
};

// 暴力解：每件商品一個 vector（時間順序），完全照「舊做法」的語意計算預期結果
struct ModelItem {
    std::string seller;
    long long startPrice;
    long long increment;
    std::vector<ModelBid> bids;   // 由舊到新

    // 舊做法的撤標：由新到舊找第一筆「有效且是這位使用者」的出價
    int latestActiveOf(const std::string& user) const {
        for (int i = static_cast<int>(bids.size()) - 1; i >= 0; i--) {
            if (bids[i].active && bids[i].bidder == user) {
                return i;
            }
        }
        return -1;
    }
    int topIndex() const {
        int best = -1;
        for (int i = 0; i < static_cast<int>(bids.size()); i++) {
            if (!bids[i].active) continue;
            if (best < 0 || bids[i].amount > bids[best].amount ||
                (bids[i].amount == bids[best].amount && bids[i].time < bids[best].time)) {
                best = i;
            }
        }
        return best;
    }
    long long minNext() const {
        int top = topIndex();
        return top < 0 ? startPrice : bids[top].amount + increment;
    }
};

}  // namespace

// 檢查系統狀態與暴力解模型完全一致（最高價、歷史由新到舊的每個欄位、我出價過的商品清單與順序）
static void assertMatchesModel(const AuctionSystem& sys, const std::vector<ModelItem>& model,
                               const std::vector<std::string>& users,
                               const std::vector<std::vector<int> >& biddingOrder) {
    for (int itemId = 1; itemId <= static_cast<int>(model.size()); itemId++) {
        const ModelItem& m = model[itemId - 1];
        const Bid* top = sys.highestBid(itemId);
        int topIndex = m.topIndex();
        if (topIndex < 0) {
            ASSERT_TRUE(top == nullptr);
        } else {
            ASSERT_TRUE(top != nullptr);
            if (top != nullptr) {
                ASSERT_EQ(m.bids[topIndex].bidId, top->bidId);
            }
        }
        DynArray<Bid> history = sys.bidHistory(itemId);
        ASSERT_EQ(static_cast<int>(m.bids.size()), history.size());
        for (int i = 0; i < history.size() && i < static_cast<int>(m.bids.size()); i++) {
            const ModelBid& expected = m.bids[m.bids.size() - 1 - i];     // 歷史是由新到舊
            ASSERT_EQ(expected.bidId, history.get(i).bidId);
            ASSERT_EQ(expected.active, history.get(i).active);
            ASSERT_EQ(expected.amount, history.get(i).amount);
        }
        ASSERT_TRUE(sys.findItem(itemId)->bidHeap.isValid());
    }
    for (std::size_t u = 0; u < users.size(); u++) {
        const User* user = sys.findUser(users[u]);
        ASSERT_TRUE(user != nullptr);
        if (user == nullptr) continue;
        ASSERT_EQ(static_cast<int>(biddingOrder[u].size()), user->biddingItems.size());
        ASSERT_EQ(static_cast<int>(biddingOrder[u].size()), user->biddingSet.size());
        for (std::size_t i = 0; i < biddingOrder[u].size() && static_cast<int>(i) < user->biddingItems.size(); i++) {
            ASSERT_EQ(biddingOrder[u][i], user->biddingItems.get(static_cast<int>(i)));
            ASSERT_TRUE(user->biddingSet.contains(biddingOrder[u][i]));
        }
    }
}

// 隨機出價／撤標序列：每一步的結果、最高價、歷史狀態、biddingItems 內容與順序都與舊做法（暴力解）相同
static void test_p4_random_bid_cancel_matches_legacy() {
    for (unsigned long long seed = 1; seed <= 4; seed++) {
        SimpleRandom rng(seed * 7919);
        AuctionSystem sys;
        std::vector<std::string> users;
        users.push_back("alice");
        users.push_back("bob");
        users.push_back("carol");
        users.push_back("dave");
        users.push_back("eve");
        for (std::size_t i = 0; i < users.size(); i++) sys.registerUser(users[i]);

        std::vector<ModelItem> model;
        const int itemCount = 6;
        for (int i = 0; i < itemCount; i++) {
            ModelItem m;
            m.seller = users[i % 2];          // 賣家只有 alice、bob，其他人必能出價
            m.startPrice = 10 + i;
            m.increment = 1 + (i % 3);        // 加價幅度 >= 1，避免「金額與時間都相同」的並列
            Result r = sys.listItem(m.seller, "item" + std::to_string(i), "d", m.startPrice, m.increment, 100000);
            ASSERT_TRUE(r.ok);
            model.push_back(m);
        }
        std::vector<std::vector<int> > biddingOrder(users.size());
        int nextBidId = 1;

        for (int step = 0; step < 2500; step++) {
            int itemIndex = rng.next(itemCount);
            int itemId = itemIndex + 1;
            int userIndex = rng.next(static_cast<int>(users.size()));
            const std::string& user = users[userIndex];
            ModelItem& m = model[itemIndex];

            if (rng.next(100) < 70) {                                     // 出價
                long long amount = m.minNext() + (rng.next(4) == 0 ? -1 : rng.next(5));   // 偶爾故意出太低
                bool shouldSucceed = (user != m.seller) && amount >= m.minNext();
                Result r = sys.placeBid(user, itemId, amount);
                ASSERT_EQ(shouldSucceed, r.ok);
                if (shouldSucceed) {
                    ModelBid b;
                    b.bidId = nextBidId++;
                    b.bidder = user;
                    b.amount = amount;
                    b.time = 0;
                    b.active = true;
                    m.bids.push_back(b);
                    ASSERT_EQ(b.bidId, r.id);
                    bool seen = false;
                    for (std::size_t i = 0; i < biddingOrder[userIndex].size(); i++) {
                        if (biddingOrder[userIndex][i] == itemId) seen = true;
                    }
                    if (!seen) biddingOrder[userIndex].push_back(itemId);
                }
            } else {                                                      // 撤標
                int latest = m.latestActiveOf(user);
                Result r = sys.cancelBid(user, itemId);
                ASSERT_EQ(latest >= 0, r.ok);
                if (latest >= 0) {
                    m.bids[latest].active = false;
                } else {
                    ASSERT_TRUE(contains(r.message, "沒有可以撤回的有效出價"));
                }
            }
            if (step % 250 == 0) {
                assertMatchesModel(sys, model, users, biddingOrder);
            }
        }
        assertMatchesModel(sys, model, users, biddingOrder);

        // 存檔 -> 讀檔（索引在讀檔時重建）：狀態相同，而且之後的撤標行為也和原系統完全一樣
        AuctionSystem loaded;
        ASSERT_TRUE(loaded.loadFromString(sys.saveToString()).ok);
        ASSERT_EQ(sys.saveToString(), loaded.saveToString());
        assertMatchesModel(loaded, model, users, biddingOrder);
        for (int round = 0; round < 40; round++) {
            for (int itemId = 1; itemId <= itemCount; itemId++) {
                for (std::size_t u = 0; u < users.size(); u++) {
                    Result a = sys.cancelBid(users[u], itemId);
                    Result b = loaded.cancelBid(users[u], itemId);
                    ASSERT_EQ(a.ok, b.ok);
                    ASSERT_EQ(a.message, b.message);
                    int latest = model[itemId - 1].latestActiveOf(users[u]);
                    ASSERT_EQ(latest >= 0, a.ok);
                    if (latest >= 0) model[itemId - 1].bids[latest].active = false;
                }
            }
        }
        assertMatchesModel(sys, model, users, biddingOrder);
        assertMatchesModel(loaded, model, users, biddingOrder);
    }
}

// 同一個人在同一件商品出價多次、連續撤標：依序撤回「最新的」、再前一筆
static void test_p4_cancel_stack_order() {
    AuctionSystem sys;
    sys.registerUser("seller");
    sys.registerUser("bob");
    sys.registerUser("carol");
    int id = sys.listItem("seller", "x", "d", 100, 10, 1000).id;
    sys.placeBid("bob", id, 100);     // bidId 1
    sys.placeBid("carol", id, 110);   // 2
    sys.placeBid("bob", id, 120);     // 3
    sys.placeBid("bob", id, 130);     // 4
    ASSERT_EQ(4, sys.highestBid(id)->bidId);
    ASSERT_TRUE(sys.cancelBid("bob", id).ok);          // 撤 4
    ASSERT_EQ(3, sys.highestBid(id)->bidId);
    ASSERT_TRUE(sys.cancelBid("bob", id).ok);          // 撤 3
    ASSERT_EQ(2, sys.highestBid(id)->bidId);
    ASSERT_TRUE(sys.cancelBid("bob", id).ok);          // 撤 1
    ASSERT_EQ(2, sys.highestBid(id)->bidId);
    ASSERT_FALSE(sys.cancelBid("bob", id).ok);         // bob 已沒有有效出價
    ASSERT_TRUE(sys.cancelBid("carol", id).ok);
    ASSERT_TRUE(sys.highestBid(id) == nullptr);
    // 撤光之後 biddingItems 仍保留（出價過就算）
    ASSERT_EQ(1, sys.findUser("bob")->biddingItems.size());
}

// 讀檔時只重建「有效」出價：已撤標的出價不放入索引
static void test_p4_load_rebuilds_only_active() {
    AuctionSystem sys;
    sys.registerUser("seller");
    sys.registerUser("bob");
    int id = sys.listItem("seller", "x", "d", 100, 10, 1000).id;
    sys.placeBid("bob", id, 100);
    sys.placeBid("bob", id, 110);
    sys.cancelBid("bob", id);                          // 撤掉 110，剩 100 有效
    AuctionSystem loaded;
    ASSERT_TRUE(loaded.loadFromString(sys.saveToString()).ok);
    ASSERT_EQ(1, loaded.findItem(id)->activeBidsOf.find("bob")->size());
    ASSERT_TRUE(loaded.cancelBid("bob", id).ok);       // 撤 100
    ASSERT_FALSE(loaded.cancelBid("bob", id).ok);      // 沒有了
    ASSERT_TRUE(loaded.highestBid(id) == nullptr);
}

// ======================================================================
// 問題 2：只要前幾件卻處理全部（提早停止的走訪、先過濾再排序）
// ======================================================================

// 隨機標題用的詞（中英混合、大小寫混合，讓關鍵字有的常見、有的罕見）
static const char* const TITLE_WORDS[] = {
    "iPhone", "ipad", "藍牙", "耳機", "筆電", "Laptop", "二手", "全新", "書", "課本",
    "keyboard", "滑鼠", "MOUSE", "腳踏車", "螢幕", "Cable", "電風扇", "桌燈"
};
static const int TITLE_WORD_COUNT = sizeof(TITLE_WORDS) / sizeof(TITLE_WORDS[0]);

static std::string randomTitle(SimpleRandom& rng) {
    std::string title;
    int words = 1 + rng.next(3);
    for (int i = 0; i < words; i++) {
        if (i > 0) title += (rng.next(2) == 0) ? " " : "";
        title += TITLE_WORDS[rng.next(TITLE_WORD_COUNT)];
    }
    return title;
}

// 建立一個有隨機商品、出價、撤標與結標的系統（價格、出價數會大量重複，用來驗證穩定性）
static void buildRandomSystem(AuctionSystem& sys, unsigned long long seed, int itemCount) {
    SimpleRandom rng(seed);
    const char* users[] = {"u0", "u1", "u2", "u3", "u4", "u5"};
    for (int i = 0; i < 6; i++) sys.registerUser(users[i]);
    for (int i = 0; i < itemCount; i++) {
        long long start = 10 + rng.next(4) * 10;            // 起標價只有 4 種，價格大量重複
        sys.listItem(users[rng.next(2)], randomTitle(rng), "d", start, 5, 5 + rng.next(60));
    }
    for (int step = 0; step < itemCount * 3; step++) {
        int action = rng.next(10);
        int itemId = 1 + rng.next(itemCount);
        const char* user = users[2 + rng.next(4)];
        if (action < 6) {
            const Item* item = sys.findItem(itemId);
            sys.placeBid(user, itemId, AuctionSystem::minNextBid(*item) + rng.next(3) * 5);
        } else if (action < 8) {
            sys.cancelBid(user, itemId);
        } else if (action < 9) {
            sys.advanceTime(1 + rng.next(8));
        }
    }
}

// BST：提早停止的中序走訪 == 完整中序走訪的前 k 個
static void test_p2_bst_inorder_while() {
    BST<int, int> tree;
    SimpleRandom rng(99);
    for (int i = 0; i < 300; i++) tree.insert(rng.next(1000), i);
    DynArray<int> all;
    tree.inorder([&all](const int& key, const int&) { all.pushBack(key); });
    for (int limit = 0; limit <= all.size() + 3; limit++) {
        DynArray<int> got;
        int calls = 0;
        tree.inorderWhile([&](const int& key, const int&) {
            calls++;
            got.pushBack(key);
            return got.size() < limit;                      // limit <= 0 時第一個節點後就停
        });
        int expected = (limit < 1) ? 1 : (limit > all.size() ? all.size() : limit);
        ASSERT_EQ(expected, got.size());
        ASSERT_EQ(expected, calls);                          // 沒有多走訪任何節點
        for (int i = 0; i < got.size(); i++) ASSERT_EQ(all.get(i), got.get(i));
    }
    BST<int, int> empty;
    int calls = 0;
    empty.inorderWhile([&calls](const int&, const int&) { calls++; return true; });
    ASSERT_EQ(0, calls);
}

// upcomingItems（提早停止）與舊做法（完整走訪、只留前 maxCount 件）在隨機資料下逐筆相同
static void test_p2_upcoming_matches_legacy() {
    for (unsigned long long seed = 1; seed <= 6; seed++) {
        AuctionSystem sys;
        buildRandomSystem(sys, seed * 31, 120);
        // 舊做法等價：走訪整棵樹（用範圍查詢取得全部進行中商品，依結標時間由近到遠）
        DynArray<int> all = sys.itemsEndingBetween(-1000000, 1000000);
        int counts[] = {-3, 0, 1, 2, 5, 8, 50, all.size(), all.size() + 1, 500};
        for (std::size_t c = 0; c < sizeof(counts) / sizeof(counts[0]); c++) {
            int maxCount = counts[c];
            DynArray<int> got = sys.upcomingItems(maxCount);
            int expected = (maxCount <= 0 || maxCount > all.size()) ? all.size() : maxCount;
            ASSERT_EQ(expected, got.size());
            for (int i = 0; i < got.size(); i++) ASSERT_EQ(all.get(i), got.get(i));
        }
    }
    AuctionSystem emptySystem;
    ASSERT_EQ(0, emptySystem.upcomingItems(8).size());
}

// 舊做法（app.js 原本的 currentItemIds）：排序「全部」商品，再濾掉不符合關鍵字的
static DynArray<int> legacySortedSearch(const AuctionSystem& sys, const std::string& keyword, SortField field,
                                        bool ascending, bool openOnly) {
    DynArray<int> matches = sys.searchItems(keyword, openOnly);
    DynArray<int> sorted = sys.sortedItems(field, ascending, openOnly);
    std::vector<bool> allowed(sys.allItemIds().size() + 2, false);
    for (int i = 0; i < matches.size(); i++) allowed[matches.get(i)] = true;
    DynArray<int> result;
    for (int i = 0; i < sorted.size(); i++) {
        if (allowed[sorted.get(i)]) result.pushBack(sorted.get(i));
    }
    return result;
}

static void test_p2_sorted_search_matches_legacy() {
    const char* keywords[] = {"", "iphone", "IPHONE", "耳機", "藍牙耳機", "e", "book", "z", "全新", "mouse", "電"};
    for (unsigned long long seed = 1; seed <= 5; seed++) {
        AuctionSystem sys;
        buildRandomSystem(sys, seed * 977, 150);
        int total = 0;
        for (std::size_t k = 0; k < sizeof(keywords) / sizeof(keywords[0]); k++) {
            for (int f = 0; f < 3; f++) {
                for (int dir = 0; dir < 2; dir++) {
                    for (int open = 0; open < 2; open++) {
                        SortField field = (f == 0) ? SORT_BY_PRICE : (f == 1 ? SORT_BY_BID_COUNT : SORT_BY_END_TIME);
                        DynArray<int> expected = legacySortedSearch(sys, keywords[k], field, dir == 0, open == 1);
                        DynArray<int> got = sys.sortedSearch(keywords[k], field, dir == 0, open == 1);
                        ASSERT_EQ(expected.size(), got.size());
                        for (int i = 0; i < got.size() && i < expected.size(); i++) {
                            ASSERT_EQ(expected.get(i), got.get(i));       // 含穩定性：相同值維持刊登順序
                        }
                        total += got.size();
                    }
                }
            }
        }
        ASSERT_TRUE(total > 0);                              // 確認測試真的有東西可比
    }
}

// ======================================================================
// 問題 3：關鍵字搜尋改用倒排索引
// ======================================================================

static std::string lowerAscii(const std::string& text) {
    std::string result = text;
    for (std::size_t i = 0; i < result.size(); i++) {
        if (result[i] >= 'A' && result[i] <= 'Z') result[i] = static_cast<char>(result[i] - 'A' + 'a');
    }
    return result;
}

// 舊做法（線性掃描）：逐件商品比對標題，依刊登順序
static DynArray<int> legacySearch(const AuctionSystem& sys, const std::string& keyword, bool openOnly) {
    DynArray<int> found;
    std::string lowerKeyword = lowerAscii(keyword);
    for (int i = 0; i < sys.allItemIds().size(); i++) {
        const Item* item = sys.findItem(sys.allItemIds().get(i));
        if (openOnly && item->status != Item::OPEN) continue;
        if (lowerKeyword.empty() || lowerAscii(item->title).find(lowerKeyword) != std::string::npos) {
            found.pushBack(item->itemId);
        }
    }
    return found;
}

static std::string charsToText(const DynArray<std::string>& chars) {
    std::string out;
    for (int i = 0; i < chars.size(); i++) out += (i > 0 ? "," : "") + chars.get(i);
    return out;
}

// UTF-8 斷詞：以「字元」切分，不是 byte（這個預期結果和 JS 測試裡的是同一份）
static void test_p3_split_chars() {
    DynArray<std::string> chars;
    ASSERT_TRUE(AuctionSystem::splitChars("abc", chars));
    ASSERT_EQ(std::string("a,b,c"), charsToText(chars));

    DynArray<std::string> cjk;
    ASSERT_TRUE(AuctionSystem::splitChars("藍牙耳機", cjk));
    ASSERT_EQ(4, cjk.size());
    ASSERT_EQ(std::string("藍,牙,耳,機"), charsToText(cjk));

    DynArray<std::string> mixed;
    ASSERT_TRUE(AuctionSystem::splitChars("a藍é\xF0\x9F\x98\x80 b", mixed));     // 含 2、3、4 byte 的字元
    ASSERT_EQ(6, mixed.size());
    ASSERT_EQ(std::string("a,藍,é,\xF0\x9F\x98\x80, ,b"), charsToText(mixed));

    DynArray<std::string> empty;
    ASSERT_TRUE(AuctionSystem::splitChars("", empty));
    ASSERT_EQ(0, empty.size());

    DynArray<std::string> bad1;
    ASSERT_FALSE(AuctionSystem::splitChars("a\xE8\x97", bad1));          // 不完整的 3 byte 字元
    DynArray<std::string> bad2;
    ASSERT_FALSE(AuctionSystem::splitChars("\x97", bad2));               // 落單的後續 byte
    ASSERT_EQ(1, bad2.size());
}

static void test_p3_search_basics() {
    AuctionSystem sys;
    sys.registerUser("s");
    sys.listItem("s", "藍牙耳機 Pro", "d", 10, 1, 100);        // 1
    sys.listItem("s", "有線耳機", "d", 10, 1, 100);            // 2
    sys.listItem("s", "iPhone 13", "d", 10, 1, 200);          // 3
    sys.listItem("s", "耳", "d", 10, 1, 100);                 // 4
    ASSERT_EQ(2, sys.searchItems("耳機", false).size());
    ASSERT_EQ(1, sys.searchItems("藍牙耳機", false).size());
    ASSERT_EQ(3, sys.searchItems("耳", false).size());         // 單字：unigram
    ASSERT_EQ(1, sys.searchItems("IPHONE", false).size());     // 不分大小寫
    ASSERT_EQ(3, sys.searchItems("iphone", false).get(0));
    ASSERT_EQ(1, sys.searchItems("e 1", false).size());        // 含空白的關鍵字
    ASSERT_EQ(0, sys.searchItems("不存在", false).size());
    ASSERT_EQ(0, sys.searchItems("牙機", false).size());       // 兩個字都存在但不相鄰
    ASSERT_EQ(4, sys.searchItems("", false).size());
    sys.advanceTime(150);                                     // 1、2、4 結標
    ASSERT_EQ(1, sys.searchItems("iphone", true).size());
    ASSERT_EQ(0, sys.searchItems("耳機", true).size());
    ASSERT_EQ(2, sys.searchItems("耳機", false).size());       // 結標後 openOnly=false 仍搜得到
    ASSERT_EQ(1, sys.searchItems("", true).size());
}

static void test_p3_random_search_matches_legacy() {
    const char* pieces[] = {"iPhone", "ipad", "藍牙", "耳機", "筆電", "Laptop", "二手", "全新", "書", "課本", "A",
                            "keyboard", "滑鼠", "MOUSE", "腳踏車", "螢幕", "aaa", "ab", "😀", "é", " ", "-", "(", "電"};
    const int pieceCount = sizeof(pieces) / sizeof(pieces[0]);
    for (unsigned long long seed = 1; seed <= 6; seed++) {
        SimpleRandom rng(seed * 4099);
        AuctionSystem sys;
        sys.registerUser("s");
        std::vector<std::string> titles;
        for (int i = 0; i < 250; i++) {
            std::string title;
            int count = 1 + rng.next(4);
            for (int j = 0; j < count; j++) title += pieces[rng.next(pieceCount)];
            titles.push_back(title);
            ASSERT_TRUE(sys.listItem("s", title, "d", 10, 1, 1 + rng.next(100)).ok);
        }
        sys.advanceTime(40);                                  // 一部分商品結標，測 openOnly
        // 關鍵字：標題的任意子字串（一定有符合）、片段拼接、單一片段、隨機組合（多半沒有符合）
        std::vector<std::string> keywords;
        for (int i = 0; i < 120; i++) {
            const std::string& t = titles[rng.next(static_cast<int>(titles.size()))];
            DynArray<std::string> chars;
            AuctionSystem::splitChars(t, chars);
            int from = rng.next(chars.size());
            int len = 1 + rng.next(chars.size() - from);
            std::string kw;
            for (int c = from; c < from + len; c++) kw += chars.get(c);
            keywords.push_back(kw);
            std::string upper = kw;                           // 大小寫變化
            for (std::size_t c = 0; c < upper.size(); c++) {
                if (upper[c] >= 'a' && upper[c] <= 'z') upper[c] = static_cast<char>(upper[c] - 'a' + 'A');
            }
            keywords.push_back(upper);
        }
        for (int i = 0; i < 60; i++) {
            std::string kw = std::string(pieces[rng.next(pieceCount)]) + pieces[rng.next(pieceCount)];
            keywords.push_back(kw);
        }
        keywords.push_back("");
        keywords.push_back("\xE8\x97");                       // 不合法 UTF-8：走線性掃描，結果仍要一致
        int totalMatches = 0;
        for (int round = 0; round < 3; round++) {
            AuctionSystem loaded;                              // round 1：存檔讀檔重建；round 2：reset 後重新載入
            const AuctionSystem* target = &sys;
            if (round >= 1) {
                ASSERT_TRUE(loaded.loadFromString(sys.saveToString()).ok);
                if (round == 2) {
                    ASSERT_TRUE(loaded.loadSampleData().ok);
                    ASSERT_TRUE(loaded.loadFromString(sys.saveToString()).ok);
                }
                target = &loaded;
            }
            for (std::size_t k = 0; k < keywords.size(); k++) {
                for (int open = 0; open < 2; open++) {
                    DynArray<int> expected = legacySearch(*target, keywords[k], open == 1);
                    DynArray<int> got = target->searchItems(keywords[k], open == 1);
                    ASSERT_EQ(expected.size(), got.size());
                    for (int i = 0; i < got.size() && i < expected.size(); i++) ASSERT_EQ(expected.get(i), got.get(i));
                    totalMatches += got.size();
                }
            }
        }
        ASSERT_TRUE(totalMatches > 500);                      // 確認測試真的有東西可比
    }
}

// ======================================================================
// 問題 5：Heap 位置表由 HashTable 改成陣列（共用位置表、方案 A）
// ======================================================================

namespace {
struct P5Item {
    int id;
    long long amount;
    long long time;
    int getId() const { return id; }
    bool hasHigherPriority(const P5Item& other) const {
        if (amount != other.amount) return amount > other.amount;
        return time < other.time;
    }
};
}  // namespace

// 隨機 push / pop / removeById：陣列索引版與舊的雜湊版，每一步回傳值、堆頂、整個陣列內容都相同
static void test_p5_array_heap_matches_hash_heap() {
    for (unsigned long long seed = 1; seed <= 5; seed++) {
        SimpleRandom rng(seed * 3571);
        MaxHeap<P5Item> arrayHeap;
        HashMaxHeap<P5Item> hashHeap;
        int nextId = 1;
        for (int step = 0; step < 4000; step++) {
            int action = rng.next(100);
            if (action < 50) {
                P5Item item;
                item.id = nextId++;
                item.amount = rng.next(60);                  // 金額大量重複，測試並列處理
                item.time = step;
                ASSERT_EQ(hashHeap.push(item), arrayHeap.push(item));
            } else if (action < 62) {
                P5Item dup;                                  // 重複 id 必須被拒絕
                dup.id = 1 + rng.next(nextId);
                dup.amount = 5;
                dup.time = step;
                ASSERT_EQ(hashHeap.push(dup), arrayHeap.push(dup));
            } else if (action < 75) {
                ASSERT_EQ(hashHeap.pop(), arrayHeap.pop());
            } else {
                int id = 1 + rng.next(nextId + 3);           // 含不存在的 id
                ASSERT_EQ(hashHeap.contains(id), arrayHeap.contains(id));
                ASSERT_EQ(hashHeap.removeById(id), arrayHeap.removeById(id));
            }
            ASSERT_EQ(hashHeap.size(), arrayHeap.size());
            if (step % 100 == 0) {
                ASSERT_TRUE(arrayHeap.isValid());
                ASSERT_TRUE(hashHeap.isValid());
                for (int i = 0; i < arrayHeap.size(); i++) {
                    ASSERT_EQ(hashHeap.at(i).id, arrayHeap.at(i).id);   // 陣列內容逐格相同
                }
            }
            if (!arrayHeap.empty()) ASSERT_EQ(hashHeap.top()->id, arrayHeap.top()->id);
        }
        ASSERT_TRUE(arrayHeap.isValid());
        while (!arrayHeap.empty()) {                         // 全部 pop 出來，順序也相同
            ASSERT_EQ(hashHeap.top()->id, arrayHeap.top()->id);
            arrayHeap.pop();
            hashHeap.pop();
        }
        ASSERT_TRUE(hashHeap.empty());
    }
}

// 多個 Heap 共用同一張位置表：互不干擾，別人的 id 不會被誤刪，已登記的 id 不能再被別的 Heap 加入
static void test_p5_shared_positions_between_heaps() {
    DynArray<int> shared;
    MaxHeap<P5Item> a;
    MaxHeap<P5Item> b;
    a.useSharedPositions(&shared);
    b.useSharedPositions(&shared);
    SimpleRandom rng(77);
    std::vector<int> inA;
    std::vector<int> inB;
    for (int id = 1; id <= 600; id++) {
        P5Item item;
        item.id = id;
        item.amount = rng.next(100);
        item.time = id;
        if (rng.next(2) == 0) { ASSERT_TRUE(a.push(item)); inA.push_back(id); }
        else { ASSERT_TRUE(b.push(item)); inB.push_back(id); }
    }
    ASSERT_TRUE(a.isValid());
    ASSERT_TRUE(b.isValid());
    ASSERT_EQ(600, a.size() + b.size());
    for (std::size_t i = 0; i < inA.size(); i++) {
        ASSERT_TRUE(a.contains(inA[i]));
        ASSERT_FALSE(b.contains(inA[i]));                    // 屬於 a 的 id，b 說「沒有」
        ASSERT_FALSE(b.removeById(inA[i]));                  // 而且不會被 b 誤刪
    }
    ASSERT_EQ(static_cast<int>(inA.size()), a.size());
    P5Item clash;
    clash.id = inA[0];
    clash.amount = 1;
    clash.time = 1;
    ASSERT_FALSE(b.push(clash));                             // 已登記在 a，b 不能再加入同 id
    ASSERT_FALSE(a.push(clash));
    P5Item negative;
    negative.id = -5;
    negative.amount = 1;
    negative.time = 1;
    ASSERT_FALSE(a.push(negative));                          // 負數 id 不合法
    // 交錯刪除、再各自驗證
    for (std::size_t i = 0; i < inA.size(); i += 2) ASSERT_TRUE(a.removeById(inA[i]));
    for (std::size_t i = 0; i < inB.size(); i += 3) ASSERT_TRUE(b.removeById(inB[i]));
    ASSERT_TRUE(a.isValid());
    ASSERT_TRUE(b.isValid());
    ASSERT_FALSE(a.contains(inA[0]));
    ASSERT_TRUE(b.push(clash));                              // a 已刪除這個 id，b 現在可以加入
    ASSERT_TRUE(b.isValid());
    a.clear();                                               // clear 只會登記自己的 id，不影響 b
    ASSERT_TRUE(a.empty());
    ASSERT_TRUE(b.isValid());
    ASSERT_TRUE(b.contains(clash.id));
    // 複製：共用表的複製品仍指向同一張表；自己擁有表的複製品彼此獨立
    MaxHeap<P5Item> own;
    P5Item x;
    x.id = 1; x.amount = 10; x.time = 1;
    own.push(x);
    MaxHeap<P5Item> copy(own);
    copy.push(P5Item{2, 20, 2});
    ASSERT_EQ(1, own.size());
    ASSERT_EQ(2, copy.size());
    ASSERT_FALSE(own.contains(2));
    ASSERT_TRUE(copy.isValid());
    ASSERT_TRUE(own.isValid());
}

// 全系統只有一張位置表：多件商品、大量出價與撤標之後，每件商品的 Heap 都合法
static void test_p5_auction_shared_table_consistency() {
    AuctionSystem sys;
    sys.registerUser("s");
    sys.registerUser("a");
    sys.registerUser("b");
    for (int i = 0; i < 30; i++) sys.listItem("s", "item", "d", 10, 1, 100000);
    SimpleRandom rng(5);
    for (int step = 0; step < 6000; step++) {
        int itemId = 1 + rng.next(30);
        const char* user = (rng.next(2) == 0) ? "a" : "b";
        if (rng.next(4) != 0) {
            sys.placeBid(user, itemId, AuctionSystem::minNextBid(*sys.findItem(itemId)) + rng.next(3));
        } else {
            sys.cancelBid(user, itemId);
        }
    }
    for (int itemId = 1; itemId <= 30; itemId++) ASSERT_TRUE(sys.findItem(itemId)->bidHeap.isValid());
    AuctionSystem loaded;
    ASSERT_TRUE(loaded.loadFromString(sys.saveToString()).ok);
    for (int itemId = 1; itemId <= 30; itemId++) ASSERT_TRUE(loaded.findItem(itemId)->bidHeap.isValid());
    ASSERT_EQ(sys.saveToString(), loaded.saveToString());
}

// 讀檔驗證：出價編號必須在合理範圍、不可重複（位置表是陣列，編號不能無限大）
static void test_p5_load_validates_bid_ids() {
    const std::string header = "AUCTION_V1\nnow|0\nnextItemId|3\nnextBidId|10\nuser|s\nuser|b\n"
                               "item|1|s|t1|d|10|1|100|0||0\nitem|2|s|t2|d|10|1|100|0||0\n";
    AuctionSystem ok;
    ASSERT_TRUE(ok.loadFromString(header + "bid|1|1|b|10|0|1\nbid|2|2|b|10|0|1\n").ok);
    AuctionSystem sys;
    sys.loadSampleData();
    std::string before = sys.saveToString();
    Result zero = sys.loadFromString(header + "bid|0|1|b|10|0|1\n");
    ASSERT_FALSE(zero.ok);
    ASSERT_TRUE(contains(zero.message, "出價編號超出範圍"));
    ASSERT_FALSE(sys.loadFromString(header + "bid|99999999999|1|b|10|0|1\n").ok);
    ASSERT_FALSE(sys.loadFromString(header + "bid|2000000000|1|b|10|0|1\n").ok);   // 超過上限，不會配置巨大的陣列
    Result duplicate = sys.loadFromString(header + "bid|5|1|b|10|0|1\nbid|5|2|b|10|0|1\n");   // 不同商品的同一個 id
    ASSERT_FALSE(duplicate.ok);
    ASSERT_TRUE(contains(duplicate.message, "出價編號重複"));
    ASSERT_EQ(before, sys.saveToString());                  // 失敗不會破壞現有資料
    // nextBidId 設在上限之後：出價會得到明確的錯誤訊息，不會 crash
    AuctionSystem full;
    ASSERT_TRUE(full.loadFromString("AUCTION_V1\nnow|0\nnextItemId|2\nnextBidId|10000001\nuser|s\nuser|b\n"
                                    "item|1|s|t1|d|10|1|100|0||0\n").ok);
    Result r = full.placeBid("b", 1, 50);
    ASSERT_FALSE(r.ok);
    ASSERT_TRUE(contains(r.message, "已達上限"));
}

// ======================================================================
// 問題 6：結標前不可撤標（bid shielding）＋最後一刻出價自動延長結標（soft close）
// ======================================================================

// 準備：賣家 s 刊登一件第 100 分鐘結標的商品（id 1）；b、c 是競標者
static void p6Setup(AuctionSystem& sys, long long duration = 100) {
    sys.registerUser("s");
    sys.registerUser("b");
    sys.registerUser("c");
    sys.listItem("s", "item", "d", 10, 1, duration);
}

// 例子 A：剩餘時間 > N 可以撤標；剩餘時間 <= N（含剛好 N）不可撤標，訊息明確
static void test_p6_cancel_lock_window() {
    ASSERT_EQ(10, AuctionSystem::CANCEL_LOCK_MINUTES);
    AuctionSystem sys;
    p6Setup(sys);
    sys.advanceTime(50);
    ASSERT_TRUE(sys.placeBid("b", 1, 20).ok);
    sys.advanceTime(39);                                    // 第 89 分鐘：剩餘 11 > 10
    Result early = sys.cancelBid("b", 1);
    ASSERT_TRUE(early.ok);
    ASSERT_TRUE(sys.placeBid("b", 1, 20).ok);               // 剩餘 11 分鐘，不會延長
    ASSERT_EQ(100, sys.findItem(1)->endTime);
    sys.advanceTime(1);                                     // 第 90 分鐘：剩餘剛好 10 → 鎖定
    Result locked = sys.cancelBid("b", 1);
    ASSERT_FALSE(locked.ok);
    ASSERT_TRUE(contains(locked.message, "結標前 10 分鐘內不可撤回出價"));
    ASSERT_EQ(20, sys.highestBid(1)->amount);               // 出價仍在
    ASSERT_TRUE(sys.findItem(1)->bidHeap.isValid());
    sys.advanceTime(5);                                     // 越接近結標越不能撤
    ASSERT_FALSE(sys.cancelBid("b", 1).ok);
    // 沒有出價的人撤標，仍是「沒有可撤回的出價」（鎖定規則只在有出價時才會輪到）
    AuctionSystem sys2;
    p6Setup(sys2);
    ASSERT_FALSE(sys2.cancelBid("c", 1).ok);
}

// 例子 B：剩餘時間 < W 才延長；延長為 now + W；連續延長多次；之後才結標
static void test_p6_soft_close_extends() {
    ASSERT_EQ(5, AuctionSystem::SOFT_CLOSE_WINDOW);
    AuctionSystem sys;
    p6Setup(sys);
    sys.advanceTime(94);                                    // 剩餘 6：不延長
    Result r1 = sys.placeBid("b", 1, 20);
    ASSERT_TRUE(r1.ok);
    ASSERT_FALSE(contains(r1.message, "延長"));
    ASSERT_EQ(100, sys.findItem(1)->endTime);
    sys.advanceTime(1);                                     // 第 95 分鐘：剩餘剛好 5，不是「不到 5」→ 不延長
    ASSERT_TRUE(sys.placeBid("c", 1, 21).ok);
    ASSERT_EQ(100, sys.findItem(1)->endTime);
    sys.advanceTime(1);                                     // 第 96 分鐘：剩餘 4 → 延長為 101
    Result r2 = sys.placeBid("b", 1, 22);
    ASSERT_TRUE(r2.ok);
    ASSERT_TRUE(contains(r2.message, "已自動延長結標至第 101 分鐘"));
    ASSERT_EQ(101, sys.findItem(1)->endTime);
    sys.advanceTime(4);                                     // 第 100 分鐘：原本的結標時間，現在還沒結標
    ASSERT_TRUE(sys.findItem(1)->status == Item::OPEN);
    ASSERT_EQ(1, (int)sys.upcomingItems(8).size());
    ASSERT_TRUE(sys.placeBid("c", 1, 23).ok);               // 剩餘 1 → 再延長為 105
    ASSERT_EQ(105, sys.findItem(1)->endTime);
    ASSERT_FALSE(sys.cancelBid("c", 1).ok);                 // 延長後以新的結標時間計算：剩餘 5 <= 10，不可撤標
    sys.advanceTime(4);                                     // 第 104 分鐘仍進行中
    ASSERT_TRUE(sys.findItem(1)->status == Item::OPEN);
    sys.advanceTime(1);                                     // 第 105 分鐘：結標，得標者是最高價的 c
    ASSERT_TRUE(sys.findItem(1)->status != Item::OPEN);
    ASSERT_EQ(0, (int)sys.upcomingItems(8).size());
    ASSERT_EQ(23, sys.findItem(1)->bidHeap.top()->amount);
}

// 延長結標後，AVL 樹順序與 upcomingItems / itemsEndingBetween 仍正確；其他商品不受影響
static void test_p6_tree_order_after_extension() {
    AuctionSystem sys;
    sys.registerUser("s");
    sys.registerUser("b");
    sys.listItem("s", "a", "d", 10, 1, 100);   // 1：第 100 分鐘
    sys.listItem("s", "b", "d", 10, 1, 98);    // 2：第 98 分鐘
    sys.listItem("s", "c", "d", 10, 1, 102);   // 3：第 102 分鐘
    sys.advanceTime(97);
    ASSERT_TRUE(sys.placeBid("b", 2, 10).ok);               // 2 剩 1 分鐘 → 延長為 102（與商品 3 同一時刻，依 id 排序）
    ASSERT_EQ(102, sys.findItem(2)->endTime);
    DynArray<int> order = sys.upcomingItems(8);
    ASSERT_EQ(3, (int)order.size());
    ASSERT_EQ(1, order.get(0));
    ASSERT_EQ(2, order.get(1));
    ASSERT_EQ(3, order.get(2));
    ASSERT_TRUE(sys.placeBid("b", 1, 10).ok);               // 1 剩 3 分鐘 → 延長為 102；三件同一時刻
    ASSERT_EQ(102, sys.findItem(1)->endTime);
    order = sys.upcomingItems(8);
    ASSERT_EQ(1, order.get(0));
    ASSERT_EQ(2, order.get(1));
    ASSERT_EQ(3, order.get(2));
    ASSERT_EQ(3, (int)sys.itemsEndingBetween(102, 102).size());
    ASSERT_EQ(0, (int)sys.itemsEndingBetween(98, 101).size());
    sys.advanceTime(4);                                     // 第 101 分鐘：都還沒結標
    ASSERT_EQ(3, (int)sys.upcomingItems(8).size());
    sys.advanceToNextEnd();                                 // 直接跳到下一個結標時間：第 102 分鐘，三件一起結標
    ASSERT_EQ(102, sys.now());
    ASSERT_EQ(0, (int)sys.upcomingItems(8).size());
    ASSERT_EQ(3, (int)sys.lastClosedItems().size());
}

// 隨機出價／撤標／快轉：與暴力解（只記每件商品的 endTime 並照規則推算）逐步比對，並檢查樹的順序
static void test_p6_random_matches_model() {
    SimpleRandom rng(61);
    AuctionSystem sys;
    sys.registerUser("s");
    sys.registerUser("a");
    sys.registerUser("b");
    const int itemCount = 12;
    std::vector<long long> modelEnd;
    std::vector<bool> modelOpen;
    for (int i = 0; i < itemCount; i++) {
        long long duration = 20 + rng.next(60);
        sys.listItem("s", "item", "d", 10, 1, duration);
        modelEnd.push_back(duration);
        modelOpen.push_back(true);
    }
    long long now = 0;
    for (int step = 0; step < 4000; step++) {
        int action = rng.next(10);
        if (action < 2) {
            int minutes = 1 + rng.next(3);
            sys.advanceTime(minutes);
            now += minutes;
            for (int i = 0; i < itemCount; i++) {
                if (modelOpen[i] && modelEnd[i] <= now) modelOpen[i] = false;
            }
        } else {
            int index = rng.next(itemCount);
            int itemId = index + 1;
            const char* user = (rng.next(2) == 0) ? "a" : "b";
            bool isCancel = action >= 8;
            bool hasBid = false;
            if (isCancel) {
                const Item* item = sys.findItem(itemId);
                const DynArray<Bid*>* mine = item->activeBidsOf.find(user);
                hasBid = (mine != nullptr && !mine->empty());
            }
            Result r = isCancel ? sys.cancelBid(user, itemId)
                                : sys.placeBid(user, itemId, AuctionSystem::minNextBid(*sys.findItem(itemId)));
            bool open = modelOpen[index] && modelEnd[index] > now;
            long long remaining = modelEnd[index] - now;
            if (isCancel) {
                bool expected = open && hasBid && remaining > AuctionSystem::CANCEL_LOCK_MINUTES;
                ASSERT_EQ(expected, r.ok);
            } else {
                ASSERT_EQ(open, r.ok);
                if (open && remaining < AuctionSystem::SOFT_CLOSE_WINDOW) {
                    modelEnd[index] = now + AuctionSystem::SOFT_CLOSE_WINDOW;
                }
            }
            ASSERT_EQ(modelEnd[index], sys.findItem(itemId)->endTime);
        }
        if (step % 40 == 0) {
            // upcomingItems 必須等於「進行中商品依 (endTime, id) 排序」
            DynArray<int> order = sys.upcomingItems(0);
            std::vector<std::pair<long long, int> > expected;
            for (int i = 0; i < itemCount; i++) {
                if (modelOpen[i]) expected.push_back(std::make_pair(modelEnd[i], i + 1));
            }
            std::sort(expected.begin(), expected.end());
            ASSERT_EQ((int)expected.size(), (int)order.size());
            for (int i = 0; i < (int)expected.size() && i < order.size(); i++) {
                ASSERT_EQ(expected[i].second, order.get(i));
            }
        }
    }
}

// 延長後存檔／讀檔：endTime 保留、存檔格式不變（逐位元組相同），讀檔後在延長後的時間結標
static void test_p6_save_load_after_extension() {
    AuctionSystem sys;
    p6Setup(sys);
    sys.advanceTime(97);
    ASSERT_TRUE(sys.placeBid("b", 1, 20).ok);               // 延長為 102
    std::string text = sys.saveToString();
    AuctionSystem loaded;
    ASSERT_TRUE(loaded.loadFromString(text).ok);
    ASSERT_EQ(text, loaded.saveToString());
    ASSERT_EQ(102, loaded.findItem(1)->endTime);
    loaded.advanceTime(4);                                  // 第 101 分鐘：進行中
    ASSERT_TRUE(loaded.findItem(1)->status == Item::OPEN);
    ASSERT_FALSE(loaded.cancelBid("b", 1).ok);              // 在鎖定時間內
    loaded.advanceTime(1);
    ASSERT_TRUE(loaded.findItem(1)->status != Item::OPEN);
}

void run_improvement_tests() {
    RUN_TEST(test_p4_random_bid_cancel_matches_legacy);
    RUN_TEST(test_p4_cancel_stack_order);
    RUN_TEST(test_p4_load_rebuilds_only_active);
    RUN_TEST(test_p2_bst_inorder_while);
    RUN_TEST(test_p2_upcoming_matches_legacy);
    RUN_TEST(test_p2_sorted_search_matches_legacy);
    RUN_TEST(test_p3_split_chars);
    RUN_TEST(test_p3_search_basics);
    RUN_TEST(test_p3_random_search_matches_legacy);
    RUN_TEST(test_p5_array_heap_matches_hash_heap);
    RUN_TEST(test_p5_shared_positions_between_heaps);
    RUN_TEST(test_p5_auction_shared_table_consistency);
    RUN_TEST(test_p5_load_validates_bid_ids);
    RUN_TEST(test_p6_cancel_lock_window);
    RUN_TEST(test_p6_soft_close_extends);
    RUN_TEST(test_p6_tree_order_after_extension);
    RUN_TEST(test_p6_random_matches_model);
    RUN_TEST(test_p6_save_load_after_extension);
}
