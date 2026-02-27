@echo off
setlocal

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"

set "BUILD_DIR=%ROOT%\build"
set "EXE_PATH=%BUILD_DIR%\RelWithDebInfo\mixxx.exe"
set "RESOURCE_DIR=%ROOT%\res"
set "RESOURCE_LINK=%TEMP%\mixxx-dev-res-link"

mklink /J "%RESOURCE_LINK%" "%RESOURCE_DIR%" >NUL 2>NUL
if exist "%RESOURCE_LINK%\skins" (
    set "RESOURCE_DIR=%RESOURCE_LINK%"
)
set "RESOURCE_DIR_ARG=%RESOURCE_DIR:\=/%"

if not exist "%EXE_PATH%" (
    echo Mixxx executable not found at:
    echo   %EXE_PATH%
    echo Build it first from this repository root.
    exit /b 1
)

if not exist "%RESOURCE_DIR%\skins" (
    echo Mixxx resource directory not found at:
    echo   %RESOURCE_DIR%\skins
    exit /b 1
)

set "PATH=%BUILD_DIR%;%BUILD_DIR%\RelWithDebInfo;%BUILD_DIR%\Qt6\bin;%PATH%"
set "QT_PLUGIN_PATH=%BUILD_DIR%"
set "QML2_IMPORT_PATH=%BUILD_DIR%\Qt6\qml;%BUILD_DIR%\qml"

start "" "%EXE_PATH%" --resource-path "%RESOURCE_DIR_ARG%"

endlocal
exit /b 0
