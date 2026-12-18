# third_party — 第三方標頭檔（只給 `server/` 本機後端使用）

`core/`（C++ 核心）與 `web/js/core/`（JS 核心）**完全不使用**這裡的任何東西；`make check` 的檢查範圍也不含這個資料夾。

| 套件 | 版本 | 授權 | 來源 | 用途 |
|---|---|---|---|---|
| cpp-httplib（單一標頭 `httplib.h`） | **v0.72.0** | MIT（`LICENSE-cpp-httplib`） | <https://github.com/yhirose/cpp-httplib/releases/tag/v0.72.0>（`https://raw.githubusercontent.com/yhirose/cpp-httplib/v0.72.0/httplib.h`） | HTTP 伺服器、靜態檔案、SSE（chunked content provider） |

JSON 沒有使用第三方套件：`server/Json.h` 自己寫了小型的 JSON 編碼（`JsonWriter`）與解析（`JsonValue::parse`），
理由見 `docs/backend.md`（請求與回應的格式很簡單、不想為此引入 ~900 KB 的標頭與其編譯時間；自寫版有單元測試）。

要更新版本時：下載新版 `httplib.h` 與 LICENSE 取代、更新上表、跑 `make server && make test-server`。
