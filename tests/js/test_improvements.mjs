// tests/js/test_improvements.mjs — 「發現問題」6 題改進的 JS 版測試（對應 tests/test_improvements.cpp）
//
// 執行：node tests/js/test_improvements.mjs（make test-js 會一起執行）。請從專案根目錄執行。
// 共同做法：新做法（web/js/core）與「舊做法／暴力解」隨機比對，結果必須逐筆相同。
// 測試檔可以自由使用 JS 內建陣列（限制只針對 web/js/core/）。

import { AuctionSystem } from '../../web/js/core/AuctionSystem.js';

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

// ---------------------------------------------------------------- 結果

console.log('');
console.log('JS improvement tests: ' + passedTests + '/' + (passedTests + failedTests) + ' passed');
process.exit(failedTests === 0 ? 0 : 1);
