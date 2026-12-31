@echo off
setlocal
set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"

set "VCVARS="
if exist "D:\VS2022BT\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=D:\VS2022BT\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS if exist "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
)
if not defined VCVARS (
  echo vcvars64.bat not found - install Visual Studio Build Tools with C++ workload.
  exit /b 1
)
call "%VCVARS%" >nul || exit /b 1

cd /d "%ROOT%"
if not exist build mkdir build
if not exist res\app.ico (
  python res\make_icon.py || exit /b 1
)

rc /nologo /fo build\app.res res\app.rc || exit /b 1
cl /nologo /std:c++20 /O2 /Oi /Gy /GL /EHsc /MT /W4 /utf-8 /DUNICODE /D_UNICODE /Fobuild\ /Fe:build\deskfold.exe src\main.cpp src\popup.cpp src\shell_util.cpp src\icon_worker.cpp build\app.res /link /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:res\app.manifest
if errorlevel 1 exit /b 1
echo.
echo Build OK: %ROOT%\build\deskfold.exe
