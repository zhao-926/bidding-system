// MaxHeap.js — 自刻最大堆積 / Priority Queue（對應 core/MaxHeap.h）
//
// 用「陣列」存放完全二元樹：第 i 個節點的父節點 = (i-1)/2，左子 = 2i+1，右子 = 2i+2。
// 堆積性質：每個父節點的優先權都 >= 它的子節點，所以堆頂（index 0）永遠是最高價。
//
// 撤標需要「刪除任意一筆出價」，所以另外記錄「id -> 目前在陣列的位置」，
// 不用掃描整個陣列就能找到要刪的元素，刪除總共 O(log n)。
//
// 【問題 5 改善】位置表原本是 HashTable：每次 sift 交換都要雜湊、走鏈兩次。
// 但 bidId 是從 1 開始的連續整數流水號，不需要雜湊——直接用陣列 positions[id] = 位置（不在堆積中 = -1），
// 每次更新變成一次陣列存取。
//
// 位置表有兩種來源（方案 A，與 C++ 版相同）：
//   1. 預設：堆積自己擁有一張位置表（單獨使用堆積時，例如測試）。
//   2. useSharedPositions(table)：多個堆積共用「同一張」外部位置表（DynArray）。AuctionSystem 每件商品各有一個堆積，
//      但 bidId 是全系統共用的流水號，每筆出價只屬於一個堆積，所以全系統只需一張陣列；
//      如果每個堆積各開一張，每張都要開到最大 bidId，會浪費大量記憶體。
//      共用時 push 會拒絕「位置表裡已登記」的 id（無論在哪個堆積）。
//
// id 必須是非負整數（位置表用它當陣列索引），負數的 id 會被 push 拒絕。
//
// 對元素 T 的要求（Bid 會實作）：
//   getId()                    唯一編號（例如 bidId）
//   hasHigherPriority(other)   自己的優先權是否「嚴格高於」other

import { DynArray } from './DynArray.js';

export class MaxHeap {
    // O(1)
    constructor() {
        this._data = new DynArray();               // 堆積本體
        this._positions = new DynArray();          // 位置表：positions[id] = 在 _data 的位置，不在堆積中 = -1
    }

    // 改成共用外部位置表（DynArray；必須在堆積還是空的時候呼叫）
    // O(1)
    useSharedPositions(table) {
        if (!this._data.empty()) {
            return;                                // 已有資料就不能換表，否則位置會對不上
        }
        this._positions = table;
    }

    // 加入一個元素；若相同 id 已登記（或 id 為負數）則不加入並回傳 false
    // O(log n)（放到陣列尾端，再往上調整 sift-up；登記位置是一次陣列存取）
    push(item) {
        const id = item.getId();
        if (id < 0 || this._positionOf(id) >= 0) {
            return false;
        }
        this._data.pushBack(item);
        const index = this._data.size() - 1;
        this._setPosition(id, index);
        this._siftUp(index);
        return true;
    }

    // 取得優先權最高的元素（不移除）；堆積為空回傳 null
    // O(1)
    top() {
        if (this._data.empty()) {
            return null;
        }
        return this._data.get(0);
    }

    // 移除堆頂；空堆積回傳 false
    // O(log n)（最後一個元素補到堆頂，再往下調整 sift-down）
    pop() {
        if (this._data.empty()) {
            return false;
        }
        this._removeAtIndex(0);
        return true;
    }

    // 依 id 刪除任意元素（撤標用）；找不到回傳 false
    // O(log n)（用位置表以 O(1) 直接找到位置，再 O(log n) 調整）
    removeById(id) {
        if (!this.contains(id)) {
            return false;
        }
        this._removeAtIndex(this._positionOf(id));
        return true;
    }

    // 是否含有此 id（位置表指到的格子必須真的放著這個 id；共用位置表時 id 可能屬於別的堆積）
    // O(1)
    contains(id) {
        const index = this._positionOf(id);
        return index >= 0 && index < this._data.size() && this._data.get(index).getId() === id;
    }

    // 取得陣列第 index 格的元素（給「資料結構檢視」畫樹狀圖用）
    // O(1)
    at(index) { return this._data.get(index); }

    // O(1)
    size() { return this._data.size(); }

    // O(1)
    empty() { return this._data.empty(); }

    // 清空（自己登記的 id 在位置表裡歸 -1）
    // O(n)
    clear() {
        for (let i = 0; i < this._data.size(); i++) {
            this._setPosition(this._data.get(i).getId(), -1);
        }
        this._data.clear();
    }

    // 檢查堆積性質與「id -> 位置」索引是否都正確（測試用）
    // O(n)
    isValid() {
        for (let i = 0; i < this._data.size(); i++) {
            if (this._positionOf(this._data.get(i).getId()) !== i) {
                return false;                       // 索引與實際位置不符
            }
            if (i > 0) {
                const parent = Math.floor((i - 1) / 2);
                if (this._data.get(i).hasHigherPriority(this._data.get(parent))) {
                    return false;                   // 子節點比父節點大，違反堆積性質
                }
            }
        }
        return true;
    }

    // id 目前登記的位置；沒有登記（id 超出表的範圍、或是 -1）回傳 -1
    // O(1)
    _positionOf(id) {
        if (id < 0 || id >= this._positions.size()) {
            return -1;
        }
        return this._positions.get(id);
    }

    // 登記 id 的位置；表不夠大就補 -1 擴充到 id 這一格（攤銷 O(1)）。index = -1 代表移出堆積
    // O(1) amortized
    _setPosition(id, index) {
        if (id >= this._positions.size()) {
            if (index < 0) {
                return;                             // 本來就沒登記，不必為了寫 -1 而擴充
            }
            while (this._positions.size() <= id) {
                this._positions.pushBack(-1);
            }
        }
        this._positions.set(id, index);
    }

    // 交換兩個位置的元素，並同步更新位置表（兩次陣列存取）
    // O(1)
    _swapNodes(i, j) {
        const temp = this._data.get(i);
        this._data.set(i, this._data.get(j));
        this._data.set(j, temp);
        this._positions.set(this._data.get(i).getId(), i);
        this._positions.set(this._data.get(j).getId(), j);
    }

    // 往上調整：只要比父節點「優先權高」就跟父節點交換；回傳最後停下的位置
    // O(log n)
    _siftUp(index) {
        while (index > 0) {
            const parent = Math.floor((index - 1) / 2);
            if (this._data.get(index).hasHigherPriority(this._data.get(parent))) {
                this._swapNodes(index, parent);
                index = parent;
            } else {
                break;
            }
        }
        return index;
    }

    // 往下調整：和「優先權較高的那個子節點」比，子節點更高就交換
    // O(log n)
    _siftDown(index) {
        const count = this._data.size();
        while (true) {
            const left = 2 * index + 1;
            const right = 2 * index + 2;
            let best = index;                       // index、left、right 三者中最高的
            if (left < count && this._data.get(left).hasHigherPriority(this._data.get(best))) {
                best = left;
            }
            if (right < count && this._data.get(right).hasHigherPriority(this._data.get(best))) {
                best = right;
            }
            if (best === index) {
                break;                              // 已經比兩個子節點都高，結束
            }
            this._swapNodes(index, best);
            index = best;
        }
    }

    // 刪除第 index 格的元素：
    //   1. 跟最後一個元素交換  2. 移除最後一格  3. 被換上來的元素可能太大或太小，上下各調整一次
    // O(log n)
    _removeAtIndex(index) {
        const removedId = this._data.get(index).getId();
        const lastIndex = this._data.size() - 1;
        if (index !== lastIndex) {
            this._swapNodes(index, lastIndex);
        }
        this._data.popBack();
        this._setPosition(removedId, -1);

        if (index < this._data.size()) {            // 刪的不是最後一格，才需要調整
            const newIndex = this._siftUp(index);
            if (newIndex === index) {               // 沒有往上動，就可能需要往下
                this._siftDown(index);
            }
        }
    }
}
