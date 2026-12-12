# 資料結構選用與時間複雜度分析

符號：**n** = 資料筆數（商品數、有效出價數…），**m** = 出價歷史筆數，**k** = 結果筆數，**h** = BST 樹高，**L** = 字串長度。
C++（`core/`）與 JavaScript（`web/js/core/`）兩個版本的複雜度相同，且每個公開函式上方都有同樣的複雜度註解。

## 1. 各資料結構操作的複雜度

| 結構 | 操作 | 複雜度 | 實作重點 |
|---|---|---|---|
| **HashTable<K,V>** | insert / find / remove | 平均 O(1)，最差 O(n) | separate chaining；字串用 djb2、整數用乘法雜湊；負載因子 > 0.75 就 rehash（容量翻倍，單次 O(n)，攤銷 O(1)） |
| | clear / forEach | O(n + bucket 數) | |
| **MaxHeap<T>** | push | O(log n) | 底層用 DynArray；sift-up |
| | top | O(1) | 堆頂 = 最高出價 |
| | pop | O(log n) | 最後一個補到堆頂，sift-down |
| | removeById | O(log n) | 用陣列 `DynArray<int>`（以 bidId 直接定址，-1 = 不在堆中）記 bidId→位置，查位置 O(1) 且無雜湊／走鏈成本（問題 5）；與最後一個交換後 sift-up 或 sift-down，並同步更新索引。AuctionSystem 讓所有商品的 Heap 共用同一張位置表（bidId 全域唯一） |
| **LinkedList<T>** | pushFront | O(1) | 單向串列，新出價插在頭 |
| | forEach / find | O(n) | 由新到舊走訪 |
| | size | O(1) | 插入時維護計數 |
| **BST<K,V>**（問題 1 之後只作為對照組保留） | insert / find / remove | 平均 O(log n)，最差 O(n) | 沒有自平衡，依序插入會退化成鏈；全部以迴圈實作，退化成鏈也不會 stack overflow |
| **AVLTree<K,V>**（結標時間樹實際使用） | insert / find / remove / popMin / peekMin | **最差 O(log n)** | key = (結標時間, 商品ID) 避免重複；每個節點存高度，沿路徑回溯檢查平衡因子，做 LL／RR／LR／RL 旋轉；樹高 ≤ 約 1.44·log₂ n |
| | height | O(1) | 讀根節點的高度（BST 版要 O(n)） |
| | inorder | O(n) | 迴圈 + 自己的堆疊（DynArray） |
| | inorderWhile | O(log n + k)（BST 為 O(h + k)） | 可提早停止的中序走訪（callback 回傳 false 就結束），「即將結標前 8 件」不必走完整棵樹 |
| | rangeQuery | O(log n + k) | 剪枝：太小的連同左子樹跳過、超過上界就結束 |
| | popMin / peekMin | O(h)；AVL 為 O(log n) | 一路往左走到底 |
| **DynArray<T>** | pushBack | 攤銷 O(1) | 容量翻倍 |
| | get / set | O(1) | 含邊界檢查 |
| | removeAt / contains | O(n) | 後面的元素往前補位／線性搜尋 |
| **mergeSort** | sort | O(n log n)，穩定 | 接受比較函式；額外空間 O(n) |

## 2. 系統功能對應的複雜度

| 功能 | 使用的資料結構 | 複雜度 |
|---|---|---|
| F1 註冊使用者 | HashTable.insert | O(1) 平均 |
| F2 刊登商品 | HashTable.insert + AVLTree.insert | O(log n) 平均 |
| F3 依 ID 查商品 | HashTable.find | O(1) 平均 |
| F4 關鍵字搜尋 | 標題倒排索引（HashTable：字元 unigram／bigram → 商品位置 DynArray）取交集，再對候選做子字串比對 | O(t·log n + c·m)，c = 最短 posting list 長度（問題 3 改善前為 O(n·m)；空關鍵字＝全部列出仍 O(n)） |
| F2 刊登商品（索引部分） | titleIndex_.addPosting（每個字元一筆 unigram、相鄰兩字元一筆 bigram） | O(L) 平均，L = 標題長度 |
| F5 出價 | MaxHeap.push + LinkedList.pushFront + HashTable（biddingSet、有效出價索引）；結標前不到 W 分鐘出價時另加 AVLTree.remove + insert（自動延長結標，問題 6） | O(log n) |
| F6 查最高出價 | MaxHeap.top | O(1) |
| F7 查出價歷史 | LinkedList 走訪 | O(m) |
| F8 撤回出價 | 先 O(1) 檢查「結標前 N 分鐘內不可撤標」（問題 6）；HashTable（有效出價索引，取自己最新的）+ MaxHeap.removeById | O(log n)（問題 4 改善前為 O(m + log n)） |
| F9 即將結標列表 | AVLTree.inorderWhile（取到 maxCount 件就提早停止） | O(log n + k)（問題 2 改善前為 O(n)） |
| F10 時段範圍查詢 | AVLTree.rangeQuery | O(log n + k) |
| F11 結標 | AVLTree.popMin（每件）+ MaxHeap.top | O(k log n)（k 件到期，問題 1 改善前最差 O(k·n)） |
| F12 商品排序 | mergeSort | O(n log n) |
| F12 搜尋＋排序（sortedSearch） | searchItems + mergeSort（只排序符合的 k 件） | O(搜尋 + k log k)（問題 2 改善前為 O(n log n)） |
| F13 我的頁面 | HashTable.find + DynArray 走訪 | O(1) 平均 + O(k) |
| F15 存檔 | 走訪全部 + 出價依 bidId 做 mergeSort | O(n log n) |

## 3. 為什麼選這個資料結構？

**最高出價 → Max-Heap，而不是「每次查詢都排序」**
競標的操作模式是「很多次出價、很多次查最高價」。Heap 的 push 是 O(log n)、看最高價是 O(1)；如果每次查最高價都排序一次要 O(n log n)，保持陣列有序則每次插入要 O(n)。再加上撤標需要刪除任意一筆出價，所以我們在 Heap 外另用 HashTable 記錄「出價 → 陣列位置」，讓刪除仍維持 O(log n)（否則要先 O(n) 掃描才找得到）。

**出價歷史 → Linked List**
歷史永遠是「新的加在最前面、由新到舊瀏覽」，pushFront 只要 O(1)，也不用像陣列那樣預留容量或搬資料。代價是不能用索引隨機存取，但這個需求用不到。

**ID／使用者名稱查詢 → Hash Table**
所有操作都要「先用 ID 或名字找到物件」，Hash Table 平均 O(1)，比有序結構的 O(log n) 更快。我們不需要它保持順序（順序由 BST 與 DynArray 各自負責）。

**依結標時間 → 平衡 BST（AVL）**
「即將結標」、「時段範圍查詢」、「結標時取出最早到期的」三件事都是「依時間排序」的操作。AVL 樹（自平衡的 BST）可以同時做到：插入 O(log n)、取最小 O(log n)、範圍查詢 O(log n + k)、中序走訪就是排好的清單，而且最差情況也不會退化。Hash Table 做不到有序操作；排序後的陣列則插入要 O(n)。

**商品列表排序 → Merge Sort**
O(n log n) 且**穩定**：價格相同的商品會維持原本的刊登順序，且先依次要欄位、再依主要欄位排序時不會被打亂（測試中有專門驗證）。代價是需要 O(n) 額外空間。

## 4. 取捨與改進方向

**關鍵字搜尋（F4）：原本是 O(n·m) 的線性掃描，問題 3 已改成倒排索引。**
當初的取捨：商品數量不大，掃描最簡單、也沒有「刊登時還要維護索引」的額外成本。現在改為**倒排索引**（inverted index）：刊登商品時，把小寫標題切成「字元」（C++ 以 UTF-8 字元切分、JS 以 code point 切分，兩版斷詞一致），每個字元建一筆 unigram、相鄰兩字元建一筆 bigram，存在 `HashTable<token, DynArray<商品位置>>`（位置遞增，天生依刊登順序）。搜尋時把關鍵字切成同樣的 token，從最短的 posting list 開始、對其他清單二分搜尋取交集，得到候選，最後**再用原本的子字串比對驗證**，所以結果與舊版逐筆相同（索引只負責縮小範圍；若關鍵字是標題的子字串，它的每組相鄰字元必然也在標題中相鄰出現，所以不會漏）。商品不會被刪除，索引只增不減；索引不存檔，讀檔時重建。代價是每件商品多 O(L) 的索引時間與額外記憶體。實測（n = 100,000）：稀有關鍵字（10 筆符合）5 次查詢由 ≈ 65 ms 降到 ≈ 0.02 ms；符合 10% 商品時仍有 ≈ 11 倍。

**BST 最差情況退化成 O(n)（問題 1：已改善，改用 AVL 樹）。**
原本結標時間樹是沒有自平衡的 BST：只要連續刊登相同時長的商品（結標時間依序遞增），樹就退化成鏈，insert／popMin 全部 O(n)；效能對照中，依序插入 100,000 筆時 BST 比 `std::map`（紅黑樹）慢約 2,000 倍（樹高 = n）。現在改用自刻的 **AVL 樹**（`core/AVLTree.h`、`web/js/core/AVLTree.js`）：每個節點存高度，insert／remove 後沿路徑回溯、平衡因子超出 {-1, 0, 1} 就旋轉，保證樹高 ≤ 約 1.44·log₂ n，所有操作 O(log n)（依序插入 100,000 筆：樹高 100,000 → 17、約 11 秒 → 約 7 毫秒）。取捨：隨機順序插入時 AVL 要多做旋轉，比未平衡 BST 慢約 1.5 倍，但換來任何插入順序都有保證。舊的 `BST.h` 保留作為 bench 對照與測試的比對對象。

**Hash Table 的最差情況與 rehash。**
所有 key 碰撞在同一個 bucket 時會退化成 O(n)；我們用負載因子 0.75 的 rehash 讓鏈保持很短（實測最長鏈通常只有 2–3）。單次 rehash 是 O(n)，但容量每次翻倍，所以攤銷後每次插入仍是 O(1)。

**「只要一部分結果卻處理全部」（問題 2：已改善）。**
`upcomingItems(8)` 原本用 `inorder` 走完整棵樹（O(n)）、網頁的「搜尋＋排序」原本先對全部 n 件商品 Merge Sort 再濾掉不符合的（O(n log n)）。現在 BST 與 AVL 樹都有 `inorderWhile`（回呼回傳 false 就停），`upcomingItems` 取到 maxCount 件即結束，O(log n + k)；新增 `sortedSearch(keyword, field, ascending, openOnly)`：先搜尋、再只對符合的 k 件做**穩定**的 Merge Sort，結果與舊做法逐筆相同（測試隨機比對）。實測（`make bench`）：n = 100,000 取前 8 件由 ≈ 201 ms（200 次查詢）降到 ≈ 0.02 ms；n = 100,000、k = 10 的搜尋＋排序由 ≈ 39 ms 降到 ≈ 4 ms。

**Heap 位置表用雜湊表的常數成本（問題 5：已改善）。**
`MaxHeap::removeById` 需要「bidId → 在陣列中的位置」，原本用 `HashTable<int,int>`，每次 sift 交換都要更新兩筆（雜湊＋走鏈）。bidId 是從 1 開始的連續流水號，所以改成**以 bidId 直接定址的陣列**（`DynArray<int>`，-1 表示不在堆中）：查位置與更新位置都是真正的 O(1)、沒有雜湊與鏈。因為 bidId 全系統唯一，`AuctionSystem` 只建一張全域的 `bidPositions_`，所有商品的 Heap 透過 `useSharedPositions` 共用（若每件商品各一張，100,000 件商品就會浪費 100,000 張稀疏陣列）。取捨：位置表大小隨「最大 bidId」成長（約 4 bytes × 出價筆數），所以 bidId 上限設為 `MAX_BID_ID = 10,000,000`（超過時出價回報「已達上限」；讀檔遇到範圍外或重複的出價編號則回報錯誤，不會 crash）。實測（n = 100,000）：push 11.729 → 3.288 ms（3.6x）、pop 26.935 → 9.934 ms（2.7x）、removeById 8.267 → 2.705 ms（3.1x）；與 `std::priority_queue` 的差距由 4.7～5.3 倍縮到 1.3～2.0 倍。

**撤標漏洞與最後一刻搶標（問題 6：規則＋自動延長結標，已改善）。**
這題不是效能問題，而是拍賣規則的漏洞。(A) `cancelBid` 原本到結標前一刻都能撤標：先出低價、再用同夥出超高價嚇跑別人、最後一刻撤回高價，就能用低價得標（bid shielding）。現在剩餘時間 `endTime − now <= CANCEL_LOCK_MINUTES`（N = 10 模擬分鐘，含剛好 10 分鐘）就拒絕撤標並回報明確訊息，判斷只是 O(1) 的比較。(B) 結標時間固定（hard close）時，最後一刻出價的人別人來不及回應（sniping）。現在出價時若剩餘時間 `< SOFT_CLOSE_WINDOW`（W = 5 分鐘，剛好 5 分鐘不延長），就把結標時間改為 `now + W`（一定比原本晚，延長不會縮短結標時間）。結標時間是 AVL 樹的 key，**不能直接改**，否則樹的順序會壞掉：必須 `remove(舊 key)` → 更新 `item.endTime` → `insert(新 key)`，額外 O(log n)（AVL 保證最差也是 O(log n)，所以問題 1 是這題的前提）；因為每次延長都會重新計算 `now + W`，可以連續延長多次。兩個常數在 C++ 與 JS 兩版同名同值（`AuctionSystem::CANCEL_LOCK_MINUTES`／`SOFT_CLOSE_WINDOW`）。存檔格式不變（`endTime` 本來就有存），讀檔後以延長後的時間結標；範例資料沒有出價落在最後 5 分鐘、撤標也在結標前很久（商品 3 於第 45 分鐘撤標，第 180 分鐘結標），所以範例資料與 `data/sample.txt` 都沒有改變。取捨：延長結標讓「結標時間」不再是刊登時就能確定的值，所以商品的結標時間要以 `item.endTime`（現值）為準，不要快取。

**撤標的 O(m)（問題 4：已改善）。**
原本找「自己最新的有效出價」要由新到舊掃描歷史（O(m)）。現在每件商品多一個 `activeBidsOf`（HashTable：使用者名稱 → 該使用者有效出價的堆疊，存指向歷史節點 `Bid` 的指標），撤標取堆疊最後一個，O(1) 平均 + Heap 刪除 O(log n)；出價時另用 `User::biddingSet`（HashTable 集合）取代 `DynArray::contains` 的 O(k) 判斷。兩個索引都**不存檔**，讀檔時隨出價重播重建，所以存檔格式不變。實測（`make bench`）：單一商品 100,000 筆出價、1,000 人撤標由 ≈ 489 ms 降到 ≈ 0.4 ms。

## 5. 效能對照摘要（自刻 vs STL）

完整數據見 [`benchmark.md`](benchmark.md)（`make bench` 產生；g++ 14.2.0、`-O2`，n = 100,000，單位 ms，自刻 / STL < 1 代表自刻較快）。

| 項目 | 自刻 | STL | 自刻 / STL | 說明 |
|---|---:|---:|---:|---|
| HashTable vs unordered_map：insert | 6.197 | 7.127 | 0.87x | 同為平均 O(1)，差在常數因子 |
| HashTable vs unordered_map：find | 0.729 | 0.839 | 0.87x | |
| MaxHeap vs priority_queue：push（問題 5 之後） | 3.288 | 2.518 | 1.31x | 問題 5 改善前為 11.729 ms（4.66x）；位置表改成陣列後只剩一點常數成本，換來 O(log n) 的 removeById（STL 沒有） |
| MaxHeap vs priority_queue：pop（問題 5 之後） | 9.934 | 5.089 | 1.95x | 問題 5 改善前為 26.935 ms（5.29x） |
| BST vs map：insert（隨機） | 12.784 | 17.015 | 0.75x | 未平衡 BST 不用做旋轉，隨機資料下不輸紅黑樹 |
| BST vs map：find（隨機） | 8.311 | 9.686 | 0.86x | |
| BST vs map：insert（依序，最差情況） | 11417.396 | 5.020 | 2274.47x | 退化成鏈，O(n²)；問題 1 改用 AVL 樹後同樣情境只要約 7 ms（樹高 17） |
| mergeSort vs std::sort | 見 benchmark.md | | 約 1.7x | 同為 O(n log n)；自刻版需要額外空間，但是穩定排序 |

**解讀**：自刻的 Hash Table、BST（隨機資料）與 STL 在同一個量級，驗證複雜度分析正確；Heap 較慢是為了多出的「任意刪除」功能所付出的常數代價；而依序插入 BST 的數據直接展示了「為什麼最差情況很重要」。
