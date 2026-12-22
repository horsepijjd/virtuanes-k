@echo off
call "C:\MSVC600\VC98\Bin\VCVARS32.BAT" >nul
cd /d "%~dp0\.."
cl /nologo /c /O2 /MT /GX /W3 /DWIN32 /DNDEBUG /Fo.\out\ ksock.cpp kserver.cpp kpeer.cpp
