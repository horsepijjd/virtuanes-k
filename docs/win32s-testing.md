# Testing the Win32s build

The Win32s build (`win32s/`) was tested in four guest systems. Screenshots are in
[`docs/win32s/`](win32s/), one folder per system. The host scripts are copies in `win32s/test/host/`.
They assume the VM images and folders under `C:\Users\john\work` that were used for these tests,
so adapt the paths before using them elsewhere.

| Guest | Emulator | Display | Network | Sound |
| --- | --- | --- | --- | --- |
| Windows for Workgroups 3.11 + Win32s 1.25a | DOSBox-X 2026.10.01 (QEMU for netplay) (`machine=svga_s3`, dynamic core), C: a disk image, D: a host folder | VBESVGA.DRV, 640x480 at 8/15/16/24/32 bpp, 320x240 at 8/16 bpp | none (DOSBox-X's NE2000 is not recognized by WfW) | Sound Blaster 16 |
| Windows NT 3.1 | QEMU 11.2, `-cpu pentium -m 64` | 800x600x65536 | NE2000, TCP/IP, host 10.0.2.2 | Sound Blaster 1.x |
| Windows 95 RTM | QEMU 11.2, `-icount shift=4` | 640x480 | NE2000, TCP/IP | Sound Blaster 16 |
| OS/2 Warp 4.52 WinOS/2 + Win32s 1.25a | QEMU (patched for OS/2) | SNAP 800x600x65536 | PCnet, TCP/IP | Sound Blaster 16 (WinOS/2 Sound Blaster 1.5 driver) |

## Guest automation

`W32AUTO.EXE` (`win32s/test/w32auto.cpp`) runs a script inside the guest. It posts key messages,
menu commands and dialog control changes to the program and logs to `AUTO.LOG`. keybd_event does
nothing on Win32s, so the program also reads the key messages it receives (`W32sInputMessage`). With
`[Win32s] Trace=1` in `VNESK.INI`, the program writes `VNESK.LOG`.

- `dbxrun.ps1` / `dbxauto.ps1` start WfW in DOSBox-X with the program on D:. They run W32AUTO with a script, take a
  screenshot (PrintWindow) at every `shot` line, and show `AUTO.LOG`. `-Width/-Height/-Depth`
  select the VBESVGA mode, `-Pre` runs DOS commands before Windows (installing WinG), and
  `-Mapper` sets a DOSBox-X mapper file.
- `wfwnet.ps1` does it from WfW under QEMU, whose transfer drive is a FAT image (`make-xfer.ps1`, `readxfer.ps1`).
- `nettest-nt.ps1` hosts a netplay game with the x64 VirtuaNES-K on the host and joins it from NT 3.1.
  `w95test.ps1` does the same from Windows 95 after gameplay, a dialog and a fullscreen round trip.
  QEMU's vvfat transfer drive is read-only for the host (snapshot=on), so guest logs are read by
  opening them in Notepad and taking a QMP screenshot.

## Results

| Test | WfW 3.11 | NT 3.1 | Windows 95 | WinOS/2 |
| --- | --- | --- | --- | --- |
| Starts, plays Super Mario Bros. | yes | yes | yes | yes (WinOS/2 full screen) |
| Sound (WAV capture or audible) | yes | yes (94 k samples above 500 in 57 s) | yes (1.08 M samples above 500 in 60 s) | yes (about 21 s of audio, peak 14800) |
| Every settings dialog, cheat dialogs, launcher, ROM info, about, netplay | yes | yes (settings, joystick axis, palette, cheat dialogs, netplay) | yes (Graphics, Netplay) | yes (Graphics, Sound, Controller, Kaillera) |
| Fullscreen in and out mid-game | yes (4 switches) | yes | yes | yes |
| "Switch to fullscreen on ROM load" | yes | | | |
| 256 colors windowed and fullscreen | yes | | | |
| 15/16/24/32 bpp | yes | 16 bpp | 16 bpp | 16 bpp |
| 320x240, dialogs scroll | yes (8 and 16 bpp) | | | |
| Small GUI (Option > Small GUI) | yes (320x240 and 640x480) | | | |
| WinG installed / not installed | yes / yes | | | |
| Joystick (IBMJOY.DRV) | detected and read, see below | | | |
| Built-in netplay against the host | yes (TCP, under QEMU: NE2000 + TCP/IP-32) | yes (TCP and UDP) | yes (TCP) | yes (TCP) |

Notes:

- **WinG:** with WinG installed, the first frame takes about 40 s because WinG profiles the display
  once and stores the result in WIN.INI. After that the frame times are close to GDI's on DOSBox-X's
  emulated S3.
- **256 colors:** Win32s leaves a window's logical palette unchanged in AnimatePalette, which made
  the windowed 8-bit frames black. The runtime's AnimatePalette replacement now also sets the
  entries (vc6-win32s-runtime).
- **Joystick:** DOSBox-X (`joysticktype=4axis`) and IBMJOY.DRV show "Microsoft PC-joystick driver"
  in the Joystick Axis dialog, and `joyGetPos` returns readings (traced in VNESK.LOG). The
  uncalibrated driver rests at about 50200 of 0-65535, so the center is the first reading.
  DOSBox-X reads the host keyboard through DirectInput, so a test cannot inject stick movement
  without real input. Moving a physical stick still needs to be tried.
- **Windows 95 RTM:** its SHELL32 does not export `StrStrIA`/`StrCmpNIA` (NT 3.1 and Win32s do), so
  the program failed to load until the runtime replaced them.
- **UDP netplay:** the UDP session id needs random bytes. NT 3.1 and Win32s have no CryptoAPI, QEMU's Pentium has no RDRAND, and the Win32s build has no wolfSSL, so the id failed and UDP joins hung. `KEntropy.c` now falls back to timer jitter and system state on the Win32s build. That is enough to tell sessions apart, but it is not key material, and this build has no encryption anyway.
- **WinOS/2:** Win32s under WinOS/2 does not zero `.bss` (the uninitialized tail of `.data`) and does not grow the stack past the committed size. Static variables started with garbage (a black window), and the start-up stack probe crashed. vc6-win32s-runtime's entry code now zeroes `.bss` at start-up (no padding in the file). The stack commit is 128 KB of 1 MB: the deepest use measured with `[Win32s] Trace=1` (every dialog, netplay, Kaillera, fullscreen) was 25 KB after the 70 KB main frame object moved to the heap. WinOS/2 needs its own Sound Blaster 1.5 driver for sound (`vm\os2\README.md`), and only one WinOS/2 session can own the sound device.
- **Window dragging (Windows 11 host):** `win32s/test/host/hostdrag.ps1` drags the main window 20 times by its caption with real mouse input. The cursor ended where it was moved every time, the window followed, and the program kept responding. Grab a narrow window's caption near the left: on Windows 11 the caption buttons fill the middle of a 276-pixel window.
