.386
.model flat
option casemap:none
EXTERN _W32sResolve@16:PROC
PUBLIC __imp__lstrcpynA@12
PUBLIC _lstrcpynA@12
EXTERN _W32s_lstrcpynA@12:PROC
PUBLIC __imp__GetVersionExA@4
PUBLIC _GetVersionExA@4
EXTERN _W32s_GetVersionExA@4:PROC
PUBLIC __imp__CompareStringA@24
PUBLIC _CompareStringA@24
EXTERN _W32s_CompareStringA@24:PROC
PUBLIC __imp__GetStringTypeA@20
PUBLIC _GetStringTypeA@20
EXTERN _W32s_GetStringTypeA@20:PROC
PUBLIC __imp__LCMapStringA@24
PUBLIC _LCMapStringA@24
EXTERN _W32s_LCMapStringA@24:PROC
PUBLIC __imp__GetEnvironmentStringsW@0
PUBLIC _GetEnvironmentStringsW@0
PUBLIC __imp__FreeEnvironmentStringsA@4
PUBLIC _FreeEnvironmentStringsA@4
PUBLIC __imp__FreeEnvironmentStringsW@4
PUBLIC _FreeEnvironmentStringsW@4
PUBLIC __imp__GetPrivateProfileStructA@20
PUBLIC _GetPrivateProfileStructA@20
EXTERN _W32s_GetPrivateProfileStructA@20:PROC
PUBLIC __imp__WritePrivateProfileStructA@20
PUBLIC _WritePrivateProfileStructA@20
EXTERN _W32s_WritePrivateProfileStructA@20:PROC
PUBLIC __imp__SetScrollInfo@16
PUBLIC _SetScrollInfo@16
EXTERN _W32s_SetScrollInfo@16:PROC
PUBLIC __imp__GetScrollInfo@12
PUBLIC _GetScrollInfo@12
EXTERN _W32s_GetScrollInfo@12:PROC
PUBLIC __imp__RegisterClassExA@4
PUBLIC _RegisterClassExA@4
EXTERN _W32s_RegisterClassExA@4:PROC
PUBLIC __imp__DrawEdge@16
PUBLIC _DrawEdge@16
EXTERN _W32s_DrawEdge@16:PROC
PUBLIC __imp__GetSysColorBrush@4
PUBLIC _GetSysColorBrush@4
EXTERN _W32s_GetSysColorBrush@4:PROC
.data
__imp__lstrcpynA@12 DD _W32s_lstrcpynA@12
__imp__GetVersionExA@4 DD stub_GetVersionExA
n_GetVersionExA DB "GetVersionExA",0
__imp__CompareStringA@24 DD stub_CompareStringA
n_CompareStringA DB "CompareStringA",0
__imp__GetStringTypeA@20 DD stub_GetStringTypeA
n_GetStringTypeA DB "GetStringTypeA",0
__imp__LCMapStringA@24 DD stub_LCMapStringA
n_LCMapStringA DB "LCMapStringA",0
__imp__GetEnvironmentStringsW@0 DD stub_GetEnvironmentStringsW
n_GetEnvironmentStringsW DB "GetEnvironmentStringsW",0
__imp__FreeEnvironmentStringsA@4 DD stub_FreeEnvironmentStringsA
n_FreeEnvironmentStringsA DB "FreeEnvironmentStringsA",0
__imp__FreeEnvironmentStringsW@4 DD stub_FreeEnvironmentStringsW
n_FreeEnvironmentStringsW DB "FreeEnvironmentStringsW",0
__imp__GetPrivateProfileStructA@20 DD _W32s_GetPrivateProfileStructA@20
__imp__WritePrivateProfileStructA@20 DD _W32s_WritePrivateProfileStructA@20
__imp__SetScrollInfo@16 DD stub_SetScrollInfo
n_SetScrollInfo DB "SetScrollInfo",0
__imp__GetScrollInfo@12 DD stub_GetScrollInfo
n_GetScrollInfo DB "GetScrollInfo",0
__imp__RegisterClassExA@4 DD stub_RegisterClassExA
n_RegisterClassExA DB "RegisterClassExA",0
__imp__DrawEdge@16 DD stub_DrawEdge
n_DrawEdge DB "DrawEdge",0
__imp__GetSysColorBrush@4 DD stub_GetSysColorBrush
n_GetSysColorBrush DB "GetSysColorBrush",0
d_user32 DB "USER32.DLL",0
d_kernel32 DB "KERNEL32.DLL",0
.code
_lstrcpynA@12:
  jmp DWORD PTR [__imp__lstrcpynA@12]
stub_GetVersionExA:
  push OFFSET n_GetVersionExA
  push OFFSET d_kernel32
  push OFFSET _W32s_GetVersionExA@4
  push OFFSET __imp__GetVersionExA@4
  call _W32sResolve@16
  jmp eax
_GetVersionExA@4:
  jmp DWORD PTR [__imp__GetVersionExA@4]
stub_CompareStringA:
  push OFFSET n_CompareStringA
  push OFFSET d_kernel32
  push OFFSET _W32s_CompareStringA@24
  push OFFSET __imp__CompareStringA@24
  call _W32sResolve@16
  jmp eax
_CompareStringA@24:
  jmp DWORD PTR [__imp__CompareStringA@24]
stub_GetStringTypeA:
  push OFFSET n_GetStringTypeA
  push OFFSET d_kernel32
  push OFFSET _W32s_GetStringTypeA@20
  push OFFSET __imp__GetStringTypeA@20
  call _W32sResolve@16
  jmp eax
_GetStringTypeA@20:
  jmp DWORD PTR [__imp__GetStringTypeA@20]
stub_LCMapStringA:
  push OFFSET n_LCMapStringA
  push OFFSET d_kernel32
  push OFFSET _W32s_LCMapStringA@24
  push OFFSET __imp__LCMapStringA@24
  call _W32sResolve@16
  jmp eax
_LCMapStringA@24:
  jmp DWORD PTR [__imp__LCMapStringA@24]
stub_GetEnvironmentStringsW:
  push OFFSET n_GetEnvironmentStringsW
  push OFFSET d_kernel32
  push OFFSET fail_GetEnvironmentStringsW
  push OFFSET __imp__GetEnvironmentStringsW@0
  call _W32sResolve@16
  jmp eax
fail_GetEnvironmentStringsW:
  mov eax, 0
  ret
_GetEnvironmentStringsW@0:
  jmp DWORD PTR [__imp__GetEnvironmentStringsW@0]
stub_FreeEnvironmentStringsA:
  push OFFSET n_FreeEnvironmentStringsA
  push OFFSET d_kernel32
  push OFFSET fail_FreeEnvironmentStringsA
  push OFFSET __imp__FreeEnvironmentStringsA@4
  call _W32sResolve@16
  jmp eax
fail_FreeEnvironmentStringsA:
  mov eax, 1
  ret 4
_FreeEnvironmentStringsA@4:
  jmp DWORD PTR [__imp__FreeEnvironmentStringsA@4]
stub_FreeEnvironmentStringsW:
  push OFFSET n_FreeEnvironmentStringsW
  push OFFSET d_kernel32
  push OFFSET fail_FreeEnvironmentStringsW
  push OFFSET __imp__FreeEnvironmentStringsW@4
  call _W32sResolve@16
  jmp eax
fail_FreeEnvironmentStringsW:
  mov eax, 1
  ret 4
_FreeEnvironmentStringsW@4:
  jmp DWORD PTR [__imp__FreeEnvironmentStringsW@4]
_GetPrivateProfileStructA@20:
  jmp DWORD PTR [__imp__GetPrivateProfileStructA@20]
_WritePrivateProfileStructA@20:
  jmp DWORD PTR [__imp__WritePrivateProfileStructA@20]
stub_SetScrollInfo:
  push OFFSET n_SetScrollInfo
  push OFFSET d_user32
  push OFFSET _W32s_SetScrollInfo@16
  push OFFSET __imp__SetScrollInfo@16
  call _W32sResolve@16
  jmp eax
_SetScrollInfo@16:
  jmp DWORD PTR [__imp__SetScrollInfo@16]
stub_GetScrollInfo:
  push OFFSET n_GetScrollInfo
  push OFFSET d_user32
  push OFFSET _W32s_GetScrollInfo@12
  push OFFSET __imp__GetScrollInfo@12
  call _W32sResolve@16
  jmp eax
_GetScrollInfo@12:
  jmp DWORD PTR [__imp__GetScrollInfo@12]
stub_RegisterClassExA:
  push OFFSET n_RegisterClassExA
  push OFFSET d_user32
  push OFFSET _W32s_RegisterClassExA@4
  push OFFSET __imp__RegisterClassExA@4
  call _W32sResolve@16
  jmp eax
_RegisterClassExA@4:
  jmp DWORD PTR [__imp__RegisterClassExA@4]
stub_DrawEdge:
  push OFFSET n_DrawEdge
  push OFFSET d_user32
  push OFFSET _W32s_DrawEdge@16
  push OFFSET __imp__DrawEdge@16
  call _W32sResolve@16
  jmp eax
_DrawEdge@16:
  jmp DWORD PTR [__imp__DrawEdge@16]
stub_GetSysColorBrush:
  push OFFSET n_GetSysColorBrush
  push OFFSET d_user32
  push OFFSET _W32s_GetSysColorBrush@4
  push OFFSET __imp__GetSysColorBrush@4
  call _W32sResolve@16
  jmp eax
_GetSysColorBrush@4:
  jmp DWORD PTR [__imp__GetSysColorBrush@4]
END
