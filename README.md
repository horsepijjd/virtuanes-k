# VirtuaNES-K 0.97.2

VirtuaNES-K extends VirtuaNES 0.97 with netplay for up to four players, Kaillera, automatic movies, and chat. Windows builds target Visual C++ 6.0 x86, modern MSVC x86, and modern MSVC x64. Each Windows ZIP includes `English.vlp` and the matching `kailleraclient.dll` beside the executable. Use a separate directory for each player when running multiple copies on one PC.

## Screenshots

**Waiting games**

![VirtuaNES-K waiting games browser with the game title, host nickname, and available player slots](docs/screenshots/waiting-games.png)

**Four-player hosting**

![VirtuaNES-K host dialog with four connected players, individual pings, and delay controls](docs/screenshots/four-player-host.png)

**Netplay chat**

![The separate VirtuaNES-K netplay chat window showing the session transcript](docs/screenshots/netplay-chat.png)

## Direct netplay

Open a ROM from any folder, then choose **File → NetPlay** or press **Ctrl+N**. Select **Host game** and set **Max players** to 2, 3, or 4, including yourself. Choose **TCP** or **UDP** under **Protocol**. Other players can enter the host's address and port and select its protocol, or choose a waiting game to fill them in. The host can press **Start game** once another player joins. Two players use P2P, and three or four use the built-in server.

UDP uses numbered datagrams, acknowledgments, and retransmission to recover from loss, duplication, and out-of-order delivery. Reliable delivery also covers ROMs and save states. The host forwards one UDP port for a UDP game or one TCP port for a TCP game.

The dialog shows each player's ping. In shared-delay mode, the host chooses the delay for everyone. With three or four players connected, the host can enable separate delays so each player can choose **Your delay**. **Auto** uses the measured round-trip time. Each player uses their local Player 1 controls.

Online sessions automatically use the Four Score adapter for three or four players and standard controller ports for one or two. This applies to direct netplay and Kaillera. The two-player legacy connection uses standard ports. Your offline controller setting resumes after disconnecting.

The host supplies the battery save at startup. A guest joining by address or from the waiting list uses the currently loaded matching ROM or automatically opens a match from the configured ROM folder. Matches use the ROM hash, so renamed files work. If no local match is available, both sides can enable **Allow ROM transfer**. Received ROMs go in the `received` directory. Turn on **Start from current state** to start from the host's current checkpoint. In a running game, the host can load a save slot for all players if everyone enabled **Allow state transfer**. Guest sessions keep transferred battery data in memory to protect the guest's save file. The direct protocol supports iNES ROMs and standard controllers. The original 0.97 connection dialog is available under **Legacy 0.97**.

Press **T** to compose chat in the game window. A blinking underscore marks the cursor. **Enter** sends and **Esc** cancels. Long messages wrap at word boundaries on screen. Offline messages contain the text you enter, and online messages include the sender's nickname. **File → Netplay Chat Window** opens the separate chat window during direct netplay, offline movie recording with chat enabled, or movie playback. You can send chat from the window while recording and read the transcript during playback. **Automatic Movies and Chat** has independent checkboxes for opening the window automatically during netplay and showing live messages in the game. Online sessions block cheats, Game Genie, local controller type changes, and other emulator settings that could change the game state.

### Secure netplay

Open **Encryption…** to select a level in a wolfSSL build. When nobody enables **Force Encryption**, the host's selection applies to everyone. If any player or spectator enables **Force Encryption**, their selected level applies to everyone. The lobby refuses a join if that peer forces a different level from someone already in the room. Starting the game locks the level for late joins. With **Data** or **All** forced, a plaintext response or a different level fails the join. TCP defaults to TLS 1.3, and UDP uses DTLS 1.3.

| Mode | Traffic | Guest connections |
| --- | --- | --- |
| **None** | Plaintext game session after lobby negotiation | One |
| **Data** | ROM, battery saves, save states, chat, and setup messages over TLS or DTLS. Controller frames travel in plaintext. | Two, from separate local ports |
| **All** | Everything, including controller frames, over TLS or DTLS | One |

The emulator generates a temporary self-signed certificate for each hosted lobby and handles TLS or DTLS key exchange directly. Guests accept the generated certificate without a prompt. Joining through a TLS ZBattle II listing verifies the host's certificate fingerprint. Direct joins with a generated certificate trust the endpoint on first contact for that session. Use a verified ZBattle II listing or a trusted custom certificate when host identity matters.

Under **Encryption… → Advanced…**, use **Certificate…** to load your own PEM certificate or full chain and matching unencrypted PEM private key. You can select the same file twice if it contains both. If the files are unusable, the host can continue with a generated certificate. Guests can decline or continue if a custom certificate fails verification. **Use generated certificate** restores the default.

In **Advanced…**, set each cipher suite and key exchange group to **Allow**, **Prefer**, or **Disallow**. Preferred choices take priority over allowed ones. The peers must have at least one allowed cipher and group in common. These settings apply to TCP netplay with TLS 1.3 and UDP netplay with DTLS 1.3. The TLS directory connection uses TLS 1.3 with its own defaults. The emulator saves these settings and certificate paths in `VirtuaNES.ini`.

The **Encryption** window shows each peer's transport, negotiated version, cipher, and key exchange group when available. During a direct netplay game, reopen it through **File → Netplay Encryption…**.

With the default settings, VirtuaNES-K ranks the hybrid P-256 and ML-KEM-768 group first for netplay. To require hybrid key exchange, disallow the three classical groups. The Advanced Encryption dialog highlights hybrid ML-KEM groups in green and uses the same color for AES-GCM ciphers when AES-NI is available. [wolfSSL hybrid key exchange](https://www.wolfssl.com/documentation/manuals/wolfssl/appendix09.html)

In a wolfSSL build, netplay uses Windows certificate roots and random providers when available. It automatically uses its managed CA bundle if it cannot load the Windows roots, and falls back to RDRAND or wolfSSL's health-tested timing entropy if Windows randomness is unavailable. In **Advanced Encryption**, use **Use CACERT.PEM** and **Use fallback entropy** to select these sources manually. The managed store reads `CACERT.PEM` next to `VirtuaNES.ini` and uses a built-in Mozilla snapshot on first use. Choose a monthly, weekly, or manual update interval, or select **Update now** to check immediately. [Mozilla CA bundle through curl](https://curl.se/docs/caextract.html) · [Mozilla Public License 2.0](https://www.mozilla.org/MPL/2.0/)

Matterbridge HTTPS requests use the managed bundle and TLS 1.3 when **Use CACERT.PEM** is selected or when WinINet or the Windows roots are unavailable.

In **Data**, the guest opens two connections to the same host port using the selected protocol. The host pairs them during setup. Controller traffic uses the plaintext connection from a separate guest source port.

## Waiting games

ZBattle II lists the host's nickname, game, address, and **current/max** roster while the emulator is waiting. Both numbers include the host. Players connect directly to the host for gameplay. Use the merged Rust ZBattle II directory for VirtuaNES-K and ZSNES listings.

```powershell
zbattle-ii.exe --host 127.0.0.1 --port 8080 --config config.example.json
```

Open **Waiting games…** and enter the server address in **Directory**. A host selects **List my game** to publish the listing. A guest uses **Refresh** and selects a row to fill in the host address and game protocol. The default directory port is TCP 7846. **Legacy 0.97** opens the original connection dialog.

Check **TLS directory** for secure publication and browsing. Enter `directory.example.org` or `directory.example.org:PORT`. The default TLS directory port is TCP 7847. Enable `https.virtuanes_tls_port` on ZBattle II and use a certificate trusted by Windows that matches the address. **Data** and **All** require the TLS directory when listed. The directory connection uses TLS for both TCP and UDP games and supplies the host's public certificate fingerprint.

The directory verifies the advertised TCP or UDP game port by checking a reply from the host. Forward that port using the game's selected protocol for Internet hosting behind a router. Run `register-links.ps1 -ClientExe PATH` to open ZBattle II's `virtuanes://` links in the emulator. A UDP game link includes `?transport=udp` and preselects UDP. Hosting by direct address remains available with **List my game** cleared.

## Famicom Disk System netplay

For Kaillera or direct netplay, put a matching `DISKSYS.ROM` BIOS beside each executable. The BIOS stays local. Raw and headered `.fds` images with the same disk sides match. Each side must be 65,500 bytes, with up to eight sides per image.

The session starts from reset with the host's saved disk changes. Only the host controls eject and side selection. Guests use the shared disk in memory and keep their own `.dsv` files. FDS games use input delay and disable synchronized state loads, Back Buffer and late joining.

## Kaillera and movies

Choose **File → Kaillera** or press **Ctrl+K** to open the client. It uses the same ROM catalog as direct netplay. The catalog refreshes the configured ROM folder and its subfolders, stores metadata in `rom-list.cache`, and rescans new or changed ROMs. Removed files disappear on the next refresh. The scanner includes iNES and NES 2.0 cartridges that use the original iNES mapper and ROM size fields. The default folder is `roms` beside the emulator. To host a ROM from another folder, open it first. Kaillera hashes that image and makes it available for the current client session. Selecting a game in Kaillera opens the corresponding local ROM. The catalog matches the SHA-256 of the cartridge including its NES header against the No-Intro headered NES DAT. Otherwise, the list uses the filename followed by `[CRC32]`.

Use VirtuaNES-K 0.97.2 on every peer. Multiplayer uses five bytes per player throughout a session. After 60 zero values to clear the client startup cache, the host sends the packed length followed by five bytes per exchange. Transfers run without waiting for emulated frames. Earlier Kaillera sessions are incompatible.

Kaillera synchronizes the first player's battery save at multiplayer startup and allows the first player to load a synchronized save state during play. A one-player game uses the local save and controller. Set `KailleraTransferState=0` in the `[Netplay]` section of `VirtuaNES.ini` to decline state transfer. All players need a compatible VirtuaNES-K build and matching ROM data.

In **Option → Automatic Movies and Chat** (**Ctrl+M**), enable recording independently for offline play, direct netplay, and Kaillera. Chat recording has its own switch. Recordings use an original VirtuaNES-compatible `.vmv` file and store chat alongside it as `.vmv.chat`. Keep both files together for chat playback. **Show recorded chat during playback and AVI conversion** displays recorded chat in the emulator and includes it in exported AVI frames using the same VirtuaNES bitmap font and wrapping. You can open the AVI converter while a ROM is running. It preselects that ROM and defaults to uncompressed video.

Automatic movies use the configured movie folder. A synchronized state load closes the current movie and starts a new segment from the loaded state. Offline recording pauses while cheats, tapes, or barcode input would prevent a deterministic replay.

## Build and test

Run from the repository root.

```powershell
.\build.ps1 -Toolchain vc6
.\build.ps1 -Toolchain x86
.\build.ps1 -Toolchain x64
.\test-windows.ps1 -HostBuild vc6 -GuestBuild x64 -DirectoryExecutable ..\ZBattle-II\target\release\zbattle-ii.exe
```

For VC6, `-VC6` selects `VCVARS32.BAT` and `-DirectXInclude` selects the SDK directory with the DirectDraw 7 and DirectInput headers. Modern builds use `-VS2019` to locate `vcvarsall.bat`. `-Zlib` replaces the zlib the script builds with a static library for the same architecture, which must come from zlib 1.4 because the headers come from the submodule. Use `-EnglishPlugin` or `-KailleraClient` to build with a replacement plug-in or architecture-matched client. The x64 renderer supports the baseline display and scanline modes. The old x86 assembly scaling filters fall back to nearest-neighbor scaling on x64.

To build with TLS locally, initialize the pinned wolfSSL and curl submodules and use CMake and Python 3 with a modern MSVC toolchain. Install LLVM Clang for x86 builds or point the build script to it with `-Clang`. wolfSSL uses AES-NI when supported and falls back to software. Add `-CryptoTest` to check AES-GCM with automatic CPU detection and with CPU features masked off.

```powershell
git submodule update --init third_party/wolfssl third_party/zlib third_party/curl
.\build.ps1 -Toolchain x86 -WolfSSL
.\build.ps1 -Toolchain x64 -WolfSSL
```

The **Update wolfSSL** GitHub Actions workflow checks the latest stable release daily, builds it for x86 and x64, and advances the submodule pin after both builds pass. wolfSSL 5.9.4 uses GPLv3-or-later. VirtuaNES's original source notice specifies GPLv2, so the linked build is opt-in for local use pending a compatible redistribution license. [wolfSSL licensing](https://github.com/wolfSSL/wolfssl/blob/v5.9.4-stable/LICENSING) · [GNU license compatibility](https://www.gnu.org/licenses/gpl-faq.html#v2v3Compatibility)

The Windows test uses a generated cartridge and saves screenshots of the running test windows. `-BrowserExe` accepts a Chromium-based browser executable for capturing the web and JSON listings. `-KailleraFixture` accepts a test DLL compiled from `tests/kaillera-fixture.cpp` with the guest build's architecture. Use `-KailleraOnly -KailleraFixture <dll>` for one through four players, delayed replies, the ROM cache and FDS disk changes. Use `-DiskOnly` for two local FDS peers with distinct saves over TCP, or add `-UdpNetplay` for UDP. The disk tests generate a small BIOS loop and blank disk sides in the test folder. `-KailleraBrowser` opens the installed Kaillera DLL. `-OriginalVirtuaNES` accepts a directory containing the stock VirtuaNES 0.97 executable and English language plug-in to test VMV playback against the original emulator.

VirtuaNES is by Norix. See `COPYING.txt` or `virtuanessrc097/Doc/Copying.txt` for its GPL license. The build compiles the bundled [No-Intro](https://datomatic.no-intro.org/) NES (Headered) and Family Computer Disk System DATs from `dat/nes.dat` and `dat/fds.dat`. The launcher matches FDS titles by SHA-1 of the disk sides without the optional 16-byte header.

The bundled plug-in is from the VirtuaNES 0.97 English release. The bundled Kaillera client is Open Kaillera n02 JUCE v0.18. [VirtuaNES 0.97](https://www.zophar.net/nes/virtuanes.html) · [Open Kaillera n02 JUCE v0.18](https://www.emu-france.com/news/78293-outil-open-kaillera-v0r6-2023-03-16-v0r7-p2p-2022-12-12-v0r8-juce-v0-18/)
