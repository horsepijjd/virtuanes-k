#include "KDialogs.h"

#include <stdio.h>
#include <stdlib.h>
#include "VirtuaNESres.h"
#include "App.h"
#include "Config.h"

namespace {
struct Dialog {
    NES* nes;
    bool waiting;
    bool starting;
    bool host;
    int players;
    std::vector<std::string> addresses;
};

bool Checked(HWND window, int id) { return IsDlgButtonChecked(window, id) == BST_CHECKED; }
void Check(HWND window, int id, BOOL enabled) { CheckDlgButton(window, id, enabled ? BST_CHECKED : BST_UNCHECKED); }
void Enable(HWND window, int id, bool enabled) { EnableWindow(GetDlgItem(window, id), enabled); }

void ShowDelay(HWND window, int delay) {
    SendDlgItemMessage(window, IDC_K_DELAY1, CB_SETCURSEL, (delay >= 0 && delay <= KMaxDelay) ? delay + 1 : 0, 0);
}

int ChosenDelay(HWND window) {
    int selection = static_cast<int>(SendDlgItemMessage(window, IDC_K_DELAY1, CB_GETCURSEL, 0, 0));
    return selection > 0 ? selection - 1 : -1;
}

std::string Text(HWND window, int id) {
    char text[256];
    GetDlgItemText(window, id, text, sizeof(text));
    return text;
}

void Controls(HWND window, const Dialog& dialog) {
    bool multi = Checked(window, IDC_K_HOSTMULTI);
    bool host = multi || Checked(window, IDC_K_HOST2);
    bool idle = !dialog.waiting;
    for (int i = IDC_K_HOST2; i <= IDC_K_JOIN; ++i) Enable(window, i, idle);
    Enable(window, IDC_K_PLAYERS, idle && multi);
    Enable(window, IDC_K_PORT, idle && host);
    Enable(window, IDC_K_ADDRESS, idle && !host);
    Enable(window, IDC_K_NICK, idle);
    Enable(window, IDC_K_ROM, idle);
    Enable(window, IDC_K_STATE, idle);
    Enable(window, IDC_K_LOADSTATE, idle && host && Checked(window, IDC_K_STATE));
    Enable(window, IDC_K_LIST, idle && host);
    Enable(window, IDC_K_LEGACY, idle && dialog.nes != NULL);
    Enable(window, IDC_K_DIRECTORY, idle);
    Enable(window, IDC_K_BROWSE, idle);
    Enable(window, IDC_K_GAMES, idle);
    bool separate = host ? multi && !Checked(window, IDC_K_SAME_DELAY) : KNet.SeparateDelay();
    bool guestMayChoose = idle || (KNet.WaitingSlot() > 0 && separate && !KNet.Starting());
    if (!host && !idle && KNet.WaitingSlot() > 0) Check(window, IDC_K_SAME_DELAY, !separate);
    Enable(window, IDC_K_SAME_DELAY, host && multi && !dialog.starting);
    Enable(window, IDC_K_DELAY1, host ? !dialog.starting : guestMayChoose);
    SetDlgItemText(window, IDC_K_DELAY_LABEL, host && !separate ? "Shared delay" : "Your delay");
    Enable(window, IDOK, idle || (dialog.host && !dialog.starting && KNet.WaitingPlayers() == dialog.players));
}

void Start(HWND window, Dialog& dialog) {
    KSetup setup;
    setup.host = Checked(window, IDC_K_HOST2) || Checked(window, IDC_K_HOSTMULTI);
    setup.separateDelay = Checked(window, IDC_K_HOSTMULTI) && !Checked(window, IDC_K_SAME_DELAY);
    setup.inputDelay = ChosenDelay(window);
    setup.romTransfer = Checked(window, IDC_K_ROM);
    setup.stateTransfer = Checked(window, IDC_K_STATE);
    Config.netplay.bKRom = setup.romTransfer;
    Config.netplay.bKState = setup.stateTransfer;
    if (setup.host) {
        Config.netplay.nKHostDelay = setup.inputDelay;
        Config.netplay.bKSameDelay = Checked(window, IDC_K_SAME_DELAY);
    } else Config.netplay.nKGuestDelay = setup.inputDelay;
    GetDlgItemText(window, IDC_K_DIRECTORY, Config.netplay.szKDirectory, sizeof(Config.netplay.szKDirectory));

    if (Checked(window, IDC_K_HOSTMULTI))
        setup.players = 3 + static_cast<int>(SendDlgItemMessage(window, IDC_K_PLAYERS, CB_GETCURSEL, 0, 0));
    setup.address = Text(window, IDC_K_ADDRESS);
    setup.nick = Text(window, IDC_K_NICK);
    if (setup.nick.empty()) setup.nick = "Player";
    if (setup.host) {
        BOOL parsed;
        UINT port = GetDlgItemInt(window, IDC_K_PORT, &parsed, FALSE);
        if (!parsed || port < 1024 || port > 65535) {
            SetDlgItemText(window, IDC_K_STATUS, "Enter a port between 1024 and 65535.");
            return;
        }
        setup.port = static_cast<unsigned short>(port);
        if (Checked(window, IDC_K_LIST)) {
            setup.directory = Config.netplay.szKDirectory;
            if (setup.directory.empty()) {
                SetDlgItemText(window, IDC_K_STATUS, "Enter the waiting-game directory address.");
                return;
            }
        }
    } else if (setup.address.empty()) {
        SetDlgItemText(window, IDC_K_STATUS, "Enter a host address, or select a waiting game.");
        return;
    }
    const bool loaded = KReadRom(dialog.nes, setup);
    if (!loaded && (setup.host || !setup.romTransfer)) {
        SetDlgItemText(window, IDC_K_STATUS, setup.host ? "Open a matching ROM before hosting." :
                       "Open a matching ROM, or allow ROM transfer when joining.");
        return;
    }
    if (setup.host) {
        KCaptureSave(dialog.nes, setup.save);
        if (setup.stateTransfer && Checked(window, IDC_K_LOADSTATE) && !KCaptureState(dialog.nes, setup.state)) {
            SetDlgItemText(window, IDC_K_STATUS, "Could not capture the current state.");
            return;
        }
    }

    lstrcpyn(Config.netplay.szNick, setup.nick.c_str(), sizeof(Config.netplay.szNick));
    if (!KNet.Begin(setup)) {
        SetDlgItemText(window, IDC_K_STATUS, "Could not start the network worker.");
        return;
    }
    dialog.host = setup.host;
    dialog.players = setup.players;
    dialog.waiting = true;
    dialog.starting = false;
    Controls(window, dialog);
    SetTimer(window, 1, 100, NULL);
}

void StartWaitingGame(HWND window, Dialog& dialog) {
    if (!dialog.host || dialog.starting || KNet.WaitingPlayers() != dialog.players) return;
    KNet.SetInputDelay(ChosenDelay(window));
    KNet.StartHost();
    dialog.starting = true;
    Controls(window, dialog);
}

KDialogResult CALLBACK NetProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Dialog* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtr(window, GWLP_USERDATA));
    if (message == WM_INITDIALOG) {
        dialog = reinterpret_cast<Dialog*>(lParam);
        SetWindowLongPtr(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(dialog));
        CheckRadioButton(window, IDC_K_HOST2, IDC_K_JOIN, dialog->nes ? IDC_K_HOST2 : IDC_K_JOIN);
        SendDlgItemMessage(window, IDC_K_PLAYERS, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("3"));
        SendDlgItemMessage(window, IDC_K_PLAYERS, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("4"));
        SendDlgItemMessage(window, IDC_K_PLAYERS, CB_SETCURSEL, 0, 0);
        SendDlgItemMessage(window, IDC_K_NICK, EM_SETLIMITTEXT, 32, 0);
        SendDlgItemMessage(window, IDC_K_DIRECTORY, EM_SETLIMITTEXT, 127, 0);
        SetDlgItemText(window, IDC_K_PORT, Config.netplay.szRecentPort[0]);
        SetDlgItemText(window, IDC_K_ADDRESS, Config.netplay.szRecentHost[0]);
        SetDlgItemText(window, IDC_K_NICK, Config.netplay.szNick);
        SetDlgItemText(window, IDC_K_DIRECTORY, Config.netplay.szKDirectory);
        Check(window, IDC_K_ROM, Config.netplay.bKRom);
        Check(window, IDC_K_STATE, Config.netplay.bKState);
        Check(window, IDC_K_SAME_DELAY, Config.netplay.bKSameDelay);
        SendDlgItemMessage(window, IDC_K_DELAY1, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Auto"));
        for (int n = 0; n <= KMaxDelay; ++n) {
            char text[24];
            sprintf(text, "%d %s", n, n == 1 ? "frame" : "frames");
            SendDlgItemMessage(window, IDC_K_DELAY1, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
        }
        ShowDelay(window, dialog->nes ? Config.netplay.nKHostDelay : Config.netplay.nKGuestDelay);
        Controls(window, *dialog);
        return TRUE;
    }
    if (!dialog) return FALSE;
    if (message == WM_TIMER && wParam == 1) {
        int status = KNet.Poll();
        if (status) {
            KillTimer(window, 1);
            if (status > 0) EndDialog(window, IDOK);
            else {
                SetDlgItemText(window, IDC_K_STATUS, KNet.Error());
                KNet.Close();
                dialog->waiting = false;
                dialog->starting = false;
                SetDlgItemText(window, IDOK, "Connect");
                Controls(window, *dialog);
            }
            return TRUE;
        }
        char text[80];
        int slot = KNet.WaitingSlot();
        if (dialog->host) {
            int ready = KNet.WaitingPlayers();
            if (ready < dialog->players) dialog->starting = false;
            if (dialog->starting) strcpy(text, "Starting game and transferring data...");
            else if (ready == dialog->players) strcpy(text, "Players ready.");
            else sprintf(text, "Waiting for players (%d of %d)", ready, dialog->players);
            SetDlgItemText(window, IDC_K_STATUS, text);
            SetDlgItemText(window, IDOK, "Start game");
        } else if (KNet.Starting()) SetDlgItemText(window, IDC_K_STATUS, "Starting game and transferring data...");
        else if (slot < 0) SetDlgItemText(window, IDC_K_STATUS, "Connecting to the host...");
        else {
            sprintf(text, "Joined as P%d. %s", slot + 1, KNet.SeparateDelay() ? "Choose a delay or leave it on Auto." : "The host sets the shared delay.");
            SetDlgItemText(window, IDC_K_STATUS, text);
        }
        for (int p = 0; p < 4; ++p) {
            int ping = KNet.Ping(p);
            if (ping < 0) strcpy(text, "--");
            else sprintf(text, "%d ms", ping);
            SetDlgItemText(window, IDC_K_PING1 + p, text);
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
    switch (LOWORD(wParam)) {
        case IDOK: Start(window, *dialog); return TRUE;
        case IDC_K_LEGACY: EndDialog(window, KDialogLegacy); return TRUE;
        case IDC_K_BROWSE: {
            std::vector<std::string> labels;
            dialog->addresses.clear();
            SendDlgItemMessage(window, IDC_K_GAMES, LB_RESETCONTENT, 0, 0);
            if (!KListGames(Text(window, IDC_K_DIRECTORY).c_str(), dialog->addresses, labels)) {
                SetDlgItemText(window, IDC_K_STATUS, "Could not read the waiting-game directory.");
                return TRUE;
            }
            for (size_t i = 0; i < labels.size(); ++i)
                SendDlgItemMessage(window, IDC_K_GAMES, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(labels[i].c_str()));
            SetDlgItemText(window, IDC_K_STATUS, labels.empty() ? "No games are waiting." : "Select a game to fill in the host address.");
            return TRUE;
        }
        case IDC_K_GAMES: {
            int row = static_cast<int>(SendDlgItemMessage(window, IDC_K_GAMES, LB_GETCURSEL, 0, 0));
            if (row < 0 || static_cast<size_t>(row) >= dialog->addresses.size()) return TRUE;
            SetDlgItemText(window, IDC_K_ADDRESS, dialog->addresses[row].c_str());
            CheckRadioButton(window, IDC_K_HOST2, IDC_K_JOIN, IDC_K_JOIN);
            ShowDelay(window, Config.netplay.nKGuestDelay);
            Controls(window, *dialog);
            if (HIWORD(wParam) == LBN_DBLCLK) Start(window, *dialog);
            return TRUE;
        }
        case IDC_K_HOST2: case IDC_K_HOSTMULTI: case IDC_K_JOIN:
            Check(window, IDC_K_SAME_DELAY, Config.netplay.bKSameDelay);
            ShowDelay(window, Checked(window, IDC_K_JOIN) ? Config.netplay.nKGuestDelay : Config.netplay.nKHostDelay);
            Controls(window, *dialog);
            return TRUE;
        case IDC_K_STATE: case IDC_K_PLAYERS:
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

INT_PTR KNetDialog(HWND owner, NES* nes) {
    Dialog dialog;
    dialog.nes = nes;
    dialog.waiting = false;
    dialog.starting = false;
    dialog.host = false;
    dialog.players = 2;
    return DialogBoxParam(CApp::GetInstance(), MAKEINTRESOURCE(IDD_K_NETPLAY), owner, NetProc, reinterpret_cast<LPARAM>(&dialog));
}

void KMovieDialog(HWND owner) {
    DialogBoxParam(CApp::GetInstance(), MAKEINTRESOURCE(IDD_K_MOVIES), owner, MovieProc, 0);
}

HMENU KMainMenu() {
    HMENU menu = CApp::LoadMenu(IDR_MENU);
    InsertAfter(menu, ID_CFG_MOVIE, ID_K_MOVIES, "Automatic Movies and Chat(&A)...");
    InsertAfter(menu, ID_NETPLAY_CONNECT, ID_K_KAILLERA, "Kaillera(&K)...");
    InsertAfter(menu, ID_NETPLAY_CHAT, ID_K_CHAT_WINDOW, "Netplay Chat Window(&W)...");
    return menu;
}
