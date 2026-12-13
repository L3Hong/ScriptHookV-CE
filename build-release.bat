@echo off
setlocal
pushd "%~dp0" || exit /b 1

set "CMAKE_EXE="
set "CONFIGURE_PRESET=windows-x64"
set "BUILD_PRESET=release"
rem Prefer Visual Studio 2026, including Insiders installations.
for /d %%I in ("%ProgramFiles%\Microsoft Visual Studio\18\*") do call :use_vs2026 "%%~I"
if not defined CMAKE_EXE (
    for /d %%I in ("%ProgramFiles%\Microsoft Visual Studio\2022\*") do call :use_cmake "%%~I"
)
if not defined CMAKE_EXE (
    for /f "delims=" %%I in ('where cmake.exe 2^>nul') do if not defined CMAKE_EXE set "CMAKE_EXE=%%I"
)
if not defined CMAKE_EXE (
    echo ERROR: CMake was not found. Install Visual Studio with Desktop development with C++ and CMake tools.
    goto :failed
)

echo Configuring %CONFIGURE_PRESET%...
"%CMAKE_EXE%" --preset "%CONFIGURE_PRESET%"
if errorlevel 1 goto :failed

echo Building Release...
"%CMAKE_EXE%" --build --preset "%BUILD_PRESET%" --parallel
if errorlevel 1 goto :failed

echo Release build succeeded. See the bin\Release folder in the build directory shown above.
popd
exit /b 0

:use_vs2026
call :use_cmake "%~1"
if defined CMAKE_EXE (
    set "CONFIGURE_PRESET=windows-x64-vs2026"
    set "BUILD_PRESET=release-vs2026"
)
exit /b 0

:use_cmake
if exist "%~1\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" set "CMAKE_EXE=%~1\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
exit /b 0

:failed
echo ERROR: Release build failed.
popd
exit /b 1
