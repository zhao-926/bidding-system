#!/usr/bin/env bash
# start_backend.sh — 一鍵啟動「C++ 本機後端」並用預設瀏覽器開啟網頁（Linux／macOS／Git Bash）
# 用法：./start_backend.sh [埠號，預設 8080]
#   - 會先執行 make server（已是最新的話很快結束）
#   - 只監聽 127.0.0.1；資料存在 data/server_save.txt；不想自動開瀏覽器：NO_BROWSER=1 ./start_backend.sh
cd "$(dirname "$0")" || exit 1
PORT="${1:-8080}"

MAKE=make
if ! command -v make > /dev/null 2>&1 && command -v mingw32-make > /dev/null 2>&1; then
    MAKE=mingw32-make
fi
if command -v "$MAKE" > /dev/null 2>&1; then
    echo "[編譯] $MAKE server"
    "$MAKE" server || { echo "[錯誤] 編譯失敗"; exit 1; }
elif [ ! -x build/auction_server ] && [ ! -x build/auction_server.exe ]; then
    echo "[錯誤] 找不到 make，也沒有編譯好的 build/auction_server" >&2
    exit 1
fi

EXE=build/auction_server
[ -x "$EXE" ] || EXE=build/auction_server.exe

if [ -z "$NO_BROWSER" ]; then
    (
        sleep 2
        url="http://127.0.0.1:$PORT/"
        if command -v xdg-open > /dev/null 2>&1; then xdg-open "$url" > /dev/null 2>&1
        elif command -v open > /dev/null 2>&1; then open "$url"
        elif command -v cmd.exe > /dev/null 2>&1; then cmd.exe /c start "" "$url"
        fi
    ) &
fi
echo "啟動後端：http://127.0.0.1:$PORT/    （按 Ctrl+C 結束）"
exec "$EXE" --port "$PORT" --data data/server_save.txt --web web
