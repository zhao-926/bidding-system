// bench_problems.h — 「發現問題」6 題的改善前後對照（由 bench.cpp 引入，只用在 bench/）
//
// 做法：把「改善前的舊做法」原封不動保留成 legacy 版本放在這個檔案（bench/ 可以使用 STL，
// 但 legacy 版本盡量用核心的自刻結構，才是公平的比較），和目前 core/ 的新做法在同一次執行中量測。
// 這個檔案需要 bench.cpp 先定義 bestOfMs、repsFor、withCommas、fmt、newImproveTable、g_sink。

// ======================================================================
// 問題 4：出價與撤標的線性搜尋 → 雜湊索引
// ======================================================================

// 例子 A：一位使用者對 k 件不同商品依序出價，每次都要判斷「我是否出價過這件商品」
//   改善前：DynArray<int>::contains（O(k)） + pushBack
//   改善後：HashTable<int,bool>（O(1)） + pushBack
static void benchP4ExampleA() {
    BeforeAfterTable& table = newImproveTable(
        "問題 4 例子 A：一位使用者依序對 k 件不同商品出價（每次判斷是否出價過）",
        "DynArray.contains", "HashTable 集合",
        "改善前每次出價掃描自己的清單（累計 O(k²)），改善後每次 O(1) average（累計 O(k)）。");
    const int sizes[] = {1000, 10000, 50000};
    for (int s = 0; s < 3; s++) {
        int k = sizes[s];
        int reps = (k <= 10000) ? 5 : 2;
        double before = bestOfMs(reps, [&] {
            DynArray<int> biddingItems;
            for (int itemId = 1; itemId <= k; itemId++) {
                if (!biddingItems.contains(itemId)) biddingItems.pushBack(itemId);
            }
            g_sink += biddingItems.size();
        });
        double after = bestOfMs(reps, [&] {
            DynArray<int> biddingItems;
            HashTable<int, bool> biddingSet;
            for (int itemId = 1; itemId <= k; itemId++) {
                if (!biddingSet.contains(itemId)) {
                    biddingSet.insert(itemId, true);
                    biddingItems.pushBack(itemId);
                }
            }
            g_sink += biddingItems.size();
        });
        table.rows.push_back({"k = " + withCommas(k) + " 件商品", before, after, ""});
    }
}

// 例子 B：單一商品有 m 筆出價；最早出價的 Q 位使用者依序撤標
//   改善前：由新到舊走訪 LinkedList 歷史找「這位使用者最新的有效出價」（O(m)） + Heap removeById
//   改善後：HashTable<使用者, 有效出價堆疊> 直接取最後一個（O(1)） + Heap removeById
static Bid makeBenchBid(int bidId, const std::string& bidder, long long amount) {
    Bid b;
    b.bidId = bidId;
    b.itemId = 1;
    b.bidder = bidder;
    b.amount = amount;
    b.time = bidId;
    return b;
}

static void benchP4ExampleB() {
    BeforeAfterTable& table = newImproveTable(
        "問題 4 例子 B：單一商品 m 筆出價，最早出價的 1,000 位使用者依序撤標",
        "翻歷史（LinkedList.find）", "雜湊索引",
        "最壞情況：撤標者的出價都很舊，改善前每次要走過全部較新的出價（O(m)），改善後 O(1) average + Heap 刪除 O(log n)。");
    const int Q = 1000;
    const int sizes[] = {1000, 10000, 100000};
    for (int s = 0; s < 3; s++) {
        int m = sizes[s];
        int reps = (m <= 10000) ? 5 : 3;
        // 前 Q 筆：u0..u(Q-1) 各一筆（最舊）；之後 m - Q 筆：filler 持續加價
        std::vector<std::string> names;
        for (int i = 0; i < Q; i++) names.push_back("u" + std::to_string(i));

        double before = 1e18;
        double after = 1e18;
        for (int r = 0; r < reps; r++) {
            MaxHeap<Bid> heap;
            LinkedList<Bid> history;
            for (int i = 1; i <= m; i++) {
                Bid b = makeBenchBid(i, (i <= Q) ? names[i - 1] : std::string("filler"), 100 + i);
                heap.push(b);
                history.pushFront(b);
            }
            double t = bestOfMs(1, [&] {
                long long sum = 0;
                for (int i = 0; i < Q; i++) {
                    const std::string& who = names[i];
                    Bid* mine = history.find([&who](const Bid& b) { return b.active && b.bidder == who; });
                    heap.removeById(mine->bidId);
                    mine->active = false;
                    sum += mine->bidId;
                }
                g_sink += sum;
            });
            if (t < before) before = t;

            MaxHeap<Bid> heap2;
            LinkedList<Bid> history2;
            HashTable<std::string, DynArray<Bid*> > activeBidsOf;
            for (int i = 1; i <= m; i++) {
                Bid b = makeBenchBid(i, (i <= Q) ? names[i - 1] : std::string("filler"), 100 + i);
                heap2.push(b);
                history2.pushFront(b);
                DynArray<Bid*>* stack = activeBidsOf.find(b.bidder);
                if (stack == nullptr) {
                    activeBidsOf.insert(b.bidder, DynArray<Bid*>());
                    stack = activeBidsOf.find(b.bidder);
                }
                stack->pushBack(history2.front());
            }
            t = bestOfMs(1, [&] {
                long long sum = 0;
                for (int i = 0; i < Q; i++) {
                    DynArray<Bid*>* stack = activeBidsOf.find(names[i]);
                    Bid* mine = stack->back();
                    stack->popBack();
                    heap2.removeById(mine->bidId);
                    mine->active = false;
                    sum += mine->bidId;
                }
                g_sink += sum;
            });
            if (t < after) after = t;
        }
        table.rows.push_back({"m = " + withCommas(m) + " 筆出價", before, after, ""});
    }
}

// ======================================================================
// 問題 2：只要前幾件卻處理全部
// ======================================================================

// 例子 A：「即將結標」只要前 8 件
//   改善前：inorder 走訪整棵樹，回呼只是不再加入結果（O(n)）
//   改善後：inorderWhile 取到 8 件就停（O(h + k)）
static void benchP2ExampleA() {
    BeforeAfterTable& table = newImproveTable(
        "問題 2 例子 A：結標時間樹（AVL）中取「即將結標」前 8 件（每個數字 = 連續查詢 200 次的總時間）",
        "inorder 走訪全部", "inorderWhile 提早停止",
        "網頁每次重繪都會呼叫一次 `upcomingItems(8)`。改善前 O(n)，改善後 O(log n + 8)。");
    const int sizes[] = {1000, 10000, 100000};
    const int queries = 200;
    for (int s = 0; s < 3; s++) {
        int n = sizes[s];
        std::vector<int> keys = makeRandomKeys(n, 5);
        AVLTree<ItemKey, int> tree;                 // AuctionSystem 實際使用的結構
        for (int i = 0; i < n; i++) tree.insert(ItemKey(keys[i], i), i);
        int reps = repsFor(n);
        double before = bestOfMs(reps, [&] {
            long long sum = 0;
            for (int q = 0; q < queries; q++) {
                DynArray<int> result;
                tree.inorder([&result](const ItemKey&, const int& itemId) {
                    if (result.size() < 8) result.pushBack(itemId);
                });
                sum += result.size();
            }
            g_sink += sum;
        });
        double after = bestOfMs(reps, [&] {
            long long sum = 0;
            for (int q = 0; q < queries; q++) {
                DynArray<int> result;
                tree.inorderWhile([&result](const ItemKey&, const int& itemId) {
                    result.pushBack(itemId);
                    return result.size() < 8;
                });
                sum += result.size();
            }
            g_sink += sum;
        });
        table.rows.push_back({"n = " + withCommas(n) + " 件進行中商品", before, after, ""});
    }
}

// 例子 B：搜尋＋排序（網頁每次重繪都會做）。n 件商品、關鍵字符合 k 件
//   改善前：searchItems + sortedItems（排序全部 n 件）+ 濾掉不符合的（O(n log n)）
//   改善後：sortedSearch（只排序符合的 k 件，O(k log k)）
static DynArray<int> legacySortedSearch(const AuctionSystem& sys, const std::string& keyword, SortField field,
                                        bool ascending, bool openOnly) {
    DynArray<int> matches = sys.searchItems(keyword, openOnly);
    DynArray<int> sorted = sys.sortedItems(field, ascending, openOnly);
    std::vector<char> allowed(sys.allItemIds().size() + 2, 0);
    for (int i = 0; i < matches.size(); i++) allowed[matches.get(i)] = 1;
    DynArray<int> result;
    for (int i = 0; i < sorted.size(); i++) {
        if (allowed[sorted.get(i)]) result.pushBack(sorted.get(i));
    }
    return result;
}

static void benchP2ExampleB() {
    BeforeAfterTable& table = newImproveTable(
        "問題 2 例子 B：搜尋＋依價格排序（n 件商品，符合關鍵字 k 件）",
        "排序全部再過濾", "sortedSearch（先過濾再排序）",
        "兩者的搜尋（`searchItems`）成本相同；差別是改善前還要對全部 n 件做 Merge Sort。");
    const int sizes[] = {10000, 100000};
    const int hits[] = {10, 1000};
    for (int s = 0; s < 2; s++) {
        int n = sizes[s];
        AuctionSystem sys;
        sys.registerUser("seller");
        sys.registerUser("buyer");
        std::mt19937 rng(7);
        for (int i = 0; i < n; i++) {
            std::string title = "商品 " + std::to_string(i);
            for (int h = 0; h < 2; h++) {
                if (i % (n / hits[h]) == 0) title += (h == 0) ? " rarekey" : " commonkey";   // 兩種關鍵字，符合筆數不同
            }
            sys.listItem("seller", title, "d", 1 + static_cast<long long>(rng() % 500), 1, 1 + static_cast<long long>(rng() % 100000));
        }
        for (int i = 1; i <= n; i += 3) sys.placeBid("buyer", i, 600 + static_cast<long long>(rng() % 1000));
        int reps = repsFor(n);
        for (int h = 0; h < 2; h++) {
            std::string keyword = (h == 0) ? "rarekey" : "commonkey";
            int matched = sys.searchItems(keyword, false).size();
            double before = bestOfMs(reps, [&] {
                g_sink += legacySortedSearch(sys, keyword, SORT_BY_PRICE, true, false).size();
            });
            double after = bestOfMs(reps, [&] {
                g_sink += sys.sortedSearch(keyword, SORT_BY_PRICE, true, false).size();
            });
            table.rows.push_back({"n = " + withCommas(n) + "，k = " + withCommas(matched), before, after, ""});
        }
    }
}

// ======================================================================
// 問題 3：關鍵字搜尋線性掃描 → 倒排索引
// ======================================================================

// 改善前的 searchItems（原封不動複製）：逐件商品比對標題，O(n·m)
static std::string benchLowerAscii(const std::string& text) {
    std::string result = text;
    for (std::size_t i = 0; i < result.size(); i++) {
        if (result[i] >= 'A' && result[i] <= 'Z') result[i] = static_cast<char>(result[i] - 'A' + 'a');
    }
    return result;
}

static DynArray<int> legacySearchItems(const AuctionSystem& sys, const std::string& keyword, bool openOnly) {
    DynArray<int> found;
    std::string lowerKeyword = benchLowerAscii(keyword);
    for (int i = 0; i < sys.allItemIds().size(); i++) {
        const Item* item = sys.findItem(sys.allItemIds().get(i));
        if (openOnly && item->status != Item::OPEN) {
            continue;
        }
        if (lowerKeyword.empty() || benchLowerAscii(item->title).find(lowerKeyword) != std::string::npos) {
            found.pushBack(item->itemId);
        }
    }
    return found;
}

static void benchP3() {
    BeforeAfterTable& table = newImproveTable(
        "問題 3：關鍵字搜尋（n 件商品，符合 k 件；每個數字 = 連續查詢 5 次的總時間）",
        "線性掃描", "倒排索引",
        "改善前每次搜尋都掃過全部標題 O(n·m)；改善後只處理最短 posting list 裡的候選，成本與符合筆數有關，不再與 n 成正比。"
        "結果與舊版逐筆相同（測試隨機比對）。");
    const int sizes[] = {10000, 100000};
    for (int s = 0; s < 2; s++) {
        int n = sizes[s];
        AuctionSystem sys;
        sys.registerUser("seller");
        for (int i = 0; i < n; i++) {
            std::string title = "二手商品 " + std::to_string(i);
            if (i % (n / 10) == 0) title += " rarekeyword";        // 剛好 10 件
            if (i % 100 == 0) title += " 中等關鍵";                // 1%
            if (i % 10 == 0) title += " 常見詞";                   // 10%
            sys.listItem("seller", title, "d", 100, 1, 1000);
        }
        const char* keywords[] = {"rarekeyword", "中等關鍵", "常見詞", "完全沒有的詞"};
        int reps = repsFor(n);
        for (int k = 0; k < 4; k++) {
            std::string keyword = keywords[k];
            int matched = sys.searchItems(keyword, false).size();
            double before = bestOfMs(reps, [&] {
                for (int q = 0; q < 5; q++) g_sink += legacySearchItems(sys, keyword, false).size();
            });
            double after = bestOfMs(reps, [&] {
                for (int q = 0; q < 5; q++) g_sink += sys.searchItems(keyword, false).size();
            });
            table.rows.push_back({"n = " + withCommas(n) + "，k = " + withCommas(matched), before, after, ""});
        }
    }
}

// ======================================================================
// 進入點：依問題順序執行各項量測
// ======================================================================

static void benchProblems() {
    std::cout << "  問題 4（雜湊索引）..." << std::endl;
    benchP4ExampleA();
    benchP4ExampleB();
    std::cout << "  問題 2（提早停止、先過濾再排序）..." << std::endl;
    benchP2ExampleA();
    benchP2ExampleB();
    std::cout << "  問題 3（倒排索引）..." << std::endl;
    benchP3();
}
