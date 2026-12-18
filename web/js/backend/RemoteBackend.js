// RemoteBackend.js — 「後端模式」：把同樣的介面轉成對 C++ 本機後端的 HTTP 呼叫（/api/...）。
//
// 介面與 LocalBackend.js 完全相同（見該檔案開頭的清單），回傳的 JSON 欄位也相同。
// 失敗（HTTP 4xx）不會丟例外，而是回傳 { ok:false, message, status }，訊息是後端給的中文說明；
// 網路中斷則回傳 { ok:false, networkError:true, message:'無法連線到後端…' }。
//
// 即時更新：subscribe(handler) 用 EventSource 接 /api/events（SSE）；連不上時改成每 2 秒輪詢 /api/state 的 version。

const CLIENT_KEY = 'bidding-system:client-id:v1';

function randomId() {
    return 'c' + Math.random().toString(36).slice(2, 10) + Date.now().toString(36).slice(-4);
}

export class RemoteBackend {
    // options.base：API 的網址前綴（預設 ''，也就是同一個來源的 /api/...）
    constructor(options) {
        const opts = options || {};
        this.mode = 'remote';
        this.label = '後端模式（C++ 127.0.0.1）';
        this.base = opts.base === undefined ? '' : opts.base;
        this.fetch = opts.fetch || ((...args) => globalThis.fetch(...args));
        this.EventSource = opts.EventSource || (typeof EventSource !== 'undefined' ? EventSource : null);
        this.clientId = opts.clientId || this._loadClientId();
        this.version = 0;                       // 最近一次從回應得知的後端版本
    }

    // 每個分頁（sessionStorage）一個代號：後端會把它放進事件的 origin，讓分頁知道哪些事件是自己做的
    _loadClientId() {
        try {
            let id = window.sessionStorage.getItem(CLIENT_KEY);
            if (!id) {
                id = randomId();
                window.sessionStorage.setItem(CLIENT_KEY, id);
            }
            return id;
        } catch (e) {
            return randomId();
        }
    }

    async _request(method, path, body, rawText) {
        const headers = { 'X-Client-Id': this.clientId };
        const init = { method: method, headers: headers, cache: 'no-store' };
        if (rawText !== undefined) {
            headers['Content-Type'] = 'text/plain; charset=utf-8';
            init.body = rawText;
        } else if (body !== undefined) {
            headers['Content-Type'] = 'application/json; charset=utf-8';
            init.body = JSON.stringify(body);
        }
        let response;
        try {
            response = await this.fetch(this.base + path, init);
        } catch (e) {
            return { ok: false, networkError: true, status: 0, message: '無法連線到後端（' + (e && e.message ? e.message : e) + '）。請確認後端程式還在執行。' };
        }
        const text = await response.text();
        let data;
        try {
            data = JSON.parse(text);
        } catch (e) {
            return { ok: false, status: response.status, message: '後端回應格式錯誤（HTTP ' + response.status + '）' };
        }
        if (data && typeof data === 'object') {
            data.status = response.status;
            if (typeof data.version === 'number') this.version = data.version;
        }
        return data;
    }

    _get(path) { return this._request('GET', path); }
    _post(path, body) { return this._request('POST', path, body === undefined ? {} : body); }

    async init() { return { ok: true, message: null }; }
    state() { return this._get('/api/state'); }
    registerUser(name) { return this._post('/api/users', { name: name }); }
    userPage(name) { return this._get('/api/users/' + encodeURIComponent(name)); }

    listItems(query) {
        const q = query || {};
        const params = new URLSearchParams();
        params.set('q', q.q || '');
        params.set('sort', q.sort || 'listing');
        params.set('order', q.order || 'asc');
        params.set('openOnly', q.openOnly ? '1' : '0');
        return this._get('/api/items?' + params.toString());
    }

    getItem(id) { return this._get('/api/items/' + encodeURIComponent(id)); }
    createItem(p) { return this._post('/api/items', p); }
    placeBid(p) { return this._post('/api/items/' + encodeURIComponent(p.itemId) + '/bids', { bidder: p.bidder, amount: p.amount }); }
    cancelBid(p) { return this._post('/api/items/' + encodeURIComponent(p.itemId) + '/cancel', { bidder: p.bidder }); }
    upcoming(limit) { return this._get('/api/upcoming?limit=' + encodeURIComponent(limit === undefined ? 8 : limit)); }
    range(t1, t2) { return this._get('/api/range?t1=' + encodeURIComponent(t1) + '&t2=' + encodeURIComponent(t2)); }
    advance(minutes) { return this._post('/api/clock/advance', { minutes: minutes }); }
    advanceNext() { return this._post('/api/clock/next'); }

    async saveText() {
        let response;
        try {
            response = await this.fetch(this.base + '/api/save', { headers: { 'X-Client-Id': this.clientId }, cache: 'no-store' });
        } catch (e) {
            return { ok: false, networkError: true, status: 0, message: '無法連線到後端（' + (e && e.message ? e.message : e) + '）' };
        }
        const text = await response.text();
        if (!response.ok) return { ok: false, status: response.status, message: '匯出失敗（HTTP ' + response.status + '）' };
        return { ok: true, text: text };
    }

    loadText(text) { return this._request('POST', '/api/load', undefined, String(text)); }
    resetSample() { return this._post('/api/reset-sample'); }
    ds() { return this._get('/api/ds'); }

    // 訂閱後端的即時事件。handler(event)：event 是 /api/events 送來的 JSON（type = hello | register | list | bid | cancel | clock | load | reset），
// 或是本模組自己產生的 poll（輪詢發現資料有變）／lost（連線中斷）。
    // 回傳取消訂閱的函式。SSE 斷線時瀏覽器會自動重連；重連期間改用輪詢（每 2 秒查 /api/state 的 version），事件 type = 'poll'。
    subscribe(handler) {
        let closed = false;
        let source = null;
        let pollTimer = null;
        let lastVersion = this.version;

        let wasDown = false;
        const poll = async () => {
            if (closed) return;
            if (source !== null && source.readyState === 1) return;        // SSE 正常時不需要輪詢
            const s = await this._get('/api/state');
            if (closed) return;
            if (!s || !s.ok) {
                if (s && s.networkError) {
                    wasDown = true;
                    handler({ type: 'lost', version: lastVersion, origin: '', summary: '與後端的連線中斷', now: 0 });
                }
                return;
            }
            if (s.version !== lastVersion || wasDown) {
                wasDown = false;
                lastVersion = s.version;
                handler({ type: 'poll', version: s.version, origin: '', summary: '資料已更新', now: s.now });
            }
        };
        pollTimer = setInterval(poll, 2000);

        if (this.EventSource !== null) {
            source = new this.EventSource(this.base + '/api/events');
            source.onmessage = (message) => {
                let event;
                try { event = JSON.parse(message.data); } catch (e) { return; }
                if (typeof event.version === 'number') lastVersion = event.version;
                handler(event);
            };
            // 斷線時 EventSource 會自己重連（伺服器送了 retry: 2000）；這段期間 poll() 會接手，並通知畫面「連線中斷」
            source.onerror = () => { handler({ type: 'lost', version: lastVersion, origin: '', summary: '與後端的連線中斷', now: 0 }); };
        }
        return () => {
            closed = true;
            if (source !== null) source.close();
            clearInterval(pollTimer);
        };
    }
}
