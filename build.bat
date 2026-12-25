@echo off
setlocal

rem ExteriorSoundBridge build script. Overridable from the environment:
rem   VCPKG_ROOT            (default D:\vcpkg)
rem   COMMONLIB_SSE_FOLDER  (default ..\donors\CommonLibSSE-NG-alandtse)
rem   ESB_DEPLOY_DIR        (default: MO2 mod folder of the SE build; "none" disables deploy)
rem   ESB_DEPLOY_DIR_AE     (default: MO2 mod folder of SKYRIM AEGIS, the main test build; "none" disables deploy)
rem   MSVC_TOOLSET          (default version=14.44)
rem Usage: build.bat [clean]

set "SRC_DIR=%~dp0"
if "%SRC_DIR:~-1%"=="\" set "SRC_DIR=%SRC_DIR:~0,-1%"
set "BUILD_DIR=%SRC_DIR%\build"

if not defined VCPKG_ROOT set "VCPKG_ROOT=D:\vcpkg"
if not defined COMMONLIB_SSE_FOLDER set "COMMONLIB_SSE_FOLDER=%SRC_DIR%\..\donors\CommonLibSSE-NG-alandtse"
if not defined ESB_DEPLOY_DIR set "ESB_DEPLOY_DIR=X:\LastriumApp\legacy-build-9\modpack\mods\ExteriorSoundBridge"
if /I "%ESB_DEPLOY_DIR%"=="none" set "ESB_DEPLOY_DIR="
if not defined ESB_DEPLOY_DIR_AE set "ESB_DEPLOY_DIR_AE=X:\LastriumApp\SKYRIM AEGIS\MO2\mods\ExteriorSoundBridge"
if /I "%ESB_DEPLOY_DIR_AE%"=="none" set "ESB_DEPLOY_DIR_AE="
if not defined MSVC_TOOLSET set "MSVC_TOOLSET=version=14.44"

if /I "%1"=="clean" (
    if exist "%BUILD_DIR%" rd /s /q "%BUILD_DIR%"
)

cmake -B "%BUILD_DIR%" -S "%SRC_DIR%" ^
    -G "Visual Studio 17 2022" -A x64 -T %MSVC_TOOLSET% ^
    -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" ^
    -DVCPKG_TARGET_TRIPLET="x64-windows-static" ^
    -DVCPKG_MANIFEST_MODE=OFF ^
    -DCMAKE_PREFIX_PATH="%VCPKG_ROOT%\installed\x64-windows-static" ^
    -DCOMMONLIB_SSE_FOLDER="%COMMONLIB_SSE_FOLDER%" ^
    -DESB_DEPLOY_DIR="%ESB_DEPLOY_DIR%" ^
    -DESB_DEPLOY_DIR_AE="%ESB_DEPLOY_DIR_AE%"
if errorlevel 1 (
    echo [ERROR] CMake configuration failed.
    exit /b 1
)

cmake --build "%BUILD_DIR%" --config Release -- /m
if errorlevel 1 (
    echo [ERROR] Build failed.
    exit /b 1
)
echo [SUCCESS] ExteriorSoundBridge compiled.
