@echo off
setlocal
pushd "%~dp0"
if errorlevel 1 exit /b 1
if not exist build mkdir build
set "MODE=%~1"
if /I "%MODE%"=="msvc" goto findvs
where g++.exe >nul 2>&1
if not errorlevel 1 goto gcc
:findvs
where cl.exe >nul 2>&1
if not errorlevel 1 goto msvc
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto missing
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%I"
if not defined VSDIR goto missing
call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if errorlevel 1 goto failed
goto msvc
:gcc
echo [DiskLens] Compiler: MinGW-w64
g++.exe --version
set "OPTS=-std=c++17 -O2 -Wall -Wextra -Isrc -finput-charset=UTF-8 -fexec-charset=UTF-8"
g++.exe %OPTS% -c src\scanner.cpp -o build\scanner.o
if errorlevel 1 goto failed
g++.exe %OPTS% tests\test.cpp build\scanner.o -static -o build\test.exe
if errorlevel 1 goto failed
build\test.exe
if errorlevel 1 goto failed
g++.exe %OPTS% tests\benchmark.cpp build\scanner.o -static -o build\benchmark.exe
if errorlevel 1 goto failed
g++.exe %OPTS% src\desktop.cpp build\scanner.o -static -mwindows -lcomctl32 -lcomdlg32 -lole32 -luuid -lshell32 -lgdi32 -luser32 -o DiskLens.exe
if errorlevel 1 goto failed
goto done
:msvc
echo [DiskLens] Compiler: Microsoft C++
set "OPTS=/nologo /std:c++17 /EHsc /O2 /utf-8 /MT /Isrc /D_CRT_SECURE_NO_WARNINGS"
cl.exe %OPTS% /c src\scanner.cpp /Fobuild\scanner.obj
if errorlevel 1 goto failed
cl.exe %OPTS% tests\test.cpp build\scanner.obj /Fobuild\test.obj /Febuild\test.exe
if errorlevel 1 goto failed
build\test.exe
if errorlevel 1 goto failed
cl.exe %OPTS% tests\benchmark.cpp build\scanner.obj /Fobuild\benchmark.obj /Febuild\benchmark.exe
if errorlevel 1 goto failed
cl.exe %OPTS% src\desktop.cpp build\scanner.obj /Fobuild\desktop.obj /FeDiskLens.exe /link /SUBSYSTEM:WINDOWS comctl32.lib comdlg32.lib ole32.lib uuid.lib shell32.lib gdi32.lib user32.lib
if errorlevel 1 goto failed
:done
echo [OK] DiskLens.exe is ready. Use the sample button to verify.
popd
exit /b 0
:missing
echo [ERROR] Need a Windows C++17 compiler. Use MinGW-w64 GCC 10+ or MSVC 2019/2022 with Windows SDK.
echo See README.md for supported compilers and build instructions.
:failed
echo [ERROR] Build or tests failed. Read the first error above. No application started.
popd
exit /b 1
