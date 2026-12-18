# 二手交易競標平台 Makefile
#
# 常用指令：
#   make test    編譯並執行單元測試
#   make check   檢查 core/ 與 web/js/core/ 沒有使用被禁止的內建容器
#   make cli     編譯 CLI 介面（build/auction_cli）
#   make bench   編譯並執行效能對照（自刻 vs STL）
#   make test-js 執行網頁用 JS 核心的測試（需要 Node.js）
#   make web     檢查網頁檔案齊全並跑 JS 測試；本機預覽：python -m http.server -d web 8000
#   make sample  重新產生 data/sample.txt（範例資料存檔）
#   make server  編譯本機後端 build/auction_server（C++，只綁 127.0.0.1；用法見 docs/backend.md）
#   make test-server  後端測試：C++ API 單元測試 + Node 整合測試（啟動真正的伺服器）
#   make e2e     瀏覽器端對端測試（需要 .tools/e2e 與已安裝的 Chrome，見 docs/backend.md）
#   make clean   刪除 build/
#
# Windows（MSYS2）若沒有 make 指令，請改用 mingw32-make，用法完全相同。

CXXFLAGS = -std=c++17 -Wall -Wextra -O2
BUILD    = build

# Windows 的執行檔會自動加 .exe
ifeq ($(OS),Windows_NT)
EXE = .exe
# 本機後端（socket）在 Windows 需要 ws2_32；cpp-httplib 需要 Windows 10 以上的 API
SERVER_LIBS = -lws2_32
SERVER_DEFS = -D_WIN32_WINNT=0x0A00
else
EXE =
SERVER_LIBS = -pthread
SERVER_DEFS =
endif

CORE_SRC = $(wildcard core/*.cpp)
CORE_HDR = $(wildcard core/*.h)
TEST_SRC = $(wildcard tests/*.cpp)
TEST_HDR = $(wildcard tests/*.h)

.PHONY: all test test-js cli bench web check clean server test-server e2e

all: test cli

# 建立 build/ 資料夾：用 order-only 前置條件（| $(BUILD)），資料夾已存在就不會執行。
# 不用 mkdir -p，因為從 Windows cmd（例如雙擊 start_backend.bat）執行 mingw32-make 時，
# cmd 的 mkdir 不認得 -p，會建出名為「-p」的資料夾並在 build 已存在時報錯。
$(BUILD):
	mkdir $(BUILD)

# ---- 單元測試 ----
$(BUILD)/test_runner$(EXE): $(TEST_SRC) $(TEST_HDR) $(CORE_SRC) $(CORE_HDR) | $(BUILD)
	$(CXX) $(CXXFLAGS) -o $@ $(TEST_SRC) $(CORE_SRC)

test: $(BUILD)/test_runner$(EXE)
	./$(BUILD)/test_runner$(EXE)

# ---- CLI ----
$(BUILD)/auction_cli$(EXE): cli/main.cpp $(CORE_SRC) $(CORE_HDR) | $(BUILD)
	$(CXX) $(CXXFLAGS) -Icore -o $@ cli/main.cpp $(CORE_SRC)

cli: $(BUILD)/auction_cli$(EXE)

# ---- 本機後端（server/ 與 third_party/ 可以使用 STL；core/ 仍然不行）----
SERVER_SRC = server/main.cpp server/Api.cpp
SERVER_HDR = $(wildcard server/*.h) third_party/httplib.h

$(BUILD)/auction_server$(EXE): $(SERVER_SRC) $(SERVER_HDR) $(CORE_SRC) $(CORE_HDR) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(SERVER_DEFS) -Icore -Iserver -o $@ $(SERVER_SRC) $(CORE_SRC) $(SERVER_LIBS)

server: $(BUILD)/auction_server$(EXE)

# API 層單元測試（不經網路）：Api.cpp + core + 測試；再跑 Node 整合測試（啟動真正的伺服器，見 tests/server/）
$(BUILD)/test_server$(EXE): server/tests/test_server.cpp server/Api.cpp $(wildcard server/*.h) $(CORE_SRC) $(CORE_HDR) $(TEST_HDR) | $(BUILD)
	$(CXX) $(CXXFLAGS) -pthread -Icore -Iserver -o $@ server/tests/test_server.cpp server/Api.cpp $(CORE_SRC)

test-server: $(BUILD)/test_server$(EXE) $(BUILD)/auction_server$(EXE)
	./$(BUILD)/test_server$(EXE)
	node tests/server/test_integration.mjs

# 瀏覽器端對端測試：需要 data-structures/.tools/e2e（playwright-core）與已安裝的 Chrome；會自己啟動後端
e2e: $(BUILD)/auction_server$(EXE)
	node tests/e2e/run_e2e.mjs

# ---- 效能對照（bench/ 是唯一允許使用 STL 的地方）----
$(BUILD)/bench$(EXE): bench/bench.cpp $(CORE_SRC) $(CORE_HDR) | $(BUILD)
	$(CXX) $(CXXFLAGS) -Icore -o $@ bench/bench.cpp $(CORE_SRC)

bench: $(BUILD)/bench$(EXE)
	./$(BUILD)/bench$(EXE)

# ---- 網頁（JavaScript 版，無編譯步驟，web/ 就是要部署的內容）----
test-js:
	node tests/js/test_core.mjs
	node tests/js/test_improvements.mjs
	node tests/js/test_web_flow.mjs
	node tests/js/test_local_backend.mjs

web:
	bash scripts/build_web.sh

# ---- 檢查 core/（C++）與 web/js/core/（JS）不得使用內建容器 ----
check:
	bash scripts/check_no_stl.sh

clean:
	rm -rf $(BUILD)

# ---- 產生 data/sample.txt（把內建範例資料寫成存檔；範例資料有改動時才需要重跑）----
.PHONY: sample
sample: cli
	./$(BUILD)/auction_cli$(EXE) --write-sample data/sample.txt
