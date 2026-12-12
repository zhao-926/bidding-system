// AVLTree.js — 自刻 AVL 樹（自平衡二元搜尋樹；對應 core/AVLTree.h）
//
// 為什麼要有它？（問題 1）
//   BST.js 的二元搜尋樹沒有自平衡：key 依序插入（1,2,3,...）時會退化成一條鏈，樹高 = n，
//   insert / find / remove / popMin 全部變成 O(n)。而「連續刊登相同時長的商品」正好會讓結標時間
//   依刊登順序遞增。
//
// AVL 的做法：每個節點記錄自己的「高度」，每次 insert / remove 後沿著走過的路徑往回檢查
//   平衡因子 = 左子樹高度 - 右子樹高度。只要超出 {-1, 0, 1}，就用旋轉（rotation）調整：
//     LL（左左）：右旋          RR（右右）：左旋
//     LR（左右）：先左旋再右旋    RL（右左）：先右旋再左旋
//   保證樹高 <= 約 1.44 · log₂(n)，所以 insert / find / remove / popMin 都是 O(log n)，
//   rangeQuery 是 O(log n + k)。
//
// 介面與 BST.js 完全相同（insert、find、contains、remove、peekMin、popMin、inorder、
// inorderWhile、rangeQuery、height、layout、size、clear…），AuctionSystem 直接把 BST 換成 AVLTree。
// 另外多了 isValid()：檢查 BST 順序、儲存的高度與平衡因子是否都正確（測試用）。
//
// 與 C++ 版的差異：
//   - C++ 用 operator< 比較 key；這裡在建構時傳入 less(a, b) 函式
//   - C++ 用「輸出參數」回傳 key / value；這裡回傳 { key, value } 物件（空樹回傳 null）
//   - 多了 layout()：給「資料結構檢視」面板畫樹狀圖用
// 因為樹高保證是 O(log n)，新增／刪除用遞迴不會 stack overflow；走訪仍用迴圈 + 自己的堆疊（DynArray）。

import { DynArray } from './DynArray.js';

class Node {
    constructor(key, value) {
        this.key = key;
        this.value = value;
        this.left = null;
        this.right = null;
        this.height = 1;           // 以此節點為根的子樹高度（葉節點 = 1）
    }
}

// O(1)
function heightOf(node) { return node === null ? 0 : node.height; }

// O(1)
function updateHeight(node) {
    const leftHeight = heightOf(node.left);
    const rightHeight = heightOf(node.right);
    node.height = 1 + (leftHeight > rightHeight ? leftHeight : rightHeight);
}

// 平衡因子 = 左子樹高度 - 右子樹高度（> 0 偏左重、< 0 偏右重）
// O(1)
function balanceFactor(node) { return heightOf(node.left) - heightOf(node.right); }

// 右旋（處理 LL）：左子節點 x 升上來當根，原本的根 y 變成 x 的右子節點
// O(1)
function rotateRight(y) {
    const x = y.left;
    y.left = x.right;
    x.right = y;
    updateHeight(y);                                   // 先更新下面的 y，再更新上面的 x
    updateHeight(x);
    return x;
}

// 左旋（處理 RR）：右子節點 y 升上來當根，原本的根 x 變成 y 的左子節點
// O(1)
function rotateLeft(x) {
    const y = x.right;
    x.right = y.left;
    y.left = x;
    updateHeight(x);
    updateHeight(y);
    return y;
}

// 更新 node 的高度，必要時旋轉，回傳這棵子樹新的根
//   平衡因子 > 1（左邊太重）：左子節點偏右（< 0）就是 LR，先對左子節點左旋；再右旋
//   平衡因子 < -1（右邊太重）：右子節點偏左（> 0）就是 RL，先對右子節點右旋；再左旋
// O(1)
function rebalance(node) {
    updateHeight(node);
    const balance = balanceFactor(node);
    if (balance > 1) {
        if (balanceFactor(node.left) < 0) {
            node.left = rotateLeft(node.left);         // LR
        }
        return rotateRight(node);                      // LL
    }
    if (balance < -1) {
        if (balanceFactor(node.right) > 0) {
            node.right = rotateRight(node.right);      // RL
        }
        return rotateLeft(node);                       // RR
    }
    return node;
}

// 刪除 node 子樹中最小的節點（它沒有左子節點，用右子節點頂替），回傳子樹新的根
// O(log n)
function removeMinNode(node) {
    if (node.left === null) {
        return node.right;
    }
    node.left = removeMinNode(node.left);
    return rebalance(node);
}

export class AVLTree {
    // less(a, b)：a 的 key 是否小於 b 的 key
    // O(1)
    constructor(less) {
        this._less = less;
        this._root = null;
        this._size = 0;
    }

    // 插入 (key, value)。key 已存在則更新 value 並回傳 false；新增回傳 true。
    // 插入後沿路徑往上更新高度、必要時旋轉
    // O(log n)
    insert(key, value) {
        this._inserted = false;
        this._root = this._insertNode(this._root, key, value);
        if (this._inserted) {
            this._size++;
        }
        return this._inserted;
    }

    // 找 key，回傳 value；找不到回傳 null
    // O(log n)
    find(key) {
        let current = this._root;
        while (current !== null) {
            if (this._less(key, current.key)) {
                current = current.left;
            } else if (this._less(current.key, key)) {
                current = current.right;
            } else {
                return current.value;
            }
        }
        return null;
    }

    // O(log n)
    contains(key) { return this.find(key) !== null; }

    // 刪除 key；不存在回傳 false。與 BST 相同分三種情況（葉節點／一個子節點／兩個子節點用後繼者頂替），
    // 刪除後沿路徑往上更新高度、必要時旋轉
    // O(log n)
    remove(key) {
        this._removed = false;
        this._root = this._removeNode(this._root, key);
        if (this._removed) {
            this._size--;
        }
        return this._removed;
    }

    // 看最小的 key（不刪除）；空樹回傳 null，否則回傳 { key, value }
    // O(log n)
    peekMin() {
        if (this._root === null) {
            return null;
        }
        let current = this._root;
        while (current.left !== null) {
            current = current.left;
        }
        return { key: current.key, value: current.value };
    }

    // 取出並刪除最小的 key（結標時反覆呼叫）；空樹回傳 null，否則回傳 { key, value }
    // O(log n)：一路往左走到底取出，再沿路徑往上重新平衡
    popMin() {
        if (this._root === null) {
            return null;
        }
        let current = this._root;
        while (current.left !== null) {
            current = current.left;
        }
        const result = { key: current.key, value: current.value };
        this._root = removeMinNode(this._root);
        this._size--;
        return result;
    }

    // 中序走訪（由小到大），對每個節點呼叫 callback(key, value)
    // O(n)
    inorder(callback) {
        const stack = new DynArray();                      // 自己的堆疊，取代遞迴
        let current = this._root;
        while (current !== null || !stack.empty()) {
            while (current !== null) {                     // 一路往左，沿途把節點存起來
                stack.pushBack(current);
                current = current.left;
            }
            current = stack.back();                        // 拿回最近一個還沒處理的節點
            stack.popBack();
            callback(current.key, current.value);          // 處理自己
            current = current.right;                       // 再換右子樹
        }
    }

    // 可提早停止的中序走訪（由小到大）：每個節點呼叫 callback(key, value)，
    // callback 回傳 true 代表「繼續」、回傳 false 代表「到此為止」，走訪立刻結束。
    // O(log n + k)，k 為實際走訪的節點數
    inorderWhile(callback) {
        const stack = new DynArray();
        let current = this._root;
        while (current !== null || !stack.empty()) {
            while (current !== null) {
                stack.pushBack(current);
                current = current.left;
            }
            current = stack.back();
            stack.popBack();
            if (!callback(current.key, current.value)) {
                return;                                    // 呼叫端說夠了，提早結束
            }
            current = current.right;
        }
    }

    // 範圍查詢：由小到大列出所有 low <= key <= high 的節點
    // 剪枝：key < low 的節點連同它的左子樹整個跳過；遇到 key > high 就整個結束
    // O(log n + k)，k 為結果筆數
    rangeQuery(low, high, callback) {
        const stack = new DynArray();
        let current = this._root;
        while (current !== null || !stack.empty()) {
            while (current !== null) {
                if (this._less(current.key, low)) {
                    current = current.right;               // 太小：自己和左子樹都不用看
                } else {
                    stack.pushBack(current);
                    current = current.left;
                }
            }
            if (stack.empty()) {
                break;
            }
            current = stack.back();
            stack.popBack();
            if (this._less(high, current.key)) {
                break;                                     // 超過上界：後面只會更大，結束
            }
            callback(current.key, current.value);
            current = current.right;
        }
    }

    // 樹高（空樹 0、只有根 1）。每個節點都存了高度，所以直接讀根節點即可（BST 版要 O(n)）
    // O(1)
    height() { return heightOf(this._root); }

    // 給「資料結構檢視」畫樹用：中序走訪，回傳 DynArray，每個元素是
    //   { key, value, depth, rank, parentRank }
    //   depth：深度（根 = 1）；rank：中序名次（0 起算，可當 x 座標）；parentRank：父節點的 rank（根 = -1）
    // O(n)
    layout() {
        const entries = new DynArray();      // 依中序順序的 { node, depth, parent }
        const stack = new DynArray();        // 堆疊裡放 { node, depth, parent }
        let current = this._root;
        let currentDepth = 1;
        let currentParent = null;
        while (current !== null || !stack.empty()) {
            while (current !== null) {
                stack.pushBack({ node: current, depth: currentDepth, parent: currentParent });
                currentParent = current;
                current = current.left;
                currentDepth++;
            }
            const entry = stack.back();
            stack.popBack();
            entry.node._rank = entries.size();             // 中序名次
            entries.pushBack(entry);
            current = entry.node.right;
            currentDepth = entry.depth + 1;
            currentParent = entry.node;
        }
        const result = new DynArray();
        for (let i = 0; i < entries.size(); i++) {
            const e = entries.get(i);
            result.pushBack({
                key: e.node.key,
                value: e.node.value,
                depth: e.depth,
                rank: i,
                parentRank: (e.parent === null) ? -1 : e.parent._rank,
            });
        }
        return result;
    }

    // 刪除所有節點
    // O(1)（JS 有垃圾回收）
    clear() {
        this._root = null;
        this._size = 0;
    }

    // O(1)
    size() { return this._size; }

    // O(1)
    empty() { return this._size === 0; }

    // 檢查整棵樹是否合法（測試用）：
    //   (a) 中序走訪嚴格遞增（BST 順序）  (b) 每個節點儲存的高度 = 1 + max(左高, 右高)
    //   (c) 每個節點的平衡因子都在 {-1, 0, 1}  (d) 節點總數 = size()
    // O(n)
    isValid() {
        const counter = { count: 0 };
        if (this._checkNode(this._root, counter) < 0) {
            return false;
        }
        if (counter.count !== this._size) {
            return false;
        }
        let ordered = true;
        let first = true;
        let previous = null;
        this.inorder((key) => {
            if (!first && !this._less(previous, key)) {
                ordered = false;
            }
            previous = key;
            first = false;
        });
        return ordered;
    }

    // 在 node 這棵子樹插入，回傳子樹新的根；結果記在 this._inserted（false = key 已存在只更新 value）
    // O(log n)
    _insertNode(node, key, value) {
        if (node === null) {
            this._inserted = true;
            return new Node(key, value);
        }
        if (this._less(key, node.key)) {
            node.left = this._insertNode(node.left, key, value);
        } else if (this._less(node.key, key)) {
            node.right = this._insertNode(node.right, key, value);
        } else {
            node.value = value;                            // key 相同：更新（形狀沒變，不用平衡）
            return node;
        }
        return rebalance(node);
    }

    // 在 node 這棵子樹刪除 key，回傳子樹新的根；結果記在 this._removed
    // O(log n)
    _removeNode(node, key) {
        if (node === null) {
            return null;                                   // 找不到
        }
        if (this._less(key, node.key)) {
            node.left = this._removeNode(node.left, key);
        } else if (this._less(node.key, key)) {
            node.right = this._removeNode(node.right, key);
        } else {
            this._removed = true;
            if (node.left === null || node.right === null) {
                // 情況 1、2：最多一個子節點，用它頂替
                return (node.left !== null) ? node.left : node.right;
            }
            // 情況 3：兩個子節點。後繼者 = 右子樹最小的節點；把它的內容搬上來，再從右子樹刪掉它
            let successor = node.right;
            while (successor.left !== null) {
                successor = successor.left;
            }
            node.key = successor.key;
            node.value = successor.value;
            node.right = removeMinNode(node.right);
        }
        return rebalance(node);
    }

    // isValid 的遞迴檢查：驗證儲存的高度與平衡因子，並累計節點數；合法回傳實際高度，不合法回傳 -1
    // O(n)
    _checkNode(node, counter) {
        if (node === null) {
            return 0;
        }
        const leftHeight = this._checkNode(node.left, counter);
        const rightHeight = this._checkNode(node.right, counter);
        if (leftHeight < 0 || rightHeight < 0) {
            return -1;
        }
        counter.count++;
        const actual = 1 + (leftHeight > rightHeight ? leftHeight : rightHeight);
        const balance = leftHeight - rightHeight;
        if (node.height !== actual || balance < -1 || balance > 1) {
            return -1;
        }
        return actual;
    }
}
