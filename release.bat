@echo off
set "GAME_EXE=AlterEcho"
cd /d "%~dp0"
set "OUT=out\build\release"
set "D3DCOMPILER=%ProgramFiles(x86)%\Windows Kits\10\Redist\D3D\x64\d3dcompiler_47.dll"
if not exist "%D3DCOMPILER%" (echo d3dcompiler_47.dll not found: install the Windows SDK from the Visual Studio Installer & exit /b 1)
rem the Visual C++ runtime beside the executable, so a fresh Windows install needs nothing more
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSDIR=%%i"
for /d %%v in ("%VSDIR%\VC\Redist\MSVC\1*") do for /d %%c in ("%%v\x64\Microsoft.VC*.CRT") do set "VCRUNTIME=%%c"
if not exist "%VCRUNTIME%\vcruntime140.dll" (echo Visual C++ runtime not found: install Visual Studio with the C++ workload & exit /b 1)
if not exist "%OUT%\%GAME_EXE%.exe" call build.bat || exit /b 1
rem the configure step writes where the SDK is
if not exist "%OUT%\sdk_dir.txt" cmake --preset release >nul || exit /b 1
if not exist "%OUT%\sdk_dir.txt" echo %OUT%\sdk_dir.txt was not written, update the SDK. && exit /b 1
set /p SDK=<out\build\release\sdk_dir.txt
del /q "%GAME_EXE%.zip" "%GAME_EXE%.zip.sha256" 2>nul
rem gathered in a folder first, with an empty assets folder beside the exe, where the game (files or .iso) goes
set "REL=%OUT%\release"
rd /s /q "%REL%" 2>nul
mkdir "%REL%\assets"
rem only the runtime DLLs the executables import; xbe_recomp.exe needs its own copy, Windows only looks beside the
rem exe it starts
del /q "%OUT%\compiler\*.dll" 2>nul
for %%f in (msvcp140 vcruntime140) do copy /y "%VCRUNTIME%\%%f.dll" "%OUT%\compiler\" >nul
rem The compiler folder without its work folder: no game code goes in the zip, the first start builds it. script_image.exe
rem in it adds the level scripts, and compiler\code holds the sources of ours that go with them. 
for %%f in (clang.exe lld-link.exe xbe_recomp.exe script_image.exe "%GAME_EXE%.lib" code\script_table.cpp config\game.toml) do if not exist "%OUT%\compiler\%%~f" (echo %OUT%\compiler\%%~f is missing, run build.bat & exit /b 1)
robocopy "%OUT%\compiler" "%REL%\compiler" /e /xd work /njh /njs /ndl /nfl /np >nul
if errorlevel 8 (echo Copying the compiler folder failed & exit /b 1)
robocopy "%OUT%\tools" "%REL%\tools" /e /njh /njs /ndl /nfl /np >nul
if errorlevel 8 (echo Copying the tools folder failed & exit /b 1)
rem every renderer, for the launcher to install the ones the player chooses: nothing is installed in the zip itself
for %%r in (d3d11 d3d12 vulkan) do if not exist "%OUT%\renderer_store\%%r\%GAME_EXE%_%%r.dll" (echo The %%r renderer is missing, run build.bat & exit /b 1)
robocopy "%OUT%\renderer_store" "%REL%\renderer_store" /e /njh /njs /ndl /nfl /np >nul
if errorlevel 8 (echo Copying the renderers failed & exit /b 1)
for %%f in ("%OUT%\%GAME_EXE%.exe" "%OUT%\%GAME_EXE%Launcher.exe" README.md CREDITS.md LICENSE.md "%SDK%\THIRD_PARTY.txt" "%D3DCOMPILER%" "%VCRUNTIME%\msvcp140.dll" "%VCRUNTIME%\vcruntime140.dll" "%VCRUNTIME%\vcruntime140_1.dll") do copy /y "%%~f" "%REL%\" >nul || (echo %%~f could not be copied & exit /b 1)
rem no icon, preview or other picture from the game, neither in the zip nor in the sources beside it
powershell -NoProfile -ExecutionPolicy Bypass -File tools\check_no_art.ps1 "%REL%" || (echo The release was not packed. & exit /b 1)
powershell -NoProfile -ExecutionPolicy Bypass -File tools\check_no_art.ps1 "%CD%" out,build,assets,generated,hdd,logs,textures,movies,sounds,mods,docs,.git,.vs || (echo The release was not packed. & exit /b 1)
rem tar comes with Windows and writes a .zip by the name
"%SystemRoot%\System32\tar.exe" -a -c -f "%GAME_EXE%.zip" -C "%REL%" * || (echo Writing %GAME_EXE%.zip failed & exit /b 1)
rem the launcher only installs an update whose SHA-256 is published beside it
powershell -NoProfile -Command "$h = (Get-FileHash -LiteralPath '%GAME_EXE%.zip' -Algorithm SHA256).Hash.ToLower(); [IO.File]::WriteAllText('%CD%\%GAME_EXE%.zip.sha256', $h + '  %GAME_EXE%.zip')" || (echo Writing %GAME_EXE%.zip.sha256 failed & exit /b 1)
rd /s /q "%REL%"
echo %GAME_EXE%.zip written.
