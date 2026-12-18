@echo off
chcp 65001 >nul
rem start_backend.bat - one-click launcher for the C++ local backend (double-click it).
rem Usage: start_backend.bat [port, default 8080]
rem   - builds build\auction_server.exe with mingw32-make when needed
rem   - listens on 127.0.0.1 only (no firewall prompt, not reachable from the LAN)
rem   - data is kept in data\server_save.txt; delete that file to start over
rem   - set NO_BROWSER=1 first if you do not want the browser to open automatically
setlocal
cd /d "%~dp0"
set PORT=%~1
if "%PORT%"=="" set PORT=8080

where mingw32-make >nul 2>nul
if errorlevel 1 if exist "C:\msys64\ucrt64\bin\mingw32-make.exe" set "PATH=C:\msys64\ucrt64\bin;%PATH%"

where mingw32-make >nul 2>nul
if errorlevel 1 (
    if exist build\auction_server.exe (
        echo [提示] 找不到 mingw32-make，直接使用已經編譯好的 build\auction_server.exe
    ) else (
        echo [錯誤] 找不到 mingw32-make，也沒有編譯好的 build\auction_server.exe。
        echo        請安裝 MSYS2 的 g++ 與 make（見 README.md），或先在別台電腦編譯。
        pause
        exit /b 1
    )
) else (
    echo [編譯] mingw32-make server（已是最新的話會很快結束）
    mingw32-make server
    if errorlevel 1 (
        echo [錯誤] 編譯失敗，請把上面的訊息貼給老師或同學。
        pause
        exit /b 1
    )
)

if not defined NO_BROWSER (
    rem 等後端啟動 2 秒後再開瀏覽器（後端在這個視窗前景執行）
    start "" cmd /c "timeout /t 2 /nobreak >nul & start "" http://127.0.0.1:%PORT%/"
)
echo.
echo 啟動後端：http://127.0.0.1:%PORT%/    （關掉這個視窗或按 Ctrl+C 就會結束）
echo.
build\auction_server.exe --port %PORT% --data data\server_save.txt --web web
echo.
echo 後端已結束（若是一開始就結束，多半是 %PORT% 埠被占用，可以改用：start_backend.bat 8081）。
pause
