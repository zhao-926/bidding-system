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

void run_improvement_tests() {
    RUN_TEST(test_p4_random_bid_cancel_matches_legacy);
    RUN_TEST(test_p4_cancel_stack_order);
    RUN_TEST(test_p4_load_rebuilds_only_active);
}
