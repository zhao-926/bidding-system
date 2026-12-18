// AVLTree.h — 自刻 AVL 樹（自平衡二元搜尋樹）
//
// 為什麼要有它？（問題 1）
//   BST.h 的二元搜尋樹沒有自平衡：key 依序插入（1,2,3,...）時會退化成一條鏈，樹高 = n，
//   insert / find / remove / popMin 全部變成 O(n)。而「連續刊登相同時長的商品」正好會讓結標時間
//   依刊登順序遞增（實測：依序插入 100,000 筆，BST 約 11 秒，樹高 100,000；AVL 不到 0.1 秒，樹高 17）。
//
// AVL 的做法：每個節點記錄自己的「高度」，每次 insert / remove 後沿著走過的路徑往回檢查
//   平衡因子 = 左子樹高度 - 右子樹高度。只要超出 {-1, 0, 1}，就用旋轉（rotation）調整：
//     LL（左左）：右旋          RR（右右）：左旋
//     LR（左右）：先左旋再右旋    RL（右左）：先右旋再左旋
//   保證樹高 <= 約 1.44 · log₂(n)，所以 insert / find / remove / popMin 都是 O(log n)，
//   rangeQuery 是 O(log n + k)。
//
// 介面與 BST.h 完全相同（insert、find、contains、remove、peekMin、popMin、inorder、
// inorderWhile、rangeQuery、height、size、clear…），AuctionSystem 可以直接把 BST 換成 AVLTree。
// 另外多了 isValid()：檢查 BST 順序、儲存的高度與平衡因子是否都正確（測試用）。
//
// 因為樹高保證是 O(log n)，新增／刪除用遞迴也不會 stack overflow（n = 10 億時深度也不到 45）；
// 走訪（inorder 等）仍用迴圈 + 自己的堆疊（DynArray），與 BST.h 相同。
//
// 對 key 型別 K 的要求：只需要支援 operator<（相等 = 兩邊都不小於對方）。

#ifndef AVLTREE_H
#define AVLTREE_H

#include "DynArray.h"

template <typename K, typename V>
class AVLTree {
private:
    struct Node {
        K key;
        V value;
        Node* left;
        Node* right;
        int height;                 // 以此節點為根的子樹高度（葉節點 = 1）
        mutable int rank;           // 只給 layout() 暫存「中序名次」用
        Node(const K& k, const V& v) : key(k), value(v), left(nullptr), right(nullptr), height(1), rank(0) {}
    };

public:
    // layout() 回傳的一列：一個節點的位置資訊（給「資料結構檢視」畫樹用）
    struct LayoutEntry {
        K key;
        V value;
        int depth;          // 深度（根 = 1）
        int rank;           // 中序名次（0 起算，可當 x 座標）
        int parentRank;     // 父節點的 rank（根 = -1）
    };

    // O(1)
    AVLTree() : root_(nullptr), size_(0) {}

    // 不允許複製（避免兩棵樹共用節點）
    AVLTree(const AVLTree&) = delete;
    AVLTree& operator=(const AVLTree&) = delete;

    // O(n)
    ~AVLTree() { clear(); }

    // 插入 (key, value)。key 已存在則更新 value 並回傳 false；新增回傳 true。
    // 插入後沿路徑往上更新高度、必要時旋轉
    // O(log n)
    bool insert(const K& key, const V& value) {
        bool inserted = false;
        root_ = insertNode(root_, key, value, inserted);
        if (inserted) {
            size_++;
        }
        return inserted;
    }

    // 找 key，回傳 value 的指標；找不到回傳 nullptr
    // O(log n)
    V* find(const K& key) {
        Node* current = root_;
        while (current != nullptr) {
            if (key < current->key) {
                current = current->left;
            } else if (current->key < key) {
                current = current->right;
            } else {
                return &current->value;
            }
        }
        return nullptr;
    }

    // O(log n)
    bool contains(const K& key) { return find(key) != nullptr; }

    // 刪除 key；不存在回傳 false。與 BST 相同分三種情況（葉節點／一個子節點／兩個子節點用後繼者頂替），
    // 刪除後沿路徑往上更新高度、必要時旋轉
    // O(log n)
    bool remove(const K& key) {
        bool removed = false;
        root_ = removeNode(root_, key, removed);
        if (removed) {
            size_--;
        }
        return removed;
    }

    // 看最小的 key（不刪除）；空樹回傳 false
    // O(log n)
    bool peekMin(K& keyOut, V& valueOut) const {
        if (root_ == nullptr) {
            return false;
        }
        Node* current = root_;
        while (current->left != nullptr) {
            current = current->left;
        }
        keyOut = current->key;
        valueOut = current->value;
        return true;
    }

    // 取出並刪除最小的 key（結標時反覆呼叫）；空樹回傳 false
    // O(log n)：一路往左走到底取出，再沿路徑往上重新平衡
    bool popMin(K& keyOut, V& valueOut) {
        if (root_ == nullptr) {
            return false;
        }
        Node* current = root_;
        while (current->left != nullptr) {
            current = current->left;
        }
        keyOut = current->key;
        valueOut = current->value;
        root_ = removeMinNode(root_);
        size_--;
        return true;
    }

    // 中序走訪（由小到大），對每個節點呼叫 callback(key, value)
    // O(n)
    template <typename Func>
    void inorder(Func callback) const {
        DynArray<Node*> stack;                         // 自己的堆疊，取代遞迴
        Node* current = root_;
        while (current != nullptr || !stack.empty()) {
            while (current != nullptr) {               // 一路往左，沿途把節點存起來
                stack.pushBack(current);
                current = current->left;
            }
            current = stack.back();                    // 拿回最近一個還沒處理的節點
            stack.popBack();
            callback(current->key, current->value);    // 處理自己
            current = current->right;                  // 再換右子樹
        }
    }

    // 可提早停止的中序走訪（由小到大）：每個節點呼叫 callback(key, value)，
    // callback 回傳 true 代表「繼續」、回傳 false 代表「到此為止」，走訪立刻結束。
    // O(log n + k)，k 為實際走訪的節點數
    template <typename Func>
    void inorderWhile(Func callback) const {
        DynArray<Node*> stack;
        Node* current = root_;
        while (current != nullptr || !stack.empty()) {
            while (current != nullptr) {
                stack.pushBack(current);
                current = current->left;
            }
            current = stack.back();
            stack.popBack();
            if (!callback(current->key, current->value)) {
                return;                                // 呼叫端說夠了，提早結束
            }
            current = current->right;
        }
    }

    // 範圍查詢：由小到大列出所有 low <= key <= high 的節點
    // 剪枝：key < low 的節點連同它的左子樹整個跳過；遇到 key > high 就整個結束。
    // O(log n + k)，k 為結果筆數
    template <typename Func>
    void rangeQuery(const K& low, const K& high, Func callback) const {
        DynArray<Node*> stack;
        Node* current = root_;
        while (current != nullptr || !stack.empty()) {
            while (current != nullptr) {
                if (current->key < low) {
                    current = current->right;          // 太小：自己和左子樹都不用看
                } else {
                    stack.pushBack(current);
                    current = current->left;
                }
            }
            if (stack.empty()) {
                break;
            }
            current = stack.back();
            stack.popBack();
            if (high < current->key) {
                break;                                 // 超過上界：後面只會更大，結束
            }
            callback(current->key, current->value);
            current = current->right;
        }
    }

    // 樹高（空樹 0、只有根 1）。每個節點都存了高度，所以直接讀根節點即可（BST 版要 O(n)）
    // O(1)
    int height() const { return heightOf(root_); }

    // 給「資料結構檢視」畫樹用（只讀）：依中序列出每個節點的 { key, value, depth, rank, parentRank }，
    // 與 JS 版 layout() 相同；本機後端的 /api/ds 用它輸出樹形
    // O(n)
    DynArray<LayoutEntry> layout() const {
        DynArray<Node*> order;                         // 依中序的節點
        DynArray<int> depths;                          // 對應的深度
        DynArray<Node*> parents;                       // 對應的父節點
        DynArray<Node*> stack;
        DynArray<int> stackDepth;
        DynArray<Node*> stackParent;
        Node* current = root_;
        int currentDepth = 1;
        Node* currentParent = nullptr;
        while (current != nullptr || !stack.empty()) {
            while (current != nullptr) {
                stack.pushBack(current);
                stackDepth.pushBack(currentDepth);
                stackParent.pushBack(currentParent);
                currentParent = current;
                current = current->left;
                currentDepth++;
            }
            Node* node = stack.back();
            int depth = stackDepth.back();
            Node* parent = stackParent.back();
            stack.popBack();
            stackDepth.popBack();
            stackParent.popBack();
            node->rank = order.size();                 // 中序名次
            order.pushBack(node);
            depths.pushBack(depth);
            parents.pushBack(parent);
            current = node->right;
            currentDepth = depth + 1;
            currentParent = node;
        }
        DynArray<LayoutEntry> result;
        for (int i = 0; i < order.size(); i++) {
            LayoutEntry entry;
            entry.key = order.get(i)->key;
            entry.value = order.get(i)->value;
            entry.depth = depths.get(i);
            entry.rank = i;
            entry.parentRank = (parents.get(i) == nullptr) ? -1 : parents.get(i)->rank;
            result.pushBack(entry);
        }
        return result;
    }

    // 刪除所有節點
    // O(n)
    void clear() {
        DynArray<Node*> pending;                       // 還沒刪除的節點
        if (root_ != nullptr) {
            pending.pushBack(root_);
        }
        while (!pending.empty()) {
            Node* node = pending.back();
            pending.popBack();
            if (node->left != nullptr) {
                pending.pushBack(node->left);
            }
            if (node->right != nullptr) {
                pending.pushBack(node->right);
            }
            delete node;
        }
        root_ = nullptr;
        size_ = 0;
    }

    // O(1)
    int size() const { return size_; }

    // O(1)
    bool empty() const { return size_ == 0; }

    // 檢查整棵樹是否合法（測試用）：
    //   (a) 中序走訪嚴格遞增（BST 順序）  (b) 每個節點儲存的高度 = 1 + max(左高, 右高)
    //   (c) 每個節點的平衡因子都在 {-1, 0, 1}  (d) 節點總數 = size()
    // O(n)
    bool isValid() const {
        int count = 0;
        int treeHeight = 0;
        if (!checkNode(root_, count, treeHeight)) {
            return false;
        }
        if (count != size_) {
            return false;
        }
        // BST 順序：中序走訪的 key 必須嚴格遞增
        bool ordered = true;
        bool first = true;
        K previous = K();
        inorder([&](const K& key, const V&) {
            if (!first && !(previous < key)) {
                ordered = false;
            }
            previous = key;
            first = false;
        });
        return ordered;
    }

private:
    Node* root_;
    int size_;

    // O(1)
    static int heightOf(const Node* node) { return node == nullptr ? 0 : node->height; }

    // O(1)
    static void updateHeight(Node* node) {
        int leftHeight = heightOf(node->left);
        int rightHeight = heightOf(node->right);
        node->height = 1 + (leftHeight > rightHeight ? leftHeight : rightHeight);
    }

    // 平衡因子 = 左子樹高度 - 右子樹高度（> 0 偏左重、< 0 偏右重）
    // O(1)
    static int balanceFactor(const Node* node) { return heightOf(node->left) - heightOf(node->right); }

    // 右旋（處理 LL）：左子節點 x 升上來當根，原本的根 y 變成 x 的右子節點，
    // x 原本的右子樹 B 改接到 y 的左邊（A < x < B < y < C 的順序不變）
    //   旋轉前：y 的左子 = x（x 的左子 = A、右子 = B），y 的右子 = C
    //   旋轉後：x 的左子 = A，x 的右子 = y（y 的左子 = B、右子 = C）
    // O(1)
    static Node* rotateRight(Node* y) {
        Node* x = y->left;
        y->left = x->right;
        x->right = y;
        updateHeight(y);                               // 先更新下面的 y，再更新上面的 x
        updateHeight(x);
        return x;
    }

    // 左旋（處理 RR）：右子節點 y 升上來當根，原本的根 x 變成 y 的左子節點
    // O(1)
    static Node* rotateLeft(Node* x) {
        Node* y = x->right;
        x->right = y->left;
        y->left = x;
        updateHeight(x);
        updateHeight(y);
        return y;
    }

    // 更新 node 的高度，必要時旋轉，回傳這棵子樹新的根
    //   平衡因子 > 1（左邊太重）：左子節點偏右（< 0）就是 LR，先對左子節點左旋；再右旋
    //   平衡因子 < -1（右邊太重）：右子節點偏左（> 0）就是 RL，先對右子節點右旋；再左旋
    // O(1)
    static Node* rebalance(Node* node) {
        updateHeight(node);
        int balance = balanceFactor(node);
        if (balance > 1) {
            if (balanceFactor(node->left) < 0) {
                node->left = rotateLeft(node->left);   // LR
            }
            return rotateRight(node);                  // LL
        }
        if (balance < -1) {
            if (balanceFactor(node->right) > 0) {
                node->right = rotateRight(node->right);   // RL
            }
            return rotateLeft(node);                   // RR
        }
        return node;
    }

    // 在 node 這棵子樹插入，回傳子樹新的根；inserted 表示是否真的新增（false = key 已存在只更新 value）
    // O(log n)
    static Node* insertNode(Node* node, const K& key, const V& value, bool& inserted) {
        if (node == nullptr) {
            inserted = true;
            return new Node(key, value);
        }
        if (key < node->key) {
            node->left = insertNode(node->left, key, value, inserted);
        } else if (node->key < key) {
            node->right = insertNode(node->right, key, value, inserted);
        } else {
            node->value = value;                       // key 相同：更新（形狀沒變，不用平衡）
            return node;
        }
        return rebalance(node);
    }

    // 刪除 node 子樹中最小的節點（它沒有左子節點，用右子節點頂替），回傳子樹新的根
    // O(log n)
    static Node* removeMinNode(Node* node) {
        if (node->left == nullptr) {
            Node* rightChild = node->right;
            delete node;
            return rightChild;
        }
        node->left = removeMinNode(node->left);
        return rebalance(node);
    }

    // 在 node 這棵子樹刪除 key，回傳子樹新的根；removed 表示是否真的刪除了
    // O(log n)
    static Node* removeNode(Node* node, const K& key, bool& removed) {
        if (node == nullptr) {
            return nullptr;                            // 找不到
        }
        if (key < node->key) {
            node->left = removeNode(node->left, key, removed);
        } else if (node->key < key) {
            node->right = removeNode(node->right, key, removed);
        } else {
            removed = true;
            if (node->left == nullptr || node->right == nullptr) {
                // 情況 1、2：最多一個子節點，用它頂替
                Node* child = (node->left != nullptr) ? node->left : node->right;
                delete node;
                return child;
            }
            // 情況 3：兩個子節點。後繼者 = 右子樹最小的節點；把它的內容搬上來，再從右子樹刪掉它
            Node* successor = node->right;
            while (successor->left != nullptr) {
                successor = successor->left;
            }
            node->key = successor->key;
            node->value = successor->value;
            node->right = removeMinNode(node->right);
        }
        return rebalance(node);
    }

    // isValid 的遞迴檢查：驗證儲存的高度與平衡因子，並累計節點數；heightOut 回傳實際高度
    // O(n)
    bool checkNode(const Node* node, int& count, int& heightOut) const {
        if (node == nullptr) {
            heightOut = 0;
            return true;
        }
        int leftHeight = 0;
        int rightHeight = 0;
        if (!checkNode(node->left, count, leftHeight) || !checkNode(node->right, count, rightHeight)) {
            return false;
        }
        count++;
        heightOut = 1 + (leftHeight > rightHeight ? leftHeight : rightHeight);
        int balance = leftHeight - rightHeight;
        return node->height == heightOut && balance >= -1 && balance <= 1;
    }
};

#endif  // AVLTREE_H
