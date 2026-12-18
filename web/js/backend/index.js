// index.js — 選擇要用哪一種後端
//
// 後端只會綁在本機（127.0.0.1），所以只有「網址的主機是 127.0.0.1 / localhost」時才會去問；
// 在 GitHub Pages 等其他網址上直接用瀏覽器內模式，不會多發一個一定失敗的請求（也就不會在開發者工具留下 404 紅字）。
// 啟動時先問 /api/health（逾時 800 毫秒）：
//   回應是 { ok:true, mode:'cpp-backend' } → RemoteBackend（C++ 後端模式）
//   連不上、逾時、404（例如 GitHub Pages）、回應不是預期格式 → LocalBackend（瀏覽器內 JS 模式）
// 網址參數可以強制模式：?mode=local（不問後端）、?mode=remote（後端連不上時仍退回本機模式，並附上說明）。

import { LocalBackend } from './LocalBackend.js';
import { RemoteBackend } from './RemoteBackend.js';

export const HEALTH_TIMEOUT_MS = 800;

// 回傳 true 代表後端活著且是我們的 C++ 後端
export async function probeBackend(fetchImpl, base, timeoutMs) {
    const doFetch = fetchImpl || ((...args) => globalThis.fetch(...args));
    const controller = typeof AbortController !== 'undefined' ? new AbortController() : null;
    const timer = controller === null ? null : setTimeout(() => controller.abort(), timeoutMs === undefined ? HEALTH_TIMEOUT_MS : timeoutMs);
    try {
        const response = await doFetch((base || '') + 'api/health', { cache: 'no-store', signal: controller === null ? undefined : controller.signal });
        if (!response.ok) return false;
        const data = await response.json();
        return !!(data && data.ok === true && data.mode === 'cpp-backend');
    } catch (e) {
        return false;
    } finally {
        if (timer !== null) clearTimeout(timer);
    }
}

// 回傳 { backend, notice }；notice 是需要告訴使用者的說明（沒有就是 null）
export async function chooseBackend(options) {
    const opts = options || {};
    const search = opts.search === undefined ? (typeof window !== 'undefined' ? window.location.search : '') : opts.search;
    const mode = new URLSearchParams(search).get('mode');
    const protocolOk = opts.protocol === undefined ? (typeof window !== 'undefined' && /^https?:$/.test(window.location.protocol)) : opts.protocol;
    const hostname = opts.hostname === undefined ? (typeof window !== 'undefined' ? window.location.hostname : '') : opts.hostname;
    const isLocalHost = /^(127\.0\.0\.1|localhost|\[::1\]|::1)$/.test(hostname);

    if (mode === 'local' || !protocolOk || (mode !== 'remote' && !isLocalHost)) {
        return { backend: new LocalBackend(opts.local), notice: null };
    }
    const alive = await probeBackend(opts.fetch, opts.base, opts.timeoutMs);
    if (alive) {
        // 後端的 API 用「根路徑」（/api/...）；RemoteBackend 的 base 是空字串
        return { backend: new RemoteBackend(opts.remote), notice: null };
    }
    return {
        backend: new LocalBackend(opts.local),
        notice: mode === 'remote' ? '連不上 C++ 後端（http://127.0.0.1:8080），已改用瀏覽器內模式。請先執行 start_backend.bat。' : null,
    };
}

export { LocalBackend, RemoteBackend };
