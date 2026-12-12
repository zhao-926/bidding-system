// tests/js/test_web_flow.mjs — 模擬網頁（web/app.js）會呼叫的核心流程
//
// 本機沒有無頭瀏覽器時，用這個 Node 測試代替「在瀏覽器裡點一遍」：
// 載入範例資料 → 搜尋＋排序（currentItemIds）→ 即將結標側欄（upcomingItems(8)）→ 出價 → 撤標
// → 最後一刻出價延長結標 → 存檔（localStorage 字串）→ 讀檔，每一步都檢查結果與畫面會用到的欄位。
// 執行：node tests/js/test_web_flow.mjs（make test-js 會一起執行）。請從專案根目錄執行。

import {
    AuctionSystem, CANCEL_LOCK_MINUTES, SOFT_CLOSE_WINDOW, SORT_BY_BID_COUNT, SORT_BY_END_TIME, SORT_BY_PRICE,
} from '../../web/js/core/AuctionSystem.js';
import { ITEM_OPEN } from '../../web/js/core/Models.js';

let passed = 0;
let failed = 0;
function check(condition, label) {
    if (!condition) {
        failed++;
        console.log('    FAIL: ' + label);
    } else {
        passed++;
    }
}
function toArray(dyn) {
    const out = [];
    for (let i = 0; i < dyn.size(); i++) out.push(dyn.get(i));
    return out;
}

// app.js 的 currentItemIds()（逐字對應）
function currentItemIds(system, state) {
    if (state.sort === 'listing') {
        const all = toArray(system.searchItems(state.search, state.openOnly));
        if (state.order === 'desc') all.reverse();
        return all;
    }
    const field = state.sort === 'price' ? SORT_BY_PRICE : (state.sort === 'bids' ? SORT_BY_BID_COUNT : SORT_BY_END_TIME);
    return toArray(system.sortedSearch(state.search, field, state.order === 'asc', state.openOnly));
}

// 模擬 localStorage
const storage = {};
const save = (system) => { storage['bidding-system:save:v1'] = system.saveToString(); };

console.log('== 網頁流程模擬 ==');

// 1. 首次開啟：載入範例資料
const system = new AuctionSystem();
check(system.loadSampleData().ok, '載入範例資料');
check(system.now() === 60, '範例資料時鐘為第 60 分鐘');

// 2. 商品列表：各種排序與搜尋，結果要等於「排序全部再濾掉不符合」
const keywords = ['', '書', '耳機', '不存在的關鍵字', 'ＡＢＣ'];
for (const keyword of keywords) {
    for (const sort of ['listing', 'price', 'bids', 'end']) {
        for (const order of ['asc', 'desc']) {
            for (const openOnly of [false, true]) {
                const ids = currentItemIds(system, { search: keyword, sort, order, openOnly });
                const matched = new Set(toArray(system.searchItems(keyword, openOnly)));
                check(ids.length === matched.size, '列表筆數 ' + keyword + '/' + sort);
                for (const id of ids) check(matched.has(id), '列表只含符合的商品');
                if (sort !== 'listing') {
                    const field = sort === 'price' ? SORT_BY_PRICE : (sort === 'bids' ? SORT_BY_BID_COUNT : SORT_BY_END_TIME);
                    const expected = toArray(system.sortedItems(field, order === 'asc', openOnly)).filter((id) => matched.has(id));
                    check(expected.join(',') === ids.join(','), '搜尋＋排序等於排序全部再過濾：' + keyword + '/' + sort + '/' + order);
                }
            }
        }
    }
}

// 3. 即將結標側欄：upcomingItems(8) 依結標時間遞增、都是進行中
const upcoming = toArray(system.upcomingItems(8));
check(upcoming.length === 8, '即將結標 8 件（範例資料進行中商品足夠）');
for (let i = 0; i < upcoming.length; i++) {
    check(system.findItem(upcoming[i]).status === ITEM_OPEN, '即將結標都是進行中');
    if (i > 0) check(system.findItem(upcoming[i - 1]).endTime <= system.findItem(upcoming[i]).endTime, '依結標時間遞增');
}

// 4. 賣家刊登一件新商品、買家出價（表單送出）
system.registerUser('web_seller');
system.registerUser('web_a');
system.registerUser('web_b');
const listed = system.listItem('web_seller', '網頁流程測試用腳踏車', '測試', 500, 10, 30);   // 第 90 分鐘結標
check(listed.ok, '刊登');
const itemId = listed.id;
check(toArray(system.searchItems('腳踏車', true)).indexOf(itemId) >= 0, '新商品可被搜尋到');
check(system.placeBid('web_a', itemId, 500).ok, 'a 出價 500');
check(system.placeBid('web_b', itemId, 520).ok, 'b 出價 520');
check(!system.placeBid('web_a', itemId, 521).ok, '加價不足被拒絕（訊息給畫面）');
check(system.highestBid(itemId).amount === 520, '最高價 520');
save(system);

// 5. 離開再回來：從 localStorage 讀檔，畫面資料相同
const restored = new AuctionSystem();
check(restored.loadFromString(storage['bidding-system:save:v1']).ok, '重新整理後讀檔');
check(restored.saveToString() === system.saveToString(), '讀檔後存檔文字相同');
check(restored.highestBid(itemId).amount === 520, '讀檔後最高價仍是 520');

// 6. 撤標：前面時間可撤；進入結標前 N 分鐘就被擋下
system.advanceTime(15);                                             // 第 75 分鐘，剩餘 15 分鐘
const early = system.cancelBid('web_b', itemId);
check(early.ok && early.message.includes('目前最高價為 500 元'), '剩餘 15 分鐘可撤標：' + early.message);
check(system.placeBid('web_b', itemId, 600).ok, 'b 再出價 600');
system.advanceTime(5);                                              // 第 80 分鐘，剩餘剛好 10 分鐘
const locked = system.cancelBid('web_b', itemId);
check(!locked.ok && locked.message.includes('不可撤回出價'), '剩餘 10 分鐘不可撤標：' + locked.message);
check(system.highestBid(itemId).amount === 600, '被擋下後最高價仍是 600');

// 7. 最後一刻出價：結標時間自動延長，畫面（即將結標、商品詳情）要跟著更新
system.advanceTime(7);                                              // 第 87 分鐘，剩餘 3 分鐘
const last = system.placeBid('web_a', itemId, 610);
check(last.ok && last.message.includes('已自動延長結標至第 92 分鐘'), '延長訊息：' + last.message);
check(system.findItem(itemId).endTime === 87 + SOFT_CLOSE_WINDOW, '商品 endTime 更新');
const afterExtend = toArray(system.upcomingItems(0));
for (let i = 1; i < afterExtend.length; i++) {
    const prev = system.findItem(afterExtend[i - 1]);
    const cur = system.findItem(afterExtend[i]);
    check(prev.endTime < cur.endTime || (prev.endTime === cur.endTime && prev.itemId < cur.itemId), '延長後即將結標順序仍正確');
}
check(toArray(system.itemsEndingBetween(92, 92)).indexOf(itemId) >= 0, '範圍查詢以新的結標時間找得到');
check(toArray(system.itemsEndingBetween(90, 91)).indexOf(itemId) < 0, '舊的結標時間不再找得到');
save(system);

// 8. 重新整理：延長後的結標時間要保留；快轉後在延長後的時間結標
const again = new AuctionSystem();
check(again.loadFromString(storage['bidding-system:save:v1']).ok, '延長後讀檔');
check(again.findItem(itemId).endTime === 92, '讀檔後 endTime 仍是 92');
again.advanceTime(3);                                               // 第 90 分鐘：原本的結標時間，現在不結標
check(again.findItem(itemId).status === ITEM_OPEN, '第 90 分鐘仍進行中');
const closed = again.advanceToNextEnd();
check(closed.ok, '跳到下一個結標時間');
let winner = again.findItem(itemId);
// 範例資料還有其他商品會先結標，持續跳到這件結標為止
let guard = 0;
while (winner.status === ITEM_OPEN && guard++ < 50) {
    again.advanceToNextEnd();
    winner = again.findItem(itemId);
}
check(winner.status !== ITEM_OPEN && winner.winner === 'web_a' && winner.finalPrice === 610, '延長後以最高價 610 由 web_a 得標');
check(CANCEL_LOCK_MINUTES === 10 && SOFT_CLOSE_WINDOW === 5, '規則常數');

// 9. 重設為範例資料（按鈕）：回到初始狀態
check(system.loadSampleData().ok, '重設為範例資料');
const fresh = new AuctionSystem();
fresh.loadSampleData();
check(system.saveToString() === fresh.saveToString(), '重設後與全新的範例資料相同');

console.log('');
console.log('JS web-flow tests: ' + passed + '/' + (passed + failed) + ' checks passed');
process.exit(failed === 0 ? 0 : 1);
