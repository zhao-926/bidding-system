// tests/js/test_improvements.mjs — 「發現問題」6 題改進的 JS 版測試（對應 tests/test_improvements.cpp）
//
// 執行：node tests/js/test_improvements.mjs（make test-js 會一起執行）。請從專案根目錄執行。
// 共同做法：新做法（web/js/core）與「舊做法／暴力解」隨機比對，結果必須逐筆相同。
// 測試檔可以自由使用 JS 內建陣列（限制只針對 web/js/core/）。

import { AuctionSystem, SORT_BY_BID_COUNT, SORT_BY_END_TIME, SORT_BY_PRICE } from '../../web/js/core/AuctionSystem.js';
import { AVLTree } from '../../web/js/core/AVLTree.js';
import { BST } from '../../web/js/core/BST.js';
import { DynArray } from '../../web/js/core/DynArray.js';
import { ITEM_OPEN } from '../../web/js/core/Models.js';

// ---------------------------------------------------------------- 極簡測試框架

let passedTests = 0;
let failedTests = 0;
let currentFailures = 0;

function check(condition, label) {
    if (!condition) {
        currentFailures++;
        if (currentFailures <= 5) console.log('    FAIL: ' + label);
    }
}
function eq(expected, actual, label) {
    check(expected === actual, label + '（期望 ' + expected + '，實際 ' + actual + '）');
}
function test(name, fn) {
    currentFailures = 0;
    try {
        fn();
    } catch (error) {
        currentFailures++;
        console.log('    EXCEPTION: ' + error.stack);
    }
    if (currentFailures === 0) {
        passedTests++;
        console.log('  [ OK ] ' + name);
    } else {
        failedTests++;
        console.log('  [FAIL] ' + name);
    }
}

class SimpleRandom {
    constructor(seed) { this.state = BigInt(seed); }
    next(bound) {
        this.state = (this.state * 6364136223846793005n + 1442695040888963407n) & 0xffffffffffffffffn;
        return Number((this.state >> 33n) % BigInt(bound));
    }
}

function toJsArray(dyn) {
    const out = [];
    for (let i = 0; i < dyn.size(); i++) out.push(dyn.get(i));
    return out;
}

// ======================================================================
// 問題 4：出價與撤標改用雜湊索引（biddingSet、activeBidsOf）
// ======================================================================

console.log('== 問題 4：出價與撤標的雜湊索引 ==');

// 暴力解：每件商品一個陣列（時間順序，由舊到新），照「舊做法」的語意計算預期結果
function newModelItem(seller, startPrice, increment) {
    return { seller, startPrice, increment, bids: [] };
}
function latestActiveOf(m, user) {
    for (let i = m.bids.length - 1; i >= 0; i--) {
        if (m.bids[i].active && m.bids[i].bidder === user) return i;
    }
    return -1;
}
function topIndex(m) {
    let best = -1;
    for (let i = 0; i < m.bids.length; i++) {
        if (!m.bids[i].active) continue;
        if (best < 0 || m.bids[i].amount > m.bids[best].amount) best = i;
    }
    return best;
}
function minNext(m) {
    const top = topIndex(m);
    return top < 0 ? m.startPrice : m.bids[top].amount + m.increment;
}

function assertMatchesModel(sys, model, users, biddingOrder) {
    for (let itemId = 1; itemId <= model.length; itemId++) {
        const m = model[itemId - 1];
        const top = sys.highestBid(itemId);
        const ti = topIndex(m);
        if (ti < 0) {
            check(top === null, '商品 ' + itemId + ' 應沒有最高價');
        } else {
            check(top !== null && top.bidId === m.bids[ti].bidId, '商品 ' + itemId + ' 最高價的 bidId');
        }
        const history = toJsArray(sys.bidHistory(itemId));
        eq(m.bids.length, history.length, '歷史筆數');
        for (let i = 0; i < history.length && i < m.bids.length; i++) {
            const expected = m.bids[m.bids.length - 1 - i];            // 歷史是由新到舊
            check(expected.bidId === history[i].bidId && expected.active === history[i].active &&
                  expected.amount === history[i].amount, '歷史第 ' + i + ' 筆');
        }
        check(sys.findItem(itemId).bidHeap.isValid(), 'Heap 合法');
    }
    for (let u = 0; u < users.length; u++) {
        const user = sys.findUser(users[u]);
        eq(biddingOrder[u].length, user.biddingItems.size(), users[u] + ' biddingItems 數量');
        eq(biddingOrder[u].length, user.biddingSet.size(), users[u] + ' biddingSet 數量');
        for (let i = 0; i < biddingOrder[u].length && i < user.biddingItems.size(); i++) {
            eq(biddingOrder[u][i], user.biddingItems.get(i), users[u] + ' biddingItems 順序');
            check(user.biddingSet.contains(biddingOrder[u][i]), users[u] + ' biddingSet 含有');
        }
    }
}

test('隨機出價／撤標序列與舊做法（暴力解）逐步相同，讀檔重建後行為也相同', () => {
    for (let seed = 1; seed <= 4; seed++) {
        const rng = new SimpleRandom(seed * 7919);
        const sys = new AuctionSystem();
        const users = ['alice', 'bob', 'carol', 'dave', 'eve'];
        for (const u of users) sys.registerUser(u);
        const model = [];
        const itemCount = 6;
        for (let i = 0; i < itemCount; i++) {
            const m = newModelItem(users[i % 2], 10 + i, 1 + (i % 3));
            check(sys.listItem(m.seller, 'item' + i, 'd', m.startPrice, m.increment, 100000).ok, '刊登');
            model.push(m);
        }
        const biddingOrder = users.map(() => []);
        let nextBidId = 1;
        for (let step = 0; step < 2500; step++) {
            const itemIndex = rng.next(itemCount);
            const itemId = itemIndex + 1;
            const userIndex = rng.next(users.length);
            const user = users[userIndex];
            const m = model[itemIndex];
            if (rng.next(100) < 70) {
                const amount = minNext(m) + (rng.next(4) === 0 ? -1 : rng.next(5));
                const shouldSucceed = user !== m.seller && amount >= minNext(m);
                const r = sys.placeBid(user, itemId, amount);
                eq(shouldSucceed, r.ok, '出價結果');
                if (shouldSucceed) {
                    m.bids.push({ bidId: nextBidId++, bidder: user, amount, active: true });
                    eq(m.bids[m.bids.length - 1].bidId, r.id, 'bidId');
                    if (!biddingOrder[userIndex].includes(itemId)) biddingOrder[userIndex].push(itemId);
                }
            } else {
                const latest = latestActiveOf(m, user);
                const r = sys.cancelBid(user, itemId);
                eq(latest >= 0, r.ok, '撤標結果');
                if (latest >= 0) m.bids[latest].active = false;
                else check(r.message.includes('沒有可以撤回的有效出價'), '撤標錯誤訊息');
            }
            if (step % 250 === 0) assertMatchesModel(sys, model, users, biddingOrder);
        }
        assertMatchesModel(sys, model, users, biddingOrder);

        const loaded = new AuctionSystem();
        check(loaded.loadFromString(sys.saveToString()).ok, '讀檔');
        eq(sys.saveToString(), loaded.saveToString(), '存檔文字相同');
        assertMatchesModel(loaded, model, users, biddingOrder);
        for (let round = 0; round < 40; round++) {
            for (let itemId = 1; itemId <= itemCount; itemId++) {
                for (let u = 0; u < users.length; u++) {
                    const a = sys.cancelBid(users[u], itemId);
                    const b = loaded.cancelBid(users[u], itemId);
                    check(a.ok === b.ok && a.message === b.message, '讀檔後撤標行為相同');
                    const latest = latestActiveOf(model[itemId - 1], users[u]);
                    eq(latest >= 0, a.ok, '撤標結果與模型相同');
                    if (latest >= 0) model[itemId - 1].bids[latest].active = false;
                }
            }
        }
        assertMatchesModel(sys, model, users, biddingOrder);
        assertMatchesModel(loaded, model, users, biddingOrder);
    }
});

test('同一個人多次出價：依序撤回最新的、再前一筆', () => {
    const sys = new AuctionSystem();
    sys.registerUser('seller'); sys.registerUser('bob'); sys.registerUser('carol');
    const id = sys.listItem('seller', 'x', 'd', 100, 10, 1000).id;
    sys.placeBid('bob', id, 100); sys.placeBid('carol', id, 110);
    sys.placeBid('bob', id, 120); sys.placeBid('bob', id, 130);
    eq(4, sys.highestBid(id).bidId, '最高價 #4');
    check(sys.cancelBid('bob', id).ok, '撤 4');
    eq(3, sys.highestBid(id).bidId, '最高價 #3');
    check(sys.cancelBid('bob', id).ok, '撤 3');
    eq(2, sys.highestBid(id).bidId, '最高價 #2');
    check(sys.cancelBid('bob', id).ok, '撤 1');
    check(!sys.cancelBid('bob', id).ok, 'bob 已沒有有效出價');
    check(sys.cancelBid('carol', id).ok, 'carol 撤標');
    check(sys.highestBid(id) === null, '沒有有效出價');
    eq(1, sys.findUser('bob').biddingItems.size(), '撤光後 biddingItems 仍保留');
});

test('讀檔只重建有效出價的索引', () => {
    const sys = new AuctionSystem();
    sys.registerUser('seller'); sys.registerUser('bob');
    const id = sys.listItem('seller', 'x', 'd', 100, 10, 1000).id;
    sys.placeBid('bob', id, 100); sys.placeBid('bob', id, 110);
    sys.cancelBid('bob', id);
    const loaded = new AuctionSystem();
    check(loaded.loadFromString(sys.saveToString()).ok, '讀檔');
    eq(1, loaded.findItem(id).activeBidsOf.find('bob').size(), '只有 1 筆有效出價在索引');
    check(loaded.cancelBid('bob', id).ok, '撤 100');
    check(!loaded.cancelBid('bob', id).ok, '沒有了');
    check(loaded.highestBid(id) === null, '沒有最高價');
});

// ======================================================================
// 問題 2：只要前幾件卻處理全部（提早停止的走訪、先過濾再排序）
// ======================================================================

console.log('== 問題 2：提早停止走訪、先過濾再排序 ==');

const TITLE_WORDS = ['iPhone', 'ipad', '藍牙', '耳機', '筆電', 'Laptop', '二手', '全新', '書', '課本',
    'keyboard', '滑鼠', 'MOUSE', '腳踏車', '螢幕', 'Cable', '電風扇', '桌燈'];

function randomTitle(rng) {
    let title = '';
    const words = 1 + rng.next(3);
    for (let i = 0; i < words; i++) {
        if (i > 0) title += (rng.next(2) === 0) ? ' ' : '';
        title += TITLE_WORDS[rng.next(TITLE_WORDS.length)];
    }
    return title;
}

// 建立一個有隨機商品、出價、撤標與結標的系統（價格、出價數會大量重複，用來驗證穩定性）
function buildRandomSystem(seed, itemCount) {
    const sys = new AuctionSystem();
    const rng = new SimpleRandom(seed);
    const users = ['u0', 'u1', 'u2', 'u3', 'u4', 'u5'];
    for (const u of users) sys.registerUser(u);
    for (let i = 0; i < itemCount; i++) {
        const start = 10 + rng.next(4) * 10;
        sys.listItem(users[rng.next(2)], randomTitle(rng), 'd', start, 5, 5 + rng.next(60));
    }
    for (let step = 0; step < itemCount * 3; step++) {
        const action = rng.next(10);
        const itemId = 1 + rng.next(itemCount);
        const user = users[2 + rng.next(4)];
        if (action < 6) {
            sys.placeBid(user, itemId, AuctionSystem.minNextBid(sys.findItem(itemId)) + rng.next(3) * 5);
        } else if (action < 8) {
            sys.cancelBid(user, itemId);
        } else if (action < 9) {
            sys.advanceTime(1 + rng.next(8));
        }
    }
    return sys;
}

test('BST.inorderWhile：提早停止的中序走訪 == 完整中序走訪的前 k 個', () => {
    const tree = new BST((a, b) => a < b);
    const rng = new SimpleRandom(99);
    for (let i = 0; i < 300; i++) tree.insert(rng.next(1000), i);
    const all = [];
    tree.inorder((key) => all.push(key));
    for (let limit = 0; limit <= all.length + 3; limit++) {
        const got = [];
        let calls = 0;
        tree.inorderWhile((key) => { calls++; got.push(key); return got.length < limit; });
        const expected = (limit < 1) ? 1 : Math.min(limit, all.length);
        eq(expected, got.length, 'limit ' + limit + ' 走訪筆數');
        eq(expected, calls, '沒有多走訪任何節點');
        for (let i = 0; i < got.length; i++) check(all[i] === got[i], '第 ' + i + ' 個 key');
    }
    const empty = new BST((a, b) => a < b);
    let calls = 0;
    empty.inorderWhile(() => { calls++; return true; });
    eq(0, calls, '空樹不呼叫 callback');
});

test('upcomingItems（提早停止）與舊做法（完整走訪、只留前 maxCount 件）逐筆相同', () => {
    for (let seed = 1; seed <= 6; seed++) {
        const sys = buildRandomSystem(seed * 31, 120);
        const all = toJsArray(sys.itemsEndingBetween(-1000000, 1000000));
        const counts = [-3, 0, 1, 2, 5, 8, 50, all.length, all.length + 1, 500];
        for (const maxCount of counts) {
            const got = toJsArray(sys.upcomingItems(maxCount));
            const expected = (maxCount <= 0 || maxCount > all.length) ? all.length : maxCount;
            eq(expected, got.length, 'maxCount ' + maxCount);
            for (let i = 0; i < got.length; i++) check(all[i] === got[i], 'upcoming 第 ' + i + ' 件');
        }
    }
    eq(0, new AuctionSystem().upcomingItems(8).size(), '空系統');
});

// 舊做法（app.js 原本的 currentItemIds）：排序「全部」商品，再濾掉不符合關鍵字的
function legacySortedSearch(sys, keyword, field, ascending, openOnly) {
    const matches = toJsArray(sys.searchItems(keyword, openOnly));
    const sorted = toJsArray(sys.sortedItems(field, ascending, openOnly));
    const allowed = new Set(matches);
    return sorted.filter((id) => allowed.has(id));
}

test('sortedSearch 與「排序全部再過濾」逐筆相同（含穩定性、openOnly、升降冪）', () => {
    const keywords = ['', 'iphone', 'IPHONE', '耳機', '藍牙耳機', 'e', 'book', 'z', '全新', 'mouse', '電'];
    const fields = [SORT_BY_PRICE, SORT_BY_BID_COUNT, SORT_BY_END_TIME];
    for (let seed = 1; seed <= 5; seed++) {
        const sys = buildRandomSystem(seed * 977, 150);
        let total = 0;
        for (const keyword of keywords) {
            for (const field of fields) {
                for (const ascending of [true, false]) {
                    for (const openOnly of [false, true]) {
                        const expected = legacySortedSearch(sys, keyword, field, ascending, openOnly);
                        const got = toJsArray(sys.sortedSearch(keyword, field, ascending, openOnly));
                        eq(expected.length, got.length, '筆數 ' + keyword);
                        for (let i = 0; i < got.length && i < expected.length; i++) {
                            check(expected[i] === got[i], 'sortedSearch 第 ' + i + ' 筆（' + keyword + '）');
                        }
                        total += got.length;
                    }
                }
            }
        }
        check(total > 0, '測試真的有東西可比');
    }
});

// ======================================================================
// 問題 3：關鍵字搜尋改用倒排索引
// ======================================================================

console.log('== 問題 3：標題倒排索引 ==');

function lowerAscii(text) {
    let result = '';
    for (const ch of text) result += (ch >= 'A' && ch <= 'Z') ? ch.toLowerCase() : ch;
    return result;
}

// 舊做法（線性掃描）：逐件商品比對標題，依刊登順序
function legacySearch(sys, keyword, openOnly) {
    const found = [];
    const lowerKeyword = lowerAscii(keyword);
    for (let i = 0; i < sys.allItemIds().size(); i++) {
        const item = sys.findItem(sys.allItemIds().get(i));
        if (openOnly && item.status !== ITEM_OPEN) continue;
        if (lowerKeyword.length === 0 || lowerAscii(item.title).includes(lowerKeyword)) found.push(item.itemId);
    }
    return found;
}

function charsText(text) {
    const chars = new DynArray();
    const valid = AuctionSystem.splitChars(text, chars);
    return { valid, text: toJsArray(chars).join(','), count: chars.size() };
}

test('斷詞以「字元」切分（預期結果與 C++ 測試是同一份）', () => {
    eq('a,b,c', charsText('abc').text, 'abc');
    const cjk = charsText('藍牙耳機');
    eq(4, cjk.count, '中文 4 個字元');
    eq('藍,牙,耳,機', cjk.text, '中文');
    const mixed = charsText('a藍é\u{1F600} b');                  // 含 2、3、4 byte（UTF-8）的字元
    check(mixed.valid, '合法');
    eq(6, mixed.count, '混合 6 個字元');
    eq('a,藍,é,\u{1F600}, ,b', mixed.text, '混合');
    eq(0, charsText('').count, '空字串');
    check(charsText('').valid, '空字串合法');
    check(!charsText('a\ud800').valid, '落單的高代理不合法');
    check(!charsText('\udc00').valid, '落單的低代理不合法');
});

test('搜尋基本行為：單字、雙字、不相鄰、大小寫、空白、openOnly', () => {
    const sys = new AuctionSystem();
    sys.registerUser('s');
    sys.listItem('s', '藍牙耳機 Pro', 'd', 10, 1, 100);
    sys.listItem('s', '有線耳機', 'd', 10, 1, 100);
    sys.listItem('s', 'iPhone 13', 'd', 10, 1, 200);
    sys.listItem('s', '耳', 'd', 10, 1, 100);
    eq(2, sys.searchItems('耳機', false).size(), '耳機');
    eq(1, sys.searchItems('藍牙耳機', false).size(), '藍牙耳機');
    eq(3, sys.searchItems('耳', false).size(), '單字');
    eq(1, sys.searchItems('IPHONE', false).size(), '不分大小寫');
    eq(3, sys.searchItems('iphone', false).get(0), 'id');
    eq(1, sys.searchItems('e 1', false).size(), '含空白');
    eq(0, sys.searchItems('不存在', false).size(), '不存在');
    eq(0, sys.searchItems('牙機', false).size(), '不相鄰');
    eq(4, sys.searchItems('', false).size(), '空關鍵字');
    sys.advanceTime(150);
    eq(1, sys.searchItems('iphone', true).size(), 'openOnly');
    eq(0, sys.searchItems('耳機', true).size(), 'openOnly 耳機');
    eq(2, sys.searchItems('耳機', false).size(), '結標後仍搜得到');
    eq(1, sys.searchItems('', true).size(), '空關鍵字 openOnly');
});

test('隨機標題與關鍵字：倒排索引搜尋與舊的線性掃描逐筆相同（含 openOnly、讀檔重建）', () => {
    const pieces = ['iPhone', 'ipad', '藍牙', '耳機', '筆電', 'Laptop', '二手', '全新', '書', '課本', 'A',
        'keyboard', '滑鼠', 'MOUSE', '腳踏車', '螢幕', 'aaa', 'ab', '\u{1F600}', 'é', ' ', '-', '(', '電'];
    for (let seed = 1; seed <= 6; seed++) {
        const rng = new SimpleRandom(seed * 4099);
        const sys = new AuctionSystem();
        sys.registerUser('s');
        const titles = [];
        for (let i = 0; i < 250; i++) {
            let title = '';
            const count = 1 + rng.next(4);
            for (let j = 0; j < count; j++) title += pieces[rng.next(pieces.length)];
            titles.push(title);
            check(sys.listItem('s', title, 'd', 10, 1, 1 + rng.next(100)).ok, '刊登');
        }
        sys.advanceTime(40);
        const keywords = [];
        for (let i = 0; i < 120; i++) {
            const t = titles[rng.next(titles.length)];
            const chars = [...t];                              // 以 code point 切分
            const from = rng.next(chars.length);
            const len = 1 + rng.next(chars.length - from);
            const kw = chars.slice(from, from + len).join('');
            keywords.push(kw);
            keywords.push(kw.replace(/[a-z]/g, (c) => c.toUpperCase()));
        }
        for (let i = 0; i < 60; i++) keywords.push(pieces[rng.next(pieces.length)] + pieces[rng.next(pieces.length)]);
        keywords.push('');
        keywords.push('\ud800');                               // 不合法：走線性掃描，結果仍要一致
        let totalMatches = 0;
        const loaded = new AuctionSystem();
        check(loaded.loadFromString(sys.saveToString()).ok, '讀檔');
        for (const target of [sys, loaded]) {
            for (const kw of keywords) {
                for (const open of [false, true]) {
                    const expected = legacySearch(target, kw, open);
                    const got = toJsArray(target.searchItems(kw, open));
                    eq(expected.length, got.length, '筆數 ' + JSON.stringify(kw));
                    for (let i = 0; i < got.length && i < expected.length; i++) {
                        check(expected[i] === got[i], '第 ' + i + ' 筆 ' + JSON.stringify(kw));
                    }
                    totalMatches += got.length;
                }
            }
        }
        check(totalMatches > 500, '測試真的有東西可比');
    }
});

// ======================================================================
// 問題 1：BST 退化 → AVL 樹
// ======================================================================

console.log('== 問題 1：AVL 樹 ==');

const numLess = (a, b) => a < b;

// AVL 保證 height <= 1.4405 * log2(n + 2) - 0.3277
function avlHeightBound(n) {
    return Math.floor(1.4405 * Math.log2(n + 2)) + 1;
}

test('AVL 基本操作：insert 更新、find、peekMin、popMin、remove', () => {
    const tree = new AVLTree(numLess);
    check(tree.empty(), '一開始為空');
    eq(0, tree.height(), '空樹高度');
    check(tree.isValid(), '空樹合法');
    check(tree.insert(5, 50), '新增 5');
    check(tree.insert(3, 30), '新增 3');
    check(tree.insert(8, 80), '新增 8');
    check(!tree.insert(5, 55), '已存在：更新並回傳 false');
    eq(3, tree.size(), 'size');
    eq(55, tree.find(5), '更新後的值');
    check(tree.find(4) === null, '找不到回傳 null');
    check(tree.contains(8), 'contains');
    eq(2, tree.height(), '樹高 2');
    check(tree.peekMin().key === 3, 'peekMin');
    eq(3, tree.size(), 'peek 不刪除');
    const min = tree.popMin();
    check(min.key === 3 && min.value === 30, 'popMin');
    check(!tree.remove(3), '已被 popMin 拿掉');
    check(tree.remove(8) && tree.remove(5), '刪除');
    check(tree.empty() && tree.popMin() === null && tree.peekMin() === null, '空樹');
    check(tree.isValid(), '合法');
});

test('AVL 四種旋轉 LL / RR / LR / RL：根是中間值、樹高 2', () => {
    for (const order of [[30, 20, 10], [10, 20, 30], [30, 10, 20], [10, 30, 20]]) {
        const tree = new AVLTree(numLess);
        for (const k of order) tree.insert(k, k);
        eq(2, tree.height(), '樹高');
        check(tree.isValid(), '合法');
        const keys = [];
        tree.inorder((k) => keys.push(k));
        eq('10,20,30', keys.join(','), '中序');
        eq(20, tree.layout().get(1).key, 'layout 第 2 個（中序名次 1）是 20');
        let rootCount = 0;
        const rows = tree.layout();
        for (let i = 0; i < rows.size(); i++) if (rows.get(i).depth === 1) { rootCount++; eq(20, rows.get(i).key, '根是 20'); }
        eq(1, rootCount, '只有一個根');
    }
});

test('依序插入（BST 的最壞情況）：樹高是 O(log n)，中序有序', () => {
    for (let direction = 0; direction < 2; direction++) {
        const tree = new AVLTree(numLess);
        const n = 20000;
        for (let i = 0; i < n; i++) {
            tree.insert(direction === 0 ? i : n - i, i);
            if (i % 997 === 0) check(tree.isValid(), '插入過程中合法');
        }
        eq(n, tree.size(), 'size');
        check(tree.isValid(), '合法');
        check(tree.height() <= avlHeightBound(n), '樹高 ' + tree.height() + ' <= ' + avlHeightBound(n));
        check(tree.height() >= 15, '至少 15 層');
        let previous = -1;
        let sorted = true;
        tree.inorder((k) => { if (k <= previous) sorted = false; previous = k; });
        check(sorted, '中序嚴格遞增');
    }
    const bst = new BST(numLess);
    const avl = new AVLTree(numLess);
    for (let i = 0; i < 2000; i++) { bst.insert(i, i); avl.insert(i, i); }
    eq(2000, bst.height(), '舊 BST 退化成鏈');
    check(avl.height() <= 15, 'AVL 樹高 ' + avl.height());
});

test('AVL 與 Map（暴力解）隨機比對：每一步結果相同、平衡因子合法', () => {
    for (let seed = 1; seed <= 5; seed++) {
        const rng = new SimpleRandom(seed * 7741);
        const tree = new AVLTree(numLess);
        const model = new Map();
        const minKey = () => { let m = null; for (const k of model.keys()) if (m === null || k < m) m = k; return m; };
        for (let step = 0; step < 4000; step++) {
            const action = rng.next(100);
            const key = rng.next(800);
            if (action < 45) {
                eq(!model.has(key), tree.insert(key, step), 'insert 回傳值');
                model.set(key, step);
            } else if (action < 80) {
                eq(model.delete(key), tree.remove(key), 'remove 回傳值');
            } else if (action < 90) {
                const got = tree.popMin();
                const m = minKey();
                if (m === null) check(got === null, '空樹 popMin');
                else { check(got !== null && got.key === m && got.value === model.get(m), 'popMin 內容'); model.delete(m); }
            } else if (action < 95) {
                const got = tree.peekMin();
                const m = minKey();
                check(m === null ? got === null : (got !== null && got.key === m), 'peekMin');
            } else {
                const got = tree.find(key);
                check(model.has(key) ? got === model.get(key) : got === null, 'find');
            }
            eq(model.size, tree.size(), 'size');
            if (step % 50 === 0) check(tree.isValid(), '第 ' + step + ' 步後合法');
        }
        check(tree.isValid(), '最後合法');
        check(tree.height() <= avlHeightBound(tree.size()), '樹高上限');
        const keys = [...model.keys()].sort((a, b) => a - b);
        const got = [];
        tree.inorder((k, v) => { got.push(k); check(model.get(k) === v, '值相同'); });
        eq(keys.join(','), got.join(','), '中序 == 排序後的 Map 鍵');
    }
});

test('AVL 與舊 BST：rangeQuery、inorderWhile 結果相同', () => {
    const rng = new SimpleRandom(2024);
    const avl = new AVLTree(numLess);
    const bst = new BST(numLess);
    for (let i = 0; i < 1500; i++) {
        const key = rng.next(3000);
        avl.insert(key, i);
        bst.insert(key, i);
        if (i % 4 === 3) {
            const removeKey = rng.next(3000);
            eq(bst.remove(removeKey), avl.remove(removeKey), 'remove 回傳值');
        }
    }
    eq(bst.size(), avl.size(), 'size');
    check(avl.isValid(), '合法');
    for (let round = 0; round < 200; round++) {
        const low = rng.next(3000);
        const high = low + rng.next(500);
        const a = []; const b = [];
        avl.rangeQuery(low, high, (k) => a.push(k));
        bst.rangeQuery(low, high, (k) => b.push(k));
        eq(b.join(','), a.join(','), 'rangeQuery ' + low + '..' + high);
    }
    for (let limit = 0; limit < 40; limit++) {
        const a = []; const b = [];
        avl.inorderWhile((k) => { a.push(k); return a.length < limit; });
        bst.inorderWhile((k) => { b.push(k); return b.length < limit; });
        eq(b.join(','), a.join(','), 'inorderWhile ' + limit);
    }
});

test('結標時間樹：連續刊登結標時間依序遞增的商品，樹高仍是 O(log n)', () => {
    const sys = new AuctionSystem();
    sys.registerUser('seller');
    const n = 4000;
    for (let i = 1; i <= n; i++) check(sys.listItem('seller', 'item', 'd', 10, 1, i).ok, '刊登');
    eq(n, sys.endTimeTree().size(), '節點數');
    check(sys.endTimeTree().height() <= avlHeightBound(n), '樹高 ' + sys.endTimeTree().height());
    check(sys.endTimeTree().height() < 20, '未平衡 BST 會是 4000');
    sys.advanceTime(10);
    eq(n - 10, sys.endTimeTree().size(), '結標 10 件後');
    const upcoming = toJsArray(sys.upcomingItems(3));
    eq('11,12,13', upcoming.join(','), '即將結標順序');
    check(sys.endTimeTree().isValid(), 'AVL 合法');
});

// ---------------------------------------------------------------- 結果

console.log('');
console.log('JS improvement tests: ' + passedTests + '/' + (passedTests + failedTests) + ' passed');
process.exit(failedTests === 0 ? 0 : 1);
