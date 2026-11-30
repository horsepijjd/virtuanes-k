#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../virtuanessrc097/KailleraApi.h"

namespace {
kailleraInfos callbacks;
bool active;
bool solo;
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
    return 0;
}

extern "C" __declspec(dllexport) int WINAPI kailleraSelectServerDialog(HWND) {
    solo = GetFileAttributesA("kaillera-fixture-solo.txt") != INVALID_FILE_ATTRIBUTES;
    active = true;
    return callbacks.gameCallback(callbacks.gameList, 1, solo ? 1 : 2);
}

extern "C" __declspec(dllexport) int WINAPI kailleraModifyPlayValues(void* values, int size) {
    if (!active || size < 1) return -1;
    if (solo) return size == 1 ? 0 : -1;
    char* data = static_cast<char*>(values);
    memcpy(data + size, data, size);
    if (static_cast<unsigned char>(data[0]) == 0x91) data[size + 1] = 1;
    return size * 2;
}

extern "C" __declspec(dllexport) int WINAPI kailleraChatSend(char* message) {
    char nickname[] = "Kaillera fixture";
    callbacks.chatReceivedCallback(nickname, message);
    return 0;
}

extern "C" __declspec(dllexport) int WINAPI kailleraEndGame() { active = false; return 0; }
