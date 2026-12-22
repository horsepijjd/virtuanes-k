# VirtuaNES-K for Win32s and Windows NT 3.1

A build of VirtuaNES-K that runs on Windows 3.1 / Windows for Workgroups 3.11 with Win32s 1.25a,
WinOS/2 with Win32s, Windows NT 3.1 and Windows 95, without DirectX. Everything except the
Kaillera client DLL is linked statically: the program imports only KERNEL32, USER32, GDI32,
ADVAPI32 (registry), COMDLG32, SHELL32, WINMM, WSOCK32 and VERSION, and only functions present in
both Windows NT 3.1 and Win32s 1.25a.

## Building

Requirements:

- Visual C++ 6.0 in `C:\MSVC600`.
- Visual Studio 2019, only for the host tools `ml.exe` and `w32sres.exe`.
- The DirectX headers of the Windows SDK 7.1A. Only the headers are used; nothing links to DirectX.
- The zlib submodule.
- [vc6-win32s-runtime](../../vc6-win32s-runtime), the fixed Visual C++ 6.0 runtime for Win32s, checked
  out next to this repository (`..\vc6-win32s-runtime`), or anywhere with `VC6W32S_RUNTIME` set to its path.

```powershell
.\win32s\build.ps1              # build/win32s/VNESK.EXE, English.vlp, VNESK.MAP
.\win32s\build.ps1 -Incremental
.\win32s\test\build-auto.ps1    # build/win32s/W32AUTO.EXE (guest test automation)
```

The script compiles the sources of `VirtuaNES.dsp` with `/DVNK_W32S`, links them with the
single-threaded C runtime (LIBC), `/OPT:NOWIN98` (0x200 file alignment), `/FIXED:NO` and
`/ENTRY:W32sEntry`, and then runs the runtime's tools on the result:

- `set-pe-version.ps1` sets the subsystem and OS version to 3.10 and makes the import section
  writable. The VC6 linker refuses 3.10, and Win32s needs the writable import section.
- `check-imports.ps1` fails when the import table names a function that NT 3.1 or Win32s cannot
  resolve.

The runtime's README explains these fixes and its C runtime heap fix. Copy `KAILLERA.DLL` (the Win32s
Kaillera client from the `kailleraclient-w32s` repository) next to the executable for Kaillera.
`kailleraclient.dll` is also accepted where long file names exist.

File names are 8.3 because Windows 3.1 and NT 3.1 on FAT have no long names: `VNESK.EXE`,
`VNESK.INI`, `GAMEOPT.INI`, `ROMLIST.CAC`, and automatic movie names `DDHHMMSS.VMV`.

## What is different from the DirectX builds

| Part | Win32s build |
| --- | --- |
| Video | `ddraw.cpp` implements the DirectDraw 7 interfaces that DirectDraw.cpp uses, over GDI. On Win32s the frames are 8-bit at every display depth and drawn with an RGB color table, because Windows 3.1's GDI converts 24/32-bit DIBs slowly. On 256-color displays they are drawn through the logical palette (DIB_PAL_COLORS). On NT and 95 with more than 256 colors the surfaces are 32-bit. Display modes cannot change, so full screen is a window covering the screen in the current mode. |
| WinG | Optional. When `WING32.DLL` is installed (WinG 1.0), 8-bit frames go through a WinG bitmap. Without WinG nothing of it is loaded. `[Win32s] WinG=0` in `VNESK.INI` turns it off. |
| Sound | `sound.cpp` writes the emulator's stream to waveOut blocks, polled (no callbacks), with about 100 ms queued. When the device is busy, opening it is retried every 2 s. External sound files (ESF) are not played. |
| Input | `input.cpp` reads the keyboard with `GetKeyboardState` plus the key messages seen in the message loop, mapped to the DIK_ codes of the configuration. A key pressed and released between two polls still counts once. Joysticks go through `joyGetDevCaps`/`joyGetPos`, so they use the Windows 3.1 joystick driver (IBMJOY.DRV, KPJOY.DRV), WinOS/2's, or Windows NT/95's. Each stick has two axes (three when the driver reports Z) and four buttons. The center is the first reading, because an uncalibrated IBMJOY rests far from the middle of the 0-65535 range it reports. |
| Threads | Win32s has none. The emulator runs from the message loops (`CEmuThread::Idle`), and events are handled at once. The netplay workers (KNet setup and admission, the UDP bridge) are coroutines (`thread.cpp`) that run whenever they would wait in `select`, `Sleep` or `WaitForSingleObject`. The Matterbridge relay (WinINet) is off. |
| Common controls | `comctl.cpp` links in a list view, header, trackbar, progress bar, up-down control, tab control, status bar and image lists. `w32sres.cpp` renames the classes in the dialog templates (`W32sListView` etc.). The classes are also registered for the language plug-in's module, because Win32s does not find global classes for a dialog template in a DLL. |
| Resources | `w32sres.cpp` converts DIALOGEX/MENUEX to DIALOG/MENU and removes styles Windows 3.1 does not know. `English.vlp` is rebuilt from the release plug-in's resources as a plain resource DLL. |
| Small screens | `fit.cpp` shrinks a dialog larger than the screen to fit it and makes it scroll. The focused control is scrolled into view. The GUI is usable at 320x240, but games need full screen there. |
| Full screen | Alt+Enter (the Full screen shortcut) switches during a game. "Switch to fullscreen on ROM load" (Emulator settings) starts every game in full screen. |
| Missing APIs | `imports.txt` lists the functions that NT 3.1 or Win32s lack, including those the VC6 C runtime imports such as `LCMapStringA`. They are looked up at the first call and replaced when absent. The replacements are in vc6-win32s-runtime, and the VirtuaNES-specific ones are in `fallbacks.cpp`. AVI recording (VfW/ACM) works where Video for Windows provides `MSVFW32.DLL`/`MSACM32.DLL`. Folder selection uses `folder.cpp` instead of a shell folder browser. |

## Diagnostics

`[Win32s] Trace=1` in `VNESK.INI` writes `VNESK.LOG` next to the program. The log has start-up
checkpoints, crashes with registers, import resolution, dialog creation, WinG, joystick readings,
the palette of 8-bit frames, and emulator timing every 5 s.

## Testing

The VMs used for testing (QEMU 11.2 and DOSBox-X) are described in `docs/win32s-testing.md`.
`test/w32auto.cpp` (W32AUTO.EXE) drives the program inside a guest from a script. It posts key
messages, menu commands and dialog control changes, because keybd_event does nothing on Win32s.
