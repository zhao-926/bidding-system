// tests/server/helpers.mjs — 後端測試共用工具：啟動／停止真正的 build/auction_server、簡單的斷言計數
//
// 只啟動「這個測試自己開的」伺服器（綁 127.0.0.1、測試專用埠與暫存存檔），結束時用程序代號停掉它。

import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
export const projectRoot = path.resolve(here, '..', '..');
export const serverExe = path.join(projectRoot, 'build', process.platform === 'win32' ? 'auction_server.exe' : 'auction_server');

export const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

export function makeChecker(name) {
    const state = { passed: 0, failed: 0 };
    const check = (condition, label) => {
        if (condition) {
            state.passed++;
        } else {
            state.failed++;
            console.log('    FAIL: ' + label);
        }
    };
    const finish = () => {
        console.log(name + ': ' + state.passed + ' passed, ' + state.failed + ' failed');
        return state.failed === 0 ? 0 : 1;
    };
    return { check, finish, state };
}

// 啟動後端並等到 /api/health 回應。回傳 { base, port, proc, stop(), output() }
export async function startServer(options) {
    const opts = options || {};
    const port = opts.port || 18080;
    if (!fs.existsSync(serverExe)) throw new Error('找不到 ' + serverExe + '，請先執行 make server');
    const args = ['--port', String(port), '--no-color', '--web', path.join(projectRoot, 'web')];
    if (opts.dataFile === null) args.push('--no-persist');
    else args.push('--data', opts.dataFile || path.join(projectRoot, 'build', 'test_server_' + port + '.txt'));
    if (opts.extraArgs) args.push(...opts.extraArgs);
    const proc = spawn(serverExe, args, { cwd: projectRoot, stdio: ['ignore', 'pipe', 'pipe'], windowsHide: true });
    let log = '';
    proc.stdout.on('data', (d) => { log += d.toString('utf8'); });
    proc.stderr.on('data', (d) => { log += d.toString('utf8'); });
    let exited = false;
    proc.on('exit', () => { exited = true; });
    const base = 'http://127.0.0.1:' + port;
    for (let i = 0; i < 100; i++) {
        if (exited) throw new Error('後端啟動後立刻結束：\n' + log);
        try {
            const r = await fetch(base + '/api/health');
            if (r.ok) break;
        } catch (e) { /* 還沒啟動好 */ }
        await sleep(100);
    }
    return {
        base, port, proc,
        output: () => log,
        isAlive: () => !exited,
        stop: async () => {
            if (exited) return;
            proc.kill();
            for (let i = 0; i < 50 && !exited; i++) await sleep(100);
        },
    };
}

// 方便的 JSON 請求；回傳 { status, data（解析後的 JSON，失敗為 null）, text }
export async function api(base, method, route, body, headers) {
    const init = { method, headers: Object.assign({}, headers || {}) };
    if (body !== undefined) {
        if (typeof body === 'string') {
            init.body = body;
            init.headers['Content-Type'] = 'text/plain; charset=utf-8';
        } else {
            init.body = JSON.stringify(body);
            init.headers['Content-Type'] = 'application/json';
        }
    }
    const response = await fetch(base + route, init);
    const text = await response.text();
    let data = null;
    try { data = JSON.parse(text); } catch (e) { /* 不是 JSON（例如 /api/save） */ }
    return { status: response.status, data, text };
}

// 讀 SSE：回傳 { events（陣列）, waitFor(predicate, timeoutMs), close() }
export async function openSse(base, clientId) {
    const controller = new AbortController();
    const response = await fetch(base + '/api/events', { signal: controller.signal, headers: clientId ? { 'X-Client-Id': clientId } : {} });
    const events = [];
    const comments = [];
    const decoder = new TextDecoder();
    let buffer = '';
    const reader = response.body.getReader();
    (async () => {
        try {
            for (;;) {
                const { value, done } = await reader.read();
                if (done) break;
                buffer += decoder.decode(value, { stream: true });
                let index;
                while ((index = buffer.indexOf('\n\n')) >= 0) {
                    const frame = buffer.slice(0, index);
                    buffer = buffer.slice(index + 2);
                    for (const line of frame.split('\n')) {
                        if (line.startsWith('data: ')) events.push(JSON.parse(line.slice(6)));
                        else if (line.startsWith(':')) comments.push(line);
                    }
                }
            }
        } catch (e) { /* 被我們中斷 */ }
    })();
    return {
        status: response.status,
        contentType: response.headers.get('content-type'),
        events, comments,
        waitFor: async (predicate, timeoutMs) => {
            const deadline = Date.now() + (timeoutMs || 3000);
            while (Date.now() < deadline) {
                const found = events.find(predicate);
                if (found) return found;
                await sleep(20);
            }
            return null;
        },
        close: () => controller.abort(),
    };
}
