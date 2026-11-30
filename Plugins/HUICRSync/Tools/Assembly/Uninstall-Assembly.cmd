@echo off
setlocal
set "adb=%ANDROID_HOME%\platform-tools\adb.exe"
if not exist "%adb%" set "adb=%ANDROID_SDK_ROOT%\platform-tools\adb.exe"
if not exist "%adb%" set "adb=%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe"
if "%~1"=="" (
    "%adb%" uninstall com.huicrsync.assembly
) else (
    "%adb%" -s "%~1" uninstall com.huicrsync.assembly
)
exit /b %errorlevel%
