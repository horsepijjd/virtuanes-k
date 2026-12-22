@echo off
call "C:\MSVC600\VC98\Bin\VCVARS32.BAT" >nul
cd /d "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera"
cl /nologo /c /O2 /MT /GX /W3 /DWIN32 /D_WINDOWS /DNDEBUG /D_MBCS /Fo"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\ksock.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\ksock.cpp"
if errorlevel 1 exit /b 1
cl /nologo /c /O2 /MT /GX /W3 /DWIN32 /D_WINDOWS /DNDEBUG /D_MBCS /Fo"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kserver.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\kserver.cpp"
if errorlevel 1 exit /b 1
cl /nologo /c /O2 /MT /GX /W3 /DWIN32 /D_WINDOWS /DNDEBUG /D_MBCS /Fo"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kpeer.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\kpeer.cpp"
if errorlevel 1 exit /b 1
cl /nologo /c /O2 /MT /GX /W3 /DWIN32 /D_WINDOWS /DNDEBUG /D_MBCS /Fo"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kdir.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\kdir.cpp"
if errorlevel 1 exit /b 1
cl /nologo /c /O2 /MT /GX /W3 /DWIN32 /D_WINDOWS /DNDEBUG /D_MBCS /Fo"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kapi.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\kapi.cpp"
if errorlevel 1 exit /b 1
cl /nologo /c /O2 /MT /GX /W3 /DWIN32 /D_WINDOWS /DNDEBUG /D_MBCS /Fo"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kui.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\kui.cpp"
if errorlevel 1 exit /b 1
cl /nologo /c /O2 /MT /GX /W3 /DWIN32 /D_WINDOWS /DNDEBUG /D_MBCS /Fo"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\fallbacks.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\fallbacks.cpp"
if errorlevel 1 exit /b 1
rc /fo "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kaillera.res" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\kaillera.rc"
if errorlevel 1 exit /b 1
link /nologo /DLL /FIXED:NO /MACHINE:I386 /SUBSYSTEM:WINDOWS /DEF:"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\kailleraclient.def"  /MAP:"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\kailleraclient.map" /OUT:"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\kailleraclient.dll" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\ksock.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kserver.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kpeer.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kdir.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kapi.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kui.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\fallbacks.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\shims.obj" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\kaillera.res" kernel32.lib user32.lib gdi32.lib winmm.lib wsock32.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /GX /W3 /DWIN32 /Fo"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\harness.obj" /Fe"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\kaillera-test.exe" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\tests\harness.cpp" user32.lib kernel32.lib gdi32.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /GX /W3 /DWIN32 /Fo"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\obj\ktestserver.obj" /Fe"C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\out\ktestserver.exe" "C:\Users\john\Documents\github\virtuanes-k\win32s\kaillera\tests\ktestserver.cpp" wsock32.lib kernel32.lib
if errorlevel 1 exit /b 1
