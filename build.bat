@echo off
setlocal

set "ROOT=%~dp0"
set "BUILD_LOG=%ROOT%build.log"
if defined BUILD_LOG_ACTIVE goto :main
set BUILD_LOG_ACTIVE=1
call "%~f0" > "%BUILD_LOG%" 2>&1
set "BUILD_EXIT=%ERRORLEVEL%"
type "%BUILD_LOG%"
exit /b %BUILD_EXIT%

:main
set "BUILD_DIR=%ROOT%build"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSWHERE_OPTIONS=-latest -products * -requires Microsoft.Component.MSBuild"
set "VS_CPP_TOOLS=Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
set "VSWHERE_SEARCH=-find MSBuild\**\Bin\MSBuild.exe"

if not exist "%VSWHERE%" (
    echo ERROR: Could not find Visual Studio Installer's vswhere.exe.
    exit /b 1
)

for /f "usebackq delims=" %%I in (`"%VSWHERE%" %VSWHERE_OPTIONS% %VS_CPP_TOOLS% %VSWHERE_SEARCH%`) do set "MSBUILD=%%I"

if not defined MSBUILD (
    echo ERROR: Could not find MSBuild in a Visual Studio installation.
    exit /b 1
)

if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"
if errorlevel 1 exit /b 1

pushd "%BUILD_DIR%" || exit /b 1

cmake ..
if errorlevel 1 goto :cmake_failed

if not exist ALL_BUILD.vcxproj (
    echo ERROR: CMake did not generate ALL_BUILD.vcxproj.
    popd
    exit /b 1
)

"%MSBUILD%" ALL_BUILD.vcxproj /p:Configuration=RelWithDebInfo /p:Platform=x64
if errorlevel 1 goto :build_failed

popd
exit /b 0

:cmake_failed
echo ERROR: CMake configuration failed.
popd
exit /b 1

:build_failed
echo ERROR: MSBuild failed.
popd
exit /b 1
