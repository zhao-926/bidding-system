# 本機後端（C++）與前端雙模式

> 一句話：同一個網頁可以跑在兩種模式——**後端模式**（資料與規則在本機的 C++ 程式裡，網頁只負責畫面）與**瀏覽器內模式**（資料與規則在瀏覽器裡的 JS 核心，GitHub Pages 上就是這個）。兩種模式的畫面、行為、API 回傳的 JSON 欄位完全一致。

## 1. 架構

```mermaid
flowchart LR
    subgraph 錄影用（本機）
        B1["瀏覽器 A<br/>(alice)"] -- "HTTP /api/...<br/>SSE /api/events" --> S
        B2["瀏覽器 B<br/>(bob)"] -- "HTTP /api/...<br/>SSE /api/events" --> S
        S["C++ 後端 auction_server<br/>127.0.0.1:8080<br/>cpp-httplib + server/Api.cpp"]
        S --> L{{"一把 std::mutex"}}
        L --> C["C++ 核心 core/<br/>AuctionSystem<br/>HashTable · MaxHeap · LinkedList<br/>AVL · MergeSort · 倒排索引"]
        S -. "每次成功的變更<br/>先寫 .tmp 再改名" .-> F[("data/server_save.txt<br/>AUCTION_V1")]
    end
    subgraph GitHub Pages / 學校展示
        B3["瀏覽器"] --> J["JS 核心 web/js/core/<br/>（與 C++ 一比一）"]
        J -.-> LS[("localStorage")]
    end
```

前端程式只有一份（`web/`），透過**後端介面**（`web/js/backend/`）取得資料：

| 檔案 | 作用 |
|---|---|
| `LocalBackend.js` | 包住 `web/js/core/` 的 `AuctionSystem`，存檔放 `localStorage`；回傳與 C++ API 相同欄位的 JSON |
| `RemoteBackend.js` | 把同樣的介面轉成 `fetch('/api/...')`；`subscribe()` 用 `EventSource` 接即時事件，斷線時改用輪詢 |
| `index.js` | 啟動時選擇後端（見下一節） |
| `app.js` | 只認「後端介面」，所有畫面函式都是 `async`，不知道自己跑在哪種模式 |

介面（全部回傳 Promise，失敗不丟例外而是 `{ ok:false, message, status }`）：`init`、`state`、`registerUser`、`userPage`、`listItems`、`getItem`、`createItem`、`placeBid`、`cancelBid`、`upcoming`、`range`、`advance`、`advanceNext`、`saveText`、`loadText`、`resetSample`、`ds`、`subscribe`。

## 2. 模式如何切換

啟動時 `chooseBackend()` 依序判斷：

1. 網址有 `?mode=local` → 瀏覽器內模式（完全不呼叫 `/api`）。
2. 網址的主機不是 `127.0.0.1`／`localhost`（例如 GitHub Pages），且沒有 `?mode=remote` → 瀏覽器內模式。**不會發出探測請求**，所以 Pages 上的開發者工具不會出現 404 紅字。
3. 否則呼叫 `GET api/health`（逾時 800 毫秒）。回應是 `{"ok":true,"mode":"cpp-backend"}` → **後端模式**；連不上、逾時、404、回應不符 → 退回瀏覽器內模式。
4. `?mode=remote` 但連不上後端 → 退回瀏覽器內模式並顯示提示。

右上角（標題旁）的標籤會一直顯示目前模式：綠色「後端模式（C++ 127.0.0.1）」、藍色「瀏覽器內模式（JS）」；後端模式下後端中斷時變紅「後端已中斷（重新連線中…）」，後端恢復後自動變回綠色並重新同步。

兩種模式的差異：

| | 後端模式 | 瀏覽器內模式 |
|---|---|---|
| 資料在哪 | C++ 後端記憶體 + `data/server_save.txt` | 這個分頁的 JS 核心 + `localStorage` |
| 目前使用者存在 | `sessionStorage`（**每個分頁各自一位使用者**，開兩個視窗就能 alice／bob 對打） | `localStorage` |
| 多視窗 | 共用同一份資料，變動即時推送 | 各自獨立 |
| 操作列的時間 | 「C++ 後端實測 x ms，含網路往返 y ms」 | 「實測 x ms」 |
| 資料結構檢視（`#ds`） | 顯示「來源：C++ 後端」，內容是 C++ 核心即時走訪的結果 | 顯示「來源：瀏覽器內 JS 核心」 |
| 匯出／匯入存檔 | 兩種模式都有；後端模式匯出的就是 C++ `saveToString()`，格式與 CLI 版相同 | 同左（JS 版） |

兩個模式的 `/api/ds` 快照欄位相同，連 Hash Table 的 bucket 排列都一樣（JS 的整數雜湊常數已與 C++ 對齊），`tests/server/test_integration.mjs` 會逐欄位比對兩邊的回應。

## 3. 啟動

```powershell
# Windows：雙擊 start_backend.bat，或在 project/ 執行
.\start_backend.bat            # 預設埠 8080；改埠：.\start_backend.bat 8081
```

```bash
./start_backend.sh             # Linux / macOS / Git Bash
```

腳本會先 `mingw32-make server`（已是最新就很快結束）、啟動後端、用預設瀏覽器開 <http://127.0.0.1:8080/>。也可以手動：

```powershell
mingw32-make server
build\auction_server.exe --port 8080 --data data/server_save.txt --web web
```

| 參數 | 說明 |
|---|---|
| `--port 8080` | 監聽埠（只綁 `127.0.0.1`） |
| `--data data/server_save.txt` | 存檔位置；`--no-persist` 表示不存檔 |
| `--web web` | 要提供的網頁資料夾 |
| `--quiet-reads` | 日誌只印會改變資料的請求 |
| `--no-color` | 不要彩色日誌（Windows 上輸出被導向檔案時會自動關閉） |
| `--no-lock` | **只給實驗用**：關掉並行鎖，重現「沒有鎖會壞掉」（預設永遠有鎖；啟動畫面會標警告） |

後端終端機的日誌（錄影時放在畫面下方）：

```
[12:03:41] POST /api/items/6/bids  alice 對 #6 出價 1,200  → OK  Heap.push O(log n) + LinkedList.pushFront O(1) + HashTable 索引 O(1)  0.042 ms
[12:03:52] POST /api/items/6/bids  bob 對 #6 出價 1,210  → FAIL(400) 出價太低：最低可出價 1300 元（…）  Heap.push …  0.001 ms
```

最後的毫秒數是**只量 `AuctionSystem` 呼叫本身**（不含網路與 JSON）；沒有該量測的請求（如 `GET /api/state`）會在毫秒數後加 `*`，表示是整個處理時間。

## 4. API

成功：`{"ok":true, …}`；失敗：HTTP 4xx + `{"ok":false,"message":"中文說明"}`。所有成功回應都帶 `now`（模擬時鐘）、`version`（資料版本，每次成功變更 +1）、`serverMs`（核心耗時）。

狀態碼：`200` 成功、`400` 請求內容或規則不符（核心的中文訊息原樣回傳）、`404` 找不到商品／使用者／路徑、`405` 方法不對、`500` 內部錯誤（有 try/catch，不會讓程式當掉）。

| 方法與路徑 | 內容 | 回傳（除共同欄位） |
|---|---|---|
| `GET /api/health` | 健康檢查（不加鎖） | `{ok, mode:"cpp-backend", version, locking}` |
| `GET /api/state` | 摘要 | `{users[], itemCount, openCount}` |
| `POST /api/users` | `{name}` | `{message, name}` |
| `GET /api/users/:name` | 我的頁面（名稱要 URL 編碼） | `{username, selling[], bidding[], won[]}`（元素是 Item） |
| `GET /api/items?q=&sort=&order=&openOnly=` | `sort`：`listing｜price｜bids｜end`；`order`：`asc｜desc` | `{items[]}` |
| `GET /api/items/:id` | 商品詳情 | `{item, history[]}`（history 由新到舊） |
| `POST /api/items` | `{seller,title,description,startPrice,minIncrement,durationMinutes}`（金額為整數） | `{message, id}` |
| `POST /api/items/:id/bids` | `{bidder, amount}` | `{message, id, extended}`（`extended`：最後 5 分鐘內出價而延長結標） |
| `POST /api/items/:id/cancel` | `{bidder}` | `{message, id}` |
| `GET /api/upcoming?limit=8` | 即將結標（`0` = 全部） | `{items[]}` |
| `GET /api/range?t1=&t2=` | 結標時間在 [t1, t2] 的商品 | `{t1, t2, items[]}` |
| `POST /api/clock/advance` | `{minutes}` | `{message, id, closed[{itemId,title,winner,finalPrice}]}` |
| `POST /api/clock/next` | 跳到下一個結標時間 | 同上 |
| `GET /api/save` | 存檔文字（`text/plain`，`AUCTION_V1`） | 純文字 |
| `POST /api/load` | 請求內容是存檔文字（或 `{"text":"…"}`）；格式錯誤不會破壞現有資料 | `{message}` |
| `POST /api/reset-sample` | 重設為範例資料 | `{message}` |
| `GET /api/ds` | 資料結構快照 | `{source:"cpp", itemTable{size,bucketCount,loadFactor,maxChain,buckets[[id]],collisions}, userTable{…}, tree{size,height,rows[{endTime,itemId,depth,rank,parentRank}]}, heaps[{itemId,title,status,size,bids[…]}], titleIndex{tokens}, rules{…}}` |
| `GET /api/events` | SSE 事件流 | 見下一節 |

Item：`{itemId,title,seller,description,startPrice,minIncrement,endTime,status:"open|closed",winner,finalPrice,currentPrice,minNextBid,bidCount,historyCount,top:{bidId,itemId,bidder,amount,time,active}|null}`；Bid：`{bidId,itemId,bidder,amount,time,active}`。

靜態檔：`GET /` 與其餘路徑提供 `web/` 內的檔案（同源，不需要 CORS；回應帶 `Cache-Control: no-store`，改了網頁重新整理就生效；`..` 無法跳出 `web/`）。

## 5. 即時更新（SSE）

`GET /api/events` 回傳 `text/event-stream`。連線後先送一則 `hello`，之後**每次成功改變資料**（註冊、刊登、出價、撤標、快轉／結標、讀檔、重設）廣播一則；失敗的操作與唯讀請求不會廣播。每 10 秒送一行 `: ping` 心跳（也用來偵測客戶端已斷線）。

```
retry: 2000
data: {"type":"hello","version":123}

data: {"type":"bid","itemId":6,"version":124,"actor":"alice","origin":"c8f3k2x1","summary":"alice 對 #6 出價 1,200","now":60}
```

`type`：`hello｜register｜list｜bid｜cancel｜clock｜load｜reset`。`origin` 是發出請求的分頁代號（請求標頭 `X-Client-Id`，每個分頁一個）：前端用它判斷「這是我自己做的」→ 不跳提示（自己的操作本來就會重畫），別人做的 → 跳出「alice 剛對 #6 出價 1,200 元」並重畫。

前端行為：

- 收到事件 → 重新向後端取目前分頁需要的資料（不是把事件內容拼進畫面，所以不會與真實資料不一致）；畫面更新用序號避免舊回應蓋掉新回應；內容沒變就不重寫 DOM；使用者正在輸入出價金額時，更新後會把輸入到一半的數字放回去。
- 斷線：`EventSource` 自動重連（`retry: 2000`）；重連期間改用輪詢 `GET /api/state` 的 `version`（每 2 秒），發現變了就更新；標籤顯示「後端已中斷」，恢復時提示「已重新連上後端」。
- 後端：每個訂閱者一個佇列（上限 1000 則，超過丟最舊的）；連線結束時 `resource_releaser` 取消訂閱；執行緒池 16～256 條（每個 SSE 連線占一條）。

## 6. 並行安全

**策略：一把 `std::mutex` 包住所有對 `AuctionSystem` 的存取（含讀取）。**

為什麼是一把全域鎖，而不是 `shared_mutex`（讀寫鎖）或每件商品一把鎖：

- **讀取也會改內部狀態**：`AVLTree::layout()` 這類「唯讀」走訪為了畫圖會寫入節點的暫存欄位（`mutable rank`），所以不能多個讀者同時進去；`shared_mutex` 在這裡不安全。
- **跨商品的操作**：`clock/advance` 會一次結標很多商品（動 AVL 樹、多件商品的 Heap、使用者的得標清單），`upcoming`／`range` 走訪整棵 AVL 樹，`listItem` 動全域的雜湊表與倒排索引、`placeBid` 動 AVL（最後 5 分鐘內延長結標會移除再插入節點）與使用者的出價清單——「每件商品一把鎖」要再配一把全域鎖處理這些，而且要規定加鎖順序避免死結；複雜度與出錯風險遠大於收益。
- **臨界區很短**：核心每個操作只要幾微秒（日誌可見 `0.00x ms`），瓶頸是網路與 JSON，不是鎖；20 個並行工人壓測時整體約每秒 3,600 個請求（階段 A：8,000 個請求 2.2 秒）。
- 代價（取捨）：所有請求在核心裡串行，無法利用多核心平行運算。對這個專題（資料量小、單機）完全夠用；若要擴充，下一步是「讀寫分離＋每件商品鎖」，需要先把核心的唯讀走訪做成真正唯讀。

`/api/health` 不加鎖（所以後端忙著處理請求時探測仍然很快）。`Api::handle()` 是唯一入口，外層 `try/catch` 把任何例外轉成 500，不會讓程式當掉。

**驗證**（`make test-server`）：

- `server/tests/test_server.cpp`：8 個執行緒直接呼叫 Api 層同時出價／撤標，檢查「歷史筆數 = 成功出價數」「最高價 = 未撤標出價的最大值」。
- `tests/server/test_integration.mjs`：20 個並行工人 × 200 次，**階段 A** 只出價（每筆成功出價 ≥ 前一個最高價 + 最小加價、編號不重複、歷史筆數 = 成功次數、最高價 = 最大值），**階段 B** 出價與撤標混打（已撤標筆數 = 成功撤標次數、堆積筆數 = 未撤標筆數、最高價 = 未撤標最大值），並確認壓測後的存檔能被 JS 核心重播且逐字相同（資料結構沒有被並行破壞）；全程沒有 5xx、沒有當機。
- **為什麼需要鎖（`--no-lock` 重現）**：`build/test_server --no-lock-experiment nolock` 用 8 個執行緒各 2000 次出價＋撤標直接打 Api 層，沒有鎖時程式**當機**（核心的邊界檢查印出 `DynArray fatal error: … index out of range`，表示堆積／陣列被同時改壞）；`... lock` 同樣的負載每次都全部通過。經由 HTTP 打 `--no-lock` 後端（`node tests/server/repro_no_lock.mjs`）則幾乎不會出事：單一請求只佔核心幾微秒，網路往返遠大於臨界區，碰撞機率很低——這也是「測試通過不代表沒有競爭條件」的例子。

## 7. 持久化

- 每次**成功**的變更（失敗的不寫）之後，在鎖內把 `saveToString()` 寫到 `--data`：先寫 `*.tmp`、確認成功，再 `rename` 覆蓋，所以斷電或被強制結束時不會留下寫到一半的存檔。（Windows 上改名不能覆蓋時會先刪除再改名。）
- 啟動時：有存檔 → 讀回（`已從存檔還原`）；沒有 → 載入範例資料並立刻建立存檔；**存檔壞掉（格式錯誤）→ 不覆蓋、改名成 `*.broken-YYYYMMDD-HHMMSS` 保留，改載入範例資料**，並在終端機印出警告。
- 存檔格式就是 `AUCTION_V1`（與 CLI 版、JS 版共用）。`data/server_save.txt` 已加進 `.gitignore`。
- 驗證：`test_integration.mjs`「存檔與重啟」——操作 → 停止 → 啟動，`/api/save` 逐字相同；壞存檔、沒有存檔兩種情況；`test_server.cpp` 另外驗證失敗的操作不寫檔、版本不變、沒有殘留 `.tmp`。
- 取捨：每次變更都同步寫整個檔案（資料量小，寫檔很快）；若資料量很大，可改成定時批次寫入或追加日誌，這裡選擇「最簡單且不會丟資料」。

## 8. 測試

| 指令 | 內容 |
|---|---|
| `make test` | C++ 核心單元測試（原有，另外新增 `layout()`、`forEachInBucket`、雜湊固定值） |
| `make check` | `core/` 與 `web/js/core/` 沒有內建容器 |
| `make test-js` | JS 核心、與 C++ 範例資料逐位元組比對、網頁流程、**前端雙模式介面（`test_local_backend.mjs`：本機模式欄位、假 fetch 的遠端模式、啟動選擇、SSE／輪詢）** |
| `make test-server` | **C++ API 單元測試**（`build/test_server`：JSON、每個路由成功＋錯誤、事件、持久化、並行）＋ **Node 整合測試**（啟動真正的後端，打所有 API、與 JS 本機模式逐欄位對照、SSE、20×200 壓力測試、重啟、壞存檔、亂送資料、只綁 127.0.0.1） |
| `make e2e` | **瀏覽器端對端**：用已安裝的 Chrome（`playwright-core`，裝在 `data-structures/.tools/e2e/`，不下載瀏覽器）開兩個獨立瀏覽器環境扮演 alice／bob：A 出價 → B 自動看到新價格與提示、B 出價／撤標、快轉結標、`#ds` 來源是 C++、匯出匯入、兩個分頁各自一位使用者、後端中斷與恢復、`?mode=local` 不呼叫任何 `/api`、靜態網站自動退回本機模式；每頁都檢查沒有 console 錯誤 |
| `node tests/server/repro_no_lock.mjs` | 手動：無鎖實驗（HTTP 層） |

`make e2e` 需要 `data-structures/.tools/e2e/node_modules/playwright-core`（`cd .tools/e2e && npm install playwright-core`）與 Chrome；CI 不跑 e2e，只跑 `make server` 與 `make test-server`。

## 9. 檔案

```
server/
  main.cpp      HTTP 伺服器：參數、靜態檔、/api 轉給 Api、SSE、請求日誌
  Api.h/.cpp    路由 → AuctionSystem（不依賴 httplib，所以可以不經網路做單元測試）
  Json.h        JsonWriter（輸出）與 JsonValue（解析）
  Events.h      EventHub：SSE 的訂閱者佇列
  tests/test_server.cpp   API 層單元測試與無鎖實驗
third_party/    httplib.h（cpp-httplib v0.72.0，MIT）、LICENSE、README.md
web/js/backend/ LocalBackend.js、RemoteBackend.js、index.js
tests/server/   helpers.mjs、test_integration.mjs、repro_no_lock.mjs
tests/e2e/      run_e2e.mjs
start_backend.bat / start_backend.sh
```
