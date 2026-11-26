@echo off
REM SimpleIME incremental build wrapper - MUST run under vcvars64 env
REM 2026-10-16: BuildTools now lives under "Program Files (x86)" — the previous
REM 64-bit install was removed by a C-drive cleanup, and without vcvars the
REM resource compiler cannot find winres.h (fatal error RC1015).
REM 2026-11-26: project moved to D:\Documents\DSH\simpleIME.
REM PATH additions: clang-cl (LLVM), ninja (VS), fontforge (lucide icon font).
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set "PATH=C:\Program Files\FontForgeBuilds\bin;C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;C:\Program Files\LLVM\bin;%PATH%"
set "VCPKG_ROOT=C:\dev\vcpkg"
set "MO2_MODS_PATH=E:\Skyrim AE\mods"
cd /d D:\Documents\DSH\simpleIME
cmake --build build\RelWithDebInfo-clangcl-ninja-vcpkg --config RelWithDebInfo 2>&1
exit /b %ERRORLEVEL%
