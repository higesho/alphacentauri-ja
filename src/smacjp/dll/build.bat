@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" >nul
cd /d "%~dp0"
set O=..\build\release
set DEF=
if "%1"=="test" (
  set O=..\build\test
  set DEF=/DSMACJP_TEST
)
if not exist %O% mkdir %O%
if exist smacjp.rc (rc /nologo /fo %O%\smacjp.res smacjp.rc || exit /b 1) else (echo. > nul)
set RES=
if exist %O%\smacjp.res set RES=%O%\smacjp.res
cl /nologo /O2 /W3 /MT /LD /utf-8 %DEF% smacjp.c %RES% /Fo%O%\ /Fe:%O%\winmm.dll /link /DEF:winmm.def /IMPLIB:%O%\winmm.lib kernel32.lib user32.lib gdi32.lib || exit /b 1
