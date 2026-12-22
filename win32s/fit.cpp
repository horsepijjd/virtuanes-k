// Keeps every dialog of the program usable on small screens (down to 320x240).
// A CBT hook sees each dialog when it is activated:
//   * a dialog that fits is only moved fully onto the screen;
//   * a resizable dialog (WS_THICKFRAME) that does not fit is sized to the screen, and its
//     minimum tracking size is limited to the screen;
//   * any other dialog that does not fit is made as large as the screen and gets scroll bars
//     that move its controls; moving the focus scrolls the focused control into view.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <map>

namespace {

struct Fitted {
	WNDPROC proc;
	int contentWidth, contentHeight;
	int x, y;          // scroll position
	bool scrolled;     // scroll bars in use
	bool sizable;
};

std::map<HWND, Fitted> fitted;
HHOOK hook = NULL;

void Screen(RECT& r)
{
	SetRect(&r, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
	RECT work;
	if (SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0) && work.right > work.left && work.bottom > work.top) r = work;
}

void UpdateBars(HWND w, Fitted& f)
{
	RECT c;
	GetClientRect(w, &c);
	int maxX = f.contentWidth - c.right, maxY = f.contentHeight - c.bottom;
	if (maxX < 0) maxX = 0;
	if (maxY < 0) maxY = 0;
	int x = f.x > maxX ? maxX : f.x, y = f.y > maxY ? maxY : f.y;
	if (x != f.x || y != f.y) { ScrollWindow(w, f.x - x, f.y - y, NULL, NULL); f.x = x; f.y = y; }
	SetScrollRange(w, SB_HORZ, 0, maxX, FALSE);
	SetScrollRange(w, SB_VERT, 0, maxY, FALSE);
	SetScrollPos(w, SB_HORZ, f.x, TRUE);
	SetScrollPos(w, SB_VERT, f.y, TRUE);
}

void ScrollTo(HWND w, Fitted& f, int x, int y)
{
	RECT c;
	GetClientRect(w, &c);
	int maxX = f.contentWidth - c.right, maxY = f.contentHeight - c.bottom;
	if (x > maxX) x = maxX;
	if (y > maxY) y = maxY;
	if (x < 0) x = 0;
	if (y < 0) y = 0;
	if (x == f.x && y == f.y) return;
	ScrollWindow(w, f.x - x, f.y - y, NULL, NULL);
	f.x = x;
	f.y = y;
	SetScrollPos(w, SB_HORZ, f.x, TRUE);
	SetScrollPos(w, SB_VERT, f.y, TRUE);
	UpdateWindow(w);
}

LRESULT CALLBACK DialogProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	std::map<HWND, Fitted>::iterator it = fitted.find(w);
	if (it == fitted.end()) return DefWindowProc(w, msg, wp, lp);
	Fitted& f = it->second;
	WNDPROC proc = f.proc;
	if (f.scrolled && (msg == WM_VSCROLL || msg == WM_HSCROLL) && !lp) {
		bool vertical = msg == WM_VSCROLL;
		RECT c;
		GetClientRect(w, &c);
		int pos = vertical ? f.y : f.x, page = vertical ? c.bottom : c.right, line = 16;
		switch (LOWORD(wp)) {
		case SB_LINEUP: pos -= line; break;
		case SB_LINEDOWN: pos += line; break;
		case SB_PAGEUP: pos -= page - line; break;
		case SB_PAGEDOWN: pos += page - line; break;
		case SB_TOP: pos = 0; break;
		case SB_BOTTOM: pos = vertical ? f.contentHeight : f.contentWidth; break;
		case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = (short)HIWORD(wp); break;
		default: return 0;
		}
		if (vertical) ScrollTo(w, f, f.x, pos); else ScrollTo(w, f, pos, f.y);
		return 0;
	}
	if (msg == WM_SIZE && f.scrolled) {
		LRESULT r = CallWindowProc(proc, w, msg, wp, lp);
		UpdateBars(w, f);
		return r;
	}
	if (msg == WM_GETMINMAXINFO && f.sizable) {
		LRESULT r = CallWindowProc(proc, w, msg, wp, lp);
		MINMAXINFO* mm = (MINMAXINFO*)lp;
		RECT s;
		Screen(s);
		if (mm->ptMinTrackSize.x > s.right - s.left) mm->ptMinTrackSize.x = s.right - s.left;
		if (mm->ptMinTrackSize.y > s.bottom - s.top) mm->ptMinTrackSize.y = s.bottom - s.top;
		return r;
	}
	if (msg == WM_NCDESTROY) {
		SetWindowLong(w, GWL_WNDPROC, (LONG)proc);
		fitted.erase(it);
		return CallWindowProc(proc, w, msg, wp, lp);
	}
	return CallWindowProc(proc, w, msg, wp, lp);
}

bool IsDialog(HWND w)
{
	char name[16];
	if (!GetClassNameA(w, name, sizeof(name))) return false;
	return !strcmp(name, "#32770");
}

void Fit(HWND w)
{
	if (fitted.find(w) != fitted.end() || !IsDialog(w) || (GetWindowLong(w, GWL_STYLE) & WS_CHILD)) return;
	RECT r, s;
	GetWindowRect(w, &r);
	Screen(s);
	int width = r.right - r.left, height = r.bottom - r.top;
	int sw = s.right - s.left, sh = s.bottom - s.top;
	if (width <= sw && height <= sh) {
		int x = r.left, y = r.top;
		if (x + width > s.right) x = s.right - width;
		if (y + height > s.bottom) y = s.bottom - height;
		if (x < s.left) x = s.left;
		if (y < s.top) y = s.top;
		if (x != r.left || y != r.top) SetWindowPos(w, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
		return;
	}
	Fitted f;
	RECT c;
	GetClientRect(w, &c);
	f.contentWidth = c.right;
	f.contentHeight = c.bottom;
	f.x = f.y = 0;
	f.sizable = (GetWindowLong(w, GWL_STYLE) & WS_THICKFRAME) != 0;
	f.scrolled = !f.sizable;
	f.proc = (WNDPROC)SetWindowLong(w, GWL_WNDPROC, (LONG)DialogProc);
	fitted[w] = f;
	SetWindowPos(w, NULL, s.left, s.top, width < sw ? width : sw, height < sh ? height : sh, SWP_NOZORDER | SWP_NOACTIVATE);
	if (f.scrolled) {
		Fitted& g = fitted[w];
		UpdateBars(w, g);
		UpdateBars(w, g);   // the bars themselves take room
	}
}

// Brings a control of a scrolled dialog into view when it receives the focus.
void Reveal(HWND control)
{
	for (HWND w = control ? GetParent(control) : NULL; w; w = GetParent(w)) {
		std::map<HWND, Fitted>::iterator it = fitted.find(w);
		if (it == fitted.end()) continue;
		if (!it->second.scrolled) return;
		RECT rc, client;
		GetWindowRect(control, &rc);
		POINT tl = { rc.left, rc.top }, br = { rc.right, rc.bottom };
		ScreenToClient(w, &tl);
		ScreenToClient(w, &br);
		GetClientRect(w, &client);
		Fitted& f = it->second;
		int x = f.x, y = f.y;
		if (tl.y < 0) y += tl.y - 4;
		else if (br.y > client.bottom) y += br.y - client.bottom + 4;
		if (tl.x < 0) x += tl.x - 4;
		else if (br.x > client.right) x += br.x - client.right + 4;
		ScrollTo(w, f, x, y);
		return;
	}
}

LRESULT CALLBACK CbtProc(int code, WPARAM wp, LPARAM lp)
{
	if (code == HCBT_ACTIVATE) Fit((HWND)wp);
	else if (code == HCBT_SETFOCUS && wp) {
		LRESULT r = CallNextHookEx(hook, code, wp, lp);
		Reveal((HWND)wp);
		return r;
	}
	return CallNextHookEx(hook, code, wp, lp);
}

}

void W32sFitDialogsInstall()
{
	if (!hook) hook = SetWindowsHookEx(WH_CBT, CbtProc, NULL, GetCurrentThreadId());
}

void W32sFitDialogsRemove()
{
	if (hook) { UnhookWindowsHookEx(hook); hook = NULL; }
}
