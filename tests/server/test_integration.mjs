// tests/server/test_integration.mjs — 本機後端整合測試：啟動真正的 build/auction_server，用 HTTP 把每個 API 打一遍
//
// 涵蓋：(1) 靜態網頁與健康檢查 (2) 每個 API 的成功與錯誤情況（含中文、引號、換行）(3) 與 JS 本機模式逐欄位對照
//       (4) SSE 即時事件 (5) 並行壓力測試（P5） (6) 重啟後資料不變、壞存檔處理（P6） (7) 亂送資料不會當掉、只綁 127.0.0.1
// 執行：node tests/server/test_integration.mjs（make test-server 會先編譯再執行）。請從專案根目錄執行。

import fs from 'node:fs';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { LocalBackend } from '../../web/js/backend/LocalBackend.js';
import { api, makeChecker, openSse, projectRoot, sleep, startServer } from './helpers.mjs';

const { check, finish } = makeChecker('server integration');
const PORT = 18080;
const dataFile = path.join(projectRoot, 'build', 'integration_save.txt');
fs.mkdirSync(path.join(projectRoot, 'build'), { recursive: true });
for (const f of fs.readdirSync(path.join(projectRoot, 'build'))) {
    if (f.startsWith('integration_save.txt')) fs.rmSync(path.join(projectRoot, 'build', f), { force: true });
}

let server = await startServer({ port: PORT, dataFile });
const base = server.base;

// ------------------------------------------------------------------ 1. 靜態網頁與健康檢查
console.log('== 靜態網頁與健康檢查 ==');
{
    const health = await api(base, 'GET', '/api/health');
    check(health.status === 200 && health.data.ok === true && health.data.mode === 'cpp-backend' && health.data.locking === true, '/api/health：' + health.text);
    const page = await fetch(base + '/');
    const html = await page.text();
    check(page.status === 200 && page.headers.get('content-type').startsWith('text/html') && html.includes('二手交易競標平台'), '首頁由後端提供');
    check(page.headers.get('cache-control') === 'no-store', '靜態檔不被瀏覽器快取（改程式後重新整理就生效）');
    for (const file of ['app.js', 'style.css', 'js/core/AuctionSystem.js', 'js/backend/RemoteBackend.js']) {
        const r = await fetch(base + '/' + file);
        check(r.status === 200, '靜態檔 ' + file);
    }
    check((await fetch(base + '/app.js')).headers.get('content-type').includes('javascript'), 'app.js 的 Content-Type 是 JavaScript（ES module 需要）');
    check((await fetch(base + '/nope.html')).status === 404, '不存在的檔案 404');
    check((await fetch(base + '/../Makefile')).status === 404, '不能用 .. 跳出 web/ 資料夾');
    check((await fetch(base + '/%2e%2e/Makefile')).status === 404, '編碼後的 .. 也不行');
}

// ------------------------------------------------------------------ 2. 各 API
console.log('== API 成功與錯誤 ==');
{
    const state = await api(base, 'GET', '/api/state');
    check(state.status === 200 && state.data.users.length === 5 && state.data.itemCount === 20 && state.data.now === 60, 'state');
    check(typeof state.data.version === 'number', 'state.version');

    const reg = await api(base, 'POST', '/api/users', { name: '王小明"\\測試' });
    check(reg.status === 200 && reg.data.name === '王小明"\\測試', '註冊含引號與反斜線的中文名稱：' + reg.text);
    const page = await api(base, 'GET', '/api/users/' + encodeURIComponent('王小明"\\測試'));
    check(page.status === 200 && page.data.username === '王小明"\\測試', 'URL 編碼的中文使用者名稱可查（伺服器正確解碼）');
    check((await api(base, 'POST', '/api/users', { name: '王小明"\\測試' })).status === 400, '重複註冊 400');
    check((await api(base, 'GET', '/api/users/' + encodeURIComponent('沒這個人'))).status === 404, '不存在的使用者 404');

    const nl = '第一行\n第二行\t含 "引號" 與 emoji 😀';
    const created = await api(base, 'POST', '/api/items', { seller: 'alice', title: '標題' + nl, description: nl, startPrice: 100, minIncrement: 10, durationMinutes: 600 });
    check(created.status === 200 && created.data.id === 21, '刊登含換行與 emoji 的商品：' + created.text);
    const got = await api(base, 'GET', '/api/items/21');
    check(got.data.item.title === '標題' + nl && got.data.item.description === nl, '換行、引號、emoji 完整往返');
    check(got.data.item.seller === 'alice' && got.data.item.status === 'open' && got.data.item.top === null, '商品欄位');

    const b1 = await api(base, 'POST', '/api/items/21/bids', { bidder: 'bob', amount: 100 }, { 'X-Client-Id': 'tab-b' });
    check(b1.status === 200 && b1.data.ok && b1.data.extended === false && b1.data.now === 60, '出價成功');
    const low = await api(base, 'POST', '/api/items/21/bids', { bidder: 'carol', amount: 101 });
    check(low.status === 400 && low.data.ok === false && low.data.message.includes('出價太低'), '加價不足 400 + 中文訊息：' + (low.data && low.data.message));
    check((await api(base, 'POST', '/api/items/21/bids', { bidder: 'alice', amount: 999 })).status === 400, '賣家不能出價');
    check((await api(base, 'POST', '/api/items/21/bids', { bidder: 'ghost', amount: 999 })).status === 400, '不存在的出價者');
    check((await api(base, 'POST', '/api/items/9999/bids', { bidder: 'bob', amount: 999 })).status === 400, '不存在的商品出價 400（核心訊息）');
    check((await api(base, 'POST', '/api/items/21/bids', { bidder: 'bob', amount: '999' })).status === 400, '金額是字串 400');
    check((await api(base, 'POST', '/api/items/21/bids', { bidder: 'bob', amount: 99.5 })).status === 400, '金額是小數 400');
    check((await api(base, 'POST', '/api/items/21/bids', { bidder: 'bob' })).data.message.includes('缺少欄位'), '缺欄位的訊息');
    check((await api(base, 'POST', '/api/items/21/bids', '{壞掉的 json')).data.message.includes('不是合法的 JSON'), '壞 JSON 的訊息');
    check((await api(base, 'POST', '/api/items/21/bids', '[1]')).status === 400, 'JSON 不是物件 400');
    check((await api(base, 'GET', '/api/items/abc')).status === 404, '商品 ID 不是數字 404');
    check((await api(base, 'GET', '/api/items/99999999999999999999')).status === 404, '商品 ID 太大 404');
    check((await api(base, 'GET', '/api/items/21/bids')).status === 405, '商品出價路徑用 GET 405');
    check((await api(base, 'DELETE', '/api/items/21')).status === 405, 'DELETE 405');
    check((await api(base, 'GET', '/api/nothing')).status === 404, '未知 API 404');

    const hist = await api(base, 'GET', '/api/items/21');
    check(hist.data.history.length === 1 && hist.data.item.currentPrice === 100 && hist.data.item.minNextBid === 110, '歷史與價格');
    const cancel = await api(base, 'POST', '/api/items/21/cancel', { bidder: 'bob' });
    check(cancel.status === 200 && cancel.data.ok, '撤標成功');
    check((await api(base, 'POST', '/api/items/21/cancel', { bidder: 'bob' })).status === 400, '沒有可撤的出價 400');

    const sorted = await api(base, 'GET', '/api/items?sort=price&order=desc&openOnly=1');
    check(sorted.status === 200 && sorted.data.items.length === 19 && sorted.data.items.every((it, i, a) => i === 0 || a[i - 1].currentPrice >= it.currentPrice), '排序＋只看進行中');
    const kw = await api(base, 'GET', '/api/items?q=' + encodeURIComponent('耳機'));
    check(kw.data.items.length >= 1 && kw.data.items.every((it) => it.title.includes('耳機')), '中文關鍵字搜尋（URL 編碼）');
    check((await api(base, 'GET', '/api/items?sort=zzz')).status === 400, '不合法 sort');
    check((await api(base, 'GET', '/api/upcoming?limit=3')).data.items.length === 3, '即將結標 limit=3');
    check((await api(base, 'GET', '/api/upcoming?limit=abc')).status === 400, 'limit 不是整數 400');
    const range = await api(base, 'GET', '/api/range?t1=0&t2=200');
    check(range.status === 200 && range.data.items.every((it) => it.endTime >= 0 && it.endTime <= 200), '範圍查詢');
    check((await api(base, 'GET', '/api/range?t1=0')).status === 400, '範圍缺參數 400');

    const adv = await api(base, 'POST', '/api/clock/advance', { minutes: 100 });
    check(adv.status === 200 && adv.data.now === 160 && adv.data.closed.length >= 1 && 'winner' in adv.data.closed[0], '快轉結標，回傳結標清單');
    check((await api(base, 'POST', '/api/clock/advance', { minutes: -5 })).status === 400, '負的分鐘數 400');
    const nxt = await api(base, 'POST', '/api/clock/next');
    check(nxt.status === 200 && nxt.data.now > 160, '跳到下一個結標');

    const save = await api(base, 'GET', '/api/save');
    check(save.status === 200 && save.text.startsWith('AUCTION_V1'), '/api/save 回傳存檔文字');
    check((await fetch(base + '/api/save')).headers.get('content-type').startsWith('text/plain'), '/api/save 是 text/plain');
    const ds = await api(base, 'GET', '/api/ds');
    check(ds.status === 200 && ds.data.source === 'cpp' && ds.data.heaps.length === 21, '/api/ds 快照');
    const loadBad = await api(base, 'POST', '/api/load', '壞掉的存檔');
    check(loadBad.status === 400 && loadBad.data.ok === false, '讀壞存檔 400');
    check((await api(base, 'GET', '/api/save')).text === save.text, '讀壞存檔不破壞現有資料');
    const loadOk = await api(base, 'POST', '/api/load', save.text);
    check(loadOk.status === 200, '讀回存檔');
    check((await api(base, 'GET', '/api/save')).text === save.text, '讀檔後存檔相同');
    const reset = await api(base, 'POST', '/api/reset-sample');
    check(reset.status === 200 && (await api(base, 'GET', '/api/state')).data.now === 60, '重設範例資料');
}

// ------------------------------------------------------------------ 3. 與 JS 本機模式逐欄位對照
console.log('== 與 JS 本機模式對照 ==');
{
    // 兩邊從範例資料開始，做同一串操作；每一步的回應（去掉 serverMs / version / status）必須完全相同
    await api(base, 'POST', '/api/reset-sample');
    const local = new LocalBackend({ storage: null });
    await local.init();
    const strip = (obj) => {
        const copy = JSON.parse(JSON.stringify(obj));
        const walk = (o) => {
            if (Array.isArray(o)) o.forEach(walk);
            else if (o && typeof o === 'object') {
                delete o.serverMs; delete o.version; delete o.status; delete o.source; delete o.networkError;
                Object.values(o).forEach(walk);
            }
        };
        walk(copy);
        return copy;
    };
    const same = (a, b, label) => {
        const x = JSON.stringify(strip(a));
        const y = JSON.stringify(strip(b));
        check(x === y, '對照：' + label + (x === y ? '' : '\n      C++ ：' + x.slice(0, 300) + '\n      JS  ：' + y.slice(0, 300)));
    };
    const post = async (route, body) => (await api(base, 'POST', route, body)).data;
    const get = async (route) => (await api(base, 'GET', route)).data;

    same(await get('/api/state'), await local.state(), 'state');
    same(await get('/api/items'), await local.listItems({}), 'items（刊登順序）');
    for (const [sort, order, openOnly, q] of [['price', 'desc', true, ''], ['bids', 'asc', false, ''], ['end', 'asc', true, '書'], ['listing', 'desc', false, '耳機'], ['price', 'asc', false, '不存在']]) {
        same(await get('/api/items?sort=' + sort + '&order=' + order + '&openOnly=' + (openOnly ? 1 : 0) + '&q=' + encodeURIComponent(q)),
            await local.listItems({ sort, order, openOnly, q }), 'items ' + sort + '/' + order + '/' + q);
    }
    for (let id = 1; id <= 20; id++) same(await get('/api/items/' + id), await local.getItem(id), 'item #' + id);
    same(await get('/api/items/77'), await local.getItem(77), '找不到商品的錯誤訊息');
    same(await get('/api/users/bob'), await local.userPage('bob'), 'user bob');
    same(await get('/api/users/zzz'), await local.userPage('zzz'), '找不到使用者的錯誤訊息');
    same(await get('/api/upcoming?limit=8'), await local.upcoming(8), 'upcoming');
    same(await get('/api/range?t1=50&t2=150'), await local.range(50, 150), 'range');

    same(await post('/api/users', { name: '對照者' }), await local.registerUser('對照者'), '註冊');
    same(await post('/api/users', { name: '對照者' }), await local.registerUser('對照者'), '重複註冊錯誤訊息');
    same(await post('/api/items', { seller: '對照者', title: '對照商品', description: '說明', startPrice: 50, minIncrement: 5, durationMinutes: 90 }),
        await local.createItem({ seller: '對照者', title: '對照商品', description: '說明', startPrice: 50, minIncrement: 5, durationMinutes: 90 }), '刊登');
    same(await post('/api/items/21/bids', { bidder: 'alice', amount: 50 }), await local.placeBid({ itemId: 21, bidder: 'alice', amount: 50 }), '出價');
    same(await post('/api/items/21/bids', { bidder: 'bob', amount: 52 }), await local.placeBid({ itemId: 21, bidder: 'bob', amount: 52 }), '加價不足的錯誤訊息');
    same(await post('/api/items/21/bids', { bidder: 'bob', amount: 55 }), await local.placeBid({ itemId: 21, bidder: 'bob', amount: 55 }), '出價 2');
    same(await post('/api/items/21/cancel', { bidder: 'bob' }), await local.cancelBid({ itemId: 21, bidder: 'bob' }), '撤標');
    same(await post('/api/items/21/cancel', { bidder: 'bob' }), await local.cancelBid({ itemId: 21, bidder: 'bob' }), '撤標錯誤訊息');
    same(await post('/api/clock/advance', { minutes: 60 }), await local.advance(60), '快轉 60');
    same(await post('/api/items/21/cancel', { bidder: 'alice' }), await local.cancelBid({ itemId: 21, bidder: 'alice' }), '結標前 10 分鐘內不可撤標');
    same(await post('/api/clock/advance', { minutes: 25 }), await local.advance(25), '快轉到剩 5 分鐘內');
    same(await post('/api/items/21/bids', { bidder: 'bob', amount: 70 }), await local.placeBid({ itemId: 21, bidder: 'bob', amount: 70 }), '最後一刻出價（延長結標）');
    same(await post('/api/clock/next'), await local.advanceNext(), '跳到下一個結標');
    same(await get('/api/state'), await local.state(), '操作後 state');
    check((await api(base, 'GET', '/api/save')).text === (await local.saveText()).text, '操作後存檔文字逐字相同（C++ 與 JS 核心行為一致）');
    const dsC = await get('/api/ds');
    const dsJ = await local.ds();
    same(dsC, dsJ, '資料結構快照（雜湊表、AVL 樹、堆積）');
    check(dsC.itemTable.loadFactor === dsJ.itemTable.loadFactor, 'loadFactor 相同');
}

// ------------------------------------------------------------------ 4. SSE
console.log('== SSE 即時事件 ==');
{
    await api(base, 'POST', '/api/reset-sample');
    const sse = await openSse(base, 'viewer');
    check(sse.status === 200 && sse.contentType.startsWith('text/event-stream'), 'SSE Content-Type：' + sse.contentType);
    const hello = await sse.waitFor((e) => e.type === 'hello', 2000);
    check(hello !== null && typeof hello.version === 'number', '連線後收到 hello（含目前版本）');
    const before = sse.events.length;
    const bid = await api(base, 'POST', '/api/items/6/bids', { bidder: 'alice', amount: 5000 }, { 'X-Client-Id': 'tab-a' });
    check(bid.status === 200, 'alice 出價：' + bid.text);
    const ev = await sse.waitFor((e) => e.type === 'bid' && e.itemId === 6, 2000);
    check(ev !== null && ev.actor === 'alice' && ev.origin === 'tab-a' && ev.version === bid.data.version && ev.summary.includes('出價 5,000'), 'bid 事件內容：' + JSON.stringify(ev));
    await api(base, 'POST', '/api/items/6/bids', { bidder: 'bob', amount: 1 });           // 失敗：不該有事件
    await api(base, 'GET', '/api/state');                                                 // 讀取：不該有事件
    await api(base, 'POST', '/api/items/6/cancel', { bidder: 'alice' });
    const ev2 = await sse.waitFor((e) => e.type === 'cancel', 2000);
    check(ev2 !== null && ev2.itemId === 6, 'cancel 事件');
    await api(base, 'POST', '/api/clock/advance', { minutes: 1 });
    check(await sse.waitFor((e) => e.type === 'clock', 2000) !== null, 'clock 事件');
    await api(base, 'POST', '/api/users', { name: 'sse新人' });
    check(await sse.waitFor((e) => e.type === 'register', 2000) !== null, 'register 事件');
    await api(base, 'POST', '/api/reset-sample');
    check(await sse.waitFor((e) => e.type === 'reset', 2000) !== null, 'reset 事件');
    await sleep(100);
    const mutating = sse.events.filter((e) => e.type !== 'hello');
    check(mutating.length === 5 && sse.events.length - before === 5, '只有成功的變更才廣播：共 ' + mutating.length + ' 件');
    for (let i = 1; i < mutating.length; i++) check(mutating[i].version > mutating[i - 1].version, '事件的 version 遞增');

    // 多個訂閱者都收得到；斷線後伺服器仍正常，也不會因為已斷線的訂閱者卡住
    const others = [];
    for (let i = 0; i < 5; i++) others.push(await openSse(base, 'o' + i));
    await api(base, 'POST', '/api/clock/advance', { minutes: 1 });
    for (const o of others) check(await o.waitFor((e) => e.type === 'clock', 2000) !== null, '每個訂閱者都收到事件');
    for (const o of others) o.close();
    sse.close();
    await sleep(300);
    for (let i = 0; i < 5; i++) await api(base, 'POST', '/api/clock/advance', { minutes: 1 });
    const t0 = Date.now();
    check((await api(base, 'GET', '/api/health')).status === 200 && Date.now() - t0 < 500, '訂閱者全部斷線後伺服器仍快速回應');
    // 反覆連線／斷線不會把執行緒用光
    for (let i = 0; i < 60; i++) {
        const s = await openSse(base, 'churn');
        await s.waitFor((e) => e.type === 'hello', 1000);
        s.close();
    }
    const t1 = Date.now();
    check((await api(base, 'GET', '/api/state')).status === 200 && Date.now() - t1 < 1000, '連線／斷線 60 次後仍正常');
}

// ------------------------------------------------------------------ 5. 並行壓力（P5）
console.log('== 並行壓力測試 ==');
const stressReport = {};
{
    await api(base, 'POST', '/api/reset-sample');
    const WORKERS = 20, ROUNDS = 200;
    const names = [];
    for (let i = 0; i < WORKERS; i++) {
        const name = '壓測' + i;
        names.push(name);
        await api(base, 'POST', '/api/users', { name });
    }
    const made = await api(base, 'POST', '/api/items', { seller: 'alice', title: '壓力測試商品', description: '', startPrice: 100, minIncrement: 7, durationMinutes: 1000000 });
    const id = made.data.id;

    // 階段 A：只出價。每個工人先讀最低價，再用「最低價 + 0~2」出價，所以會彼此搶；失敗是正常的（出價太低）
    const t0 = Date.now();
    let ok = 0, rejected = 0, bad = 0;
    const okIds = new Set();
    let duplicateIds = 0;
    await Promise.all(names.map(async (name, w) => {
        for (let i = 0; i < ROUNDS; i++) {
            const item = (await api(base, 'GET', '/api/items/' + id)).data.item;
            const r = await api(base, 'POST', '/api/items/' + id + '/bids', { bidder: name, amount: item.minNextBid + ((i + w) % 3) });
            if (r.status === 200) { ok++; if (okIds.has(r.data.id)) duplicateIds++; okIds.add(r.data.id); }
            else if (r.status === 400 && r.data && r.data.ok === false) rejected++;
            else bad++;
        }
    }));
    const elapsedA = Date.now() - t0;
    const detail = (await api(base, 'GET', '/api/items/' + id)).data;
    const history = detail.history.slice().reverse();               // 由舊到新
    let monotonic = true;
    for (let i = 1; i < history.length; i++) if (history[i].amount < history[i - 1].amount + 7) monotonic = false;
    check(bad === 0, '階段 A：沒有 5xx 或格式錯誤（異常回應 ' + bad + ' 次）');
    check(duplicateIds === 0, '階段 A：每筆成功出價的編號都不重複');
    check(history.length === ok, '階段 A：出價歷史筆數 = 成功出價次數（' + history.length + ' / ' + ok + '）');
    check(monotonic, '階段 A：每筆成功出價都 ≥ 前一個最高價 + 最小加價（7）');
    check(detail.item.top.amount === Math.max(...history.map((h) => h.amount)) && detail.item.top.amount === history[history.length - 1].amount, '階段 A：最高價 = 所有成功出價的最大值');
    Object.assign(stressReport, { aRequests: WORKERS * ROUNDS * 2, aOk: ok, aRejected: rejected, aMs: elapsedA });

    // 階段 B：出價與撤標混著打（同一件商品）
    await api(base, 'POST', '/api/reset-sample');
    for (const name of names) await api(base, 'POST', '/api/users', { name });
    const made2 = await api(base, 'POST', '/api/items', { seller: 'alice', title: '壓力測試商品 B', description: '', startPrice: 100, minIncrement: 3, durationMinutes: 1000000 });
    const id2 = made2.data.id;
    const t1 = Date.now();
    let bidsOk = 0, cancelsOk = 0, bad2 = 0, rejected2 = 0;
    await Promise.all(names.map(async (name, w) => {
        for (let i = 0; i < ROUNDS; i++) {
            if ((i + w) % 4 === 3) {
                const r = await api(base, 'POST', '/api/items/' + id2 + '/cancel', { bidder: name });
                if (r.status === 200) cancelsOk++; else if (r.status === 400) rejected2++; else bad2++;
            } else {
                const item = (await api(base, 'GET', '/api/items/' + id2)).data.item;
                const r = await api(base, 'POST', '/api/items/' + id2 + '/bids', { bidder: name, amount: item.minNextBid + (i % 2) });
                if (r.status === 200) bidsOk++; else if (r.status === 400) rejected2++; else bad2++;
            }
        }
    }));
    const elapsedB = Date.now() - t1;
    const d2 = (await api(base, 'GET', '/api/items/' + id2)).data;
    const active = d2.history.filter((h) => h.active);
    check(bad2 === 0, '階段 B：沒有 5xx 或格式錯誤（異常回應 ' + bad2 + ' 次）');
    check(d2.history.length === bidsOk, '階段 B：出價歷史筆數 = 成功出價次數（' + d2.history.length + ' / ' + bidsOk + '）');
    check(d2.history.length - active.length === cancelsOk, '階段 B：已撤標筆數 = 成功撤標次數（' + (d2.history.length - active.length) + ' / ' + cancelsOk + '）');
    const expectedTop = active.length === 0 ? null : Math.max(...active.map((h) => h.amount));
    check((d2.item.top === null ? null : d2.item.top.amount) === expectedTop, '階段 B：最高價 = 所有「未撤標」出價的最大值');
    check(d2.item.bidCount === active.length, '階段 B：堆積筆數 = 未撤標出價數');
    // 結構完整性：存檔文字能被重新讀回（索引與資料一致）
    const dump = (await api(base, 'GET', '/api/save')).text;
    const verify = new LocalBackend({ storage: null });
    check((await verify.loadText(dump)).ok && (await verify.saveText()).text === dump, '壓測後的存檔可被 JS 核心重播且逐字相同（資料結構沒有被並行破壞）');
    Object.assign(stressReport, { bBids: bidsOk, bCancels: cancelsOk, bRejected: rejected2, bMs: elapsedB });
    check((await api(base, 'GET', '/api/health')).status === 200 && server.isAlive(), '壓測後伺服器仍正常');
    console.log('    壓測數據：階段 A ' + WORKERS + '×' + ROUNDS + ' 次出價（另有同數量的讀取）→ 成功 ' + ok + '、被拒 ' + rejected + '，耗時 ' + elapsedA + ' ms；' +
        '階段 B 出價 ' + bidsOk + ' 成功、撤標 ' + cancelsOk + ' 成功，耗時 ' + elapsedB + ' ms');
}

// ------------------------------------------------------------------ 6. 持久化（P6）
console.log('== 存檔與重啟 ==');
{
    await api(base, 'POST', '/api/reset-sample');
    await api(base, 'POST', '/api/users', { name: '持久者' });
    await api(base, 'POST', '/api/items/3/bids', { bidder: '持久者', amount: 900 });
    await api(base, 'POST', '/api/clock/advance', { minutes: 7 });
    await api(base, 'POST', '/api/items/3/bids', { bidder: 'carol', amount: 1000 });
    const beforeSave = (await api(base, 'GET', '/api/save')).text;
    const beforeState = (await api(base, 'GET', '/api/state')).data;
    check(fs.readFileSync(dataFile, 'utf8') === beforeSave, '每次操作後存檔檔案與 /api/save 一致');
    check(!fs.existsSync(dataFile + '.tmp'), '沒有殘留的 .tmp 暫存檔');
    await server.stop();
    server = await startServer({ port: PORT, dataFile });
    const afterSave = (await api(server.base, 'GET', '/api/save')).text;
    check(afterSave === beforeSave, '重啟後資料逐字相同');
    const afterState = (await api(server.base, 'GET', '/api/state')).data;
    check(afterState.now === beforeState.now && afterState.users.join() === beforeState.users.join(), '重啟後使用者與時鐘相同');
    check(server.output().includes('已從存檔還原'), '啟動訊息：還原存檔');

    // 壞存檔：不覆蓋，改名保留，改載範例資料
    await server.stop();
    fs.writeFileSync(dataFile, 'AUCTION_V1\nnow|這不是數字\n', 'utf8');
    server = await startServer({ port: PORT, dataFile });
    check((await api(server.base, 'GET', '/api/state')).data.now === 60, '壞存檔 → 載入範例資料');
    const broken = fs.readdirSync(path.join(projectRoot, 'build')).filter((f) => f.startsWith('integration_save.txt.broken-'));
    check(broken.length === 1 && fs.readFileSync(path.join(projectRoot, 'build', broken[0]), 'utf8').includes('這不是數字'), '壞存檔被改名保留：' + broken.join());
    check(server.output().includes('存檔格式錯誤'), '啟動訊息：存檔格式錯誤');
    for (const f of broken) fs.rmSync(path.join(projectRoot, 'build', f), { force: true });

    // 存檔檔案不存在 → 載入範例資料並建立檔案
    await server.stop();
    fs.rmSync(dataFile, { force: true });
    server = await startServer({ port: PORT, dataFile });
    check(fs.existsSync(dataFile) && (await api(server.base, 'GET', '/api/state')).data.itemCount === 20, '沒有存檔 → 範例資料，並立刻建立存檔');
}

// ------------------------------------------------------------------ 7. 亂送資料、只綁本機
console.log('== 惡意／錯誤輸入 ==');
{
    const b = server.base;
    const junk = [
        ['POST', '/api/users', ''], ['POST', '/api/users', 'null'], ['POST', '/api/users', '{"name":null}'], ['POST', '/api/users', '{"name":"a|b"}'],
        ['POST', '/api/users', '{"name":"\\ud800"}'], ['POST', '/api/users', '{"name":"' + 'x'.repeat(100000) + '"}'],
        ['POST', '/api/items', '{"seller":"alice","title":"t","startPrice":99999999999999999999,"minIncrement":1,"durationMinutes":1}'],
        ['POST', '/api/items', '{"seller":"alice","title":"t","startPrice":1,"minIncrement":1,"durationMinutes":9223372036854775807}'],
        ['POST', '/api/items/1/bids', '{"bidder":"bob","amount":-5}'], ['POST', '/api/items/0/bids', '{"bidder":"bob","amount":5}'],
        ['POST', '/api/clock/advance', '{"minutes":9223372036854775807}'], ['POST', '/api/clock/advance', '{"minutes":1e999}'],
        ['POST', '/api/load', ''], ['POST', '/api/load', '{"text":5}'], ['POST', '/api/load', 'AUCTION_V1\n'.repeat(1000)],
        ['GET', '/api/items?q=%FF%FE', undefined], ['GET', '/api/items?q=%00', undefined], ['GET', '/api/users/%FF', undefined],
        ['GET', '/api/items/-1', undefined], ['GET', '/api/items/1.5', undefined], ['GET', '/api/range?t1=a&t2=b', undefined],
        ['GET', '/api/upcoming?limit=99999999999999999999', undefined], ['PUT', '/api/state', ''], ['DELETE', '/api/save', undefined],
        ['POST', '/api/' + 'a/'.repeat(2000), '{}'],
    ];
    let serverErrors = 0;
    for (const [method, route, body] of junk) {
        try {
            const r = await fetch(b + route, { method, body: body === undefined ? undefined : body, headers: { 'Content-Type': 'application/json' } });
            await r.text();
            if (r.status >= 500) { serverErrors++; console.log('    5xx：' + method + ' ' + route.slice(0, 60) + ' → ' + r.status); }
        } catch (e) {
            serverErrors++;
            console.log('    連線錯誤：' + method + ' ' + route.slice(0, 60) + ' → ' + e.message);
        }
    }
    check(serverErrors === 0, '亂送的 ' + junk.length + ' 種請求都不會 5xx、也不會讓連線中斷');
    check((await api(b, 'GET', '/api/health')).status === 200 && server.isAlive(), '亂送之後伺服器仍正常');
    // 讀到一半就斷線的請求（宣告很長的 body 卻不送完）
    await new Promise((resolve) => {
        const sock = net.connect(PORT, '127.0.0.1', () => {
            sock.write('POST /api/users HTTP/1.1\r\nHost: x\r\nContent-Length: 100000\r\n\r\n{"name":"abc');
            setTimeout(() => { sock.destroy(); resolve(); }, 200);
        });
        sock.on('error', () => resolve());
    });
    check((await api(b, 'GET', '/api/health')).status === 200, '讀到一半就斷線的請求不影響伺服器');

    // 只綁 127.0.0.1：用本機的區網位址連應該被拒絕
    const lan = [];
    for (const list of Object.values(os.networkInterfaces())) {
        for (const addr of list || []) if (addr.family === 'IPv4' && !addr.internal) lan.push(addr.address);
    }
    let reachable = 0;
    for (const addr of lan) {
        try {
            const ctl = new AbortController();
            setTimeout(() => ctl.abort(), 1500);
            const r = await fetch('http://' + addr + ':' + PORT + '/api/health', { signal: ctl.signal });
            if (r.ok) reachable++;
        } catch (e) { /* 預期：被拒絕或逾時 */ }
    }
    check(reachable === 0, '用區網位址（' + (lan.join(', ') || '本機沒有區網位址') + '）連不到後端：只綁 127.0.0.1');
    check(server.output().includes('只監聽本機'), '啟動訊息說明只監聽本機');
}

await server.stop();
fs.rmSync(dataFile, { force: true });
fs.writeFileSync(path.join(projectRoot, 'build', 'stress_report.json'), JSON.stringify(stressReport, null, 2));
process.exit(finish());
