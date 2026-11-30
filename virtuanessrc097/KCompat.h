#ifndef VIRTUANES_K_COMPAT_H
#define VIRTUANES_K_COMPAT_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#ifndef GWLP_USERDATA
#define GWLP_USERDATA GWL_USERDATA
#define GWLP_WNDPROC GWL_WNDPROC
#define SetWindowLongPtr SetWindowLong
#define GetWindowLongPtr GetWindowLong
typedef LONG LONG_PTR;
#endif

#if _MSC_VER <= 1200
typedef BOOL KDialogResult;
#else
typedef INT_PTR KDialogResult;
#endif

#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#endif

#endif
