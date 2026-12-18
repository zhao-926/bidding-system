// tests/server/repro_no_lock.mjs — 「為什麼需要鎖」的重現實驗（不屬於 make test；手動執行：node tests/server/repro_no_lock.mjs）
//
// 用 --no-lock 啟動後端（只給這個實驗用的選項，預設一定有鎖），對同一件商品做 20 個並行工人 × 200 次出價／撤標，
// 然後檢查不變量並印出結果。沒有鎖時 AuctionSystem（MaxHeap、LinkedList、HashTable 都不是執行緒安全的）會被同時修改，
// 常見後果：伺服器直接當掉、歷史筆數與成功次數對不上、最高價不等於有效出價的最大值、回應 5xx。
// 這個實驗的結果寫在 本機後端/實作報告.md；有鎖的版本請看 test_integration.mjs 的壓力測試（全部通過）。
// 用法：node tests/server/repro_no_lock.mjs [次數，預設 5]

import { api, projectRoot, sleep, startServer } from './helpers.mjs';

const RUNS = Number(process.argv[2] || 5);
const WORKERS = 20;
const ROUNDS = 200;
void projectRoot;

async function oneRun(index) {
    const port = 18100 + index;
    const server = await startServer({ port, dataFile: null, extraArgs: ['--no-lock', '--quiet-reads'] });
    const base = server.base;
    const result = { crashed: false, networkErrors: 0, serverErrors: 0, historyMismatch: false, topMismatch: false, heapMismatch: false, ok: 0, cancels: 0 };
    try {
        const names = [];
        for (let i = 0; i < WORKERS; i++) {
            names.push('壓測' + i);
            await api(base, 'POST', '/api/users', { name: names[i] });
        }
        const made = await api(base, 'POST', '/api/items', { seller: 'alice', title: '無鎖實驗', description: '', startPrice: 100, minIncrement: 3, durationMinutes: 1000000 });
        const id = made.data.id;
        await Promise.all(names.map(async (name, w) => {
            for (let i = 0; i < ROUNDS; i++) {
                try {
                    let r;
                    if ((i + w) % 4 === 3) {
                        r = await api(base, 'POST', '/api/items/' + id + '/cancel', { bidder: name });
                        if (r.status === 200) result.cancels++;
                    } else {
                        const item = (await api(base, 'GET', '/api/items/' + id)).data.item;
                        r = await api(base, 'POST', '/api/items/' + id + '/bids', { bidder: name, amount: item.minNextBid + (i % 2) });
                        if (r.status === 200) result.ok++;
                    }
                    if (r.status >= 500) result.serverErrors++;
                } catch (e) {
                    result.networkErrors++;
                }
            }
        }));
        if (!server.isAlive()) {
            result.crashed = true;
        } else {
            const d = (await api(base, 'GET', '/api/items/' + id)).data;
            const active = d.history.filter((h) => h.active);
            result.historyMismatch = d.history.length !== result.ok || d.history.length - active.length !== result.cancels;
            const expectedTop = active.length === 0 ? null : Math.max(...active.map((h) => h.amount));
            result.topMismatch = (d.item.top === null ? null : d.item.top.amount) !== expectedTop;
            result.heapMismatch = d.item.bidCount !== active.length;
        }
    } catch (e) {
        result.crashed = !server.isAlive();
        result.error = String(e.message || e);
    }
    result.crashed = result.crashed || !server.isAlive();
    await server.stop();
    return result;
}

let bad = 0;
for (let i = 0; i < RUNS; i++) {
    const r = await oneRun(i);
    const broken = r.crashed || r.networkErrors > 0 || r.serverErrors > 0 || r.historyMismatch || r.topMismatch || r.heapMismatch;
    if (broken) bad++;
    console.log('第 ' + (i + 1) + ' 次（無鎖）：' + (broken ? '出問題 ' : '剛好沒出事 ') +
        '當機=' + r.crashed + ' 連線錯誤=' + r.networkErrors + ' 5xx=' + r.serverErrors +
        ' 歷史筆數不符=' + r.historyMismatch + ' 最高價不符=' + r.topMismatch + ' 堆積筆數不符=' + r.heapMismatch +
        ' （成功出價 ' + r.ok + '、成功撤標 ' + r.cancels + '）' + (r.error ? ' 例外：' + r.error : ''));
    await sleep(200);
}
console.log('無鎖實驗：' + RUNS + ' 次中有 ' + bad + ' 次出現問題（有鎖的版本 make test-server 的壓力測試每次都全部通過）');
