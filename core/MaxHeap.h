// MaxHeap.h — 自刻最大堆積 / Priority Queue（資料結構 #4）
//
// 概念：用「陣列」存放一棵完全二元樹，堆頂（index 0）永遠是優先權最高的元素。
//   第 i 個節點：父節點 = (i-1)/2，左子 = 2i+1，右子 = 2i+2
//   堆積性質：每個父節點的優先權都 >= 它的兩個子節點。
//
// 為什麼最高出價用 Heap？
//   每次出價只要 push（O(log n)），查最高價只要看堆頂（O(1)）；
//   如果改用「每次查詢都排序」要 O(n log n)。
//
// 撤標需要「刪除任意一筆出價」，所以另外記錄「id -> 目前在陣列的位置」，
// 這樣不用掃描整個陣列就能找到要刪的元素（O(1)），刪除總共是 O(log n)。
//
// 【問題 5 改善】位置表原本是 HashTable<int,int>：每次 sift 交換都要雜湊、走鏈兩次。
// 但 bidId 是從 1 開始的連續整數流水號，不需要雜湊——直接用陣列 positions[id] = 位置（不在堆積中 = -1），
// 每次更新變成一次陣列存取。實測 push 從約 STL 的 4.8 倍時間降到約 2 倍（見 docs/benchmark.md）。
//
// 位置表有兩種來源（方案 A）：
//   1. 預設：堆積自己擁有一張位置表（單獨使用堆積時，例如測試、bench）。
//   2. useSharedPositions(table)：多個堆積共用「同一張」外部位置表。AuctionSystem 每件商品各有一個堆積，
//      但 bidId 是全系統共用的流水號，每筆出價只屬於一個堆積、id 不會衝突，所以全系統只需一張
//      DynArray<int>（大小 = 最大 bidId + 1）；如果每個堆積各開一張，每張都要開到最大 bidId，會浪費大量記憶體。
//      共用時 push 會拒絕「位置表裡已登記」的 id（無論在哪個堆積），避免兩個堆積搶同一個 id。
//
// id 必須是非負整數（位置表用它當陣列索引），負數的 id 會被 push 拒絕。
//
// 對元素型別 T 的要求（Bid 會實作這兩個函式）：
//   int  getId() const;                              // 唯一編號（例如 bidId）
//   bool hasHigherPriority(const T& other) const;    // 自己的優先權是否「嚴格高於」other

#ifndef MAXHEAP_H
#define MAXHEAP_H

#include "DynArray.h"

template <typename T>
class MaxHeap {
public:
    // O(1)
    MaxHeap() : positions_(&ownPositions_) {}

    // 複製：data_ 與自己擁有的位置表照樣複製；若原本共用外部位置表，複製品也共用同一張
    // （共用時只有一份「正本」該被使用——例如 Item 放進 HashTable 時複製、原本的暫存物件立刻消失）
    // O(n)
    MaxHeap(const MaxHeap& other)
        : data_(other.data_), ownPositions_(other.ownPositions_),
          positions_(other.usesOwnPositions() ? &ownPositions_ : other.positions_) {}

    // O(n)
    MaxHeap& operator=(const MaxHeap& other) {
        if (this != &other) {
            clear();                                    // 先把自己登記在位置表裡的 id 歸 -1
            data_ = other.data_;
            ownPositions_ = other.ownPositions_;
            positions_ = other.usesOwnPositions() ? &ownPositions_ : other.positions_;
        }
        return *this;
    }

    // 改成共用外部位置表（必須在堆積還是空的時候呼叫；table 的生命週期必須比堆積長）
    // O(1)
    void useSharedPositions(DynArray<int>* table) {
        if (!data_.empty()) {
            return;                                     // 已有資料就不能換表，否則位置會對不上
        }
        positions_ = table;
    }

    // 加入一個元素；若相同 id 已登記（或 id 為負數）則不加入並回傳 false
    // O(log n)（放到陣列尾端，再往上調整 sift-up；登記位置是一次陣列存取）
    bool push(const T& item) {
        int id = item.getId();
        if (id < 0 || positionOf(id) >= 0) {
            return false;
        }
        data_.pushBack(item);
        int index = data_.size() - 1;
        setPosition(id, index);
        siftUp(index);
        return true;
    }

    // 取得優先權最高的元素（不移除）；堆積為空回傳 nullptr
    // O(1)
    const T* top() const {
        if (data_.empty()) {
            return nullptr;
        }
        return &data_.get(0);
    }

    // 移除堆頂；空堆積回傳 false
    // O(log n)（最後一個元素補到堆頂，再往下調整 sift-down）
    bool pop() {
        if (data_.empty()) {
            return false;
        }
        removeAtIndex(0);
        return true;
    }

    // 依 id 刪除任意元素（撤標用）；找不到回傳 false
    // O(log n)（用位置表以 O(1) 直接找到位置，再 O(log n) 調整）
    bool removeById(int id) {
        if (!contains(id)) {
            return false;
        }
        removeAtIndex(positionOf(id));
        return true;
    }

    // 是否含有此 id（位置表指到的格子必須真的放著這個 id；共用位置表時 id 可能屬於別的堆積）
    // O(1)
    bool contains(int id) const {
        int index = positionOf(id);
        return index >= 0 && index < data_.size() && data_.get(index).getId() == id;
    }

    // 取得陣列第 index 格的元素（給「資料結構檢視」畫樹狀圖用；index 必須合法）
    // O(1)
    const T& at(int index) const { return data_.get(index); }

    // O(1)
    int size() const { return data_.size(); }

    // O(1)
    bool empty() const { return data_.empty(); }

    // 清空（自己登記的 id 在位置表裡歸 -1）
    // O(n)
    void clear() {
        for (int i = 0; i < data_.size(); i++) {
            setPosition(data_.get(i).getId(), -1);
        }
        data_.clear();
    }

    // 檢查堆積性質與「id -> 位置」索引是否都正確（測試用）
    // O(n)
    bool isValid() const {
        for (int i = 0; i < data_.size(); i++) {
            if (positionOf(data_.get(i).getId()) != i) {
                return false;                         // 索引與實際位置不符
            }
            if (i > 0) {
                int parent = (i - 1) / 2;
                if (data_.get(i).hasHigherPriority(data_.get(parent))) {
                    return false;                     // 子節點比父節點大，違反堆積性質
                }
            }
        }
        return true;
    }

private:
    DynArray<T> data_;               // 堆積本體（完全二元樹存成陣列）
    DynArray<int> ownPositions_;     // 自己擁有的位置表：positions[id] = 在 data_ 的位置，不在堆積中 = -1
    DynArray<int>* positions_;       // 實際使用的位置表：預設指向 ownPositions_，也可以指向外部共用的表

    // O(1)
    bool usesOwnPositions() const { return positions_ == &ownPositions_; }

    // id 目前登記的位置；沒有登記（id 超出表的範圍、或是 -1）回傳 -1
    // O(1)
    int positionOf(int id) const {
        if (id < 0 || id >= positions_->size()) {
            return -1;
        }
        return positions_->get(id);
    }

    // 登記 id 的位置；表不夠大就補 -1 擴充到 id 這一格（攤銷 O(1)）。index = -1 代表移出堆積
    // O(1) amortized
    void setPosition(int id, int index) {
        if (id >= positions_->size()) {
            if (index < 0) {
                return;                               // 本來就沒登記，不必為了寫 -1 而擴充
            }
            while (positions_->size() <= id) {
                positions_->pushBack(-1);
            }
        }
        positions_->set(id, index);
    }

    // 交換兩個位置的元素，並同步更新位置表（兩次陣列存取）
    // O(1)
    void swapNodes(int i, int j) {
        T temp = data_.get(i);
        data_.set(i, data_.get(j));
        data_.set(j, temp);
        positions_->set(data_.get(i).getId(), i);
        positions_->set(data_.get(j).getId(), j);
    }

    // 往上調整：只要比父節點「優先權高」就跟父節點交換；回傳最後停下的位置
    // O(log n)（樹高）
    int siftUp(int index) {
        while (index > 0) {
            int parent = (index - 1) / 2;
            if (data_.get(index).hasHigherPriority(data_.get(parent))) {
                swapNodes(index, parent);
                index = parent;
            } else {
                break;
            }
        }
        return index;
    }

    // 往下調整：和「優先權較高的那個子節點」比，子節點更高就交換
    // O(log n)（樹高）
    void siftDown(int index) {
        int count = data_.size();
        while (true) {
            int left = 2 * index + 1;
            int right = 2 * index + 2;
            int best = index;                 // 目前 index、left、right 三者中最高的
            if (left < count && data_.get(left).hasHigherPriority(data_.get(best))) {
                best = left;
            }
            if (right < count && data_.get(right).hasHigherPriority(data_.get(best))) {
                best = right;
            }
            if (best == index) {
                break;                        // 已經比兩個子節點都高，結束
            }
            swapNodes(index, best);
            index = best;
        }
    }

    // 刪除第 index 格的元素：
    //   1. 跟最後一個元素交換  2. 移除最後一格  3. 被換上來的元素可能太大或太小，上下各調整一次
    // O(log n)
    void removeAtIndex(int index) {
        int removedId = data_.get(index).getId();
        int lastIndex = data_.size() - 1;
        if (index != lastIndex) {
            swapNodes(index, lastIndex);
        }
        data_.popBack();
        setPosition(removedId, -1);

        if (index < data_.size()) {           // 刪的不是最後一格，才需要調整
            int newIndex = siftUp(index);
            if (newIndex == index) {          // 沒有往上動，就可能需要往下
                siftDown(index);
            }
        }
    }
};

#endif  // MAXHEAP_H
