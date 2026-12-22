// Folder selection for systems without SHBrowseForFolder (Win32s, Windows NT 3.1): a small
// dialog built in memory with the directory and drive list of DlgDirList. Fits a 320x240 screen.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>

namespace {

enum { IDC_PATH = 100, IDC_LIST = 101, IDC_TITLE = 102 };

struct State { LPSTR folder; LPCSTR title; };

void Fill(HWND dlg, LPCSTR folder)
{
	char spec[MAX_PATH + 4];
	lstrcpynA(spec, folder, MAX_PATH);
	int n = lstrlenA(spec);
	if (n && spec[n - 1] != '\\') lstrcatA(spec, "\\");
	lstrcatA(spec, "*.*");
	if (!DlgDirListA(dlg, spec, IDC_LIST, 0, DDL_DIRECTORY | DDL_DRIVES | DDL_EXCLUSIVE)) return;
	char current[MAX_PATH];
	if (GetCurrentDirectoryA(MAX_PATH, current)) SetDlgItemTextA(dlg, IDC_PATH, current);
}

BOOL CALLBACK Proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
	State* state = (State*)GetWindowLong(dlg, DWL_USER);
	switch (msg) {
	case WM_INITDIALOG: {
		state = (State*)lp;
		SetWindowLong(dlg, DWL_USER, (LONG)state);
		if (state->title) SetDlgItemTextA(dlg, IDC_TITLE, state->title);
		char start[MAX_PATH];
		if (state->folder && *state->folder) lstrcpynA(start, state->folder, MAX_PATH);
		else GetCurrentDirectoryA(MAX_PATH, start);
		Fill(dlg, start);
		RECT r, screen;
		GetWindowRect(dlg, &r);
		SetRect(&screen, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
		RECT work;
		if (SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0) && work.right > work.left) screen = work;   // Windows 95 only
		SetWindowPos(dlg, NULL, (screen.right - (r.right - r.left)) / 2, (screen.bottom - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
		return TRUE;
	}
	case WM_COMMAND:
		if (LOWORD(wp) == IDC_LIST && HIWORD(wp) == LBN_DBLCLK) {
			char item[MAX_PATH];
			if (DlgDirSelectExA(dlg, item, sizeof(item), IDC_LIST)) {   // a directory or drive
				char path[MAX_PATH];
				GetDlgItemTextA(dlg, IDC_PATH, path, MAX_PATH);
				if (item[1] == ':') lstrcpynA(path, item, MAX_PATH);
				else {
					int n = lstrlenA(path);
					if (n && path[n - 1] != '\\') lstrcatA(path, "\\");
					lstrcatA(path, item);
				}
				Fill(dlg, path);
			}
			return TRUE;
		}
		if (LOWORD(wp) == IDOK) {
			char path[MAX_PATH];
			GetDlgItemTextA(dlg, IDC_PATH, path, MAX_PATH);
			DWORD attributes = GetFileAttributesA(path);
			if (attributes == 0xFFFFFFFF || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) { Fill(dlg, path); return TRUE; }
			lstrcpynA(state->folder, path, MAX_PATH);
			EndDialog(dlg, IDOK);
			return TRUE;
		}
		if (LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
		break;
	}
	return FALSE;
}

// DLGTEMPLATE builder
struct Builder {
	WORD data[1024];
	int at;
	Builder() : at(0) {}
	void W(WORD v) { data[at++] = v; }
	void D(DWORD v) { W(LOWORD(v)); W(HIWORD(v)); }
	void S(const char* s) { do W((WORD)(BYTE)*s); while (*s++); }
	void Align() { if (at & 1) W(0); }
	void Item(DWORD style, short x, short y, short cx, short cy, WORD id, WORD cls, const char* text) {
		Align();
		D(style | WS_CHILD | WS_VISIBLE); D(0);
		W(x); W(y); W(cx); W(cy); W(id);
		W(0xFFFF); W(cls);
		S(text);
		W(0);
	}
};

}

BOOL W32sSelectFolder(HWND owner, LPCSTR title, LPSTR folder)
{
	Builder b;
	b.D(DS_MODALFRAME | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU); b.D(0);
	b.W(5);
	b.W(0); b.W(0); b.W(180); b.W(126);
	b.W(0); b.W(0); b.S("Select folder");
	b.W(8); b.S("MS Sans Serif");
	b.Item(SS_LEFT, 6, 4, 168, 18, IDC_TITLE, 0x82, "");
	b.Item(ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 6, 24, 168, 12, IDC_PATH, 0x81, "");
	b.Item(LBS_NOTIFY | LBS_SORT | WS_BORDER | WS_VSCROLL | WS_TABSTOP, 6, 40, 168, 64, IDC_LIST, 0x83, "");
	b.Item(BS_DEFPUSHBUTTON | WS_TABSTOP, 70, 108, 50, 14, IDOK, 0x80, "OK");
	b.Item(BS_PUSHBUTTON | WS_TABSTOP, 124, 108, 50, 14, IDCANCEL, 0x80, "Cancel");
	State state = { folder, title };
	return DialogBoxIndirectParamA(GetModuleHandle(NULL), (LPCDLGTEMPLATEA)b.data, owner, (DLGPROC)Proc, (LPARAM)&state) == IDOK;
}

// TRUE when the shell can show its own folder browser (Windows 95, NT 4).
BOOL W32sHasFolderBrowser()
{
	HMODULE shell = GetModuleHandleA("SHELL32.DLL");
	return shell && GetProcAddress(shell, "SHBrowseForFolderA") != NULL;
}
