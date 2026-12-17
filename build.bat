@echo off
setlocal
rem Сборка. Сам находит компилятор Visual Studio, CMake и Ninja.
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :novs
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS goto :novs
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
set CUDA=OFF
if defined CUDA_PATH set CUDA=ON
if not exist build\CMakeCache.txt (
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DGGML_CUDA=%CUDA%
    if errorlevel 1 (
        del build\CMakeCache.txt 2>nul
        exit /b 1
    )
)
cmake --build build
exit /b %errorlevel%

:novs
echo Не найден компилятор C++. Установите Build Tools для Visual Studio 2022
echo с компонентом "Разработка классических приложений на C++".
exit /b 1
