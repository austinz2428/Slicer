@echo off
rem Builds slicer.exe with the newest Visual Studio (or its free Build Tools) on this PC.
setlocal
cd /d "%~dp0"
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS echo Install "Desktop development with C++" from the Visual Studio Installer first.& exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build mkdir build
cd build
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release .. >configure.log || (type configure.log & exit /b 1)
cmake --build . || exit /b 1
del /q ..\slicer.old*.exe 2>nul
copy /y slicer.exe ..\slicer.exe >nul 2>nul
rem An open slicer cannot be overwritten, but it can be renamed. It keeps running until its window is closed.
if errorlevel 1 ( ren ..\slicer.exe slicer.old%RANDOM%.exe & copy /y slicer.exe ..\slicer.exe >nul || exit /b 1 )
if exist stepread.exe (
  if not exist ..\step mkdir ..\step
  copy /y stepread.exe ..\step\ >nul
  copy /y ..\third_party\occt\bin\*.dll ..\step\ >nul
)
echo Built slicer.exe
