#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../virtuanessrc097/KailleraApi.h"

namespace {
kailleraInfos callbacks;
bool active;
int players;
unsigned calls;
unsigned char delayed[12][5];
}

extern "C" __declspec(dllexport) int WINAPI kailleraInit() { active = false; return 0; }
extern "C" __declspec(dllexport) int WINAPI kailleraShutdown() { active = false; return 0; }
extern "C" __declspec(dllexport) int WINAPI kailleraGetVersion(char* version) { strcpy(version, "fixture"); return 0; }

extern "C" __declspec(dllexport) int WINAPI kailleraSetInfos(kailleraInfos* infos) {
    callbacks = *infos;
    FILE* app = fopen("kaillera-fixture-app.txt", "wb");
    if (app) {
        fputs(infos->appName, app);
        fclose(app);
    }
    FILE* name = fopen("kaillera-fixture-title.txt", "wb");
    if (name) {
        fputs(infos->gameList, name);
        fclose(name);
    }
    FILE* list = fopen("kaillera-fixture-games.txt", "wb");
    if (list) {
        for (const char* game = infos->gameList; *game; game += strlen(game) + 1) fprintf(list, "%s\n", game);
        fclose(list);
    }
    return 0;
}

extern "C" __declspec(dllexport) int WINAPI kailleraSelectServerDialog(HWND) {
    if (GetFileAttributesA("kaillera-fixture-list-only.txt") != INVALID_FILE_ATTRIBUTES) return 0;
    players = 2;
    FILE* settings = fopen("kaillera-fixture-players.txt", "rb");
    if (settings) {
        int count = fgetc(settings) - '0';
        if (count >= 1 && count <= 4) players = count;
        fclose(settings);
    }
    calls = 0;
    active = true;
    return callbacks.gameCallback(callbacks.gameList, 1, players);
}

extern "C" __declspec(dllexport) int WINAPI kailleraModifyPlayValues(void* values, int size) {
    if (!active || size < 1) return -1;
    if (players == 1) return size == 1 ? 0 : -1;
    if (size != 5) return -1;
    char* data = static_cast<char*>(values);
    // Reproduce the DLL startup window and a 12-value delay. A buffering
    // return still consumes the input, and cached repeats are separate ticks.
    if (calls < 60) {
        ++calls;
        if (memcmp(data, "\0\0\0\0\0", 5)) return -1;
        memset(data, 0, size * players);
        return size * players;
    }
    unsigned slotIndex = calls % 12;
    unsigned char sent[5];
    memcpy(sent, data, 5);
    memcpy(data, delayed[slotIndex], 5);
    memcpy(delayed[slotIndex], sent, 5);
    if (++calls <= 72) return 0;
    if (static_cast<unsigned char>(data[0]) == 0x91 && data[3] && data[3] <= 9) {
        FILE* log = fopen("kaillera-disk.txt", "a");
        if (log) { fprintf(log, "%d\n", data[3]); fclose(log); }
    }
    for (int slot = 1; slot < players; ++slot) {
        memcpy(data + slot * size, data, size);
        if (size > 1 && static_cast<unsigned char>(data[0]) == 0x91) data[slot * size + 1] = static_cast<char>(slot);
    }
    return size * players;
}

extern "C" __declspec(dllexport) int WINAPI kailleraChatSend(char* message) {
    char nickname[] = "Kaillera fixture";
    callbacks.chatReceivedCallback(nickname, message);
    return 0;
}

extern "C" __declspec(dllexport) int WINAPI kailleraEndGame() { active = false; return 0; }
