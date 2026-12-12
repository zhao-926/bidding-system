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
#   make clean   刪除 build/
#
# Windows（MSYS2）若沒有 make 指令，請改用 mingw32-make，用法完全相同。

CXXFLAGS = -std=c++17 -Wall -Wextra -O2
BUILD    = build

# Windows 的執行檔會自動加 .exe
ifeq ($(OS),Windows_NT)
EXE = .exe
else
EXE =
endif

CORE_SRC = $(wildcard core/*.cpp)
CORE_HDR = $(wildcard core/*.h)
TEST_SRC = $(wildcard tests/*.cpp)
TEST_HDR = $(wildcard tests/*.h)

.PHONY: all test test-js cli bench web check clean

all: test cli

# ---- 單元測試 ----
$(BUILD)/test_runner$(EXE): $(TEST_SRC) $(TEST_HDR) $(CORE_SRC) $(CORE_HDR)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -o $@ $(TEST_SRC) $(CORE_SRC)

test: $(BUILD)/test_runner$(EXE)
	./$(BUILD)/test_runner$(EXE)

# ---- CLI ----
$(BUILD)/auction_cli$(EXE): cli/main.cpp $(CORE_SRC) $(CORE_HDR)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -Icore -o $@ cli/main.cpp $(CORE_SRC)

cli: $(BUILD)/auction_cli$(EXE)

# ---- 效能對照（bench/ 是唯一允許使用 STL 的地方）----
$(BUILD)/bench$(EXE): bench/bench.cpp $(CORE_SRC) $(CORE_HDR)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -Icore -o $@ bench/bench.cpp $(CORE_SRC)

bench: $(BUILD)/bench$(EXE)
	./$(BUILD)/bench$(EXE)

# ---- 網頁（JavaScript 版，無編譯步驟，web/ 就是要部署的內容）----
test-js:
	node tests/js/test_core.mjs
	node tests/js/test_improvements.mjs
	node tests/js/test_web_flow.mjs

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
