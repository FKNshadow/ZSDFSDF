@echo off
cd /d "%~dp0"
cmake -B build -A x64
if errorlevel 1 goto fail
cmake --build build --config Release
if errorlevel 1 goto fail

set "SRC=build\MiniFx_artefacts\Release\VST3\MiniFx.vst3"
set "DST=%CommonProgramFiles%\VST3\MiniFx.vst3"
if exist "%SRC%\" (
  xcopy /E /I /Y "%SRC%" "%DST%" >nul
) else (
  copy /Y "%SRC%" "%DST%" >nul
)
if errorlevel 1 (
  echo.
  echo Built OK, but could not copy to %CommonProgramFiles%\VST3
  echo Run build.bat as administrator or copy %SRC% there by hand.
) else (
  echo.
  echo Done. Plugin installed. In FL Studio: Options - Manage plugins - Find installed plugins.
)
pause
exit /b 0

:fail
echo.
echo Build failed. Send the text above to Claude.
pause
exit /b 1
