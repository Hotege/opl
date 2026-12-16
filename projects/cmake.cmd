@echo off
setlocal

rem Force English output from MSVC tools (needs the English language pack)
set "VSLANG=1033"

rem This script lives in <root>\projects, so the project root is one level up
for %%i in ("%~dp0..") do set "ROOT=%%~fi"

set "ARCH=x64"
set "PLATFORM=x64"
set "VC_COMPONENT=Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
set "CLEAN=0"
set "CMAKE_ARGS="

:parse
if "%~1"=="" goto parsed
if /i "%~1"=="-h" goto help
if /i "%~1"=="--help" goto help
if /i "%~1"=="x64" goto arch_x64
if /i "%~1"=="x86" goto arch_x86
if /i "%~1"=="arm64" goto arch_arm64
if /i "%~1"=="clean" goto opt_clean
set "ARG=%~1"
if "%ARG:~0,2%"=="-D" goto opt_define
echo [ERROR] Unknown argument: %~1
goto usage_error

:arch_x64
set "ARCH=x64"
set "PLATFORM=x64"
set "VC_COMPONENT=Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
shift
goto parse

:arch_x86
set "ARCH=x86"
set "PLATFORM=Win32"
set "VC_COMPONENT=Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
shift
goto parse

:arch_arm64
set "ARCH=arm64"
set "PLATFORM=ARM64"
set "VC_COMPONENT=Microsoft.VisualStudio.Component.VC.Tools.ARM64"
shift
goto parse

:opt_clean
set "CLEAN=1"
shift
goto parse

rem cmd treats "=" as an argument separator, so -DNAME=VALUE may arrive as two arguments
:opt_define
shift
for /f "tokens=1,* delims==" %%a in ("%ARG%") do if not "%%b"=="" goto add_define
if "%~1"=="" goto bad_define
set "ARG=%ARG%=%~1"
shift
:add_define
set CMAKE_ARGS=%CMAKE_ARGS% "%ARG%"
goto parse

:parsed
if not exist "%ROOT%\CMakeLists.txt" goto no_cmakelists
set "BUILD_DIR=%ROOT%\build\%ARCH%"

rem Locate Visual Studio or Build Tools with the required C++ toolset
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
where vswhere >nul 2>nul
if errorlevel 1 goto no_vs

set "VS_PATH="
set "VS_VERSION="
for /f "usebackq delims=" %%i in (`vswhere -latest -products * -requires %VC_COMPONENT% -property installationPath`) do set "VS_PATH=%%i"
for /f "usebackq delims=" %%i in (`vswhere -latest -products * -requires %VC_COMPONENT% -property installationVersion`) do set "VS_VERSION=%%i"
if not defined VS_PATH goto no_vs

set "VS_MAJOR="
for /f "tokens=1 delims=." %%i in ("%VS_VERSION%") do set "VS_MAJOR=%%i"

set "GENERATOR="
if "%VS_MAJOR%"=="15" set "GENERATOR=Visual Studio 15 2017"
if "%VS_MAJOR%"=="16" set "GENERATOR=Visual Studio 16 2019"
if "%VS_MAJOR%"=="17" set "GENERATOR=Visual Studio 17 2022"
if "%VS_MAJOR%"=="18" set "GENERATOR=Visual Studio 18 2026"
if not defined GENERATOR goto bad_vs_version

rem Use CMake from PATH if it supports this generator, otherwise the one bundled with VS
set "CMAKE_EXE=cmake"
cmake --help 2>nul | findstr /l /c:"%GENERATOR%" >nul
if not errorlevel 1 goto cmake_ok
set "CMAKE_EXE=%VS_PATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not exist "%CMAKE_EXE%" goto no_cmake
:cmake_ok

if not "%CLEAN%"=="1" goto run
if not exist "%BUILD_DIR%" goto run
echo [INFO] Removing "%BUILD_DIR%"
rmdir /s /q "%BUILD_DIR%"
if exist "%BUILD_DIR%" goto clean_failed

:run
echo [INFO] Source    : "%ROOT%"
echo [INFO] Build dir : "%BUILD_DIR%"
echo [INFO] Generator : %GENERATOR% - %PLATFORM%
echo [INFO] CMake     : "%CMAKE_EXE%"
echo.

"%CMAKE_EXE%" -S "%ROOT%" -B "%BUILD_DIR%" -G "%GENERATOR%" -A %PLATFORM% %CMAKE_ARGS%
if not "%ERRORLEVEL%"=="0" goto configure_failed

echo.
echo [INFO] Configure succeeded.
exit /b 0

:no_cmakelists
echo [ERROR] CMakeLists.txt not found in "%ROOT%"
exit /b 1

:no_vs
echo [ERROR] No Visual Studio or Build Tools installation with MSVC for %ARCH% was found.
echo         Required component: %VC_COMPONENT%
exit /b 1

:bad_vs_version
echo [ERROR] Unsupported Visual Studio version: "%VS_VERSION%"
exit /b 1

:no_cmake
echo [ERROR] No CMake supporting "%GENERATOR%" was found.
echo         Install or update CMake, or add "C++ CMake tools for Windows" in the VS Installer.
exit /b 1

:clean_failed
echo [ERROR] Failed to remove "%BUILD_DIR%". Close any program that is using it and retry.
exit /b 1

:configure_failed
echo.
echo [ERROR] Configure failed. If the generator or toolchain has changed, retry with "clean".
exit /b 1

:bad_define
echo [ERROR] Missing value for "%ARG%". Expected -DNAME=VALUE
exit /b 1

:help
call :print_usage
exit /b 0

:usage_error
call :print_usage
exit /b 1

:print_usage
echo.
echo Usage: .\projects\configure.cmd [x64^|x86^|arm64] [clean] [-DNAME=VALUE ...]
echo.
echo   x64 ^| x86 ^| arm64   Target architecture, default: x64
echo   clean               Delete the build directory before configuring
echo   -DNAME=VALUE        Extra CMake cache variable, can be repeated
echo   -h, --help          Show this help
echo.
echo Examples:
echo   .\projects\configure.cmd
echo   .\projects\configure.cmd x86
echo   .\projects\configure.cmd clean -DBUILD_TESTING=OFF
exit /b 0