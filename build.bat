@echo off
rem build.bat - builds the standalone Dynamic Island for Windows.
rem
rem   build.bat               Release x64 -> build\release\dynamic-island.exe
rem   build.bat debug         Debug x64   -> build\debug\dynamic-island.exe
rem   build.bat test          also builds and runs tests\unit_tests.cpp
rem   build.bat release test  (arguments can be combined, in any order)
rem
rem Needs: Visual Studio 2022 Build Tools (C++ x64) and a Windows 10/11 SDK
rem with C++/WinRT headers. Keep this file ASCII with CRLF line endings:
rem cmd.exe misparses LF-only or UTF-8 batch files.
setlocal EnableDelayedExpansion
pushd "%~dp0"

set "CONFIG=release"
set "RUN_TESTS=0"
set "SKIP_APP=0"
for %%A in (%*) do (
    if /i "%%~A"=="debug" set "CONFIG=debug"
    if /i "%%~A"=="release" set "CONFIG=release"
    if /i "%%~A"=="test" set "RUN_TESTS=1"
    if /i "%%~A"=="testonly" set "RUN_TESTS=1" & set "SKIP_APP=1"
)

rem -- Locate the MSVC toolchain ---------------------------------------------
set "VSINSTALL="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
)
if not defined VSINSTALL set "VSINSTALL=C:\BuildTools"
if not exist "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" (
    echo [ERROR] MSVC x64 toolchain not found. Install Visual Studio 2022 Build Tools with "Desktop development with C++".
    goto :fail
)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
    echo [ERROR] vcvars64.bat failed.
    goto :fail
)

rem -- C++/WinRT headers from whichever SDK vcvars selected -----------------
set "WINRT_INC=%WindowsSdkDir%Include\%WindowsSDKVersion%cppwinrt"
if exist "%WINRT_INC%\winrt\base.h" (
    set "INCLUDE=%INCLUDE%;%WINRT_INC%"
) else (
    echo [ERROR] C++/WinRT headers not found at "%WINRT_INC%". Install a Windows 10/11 SDK.
    goto :fail
)

set "OUT=build\%CONFIG%"
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
if not exist "%OUT%\testobj" mkdir "%OUT%\testobj"

set "CFLAGS=/nologo /EHsc /std:c++20 /W3 /utf-8 /Zi /FS /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX"
set "LFLAGS=/DEBUG"
set "RCFLAGS=/nologo"
if /i "%CONFIG%"=="debug" (
    set "CFLAGS=%CFLAGS% /Od /MTd /RTC1 /D_DEBUG"
    set "RCFLAGS=%RCFLAGS% /d_DEBUG"
) else (
    set "CFLAGS=%CFLAGS% /O2 /MT /DNDEBUG"
    set "LFLAGS=%LFLAGS% /OPT:REF /OPT:ICF"
)

rem Release parameters from the environment (CI): update repository, channel,
rem pre-release suffix. Local builds leave them unset (updates disabled).
if defined DI_UPDATE_REPO set "CFLAGS=%CFLAGS% /DDI_UPDATE_REPO=L\"%DI_UPDATE_REPO%\""
if defined DI_RELEASE_CHANNEL set "CFLAGS=%CFLAGS% /DDI_RELEASE_CHANNEL=\"%DI_RELEASE_CHANNEL%\""
if defined DI_VERSION_PRERELEASE set "CFLAGS=%CFLAGS% /DDI_VERSION_PRERELEASE=\"%DI_VERSION_PRERELEASE%\""

set "SHARED_SRC=app_shim.cpp StartupManager.cpp SettingsBackup.cpp zip_store.cpp file_util.cpp version_check.cpp semver.cpp json_lite.cpp crypto_util.cpp http_client.cpp UpdateManager.cpp Core\ActivityManager.cpp Core\LiveActivityProtocol.cpp Core\LiveActivityServer.cpp Diagnostics\Logger.cpp Diagnostics\CrashHandler.cpp Diagnostics\DiagnosticsExport.cpp"
set "APP_SRC=island.cpp standalone_main.cpp settings_dialog.cpp update_ui.cpp %SHARED_SRC%"
set "LIBS=ole32.lib oleaut32.lib shcore.lib d2d1.lib dwrite.lib dwmapi.lib gdi32.lib user32.lib shell32.lib runtimeobject.lib windowscodecs.lib setupapi.lib winhttp.lib pdh.lib winmm.lib advapi32.lib uuid.lib kernel32.lib comctl32.lib comdlg32.lib"

if "%SKIP_APP%"=="1" goto :tests

echo [..] Compiling resources
rc %RCFLAGS% /fo %OUT%\obj\app.res resources\app.rc
if errorlevel 1 (
    echo [ERROR] Resource compile failed.
    goto :fail
)

echo [..] Building %CONFIG% x64 (island.cpp takes about 30 seconds)
cl %CFLAGS% %APP_SRC% %OUT%\obj\app.res /Fo%OUT%\obj\ /Fd%OUT%\obj\vc.pdb /Fe%OUT%\dynamic-island.exe /link /SUBSYSTEM:WINDOWS %LFLAGS% /PDB:%OUT%\dynamic-island.pdb %LIBS%
if errorlevel 1 (
    echo [ERROR] Build failed.
    goto :fail
)
echo [OK] Built %OUT%\dynamic-island.exe

:tests
if "%RUN_TESTS%"=="0" goto :done
echo [..] Building unit tests
cl %CFLAGS% tests\unit_tests.cpp %SHARED_SRC% /Fo%OUT%\testobj\ /Fd%OUT%\testobj\vc.pdb /Fe%OUT%\unit_tests.exe /link /SUBSYSTEM:CONSOLE %LFLAGS% advapi32.lib user32.lib shell32.lib ole32.lib winhttp.lib
if errorlevel 1 (
    echo [ERROR] Test build failed.
    goto :fail
)
%OUT%\unit_tests.exe
if errorlevel 1 (
    echo [ERROR] Unit tests failed.
    goto :fail
)
echo [OK] Unit tests passed

:done
popd
exit /b 0

:fail
popd
exit /b 1
