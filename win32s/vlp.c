/* English language plug-in for the Win32s build: a resource DLL (resources converted from
   release-assets/English.vlp by w32sres) with the three exports VirtuaNES looks for. */
#include <windows.h>
__declspec(dllexport) int __cdecl GetVlpVersion(void) { return 0x0095; }
__declspec(dllexport) void __cdecl GetVlpLanguage(LPSTR language) { lstrcpyA(language, "English"); }
__declspec(dllexport) LCID __cdecl GetVlpLocaleID(void) { return 0x0409; }
