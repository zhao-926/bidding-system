// bench/bench.cpp — 自刻資料結構 vs STL 效能對照
//
// 注意：bench/ 是整個專案中「唯一允許使用 STL 容器」的地方（當對照組）。
// 執行後會把結果印在螢幕上，並寫入 docs/benchmark.md（請從專案根目錄執行，make bench 就是）。
//
// 比較項目（n = 1,000 / 10,000 / 100,000）：
//   HashTable  vs std::unordered_map   insert、find
//   MaxHeap    vs std::priority_queue  push、pop
//   BST        vs std::map             insert、find（隨機順序）、依序插入（退化情況）
//   mergeSort  vs std::sort            排序
// 每個數字都是「重複量測取最小值」的毫秒數，以降低系統雜訊的影響。
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iostream>
#include <map>
#include <queue>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "AVLTree.h"
#include "BST.h"
#include "DynArray.h"
#include "HashTable.h"
#include "MaxHeap.h"
#include "MergeSort.h"
#include "AuctionSystem.h"
#include "legacy/LegacyMaxHeap.h"

// ---------------------------------------------------------------- 量測工具

static volatile long long g_sink = 0;   // 把結果寫進 volatile，避免編譯器把整段量測最佳化掉

// 執行 body 共 reps 次，回傳最短耗時（毫秒）
template <typename Body>
static double bestOfMs(int reps, Body body) {
    double best = 1e18;
    for (int r = 0; r < reps; r++) {
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        body();
        std::chrono::steady_clock::time_point stop = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(stop - start).count();
        if (ms < best) {
            best = ms;
        }
    }
    return best;
}

static int repsFor(int n) {
    return (n <= 10000) ? 7 : 3;
}

// ---------------------------------------------------------------- 結果表格

struct Row {
    int n;
    double mine;   // 自刻（ms）
    double stl;    // STL（ms）
};

struct Table {
    std::string title;
    std::string mineName;
    std::string stlName;
    std::vector<Row> rows;
};

static std::vector<Table> g_tables;

static std::string fmt(double value, const char* format) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), format, value);
    return buffer;
}

static std::string withCommas(int n) {
    std::string digits = std::to_string(n);
    std::string result;
    int count = 0;
    for (int i = static_cast<int>(digits.size()) - 1; i >= 0; i--) {
        result.insert(result.begin(), digits[i]);
        if (++count % 3 == 0 && i > 0) {
            result.insert(result.begin(), ',');
        }
    }
    return result;
}

// 把 ratio 轉成一句人話：「約 X 倍（較慢）」「約 X 倍（較快）」
static std::string describeRatio(double ratio) {
    if (ratio >= 1.0) {
        return "為 STL 的 " + fmt(ratio, "%.1f") + " 倍時間（較慢）";
    }
    return "僅需 STL 的 " + fmt(ratio, "%.2f") + " 倍時間（較快）";
}

static std::string tableToMarkdown(const Table& table) {
    std::string md = "### " + table.title + "\n\n";
    md += "| n | " + table.mineName + "（ms） | " + table.stlName + "（ms） | 自刻 / STL |\n";
    md += "|---:|---:|---:|---:|\n";
    for (std::size_t i = 0; i < table.rows.size(); i++) {
        const Row& r = table.rows[i];
        double ratio = (r.stl > 0) ? r.mine / r.stl : 0;
        md += "| " + withCommas(r.n) + " | " + fmt(r.mine, "%.3f") + " | " + fmt(r.stl, "%.3f") + " | " +
              fmt(ratio, "%.2f") + "x |\n";
    }
    md += "\n";
    return md;
}

static const Table* findTableByTitle(const std::string& title) {
    for (std::size_t i = 0; i < g_tables.size(); i++) {
        if (g_tables[i].title == title) {
            return &g_tables[i];
        }
    }
    return nullptr;
}

// 取得某張表在最大 n 的倍率
static double lastRatio(const std::string& title) {
    const Table* table = findTableByTitle(title);
    if (table == nullptr || table->rows.empty()) {
        return 0;
    }
    const Row& r = table->rows[table->rows.size() - 1];
    return (r.stl > 0) ? r.mine / r.stl : 0;
}

static Table& newTable(const std::string& title, const std::string& mine, const std::string& stl) {
    Table table;
    table.title = title;
    table.mineName = mine;
    table.stlName = stl;
    g_tables.push_back(table);
    return g_tables.back();
}

// ---------------------------------------------------------------- 測試資料

// 模仿 Bid 的簡化元素：金額高者優先，金額相同時間早者優先
struct BenchBid {
    int id;
    long long amount;
    long long time;
    int getId() const { return id; }
    bool hasHigherPriority(const BenchBid& other) const {
        if (amount != other.amount) {
            return amount > other.amount;
        }
        return time < other.time;
    }
};

// 給 std::priority_queue 用的比較器：「a 的優先權低於 b」時回傳 true
struct BenchBidLower {
    bool operator()(const BenchBid& a, const BenchBid& b) const { return b.hasHigherPriority(a); }
};

static std::vector<int> makeRandomKeys(int n, unsigned seed) {
    std::mt19937 rng(seed);
    std::vector<int> keys(n);
    for (int i = 0; i < n; i++) {
        keys[i] = static_cast<int>(rng() % (10u * static_cast<unsigned>(n)));
    }
    return keys;
}

// ---------------------------------------------------------------- 「發現問題」改善前後對照

// 改善前（legacy 版：把舊做法完整保留在 bench/ 裡）vs 改善後（目前 core/ 的做法）
struct BeforeAfterRow {
    std::string label;   // 規模說明，例如「k = 10,000 件商品」
    double before;       // 改善前（ms）
    double after;        // 改善後（ms）
    std::string extra;   // 額外欄位（例如樹高），可為空
};

struct BeforeAfterTable {
    std::string title;
    std::string beforeName;
    std::string afterName;
    std::string extraName;   // 空字串代表沒有額外欄位
    std::string note;        // 表格下方的說明
    std::vector<BeforeAfterRow> rows;
};

static std::vector<BeforeAfterTable> g_improveTables;

static BeforeAfterTable& newImproveTable(const std::string& title, const std::string& beforeName,
                                         const std::string& afterName, const std::string& note,
                                         const std::string& extraName = "") {
    BeforeAfterTable table;
    table.title = title;
    table.beforeName = beforeName;
    table.afterName = afterName;
    table.extraName = extraName;
    table.note = note;
    g_improveTables.push_back(table);
    return g_improveTables.back();
}

static std::string improveTableToMarkdown(const BeforeAfterTable& t) {
    std::string md = "### " + t.title + "\n\n";
    md += "| 規模 | " + t.beforeName + "（ms） | " + t.afterName + "（ms） | 加速倍率（前 / 後） |";
    md += t.extraName.empty() ? "\n|---|---:|---:|---:|\n" : " " + t.extraName + " |\n|---|---:|---:|---:|---|\n";
    for (std::size_t i = 0; i < t.rows.size(); i++) {
        const BeforeAfterRow& r = t.rows[i];
        double speedup = (r.after > 0) ? r.before / r.after : 0;
        md += "| " + r.label + " | " + fmt(r.before, "%.3f") + " | " + fmt(r.after, "%.3f") + " | " +
              fmt(speedup, "%.1f") + "x |";
        if (!t.extraName.empty()) md += " " + r.extra + " |";
        md += "\n";
    }
    md += "\n";
    if (!t.note.empty()) md += t.note + "\n\n";
    return md;
}

#include "bench_problems.h"

// ---------------------------------------------------------------- 各項對照

static void benchHashTable(const int* sizes, int sizeCount) {
    Table& insertTable = newTable("HashTable vs unordered_map：insert", "HashTable", "unordered_map");
    Table& findTable = newTable("HashTable vs unordered_map：find（全部命中）", "HashTable", "unordered_map");
    for (int s = 0; s < sizeCount; s++) {
        int n = sizes[s];
        int reps = repsFor(n);
        std::vector<int> keys = makeRandomKeys(n, 1);

        double mineInsert = bestOfMs(reps, [&] {
            HashTable<int, int> table;
            for (int i = 0; i < n; i++) table.insert(keys[i], i);
            g_sink += table.size();
        });
        double stlInsert = bestOfMs(reps, [&] {
            std::unordered_map<int, int> table;
            for (int i = 0; i < n; i++) table[keys[i]] = i;
            g_sink += static_cast<long long>(table.size());
        });
        insertTable.rows.push_back({n, mineInsert, stlInsert});

        HashTable<int, int> mine;
        std::unordered_map<int, int> stl;
        for (int i = 0; i < n; i++) {
            mine.insert(keys[i], i);
            stl[keys[i]] = i;
        }
        double mineFind = bestOfMs(reps, [&] {
            long long hits = 0;
            for (int i = 0; i < n; i++) if (mine.find(keys[i]) != nullptr) hits++;
            g_sink += hits;
        });
        double stlFind = bestOfMs(reps, [&] {
            long long hits = 0;
            for (int i = 0; i < n; i++) if (stl.find(keys[i]) != stl.end()) hits++;
            g_sink += hits;
        });
        findTable.rows.push_back({n, mineFind, stlFind});
    }
}

static void benchHeap(const int* sizes, int sizeCount) {
    Table& pushTable = newTable("MaxHeap vs priority_queue：push", "MaxHeap", "priority_queue");
    Table& popTable = newTable("MaxHeap vs priority_queue：pop（全部取出）", "MaxHeap", "priority_queue");
    // 問題 5：三方對照（雜湊位置表 = 改善前、陣列位置表 = 改善後、std::priority_queue 當基準）
    BeforeAfterTable& p5Push = newImproveTable(
        "問題 5：Heap push（n 筆），雜湊位置表（改善前）vs 陣列位置表（改善後）vs std::priority_queue",
        "雜湊位置表", "陣列位置表",
        "位置表從 `HashTable<int,int>` 改成直接定址的陣列：每次 sift 交換從「雜湊＋走鏈」×2 變成兩次陣列存取。"
        "std::priority_queue 沒有「任意刪除」功能，只當速度基準。", "priority_queue（ms）／陣列版 ÷ STL");
    BeforeAfterTable& p5Pop = newImproveTable(
        "問題 5：Heap pop（n 筆全部取出），雜湊位置表（改善前）vs 陣列位置表（改善後）vs std::priority_queue",
        "雜湊位置表", "陣列位置表", "", "priority_queue（ms）／陣列版 ÷ STL");
    BeforeAfterTable& p5Remove = newImproveTable(
        "問題 5：Heap removeById（n 筆全部依 id 隨機順序刪除；撤標用），雜湊位置表（改善前）vs 陣列位置表（改善後）",
        "雜湊位置表", "陣列位置表", "std::priority_queue 沒有這個功能，所以沒有 STL 欄位。");
    for (int s = 0; s < sizeCount; s++) {
        int n = sizes[s];
        int reps = repsFor(n);
        std::mt19937 rng(2);
        std::vector<BenchBid> bids(n);
        for (int i = 0; i < n; i++) {
            bids[i].id = i;
            bids[i].amount = static_cast<long long>(rng() % 1000000u);
            bids[i].time = i;
        }

        double minePush = bestOfMs(reps, [&] {
            MaxHeap<BenchBid> heap;
            for (int i = 0; i < n; i++) heap.push(bids[i]);
            g_sink += heap.size();
        });
        double stlPush = bestOfMs(reps, [&] {
            std::priority_queue<BenchBid, std::vector<BenchBid>, BenchBidLower> heap;
            for (int i = 0; i < n; i++) heap.push(bids[i]);
            g_sink += static_cast<long long>(heap.size());
        });
        pushTable.rows.push_back({n, minePush, stlPush});
        double hashPush = bestOfMs(reps, [&] {
            HashMaxHeap<BenchBid> heap;
            for (int i = 0; i < n; i++) heap.push(bids[i]);
            g_sink += heap.size();
        });
        p5Push.rows.push_back({"n = " + withCommas(n), hashPush, minePush,
                               fmt(stlPush, "%.3f") + " ／ " + fmt(minePush / stlPush, "%.2f") + "x（改善前 " +
                                   fmt(hashPush / stlPush, "%.2f") + "x）"});

        // pop：每次重新建好堆積（建堆時間不計入），只量測 n 次 pop
        double minePop = 1e18;
        double stlPop = 1e18;
        for (int r = 0; r < reps; r++) {
            MaxHeap<BenchBid> heap;
            for (int i = 0; i < n; i++) heap.push(bids[i]);
            double t = bestOfMs(1, [&] {
                long long sum = 0;
                while (!heap.empty()) {
                    sum += heap.top()->amount;
                    heap.pop();
                }
                g_sink += sum;
            });
            if (t < minePop) minePop = t;

            std::priority_queue<BenchBid, std::vector<BenchBid>, BenchBidLower> stlHeap;
            for (int i = 0; i < n; i++) stlHeap.push(bids[i]);
            t = bestOfMs(1, [&] {
                long long sum = 0;
                while (!stlHeap.empty()) {
                    sum += stlHeap.top().amount;
                    stlHeap.pop();
                }
                g_sink += sum;
            });
            if (t < stlPop) stlPop = t;
        }
        popTable.rows.push_back({n, minePop, stlPop});

        double hashPop = 1e18;
        for (int r = 0; r < reps; r++) {
            HashMaxHeap<BenchBid> heap;
            for (int i = 0; i < n; i++) heap.push(bids[i]);
            double t = bestOfMs(1, [&] {
                long long sum = 0;
                while (!heap.empty()) {
                    sum += heap.top()->amount;
                    heap.pop();
                }
                g_sink += sum;
            });
            if (t < hashPop) hashPop = t;
        }
        p5Pop.rows.push_back({"n = " + withCommas(n), hashPop, minePop,
                              fmt(stlPop, "%.3f") + " ／ " + fmt(minePop / stlPop, "%.2f") + "x（改善前 " +
                                  fmt(hashPop / stlPop, "%.2f") + "x）"});

        // removeById：id 依隨機順序逐一刪除（撤標的情境）；每次重新建堆，只量測刪除
        std::vector<int> removeOrder(n);
        for (int i = 0; i < n; i++) removeOrder[i] = i;
        std::mt19937 shuffleRng(11);
        for (int i = n - 1; i > 0; i--) std::swap(removeOrder[i], removeOrder[shuffleRng() % (i + 1)]);
        double hashRemove = 1e18;
        double arrayRemove = 1e18;
        for (int r = 0; r < reps; r++) {
            HashMaxHeap<BenchBid> hashHeap;
            MaxHeap<BenchBid> arrayHeap;
            for (int i = 0; i < n; i++) {
                hashHeap.push(bids[i]);
                arrayHeap.push(bids[i]);
            }
            double t = bestOfMs(1, [&] {
                long long removed = 0;
                for (int i = 0; i < n; i++) removed += hashHeap.removeById(removeOrder[i]) ? 1 : 0;
                g_sink += removed;
            });
            if (t < hashRemove) hashRemove = t;
            t = bestOfMs(1, [&] {
                long long removed = 0;
                for (int i = 0; i < n; i++) removed += arrayHeap.removeById(removeOrder[i]) ? 1 : 0;
                g_sink += removed;
            });
            if (t < arrayRemove) arrayRemove = t;
        }
        p5Remove.rows.push_back({"n = " + withCommas(n), hashRemove, arrayRemove, ""});
    }
}

// BST 樹高比較用
struct HeightRow {
    int n;
    int randomHeight;
    int sequentialHeight;
    int avlRandomHeight;
    int avlSequentialHeight;
};
static std::vector<HeightRow> g_heightRows;

static void benchBST(const int* sizes, int sizeCount) {
    Table& insertTable = newTable("BST vs map：insert（隨機順序）", "BST", "map");
    Table& findTable = newTable("BST vs map：find（隨機順序，全部命中）", "BST", "map");
    Table& sequentialTable = newTable("BST vs map：insert（依序 0,1,2,... 的退化情況）", "BST", "map");
    // 問題 1：同樣的輸入，舊 BST（改善前）vs AVL 樹（改善後）
    BeforeAfterTable& p1Sequential = newImproveTable(
        "問題 1：依序插入 n 筆（結標時間依刊登順序遞增的情境），BST（改善前）vs AVL 樹（改善後）",
        "BST", "AVL 樹",
        "依序插入是「連續刊登相同時長商品」的真實情境：BST 退化成鏈（樹高 = n），AVL 每次插入後旋轉，樹高保持約 log₂ n。",
        "樹高（BST → AVL）");
    BeforeAfterTable& p1Random = newImproveTable(
        "問題 1：隨機順序插入 n 筆，BST（改善前）vs AVL 樹（改善後）",
        "BST", "AVL 樹",
        "隨機順序下 BST 本來就不差；AVL 要多做旋轉與高度更新，所以略慢一些，但換來「任何插入順序都保證 O(log n)」。",
        "樹高（BST → AVL）");
    BeforeAfterTable& p1Find = newImproveTable(
        "問題 1：隨機順序插入後，全部 find 一次，BST（改善前）vs AVL 樹（改善後）",
        "BST", "AVL 樹",
        "隨機順序下兩者查詢時間接近（AVL 樹高較矮，但隨機建出的 BST 也不深）；AVL 的價值在於插入順序不好時依然保證 O(log n)。");
    BeforeAfterTable& p1Close = newImproveTable(
        "問題 1：依序插入 n 筆後，用 popMin 全部取出（模擬結標），BST（改善前）vs AVL 樹（改善後）",
        "BST（含建樹）", "AVL 樹（含建樹）",
        "popMin 是結標時反覆呼叫的操作；兩欄都包含建樹時間，改善前連建樹都已經是 O(n²)。");
    for (int s = 0; s < sizeCount; s++) {
        int n = sizes[s];
        int reps = repsFor(n);
        std::vector<int> keys = makeRandomKeys(n, 3);

        double mineInsert = bestOfMs(reps, [&] {
            BST<int, int> tree;
            for (int i = 0; i < n; i++) tree.insert(keys[i], i);
            g_sink += tree.size();
        });
        double stlInsert = bestOfMs(reps, [&] {
            std::map<int, int> tree;
            for (int i = 0; i < n; i++) tree[keys[i]] = i;
            g_sink += static_cast<long long>(tree.size());
        });
        insertTable.rows.push_back({n, mineInsert, stlInsert});

        BST<int, int> mine;
        std::map<int, int> stl;
        for (int i = 0; i < n; i++) {
            mine.insert(keys[i], i);
            stl[keys[i]] = i;
        }
        double mineFind = bestOfMs(reps, [&] {
            long long hits = 0;
            for (int i = 0; i < n; i++) if (mine.find(keys[i]) != nullptr) hits++;
            g_sink += hits;
        });
        double stlFind = bestOfMs(reps, [&] {
            long long hits = 0;
            for (int i = 0; i < n; i++) if (stl.find(keys[i]) != stl.end()) hits++;
            g_sink += hits;
        });
        findTable.rows.push_back({n, mineFind, stlFind});

        // 依序插入：BST 會退化成一條鏈，每次插入都要走到最底，總共 O(n^2)
        int sequentialReps = (n >= 100000) ? 1 : reps;
        int sequentialHeight = 0;
        double mineSeq = bestOfMs(sequentialReps, [&] {
            BST<int, int> tree;
            for (int i = 0; i < n; i++) tree.insert(i, i);
            sequentialHeight = tree.height();
            g_sink += tree.size();
        });
        double stlSeq = bestOfMs(reps, [&] {
            std::map<int, int> tree;
            for (int i = 0; i < n; i++) tree[i] = i;
            g_sink += static_cast<long long>(tree.size());
        });
        sequentialTable.rows.push_back({n, mineSeq, stlSeq});

        // ---- 問題 1：AVL 樹（改善後）----
        int avlSequentialHeight = 0;
        double avlSeq = bestOfMs(reps, [&] {
            AVLTree<int, int> tree;
            for (int i = 0; i < n; i++) tree.insert(i, i);
            avlSequentialHeight = tree.height();
            g_sink += tree.size();
        });
        int avlRandomHeight = 0;
        double avlInsert = bestOfMs(reps, [&] {
            AVLTree<int, int> tree;
            for (int i = 0; i < n; i++) tree.insert(keys[i], i);
            avlRandomHeight = tree.height();
            g_sink += tree.size();
        });
        AVLTree<int, int> avlTree;
        for (int i = 0; i < n; i++) avlTree.insert(keys[i], i);
        double avlFind = bestOfMs(reps, [&] {
            long long hits = 0;
            for (int i = 0; i < n; i++) if (avlTree.find(keys[i]) != nullptr) hits++;
            g_sink += hits;
        });
        int closeReps = (n >= 100000) ? 1 : reps;
        double bstClose = bestOfMs(closeReps, [&] {
            BST<int, int> tree;
            for (int i = 0; i < n; i++) tree.insert(i, i);
            int k = 0;
            int v = 0;
            long long sum = 0;
            while (tree.popMin(k, v)) sum += k;
            g_sink += sum;
        });
        double avlClose = bestOfMs(reps, [&] {
            AVLTree<int, int> tree;
            for (int i = 0; i < n; i++) tree.insert(i, i);
            int k = 0;
            int v = 0;
            long long sum = 0;
            while (tree.popMin(k, v)) sum += k;
            g_sink += sum;
        });
        std::string label = "n = " + withCommas(n);
        p1Sequential.rows.push_back({label, mineSeq, avlSeq,
                                     withCommas(sequentialHeight) + " → " + withCommas(avlSequentialHeight)});
        p1Random.rows.push_back({label, mineInsert, avlInsert,
                                 std::to_string(mine.height()) + " → " + std::to_string(avlRandomHeight)});
        p1Find.rows.push_back({label, mineFind, avlFind, ""});
        p1Close.rows.push_back({label, bstClose, avlClose, ""});

        HeightRow heightRow;
        heightRow.n = n;
        heightRow.randomHeight = mine.height();
        heightRow.sequentialHeight = sequentialHeight;
        heightRow.avlRandomHeight = avlRandomHeight;
        heightRow.avlSequentialHeight = avlSequentialHeight;
        g_heightRows.push_back(heightRow);
    }
}

static void benchSort(const int* sizes, int sizeCount) {
    Table& table = newTable("mergeSort vs std::sort：隨機整數排序（含複製資料的時間）", "mergeSort", "std::sort");
    for (int s = 0; s < sizeCount; s++) {
        int n = sizes[s];
        int reps = repsFor(n);
        std::mt19937 rng(4);
        std::vector<int> original(n);
        DynArray<int> originalArray;
        for (int i = 0; i < n; i++) {
            original[i] = static_cast<int>(rng() % 1000000u);
            originalArray.pushBack(original[i]);
        }
        double mine = bestOfMs(reps, [&] {
            DynArray<int> copy = originalArray;
            mergeSort(copy, [](const int& a, const int& b) { return a < b; });
            g_sink += copy.get(0);
        });
        double stl = bestOfMs(reps, [&] {
            std::vector<int> copy = original;
            std::sort(copy.begin(), copy.end());
            g_sink += copy[0];
        });
        table.rows.push_back({n, mine, stl});
    }
}

// ---------------------------------------------------------------- 輸出

static std::string buildReport() {
    std::string md;
    std::time_t now = std::time(nullptr);
    char dateText[32];
    std::strftime(dateText, sizeof(dateText), "%Y-%m-%d", std::localtime(&now));

    md += "# 效能對照結果（自刻資料結構 vs STL）\n\n";
    md += "> 由 `make bench` 自動產生（`bench/bench.cpp`），請勿手動修改；重新執行會覆蓋本檔。\n\n";
    md += "- 日期：" + std::string(dateText) + "\n";
    md += "- 編譯器：g++ " + std::string(__VERSION__) + "，編譯選項 `-std=c++17 -O2`\n";
    md += "- 量測方式：每個數字為重複量測（n ≤ 10,000 取 7 次、n = 100,000 取 3 次）的**最小值**，單位為毫秒（ms）\n";
    md += "- 「自刻 / STL」< 1 代表自刻較快，> 1 代表自刻較慢\n";
    md += "- 對照組只出現在 `bench/`，`core/` 內沒有使用任何 STL 容器（`make check` 會檢查）\n\n";

    md += "## 量測結果\n\n";
    for (std::size_t i = 0; i < g_tables.size(); i++) {
        md += tableToMarkdown(g_tables[i]);
    }

    md += "### 樹高：BST vs AVL 樹（隨機插入、依序插入）\n\n";
    md += "| n | 理想樹高 ⌈log₂(n+1)⌉ | BST 隨機插入 | BST 依序插入 | AVL 隨機插入 | AVL 依序插入 |\n|---:|---:|---:|---:|---:|---:|\n";
    for (std::size_t i = 0; i < g_heightRows.size(); i++) {
        const HeightRow& h = g_heightRows[i];
        int ideal = static_cast<int>(std::ceil(std::log2(static_cast<double>(h.n) + 1)));
        md += "| " + withCommas(h.n) + " | " + std::to_string(ideal) + " | " + std::to_string(h.randomHeight) +
              " | " + std::to_string(h.sequentialHeight) + " | " + std::to_string(h.avlRandomHeight) + " | " +
              std::to_string(h.avlSequentialHeight) + " |\n";
    }
    md += "\n";

    md += "## 發現問題：改善前後對照\n\n";
    md += "> 「改善前」是把舊做法原封不動保留在 `bench/bench_problems.h`（legacy）量測，「改善後」是目前 `core/` 的實作；";
    md += "兩者在同一份資料、同一次執行中量測。每個數字取重複量測的最小值。詳見 `docs/discovered-problems.md`。\n\n";
    // 依「問題 N」的編號排序（std::stable_sort 只在 bench/ 使用）
    std::stable_sort(g_improveTables.begin(), g_improveTables.end(),
                     [](const BeforeAfterTable& a, const BeforeAfterTable& b) {
                         return a.title.substr(a.title.find("問題 ") + 7, 1) < b.title.substr(b.title.find("問題 ") + 7, 1);
                     });
    for (std::size_t i = 0; i < g_improveTables.size(); i++) {
        md += improveTableToMarkdown(g_improveTables[i]);
    }

    md += "## 解讀\n\n";
    md += "- **HashTable**：和 `std::unordered_map` 同為平均 O(1)；n = 100,000 時 insert " +
          describeRatio(lastRatio("HashTable vs unordered_map：insert")) + "、find " +
          describeRatio(lastRatio("HashTable vs unordered_map：find（全部命中）")) +
          "。兩者階數相同（平均 O(1)），倍率落在 1 倍上下，差異來自常數因子（節點配置方式、雜湊函式、rehash 時機），不是演算法層級的差距。\n";
    md += "- **MaxHeap**：n = 100,000 時 push " + describeRatio(lastRatio("MaxHeap vs priority_queue：push")) +
          "、pop " + describeRatio(lastRatio("MaxHeap vs priority_queue：pop（全部取出）")) +
          "。自刻版每次交換都要同步更新「bidId → 位置」的位置表，這是為了支援 O(log n) 的 `removeById`（撤標）所付出的代價，`std::priority_queue` 沒有這個功能。" +
          "**問題 5 的改善**：位置表從 `HashTable<int,int>` 改成直接定址的陣列（bidId 是連續整數流水號），差距明顯縮小（見「問題 5」各表；舊的雜湊版保留在 `bench/legacy/LegacyMaxHeap.h` 當對照）。\n";
    md += "- **BST**：隨機插入時樹高約為理想樹高的 2 倍多（見上表），insert " +
          describeRatio(lastRatio("BST vs map：insert（隨機順序）")) + "、find " +
          describeRatio(lastRatio("BST vs map：find（隨機順序，全部命中）")) +
          "（`std::map` 每次插入還要做紅黑樹的旋轉來維持平衡，所以隨機順序下未平衡的 BST 反而不輸）；" +
          "但**依序插入**時樹退化成一條鏈（樹高 = n），insert 變成 O(n²)，n = 100,000 時" +
          describeRatio(lastRatio("BST vs map：insert（依序 0,1,2,... 的退化情況）")) +
          "，這就是 `std::map` 要做自平衡的原因。**問題 1 的改善**：結標時間樹（`endTimeTree_`）已改用自刻的 AVL 樹（`core/AVLTree.h`），" +
          "依序插入的樹高從 n 降到約 log₂ n（見「樹高」表與「問題 1」各表）；舊的 `BST.h` 保留作為對照組。\n";
    md += "- **mergeSort**：兩者都是 O(n log n)；n = 100,000 時自刻合併排序" +
          describeRatio(lastRatio("mergeSort vs std::sort：隨機整數排序（含複製資料的時間）")) +
          "。自刻版需要 O(n) 額外空間、且每次存取都有邊界檢查，但換來「穩定排序」，多欄位排序時不會打亂前一次的順序。\n";
    return md;
}

int main() {
    const int sizes[] = {1000, 10000, 100000};
    const int sizeCount = 3;
    g_improveTables.reserve(32);   // 同上：newImproveTable 回傳的也是 vector 元素的參照
    g_tables.reserve(16);   // newTable 回傳的是 vector 元素的參照，先預留空間避免搬移後參照失效

    std::cout << "Running benchmarks (this can take a little while)..." << std::endl;
    std::cout << "  HashTable..." << std::endl;
    benchHashTable(sizes, sizeCount);
    std::cout << "  MaxHeap..." << std::endl;
    benchHeap(sizes, sizeCount);
    std::cout << "  BST (including the sequential-insert worst case)..." << std::endl;
    benchBST(sizes, sizeCount);
    std::cout << "  mergeSort..." << std::endl;
    benchSort(sizes, sizeCount);
    benchProblems();

    std::string report = buildReport();
    std::cout << std::endl << report;

    std::ofstream out("docs/benchmark.md", std::ios::binary);
    if (!out) {
        std::cerr << "Cannot write docs/benchmark.md (run from the project root)." << std::endl;
        return 1;
    }
    out << report;
    std::cout << "Wrote docs/benchmark.md" << std::endl;
    return 0;
}
