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
// 進入點：依問題順序執行各項量測
// ======================================================================

static void benchProblems() {
    std::cout << "  問題 4（雜湊索引）..." << std::endl;
    benchP4ExampleA();
    benchP4ExampleB();
}
