@echo off
setlocal
pushd "%~dp0" || exit /b 1

set "generator="
if not exist "build\CMakeCache.txt" (
    where ninja >nul 2>&1 && where c++ >nul 2>&1 && set "generator=-G Ninja"
)

cmake -S . -B build %generator% -DCMAKE_BUILD_TYPE=Release || goto failed
cmake --build build --config Release || goto failed

set "app=build\Release\WinScreenWiper.exe"
if not exist "%app%" set "app=build\WinScreenWiper.exe"
if not exist "%app%" goto failed
start "" "%app%" %* || goto failed
popd
exit /b 0

:failed
echo Build or launch failed. See the output above.
popd
pause
exit /b 1
