// test_avltree.cpp — AVL 樹（問題 1）的測試
//
// 驗證三件事：
//   (a) 中序走訪仍有序 (b) 每個節點的平衡因子 ∈ {-1,0,1}、儲存的高度正確（AVLTree::isValid）
//   (c) 與舊的 BST、std::map（暴力解）隨機比對，所有查詢結果相同
// 測試檔可以自由使用 STL（限制只針對 core/）。
#include <cmath>
#include <map>
#include <vector>

#include "test_framework.h"
#include "test_random.h"
#include "../core/AVLTree.h"
#include "../core/AuctionSystem.h"
#include "../core/BST.h"

// 樹高上限：AVL 保證 height <= 1.4405 * log2(n + 2) - 0.3277
static int avlHeightBound(int n) {
    return static_cast<int>(1.4405 * std::log2(static_cast<double>(n) + 2.0)) + 1;
}

static void test_avl_basic_operations() {
    AVLTree<int, int> tree;
    ASSERT_TRUE(tree.empty());
    ASSERT_EQ(0, tree.height());
    ASSERT_TRUE(tree.isValid());
    ASSERT_TRUE(tree.insert(5, 50));
    ASSERT_TRUE(tree.insert(3, 30));
    ASSERT_TRUE(tree.insert(8, 80));
    ASSERT_FALSE(tree.insert(5, 55));                  // 已存在：更新並回傳 false
    ASSERT_EQ(3, tree.size());
    ASSERT_EQ(55, *tree.find(5));
    ASSERT_TRUE(tree.find(4) == nullptr);
    ASSERT_TRUE(tree.contains(8));
    ASSERT_EQ(2, tree.height());
    int key = 0;
    int value = 0;
    ASSERT_TRUE(tree.peekMin(key, value));
    ASSERT_EQ(3, key);
    ASSERT_EQ(3, tree.size());                          // peek 不刪除
    ASSERT_TRUE(tree.popMin(key, value));
    ASSERT_EQ(3, key);
    ASSERT_EQ(30, value);
    ASSERT_FALSE(tree.remove(3));                       // 已被 popMin 拿掉
    ASSERT_TRUE(tree.remove(8));
    ASSERT_TRUE(tree.remove(5));
    ASSERT_TRUE(tree.empty());
    ASSERT_FALSE(tree.popMin(key, value));
    ASSERT_FALSE(tree.peekMin(key, value));
    ASSERT_TRUE(tree.isValid());
}

// 四種旋轉：LL、RR、LR、RL，各插入 3 個節點，根都應該是中間值、樹高 2
static void test_avl_four_rotations() {
    int orders[4][3] = {{30, 20, 10}, {10, 20, 30}, {30, 10, 20}, {10, 30, 20}};   // LL、RR、LR、RL
    for (int i = 0; i < 4; i++) {
        AVLTree<int, int> tree;
        for (int j = 0; j < 3; j++) tree.insert(orders[i][j], orders[i][j]);
        ASSERT_EQ(2, tree.height());
        ASSERT_TRUE(tree.isValid());
        DynArray<int> keys;
        tree.inorder([&keys](const int& k, const int&) { keys.pushBack(k); });
        ASSERT_EQ(10, keys.get(0));
        ASSERT_EQ(20, keys.get(1));
        ASSERT_EQ(30, keys.get(2));
    }
}

// 依序插入（BST 的最壞情況）：樹高必須是 O(log n)
static void test_avl_sequential_insert_stays_balanced() {
    for (int direction = 0; direction < 2; direction++) {
        AVLTree<int, int> tree;
        const int n = 20000;
        for (int i = 0; i < n; i++) {
            tree.insert(direction == 0 ? i : n - i, i);
            if (i % 997 == 0) ASSERT_TRUE(tree.isValid());
        }
        ASSERT_EQ(n, tree.size());
        ASSERT_TRUE(tree.isValid());
        ASSERT_TRUE(tree.height() <= avlHeightBound(n));
        ASSERT_TRUE(tree.height() >= 15);               // 2^14 < 20000 < 2^15，至少 15 層
        DynArray<int> keys;
        tree.inorder([&keys](const int& k, const int&) { keys.pushBack(k); });
        for (int i = 1; i < keys.size(); i++) ASSERT_TRUE(keys.get(i - 1) < keys.get(i));
    }
    // 對照：同樣的輸入，舊 BST 退化成鏈
    BST<int, int> bst;
    for (int i = 0; i < 2000; i++) bst.insert(i, i);
    ASSERT_EQ(2000, bst.height());
    AVLTree<int, int> avl;
    for (int i = 0; i < 2000; i++) avl.insert(i, i);
    ASSERT_TRUE(avl.height() <= 15);
}

// 與 std::map 隨機比對：插入、更新、刪除、find、popMin、peekMin，每一步平衡因子都合法
static void test_avl_random_matches_map() {
    for (unsigned long long seed = 1; seed <= 5; seed++) {
        SimpleRandom rng(seed * 7741);
        AVLTree<int, int> tree;
        std::map<int, int> model;
        for (int step = 0; step < 6000; step++) {
            int action = rng.next(100);
            int key = rng.next(800);
            if (action < 45) {
                bool inserted = tree.insert(key, step);
                ASSERT_EQ(model.find(key) == model.end(), inserted);
                model[key] = step;
            } else if (action < 80) {
                bool removed = tree.remove(key);
                ASSERT_EQ(model.erase(key) == 1, removed);
            } else if (action < 90) {
                int k = 0;
                int v = 0;
                bool ok = tree.popMin(k, v);
                ASSERT_EQ(!model.empty(), ok);
                if (ok) {
                    ASSERT_EQ(model.begin()->first, k);
                    ASSERT_EQ(model.begin()->second, v);
                    model.erase(model.begin());
                }
            } else if (action < 95) {
                int k = 0;
                int v = 0;
                bool ok = tree.peekMin(k, v);
                ASSERT_EQ(!model.empty(), ok);
                if (ok) ASSERT_EQ(model.begin()->first, k);
            } else {
                int* found = tree.find(key);
                ASSERT_EQ(model.find(key) != model.end(), found != nullptr);
                if (found != nullptr) ASSERT_EQ(model[key], *found);
            }
            ASSERT_EQ(static_cast<int>(model.size()), tree.size());
            if (step % 50 == 0) ASSERT_TRUE(tree.isValid());
        }
        ASSERT_TRUE(tree.isValid());
        ASSERT_TRUE(tree.height() <= avlHeightBound(tree.size()));
        // 中序走訪 == std::map 的順序
        std::map<int, int>::const_iterator it = model.begin();
        tree.inorder([&](const int& k, const int& v) {
            ASSERT_TRUE(it != model.end());
            if (it != model.end()) {
                ASSERT_EQ(it->first, k);
                ASSERT_EQ(it->second, v);
                ++it;
            }
        });
        ASSERT_TRUE(it == model.end());
    }
}

// 與舊 BST 比對：範圍查詢、提早停止的走訪結果相同
static void test_avl_matches_bst_queries() {
    SimpleRandom rng(2024);
    AVLTree<int, int> avl;
    BST<int, int> bst;
    for (int i = 0; i < 1500; i++) {
        int key = rng.next(3000);
        avl.insert(key, i);
        bst.insert(key, i);
        if (i % 4 == 3) {
            int removeKey = rng.next(3000);
            ASSERT_EQ(bst.remove(removeKey), avl.remove(removeKey));
        }
    }
    ASSERT_EQ(bst.size(), avl.size());
    ASSERT_TRUE(avl.isValid());
    for (int round = 0; round < 200; round++) {
        int low = rng.next(3000);
        int high = low + rng.next(500);
        DynArray<int> a;
        DynArray<int> b;
        avl.rangeQuery(low, high, [&a](const int& k, const int&) { a.pushBack(k); });
        bst.rangeQuery(low, high, [&b](const int& k, const int&) { b.pushBack(k); });
        ASSERT_EQ(b.size(), a.size());
        for (int i = 0; i < a.size() && i < b.size(); i++) ASSERT_EQ(b.get(i), a.get(i));
    }
    for (int limit = 0; limit < 40; limit++) {
        DynArray<int> a;
        DynArray<int> b;
        avl.inorderWhile([&](const int& k, const int&) { a.pushBack(k); return a.size() < limit; });
        bst.inorderWhile([&](const int& k, const int&) { b.pushBack(k); return b.size() < limit; });
        ASSERT_EQ(b.size(), a.size());
        for (int i = 0; i < a.size() && i < b.size(); i++) ASSERT_EQ(b.get(i), a.get(i));
    }
}

// 結標時間樹：連續刊登「結標時間依序遞增」的商品，樹高仍是 O(log n)
static void test_avl_auction_sequential_listing_height() {
    AuctionSystem sys;
    sys.registerUser("seller");
    const int n = 4000;
    for (int i = 1; i <= n; i++) {
        ASSERT_TRUE(sys.listItem("seller", "item", "d", 10, 1, i).ok);     // 結標時間 1,2,3,...（依序遞增）
    }
    ASSERT_EQ(n, sys.endTimeTreeSize());
    ASSERT_TRUE(sys.endTimeTreeHeight() <= avlHeightBound(n));
    ASSERT_TRUE(sys.endTimeTreeHeight() < 20);                              // 未平衡 BST 會是 4000
    // 結標順序仍然正確
    sys.advanceTime(10);
    ASSERT_EQ(n - 10, sys.endTimeTreeSize());
    DynArray<int> upcoming = sys.upcomingItems(3);
    ASSERT_EQ(11, upcoming.get(0));
    ASSERT_EQ(12, upcoming.get(1));
    ASSERT_EQ(13, upcoming.get(2));
}

// layout()（本機後端 /api/ds 與網頁檢視面板用）：依中序列出節點，rank = 中序名次，parentRank 指向父節點，根的 parentRank = -1
static void test_avl_layout() {
    AVLTree<int, int> tree;
    ASSERT_EQ(0, tree.layout().size());
    SimpleRandom rng(77);
    std::map<int, int> model;
    for (int i = 0; i < 300; i++) {
        int k = rng.next(1000);
        tree.insert(k, k * 2);
        model[k] = k * 2;
    }
    DynArray<AVLTree<int, int>::LayoutEntry> rows = tree.layout();
    ASSERT_EQ((int)model.size(), rows.size());
    int index = 0;
    int roots = 0;
    int maxDepth = 0;
    for (std::map<int, int>::const_iterator it = model.begin(); it != model.end(); ++it, ++index) {
        const AVLTree<int, int>::LayoutEntry& e = rows.get(index);
        ASSERT_EQ(it->first, e.key);                     // 中序 = key 由小到大
        ASSERT_EQ(it->second, e.value);
        ASSERT_EQ(index, e.rank);
        if (e.parentRank == -1) {
            roots++;
            ASSERT_EQ(1, e.depth);
        } else {
            const AVLTree<int, int>::LayoutEntry& parent = rows.get(e.parentRank);
            ASSERT_EQ(parent.depth + 1, e.depth);       // 子節點比父節點深一層
        }
        if (e.depth > maxDepth) maxDepth = e.depth;
    }
    ASSERT_EQ(1, roots);
    ASSERT_EQ(tree.height(), maxDepth);                  // 最深的層數 = 樹高
}

void run_avltree_tests() {
    RUN_TEST(test_avl_layout);
    RUN_TEST(test_avl_basic_operations);
    RUN_TEST(test_avl_four_rotations);
    RUN_TEST(test_avl_sequential_insert_stays_balanced);
    RUN_TEST(test_avl_random_matches_map);
    RUN_TEST(test_avl_matches_bst_queries);
    RUN_TEST(test_avl_auction_sequential_listing_height);
}
