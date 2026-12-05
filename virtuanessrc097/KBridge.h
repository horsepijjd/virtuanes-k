#ifndef VIRTUANES_K_BRIDGE_H
#define VIRTUANES_K_BRIDGE_H

#include <windows.h>
#include <string>

enum KBridgeMode { KBridgeSuspended, KBridgeOffline, KBridgeHost };

void KBridgeStart();
void KBridgeStop();
bool KBridgeDialog(HWND owner);
void KBridgeSetMode(KBridgeMode mode);
bool KBridgeEnabled(KBridgeMode mode);
bool KBridgeSend(KBridgeMode mode, const char* nickname, const std::string& text, bool fromGuest = false);
bool KBridgeReceive(KBridgeMode mode, std::string& line);
std::string KBridgeOfflineName();

#endif
