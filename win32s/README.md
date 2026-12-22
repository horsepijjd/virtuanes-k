# VirtuaNES-K for Win32s and Windows NT 3.1

A build of VirtuaNES-K that runs on Windows 3.1 / Windows for Workgroups 3.11 with Win32s 1.25a,
WinOS/2 with Win32s, Windows NT 3.1 and Windows 95, without DirectX. Everything except the
Kaillera client DLL is linked statically: the program imports only KERNEL32, USER32, GDI32,
ADVAPI32 (registry), COMDLG32, SHELL32, WINMM, WSOCK32 and VERSION, and only functions present in
both Windows NT 3.1 and Win32s 1.25a.

## Building

Requirements: Visual C++ 6.0 in `C:\MSVC600`, Visual Studio 2019 (only for the host tools `ml.exe`
and `w32sres.exe`), the DirectX headers of the Windows SDK 7.1A (headers only, nothing links to
DirectX), the zlib submodule.

```powershell
.\win32s\build.ps1            # build/win32s/VirtuaNES-K.exe and English.vlp
.\win32s\build.ps1 -Incremental
```

The script compiles the sources of `VirtuaNES.dsp` with `/DVNK_W32S`, links with the
single-threaded C runtime (LIBC), patches the PE subsystem and OS version to 3.10
(`set-pe-version.ps1`; the VC6 linker refuses 3.10) and fails when the import table names a
function that NT 3.1 or Win32s cannot resolve (`check-imports.ps1` against `allowed-imports.txt`,
which `make-allowed.ps1` generated from the NT 3.1 SDK CD's `I386\*.DL_` and Win32s 1.25a's
`Setup\*.DL_`). Relocations are kept (`/FIXED:NO`): Win32s loads every program into one address
space. Copy `kailleraclient.dll` (the Win32s Kaillera client, its own repository
`kailleraclient-w32s`) next to the executable for Kaillera.

## What is different from the DirectX builds

| Part | Win32s build |
| --- | --- |
| Video | `ddraw.cpp`: the DirectDraw 7 interfaces DirectDraw.cpp uses, over GDI. 8-bit surfaces with the logical palette on 256-color displays, otherwise 32-bit surfaces presented as top-down 32-bit DIBs, bottom-up 32-bit DIBs or 24-bit DIBs, whichever GDI accepts (Windows 3.1's GDI only takes 24-bit). Works at every depth from 256 colors up. Full screen is the window covering the screen in the current display mode. |
| Sound | `sound.cpp`: the emulator's stream in waveOut blocks, polled (no callbacks), about 100 ms queued. External sound files (ESF) are not played. |
| Input | `input.cpp`: keyboard from `GetKeyboardState`, mapped to the DIK_ codes of the configuration; joysticks through `joyGetDevCaps`/`joyGetPos`, i.e. the Windows 3.1 joystick driver (IBMJOY.DRV, KPJOY.DRV), WinOS/2's or Windows NT/95's. Two axes (three when the driver reports Z) and four buttons per stick. |
| Threads | Win32s has none. The emulator runs from the message loops (`CEmuThread::Idle`); events are handled at once. The netplay workers (KNet setup and admission, the UDP bridge) are coroutines (`thread.cpp`) that run whenever they would wait in `select`, `Sleep` or `WaitForSingleObject`. The Matterbridge relay (WinINet) is off. |
| Common controls | `comctl.cpp`: list view, header, trackbar, progress, up-down, tab, status bar and image lists, linked in. `w32sres.cpp` renames the classes in the dialog templates. |
| Resources | `w32sres.cpp` converts DIALOGEX/MENUEX to DIALOG/MENU and removes styles Windows 3.1 does not know. `English.vlp` is rebuilt from the release plug-in's resources as a plain resource DLL. |
| Small screens | `fit.cpp`: a dialog larger than the screen is shrunk to it and scrolls; the focused control is scrolled into view. Usable at 320x240 (play full screen there). |
| Missing APIs | `imports.txt` + `make-shims.ps1` + `fallbacks.cpp`: functions NT 3.1 or Win32s lack (also those the VC6 C runtime imports, e.g. `LCMapStringA`) are looked up at the first call and replaced when absent; AVI recording (VfW/ACM) works where Video for Windows provides `MSVFW32.DLL`/`MSACM32.DLL`. Folder selection uses `folder.cpp` without a shell folder browser. |

## Testing

The VMs used for testing (QEMU 11.2 and DOSBox-X) are described in `docs/win32s-testing.md`.
