@echo off
setlocal

rem Force English output from MSVC tools (needs the English language pack)
set "VSLANG=1033"

rem This script lives in <root>\projects, so the project root is one level up
set "SCRIPT_DIR=%~dp0"
for %%i in ("%~dp0..") do set "ROOT=%%~fi"

set "ARCH=x64"
set "CONFIG=Debug"
set "JOBS=%NUMBER_OF_PROCESSORS%"
set "TARGET_ARGS="
set "CLEAN_ARGS="

:parse
if "%~1"=="" goto parsed
if /i "%~1"=="-h" goto help
if /i "%~1"=="--help" goto help
if /i "%~1"=="debug"          (set "CONFIG=Debug"             & shift & goto parse)
if /i "%~1"=="release"        (set "CONFIG=Release"           & shift & goto parse)
if /i "%~1"=="relwithdebinfo" (set "CONFIG=RelWithDebInfo"    & shift & goto parse)
if /i "%~1"=="minsizerel"     (set "CONFIG=MinSizeRel"        & shift & goto parse)
if /i "%~1"=="x64"            (set "ARCH=x64"                 & shift & goto parse)
if /i "%~1"=="x86"            (set "ARCH=x86"                 & shift & goto parse)
if /i "%~1"=="arm64"          (set "ARCH=arm64"               & shift & goto parse)
if /i "%~1"=="rebuild"        (set "CLEAN_ARGS=--clean-first" & shift & goto parse)
if /i "%~1"=="-t" goto opt_target
if /i "%~1"=="-j" goto opt_jobs
echo [ERROR] Unknown argument: %~1
goto usage_error

:opt_target
if "%~2"=="" goto missing_value
set TARGET_ARGS=--target "%~2"
shift
shift
goto parse

:opt_jobs
if "%~2"=="" goto missing_value
for /f "delims=0123456789" %%x in ("%~2") do goto bad_jobs
if "%~2"=="0" goto bad_jobs
set "JOBS=%~2"
shift
shift
goto parse

:parsed
set "BUILD_DIR=%ROOT%\build\%ARCH%"

if exist "%BUILD_DIR%\CMakeCache.txt" goto configured
echo [INFO] Project is not configured for %ARCH%, running cmake.cmd first.
call "%SCRIPT_DIR%cmake.cmd" %ARCH%
if not "%ERRORLEVEL%"=="0" exit /b 1

:configured
rem Build with the same CMake executable that configured the project
set "CMAKE_EXE="
for /f "tokens=1,* delims==" %%a in ('findstr /b /c:"CMAKE_COMMAND:INTERNAL=" "%BUILD_DIR%\CMakeCache.txt"') do set "CMAKE_EXE=%%b"
if not defined CMAKE_EXE goto bad_cache
set "CMAKE_EXE=%CMAKE_EXE:/=\%"
if not exist "%CMAKE_EXE%" goto no_cmake

rem Enable parallel compilation of source files inside each MSBuild project
set "UseMultiToolTask=true"
set "EnforceProcessCountAcrossBuilds=true"
set "CL_MPCount=%JOBS%"

echo [INFO] Build dir : "%BUILD_DIR%"
echo [INFO] Config    : %CONFIG% - %ARCH%
echo [INFO] Jobs      : %JOBS%
echo.

"%CMAKE_EXE%" --build "%BUILD_DIR%" --config %CONFIG% --parallel %JOBS% %TARGET_ARGS% %CLEAN_ARGS%
if not "%ERRORLEVEL%"=="0" goto build_failed

echo.
echo [INFO] Compile succeeded: %CONFIG% - %ARCH%
rem ---------- Run tests ----------
set "SKIP_REASON="
set "TESTING="
for /f "tokens=1,* delims==" %%a in ('findstr /b /c:"BUILD_TESTING:" "%BUILD_DIR%\CMakeCache.txt"') do set "TESTING=%%b"
for %%v in (OFF FALSE NO N 0) do if /i "%TESTING%"=="%%v" set "SKIP_REASON=BUILD_TESTING is %TESTING%"
if defined TARGET_ARGS set "SKIP_REASON=only a single target was built (-t)"
if /i "%ARCH%"=="arm64" if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" set "SKIP_REASON=arm64 tests cannot run on this machine"
if defined SKIP_REASON goto skip_tests

set "CTEST_EXE="
for /f "tokens=1,* delims==" %%a in ('findstr /b /c:"CMAKE_CTEST_COMMAND:INTERNAL=" "%BUILD_DIR%\CMakeCache.txt"') do set "CTEST_EXE=%%b"
if not defined CTEST_EXE goto no_ctest
set "CTEST_EXE=%CTEST_EXE:/=\%"
if not exist "%CTEST_EXE%" goto no_ctest

echo.
echo [INFO] Running tests: %CONFIG% - %ARCH%
pushd "%BUILD_DIR%"
"%CTEST_EXE%" -C %CONFIG% --verbose --output-on-failure -j %JOBS%
set "TEST_RESULT=%ERRORLEVEL%"
popd
if not "%TEST_RESULT%"=="0" goto test_failed

echo.
echo [INFO] Tests passed: %CONFIG% - %ARCH%
exit /b 0

:skip_tests
echo [INFO] Tests skipped: %SKIP_REASON%
exit /b 0

:test_failed
echo.
echo [ERROR] Tests failed: %CONFIG% - %ARCH%
exit /b 1

:no_ctest
echo [ERROR] CTest not found. Check CMAKE_CTEST_COMMAND in "%BUILD_DIR%\CMakeCache.txt"
exit /b 1

:bad_cache
echo [ERROR] "%BUILD_DIR%\CMakeCache.txt" is incomplete or invalid.
echo         Run: .\projects\cmake.cmd %ARCH% clean
exit /b 1

:no_cmake
echo [ERROR] CMake not found: "%CMAKE_EXE%"
echo         Run: .\projects\cmake.cmd %ARCH% clean
exit /b 1

:build_failed
echo.
echo [ERROR] Compile failed: %CONFIG% - %ARCH%
exit /b 1

:missing_value
echo [ERROR] Missing value for "%~1"
goto usage_error

:bad_jobs
echo [ERROR] -j expects a positive integer, got "%~2"
goto usage_error

:help
call :print_usage
exit /b 0

:usage_error
call :print_usage
exit /b 1

:print_usage
echo.
echo Usage: .\projects\compile.cmd [config] [arch] [rebuild] [-t target] [-j N]
echo.
echo   config      Debug ^| Release ^| RelWithDebInfo ^| MinSizeRel, default: Debug
echo   arch        x64 ^| x86 ^| arm64, default: x64
echo   rebuild     Clean the build outputs first, then compile
echo   -t target   Compile only the specified target
echo   -j N        Number of parallel jobs, default: number of CPU cores
echo   -h, --help  Show this help
echo.
echo Examples:
echo   .\projects\compile.cmd
echo   .\projects\compile.cmd release
echo   .\projects\compile.cmd release x86 rebuild
echo   .\projects\compile.cmd debug -t my_app -j 8
exit /b 0