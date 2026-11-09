@echo off
setlocal
cd /d "%~dp0"
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
set "LAB_VS="
for /f "tokens=*" %%i in ('vswhere -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath') do set "LAB_VS=%%i"
if not defined LAB_VS exit /b 1
call "%LAB_VS%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if not exist "%VULKAN_SDK%\Include\vulkan\vulkan.h" for /d %%i in ("C:\VulkanSDK\*") do if exist "%%i\Include\vulkan\vulkan.h" set "VULKAN_SDK=%%i"
set "PATH=%VULKAN_SDK%\Bin;%PATH%"
set "LAB_CMAKE=%LAB_VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
set "LAB_NINJA=%LAB_VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
"%LAB_CMAKE%" -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="%LAB_NINJA%" -DFETCHCONTENT_UPDATES_DISCONNECTED=ON
if errorlevel 1 exit /b 1
"%LAB_CMAKE%" --build build-release --parallel
if errorlevel 1 exit /b 1
echo Build complete: build-release\vulkan-starter-app.exe
