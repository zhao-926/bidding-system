// LocalBackend.js — 「瀏覽器內模式」：直接呼叫 js/core/ 的 AuctionSystem（與 C++ 版一比一的 JS 版）。
//
// 它和 RemoteBackend.js（呼叫 C++ 後端的 /api/...）提供「完全相同的非同步介面」，
// 並且回傳「與 C++ API 相同欄位的純 JSON 物件」。所以 app.js 不需要知道自己跑在哪一種模式。
// 這個檔案不碰 DOM，Node 也能載入（tests/js/test_local_backend.mjs 與 tests/server/ 會拿它和 C++ 後端互相對照）。
//
// 介面（全部回傳 Promise）：
//   init()                       → { ok, message? }       載入存檔或範例資料
//   state()                      → { ok, users, itemCount, openCount, now, version }
//   registerUser(name)           → { ok, message, name }
//   userPage(name)               → { ok, username, selling, bidding, won }
//   listItems({q,sort,order,openOnly}) → { ok, items }
//   getItem(id)                  → { ok, item, history }
//   createItem({seller,title,description,startPrice,minIncrement,durationMinutes}) → { ok, message, id }
//   placeBid({itemId,bidder,amount})  → { ok, message, id, extended }
//   cancelBid({itemId,bidder})   → { ok, message, id }
//   upcoming(limit)              → { ok, items }
//   range(t1,t2)                 → { ok, items }
//   advance(minutes) / advanceNext() → { ok, message, closed:[{itemId,title,winner,finalPrice}] }
//   saveText() → { ok, text }     loadText(text) → { ok, message }     resetSample() → { ok, message }
//   ds()                         → 資料結構快照（見 docs/backend.md）
//   subscribe(handler)           → 取消函式（本機模式沒有別的視窗會改資料，所以什麼都不會發生）
// 每個回應都有 now、version、serverMs（這次呼叫核心花的毫秒數）。失敗時 { ok:false, message, status }。

import {
    AuctionSystem, CANCEL_LOCK_MINUTES, SOFT_CLOSE_WINDOW, SORT_BY_BID_COUNT, SORT_BY_END_TIME, SORT_BY_PRICE,
} from '../core/AuctionSystem.js';
import { ITEM_OPEN } from '../core/Models.js';

const STORAGE_KEY = 'bidding-system:save:v1';

function nowMs() {
    return (typeof performance !== 'undefined' ? performance.now() : Date.now());
}

function toArray(dyn) {
    const out = [];
    for (let i = 0; i < dyn.size(); i++) out.push(dyn.get(i));
    return out;
}

function defaultStorage() {
    try {
        if (typeof window !== 'undefined' && window.localStorage) return window.localStorage;
    } catch (e) { /* 隱私模式 */ }
    return null;
}

function bidToJson(b) {
    return { bidId: b.bidId, itemId: b.itemId, bidder: b.bidder, amount: b.amount, time: b.time, active: b.active };
}

function fail(message, status) {
    return { ok: false, message: message, status: status || 400 };
}

function isInt(v) {
    return typeof v === 'number' && Number.isSafeInteger(v);
}

export class LocalBackend {
    constructor(options) {
        const opts = options || {};
        this.mode = 'local';
        this.label = '瀏覽器內模式（JS）';
        this.system = new AuctionSystem();
        this.storage = opts.storage === undefined ? defaultStorage() : opts.storage;
        this.storageKey = opts.storageKey || STORAGE_KEY;
        this.version = 1;
    }

    // ---- 內部 ----

    _persist() {
        this.version++;
        if (this.storage === null) return;
        try { this.storage.setItem(this.storageKey, this.system.saveToString()); } catch (e) { /* 空間不足等，略過 */ }
    }

    _tail(out, t0) {
        out.now = this.system.now();
        out.version = this.version;
        if (t0 !== undefined) out.serverMs = nowMs() - t0;
        return out;
    }

    _item(item) {
        const top = item.bidHeap.top();
        return {
            itemId: item.itemId, title: item.title, seller: item.seller, description: item.description,
            startPrice: item.startPrice, minIncrement: item.minIncrement, endTime: item.endTime,
            status: item.status === ITEM_OPEN ? 'open' : 'closed',
            winner: item.winner, finalPrice: item.finalPrice,
            currentPrice: AuctionSystem.currentPrice(item), minNextBid: AuctionSystem.minNextBid(item),
            bidCount: item.bidHeap.size(), historyCount: item.bidHistory.size(),
            top: top === null || top === undefined ? null : bidToJson(top),
        };
    }

    _items(ids) {
        const out = [];
        for (let i = 0; i < ids.size(); i++) {
            const item = this.system.findItem(ids.get(i));
            if (item !== null) out.push(this._item(item));
        }
        return out;
    }

    // ---- 介面 ----

    async init() {
        let message = null;
        const text = this.storage === null ? null : (() => {
            try { return this.storage.getItem(this.storageKey); } catch (e) { return null; }
        })();
        if (text !== null && text !== undefined) {
            const result = this.system.loadFromString(text);
            if (!result.ok) {
                message = '瀏覽器裡的存檔無法讀取（' + result.message + '），已重設為範例資料';
                this.system.loadSampleData();
            }
        } else {
            this.system.loadSampleData();           // 第一次開啟：載入範例資料
        }
        this._persist();
        return { ok: true, message: message };
    }

    async state() {
        const s = this.system;
        const users = toArray(s.userNames());
        return this._tail({ ok: true, users: users, itemCount: s.allItemIds().size(), openCount: s.endTimeTree().size() });
    }

    async registerUser(name) {
        if (typeof name !== 'string') return fail('欄位「name」必須是文字');
        const t0 = nowMs();
        const trimmed = name.trim();
        const r = this.system.registerUser(trimmed);
        if (!r.ok) return fail(r.message);
        this._persist();
        return this._tail({ ok: true, message: r.message, name: trimmed }, t0);
    }

    async userPage(name) {
        const t0 = nowMs();
        const user = this.system.findUser(name);
        if (user === null || user === undefined) return fail('找不到使用者「' + name + '」', 404);
        return this._tail({
            ok: true, username: user.username,
            selling: this._items(user.sellingItems), bidding: this._items(user.biddingItems), won: this._items(user.wonItems),
        }, t0);
    }

    async listItems(query) {
        const q = query || {};
        const sort = q.sort || 'listing';
        const order = q.order || 'asc';
        if (order !== 'asc' && order !== 'desc') return fail('order 只能是 asc 或 desc');
        if (sort !== 'listing' && sort !== 'price' && sort !== 'bids' && sort !== 'end') {
            return fail('sort 只能是 listing、price、bids 或 end');
        }
        const keyword = String(q.q || '').trim();
        const openOnly = !!q.openOnly;
        const t0 = nowMs();
        let ids;
        if (sort === 'listing') {
            ids = toArray(this.system.searchItems(keyword, openOnly));
            if (order === 'desc') ids.reverse();
        } else {
            const field = sort === 'price' ? SORT_BY_PRICE : (sort === 'bids' ? SORT_BY_BID_COUNT : SORT_BY_END_TIME);
            // 先過濾、再排序：核心的 sortedSearch 只排序符合關鍵字的 k 件
            ids = toArray(this.system.sortedSearch(keyword, field, order === 'asc', openOnly));
        }
        const items = [];
        for (const id of ids) {
            const item = this.system.findItem(id);
            if (item !== null) items.push(this._item(item));
        }
        return this._tail({ ok: true, items: items }, t0);
    }

    async getItem(id) {
        const t0 = nowMs();
        const item = this.system.findItem(id);
        if (item === null || item === undefined) return fail('找不到商品 #' + id, 404);
        const history = toArray(this.system.bidHistory(id)).map(bidToJson);
        return this._tail({ ok: true, item: this._item(item), history: history }, t0);
    }

    async createItem(p) {
        if (typeof p.seller !== 'string') return fail('欄位「seller」必須是文字');
        if (typeof p.title !== 'string') return fail('欄位「title」必須是文字');
        if (!isInt(p.startPrice)) return fail('欄位「startPrice」必須是整數');
        if (!isInt(p.minIncrement)) return fail('欄位「minIncrement」必須是整數');
        if (!isInt(p.durationMinutes)) return fail('欄位「durationMinutes」必須是整數');
        const t0 = nowMs();
        const r = this.system.listItem(p.seller, p.title.trim(), String(p.description || '').trim(),
            p.startPrice, p.minIncrement, p.durationMinutes);
        if (!r.ok) return fail(r.message);
        this._persist();
        return this._tail({ ok: true, message: r.message, id: r.id }, t0);
    }

    async placeBid(p) {
        if (typeof p.bidder !== 'string') return fail('欄位「bidder」必須是文字');
        if (!isInt(p.amount)) return fail('欄位「amount」必須是整數');
        const t0 = nowMs();
        const r = this.system.placeBid(p.bidder, p.itemId, p.amount);
        if (!r.ok) return fail(r.message);
        this._persist();
        return this._tail({ ok: true, message: r.message, id: r.id, extended: r.message.indexOf('延長') >= 0 }, t0);
    }

    async cancelBid(p) {
        if (typeof p.bidder !== 'string') return fail('欄位「bidder」必須是文字');
        const t0 = nowMs();
        const r = this.system.cancelBid(p.bidder, p.itemId);
        if (!r.ok) return fail(r.message);
        this._persist();
        return this._tail({ ok: true, message: r.message, id: r.id }, t0);
    }

    async upcoming(limit) {
        const n = limit === undefined ? 8 : limit;
        if (!isInt(n) || n < 0 || n > 100000) return fail('limit 必須在 0 到 100000 之間（0 = 全部）');
        const t0 = nowMs();
        const ids = this.system.upcomingItems(n);
        return this._tail({ ok: true, items: this._items(ids) }, t0);
    }

    async range(t1, t2) {
        if (!isInt(t1) || !isInt(t2)) return fail('t1、t2 必須是整數');
        const t0 = nowMs();
        const ids = this.system.itemsEndingBetween(t1, t2);
        return this._tail({ ok: true, t1: t1, t2: t2, items: this._items(ids) }, t0);
    }

    _clockResult(r, t0) {
        if (!r.ok) return fail(r.message);
        const closed = [];
        const ids = this.system.lastClosedItems();
        for (let i = 0; i < ids.size(); i++) {
            const item = this.system.findItem(ids.get(i));
            if (item !== null) closed.push({ itemId: item.itemId, title: item.title, winner: item.winner, finalPrice: item.finalPrice });
        }
        this._persist();
        return this._tail({ ok: true, message: r.message, id: r.id, closed: closed }, t0);
    }

    async advance(minutes) {
        if (!isInt(minutes)) return fail('欄位「minutes」必須是整數');
        const t0 = nowMs();
        return this._clockResult(this.system.advanceTime(minutes), t0);
    }

    async advanceNext() {
        const t0 = nowMs();
        return this._clockResult(this.system.advanceToNextEnd(), t0);
    }

    async saveText() {
        const t0 = nowMs();
        return this._tail({ ok: true, text: this.system.saveToString() }, t0);
    }

    async loadText(text) {
        const t0 = nowMs();
        const r = this.system.loadFromString(String(text));
        if (!r.ok) return fail(r.message);
        this._persist();
        return this._tail({ ok: true, message: r.message }, t0);
    }

    async resetSample() {
        const t0 = nowMs();
        const r = this.system.loadSampleData();
        this._persist();
        return this._tail({ ok: true, message: r.message }, t0);
    }

    // 資料結構快照：欄位與 C++ 後端的 GET /api/ds 相同（source = 'js'）
    async ds() {
        const t0 = nowMs();
        const s = this.system;
        const table = s.itemTable();
        let collisions = 0;
        const buckets = [];
        for (let i = 0; i < table.bucketCount(); i++) {
            const length = table.bucketLength(i);
            if (length > 1) collisions += length - 1;
            const chain = [];
            table.forEachInBucket(i, (key) => { chain.push(key); });
            buckets.push(chain);
        }
        const users = s.userTable();
        const tree = s.endTimeTree();
        const rows = toArray(tree.layout()).map((e) => ({
            endTime: e.key.endTime, itemId: e.value, depth: e.depth, rank: e.rank, parentRank: e.parentRank,
        }));
        const heaps = [];
        const all = s.allItemIds();
        for (let i = 0; i < all.size(); i++) {
            const item = s.findItem(all.get(i));
            if (item === null) continue;
            const bids = [];
            for (let k = 0; k < item.bidHeap.size(); k++) {
                const b = item.bidHeap.at(k);
                bids.push({ bidId: b.bidId, bidder: b.bidder, amount: b.amount, time: b.time });
            }
            heaps.push({
                itemId: item.itemId, title: item.title, status: item.status === ITEM_OPEN ? 'open' : 'closed',
                size: item.bidHeap.size(), bids: bids,
            });
        }
        return this._tail({
            ok: true, source: 'js',
            itemTable: {
                size: table.size(), bucketCount: table.bucketCount(), loadFactor: table.loadFactor(),
                maxChain: table.maxChainLength(), buckets: buckets, collisions: collisions,
            },
            userTable: { size: users.size(), bucketCount: users.bucketCount(), loadFactor: users.loadFactor(), maxChain: users.maxChainLength() },
            tree: { size: tree.size(), height: tree.height(), rows: rows },
            heaps: heaps,
            titleIndex: { tokens: s.titleIndexTokenCount() },
            rules: { cancelLockMinutes: CANCEL_LOCK_MINUTES, softCloseWindow: SOFT_CLOSE_WINDOW },
        }, t0);
    }

    subscribe() {
        return () => {};
    }
}
