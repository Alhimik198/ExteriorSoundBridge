@echo off
rem Tests of the pieces that do not need the game. Usage: tests.bat [clean]
setlocal
set "SRC_DIR=%~dp0tests"
set "BUILD_DIR=%~dp0build-tests"
if /I "%1"=="clean" (
    if exist "%BUILD_DIR%" rd /s /q "%BUILD_DIR%"
)
cmake -B "%BUILD_DIR%" -S "%SRC_DIR%" -G "Visual Studio 17 2022" -A x64 >nul
if errorlevel 1 (
    echo [ERROR] CMake configuration failed.
    exit /b 1
)
cmake --build "%BUILD_DIR%" --config Release >nul
if errorlevel 1 (
    echo [ERROR] Build failed.
    exit /b 1
)
"%BUILD_DIR%\Release\curve.exe"
if errorlevel 1 (
    echo [FAILED] Some cases did not pass.
    exit /b 1
)
echo [SUCCESS] Tests passed.
