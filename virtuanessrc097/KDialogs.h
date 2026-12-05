#ifndef VIRTUANES_K_DIALOGS_H
#define VIRTUANES_K_DIALOGS_H

#include "KNet.h"

enum { KDialogLegacy = 20 };
INT_PTR KNetDialog(HWND owner, NES* nes, const char* joinAddress = NULL);
void KMovieDialog(HWND owner);
HMENU KMainMenu();

#endif
