# VirtuaNES-K 0.97.1

VirtuaNES-K extends VirtuaNES 0.97 with netplay for up to four players, Kaillera, automatic movies, and chat. Windows builds target Visual C++ 6.0 x86, modern MSVC x86, and modern MSVC x64. Each Windows ZIP includes `English.vlp` and the matching `kailleraclient.dll` beside the executable. Use a separate directory for each player when running multiple copies on one PC.

## Screenshots

**Waiting games**

![VirtuaNES-K waiting games browser with the game title, host nickname, and available player slots](docs/screenshots/waiting-games.png)

**Four-player hosting**

![VirtuaNES-K host dialog with four connected players, individual pings, and delay controls](docs/screenshots/four-player-host.png)

**Netplay chat**

![The separate VirtuaNES-K netplay chat window showing the session transcript](docs/screenshots/netplay-chat.png)

## Direct netplay

Open a ROM from any folder, then choose **File → NetPlay** or press **Ctrl+N**. Select **Host game** and set **Max players** to 2, 3, or 4, including yourself. The emulator remembers the limit. Other players select **Join by address** and enter the host's address and TCP port. The host can press **Start game** once another player joins. The connected roster at startup determines the mode. Two players use P2P, and three or four use the built-in server.

The dialog shows each player's ping. In shared-delay mode, the host chooses the delay for everyone. With three or four players connected, the host can enable separate delays so each player can choose **Your delay**. **Auto** uses the measured round-trip time. Each player uses their local Player 1 controls.

Online sessions automatically use the Four Score adapter for three or four players and standard controller ports for one or two. This applies to direct netplay and Kaillera. The two-player legacy connection uses standard ports. Your offline controller setting resumes after disconnecting.

The host supplies the battery save at startup. A guest joining by address or from the waiting list uses the currently loaded matching ROM or automatically opens a match from the configured ROM folder. Matches use the ROM hash, so renamed files work. If no local match is available, both sides can enable **Allow ROM transfer**. Received ROMs go in the `received` directory. Turn on **Start from current state** to start from the host's current checkpoint. In a running game, the host can load a save slot for all players if everyone enabled **Allow state transfer**. Guest sessions keep transferred battery data in memory to protect the guest's save file. The direct protocol supports iNES ROMs and standard controllers. The original 0.97 connection dialog is available under **Legacy 0.97**.

Press **T** to compose chat in the game window. A blinking underscore marks the cursor. **Enter** sends and **Esc** cancels. Long messages wrap at word boundaries on screen. Offline messages contain the text you enter, and online messages include the sender's nickname. **File → Netplay Chat Window** opens the separate chat window during direct netplay, offline movie recording with chat enabled, or movie playback. You can send chat from the window while recording and read the transcript during playback. **Automatic Movies and Chat** has independent checkboxes for opening the window automatically during netplay and showing live messages in the game. Online sessions block cheats, Game Genie, local controller type changes, and other emulator settings that could change the game state.

## Waiting games

ZBattle II lists the host's nickname, game, address, and **current/max** roster while the emulator is waiting. Both numbers include the host. Players connect directly to the host for gameplay. Use the merged Rust ZBattle II directory for VirtuaNES-K and ZSNES listings.

```powershell
zbattle-ii.exe --host 127.0.0.1 --port 8080 --config config.example.json
```

In the netplay dialog, enter the server address in **Directory**. A host selects **List my game** to publish the listing. A guest uses **Refresh** and selects a row to fill in the host address. The default directory port is TCP 7846. Use the same build on all peers for the current direct netplay protocol. Use **Legacy 0.97** for the original connection protocol.

The directory verifies listed games by connecting to the host's advertised TCP game port and checking a reply from the emulator. For Internet hosting behind a router, the game port must be reachable from the directory. Run `register-links.ps1 -ClientExe PATH` to open ZBattle II's `virtuanes://` browser links with your installed emulator. Hosting by direct address remains available with **List my game** cleared.

## Kaillera and movies

Choose **File → Kaillera** or press **Ctrl+K** to open the client. It uses the same ROM catalog as direct netplay. The catalog refreshes the configured ROM folder and its subfolders, stores metadata in `rom-list.cache`, and rescans new or changed ROMs. Removed files disappear on the next refresh. The scanner includes iNES and NES 2.0 cartridges that use the original iNES mapper and ROM size fields. The default folder is `roms` beside the emulator. To host a ROM from another folder, open it first. Kaillera hashes that image and makes it available for the current client session. Selecting a game in Kaillera opens the corresponding local ROM. A SHA-256 match in the compiled `cheats.bml` table supplies the game name. Otherwise, the list uses the filename followed by `[CRC32]`.

Kaillera synchronizes the first player's battery save at multiplayer startup and allows the first player to load a synchronized save state during play. A one-player game uses the local save and controller. Set `KailleraTransferState=0` in the `[Netplay]` section of `VirtuaNES.ini` to decline state transfer. All players need a compatible VirtuaNES-K build and matching ROM data.

In **Option → Automatic Movies and Chat** (**Ctrl+M**), enable recording independently for offline play, direct netplay, and Kaillera. Chat recording has its own switch. Recordings use an original VirtuaNES-compatible `.vmv` file and store chat alongside it as `.vmv.chat`. Keep both files together for chat playback. **Show recorded chat during playback and AVI conversion** displays recorded chat in the emulator and includes it in exported AVI frames using the same VirtuaNES bitmap font and wrapping. You can open the AVI converter while a ROM is running. It preselects that ROM and defaults to uncompressed video.

Automatic movies use the configured movie folder. A synchronized state load closes the current movie and starts a new segment from the loaded state. Offline recording pauses while cheats, tapes, or barcode input would prevent a deterministic replay.

## Build and test

Run from the repository root.

```powershell
.\build.ps1 -Toolchain vc6
.\build.ps1 -Toolchain x86
.\build.ps1 -Toolchain x64 -Zlib path\to\zlibstatic.lib
.\test-windows.ps1 -HostBuild vc6 -GuestBuild x64 -DirectoryExecutable ..\ZBattle-II\target\release\zbattle-ii.exe
```

For VC6, `-VC6` selects `VCVARS32.BAT` and `-DirectXInclude` selects the SDK directory with the DirectDraw 7 and DirectInput headers. Modern builds use `-VS2019` to locate `vcvarsall.bat`. For x64, `-Zlib` accepts a static x64 zlib library if the build script cannot locate one in the Visual Studio installation. Use `-EnglishPlugin` or `-KailleraClient` to build with a replacement plug-in or architecture-matched client. The x64 renderer supports the baseline display and scanline modes. The old x86 assembly scaling filters fall back to nearest-neighbor scaling on x64.

The Windows test uses a generated cartridge and saves screenshots of the running test windows. `-BrowserExe` accepts a Chromium-based browser executable for capturing the web and JSON listings. `-KailleraFixture` accepts a test DLL compiled from `tests/kaillera-fixture.cpp` with the guest build's architecture. The fixture exercises one- through four-player Kaillera sessions locally. `-KailleraBrowser` opens the installed Kaillera DLL. `-OriginalVirtuaNES` accepts a directory containing the stock VirtuaNES 0.97 executable and English language plug-in to test VMV playback against the original emulator.

VirtuaNES is by Norix. See `COPYING.txt` or `virtuanessrc097/Doc/Copying.txt` for its GPL license. The catalog extracted from `cheats.bml` includes ROM hashes and titles used for game identification.

The bundled plug-in is from the VirtuaNES 0.97 English release. The bundled Kaillera client is Open Kaillera n02 JUCE v0.18. [VirtuaNES 0.97](https://www.zophar.net/nes/virtuanes.html) · [Open Kaillera n02 JUCE v0.18](https://www.emu-france.com/news/78293-outil-open-kaillera-v0r6-2023-03-16-v0r7-p2p-2022-12-12-v0r8-juce-v0-18/)
