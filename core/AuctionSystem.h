// AuctionSystem.h — 競標系統的業務邏輯（整合所有自刻資料結構，不含任何 UI）
//
// 使用到的資料結構一覽：
//   HashTable<int, Item>          商品 ID -> 商品              （F2、F3、F5…）
//   HashTable<string, User>       使用者名稱 -> 使用者          （F1、F13）
//   Item::bidHeap  (MaxHeap)      每件商品的有效出價，堆頂=最高價 （F5、F6、F8、F11）
//   Item::bidHistory (LinkedList) 每件商品的出價歷史             （F7）
//   AVLTree<ItemKey, int>         進行中商品，依 (結標時間, ID) 排序（F9、F10、F11；AVL 自平衡，樹高 O(log n)）
//   DynArray                      商品清單、使用者清單、我的頁面   （F4、F13）
//   mergeSort                     商品列表排序                   （F12）
//
// 所有可能失敗的操作都回傳 Result，錯誤訊息為中文，呼叫端（CLI / 網頁）直接顯示即可，不會 crash。

#ifndef AUCTIONSYSTEM_H
#define AUCTIONSYSTEM_H

#include <string>

#include "AVLTree.h"
#include "DynArray.h"
#include "HashTable.h"
#include "MergeSort.h"
#include "Models.h"

// 操作結果：ok 表示成功；message 是給使用者看的中文訊息；id 是新建立物件的編號（沒有則為 0）
struct Result {
    bool ok;
    std::string message;
    int id;

    static Result success(const std::string& message, int id = 0) {
        Result r;
        r.ok = true;
        r.message = message;
        r.id = id;
        return r;
    }
    static Result fail(const std::string& message) {
        Result r;
        r.ok = false;
        r.message = message;
        r.id = 0;
        return r;
    }

private:
    Result() : ok(false), id(0) {}
};

// 商品列表可依哪個欄位排序（F12）
enum SortField {
    SORT_BY_PRICE,       // 目前價格（無人出價則為起標價）
    SORT_BY_BID_COUNT,   // 有效出價數
    SORT_BY_END_TIME     // 結標時間
};

class AuctionSystem {
public:
    // 【問題 6】拍賣規則常數（單位：模擬分鐘；JS 版同名同值）
    // 結標前 CANCEL_LOCK_MINUTES 分鐘內（剩餘時間 <= N）不可撤標：防止「先出高價嚇跑別人、最後一刻撤回」的 bid shielding
    static constexpr int CANCEL_LOCK_MINUTES = 10;
    // 出價時剩餘時間 < SOFT_CLOSE_WINDOW 分鐘，結標時間就延長為「出價時間 + SOFT_CLOSE_WINDOW」：防止最後一刻搶標（sniping）
    static constexpr int SOFT_CLOSE_WINDOW = 5;

    AuctionSystem();

    // 不允許複製（內含 AVLTree）
    AuctionSystem(const AuctionSystem&) = delete;
    AuctionSystem& operator=(const AuctionSystem&) = delete;

    // ---------------- F1 使用者 ----------------

    // 註冊新使用者；名稱不可空白、不可重複
    // O(1) average（HashTable 插入）
    Result registerUser(const std::string& username);

    // O(1) average
    bool userExists(const std::string& username) const;

    // 查使用者（含我賣的／我出價的／我得標的清單，即 F13「我的頁面」）；找不到回傳 nullptr
    // O(1) average
    const User* findUser(const std::string& username) const;

    // 依註冊順序的使用者名稱
    // O(1)
    const DynArray<std::string>& userNames() const { return userNames_; }

    // ---------------- F2、F3、F4 商品 ----------------

    // 刊登商品；durationMinutes 為從「現在」起算的拍賣時長（分鐘）。成功時 Result.id = 新商品 ID
    // O(log n + L) average（HashTable 插入 O(1) + AVL 插入 O(log n) + 標題倒排索引 O(L)）
    Result listItem(const std::string& seller, const std::string& title,
                    const std::string& description, long long startPrice,
                    long long minIncrement, long long durationMinutes);

    // F3：依 ID 查商品；找不到回傳 nullptr
    // O(1) average
    const Item* findItem(int itemId) const;

    // F4：關鍵字搜尋（標題包含關鍵字，英文不分大小寫；關鍵字空白則全部列出）
    // 回傳符合的商品 ID（依刊登順序）。
    // 【問題 3 改善】用「標題倒排索引」（字元 bigram / unigram -> 商品位置清單）取各清單交集縮小範圍，
    // 再對候選商品做原本的子字串比對（結果與舊的線性掃描完全相同）。
    // O(Σ|posting| 取最短清單為主 · log + c·m)：與符合的候選數 c 有關，而不是與全部商品數 n 成正比
    // （關鍵字空白 = 全部列出，仍是 O(n)；改善前一律 O(n·m)）
    DynArray<int> searchItems(const std::string& keyword, bool openOnly) const;

    // 把文字切成「字元」（UTF-8：一個字元佔 1～4 個 byte，不是切 byte），結果放進 chars。
    // 文字含不合法的 UTF-8 時回傳 false（呼叫端改用線性掃描，保證結果不變）。倒排索引的斷詞基礎，JS 版同名同行為
    // O(L)，L 為字串長度
    static bool splitChars(const std::string& text, DynArray<std::string>& chars);

    // 所有商品 ID（依刊登順序）
    // O(1)
    const DynArray<int>& allItemIds() const { return itemOrder_; }

    // 商品目前價格：有人出價 = 最高出價，否則 = 起標價
    // O(1)
    static long long currentPrice(const Item& item);

    // 下一筆出價的最低金額：有人出價 = 最高價 + 最小加價，否則 = 起標價
    // O(1)
    static long long minNextBid(const Item& item);

    // ---------------- F5、F6、F7、F8 出價 ----------------

    // F5：出價。規則：商品須為 OPEN 且未過結標時間；賣家不能出價；
    //     第一筆 >= 起標價；之後 >= 目前最高價 + 最小加價。成功時 Result.id = bidId
    //     【問題 6】自動延長結標：出價時剩餘時間 < SOFT_CLOSE_WINDOW，endTime 延長為 now + SOFT_CLOSE_WINDOW
    //     （AVL 樹先 remove 舊 key、再 insert 新 key；額外 O(log n)）
    // O(log n)（n = 該商品有效出價數；Heap 插入 O(log n)、歷史 pushFront O(1)、
    //          「是否出價過」與有效出價索引都是 Hash Table，O(1) average）
    Result placeBid(const std::string& bidder, int itemId, long long amount);

    // F8：撤回自己在該商品「最新一筆有效出價」；商品須仍為 OPEN
    // O(log n)（用 Item::activeBidsOf 以 O(1) average 取得該使用者最新有效出價；Heap 任意刪除 O(log n)）
    // 【問題 4 改善】原本是 O(m + log n)：要由新到舊翻整份歷史（m = 歷史筆數）
    Result cancelBid(const std::string& bidder, int itemId);

    // F6：目前最高出價（看堆頂）；沒有出價或找不到商品回傳 nullptr
    // O(1) average
    const Bid* highestBid(int itemId) const;

    // F7：出價歷史（由新到舊，含已撤標）；找不到商品回傳空陣列
    // O(m)
    DynArray<Bid> bidHistory(int itemId) const;

    // ---------------- F9、F10 結標時間樹（AVL）查詢 ----------------

    // F9：即將結標列表（進行中商品，依結標時間由近到遠），最多回傳 maxCount 件（<=0 代表全部）
    // O(log n + k)（AVL 中序走訪，取到 maxCount 件就提早停止；<=0 要全部時 O(n)）。問題 2 改善前為 O(n)
    DynArray<int> upcomingItems(int maxCount) const;

    // F10：結標時間落在 [t1, t2] 的進行中商品（依結標時間由近到遠）
    // O(log n + k)
    DynArray<int> itemsEndingBetween(long long t1, long long t2) const;

    // ---------------- F11、F14 模擬時鐘與結標 ----------------

    // 目前的模擬時間（分鐘）
    // O(1)
    long long now() const { return now_; }

    // F14：快轉 minutes 分鐘（必須 > 0），並自動結標所有 endTime <= now 的商品（F11）
    // O(k log n)（k = 本次結標的商品數；每件 popMin O(log n)）
    Result advanceTime(long long minutes);

    // F14：直接跳到「下一個結標時間」並結標；沒有進行中商品則回傳錯誤
    // O(k log n)
    Result advanceToNextEnd();

    // 最近一次 advanceTime / advanceToNextEnd 結標的商品 ID
    // O(1)
    const DynArray<int>& lastClosedItems() const { return lastClosed_; }

    // ---------------- F12 排序 ----------------

    // 商品列表排序（合併排序，穩定：欄位值相同者維持刊登順序）
    // O(n log n)
    DynArray<int> sortedItems(SortField field, bool ascending, bool openOnly) const;

    // 搜尋＋排序：先 searchItems 取出符合關鍵字的商品，再只對這 k 件穩定排序（問題 2 例子 B）
    // 結果與「sortedItems 排全部、再濾掉不符合關鍵字的」逐筆相同，但成本是搜尋 + O(k log k)，而不是 O(n log n)
    DynArray<int> sortedSearch(const std::string& keyword, SortField field, bool ascending,
                               bool openOnly) const;

    // ---------------- F15、F16 存檔、讀檔、範例資料 ----------------

    // 清空所有資料，回到初始狀態（時間 0、沒有使用者與商品）
    // O(n)
    void reset();

    // F16：重設並載入範例資料（5 位使用者、20 件商品、數十筆出價、1 筆撤標）
    // O(n log n)
    Result loadSampleData();

    // F15：序列化成文字（網頁存進 localStorage、CLI 存成檔案都用這個格式）
    // O(n log n)
    std::string saveToString() const;

    // F15：從文字還原；格式錯誤時回傳錯誤，且「不會」破壞目前的資料
    // O(n log n)
    Result loadFromString(const std::string& text);

    // O(n log n)
    Result saveToFile(const std::string& path) const;

    // O(n log n)
    Result loadFromFile(const std::string& path);

    // ---------------- 資料結構檢視（給 CLI / 網頁 Demo 面板用）----------------

    // O(1)
    int itemTableBucketCount() const { return items_.bucketCount(); }
    // O(1)
    double itemTableLoadFactor() const { return items_.loadFactor(); }
    // O(n + bucket 數)
    int itemTableMaxChain() const { return items_.maxChainLength(); }
    // O(1)（AVL 每個節點都存高度）；改善前（BST）為 O(n)
    int endTimeTreeHeight() const { return endTimeTree_.height(); }
    // O(1)
    int endTimeTreeSize() const { return endTimeTree_.size(); }

    // 內部結構的唯讀存取（與 JS 版 itemTable() / userTable() / endTimeTree() 對應）：
    // 給「資料結構檢視」與本機後端的 /api/ds 讀取 bucket、碰撞鏈與樹形；呼叫端只能讀，不能改
    // O(1)
    const HashTable<int, Item>& itemTable() const { return items_; }
    // O(1)
    const HashTable<std::string, User>& userTable() const { return users_; }
    // O(1)
    const AVLTree<ItemKey, int>& endTimeTree() const { return endTimeTree_; }
    // 標題倒排索引目前有幾種 token（問題 3 的索引；給 /api/ds 顯示統計用）
    // O(1)
    int titleIndexTokenCount() const { return titleIndex_.size(); }

private:
    long long now_;
    int nextItemId_;
    int nextBidId_;
    HashTable<int, Item> items_;                // 商品 ID -> 商品
    HashTable<std::string, User> users_;        // 使用者名稱 -> 使用者
    DynArray<int> itemOrder_;                   // 依刊登順序的商品 ID
    DynArray<std::string> userNames_;           // 依註冊順序的使用者名稱
    AVLTree<ItemKey, int> endTimeTree_;         // 進行中商品：(結標時間, ID) -> 商品 ID（AVL 自平衡，樹高 O(log n)）
    DynArray<int> lastClosed_;                  // 最近一次結標的商品 ID
    // 【問題 5】全系統共用的出價位置表：bidPositions_[bidId] = 該出價在「它所屬商品的 Heap 陣列」中的位置（-1 = 不在 Heap）。
    // 每件商品各有一個 MaxHeap（Item::bidHeap），但 bidId 是全系統共用的流水號、每筆出價只屬於一個 Heap，
    // 所以共用一張陣列即可（方案 A）。不存檔：讀檔時隨出價重播重建。
    DynArray<int> bidPositions_;
    // 【問題 3】標題倒排索引：token（小寫標題的單一字元 unigram、相鄰兩字元 bigram）-> 含有它的商品「在 itemOrder_ 的位置」
    // （遞增排列）。不存檔，listItem 時加入、reset 時清空、讀檔時隨商品重建；商品不會被刪除，所以只增不減
    HashTable<std::string, DynArray<int> > titleIndex_;

    void sortIds(DynArray<int>& ids, SortField field, bool ascending) const;   // 穩定排序 ids（sortedItems、sortedSearch 共用）
    void indexTitle(const std::string& title, int orderPosition);   // 把標題的 token 加進 titleIndex_
    void addPosting(const std::string& token, int orderPosition);
    DynArray<int> searchLinear(const std::string& lowerKeyword, bool openOnly) const;   // 舊的線性掃描（空關鍵字、不合法 UTF-8 用）
    static const int MAX_BID_ID = 10000000;     // 出價編號上限（位置表是陣列，編號不能無限大）
    void closeItem(int itemId);
    void closeExpiredItems();
    Result loadInto(const std::string& text);   // 實際解析；呼叫前自己必須是空的
};

#endif  // AUCTIONSYSTEM_H
