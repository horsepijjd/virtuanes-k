# VirtuaNES-K 0.97.2

**All Kaillera players must upgrade to VirtuaNES-K 0.97.2.** Earlier releases use an incompatible packet format.

- Kaillera multiplayer now uses five bytes per player, down from 16. Compressed saves and states transfer in consecutive calls, with startup padding for the n02 client and support for delayed replies.
- The ROM catalog now uses No-Intro headered NES and Famicom Disk System (FDS) titles. It refreshes cached names automatically.
- FDS games work over Kaillera and direct TCP or UDP netplay. Raw and headered copies of the same disk match. The host controls disk changes and shares saved disk changes without overwriting guest saves.
- Reset now initializes all four controller registers and the FDS drive controls consistently across players.

For FDS, place a matching `DISKSYS.ROM` BIOS beside each player's executable. FDS sessions start from reset and disable synchronized state loads, Back Buffer and late joining. FDS testing used generated disk and BIOS fixtures.

Choose the Windows x64, x86 or legacy x86 VC6 ZIP. Each includes the English language plug-in and the matching Kaillera client. Extract it to a writable folder and supply your own ROMs. See the included README for setup.

**Windows 3.1, Windows NT 3.1 and later: the Win32s ZIP** (`windows-x86-win32s`) runs on Windows 3.1 and Windows for Workgroups 3.11 with Win32s 1.25a, WinOS/2, Windows NT 3.1, Windows 95 and every later Windows. It uses DirectDraw, DirectSound and DirectInput when Windows has them and otherwise draws with GDI (WinG when installed) and plays through waveOut, at any display depth from 256 colors and down to 320x240 (**Option > Small GUI**). Gamepads use the Windows joystick driver, and direct netplay and Kaillera (the included Win32s `KAILLERA.DLL`, with server games, P2P and krec recordings) work over Winsock 1.1. File names are 8.3: `VNESK.EXE` keeps its settings in `VNESK.INI`. This build has no netplay encryption. See `README.TXT` in the ZIP.

Opt-in wolfSSL builds can use a managed CA bundle and fallback entropy when Windows providers are unavailable. Open **Encryption → Advanced** to select the fallback sources or refresh the bundle manually. Matterbridge HTTPS also uses the managed bundle when WinINet or the Windows roots are unavailable.
