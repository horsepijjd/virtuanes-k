#ifndef VIRTUANES_K_KAILLERA_API_H
#define VIRTUANES_K_KAILLERA_API_H

#include <windows.h>

// Layout expected by the Kaillera 0.84 client DLLs.
struct kailleraInfos {
    char* appName;
    char* gameList;
    int (WINAPI* gameCallback)(char*, int, int);
    void (WINAPI* chatReceivedCallback)(char*, char*);
    void (WINAPI* clientDroppedCallback)(char*, int);
    void (WINAPI* moreInfosCallback)(char*);
};

#endif
