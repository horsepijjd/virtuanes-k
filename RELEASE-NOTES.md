# VirtuaNES-K 0.97.2

**All Kaillera players must upgrade to VirtuaNES-K 0.97.2.** Earlier releases use an incompatible packet format.

- Kaillera multiplayer now uses five bytes per player, down from 16. Compressed saves and states transfer in consecutive calls, with startup padding for the n02 client and support for delayed replies.
- The ROM catalog now uses No-Intro headered NES and Famicom Disk System (FDS) titles. It refreshes cached names automatically.
- FDS games work over Kaillera and direct TCP or UDP netplay. Raw and headered copies of the same disk match. The host controls disk changes and shares saved disk changes without overwriting guest saves.
- Reset now initializes all four controller registers and the FDS drive controls consistently across players.

For FDS, place a matching `DISKSYS.ROM` BIOS beside each player's executable. FDS sessions start from reset and disable synchronized state loads, Back Buffer and late joining. FDS testing used generated disk and BIOS fixtures.

Choose the Windows x64, x86 or legacy x86 VC6 ZIP. Each includes the English language plug-in and the matching Kaillera client. Extract it to a writable folder and supply your own ROMs. See the included README for setup.

Opt-in wolfSSL builds can use a managed CA bundle and fallback entropy when Windows providers are unavailable. Open **Encryption → Advanced** to select the fallback sources or refresh the bundle manually. Matterbridge HTTPS also uses the managed bundle when WinINet or the Windows roots are unavailable.
