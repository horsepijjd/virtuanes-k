// W32AUTO: drives Windows programs from a script inside a Windows 3.1 / Win32s guest, so tests need
// no keystrokes on the host. Usage: W32AUTO script.txt   (log: AUTO.LOG next to the script)
// Commands, one per line:
//   run <command line>      WinExec
//   wait <ms>               keeps the message loop going (Windows 3.1 multitasks cooperatively)
//   window <title prefix>   waits up to 30 s for a top-level window, makes it the target
//   key <vk> [hold ms]      posts WM_KEYDOWN, then WM_KEYUP, to the target (decimal or 0x hex)
//   down <vk> / up <vk>     posts only WM_KEYDOWN or WM_KEYUP
//   cmd <id>                posts WM_COMMAND id to the target window
//   cancel / ok             posts IDCANCEL / IDOK to the active window (a dialog)
//   close                   posts WM_CLOSE to the active window
//   shot <name>             logs "shot <name>" and waits 3 s (the host takes the screenshot)
//   log <text>              logs text and the active window's title
//   click <id>              checks a button/radio of the active dialog and sends BN_CLICKED
//   check <id> <0|1>        sets a button's check state only (no notification)
//   radio <first> <last> <id>  CheckRadioButton in the active dialog, then BN_CLICKED for id
//   dialog <title prefix>   waits up to 30 s for a top-level window; the dialog commands use it
//   text <id> <text>        sets a control's text in the active dialog
//   select <id> <index>     selects a combo box item in the active dialog (CBN_SELCHANGE)
//   dlgcmd <id>             posts WM_COMMAND id to the active dialog
//   read <id>               logs a control's text in the active dialog
//   msg <msg> <wparam>      sends a message to the active window (e.g. msg 0x115 3: WM_VSCROLL SB_PAGEDOWN)
//   waittext <id> <text>    waits up to 120 s until a control of the active dialog contains text
//   quit                    ends W32AUTO
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char logPath[MAX_PATH];
static HWND target = NULL;

// The foreground window: on Windows NT GetActiveWindow only sees this thread's windows.
static HWND dialog = NULL;   // set by "dialog <title>"
static HWND Dialog() { if (dialog && IsWindow(dialog)) return dialog; HWND w = GetForegroundWindow(); return w ? w : GetActiveWindow(); }

static void Log(const char* format, ...)
{
	char line[512], text[600];
	va_list args;
	va_start(args, format);
	wvsprintfA(line, format, args);
	va_end(args);
	char title[128] = "";
	HWND active = GetForegroundWindow();
	if (!active) active = GetActiveWindow();
	if (active) GetWindowTextA(active, title, sizeof(title));
	wsprintfA(text, "%lu %s [active: %s]\r\n", timeGetTime(), line, title);
	HANDLE f = CreateFileA(logPath, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (f == INVALID_HANDLE_VALUE) return;
	SetFilePointer(f, 0, NULL, FILE_END);
	DWORD written;
	WriteFile(f, text, lstrlenA(text), &written, NULL);
	CloseHandle(f);
}

static void Pump(DWORD ms)
{
	DWORD start = timeGetTime();
	do {
		MSG msg;
		while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageA(&msg); }
	} while (timeGetTime() - start < ms);
}

struct Find { const char* prefix; HWND found; };

static BOOL CALLBACK EnumProc(HWND w, LPARAM lp)
{
	Find* f = (Find*)lp;
	char title[256];
	if (IsWindowVisible(w) && GetWindowTextA(w, title, sizeof(title)) && !strncmp(title, f->prefix, strlen(f->prefix))) {
		f->found = w;
		return FALSE;
	}
	return TRUE;
}

static int Number(const char* s) { return (int)strtol(s, NULL, 0); }

static void Key(int vk, bool down, bool up, int hold)
{
	// keybd_event does nothing on Win32s, so the key messages go straight to the target.
	BYTE scan = (BYTE)MapVirtualKeyA(vk, 0);
	HWND to = target ? target : Dialog();
	if (down) PostMessageA(to, WM_KEYDOWN, vk, 1 | ((LPARAM)scan << 16));
	if (down && up) Pump(hold);
	if (up) PostMessageA(to, WM_KEYUP, vk, 1 | ((LPARAM)scan << 16) | 0xC0000000);
}

static void ReadText(int id, char* text, int room)
{
	text[0] = 0;
	HWND c = GetDlgItem(Dialog(), id);
	if (c) GetWindowTextA(c, text, room);
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR args, int)
{
	char script[MAX_PATH];
	lstrcpynA(script, args && *args ? args : "AUTO.TXT", MAX_PATH);
	lstrcpyA(logPath, script);
	char* slash = strrchr(logPath, '\\');
	if (slash) lstrcpyA(slash + 1, "AUTO.LOG"); else lstrcpyA(logPath, "AUTO.LOG");
	FILE* f = fopen(script, "r");
	if (!f) { MessageBoxA(NULL, script, "W32AUTO: no script", MB_OK); return 1; }
	Log("start %s", script);
	char line[512];
	while (fgets(line, sizeof(line), f)) {
		char* end = line + strlen(line);
		while (end > line && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ')) *--end = 0;
		if (!*line || *line == '#') continue;
		char* arg = strchr(line, ' ');
		if (arg) *arg++ = 0; else arg = end;
		if (!strcmp(line, "run")) Log("run %s: %u", arg, WinExec(arg, SW_SHOWNORMAL));
		else if (!strcmp(line, "wait")) Pump(Number(arg));
		else if (!strcmp(line, "window")) {
			Find find = { arg, NULL };
			DWORD start = timeGetTime();
			while (!find.found && timeGetTime() - start < 30000) { EnumWindows(EnumProc, (LPARAM)&find); if (!find.found) Pump(200); }
			target = find.found;
			Log("window %s: %08lX", arg, (DWORD)target);
		} else if (!strcmp(line, "dialog")) {
			Find find = { arg, NULL };
			DWORD start = timeGetTime();
			while (!find.found && timeGetTime() - start < 30000) { EnumWindows(EnumProc, (LPARAM)&find); if (!find.found) Pump(200); }
			dialog = find.found;
			Log("dialog %s: %08lX", arg, (DWORD)dialog);
		} else if (!strcmp(line, "key")) {
			char* hold = strchr(arg, ' ');
			Key(Number(arg), true, true, hold ? Number(hold + 1) : 150);
		} else if (!strcmp(line, "down")) Key(Number(arg), true, false, 0);
		else if (!strcmp(line, "up")) Key(Number(arg), false, true, 0);
		else if (!strcmp(line, "cmd")) { PostMessageA(target, WM_COMMAND, Number(arg), 0); Log("cmd %s", arg); }
		else if (!strcmp(line, "cancel")) { PostMessageA(Dialog(), WM_COMMAND, IDCANCEL, 0); Log("cancel"); }
		else if (!strcmp(line, "ok")) { PostMessageA(Dialog(), WM_COMMAND, IDOK, 0); Log("ok"); }
		else if (!strcmp(line, "close")) { PostMessageA(Dialog(), WM_CLOSE, 0, 0); Log("close"); }
		else if (!strcmp(line, "shot")) { Log("shot %s", arg); Pump(3000); }
		else if (!strcmp(line, "log")) Log("%s", arg);
		else if (!strcmp(line, "click")) {
			int id = Number(arg);
			HWND c = GetDlgItem(Dialog(), id);
			if (c) SendMessageA(c, BM_SETCHECK, 1, 0);
			SendMessageA(Dialog(), WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)c);
			Log("click %d: %08lX", id, (DWORD)c);
		} else if (!strcmp(line, "text")) {
			char* value = strchr(arg, ' ');
			if (value) *value++ = 0; else value = arg + strlen(arg);
			Log("text %s: %d", arg, SetDlgItemTextA(Dialog(), Number(arg), value));
		} else if (!strcmp(line, "select")) {
			char* index = strchr(arg, ' ');
			int id = Number(arg);
			HWND c = GetDlgItem(Dialog(), id);
			if (c) SendMessageA(c, CB_SETCURSEL, index ? Number(index + 1) : 0, 0);
			SendMessageA(Dialog(), WM_COMMAND, MAKEWPARAM(id, CBN_SELCHANGE), (LPARAM)c);
			Log("select %s", arg);
		} else if (!strcmp(line, "check")) {
			char* v = strchr(arg, ' ');
			Log("check %s: %ld", arg, (long)SendDlgItemMessageA(Dialog(), Number(arg), BM_SETCHECK, v ? Number(v + 1) : 1, 0));
		} else if (!strcmp(line, "radio")) {
			int first = 0, last = 0, id = 0;
			sscanf(arg, "%i %i %i", &first, &last, &id);
			BOOL done = CheckRadioButton(Dialog(), first, last, id);
			SendMessageA(Dialog(), WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)GetDlgItem(Dialog(), id));
			Log("radio %s: %d, checked %u", arg, done, IsDlgButtonChecked(Dialog(), id));
		} else if (!strcmp(line, "dlgcmd")) { PostMessageA(Dialog(), WM_COMMAND, Number(arg), 0); Log("dlgcmd %s", arg); }
		else if (!strcmp(line, "msg")) { char* w = strchr(arg, ' '); Log("msg %s: %ld", arg, (long)SendMessageA(Dialog(), Number(arg), w ? Number(w + 1) : 0, 0)); }
		else if (!strcmp(line, "read")) { char text[256]; ReadText(Number(arg), text, sizeof(text)); Log("read %s: %s", arg, text); }
		else if (!strcmp(line, "waittext")) {
			char* want = strchr(arg, ' ');
			if (want) *want++ = 0; else want = arg + strlen(arg);
			char text[256];
			DWORD start = timeGetTime();
			for (;;) {
				ReadText(Number(arg), text, sizeof(text));
				if (strstr(text, want) || timeGetTime() - start > 120000) break;
				Pump(250);
			}
			Log("waittext %s: %s", arg, text);
		}
		else if (!strcmp(line, "quit")) break;
		else Log("unknown command %s", line);
	}
	fclose(f);
	Log("done");
	return 0;
}
