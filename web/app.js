// app.js — 網頁介面邏輯
//
// 這個檔案只負責「畫面」：讀使用者操作 → 透過 backend 介面（非同步）取得資料 → 把結果畫出來。
// backend 有兩種實作，介面與回傳的 JSON 欄位完全相同（見 js/backend/）：
//   - RemoteBackend：呼叫 C++ 本機後端（http://127.0.0.1:8080/api/...），資料與規則在 C++ 核心
//   - LocalBackend ：直接呼叫 js/core/ 的 JS 核心（瀏覽器內模式；GitHub Pages 上就是這個）
// 啟動時先問 /api/health，連得上就用後端模式，連不上就退回瀏覽器內模式（?mode=local / ?mode=remote 可強制指定）。
// 所有業務規則與資料結構都在核心（C++ core/ 與 js/core/ 一比一對應）。
// 注意：資料結構的限制（不准用 Map/Set/sort 等）只針對核心；這裡是介面程式，可以自由使用 JS。

import { CANCEL_LOCK_MINUTES, SOFT_CLOSE_WINDOW } from './js/core/AuctionSystem.js';
import { chooseBackend } from './js/backend/index.js';

// ---------------------------------------------------------------- 狀態

const USER_KEY = 'bidding-system:user:v1';

let backend = null;                     // LocalBackend 或 RemoteBackend（boot() 決定）
const state = {
    user: '',            // 目前使用者
    view: 'list',        // list | sell | mine | ds
    search: '',
    sort: 'listing',     // listing | price | bids | end
    order: 'asc',
    openOnly: false,
    detailId: null,      // 詳情視窗顯示的商品 ID
    heapItemId: null,    // 資料結構檢視：要看哪件商品的 Heap
    rangeResult: null,   // 側欄範圍查詢的條件 { t1, t2 }（結果每次重畫時重新查）
    now: 0,              // 模擬時鐘（每次重畫時從後端讀）
};

// 本次操作的說明（顯示在底部操作列）
const OPS = {
    register: ['註冊使用者', 'HashTable.insert', 'O(1) 平均'],
    switchUser: ['切換使用者', 'HashTable.find', 'O(1) 平均'],
    list: ['刊登商品', 'HashTable.insert + AVL.insert（旋轉維持平衡）＋ 標題倒排索引', 'O(log n + L) 平均'],
    bid: ['出價', 'MaxHeap.push + LinkedList.pushFront ＋ HashTable（是否出價過、有效出價索引）', 'O(log n)'],
    cancel: ['撤回出價', 'HashTable 取出自己最新的有效出價 ＋ MaxHeap.removeById（結標前 10 分鐘內不可撤）', 'O(log n)'],
    advance: ['時鐘快轉／自動結標', 'AVL.popMin（每件）＋ 堆頂決定得標者', 'O(k log n)'],
    search: ['關鍵字搜尋', '標題倒排索引（bigram／unigram）取交集＋子字串驗證', 'O(c·m)，c = 候選數'],
    sort: ['商品排序', 'sortedSearch：先過濾、再對符合的 k 件 mergeSort（穩定）', 'O(k log k)'],
    open: ['查看商品', 'HashTable.find＋Heap 堆頂＋LinkedList 走訪', 'O(1) 平均 + O(m)'],
    upcoming: ['即將結標列表', 'AVL.inorderWhile（取到 8 件就提早停止）', 'O(log n + k)'],
    range: ['時段範圍查詢', 'AVL.rangeQuery', 'O(log n + k)'],
    reset: ['重設為範例資料', '批次刊登與出價（HashTable、AVL、MaxHeap、LinkedList）', 'O(n log n)'],
    mine: ['我的頁面', 'HashTable.find ＋ DynArray 走訪', 'O(1) 平均 + O(k)'],
    ds: ['資料結構檢視', 'HashTable.forEachInBucket ＋ AVL.layout ＋ Heap 陣列（唯讀走訪）', 'O(n)'],
    save: ['匯出／匯入存檔', 'saveToString／loadFromString（重播出價、重建索引）', 'O(n log n)'],
};

// ---------------------------------------------------------------- 小工具

function $(selector) { return document.querySelector(selector); }

// 把使用者輸入的文字轉成安全的 HTML（避免 XSS）
function esc(text) {
    return String(text)
        .replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;')
        .replace(/"/g, '&quot;').replace(/'/g, '&#39;');
}

function money(n) { return n.toLocaleString('en-US'); }

// 分鐘 -> 「1 天 2 小時 5 分」
function fmtDuration(minutes) {
    if (minutes <= 0) return '0 分';
    const days = Math.floor(minutes / 1440);
    const hours = Math.floor((minutes % 1440) / 60);
    const mins = minutes % 60;
    let text = '';
    if (days > 0) text += days + ' 天 ';
    if (hours > 0) text += hours + ' 小時 ';
    if (mins > 0 || text === '') text += mins + ' 分';
    return text.trim();
}

// 目前使用者：瀏覽器內模式存在 localStorage（重新整理後還在）；後端模式存在 sessionStorage，
// 這樣「每個分頁／視窗各自是一位使用者」，開兩個視窗就能示範 alice 與 bob 互相競標。
function userStorage() {
    try { return backend !== null && backend.mode === 'remote' ? window.sessionStorage : window.localStorage; } catch (e) { return null; }
}
function loadUser() {
    const store = userStorage();
    try { return store === null ? null : store.getItem(USER_KEY); } catch (e) { return null; }
}
function saveUser() {
    const store = userStorage();
    try { if (store !== null) store.setItem(USER_KEY, state.user); } catch (e) { /* 隱私模式等情況下無法存檔，略過 */ }
}

// 內容沒變就不重寫 innerHTML：避免閃爍、保留捲動位置與下拉選單的開啟狀態
function setHtml(el, html) {
    if (el.__html === html) return;
    el.__html = html;
    el.innerHTML = html;
}

let toastTimer = null;
function toast(message, ok) {
    const el = $('#toast');
    el.textContent = message;
    el.className = 'toast ' + (ok ? 'ok' : 'error');
    el.hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => { el.hidden = true; }, ok ? 2600 : 4500);
}

// 底部操作列。elapsed = 前端量到的整段時間；serverMs = 核心（C++ 或 JS）實際執行的時間（沒有就不顯示）
function showOp(op, elapsedMs, serverMs) {
    let timing;
    if (backend !== null && backend.mode === 'remote' && typeof serverMs === 'number') {
        timing = '（C++ 後端實測 ' + serverMs.toFixed(3) + ' ms，含網路往返 ' + elapsedMs.toFixed(1) + ' ms）';
    } else {
        const ms = typeof serverMs === 'number' ? serverMs : elapsedMs;
        timing = '（實測 ' + ms.toFixed(3) + ' ms）';
    }
    $('#opText').innerHTML =
        esc(op[0]) + ' — ' + esc(op[1]) + '，複雜度 <span class="cx">' + esc(op[2]) + '</span>' +
        ' <span class="ms">' + timing + '</span>';
}

// 統一的操作流程：執行 → 重畫 → 顯示本次操作與複雜度 → 成功／失敗提示
// fn 是 async 函式，回傳 { ok, message, ... }（或 null，代表「純查詢」：此時顯示重畫時那次查詢的耗時）
async function perform(op, fn) {
    const t0 = performance.now();
    const result = await fn();
    const t1 = performance.now();
    const info = await renderAll();
    if (result === null || result === undefined) {
        showOp(op, info.elapsed, info.serverMs);
    } else {
        showOp(op, t1 - t0, result.serverMs);
        if (result.ok === false) {
            toast(result.message, false);
        } else if (result.ok === true && result.message) {
            toast(result.message, true);
        }
    }
    return result;
}

// ---------------------------------------------------------------- 商品顯示（item 是後端回傳的 JSON，欄位見 docs/backend.md）

function isOpen(item) { return item.status === 'open'; }

function statusBadge(item) {
    if (isOpen(item)) return '<span class="badge badge-open">進行中</span>';
    if (item.winner === '') return '<span class="badge badge-unsold">流標</span>';
    return '<span class="badge badge-sold">已成交</span>';
}

function remainingText(item) {
    const left = item.endTime - state.now;
    const urgent = left <= 60 ? ' urgent' : '';
    return '<span class="' + urgent.trim() + '">剩餘 ' + esc(fmtDuration(left)) + '</span>';
}

function itemCard(item) {
    const label = isOpen(item)
        ? (item.top ? '目前最高價' : '起標價')
        : (item.winner === '' ? '起標價' : '得標價');
    const shown = isOpen(item) || item.winner === '' ? item.currentPrice : item.finalPrice;
    const foot = isOpen(item)
        ? remainingText(item)
        : (item.winner === '' ? '無人出價' : '得標：' + esc(item.winner));
    return '<button type="button" class="card" data-action="open-item" data-id="' + item.itemId + '">' +
        '<div class="card-head"><span class="card-title">' + esc(item.title) + '</span>' + statusBadge(item) + '</div>' +
        '<div class="card-id">#' + item.itemId + ' · 賣家 ' + esc(item.seller) + '</div>' +
        '<div class="price">' + money(shown) + '<small>元 · ' + label + '</small></div>' +
        '<div class="card-meta"><span>有效出價 ' + item.bidCount + ' 筆</span>' + foot + '</div>' +
        '</button>';
}

// ---------------------------------------------------------------- 各區塊繪製

function renderTop(st) {
    let html = '<option value="">（尚未選擇）</option>';
    for (const name of st.users) {
        html += '<option value="' + esc(name) + '"' + (name === state.user ? ' selected' : '') + '>' + esc(name) + '</option>';
    }
    const select = $('#userSelect');
    if (select.__html !== html) {
        select.__html = html;
        select.innerHTML = html;
    }
    $('#clockText').textContent = '第 ' + state.now + ' 分鐘（' + fmtDuration(state.now) + '）';
    $('#sellerName').textContent = state.user === '' ? '（請先選擇使用者）' : state.user;
}

function renderList(result) {
    if (!result.ok) {
        setHtml($('#itemGrid'), '<div class="empty">' + esc(result.message) + '</div>');
        return;
    }
    if (result.items.length === 0) {
        setHtml($('#itemGrid'), '<div class="empty">沒有符合條件的商品</div>');
        return;
    }
    let html = '';
    for (const item of result.items) html += itemCard(item);
    setHtml($('#itemGrid'), html);
}

function miniRow(item, whenText) {
    return '<li data-action="open-item" data-id="' + item.itemId + '"><span class="name">#' + item.itemId + ' ' +
        esc(item.title) + '</span><span class="when">' + whenText + '</span></li>';
}

function renderSide(upcoming, range) {
    // 即將結標：AVL 中序走訪，取到最近的 8 件就停止
    let html = '';
    if (upcoming.ok) {
        for (const item of upcoming.items) html += miniRow(item, '剩 ' + esc(fmtDuration(item.endTime - state.now)));
    }
    setHtml($('#upcomingList'), html || '<li class="none">目前沒有進行中的商品</li>');

    // 範圍查詢結果
    if (state.rangeResult === null || range === null) {
        setHtml($('#rangeResult'), '<li class="none">輸入時間範圍後按「查詢」</li>');
    } else if (!range.ok) {
        setHtml($('#rangeResult'), '<li class="none">' + esc(range.message) + '</li>');
    } else {
        let rows = '';
        for (const item of range.items) rows += miniRow(item, '第 ' + item.endTime + ' 分');
        setHtml($('#rangeResult'), rows ||
            '<li class="none">第 ' + state.rangeResult.t1 + '～' + state.rangeResult.t2 + ' 分沒有結標的商品</li>');
    }
}

function itemRow(item) {
    const foot = isOpen(item)
        ? '目前 ' + money(item.currentPrice) + ' 元 · ' + remainingText(item)
        : (item.winner === '' ? '流標' : '得標 ' + esc(item.winner) + ' ' + money(item.finalPrice) + ' 元');
    return '<div class="row" data-action="open-item" data-id="' + item.itemId + '">' +
        '<span class="grow">#' + item.itemId + ' ' + esc(item.title) + '</span>' + statusBadge(item) +
        '<span class="note">' + foot + '</span></div>';
}

function mineBlock(title, tag, items) {
    let rows = '';
    for (const item of items) rows += itemRow(item);
    return '<section class="panel mine-block"><h2>' + title + ' <span class="tag">' + tag + '</span> <span class="muted">（' +
        items.length + '）</span></h2><div class="row-list">' + (rows || '<div class="empty">沒有資料</div>') + '</div></section>';
}

function renderMine(page) {
    if (state.user === '' || page === null || !page.ok) {
        setHtml($('#mineContent'), '<div class="empty">請先在上方選擇（或註冊）使用者，才能看到「我的頁面」。</div>');
        return;
    }
    setHtml($('#mineContent'),
        '<p class="muted">使用者 <strong>' + esc(page.username) + '</strong> 的頁面</p>' +
        mineBlock('我賣的', 'DynArray', page.selling) +
        mineBlock('我出價過的', 'DynArray', page.bidding) +
        mineBlock('我得標的', 'DynArray', page.won));
}

// ---------------------------------------------------------------- 商品詳情

function renderDetail(detail, users) {
    const overlay = $('#detailOverlay');
    if (state.detailId === null) {
        overlay.hidden = true;
        return;
    }
    if (detail === null || !detail.ok) {
        state.detailId = null;
        overlay.hidden = true;
        return;
    }
    const item = detail.item;
    const top = item.top;
    const history = detail.history;
    const open = isOpen(item);
    const hasUser = state.user !== '' && users.indexOf(state.user) >= 0;

    let topLine;
    if (top) {
        topLine = money(top.amount) + ' 元 <span class="note">（' + esc(top.bidder) + '，第 ' + top.time + ' 分）</span>';
    } else {
        topLine = '尚無有效出價';
    }

    // 出價區
    let bidArea = '';
    if (open) {
        if (!hasUser) {
            bidArea = '<div class="bid-form"><span class="note">請先在上方選擇使用者，才能出價。</span></div>';
        } else if (item.seller === state.user) {
            bidArea = '<div class="bid-form"><span class="note">您是這件商品的賣家，不能出價。</span></div>';
        } else {
            const min = item.minNextBid;
            let hasActive = false;
            for (const b of history) {
                if (b.active && b.bidder === state.user) hasActive = true;
            }
            bidArea = '<form class="bid-form" data-form="bid" data-id="' + item.itemId + '">' +
                '<label for="bidAmount">出價金額（元）</label>' +
                '<input id="bidAmount" name="amount" type="number" step="1" value="' + min + '" required>' +
                '<button type="submit" class="btn btn-primary">出價</button>' +
                (hasActive ? '<button type="button" class="btn btn-danger" data-action="cancel-bid" data-id="' + item.itemId + '">撤回我的最新出價</button>' : '') +
                '<span class="note">最低可出價 <strong>' + money(min) + '</strong> 元' +
                (top ? '（最高價 ' + money(top.amount) + ' ＋ 最小加價 ' + money(item.minIncrement) + '）' : '（起標價）') + '</span>' +
                '<span class="note">規則：結標前 ' + CANCEL_LOCK_MINUTES + ' 分鐘內不可撤回出價；結標前不到 ' + SOFT_CLOSE_WINDOW +
                ' 分鐘出價，結標時間會自動延長為出價時間＋' + SOFT_CLOSE_WINDOW + ' 分鐘。</span>' +
                '</form>';
        }
    } else {
        bidArea = '<div class="bid-form"><span class="note">此商品已結標，無法出價。</span></div>';
    }

    let historyRows = '';
    for (const b of history) {
        const isTop = top !== null && top.bidId === b.bidId;
        historyRows += '<li class="' + (b.active ? '' : 'cancelled') + (isTop ? ' top' : '') + '">' +
            '<span class="amount">' + money(b.amount) + ' 元</span><span>' + esc(b.bidder) + '</span>' +
            (b.active ? '' : '<span class="badge badge-cancel">已撤標</span>') +
            (isTop ? '<span class="badge badge-open">目前最高</span>' : '') +
            '<span class="time">第 ' + b.time + ' 分</span></li>';
    }

    let resultLine = '';
    if (!open) {
        resultLine = item.winner === ''
            ? '<div><div class="k">結標結果</div><div class="v">流標（無人出價）</div></div>'
            : '<div><div class="k">得標者</div><div class="v">' + esc(item.winner) + '</div></div>' +
              '<div><div class="k">得標價</div><div class="v">' + money(item.finalPrice) + ' 元</div></div>';
    }

    const html =
        '<div class="detail-head"><h2 id="detailTitle">' + esc(item.title) + '</h2>' + statusBadge(item) +
        '<span class="card-id">#' + item.itemId + '</span></div>' +
        '<p class="muted">賣家 <strong>' + esc(item.seller) + '</strong>　' + esc(item.description) + '</p>' +
        '<div class="kv">' +
        '<div><div class="k">目前最高出價</div><div class="v">' + topLine + '</div></div>' +
        '<div><div class="k">起標價／最小加價</div><div class="v">' + money(item.startPrice) + ' / ' + money(item.minIncrement) + '</div></div>' +
        '<div><div class="k">結標時間</div><div class="v">第 ' + item.endTime + ' 分' +
        (open ? '<div class="note">剩餘 ' + esc(fmtDuration(item.endTime - state.now)) + '</div>' : '') + '</div></div>' +
        resultLine + '</div>' +
        bidArea +
        '<h3>出價歷史 <span class="tag">LinkedList 由新到舊</span> <span class="muted">共 ' + history.length + ' 筆</span></h3>' +
        (historyRows ? '<ul class="history">' + historyRows + '</ul>' : '<p class="note">還沒有人出價。</p>') +
        '<p style="margin-top:14px"><button type="button" class="btn" data-action="view-heap" data-id="' + item.itemId +
        '">在「資料結構檢視」看這件商品的 Max-Heap</button></p>';

    // 別人出價時畫面會被即時更新：如果使用者正在輸入出價金額，更新後把他輸入到一半的數字放回去
    const typing = document.activeElement && document.activeElement.id === 'bidAmount' ? document.activeElement.value : null;
    const body = $('#detailBody');
    const changed = body.__html !== html;
    setHtml(body, html);
    if (changed && typing !== null) {
        const input = document.getElementById('bidAmount');
        if (input !== null) {
            input.value = typing;
            input.focus();
        }
    }
    overlay.hidden = false;
}

// ---------------------------------------------------------------- 資料結構檢視（資料來自 backend.ds() 的快照）

function heapSvg(heap) {
    const bids = heap.bids;
    const shown = Math.min(bids.length, 31);          // 最多畫 5 層
    if (shown === 0) {
        return '<div class="empty">這件商品目前沒有有效出價，Heap 是空的。</div>';
    }
    const width = 640;
    const rowHeight = 66;
    const levels = Math.floor(Math.log2(shown)) + 1;
    const height = levels * rowHeight + 20;
    const xs = [];
    const ys = [];
    for (let i = 0; i < shown; i++) {
        const level = Math.floor(Math.log2(i + 1));
        const indexInLevel = i - (Math.pow(2, level) - 1);
        xs.push(((indexInLevel + 0.5) / Math.pow(2, level)) * width);
        ys.push(level * rowHeight + 32);
    }
    let svg = '<svg class="fluid" viewBox="0 0 ' + width + ' ' + height + '" role="img" aria-label="Max-Heap 樹狀圖">';
    for (let i = 1; i < shown; i++) {
        const p = Math.floor((i - 1) / 2);
        svg += '<line class="edge" x1="' + xs[p] + '" y1="' + ys[p] + '" x2="' + xs[i] + '" y2="' + ys[i] + '"/>';
    }
    for (let i = 0; i < shown; i++) {
        const bid = bids[i];
        svg += '<circle class="' + (i === 0 ? 'node-top' : 'node') + '" cx="' + xs[i] + '" cy="' + ys[i] + '" r="24"/>' +
            '<text x="' + xs[i] + '" y="' + (ys[i] + 4) + '" text-anchor="middle" font-size="12" font-weight="700">' + money(bid.amount) + '</text>' +
            '<text class="svg-sub" x="' + xs[i] + '" y="' + (ys[i] + 38) + '" text-anchor="middle">' + esc(bid.bidder) + '</text>';
    }
    svg += '</svg>';
    let arrayLine = '';
    for (let i = 0; i < bids.length; i++) {
        arrayLine += '[' + i + ']' + bids[i].amount + ' ';
    }
    return '<div class="svg-wrap">' + svg + '</div>' +
        '<p class="array-line">底層陣列（層序）：' + esc(arrayLine.trim()) + '</p>' +
        (bids.length > shown ? '<p class="note">只畫前 ' + shown + ' 個節點（共 ' + bids.length + ' 筆）。</p>' : '');
}

function hashView(ds) {
    const table = ds.itemTable;
    let cells = '';
    for (let i = 0; i < table.buckets.length; i++) {
        const chainIds = table.buckets[i];
        let chain = '';
        for (const id of chainIds) chain += '<span class="link">#' + id + '</span>';
        cells += '<div class="bucket l' + Math.min(chainIds.length, 3) + '" title="bucket ' + i + '：鏈長度 ' + chainIds.length + '">' +
            '<span class="idx">[' + i + ']</span> ' + chain + '</div>';
    }
    return '<div class="stat-row">' +
        '<span>元素數 <b>' + table.size + '</b></span>' +
        '<span>bucket 數 <b>' + table.bucketCount + '</b></span>' +
        '<span>負載因子 <b>' + table.loadFactor.toFixed(3) + '</b>（超過 0.75 就 rehash，容量翻倍）</span>' +
        '<span>最長鏈 <b>' + table.maxChain + '</b></span>' +
        '<span>發生碰撞的元素 <b>' + table.collisions + '</b></span></div>' +
        '<div class="bucket-grid">' + cells + '</div>' +
        '<p class="note">每一格是一個 bucket，藍色標籤是掛在這一格鏈上的商品 ID；黃底代表這條鏈有 2 筆以上（發生碰撞）。使用者表（HashTable&lt;string, User&gt;）：' +
        ds.userTable.size + ' 位、' + ds.userTable.bucketCount + ' 個 bucket。</p>';
}

function bstView(ds) {
    const tree = ds.tree;
    if (tree.size === 0) {
        return '<div class="empty">目前沒有進行中的商品，AVL 樹是空的。</div>';
    }
    const rows = tree.rows;
    const gap = rows.length > 40 ? 34 : 50;
    const levelHeight = 62;
    let maxDepth = 0;
    for (let i = 0; i < rows.length; i++) if (rows[i].depth > maxDepth) maxDepth = rows[i].depth;
    const width = Math.max(300, rows.length * gap + 30);
    const height = maxDepth * levelHeight + 20;
    const x = (r) => 24 + r.rank * gap;
    const y = (r) => 28 + (r.depth - 1) * levelHeight;
    let svg = '<svg viewBox="0 0 ' + width + ' ' + height + '" width="' + width + '" height="' + height + '" role="img" aria-label="AVL 樹狀圖">';
    for (let i = 0; i < rows.length; i++) {
        if (rows[i].parentRank >= 0) {
            const p = rows[rows[i].parentRank];
            svg += '<line class="edge" x1="' + x(p) + '" y1="' + y(p) + '" x2="' + x(rows[i]) + '" y2="' + y(rows[i]) + '"/>';
        }
    }
    for (let i = 0; i < rows.length; i++) {
        const r = rows[i];
        svg += '<circle class="' + (r.depth === 1 ? 'node-top' : 'node') + '" cx="' + x(r) + '" cy="' + y(r) + '" r="19"/>' +
            '<text x="' + x(r) + '" y="' + (y(r) + 4) + '" text-anchor="middle" font-size="11" font-weight="700">#' + r.itemId + '</text>' +
            '<text class="svg-sub" x="' + x(r) + '" y="' + (y(r) + 33) + '" text-anchor="middle">@' + r.endTime + '</text>';
    }
    svg += '</svg>';
    return '<div class="stat-row"><span>節點數（進行中商品）<b>' + tree.size + '</b></span><span>樹高 <b>' + tree.height +
        '</b>（理想 ' + Math.ceil(Math.log2(tree.size + 1)) + '）</span></div>' +
        '<div class="svg-wrap">' + svg + '</div>' +
        '<p class="note">節點內是商品 ID，下方 @ 是結標時間（key = (結標時間, 商品ID)）。由左到右就是中序走訪＝依結標時間排序；根節點以綠色粗框標示。' +
        '這是 AVL 自平衡樹：每次插入／刪除後都會檢查平衡因子並旋轉，即使商品結標時間依序遞增（未平衡 BST 會退化成一條鏈、樹高 = 節點數），樹高仍保持 O(log n)。</p>';
}

function complexityTable() {
    return '<table class="table"><thead><tr><th>功能</th><th>資料結構與操作</th><th>複雜度</th></tr></thead><tbody>' +
        '<tr><td>依 ID 查商品／使用者</td><td>HashTable.find</td><td>O(1) 平均，最差 O(n)</td></tr>' +
        '<tr><td>出價</td><td>MaxHeap.push ＋ LinkedList.pushFront ＋ HashTable 索引</td><td>O(log n)</td></tr>' +
        '<tr><td>查目前最高價</td><td>MaxHeap.top（堆頂）</td><td>O(1)</td></tr>' +
        '<tr><td>撤回出價</td><td>HashTable 有效出價索引 ＋ MaxHeap.removeById</td><td>O(log n)</td></tr>' +
        '<tr><td>出價歷史</td><td>LinkedList 走訪</td><td>O(m)</td></tr>' +
        '<tr><td>即將結標列表</td><td>AVL.inorderWhile（提早停止）</td><td>O(log n + k)</td></tr>' +
        '<tr><td>時段範圍查詢</td><td>AVL.rangeQuery</td><td>O(log n + k)</td></tr>' +
        '<tr><td>結標</td><td>AVL.popMin ＋ MaxHeap.top</td><td>O(log n) 每件</td></tr>' +
        '<tr><td>商品排序</td><td>mergeSort（穩定）；搜尋＋排序只排序符合的 k 件</td><td>O(n log n)／O(k log k)</td></tr>' +
        '<tr><td>關鍵字搜尋</td><td>標題倒排索引（bigram／unigram）取交集 ＋ 子字串驗證</td><td>O(c·m)，c = 候選數</td></tr>' +
        '</tbody></table>';
}

function renderDS(ds) {
    if (ds === null || !ds.ok) {
        setHtml($('#dsContent'), '<div class="empty">' + esc(ds === null ? '' : ds.message) + '</div>');
        return;
    }
    const heaps = ds.heaps;
    let heap = null;
    for (const h of heaps) if (h.itemId === state.heapItemId) heap = h;
    if (heap === null) {
        // 預設挑出價最多的商品（Demo 比較有看頭）
        for (const h of heaps) if (heap === null || h.size > heap.size) heap = h;
        state.heapItemId = heap === null ? null : heap.itemId;
    }
    let options = '';
    for (const h of heaps) {
        options += '<option value="' + h.itemId + '"' + (h.itemId === state.heapItemId ? ' selected' : '') + '>#' +
            h.itemId + ' ' + esc(h.title) + '（有效出價 ' + h.size + ' 筆）</option>';
    }
    const source = ds.source === 'cpp'
        ? '<span class="source source-cpp">來源：C++ 後端（核心 core/ 即時走訪）</span>'
        : '<span class="source source-js">來源：瀏覽器內 JS 核心</span>';
    setHtml($('#dsContent'), '<p class="ds-source">' + source + '</p><div class="ds-grid">' +
        '<section class="panel"><h2>Max-Heap：每件商品的有效出價 <span class="tag">堆頂 = 目前最高價</span></h2>' +
        '<p><label class="field-inline" for="heapSelect">選擇商品　</label><select id="heapSelect">' + options + '</select></p>' +
        (heap ? heapSvg(heap) : '<div class="empty">沒有商品</div>') +
        '<p class="note">金額高者在上；同價時「時間早者優先」。撤標時用「出價編號 → 陣列位置」的位置表（陣列直接定址）直接找到並刪除。</p></section>' +
        '<section class="panel"><h2>Hash Table：商品 ID → 商品 <span class="tag">separate chaining</span></h2>' + hashView(ds) + '</section>' +
        '<section class="panel"><h2>AVL 樹：進行中商品（依結標時間） <span class="tag">自平衡</span></h2>' + bstView(ds) + '</section>' +
        '<section class="panel"><h2>各功能的資料結構與時間複雜度</h2>' + complexityTable() + '</section>' +
        '</div>');
}

// ---------------------------------------------------------------- 總繪製

function renderTabs() {
    const tabs = document.querySelectorAll('.tab');
    for (let i = 0; i < tabs.length; i++) {
        tabs[i].setAttribute('aria-selected', tabs[i].dataset.view === state.view ? 'true' : 'false');
    }
    const views = ['list', 'sell', 'mine', 'ds'];
    for (let i = 0; i < views.length; i++) {
        $('#view-' + views[i]).hidden = (views[i] !== state.view);
    }
}

function renderBadge(connected) {
    const el = $('#modeBadge');
    if (backend === null) return;
    if (backend.mode === 'remote') {
        el.className = 'mode-badge ' + (connected ? 'mode-remote' : 'mode-lost');
        el.textContent = connected ? backend.label : '後端已中斷（重新連線中…）';
        el.title = connected
            ? '資料與規則都在 C++ 後端（127.0.0.1），兩個視窗共用同一份資料；變動會即時推送到所有視窗'
            : '連不到 C++ 後端，請確認後端視窗還在執行；恢復後會自動更新';
    } else {
        el.className = 'mode-badge mode-local';
        el.textContent = backend.label;
        el.title = '資料與規則都在這個瀏覽器分頁裡（JavaScript 核心）；存在 localStorage，不需要任何伺服器';
    }
}

// 重畫整個畫面。每次呼叫都有一個序號：較舊的呼叫在資料回來時發現自己已過期就放棄，避免舊資料蓋掉新資料。
// 回傳 { elapsed, serverMs }：主要查詢（目前分頁的資料）花的時間，給「純查詢」操作顯示用。
let renderSeq = 0;
let connected = true;                                  // 後端目前連得上嗎（只在後端模式有意義）
async function renderAll() {
    const seq = ++renderSeq;
    const t0 = performance.now();
    const stale = { elapsed: 0, serverMs: undefined };
    const st = await backend.state();
    if (seq !== renderSeq) return stale;
    if (!st.ok) {
        renderBadge(false);
        if (st.networkError && connected) toast(st.message, false);          // 只在「剛斷線」時提示一次
        if (st.networkError) connected = false;
        return stale;
    }
    renderBadge(true);
    if (!connected) toast('已重新連上後端', true);
    connected = true;
    state.now = st.now;
    if (state.user !== '' && st.users.indexOf(state.user) < 0) {
        state.user = '';                       // 使用者已不存在（例如後端被重設）
        saveUser();
    }

    const jobs = { upcoming: backend.upcoming(8) };
    if (state.view === 'list') {
        jobs.list = backend.listItems({ q: state.search, sort: state.sort, order: state.order, openOnly: state.openOnly });
    }
    if (state.view === 'mine' && state.user !== '') jobs.mine = backend.userPage(state.user);
    if (state.view === 'ds') jobs.ds = backend.ds();
    if (state.rangeResult !== null) jobs.range = backend.range(state.rangeResult.t1, state.rangeResult.t2);
    if (state.detailId !== null) jobs.detail = backend.getItem(state.detailId);
    const names = Object.keys(jobs);
    const values = await Promise.all(names.map((name) => jobs[name]));
    if (seq !== renderSeq) return stale;
    const data = {};
    names.forEach((name, i) => { data[name] = values[i]; });

    renderTop(st);
    renderTabs();
    if (state.view === 'list') renderList(data.list);
    if (state.view === 'mine') renderMine(data.mine === undefined ? null : data.mine);
    if (state.view === 'ds') renderDS(data.ds);
    renderSide(data.upcoming, data.range === undefined ? null : data.range);
    renderDetail(data.detail === undefined ? null : data.detail, st.users);

    const main = data.list || data.mine || data.ds || data.upcoming;
    return { elapsed: performance.now() - t0, serverMs: main ? main.serverMs : undefined };
}

// ---------------------------------------------------------------- 事件

async function setView(view) {
    state.view = view;
    const info = await renderAll();
    if (view === 'mine') showOp(OPS.mine, info.elapsed, info.serverMs);
    if (view === 'ds') showOp(OPS.ds, info.elapsed, info.serverMs);
}

async function advance(minutes) {
    await perform(OPS.advance, async () => {
        const result = await backend.advance(minutes);
        return result.ok ? describeClosed(result) : result;
    });
}

// 把本次結標的商品列在提示訊息裡
function describeClosed(result) {
    let text = result.message;
    for (const c of result.closed) {
        text += '\n#' + c.itemId + ' ' + c.title + '：' +
            (c.winner === '' ? '流標' : c.winner + ' 以 ' + money(c.finalPrice) + ' 元得標');
    }
    return Object.assign({}, result, { message: text });
}

document.addEventListener('click', async (event) => {
    const target = event.target.closest('[data-action], [data-view]');
    if (target === null) {
        if (event.target.id === 'detailOverlay') closeDetail();
        return;
    }
    if (target.dataset.view) {
        await setView(target.dataset.view);
        return;
    }
    const action = target.dataset.action;
    const id = target.dataset.id === undefined ? null : Number(target.dataset.id);
    if (action === 'open-item') {
        state.detailId = id;
        const info = await renderAll();
        showOp(OPS.open, info.elapsed, info.serverMs);
    } else if (action === 'close-detail') {
        closeDetail();
    } else if (action === 'cancel-bid') {
        await perform(OPS.cancel, () => backend.cancelBid({ itemId: id, bidder: state.user }));
    } else if (action === 'advance') {
        await advance(Number(target.dataset.minutes));
    } else if (action === 'advance-next') {
        await perform(OPS.advance, async () => {
            const result = await backend.advanceNext();
            return result.ok ? describeClosed(result) : result;
        });
    } else if (action === 'advance-custom') {
        const value = Number($('#customMinutes').value);
        $('#customMinutes').value = '';
        await advance(value);
    } else if (action === 'reset') {
        if (window.confirm('這會清除目前所有資料並載入範例資料，確定嗎？')) {
            state.user = '';
            saveUser();
            state.detailId = null;
            state.heapItemId = null;
            state.rangeResult = null;
            await perform(OPS.reset, () => backend.resetSample());
        }
    } else if (action === 'export') {
        await exportSave();
    } else if (action === 'import') {
        $('#importFile').click();
    } else if (action === 'duration') {
        document.querySelector('#sellForm [name="duration"]').value = target.dataset.minutes;
    } else if (action === 'view-heap') {
        state.heapItemId = id;
        state.detailId = null;
        await setView('ds');
    }
});

function closeDetail() {
    state.detailId = null;
    renderAll();
}

document.addEventListener('keydown', (event) => {
    if (event.key === 'Escape' && state.detailId !== null) closeDetail();
});

// 匯出／匯入存檔（兩種模式都能用；後端模式匯出的就是 C++ 核心的 saveToString，格式與 CLI 版相同）
async function exportSave() {
    const t0 = performance.now();
    const result = await backend.saveText();
    if (!result.ok) {
        toast(result.message, false);
        return;
    }
    const blob = new Blob([result.text], { type: 'text/plain;charset=utf-8' });
    const url = URL.createObjectURL(blob);
    const link = document.createElement('a');
    link.href = url;
    link.download = 'auction-save.txt';
    document.body.appendChild(link);
    link.click();
    link.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
    showOp(OPS.save, performance.now() - t0, result.serverMs);
    toast('已匯出存檔 auction-save.txt（' + result.text.length + ' 個字元）', true);
}

async function importSave(file) {
    let text;
    try {
        text = await file.text();
    } catch (e) {
        toast('讀不到這個檔案', false);
        return;
    }
    state.detailId = null;
    state.heapItemId = null;
    state.rangeResult = null;
    await perform(OPS.save, async () => {
        const result = await backend.loadText(text);
        return result.ok ? Object.assign({}, result, { message: '已匯入存檔：' + file.name }) : result;
    });
}

document.addEventListener('submit', async (event) => {
    const form = event.target;
    event.preventDefault();
    if (form.id === 'sellForm') {
        const data = new FormData(form);
        const result = await perform(OPS.list, async () => {
            if (state.user === '') return { ok: false, message: '請先在上方選擇（或註冊）使用者，才能刊登商品' };
            return backend.createItem({
                seller: state.user,
                title: String(data.get('title')).trim(),
                description: String(data.get('description')).trim(),
                startPrice: Number(data.get('startPrice')),
                minIncrement: Number(data.get('minIncrement')),
                durationMinutes: Number(data.get('duration')),
            });
        });
        if (result.ok) {
            form.reset();
            form.querySelector('[name="startPrice"]').value = 100;
            form.querySelector('[name="minIncrement"]').value = 10;
            form.querySelector('[name="duration"]').value = 60;
            state.view = 'list';
            state.detailId = result.id;
            await renderAll();
        }
    } else if (form.dataset.form === 'bid') {
        const id = Number(form.dataset.id);
        const amount = Number(new FormData(form).get('amount'));
        if (document.activeElement && document.activeElement.blur) document.activeElement.blur();   // 重畫後用新的最低價，不要保留舊輸入
        await perform(OPS.bid, async () => {
            if (state.user === '') return { ok: false, message: '請先選擇使用者' };
            return backend.placeBid({ itemId: id, bidder: state.user, amount: amount });
        });
    } else if (form.id === 'rangeForm') {
        const data = new FormData(form);
        const t1 = Number(data.get('t1'));
        const t2 = Number(data.get('t2'));
        state.rangeResult = { t1: t1, t2: t2 };
        await perform(OPS.range, async () => null);
    }
});

document.addEventListener('change', async (event) => {
    const el = event.target;
    if (el.id === 'userSelect') {
        await perform(OPS.switchUser, async () => {
            state.user = el.value;
            saveUser();
            return null;
        });
    } else if (el.id === 'sortSelect') {
        state.sort = el.value;
        await perform(OPS.sort, async () => null);
    } else if (el.id === 'orderSelect') {
        state.order = el.value;
        await perform(OPS.sort, async () => null);
    } else if (el.id === 'openOnlyCheck') {
        state.openOnly = el.checked;
        await perform(OPS.search, async () => null);
    } else if (el.id === 'heapSelect') {
        state.heapItemId = Number(el.value);
        await renderAll();
    } else if (el.id === 'importFile') {
        const file = el.files && el.files[0];
        el.value = '';
        if (file) await importSave(file);
    }
});

document.addEventListener('input', async (event) => {
    if (event.target.id === 'searchInput') {
        state.search = event.target.value.trim();
        await perform(OPS.search, async () => null);
    }
});

async function registerFromInput() {
    const input = $('#newUserInput');
    const name = input.value.trim();
    const result = await perform(OPS.register, () => backend.registerUser(name));
    if (result.ok) {
        state.user = name;                 // 註冊後直接切換成這位使用者
        input.value = '';
        saveUser();
        await renderAll();
    }
}
$('#addUserBtn').addEventListener('click', registerFromInput);
$('#newUserInput').addEventListener('keydown', (event) => {
    if (event.key === 'Enter') registerFromInput();
});

// ---------------------------------------------------------------- 後端即時事件（後端模式）

// 把後端推來的事件變成一行提示（例如「bob 剛對 #6 出價 1,300 元」）
function eventText(ev) {
    const actor = ev.actor || '有人';
    if (ev.type === 'bid') return String(ev.summary).replace(' 對 ', ' 剛對 ') + ' 元';
    if (ev.type === 'cancel') return actor + ' 剛撤回了 #' + ev.itemId + ' 的出價';
    if (ev.type === 'list') return String(ev.summary).replace(' 刊登', ' 剛刊登');
    if (ev.type === 'register') return actor + ' 剛加入了平台';
    if (ev.type === 'clock') return '模擬時鐘已更新（' + ev.summary + '）';
    if (ev.type === 'load' || ev.type === 'reset') return '資料已被另一個視窗' + (ev.type === 'reset' ? '重設為範例資料' : '還原為存檔');
    return String(ev.summary || '資料已更新');
}

function onServerEvent(ev) {
    if (ev.type === 'hello' || ev.type === 'poll' || ev.type === 'lost') {
        renderAll();                                       // 連線（或重新連線）後同步一次；中斷時 renderAll 會把標籤變紅
        return;
    }
    if (ev.origin && ev.origin === backend.clientId) return;   // 自己的操作：perform() 已經重畫過了
    toast(eventText(ev), true);
    renderAll();
}

// ---------------------------------------------------------------- 啟動

// 網址 # 後面可以指定起始畫面（方便 Demo 與截圖）：#list #sell #mine #ds，或 #item=6 直接開啟商品詳情
async function applyHash() {
    const hash = window.location.hash.replace('#', '');
    if (hash === 'list' || hash === 'sell' || hash === 'mine' || hash === 'ds') {
        state.view = hash;
    } else if (/^item=\d+$/.test(hash)) {
        const found = await backend.getItem(Number(hash.slice(5)));
        if (found.ok) state.detailId = Number(hash.slice(5));
    }
}

async function boot() {
    $('#opText').textContent = '連線中…';
    const chosen = await chooseBackend();
    backend = chosen.backend;
    const init = await backend.init();
    const savedUser = loadUser();
    const st = await backend.state();
    state.user = (savedUser !== null && st.ok && st.users.indexOf(savedUser) >= 0) ? savedUser : '';
    saveUser();
    await applyHash();
    await renderAll();
    $('#opText').textContent = '尚未操作 — 操作後這裡會顯示用到的資料結構與時間複雜度';
    document.documentElement.dataset.mode = backend.mode;
    const message = init.message || chosen.notice;
    if (message) toast(message, false);
    if (backend.mode === 'remote') backend.subscribe(onServerEvent);
    window.__appReady = true;                              // 給自動化測試（e2e）判斷「畫面已就緒」
}

boot();
