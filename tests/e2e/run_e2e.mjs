// tests/e2e/run_e2e.mjs — 瀏覽器端對端測試（make e2e）
//
// 用 playwright-core 控制「已安裝的 Chrome」（不下載瀏覽器；playwright-core 裝在 data-structures/.tools/e2e/）。
// 測試自己啟動 build/auction_server（埠 18090、暫存存檔），開兩個互相獨立的瀏覽器環境扮演 alice 與 bob：
//   後端模式：標籤顯示 C++ 後端、A 出價 → B 在幾秒內看到新價格與提示、B 出價／撤標、快轉結標、資料結構檢視來自 C++、
//             匯出／匯入存檔、刊登商品、同一瀏覽器的兩個分頁各自是不同使用者、後端中斷後標籤變紅並在重啟後恢復
//   本機模式：?mode=local 不會呼叫任何 /api；也測「靜態網站（沒有後端）」自動退回本機模式
//   每個頁面都檢查：沒有 console 錯誤、沒有未捕捉的例外
// 截圖存到 ../本機後端/截圖/（相對於 project/）。

import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { api, makeChecker, projectRoot, sleep, startServer } from '../server/helpers.mjs';

const toolsDir = path.resolve(projectRoot, '..', '.tools');
const playwrightEntry = path.join(toolsDir, 'e2e', 'node_modules', 'playwright-core', 'index.mjs');
if (!fs.existsSync(playwrightEntry)) {
    console.error('找不到 playwright-core：請在 data-structures/.tools/e2e 執行 npm install playwright-core（不要執行 playwright install，測試使用已安裝的 Chrome）');
    process.exit(2);
}
// 讓 Playwright 的暫存檔也放在 .tools/ 裡面，不要寫到資料夾外面
const tmpDir = path.join(toolsDir, 'tmp');
fs.mkdirSync(tmpDir, { recursive: true });
process.env.TEMP = tmpDir;
process.env.TMP = tmpDir;
process.env.TMPDIR = tmpDir;
const { chromium } = await import(pathToFileURL(playwrightEntry).href);

const shotDir = path.resolve(projectRoot, '..', '本機後端', '截圖');
fs.mkdirSync(shotDir, { recursive: true });

const { check, finish } = makeChecker('e2e');
const PORT = 18090;
const dataFile = path.join(projectRoot, 'build', 'e2e_save.txt');
fs.rmSync(dataFile, { force: true });

let server = await startServer({ port: PORT, dataFile });
const URL = server.base + '/';

const browser = await chromium.launch({ channel: 'chrome', headless: true, args: ['--no-first-run', '--no-default-browser-check'] });
const problems = [];                       // 每個頁面的 console 錯誤與例外

async function newUserPage(context, name, query) {
    const page = await context.newPage();
    page.on('console', (msg) => {
        if (msg.type() === 'error') problems.push(name + ' console.error: ' + msg.text());
    });
    page.on('pageerror', (err) => problems.push(name + ' pageerror: ' + err.message));
    page.on('dialog', (dialog) => dialog.accept());
    await page.goto(URL + (query || ''));
    await page.waitForFunction(() => window.__appReady === true, null, { timeout: 8000 });
    return page;
}

const text = async (page, selector) => (await page.locator(selector).first().innerText()).trim();
async function waitText(page, selector, predicate, timeout = 4000) {
    const deadline = Date.now() + timeout;
    let last = '';
    while (Date.now() < deadline) {
        try { last = await text(page, selector); } catch (e) { last = ''; }
        if (predicate(last)) return last;
        await sleep(50);
    }
    return last;
}
async function selectUser(page, name) {
    await page.selectOption('#userSelect', name);
    await waitText(page, '#sellerName', (t) => t === name);
}
async function openItem(page, id) {
    await page.click('[data-action="open-item"][data-id="' + id + '"]');
    await page.waitForSelector('#detailOverlay:not([hidden])');
    await waitText(page, '#detailTitle', (t) => t.length > 0);
}
async function minBid(page) { return Number(await page.inputValue('#bidAmount')); }
const shot = async (page, name) => { await page.screenshot({ path: path.join(shotDir, name), fullPage: false }); };

try {
    // ------------------------------------------------------------ 後端模式：兩位使用者
    console.log('== 後端模式：alice 與 bob 兩個視窗 ==');
    const ctxA = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const ctxB = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const A = await newUserPage(ctxA, 'A');
    const B = await newUserPage(ctxB, 'B');

    check((await text(A, '#modeBadge')).includes('後端模式（C++ 127.0.0.1）'), 'A 的標籤：' + await text(A, '#modeBadge'));
    check((await A.locator('#modeBadge').getAttribute('class')).includes('mode-remote'), '標籤是後端模式的顏色');
    check(await A.evaluate(() => document.documentElement.dataset.mode) === 'remote', 'data-mode = remote');
    check((await A.locator('#itemGrid .card').count()) === 20, '列表顯示 20 件商品');
    await selectUser(A, 'alice');
    await selectUser(B, 'bob');
    await shot(A, '01-後端模式-商品列表.png');

    await openItem(A, 6);
    await openItem(B, 6);
    const minA = await minBid(A);
    await A.click('form[data-form="bid"] button[type="submit"]');
    const aToast = await waitText(A, '#toast', (t) => t.includes('出價成功') || t.length > 0);
    check(/出價成功|已出價|成功/.test(aToast), 'A 出價後看到成功提示：' + aToast);
    const aTop = await waitText(A, '#detailBody .kv', (t) => t.includes('alice'));
    check(aTop.includes('alice') && aTop.replace(/,/g, '').includes(String(minA)), 'A 看到自己是最高價 ' + minA);

    // B 沒有做任何事，應在幾秒內自動看到新價格與提示
    const bToast = await waitText(B, '#toast', (t) => t.includes('alice'), 4000);
    check(bToast.includes('alice 剛對 #6 出價') && bToast.includes(minA.toLocaleString('en-US')), 'B 自動收到提示：' + bToast);
    const bTop = await waitText(B, '#detailBody .kv', (t) => t.includes('alice'), 4000);
    check(bTop.includes('alice'), 'B 的詳情自動更新為 alice 最高');
    await shot(B, '02-後端模式-B自動看到A的出價.png');

    // B 出價更高 → A 自動看到
    const minB = await minBid(B);
    check(minB > minA, 'B 的最低出價已更新為 > ' + minA + '（實際 ' + minB + '）');
    await B.fill('#bidAmount', String(minB + 50));
    await B.click('form[data-form="bid"] button[type="submit"]');
    const aToast2 = await waitText(A, '#toast', (t) => t.includes('bob'), 4000);
    check(aToast2.includes('bob 剛對 #6 出價'), 'A 自動收到 bob 的出價提示：' + aToast2);
    check((await waitText(A, '#detailBody .kv', (t) => t.includes('bob'), 4000)).includes('bob'), 'A 的詳情更新為 bob 最高');
    check((await text(A, '#detailBody .history')).includes('alice') && (await text(A, '#detailBody .history')).includes('bob'), '出價歷史有兩筆');

    // 後端模式的「操作列」顯示 C++ 實測時間
    check((await text(B, '#opText')).includes('C++ 後端實測'), '操作列顯示 C++ 後端實測：' + await text(B, '#opText'));

    // 失敗：加價不足（B 在自己是最高價時再出同樣金額）
    await B.fill('#bidAmount', String(minB));
    await B.click('form[data-form="bid"] button[type="submit"]');
    const err = await waitText(B, '#toast', (t) => t.includes('出價太低'), 3000);
    check(err.includes('出價太低') && (await B.locator('#toast').getAttribute('class')).includes('error'), '加價不足顯示後端的中文錯誤：' + err);

    // B 撤標 → A 自動更新
    await B.click('[data-action="cancel-bid"]');
    const aToast3 = await waitText(A, '#toast', (t) => t.includes('撤回'), 4000);
    check(aToast3.includes('bob 剛撤回了 #6 的出價'), 'A 收到撤標提示：' + aToast3);
    check((await waitText(A, '#detailBody .kv', (t) => t.includes('alice'), 4000)).includes('alice'), '撤標後 A 看到最高價回到 alice');
    await A.click('[data-action="close-detail"]');
    await B.click('[data-action="close-detail"]');

    // 快轉：A 快轉到結標，B 自動更新時鐘；#6 結標後有得標者
    await A.click('[data-action="advance"][data-minutes="60"]');
    check((await waitText(B, '#clockText', (t) => t.includes('第 120 分鐘'), 4000)).includes('第 120 分鐘'), 'B 的時鐘自動更新');
    await A.click('[data-action="advance-next"]');
    await waitText(A, '#toast', (t) => t.includes('得標') || t.includes('結標'), 3000);

    // 資料結構檢視：來源是 C++
    await A.click('[data-view="ds"]');
    const dsSource = await waitText(A, '.ds-source', (t) => t.includes('來源'), 4000);
    check(dsSource.includes('C++ 後端'), '資料結構檢視標示來源：' + dsSource);
    check((await A.locator('#dsContent .bucket').count()) > 0 && (await A.locator('#dsContent svg').count()) >= 2, '檢視面板畫出雜湊表與樹');
    await shot(A, '03-後端模式-資料結構檢視（來源C++）.png');

    // 註冊與刊登（B 刊登，A 在列表自動看到）
    await B.fill('#newUserInput', '小明');
    await B.click('#addUserBtn');
    await waitText(B, '#sellerName', (t) => t === '小明');
    await A.click('[data-view="list"]');
    await B.click('[data-view="sell"]');
    await B.fill('#sellForm [name="title"]', 'e2e 測試商品「含引號」');
    await B.fill('#sellForm [name="description"]', '第一行');
    await B.click('#sellForm button[type="submit"]');
    await B.waitForSelector('#detailOverlay:not([hidden])');
    check((await text(B, '#detailTitle')).includes('e2e 測試商品「含引號」'), '刊登後直接開啟新商品詳情');
    check((await waitText(A, '#itemGrid', (t) => t.includes('e2e 測試商品'), 4000)).includes('e2e 測試商品'), 'A 的列表自動出現新商品');
    await B.click('[data-action="close-detail"]');

    // 搜尋與排序（走後端）
    await A.fill('#searchInput', '耳機');
    await A.waitForFunction(() => document.querySelectorAll('#itemGrid .card').length < 5);
    check((await A.locator('#itemGrid .card').count()) >= 1 && !(await text(A, '#itemGrid')).includes('機械鍵盤'), '關鍵字搜尋只剩符合的商品');
    await A.fill('#searchInput', '');
    await A.selectOption('#sortSelect', 'price');
    await A.selectOption('#orderSelect', 'desc');
    await sleep(300);
    const prices = await A.$$eval('#itemGrid .card .price', (els) => els.map((e) => Number(e.childNodes[0].textContent.replace(/,/g, ''))));
    check(prices.length > 5 && prices.every((p, i) => i === 0 || prices[i - 1] >= p), '依價格由大到小排序');

    // 匯出／匯入
    const [download] = await Promise.all([A.waitForEvent('download'), A.click('[data-action="export"]')]);
    const exported = path.join(tmpDir, 'e2e-export.txt');
    await download.saveAs(exported);
    const exportedText = fs.readFileSync(exported, 'utf8');
    check(exportedText.startsWith('AUCTION_V1') && exportedText === (await api(server.base, 'GET', '/api/save')).text, '匯出的存檔就是後端的 /api/save');
    await A.click('[data-action="reset"]');
    await waitText(A, '#toast', (t) => t.includes('範例') || t.length > 0);
    check((await api(server.base, 'GET', '/api/state')).data.now === 60, '重設範例資料（後端時鐘回到 60）');
    await A.setInputFiles('#importFile', exported);
    await waitText(A, '#toast', (t) => t.includes('已匯入'));
    check((await api(server.base, 'GET', '/api/save')).text === exportedText, '匯入後後端資料與匯出的檔案相同');

    // 同一個瀏覽器的兩個分頁：各自是不同使用者（sessionStorage）
    console.log('== 後端模式：同一瀏覽器兩個分頁 ==');
    const tab1 = await newUserPage(ctxA, 'tab1');
    const tab2 = await newUserPage(ctxA, 'tab2');
    await selectUser(tab1, 'carol');
    await selectUser(tab2, 'dave');
    check(await text(tab1, '#sellerName') === 'carol' && await text(tab2, '#sellerName') === 'dave', '兩個分頁各自是 carol 與 dave');
    await tab1.reload();
    await tab1.waitForFunction(() => window.__appReady === true);
    check(await text(tab1, '#sellerName') === 'carol', '重新整理後分頁仍記得自己是 carol');
    await tab1.close();
    await tab2.close();

    // 後端中斷：標籤變紅；重啟後恢復
    console.log('== 後端中斷與恢復 ==');
    await server.stop();
    const lost = await waitText(A, '#modeBadge', (t) => t.includes('中斷'), 6000);
    check(lost.includes('後端已中斷'), '後端關掉後標籤提示中斷：' + lost);
    await shot(A, '04-後端中斷.png');
    server = await startServer({ port: PORT, dataFile });
    const back = await waitText(A, '#modeBadge', (t) => t.includes('後端模式（C++ 127.0.0.1）'), 8000);
    check(back.includes('後端模式（C++ 127.0.0.1）'), '重啟後標籤自動恢復：' + back);
    await A.click('[data-view="list"]');
    check((await A.locator('#itemGrid .card').count()) >= 20, '恢復後資料仍在');
    // 中斷期間 console 會有連線失敗的訊息：屬於預期，從清單移除
    for (let i = problems.length - 1; i >= 0; i--) {
        if (/ERR_CONNECTION_REFUSED|ERR_CONNECTION_RESET|Failed to load resource|EventSource|ERR_EMPTY_RESPONSE|net::ERR/.test(problems[i])) problems.splice(i, 1);
    }
    await ctxA.close();
    await ctxB.close();

    // ------------------------------------------------------------ 本機模式
    console.log('== 本機模式（?mode=local）==');
    const ctxL = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const apiCalls = [];
    ctxL.on('request', (req) => { if (req.url().includes('/api/')) apiCalls.push(req.url()); });
    const L = await newUserPage(ctxL, 'L', '?mode=local');
    check((await text(L, '#modeBadge')).includes('瀏覽器內模式（JS）'), '標籤：' + await text(L, '#modeBadge'));
    check((await L.locator('#modeBadge').getAttribute('class')).includes('mode-local'), '本機模式的顏色');
    check(apiCalls.length === 0, '?mode=local 不呼叫任何 /api（' + apiCalls.length + ' 次）');
    check((await L.locator('#itemGrid .card').count()) === 20, '本機模式也有 20 件商品');
    await selectUser(L, 'alice');
    await openItem(L, 6);
    const lmin = await minBid(L);
    await L.click('form[data-form="bid"] button[type="submit"]');
    check((await waitText(L, '#detailBody .kv', (t) => t.includes('alice'))).includes('alice'), '本機模式出價成功，最高價 ' + lmin);
    check((await text(L, '#opText')).includes('（實測') && !(await text(L, '#opText')).includes('C++'), '本機模式操作列沒有 C++ 字樣：' + await text(L, '#opText'));
    await L.click('[data-action="close-detail"]');
    await L.click('[data-view="ds"]');
    check((await waitText(L, '.ds-source', (t) => t.includes('來源'))).includes('瀏覽器內 JS'), '資料結構檢視標示來源是瀏覽器內 JS');
    await shot(L, '05-本機模式-資料結構檢視.png');
    await L.click('[data-view="list"]');
    await shot(L, '06-本機模式-商品列表.png');
    // 重新整理後資料還在（localStorage）
    await L.reload();
    await L.waitForFunction(() => window.__appReady === true);
    await openItem(L, 6);
    check((await text(L, '#detailBody .kv')).includes('alice'), '本機模式重新整理後資料還在');
    check(apiCalls.length === 0, '整個本機模式流程都沒有呼叫 /api');
    await ctxL.close();

    // ------------------------------------------------------------ 靜態網站（沒有後端）：自動退回本機模式
    console.log('== 靜態網站（沒有後端）==');
    const staticServer = http.createServer((req, res) => {
        const rel = decodeURIComponent(new globalThis.URL(req.url, 'http://x').pathname);
        const file = path.join(projectRoot, 'web', rel === '/' ? 'index.html' : rel);
        if (!file.startsWith(path.join(projectRoot, 'web')) || !fs.existsSync(file) || fs.statSync(file).isDirectory()) {
            res.writeHead(404);
            res.end('not found');
            return;
        }
        const types = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8' };
        res.writeHead(200, { 'Content-Type': types[path.extname(file)] || 'application/octet-stream' });
        res.end(fs.readFileSync(file));
    });
    await new Promise((resolve) => staticServer.listen(18091, '127.0.0.1', resolve));
    const ctxS = await browser.newContext();
    const S = await ctxS.newPage();
    const sProblems = [];
    S.on('console', (msg) => { if (msg.type() === 'error') sProblems.push(msg.text()); });
    S.on('pageerror', (err) => sProblems.push('pageerror: ' + err.message));
    const t0 = Date.now();
    await S.goto('http://127.0.0.1:18091/');
    await S.waitForFunction(() => window.__appReady === true, null, { timeout: 8000 });
    check((await text(S, '#modeBadge')).includes('瀏覽器內模式（JS）'), '靜態網站（沒有後端）→ 瀏覽器內模式：' + await text(S, '#modeBadge'));
    check(Date.now() - t0 < 4000, '啟動沒有被探測後端拖慢（' + (Date.now() - t0) + ' ms）');
    check((await S.locator('#itemGrid .card').count()) === 20, '靜態網站也能正常使用');
    // 探測後端失敗時瀏覽器會在 console 記一行網路錯誤，這是預期的；不能有其他錯誤
    const other = sProblems.filter((m) => !/Failed to load resource|ERR_CONNECTION_REFUSED|404/.test(m));
    check(other.length === 0, '靜態網站沒有其他 console 錯誤：' + other.join(' | '));
    await ctxS.close();
    await new Promise((resolve) => staticServer.close(resolve));

    check(problems.length === 0, '所有頁面都沒有 console 錯誤或未捕捉例外' + (problems.length ? '：\n      ' + problems.join('\n      ') : ''));
} catch (error) {
    console.log('    FAIL: 測試過程發生例外：' + (error && error.stack ? error.stack : error));
    process.exitCode = 1;
} finally {
    await browser.close();
    await server.stop();
    fs.rmSync(dataFile, { force: true });
}
const code = finish();
process.exit(process.exitCode || code);
