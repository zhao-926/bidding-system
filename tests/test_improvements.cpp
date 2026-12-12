// test_improvements.cpp — 「發現問題」6 題改進的測試（問題 1～6）
//
// 共同做法：新做法（核心程式）與「舊做法／暴力解」隨機比對，結果必須逐筆相同。
// 測試檔可以自由使用 STL（限制只針對 core/）。
#include <cstdio>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_random.h"
#include "../core/AuctionSystem.h"
#include "../core/BST.h"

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

void run_improvement_tests() {
    RUN_TEST(test_p4_random_bid_cancel_matches_legacy);
    RUN_TEST(test_p4_cancel_stack_order);
    RUN_TEST(test_p4_load_rebuilds_only_active);
    RUN_TEST(test_p2_bst_inorder_while);
    RUN_TEST(test_p2_upcoming_matches_legacy);
    RUN_TEST(test_p2_sorted_search_matches_legacy);
}
