// Win32s build: Winsock 1.1 only. wolfio.h includes this; the VC6 SDK's version redefines ip_mreq from winsock.h.
#ifndef VNK_W32S_WS2TCPIP_H
#define VNK_W32S_WS2TCPIP_H
#include <winsock2.h>
#endif
