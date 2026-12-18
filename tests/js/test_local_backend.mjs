// tests/js/test_local_backend.mjs — 前端「雙模式」後端介面的測試（不需要瀏覽器）
//
// 驗證：
//   (1) LocalBackend（瀏覽器內模式）每個方法的回傳欄位、錯誤訊息、存檔往返
//   (2) RemoteBackend 把介面對應成正確的 HTTP 請求（用假的 fetch），4xx／斷線／格式錯誤都不丟例外
//   (3) 啟動選擇：連得上 C++ 後端才用後端模式；GitHub Pages（/api/health 回 404）、逾時、格式不符、?mode=local 一律用本機模式
//   (4) SSE 訂閱與輪詢備援（用假的 EventSource）
// 執行：node tests/js/test_local_backend.mjs（make test-js 會一起執行）。請從專案根目錄執行。

import { LocalBackend } from '../../web/js/backend/LocalBackend.js';
import { RemoteBackend } from '../../web/js/backend/RemoteBackend.js';
import { chooseBackend, probeBackend } from '../../web/js/backend/index.js';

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
function memoryStorage() {
    const data = {};
    return { getItem: (k) => (k in data ? data[k] : null), setItem: (k, v) => { data[k] = String(v); }, data };
}

console.log('== LocalBackend ==');
{
    const storage = memoryStorage();
    const b = new LocalBackend({ storage });
    check(b.mode === 'local', 'mode = local');
    const init = await b.init();
    check(init.ok && init.message === null, '第一次啟動載入範例資料');
    check(storage.data['bidding-system:save:v1'].startsWith('AUCTION_V1'), '啟動後存進 localStorage');

    const st = await b.state();
    check(st.ok && st.users.length === 5 && st.itemCount === 20 && st.openCount === 18 && st.now === 60, 'state 欄位：' + JSON.stringify(st));
    check(typeof st.version === 'number' && typeof st.serverMs === 'undefined', 'state 有 version');

    const list = await b.listItems({ q: '', sort: 'price', order: 'desc', openOnly: true });
    check(list.ok && list.items.length === 18 && typeof list.serverMs === 'number', '列表 18 件進行中');
    for (let i = 1; i < list.items.length; i++) check(list.items[i - 1].currentPrice >= list.items[i].currentPrice, '依價格遞減');
    const item = list.items[0];
    for (const key of ['itemId', 'title', 'seller', 'description', 'startPrice', 'minIncrement', 'endTime', 'status', 'winner', 'finalPrice',
        'currentPrice', 'minNextBid', 'bidCount', 'historyCount', 'top']) {
        check(key in item, '商品有欄位 ' + key);
    }
    check(item.status === 'open', 'status = open');
    check((await b.listItems({ sort: 'x' })).ok === false, '不合法 sort 被拒絕');
    check((await b.listItems({ order: 'x' })).message.includes('asc'), '不合法 order 被拒絕');
    const searched = await b.listItems({ q: '  書  ', sort: 'listing' });
    check(searched.ok && searched.items.length >= 1 && searched.items.every((i) => i.title.includes('書')), '搜尋「書」（前後空白會去掉）');

    const detail = await b.getItem(1);
    check(detail.ok && detail.item.status === 'closed' && detail.item.winner === 'bob' && detail.history.length === 3, '商品 #1 已結標');
    check(detail.history.every((h) => 'bidId' in h && 'active' in h), '出價歷史欄位');
    const missing = await b.getItem(9999);
    check(!missing.ok && missing.status === 404 && missing.message === '找不到商品 #9999', '找不到商品：' + missing.message);

    const reg = await b.registerUser('  小明  ');
    check(reg.ok && reg.name === '小明', '註冊會 trim');
    check(!(await b.registerUser('小明')).ok, '重複註冊被拒絕');
    check(!(await b.registerUser('   ')).ok, '空白名稱被拒絕');

    const created = await b.createItem({ seller: '小明', title: ' 測試商品 ', description: ' d ', startPrice: 100, minIncrement: 10, durationMinutes: 120 });
    check(created.ok && created.id === 21, '刊登 → #21');
    check((await b.getItem(21)).item.title === '測試商品', '標題會 trim');
    check(!(await b.createItem({ seller: '小明', title: 't', startPrice: 1.5, minIncrement: 1, durationMinutes: 5 })).ok, '小數起標價被拒絕');
    check(!(await b.createItem({ seller: 'ghost', title: 't', startPrice: 1, minIncrement: 1, durationMinutes: 5 })).ok, '不存在的賣家被拒絕');

    const bid1 = await b.placeBid({ itemId: 21, bidder: 'bob', amount: 100 });
    check(bid1.ok && bid1.extended === false, 'bob 出價 100');
    const low = await b.placeBid({ itemId: 21, bidder: 'carol', amount: 105 });
    check(!low.ok && low.message.includes('出價太低'), '加價不足：' + low.message);
    check((await b.placeBid({ itemId: 21, bidder: 'carol', amount: 110 })).ok, 'carol 出價 110');
    check(!(await b.placeBid({ itemId: 21, bidder: 'carol', amount: '110' })).ok, '金額不是數字被拒絕');
    const d2 = await b.getItem(21);
    check(d2.item.currentPrice === 110 && d2.item.minNextBid === 120 && d2.item.bidCount === 2 && d2.history.length === 2, '出價後商品狀態');
    check(d2.item.top.bidder === 'carol', '最高者 carol');
    check((await b.cancelBid({ itemId: 21, bidder: 'carol' })).ok, 'carol 撤標');
    check(!(await b.cancelBid({ itemId: 21, bidder: 'carol' })).ok, '沒有可撤的出價');
    check((await b.getItem(21)).item.currentPrice === 100, '撤標後回到 100');

    const page = await b.userPage('bob');
    check(page.ok && page.selling.length > 0 && page.bidding.length > 0 && page.won.length > 0, 'bob 的頁面');
    check((await b.userPage('nobody')).status === 404, '不存在使用者 404');

    const up = await b.upcoming(8);
    check(up.ok && up.items.length === 8 && up.items.every((i) => i.status === 'open'), '即將結標 8 件');
    check(!(await b.upcoming(-1)).ok, 'limit 不合法');
    const rg = await b.range(0, 200);
    check(rg.ok && rg.items.every((i) => i.endTime >= 0 && i.endTime <= 200), '範圍查詢');
    check(!(await b.range('a', 1)).ok, '範圍參數不合法');

    const adv = await b.advance(112);
    check(adv.ok && adv.now === 172 && Array.isArray(adv.closed), '快轉 112 分鐘');
    const locked = await b.cancelBid({ itemId: 21, bidder: 'bob' });
    check(!locked.ok && locked.message.includes('不可撤回出價'), '結標前 10 分鐘不可撤標');
    await b.advance(6);
    const ext = await b.placeBid({ itemId: 21, bidder: 'carol', amount: 110 });
    check(ext.ok && ext.extended === true, '最後一刻出價延長結標');
    check((await b.getItem(21)).item.endTime === 183, '結標時間延長為 183');
    const next = await b.advanceNext();
    check(next.ok && next.closed.length >= 1, '跳到下一個結標');
    check(!(await b.advance(0)).ok, '快轉 0 分鐘被拒絕');

    const saved = await b.saveText();
    check(saved.ok && saved.text.startsWith('AUCTION_V1'), 'saveText');
    check(storage.data['bidding-system:save:v1'] === saved.text, 'localStorage 與 saveText 一致');
    await b.resetSample();
    check((await b.state()).now === 60, '重設範例資料');
    check((await b.loadText(saved.text)).ok, 'loadText');
    check((await b.saveText()).text === saved.text, '讀檔後存檔文字相同');
    check(!(await b.loadText('完全不是存檔')).ok, '壞存檔被拒絕');
    check((await b.saveText()).text === saved.text, '壞存檔不破壞現有資料');

    // 重新整理（同一個 storage 建新的 backend）資料還在
    const again = new LocalBackend({ storage });
    await again.init();
    check((await again.saveText()).text === saved.text, '重新開啟後資料還在');
    // 壞掉的 localStorage 存檔：重設為範例資料並回報訊息
    storage.data['bidding-system:save:v1'] = '壞掉的存檔';
    const broken = new LocalBackend({ storage });
    const brokenInit = await broken.init();
    check(brokenInit.ok && /無法讀取/.test(brokenInit.message), '壞存檔啟動訊息：' + brokenInit.message);
    check((await broken.state()).now === 60, '壞存檔後改用範例資料');

    // 資料結構快照
    const ds = await new LocalBackend({ storage: null }).init().then(async () => {
        const local = new LocalBackend({ storage: null });
        await local.init();
        return local.ds();
    });
    check(ds.ok && ds.source === 'js', 'ds source');
    check(ds.itemTable.size === 20 && ds.itemTable.buckets.length === ds.itemTable.bucketCount, 'ds 商品表');
    check(ds.itemTable.buckets.reduce((n, c) => n + c.length, 0) === 20, 'ds 每件商品都在某個 bucket');
    check(ds.tree.size === 18 && ds.tree.rows.length === 18 && ds.tree.rows.every((r, i) => r.rank === i), 'ds 樹節點（中序名次）');
    check(ds.tree.rows.filter((r) => r.parentRank === -1).length === 1, 'ds 只有一個根');
    check(ds.heaps.length === 20 && ds.heaps.every((h) => h.bids.length === h.size), 'ds 每件商品一個 heap');
    check(ds.titleIndex.tokens > 0 && ds.rules.cancelLockMinutes === 10 && ds.rules.softCloseWindow === 5, 'ds 規則與索引');

    // 沒有 storage（隱私模式）也能運作
    const noStorage = new LocalBackend({ storage: null });
    await noStorage.init();
    check((await noStorage.placeBid({ itemId: 3, bidder: 'carol', amount: 5000 })).ok, 'storage = null 仍可出價');
    check(typeof noStorage.subscribe(() => {}) === 'function', 'subscribe 回傳取消函式');
}

console.log('== RemoteBackend（假 fetch）==');
{
    const calls = [];
    let nextResponse = null;
    const fakeFetch = async (url, init) => {
        calls.push({ url, init });
        if (nextResponse instanceof Error) throw nextResponse;
        const r = nextResponse;
        return { ok: r.status >= 200 && r.status < 300, status: r.status, text: async () => r.body };
    };
    const reply = (status, obj) => { nextResponse = { status, body: typeof obj === 'string' ? obj : JSON.stringify(obj) }; };
    const b = new RemoteBackend({ fetch: fakeFetch, clientId: 'tab-1', EventSource: null });
    check(b.mode === 'remote', 'mode = remote');

    reply(200, { ok: true, users: [], version: 7 });
    const st = await b.state();
    check(calls[0].url === '/api/state' && calls[0].init.method === 'GET' && calls[0].init.headers['X-Client-Id'] === 'tab-1', 'GET /api/state 帶 X-Client-Id');
    check(st.ok && st.status === 200 && b.version === 7, '記住 version');

    reply(200, { ok: true, items: [] });
    await b.listItems({ q: '耳機 & 書', sort: 'price', order: 'desc', openOnly: true });
    check(calls[1].url === '/api/items?q=%E8%80%B3%E6%A9%9F+%26+%E6%9B%B8&sort=price&order=desc&openOnly=1', '列表網址編碼：' + calls[1].url);
    reply(200, { ok: true });
    await b.placeBid({ itemId: 6, bidder: 'alice', amount: 1200 });
    check(calls[2].url === '/api/items/6/bids' && calls[2].init.method === 'POST' && JSON.parse(calls[2].init.body).amount === 1200, 'POST 出價');
    check(calls[2].init.headers['Content-Type'].startsWith('application/json'), 'JSON Content-Type');
    await b.cancelBid({ itemId: 6, bidder: 'alice' });
    check(calls[3].url === '/api/items/6/cancel' && JSON.parse(calls[3].init.body).bidder === 'alice', 'POST 撤標');
    await b.userPage('小明/怪');
    check(calls[4].url === '/api/users/%E5%B0%8F%E6%98%8E%2F%E6%80%AA', '使用者名稱編碼：' + calls[4].url);
    await b.advance(30);
    check(calls[5].url === '/api/clock/advance' && JSON.parse(calls[5].init.body).minutes === 30, 'POST 快轉');
    await b.advanceNext();
    check(calls[6].url === '/api/clock/next', 'POST 下一個結標');
    await b.range(0, 100);
    check(calls[7].url === '/api/range?t1=0&t2=100', 'GET 範圍');
    await b.upcoming();
    check(calls[8].url === '/api/upcoming?limit=8', 'GET 即將結標預設 8');
    await b.loadText('AUCTION_V1\n');
    check(calls[9].url === '/api/load' && calls[9].init.body === 'AUCTION_V1\n' && calls[9].init.headers['Content-Type'].startsWith('text/plain'), 'POST 讀檔（原始文字）');
    await b.registerUser('x');
    await b.createItem({ seller: 'a', title: 't' });
    await b.resetSample();
    await b.ds();
    await b.getItem(3);
    check(calls.slice(10).map((c) => c.url).join(' ') === '/api/users /api/items /api/reset-sample /api/ds /api/items/3', '其餘網址');

    reply(400, { ok: false, message: '出價太低' });
    const bad = await b.placeBid({ itemId: 6, bidder: 'a', amount: 1 });
    check(!bad.ok && bad.status === 400 && bad.message === '出價太低', '4xx 不丟例外，回傳後端的中文訊息');
    reply(500, 'not json');
    const garbled = await b.state();
    check(!garbled.ok && garbled.status === 500 && /格式錯誤/.test(garbled.message), '回應不是 JSON');
    nextResponse = new Error('Failed to fetch');
    const net = await b.state();
    check(!net.ok && net.networkError === true && /無法連線到後端/.test(net.message), '斷線：' + net.message);
    reply(200, 'AUCTION_V1\nnow|60\n');
    const text = await b.saveText();
    check(text.ok && text.text === 'AUCTION_V1\nnow|60\n', 'saveText 回傳純文字');
    nextResponse = new Error('down');
    check((await b.saveText()).networkError === true, 'saveText 斷線');
}

console.log('== 啟動選擇（chooseBackend）==');
{
    const healthy = async () => ({ ok: true, status: 200, json: async () => ({ ok: true, mode: 'cpp-backend', version: '1.0.0' }) });
    const pages404 = async () => ({ ok: false, status: 404, json: async () => { throw new Error('not json'); } });
    const wrongService = async () => ({ ok: true, status: 200, json: async () => ({ ok: true, mode: 'something-else' }) });
    const down = async () => { throw new TypeError('Failed to fetch'); };
    const hang = (url, init) => new Promise((resolve, reject) => {
        init.signal.addEventListener('abort', () => reject(new DOMException('aborted', 'AbortError')));
    });

    check(await probeBackend(healthy, '', 50) === true, 'probe：後端正常');
    check(await probeBackend(pages404, '', 50) === false, 'probe：404');
    check(await probeBackend(wrongService, '', 50) === false, 'probe：不是我們的後端');
    check(await probeBackend(down, '', 50) === false, 'probe：連不上');
    const t0 = Date.now();
    check(await probeBackend(hang, '', 100) === false, 'probe：逾時');
    check(Date.now() - t0 < 600, 'probe 逾時很快放棄（' + (Date.now() - t0) + ' ms）');

    const pick = async (fetchImpl, search, protocol = 'http:', hostname = '127.0.0.1') => chooseBackend({
        fetch: fetchImpl, search, protocol: /^https?:$/.test(protocol), hostname, timeoutMs: 100,
        remote: { EventSource: null, clientId: 'x' }, local: { storage: null },
    });
    let r = await pick(healthy, '');
    check(r.backend.mode === 'remote' && r.notice === null, '後端正常 → 後端模式');
    r = await pick(healthy, '?mode=local');
    check(r.backend.mode === 'local', '?mode=local 強制本機模式（不問後端）');
    r = await pick(pages404, '');
    check(r.backend.mode === 'local' && r.notice === null, 'GitHub Pages（404）→ 本機模式，不打擾使用者');
    r = await pick(down, '');
    check(r.backend.mode === 'local' && r.notice === null, '連不上 → 本機模式');
    r = await pick(hang, '');
    check(r.backend.mode === 'local', '逾時 → 本機模式');
    r = await pick(down, '?mode=remote');
    check(r.backend.mode === 'local' && /連不上 C\+\+ 後端/.test(r.notice), '?mode=remote 但連不上 → 本機模式並提示');
    r = await pick(healthy, '?mode=remote');
    check(r.backend.mode === 'remote', '?mode=remote 且後端正常 → 後端模式');
    r = await pick(healthy, '', 'file:');
    check(r.backend.mode === 'local', '直接開檔案（file://）→ 本機模式');
    let probed = 0;
    const counting = async (...args) => { probed++; return healthy(...args); };
    r = await pick(counting, '', 'https:', 'zhao-926.github.io');
    check(r.backend.mode === 'local' && probed === 0, 'GitHub Pages 等非本機網址：不探測後端（不多發一個必定失敗的請求）');
    r = await pick(counting, '', 'http:', 'localhost');
    check(r.backend.mode === 'remote' && probed === 1, 'localhost 也會探測');
    r = await pick(counting, '?mode=remote', 'http:', '192.168.1.5');
    check(r.backend.mode === 'remote' && probed === 2, '?mode=remote 可在其他主機名稱下強制探測');
}

console.log('== SSE 訂閱與輪詢備援 ==');
{
    class FakeSource {
        constructor(url) { this.url = url; this.readyState = 1; this.closed = false; FakeSource.last = this; }
        close() { this.closed = true; }
    }
    let version = 5;
    const fakeFetch = async () => ({ ok: true, status: 200, text: async () => JSON.stringify({ ok: true, users: [], now: 60, version }) });
    const b = new RemoteBackend({ fetch: fakeFetch, clientId: 'tab-1', EventSource: FakeSource });
    const got = [];
    const stop = b.subscribe((ev) => got.push(ev));
    check(FakeSource.last.url === '/api/events', '連到 /api/events');
    FakeSource.last.onmessage({ data: JSON.stringify({ type: 'bid', itemId: 6, version: 6, origin: 'tab-2', summary: 'bob 對 #6 出價 1,300' }) });
    FakeSource.last.onmessage({ data: '不是 JSON' });
    check(got.length === 1 && got[0].type === 'bid' && got[0].itemId === 6, '收到事件、忽略壞資料');
    // SSE 正常時不輪詢；斷線（readyState = 2）後輪詢發現 version 改變
    FakeSource.last.readyState = 2;
    version = 9;
    await new Promise((resolve) => setTimeout(resolve, 2300));
    check(got.length === 2 && got[1].type === 'poll' && got[1].version === 9, '斷線後輪詢發現資料已更新');
    await new Promise((resolve) => setTimeout(resolve, 2300));
    check(got.length === 2, 'version 沒變就不重複通知');
    stop();
    check(FakeSource.last.closed === true, '取消訂閱會關閉連線');
}

console.log('local backend: ' + passed + ' passed, ' + failed + ' failed');
if (failed > 0) process.exit(1);
