#include "KDialogs.h"
#ifdef VNK_W32S
static const UINT KW32sTimer = 20;   // also runs the netplay coroutines (KNet.Poll)
#else
static const UINT KW32sTimer = 100;
#endif

#include <stdio.h>
#include <stdlib.h>
#include <commdlg.h>
#include "VirtuaNESres.h"
#include "App.h"
#include "Config.h"
#include "KEntropy.h"
#include "Nes.h"

namespace {
struct Dialog {
    NES* nes;
    const char* joinAddress;
    bool waiting;
    bool host;
    bool trustPromptShown;
    int linkTransport;
    HWND security, directory, advanced;
    std::vector<std::string> addresses;
    std::vector<std::string> fingerprints;
    std::vector<BYTE> transports;
};

HWND NetItem(HWND window, int id) {
    HWND item = GetDlgItem(window, id);
    if (item) return item;
    Dialog* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtr(window, GWLP_USERDATA));
    if (!dialog) return NULL;
    item = dialog->security ? GetDlgItem(dialog->security, id) : NULL;
    if (item) return item;
    item = dialog->directory ? GetDlgItem(dialog->directory, id) : NULL;
    return item ? item : dialog->advanced ? GetDlgItem(dialog->advanced, id) : NULL;
}

LRESULT ItemMessage(HWND window, int id, UINT message, WPARAM wParam, LPARAM lParam) {
    return SendMessage(NetItem(window, id), message, wParam, lParam);
}

void SetItemText(HWND window, int id, const char* text) { SetWindowText(NetItem(window, id), text); }
void GetItemText(HWND window, int id, char* text, int size) { GetWindowText(NetItem(window, id), text, size); }

bool Checked(HWND window, int id) { return ItemMessage(window, id, BM_GETCHECK, 0, 0) == BST_CHECKED; }
void Check(HWND window, int id, BOOL enabled) { ItemMessage(window, id, BM_SETCHECK, enabled ? BST_CHECKED : BST_UNCHECKED, 0); }
void Enable(HWND window, int id, bool enabled) { EnableWindow(NetItem(window, id), enabled); }

void ShowDelay(HWND window, int delay) {
    ItemMessage(window, IDC_K_DELAY1, CB_SETCURSEL, (delay >= 0 && delay <= KMaxDelay) ? delay + 1 : 0, 0);
}

int ChosenDelay(HWND window) {
    int selection = static_cast<int>(ItemMessage(window, IDC_K_DELAY1, CB_GETCURSEL, 0, 0));
    return selection > 0 ? selection - 1 : -1;
}

int MaxPlayers(HWND window) {
    const int choice = static_cast<int>(ItemMessage(window, IDC_K_MAX_PLAYERS, CB_GETCURSEL, 0, 0));
    return choice >= 0 ? choice + 2 : KMaxPlayers;
}

std::string Text(HWND window, int id) {
    char text[256];
    GetItemText(window, id, text, sizeof(text));
    return text;
}

KEncryption Encryption(HWND window) {
    const LRESULT mode = ItemMessage(window, IDC_K_ENCRYPTION, CB_GETCURSEL, 0, 0);
    return mode == KEncryptData || mode == KEncryptAll ? static_cast<KEncryption>(mode) : KEncryptNone;
}

enum { KAlgorithmAllow, KAlgorithmPrefer, KAlgorithmDisallow };

void InitAlgorithmOptions(HWND window, int first, int count, const KAlgorithmPolicy& policy) {
    const char* labels[] = { "Allow", "Prefer", "Disallow" };
    for (int index = 0; index < count; ++index) {
        for (int choice = KAlgorithmAllow; choice <= KAlgorithmDisallow; ++choice)
            ItemMessage(window, first + index, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(labels[choice]));
        const DWORD bit = 1UL << index;
        const int value = (policy.disallowed & bit) ? KAlgorithmDisallow :
                          (policy.preferred & bit) ? KAlgorithmPrefer : KAlgorithmAllow;
        ItemMessage(window, first + index, CB_SETCURSEL, value, 0);
    }
}

KAlgorithmPolicy ReadAlgorithmOptions(HWND window, int first, int count) {
    KAlgorithmPolicy policy;
    for (int index = 0; index < count; ++index) {
        const LRESULT choice = ItemMessage(window, first + index, CB_GETCURSEL, 0, 0);
        if (choice == KAlgorithmPrefer) policy.preferred |= 1UL << index;
        if (choice == KAlgorithmDisallow) policy.disallowed |= 1UL << index;
    }
    return policy;
}

void ShowAlgorithmStatus(HWND window) {
    const char* status = "";
    if (!KAlgorithmPolicy(0, Config.netplay.dwKDisallowedCiphers).HasAllowed(KCipherCount))
        status = "Allow at least one cipher suite.";
    else if (!KAlgorithmPolicy(0, Config.netplay.dwKDisallowedGroups).HasAllowed(KGroupCount))
        status = "Allow at least one key exchange group.";
    SetItemText(window, IDC_K_ALGORITHM_STATUS, status);
}

void ShowConnectionInfo(HWND window) {
    const std::string info = KNet.ConnectionInfo();
    HWND item = NetItem(window, IDC_K_CONNECTION_INFO);
    const char* text = info.empty() ? "No peers connected." : info.c_str();
    char existing[2048] = {0};
    GetWindowText(item, existing, sizeof(existing));
    if (strcmp(existing, text)) SetWindowText(item, text);
}

void Controls(HWND window, const Dialog& dialog) {
    bool host = Checked(window, IDC_K_HOST);
    bool idle = !dialog.waiting;
    int players = idle ? 0 : KNet.WaitingPlayers();
    bool starting = !idle && KNet.Starting();
    Enable(window, IDC_K_HOST, idle);
    Enable(window, IDC_K_JOIN, idle);
    Enable(window, IDC_K_PORT, idle && host);
    Enable(window, IDC_K_PROTOCOL, idle);
    Enable(window, IDC_K_MAX_PLAYERS, idle && host);
    Enable(window, IDC_K_ADDRESS, idle && !host);
    Enable(window, IDC_K_NICK, idle);
    Enable(window, IDC_K_ROM, idle);
    Enable(window, IDC_K_STATE, idle);
    Enable(window, IDC_K_LOADSTATE, idle && host && dialog.nes && Checked(window, IDC_K_STATE));
    Enable(window, IDC_K_SPECTATORS, idle && host);
    Enable(window, IDC_K_SPECTATE, idle && !host);
    Enable(window, IDC_K_LATE_JOIN, idle && host);
    Enable(window, IDC_K_BACK_BUFFER, idle && host);
    Enable(window, IDC_K_LIST, idle && host);
    Enable(window, IDC_K_LEGACY, idle && dialog.nes != NULL &&
        (!Checked(window, IDC_K_FORCE_ENCRYPTION) || !KUsesTls(Encryption(window))));
    Enable(window, IDC_K_DIRECTORY, idle);
    Enable(window, IDC_K_BROWSE, idle);
    Enable(window, IDC_K_GAMES, idle);
    Enable(window, IDC_K_JOIN_LISTED, idle && ItemMessage(window, IDC_K_GAMES, LB_GETCURSEL, 0, 0) != LB_ERR);
#ifdef VNK_WOLFSSL
    Enable(window, IDC_K_FORCE_ENCRYPTION, idle);
    Enable(window, IDC_K_ENCRYPTION, idle && (host || Checked(window, IDC_K_FORCE_ENCRYPTION)));
    Enable(window, IDC_K_CERTIFICATE, idle && host);
    Enable(window, IDC_K_DIRECTORY_TLS, idle);
    const bool editAlgorithms = idle;
#else
    Enable(window, IDC_K_FORCE_ENCRYPTION, false);
    Enable(window, IDC_K_ENCRYPTION, false);
    Enable(window, IDC_K_CERTIFICATE, false);
    Enable(window, IDC_K_DIRECTORY_TLS, false);
    const bool editAlgorithms = false;
#endif
    for (int cipher = 0; cipher < KCipherCount; ++cipher) Enable(window, IDC_K_CIPHER_AES128 + cipher, editAlgorithms);
    for (int group = 0; group < KGroupCount; ++group) Enable(window, IDC_K_GROUP_P256_MLKEM + group, editAlgorithms);
    Enable(window, IDC_K_MANAGED_ROOTS, editAlgorithms);
    Enable(window, IDC_K_ROOT_INTERVAL, editAlgorithms);
    Enable(window, IDC_K_ROOT_UPDATE, editAlgorithms);
    Enable(window, IDC_K_FALLBACK_ENTROPY, editAlgorithms);
    bool canSeparate = MaxPlayers(window) > 2 && (idle || players > 2);
    bool separate = host ? canSeparate && !Config.netplay.bKSameDelay : KNet.SeparateDelay();
    bool guestMayChoose = idle || (KNet.WaitingSlot() > 0 && separate && !KNet.Starting());
    if (host || (!idle && KNet.WaitingSlot() > 0)) Check(window, IDC_K_SAME_DELAY, !separate);
    Enable(window, IDC_K_SAME_DELAY, host && canSeparate && !starting);
    Enable(window, IDC_K_DELAY1, host ? !starting : guestMayChoose);
    SetItemText(window, IDC_K_DELAY_LABEL, host && !separate ? "Shared delay" : "Your delay");
    Enable(window, IDOK, idle || (dialog.host && !starting && KNet.CanStart()));
}

bool ChooseHostRom(HWND window, KSetup& setup) {
    OPENFILENAME picker;
    char path[MAX_PATH] = { 0 };
    ZeroMemory(&picker, sizeof(picker));
    picker.lStructSize = sizeof(picker);
    picker.hwndOwner = window;
    picker.lpstrTitle = "Choose a ROM to host";
    picker.lpstrFilter = "NES ROMs and archives\0*.nes;*.fds;*.zip;*.lzh;*.rar;*.cab\0All files\0*.*\0";
    picker.lpstrFile = path;
    picker.nMaxFile = sizeof(path);
    picker.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileName(&picker)) return false;
    if (!KReadRomImage(path, setup)) {
        SetItemText(window, IDC_K_STATUS, "Select a supported NES or FDS ROM.");
        return false;
    }
    setup.localRom = path;
    return true;
}

bool ChoosePem(HWND window, const char* title, char (&path)[MAX_PATH]) {
    OPENFILENAME picker;
    ZeroMemory(&picker, sizeof(picker));
    picker.lStructSize = sizeof(picker);
    picker.hwndOwner = window;
    picker.lpstrTitle = title;
    picker.lpstrFilter = "PEM files\0*.pem;*.crt;*.key\0All files\0*.*\0";
    picker.lpstrFile = path;
    picker.nMaxFile = MAX_PATH;
    picker.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileName(&picker) != FALSE;
}

void ChooseCertificate(HWND window) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenu(menu, MF_STRING, 1, "Choose certificate and key...");
    AppendMenu(menu, MF_STRING | (Config.netplay.szKCertificate[0] ? 0 : MF_CHECKED), 2, "Use generated certificate");
    RECT button;
    GetWindowRect(NetItem(window, IDC_K_CERTIFICATE), &button);
    HWND pickerOwner = GetParent(NetItem(window, IDC_K_CERTIFICATE));
    const int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, button.left, button.bottom, 0, pickerOwner, NULL);
    DestroyMenu(menu);
    if (choice == 1) {
        char certificate[MAX_PATH] = {0}, key[MAX_PATH] = {0};
        lstrcpyn(certificate, Config.netplay.szKCertificate, MAX_PATH);
        if (!ChoosePem(pickerOwner, "Choose the certificate or full chain in PEM format", certificate)) return;
        lstrcpyn(key, Config.netplay.szKPrivateKey[0] ? Config.netplay.szKPrivateKey : certificate, MAX_PATH);
        if (!ChoosePem(pickerOwner, "Choose the private key, or the same PEM file if it contains both", key)) return;
        lstrcpy(Config.netplay.szKCertificate, certificate);
        lstrcpy(Config.netplay.szKPrivateKey, key);
    } else if (choice == 2) {
        Config.netplay.szKCertificate[0] = Config.netplay.szKPrivateKey[0] = 0;
    } else return;
    SetItemText(window, IDC_K_FINGERPRINT, "");
    SetItemText(window, IDC_K_STATUS, Config.netplay.szKCertificate[0] ?
        "Custom certificate selected." : "The emulator will generate a certificate for this session.");
}

void Start(HWND window, Dialog& dialog) {
    KSetup setup;
    setup.host = Checked(window, IDC_K_HOST);
    setup.maxPlayers = MaxPlayers(window);
    setup.separateDelay = setup.host && !Config.netplay.bKSameDelay;
    setup.inputDelay = ChosenDelay(window);
    setup.romTransfer = Checked(window, IDC_K_ROM);
    setup.stateTransfer = Checked(window, IDC_K_STATE);
    setup.allowSpectators = setup.host && Checked(window, IDC_K_SPECTATORS);
    setup.allowLateJoin = setup.host && Checked(window, IDC_K_LATE_JOIN);
    setup.backBuffer = setup.host && Checked(window, IDC_K_BACK_BUFFER);
    setup.spectate = !setup.host && Checked(window, IDC_K_SPECTATE);
    Config.netplay.bKRom = setup.romTransfer;
    Config.netplay.bKState = setup.stateTransfer;
    if (setup.host) {
        Config.netplay.bKBackBuffer = setup.backBuffer;
        Config.netplay.nKHostDelay = setup.inputDelay;
        Config.netplay.nKMaxPlayers = setup.maxPlayers;
    } else Config.netplay.nKGuestDelay = setup.inputDelay;
    GetItemText(window, IDC_K_DIRECTORY, Config.netplay.szKDirectory, sizeof(Config.netplay.szKDirectory));
    setup.directoryTls = Checked(window, IDC_K_DIRECTORY_TLS);
    setup.udp = ItemMessage(window, IDC_K_PROTOCOL, CB_GETCURSEL, 0, 0) == 1;
    Config.netplay.bKDirectoryTls = setup.directoryTls;
    Config.netplay.bKUdp = setup.udp;

    setup.address = Text(window, IDC_K_ADDRESS);
    setup.encryption = Encryption(window);
    setup.forceEncryption = Checked(window, IDC_K_FORCE_ENCRYPTION);
    const LRESULT row = ItemMessage(window, IDC_K_GAMES, LB_GETCURSEL, 0, 0);
    if (!setup.host && row >= 0 && static_cast<size_t>(row) < dialog.addresses.size() && dialog.addresses[row] == setup.address &&
        (dialog.transports[row] != 0) == setup.udp) {
        setup.expectedFingerprint = dialog.fingerprints[row];
        setup.listedLegacy = setup.expectedFingerprint.empty();
    }
#ifdef VNK_WOLFSSL
    Config.netplay.bKForceEncryption = setup.forceEncryption;
    Config.netplay.nKEncryption = setup.encryption;
    setup.ciphers = KAlgorithmPolicy(Config.netplay.dwKPreferredCiphers, Config.netplay.dwKDisallowedCiphers);
    setup.groups = KAlgorithmPolicy(Config.netplay.dwKPreferredGroups, Config.netplay.dwKDisallowedGroups);
#endif
    setup.nick = Text(window, IDC_K_NICK);
    if (setup.nick.empty()) setup.nick = "Player";
    if (setup.host) {
        setup.certificateFile = Config.netplay.szKCertificate;
        setup.privateKeyFile = Config.netplay.szKPrivateKey;
        BOOL parsed;
        UINT port = GetDlgItemInt(window, IDC_K_PORT, &parsed, FALSE);
        if (!parsed || port < 1024 || port > 65535) {
            SetItemText(window, IDC_K_STATUS, "Enter a port between 1024 and 65535.");
            return;
        }
        setup.port = static_cast<unsigned short>(port);
        if (Checked(window, IDC_K_LIST)) {
            setup.directory = Config.netplay.szKDirectory;
            if (setup.directory.empty()) {
                SetItemText(window, IDC_K_STATUS, "Enter the waiting-game directory address.");
                return;
            }
        }
    } else if (setup.address.empty()) {
        SetItemText(window, IDC_K_STATUS, "Enter a host address, or select a waiting game.");
        return;
    }
    if (setup.host && !dialog.nes) {
        if (!ChooseHostRom(window, setup)) return;
    } else if (setup.host) {
        if (!KReadRom(dialog.nes, setup)) {
            SetItemText(window, IDC_K_STATUS, "Open a supported NES or FDS ROM before hosting.");
            return;
        }
        KCaptureSave(dialog.nes, setup.save, setup.rom);
        if (setup.stateTransfer && Checked(window, IDC_K_LOADSTATE) && !KCaptureState(dialog.nes, setup.state)) {
            SetItemText(window, IDC_K_STATUS, "Could not capture the current state.");
            return;
        }
    } else KReadRom(dialog.nes, setup);

    lstrcpyn(Config.netplay.szNick, setup.nick.c_str(), sizeof(Config.netplay.szNick));
    W32S_TRACE(("netplay start: host %d address '%s' port %u", setup.host ? 1 : 0, setup.address.c_str(), (unsigned)setup.port));
#if defined(VNK_W32S) && defined(VNK_WOLFSSL)
    // Without a system random number source the key entropy takes up to a minute to collect, and the
    // single-threaded program cannot redraw meanwhile: say so first. Instant where Windows has one.
    if (!setup.host || setup.encryption != KEncryptNone || setup.forceEncryption || setup.directoryTls) {
        SetItemText(window, IDC_K_STATUS, "Collecting random numbers for encryption (up to a minute on this computer)...");
        UpdateWindow(NetItem(window, IDC_K_STATUS));
        HCURSOR cursor = SetCursor(LoadCursor(NULL, IDC_WAIT));
        BOOL collected = WinNetEntropyPrepare();
        SetCursor(cursor);
        if (!collected) {
            SetItemText(window, IDC_K_STATUS, "Could not collect random numbers for encryption.");
            return;
        }
    }
#endif
    bool started = KNet.Begin(setup);
    if (!started && KNet.CustomCertificateFailed() && MessageBox(window,
        "The custom certificate or its matching PEM key could not be loaded. Continue with an emulator-generated certificate?",
        "VirtuaNES-K Netplay", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES) {
        setup.certificateFile.erase();
        setup.privateKeyFile.erase();
        started = KNet.Begin(setup);
    }
    if (!started) {
        SetItemText(window, IDC_K_STATUS, KNet.Error());
        return;
    }
    dialog.host = setup.host;
    dialog.waiting = true;
    ShowWindow(dialog.directory, SW_HIDE);
    dialog.trustPromptShown = false;
    SetItemText(window, IDC_K_FINGERPRINT, setup.host ? KNet.HostFingerprint() : setup.expectedFingerprint.c_str());
    Controls(window, dialog);
    SetTimer(window, 1, KW32sTimer, NULL);
}

void StartWaitingGame(HWND window, Dialog& dialog) {
    if (!dialog.host || KNet.Starting() || !KNet.CanStart()) return;
    const KSetup& setup = KNet.Result();
    KNet.SetInputDelay(ChosenDelay(window));
    if (setup.localRom.empty()) KNet.StartHost();
    else {
        KSetup prepared;
        bool ready = false;
        try {
            NES rom(setup.localRom.c_str(), TRUE);
            ready = KReadRom(&rom, prepared) && !rom.HasEnabledCheats() &&
                    !memcmp(setup.identity, prepared.identity, sizeof(setup.identity));
            if (ready) KCaptureSave(&rom, prepared.save, prepared.rom);
        } catch (...) {}
        if (!ready) {
            MessageBox(window, "Could not start the selected ROM. Check that the file has not changed and cheats are off.",
                       "VirtuaNES-K", MB_OK);
            return;
        }
        KNet.StartHost(&prepared);
    }
    Controls(window, dialog);
}

KDialogResult CALLBACK NetSubwindow(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtr(window, GWLP_USERDATA, lParam);
        if (GetDlgItem(window, IDC_K_HW_CIPHER_NOTE)) {
            SetDlgItemText(window, IDC_K_HW_CIPHER_NOTE, KNetAesAccelerated() ?
                "Green highlights hybrid ML-KEM and AES-NI" : "Green highlights hybrid ML-KEM");
        }
        return TRUE;
    }
    if (message == WM_CTLCOLORSTATIC) {
        const int id = GetDlgCtrlID(reinterpret_cast<HWND>(lParam));
        const bool hybrid = id == IDC_K_P256_MLKEM_NAME || id == IDC_K_X25519_MLKEM_NAME || id == IDC_K_P384_MLKEM_NAME;
        const bool accelerated = (id == IDC_K_AES128_NAME || id == IDC_K_AES256_NAME) && KNetAesAccelerated();
        if (hybrid || accelerated) {
            HDC dc = reinterpret_cast<HDC>(wParam);
            const COLORREF background = GetSysColor(COLOR_3DFACE);
            const bool dark = GetRValue(background) + GetGValue(background) + GetBValue(background) < 384;
            SetTextColor(dc, dark ? RGB(128, 234, 163) : RGB(0, 105, 52));
            SetBkColor(dc, background);
            return reinterpret_cast<KDialogResult>(GetSysColorBrush(COLOR_3DFACE));
        }
    }
    HWND owner = reinterpret_cast<HWND>(GetWindowLongPtr(window, GWLP_USERDATA));
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wParam) == IDCANCEL)) {
        ShowWindow(window, SW_HIDE);
        return TRUE;
    }
    if (message == WM_COMMAND && owner) return static_cast<KDialogResult>(SendMessage(owner, message, wParam, lParam));
    return FALSE;
}

KDialogResult CALLBACK NetProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Dialog* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtr(window, GWLP_USERDATA));
    if (message == WM_INITDIALOG) {
        dialog = reinterpret_cast<Dialog*>(lParam);
        SetWindowLongPtr(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(dialog));
        dialog->security = CreateDialogParam(CApp::GetInstance(), MAKEINTRESOURCE(IDD_K_NET_SECURITY), window,
                                             NetSubwindow, reinterpret_cast<LPARAM>(window));
        dialog->directory = CreateDialogParam(CApp::GetInstance(), MAKEINTRESOURCE(IDD_K_NET_DIRECTORY), window,
                                              NetSubwindow, reinterpret_cast<LPARAM>(window));
        dialog->advanced = CreateDialogParam(CApp::GetInstance(), MAKEINTRESOURCE(IDD_K_NET_ADVANCED), window,
                                             NetSubwindow, reinterpret_cast<LPARAM>(window));
        if (!dialog->security || !dialog->directory || !dialog->advanced) { EndDialog(window, IDCANCEL); return TRUE; }
        CheckRadioButton(window, IDC_K_HOST, IDC_K_JOIN, dialog->nes && !dialog->joinAddress ? IDC_K_HOST : IDC_K_JOIN);
        ItemMessage(window, IDC_K_NICK, EM_SETLIMITTEXT, 32, 0);
        ItemMessage(window, IDC_K_DIRECTORY, EM_SETLIMITTEXT, 127, 0);
        const char* encryptionOptions[] = { "None", "Data", "All" };
        for (int mode = KEncryptNone; mode <= KEncryptAll; ++mode)
            ItemMessage(window, IDC_K_ENCRYPTION, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(encryptionOptions[mode]));
        int selectedMode = KEncryptNone;
#ifdef VNK_WOLFSSL
        Check(window, IDC_K_FORCE_ENCRYPTION, Config.netplay.bKForceEncryption);
        if (Config.netplay.nKEncryption >= KEncryptNone && Config.netplay.nKEncryption <= KEncryptAll)
            selectedMode = Config.netplay.nKEncryption;
#endif
        ItemMessage(window, IDC_K_ENCRYPTION, CB_SETCURSEL, selectedMode, 0);
        ItemMessage(window, IDC_K_PROTOCOL, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("TCP"));
        ItemMessage(window, IDC_K_PROTOCOL, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("UDP"));
        ItemMessage(window, IDC_K_PROTOCOL, CB_SETCURSEL, dialog->linkTransport >= 0 ? dialog->linkTransport : Config.netplay.bKUdp, 0);
        InitAlgorithmOptions(window, IDC_K_CIPHER_AES128, KCipherCount,
            KAlgorithmPolicy(Config.netplay.dwKPreferredCiphers, Config.netplay.dwKDisallowedCiphers));
        InitAlgorithmOptions(window, IDC_K_GROUP_P256_MLKEM, KGroupCount,
            KAlgorithmPolicy(Config.netplay.dwKPreferredGroups, Config.netplay.dwKDisallowedGroups));
        ShowAlgorithmStatus(window);
        Check(window, IDC_K_MANAGED_ROOTS, Config.netplay.bKManagedRoots);
        Check(window, IDC_K_FALLBACK_ENTROPY, Config.netplay.bKFallbackEntropy);
        const char* rootIntervals[] = { "Monthly", "Weekly", "Manual" };
        for (int interval = 0; interval < 3; ++interval)
            ItemMessage(window, IDC_K_ROOT_INTERVAL, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(rootIntervals[interval]));
        ItemMessage(window, IDC_K_ROOT_INTERVAL, CB_SETCURSEL, Config.netplay.nKRootUpdate, 0);
        ShowConnectionInfo(window);
        SetItemText(window, IDC_K_PORT, Config.netplay.szRecentPort[0]);
        SetItemText(window, IDC_K_ADDRESS, dialog->joinAddress ? dialog->joinAddress : Config.netplay.szRecentHost[0]);
        SetItemText(window, IDC_K_NICK, Config.netplay.szNick);
        const bool prefixed = !_strnicmp(Config.netplay.szKDirectory, "tls://", 6);
        SetItemText(window, IDC_K_DIRECTORY, Config.netplay.szKDirectory + (prefixed ? 6 : 0));
#ifdef VNK_WOLFSSL
        Check(window, IDC_K_DIRECTORY_TLS, prefixed || Config.netplay.bKDirectoryTls);
#endif
        Check(window, IDC_K_ROM, Config.netplay.bKRom);
        Check(window, IDC_K_STATE, Config.netplay.bKState);
        Check(window, IDC_K_SAME_DELAY, Config.netplay.bKSameDelay);
        Check(window, IDC_K_BACK_BUFFER, Config.netplay.bKBackBuffer);
        for (int player = 2; player <= KMaxPlayers; ++player) {
            char text[2] = { static_cast<char>('0' + player), 0 };
            ItemMessage(window, IDC_K_MAX_PLAYERS, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
        }
        const int maxPlayers = Config.netplay.nKMaxPlayers;
        ItemMessage(window, IDC_K_MAX_PLAYERS, CB_SETCURSEL,
            maxPlayers >= 2 && maxPlayers <= KMaxPlayers ? maxPlayers - 2 : KMaxPlayers - 2, 0);
        ItemMessage(window, IDC_K_DELAY1, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Auto"));
        for (int n = 0; n <= KMaxDelay; ++n) {
            char text[24];
            sprintf(text, "%d %s", n, n == 1 ? "frame" : "frames");
            ItemMessage(window, IDC_K_DELAY1, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
        }
        ShowDelay(window, Checked(window, IDC_K_HOST) ? Config.netplay.nKHostDelay : Config.netplay.nKGuestDelay);
        Controls(window, *dialog);
        return TRUE;
    }
    if (!dialog) return FALSE;
    if (message == WM_TIMER && wParam == 1) {
        if (IsWindowVisible(dialog->security)) ShowConnectionInfo(window);
        const char* fingerprint = KNet.PendingFingerprint();
        if (fingerprint && !dialog->trustPromptShown) {
            dialog->trustPromptShown = true;
            SetItemText(window, IDC_K_FINGERPRINT, fingerprint);
            const std::string prompt = std::string("The host's custom certificate could not be verified. Continue for this session?\n\n") +
                "Certificate fingerprint\n" + fingerprint;
            KNet.ConfirmFingerprint(MessageBox(window, prompt.c_str(), "VirtuaNES-K Netplay",
                                                MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES);
            return TRUE;
        }
        int status = KNet.Poll();
        if (status) {
            KillTimer(window, 1);
            if (status > 0) EndDialog(window, IDOK);
            else {
                SetItemText(window, IDC_K_STATUS, KNet.Error());
                KNet.Close();
                dialog->waiting = false;
                SetItemText(window, IDOK, "Connect");
                Controls(window, *dialog);
            }
            return TRUE;
        }
        char text[80];
        int slot = KNet.WaitingSlot();
        if (dialog->host) {
            int ready = KNet.WaitingPlayers();
            if (KNet.Starting()) strcpy(text, "Starting game and transferring data...");
            else if (KNet.WaitingSpectators())
                sprintf(text, "%d players and %d spectators connected.", ready, KNet.WaitingSpectators());
            else if (ready < 2) strcpy(text, "Waiting for a player to join...");
            else sprintf(text, "%d players connected.", ready);
            SetItemText(window, IDC_K_STATUS, text);
            SetItemText(window, IDOK, "Start game");
        } else if (KNet.Starting()) SetItemText(window, IDC_K_STATUS, "Starting game and transferring data...");
        else if (slot < 0) SetItemText(window, IDC_K_STATUS, "Connecting to the host...");
        else {
            const KEncryption mode = KNet.EncryptionReady() ? KNet.Result().encryption : KEncryptNone;
            const bool udp = KNet.Result().udp;
            const char* transport = !KNet.EncryptionReady() ? (udp ? "DTLS lobby" : "TLS lobby") :
                mode == KEncryptAll ? (udp ? "All DTLS" : "All TLS") :
                mode == KEncryptData ? (udp ? "Data DTLS" : "Data TLS") : "Plaintext";
            if (slot == KMaxPlayers) sprintf(text, "Spectating when the host starts. %s.", transport);
            else sprintf(text, "Joined as P%d (%s). %s", slot + 1, transport,
                         KNet.SeparateDelay() ? "Choose a delay or leave it on Auto." : "The host sets the shared delay.");
            SetItemText(window, IDC_K_STATUS, text);
        }
        for (int p = 0; p < 4; ++p) {
            int ping = KNet.Ping(p);
            if (ping < 0) strcpy(text, "--");
            else sprintf(text, "%d ms", ping);
            SetItemText(window, IDC_K_PING1 + p, text);
        }
        Controls(window, *dialog);
        return TRUE;
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wParam) == IDCANCEL)) {
        KillTimer(window, 1);
        KNet.Close();
        EndDialog(window, IDCANCEL);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(wParam) == IDC_K_OPEN_SECURITY || LOWORD(wParam) == IDC_K_OPEN_DIRECTORY ||
        LOWORD(wParam) == IDC_K_OPEN_ADVANCED) {
        HWND child = LOWORD(wParam) == IDC_K_OPEN_SECURITY ? dialog->security :
                     LOWORD(wParam) == IDC_K_OPEN_ADVANCED ? dialog->advanced : dialog->directory;
        if (child == dialog->security) ShowConnectionInfo(window);
        ShowWindow(child, SW_SHOW);
        SetForegroundWindow(child);
        return TRUE;
    }
    if (LOWORD(wParam) == IDC_K_SAME_DELAY) {
        Config.netplay.bKSameDelay = Checked(window, IDC_K_SAME_DELAY);
        if (dialog->waiting && dialog->host) KNet.SetSeparateDelay(!Config.netplay.bKSameDelay);
        Controls(window, *dialog);
        return TRUE;
    }
    if (LOWORD(wParam) == IDC_K_DELAY1 && HIWORD(wParam) == CBN_SELCHANGE) {
        int delay = ChosenDelay(window);
        if (Checked(window, IDC_K_JOIN)) Config.netplay.nKGuestDelay = delay;
        else Config.netplay.nKHostDelay = delay;
        if (dialog->waiting) KNet.SetInputDelay(delay);
        return TRUE;
    }
    if (dialog->waiting) {
        if (LOWORD(wParam) == IDOK) StartWaitingGame(window, *dialog);
        return TRUE;
    }
    const int command = LOWORD(wParam);
    if (HIWORD(wParam) == CBN_SELCHANGE) {
        if (command == IDC_K_ROOT_INTERVAL) {
            const LRESULT choice = ItemMessage(window, IDC_K_ROOT_INTERVAL, CB_GETCURSEL, 0, 0);
            if (choice >= 0 && choice <= 2) Config.netplay.nKRootUpdate = static_cast<int>(choice);
            return TRUE;
        }
        if (command >= IDC_K_CIPHER_AES128 && command < IDC_K_CIPHER_AES128 + KCipherCount) {
            const KAlgorithmPolicy policy = ReadAlgorithmOptions(window, IDC_K_CIPHER_AES128, KCipherCount);
            Config.netplay.dwKPreferredCiphers = policy.preferred;
            Config.netplay.dwKDisallowedCiphers = policy.disallowed;
            ShowAlgorithmStatus(window);
            return TRUE;
        }
        if (command >= IDC_K_GROUP_P256_MLKEM && command < IDC_K_GROUP_P256_MLKEM + KGroupCount) {
            const KAlgorithmPolicy policy = ReadAlgorithmOptions(window, IDC_K_GROUP_P256_MLKEM, KGroupCount);
            Config.netplay.dwKPreferredGroups = policy.preferred;
            Config.netplay.dwKDisallowedGroups = policy.disallowed;
            ShowAlgorithmStatus(window);
            return TRUE;
        }
    }
    switch (LOWORD(wParam)) {
#ifdef VNK_WOLFSSL
        case IDC_K_MANAGED_ROOTS:
            Config.netplay.bKManagedRoots = Checked(window, IDC_K_MANAGED_ROOTS);
            return TRUE;
        case IDC_K_FALLBACK_ENTROPY:
            Config.netplay.bKFallbackEntropy = Checked(window, IDC_K_FALLBACK_ENTROPY);
            WinNetSetFallbackEntropy(Config.netplay.bKFallbackEntropy);
            return TRUE;
        case IDC_K_ROOT_UPDATE:
            SetItemText(window, IDC_K_ROOT_STATUS, "Checking CA bundle...");
            UpdateWindow(NetItem(window, IDC_K_ROOT_STATUS));
            SetItemText(window, IDC_K_ROOT_STATUS, KNetUpdateRoots());
            return TRUE;
#endif
        case IDOK: case IDC_K_JOIN_LISTED: Start(window, *dialog); return TRUE;
        case IDC_K_CERTIFICATE: ChooseCertificate(window); return TRUE;
        case IDC_K_LEGACY: EndDialog(window, KDialogLegacy); return TRUE;
        case IDC_K_BROWSE: {
            std::vector<std::string> labels;
            GetItemText(window, IDC_K_DIRECTORY, Config.netplay.szKDirectory, sizeof(Config.netplay.szKDirectory));
            Config.netplay.bKDirectoryTls = Checked(window, IDC_K_DIRECTORY_TLS);
            dialog->addresses.clear();
            dialog->fingerprints.clear();
            dialog->transports.clear();
            ItemMessage(window, IDC_K_GAMES, LB_RESETCONTENT, 0, 0);
            if (!KListGames(Config.netplay.szKDirectory, Config.netplay.bKDirectoryTls != FALSE,
                            dialog->addresses, labels, dialog->fingerprints, dialog->transports)) {
                SetItemText(window, IDC_K_DIRECTORY_STATUS, "Could not read the waiting-game directory.");
                return TRUE;
            }
            for (size_t i = 0; i < labels.size(); ++i)
                ItemMessage(window, IDC_K_GAMES, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(labels[i].c_str()));
            SetItemText(window, IDC_K_DIRECTORY_STATUS, labels.empty() ? "No games are waiting." : "Select a game to join.");
            Controls(window, *dialog);
            return TRUE;
        }
        case IDC_K_DIRECTORY_TLS:
            Config.netplay.bKDirectoryTls = Checked(window, IDC_K_DIRECTORY_TLS);
            return TRUE;
        case IDC_K_GAMES: {
            int row = static_cast<int>(ItemMessage(window, IDC_K_GAMES, LB_GETCURSEL, 0, 0));
            if (row < 0 || static_cast<size_t>(row) >= dialog->addresses.size()) return TRUE;
            SetItemText(window, IDC_K_ADDRESS, dialog->addresses[row].c_str());
            ItemMessage(window, IDC_K_PROTOCOL, CB_SETCURSEL, dialog->transports[row], 0);
            CheckRadioButton(window, IDC_K_HOST, IDC_K_JOIN, IDC_K_JOIN);
            SetItemText(window, IDC_K_FINGERPRINT, dialog->fingerprints[row].c_str());
            ShowDelay(window, Config.netplay.nKGuestDelay);
            Controls(window, *dialog);
            if (HIWORD(wParam) == LBN_DBLCLK) Start(window, *dialog);
            return TRUE;
        }
        case IDC_K_HOST: case IDC_K_JOIN:
            SetItemText(window, IDC_K_FINGERPRINT, "");
            Check(window, IDC_K_SAME_DELAY, Config.netplay.bKSameDelay);
            ShowDelay(window, Checked(window, IDC_K_JOIN) ? Config.netplay.nKGuestDelay : Config.netplay.nKHostDelay);
            Controls(window, *dialog);
            return TRUE;
        case IDC_K_ENCRYPTION:
        case IDC_K_FORCE_ENCRYPTION:
        case IDC_K_PROTOCOL:
        case IDC_K_STATE:
        case IDC_K_MAX_PLAYERS:
            Controls(window, *dialog);
            return TRUE;
    }
    return FALSE;
}

KDialogResult CALLBACK MovieProc(HWND window, UINT message, WPARAM wParam, LPARAM) {
    BOOL* options[] = { &Config.movie.bAutoOffline, &Config.movie.bAutoNative, &Config.movie.bAutoKaillera,
                         &Config.movie.bRecordChat, &Config.movie.bPlayChat, &Config.movie.bChatWindow,
                         &Config.movie.bLiveChat };
    if (message == WM_INITDIALOG) {
        for (int i = 0; i < sizeof(options) / sizeof(*options); ++i) Check(window, IDC_K_MOVIE_OFFLINE + i, *options[i]);
        return TRUE;
    }
    if (message == WM_COMMAND && (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)) {
        if (LOWORD(wParam) == IDOK) {
            for (int i = 0; i < sizeof(options) / sizeof(*options); ++i) *options[i] = Checked(window, IDC_K_MOVIE_OFFLINE + i);
        }
        EndDialog(window, LOWORD(wParam));
        return TRUE;
    }
    return FALSE;
}

KDialogResult CALLBACK ActiveSecurityProc(HWND window, UINT message, WPARAM wParam, LPARAM) {
    if (message == WM_INITDIALOG) {
        const char* levels[] = { "None", "Data", "All" };
        for (int level = KEncryptNone; level <= KEncryptAll; ++level)
            ItemMessage(window, IDC_K_ENCRYPTION, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(levels[level]));
        const KSetup& setup = KNet.Result();
        ItemMessage(window, IDC_K_ENCRYPTION, CB_SETCURSEL, setup.encryption, 0);
        Check(window, IDC_K_FORCE_ENCRYPTION, setup.forceEncryption);
        Enable(window, IDC_K_ENCRYPTION, false);
        Enable(window, IDC_K_FORCE_ENCRYPTION, false);
        Enable(window, IDC_K_OPEN_ADVANCED, false);
        SetItemText(window, IDC_K_FINGERPRINT, setup.host ? KNet.HostFingerprint() : setup.expectedFingerprint.c_str());
        ShowConnectionInfo(window);
        SetTimer(window, 1, 500, NULL);
        return TRUE;
    }
    if (message == WM_TIMER) {
        if (!KNet.Connected()) EndDialog(window, IDCANCEL);
        else ShowConnectionInfo(window);
        return TRUE;
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wParam) == IDCANCEL)) {
        EndDialog(window, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

bool InsertAfter(HMENU menu, UINT anchor, UINT id, const char* label) {
    for (int i = 0; i < GetMenuItemCount(menu); ++i) {
        HMENU child = GetSubMenu(menu, i);
        if (child && InsertAfter(child, anchor, id, label)) return true;
        if (GetMenuItemID(menu, i) == anchor) {
            InsertMenu(menu, i + 1, MF_BYPOSITION | MF_STRING, id, label);
            return true;
        }
    }
    return false;
}
}

INT_PTR KNetDialog(HWND owner, NES* nes, const char* joinAddress, int linkTransport) {
    Dialog dialog;
    dialog.nes = nes;
    dialog.joinAddress = joinAddress;
    dialog.linkTransport = linkTransport;
    dialog.security = dialog.directory = dialog.advanced = NULL;
    dialog.waiting = false;
    dialog.host = false;
    return DialogBoxParam(CApp::GetInstance(), MAKEINTRESOURCE(IDD_K_NETPLAY), owner, NetProc, reinterpret_cast<LPARAM>(&dialog));
}

void KMovieDialog(HWND owner) {
    DialogBoxParam(CApp::GetInstance(), MAKEINTRESOURCE(IDD_K_MOVIES), owner, MovieProc, 0);
}

void KNetSecurityDialog(HWND owner) {
    DialogBoxParam(CApp::GetInstance(), MAKEINTRESOURCE(IDD_K_NET_SECURITY), owner, ActiveSecurityProc, 0);
}

HMENU KMainMenu() {
    HMENU menu = CApp::LoadMenu(IDR_MENU);
    InsertAfter(menu, ID_CFG_MOVIE, ID_K_MOVIES, "Automatic Movies and Chat(&A)...");
    InsertAfter(menu, ID_NETPLAY_CONNECT, ID_K_KAILLERA, "Kaillera(&K)...");
    InsertAfter(menu, ID_NETPLAY_CHAT, ID_K_CHAT_WINDOW, "Netplay Chat Window(&W)...");
    InsertAfter(menu, ID_K_CHAT_WINDOW, ID_K_NET_SECURITY, "Netplay Encryption...");
    InsertAfter(menu, ID_K_CHAT_WINDOW, ID_K_BRIDGE, "Matterbridge Settings...");
    return menu;
}
