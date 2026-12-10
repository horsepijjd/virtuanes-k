# VirtuaNES-K v0.97.1a

- Host up to four players with TCP netplay, matching ROM lookup, optional ROM and save-state transfers, and an in-game chat window.
- Publish and browse waiting games through the merged Rust ZBattle II directory. The host's advertised game port must accept the directory's verification connection.
- Export movies with OpenDML AVI support, segmented legacy AVI, and configurable ACM audio lag correction.
- Use a Matterbridge REST gateway for offline chat or as the host of a native netplay session.
- List compatible NES 2.0 cartridges in Kaillera and direct netplay, with database titles when the ROM data matches.
- Select the correct cartridge mapper in the VC6 build so games render correctly.

Windows packages are available for modern x86, x64, and VC6 x86. Each ZIP includes the English language plug-in and the architecture-matched Kaillera client. Extract the selected ZIP to a writable folder and supply your own ROMs. See [README](README.md) for setup.

Opt-in wolfSSL builds can use a managed CA bundle and fallback entropy when Windows providers are unavailable. Open **Encryption → Advanced** to select the fallback sources or refresh the bundle manually. Matterbridge HTTPS also uses the managed bundle when WinINet or the Windows roots are unavailable.
