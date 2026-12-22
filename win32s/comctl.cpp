// Common controls for the Win32s / Windows NT 3.1 build, statically linked: Win32s 1.25a and
// NT 3.1 have no COMCTL32.DLL. Only what VirtuaNES-K uses is implemented:
//   W32sListView  report view: columns, items with subitems, single or multiple selection,
//                 state images (LVSIL_STATE), LVS_EX_CHECKBOXES/FULLROWSELECT/GRIDLINES,
//                 sorting, find, hit test, the usual notifications
//   W32sHeader    the list view's header (column clicks, sort images, dragging a divider)
//   W32sTrackbar  horizontal and vertical, ticks
//   W32sProgress, W32sUpDown (auto buddy, buddy int, arrow keys), W32sTab, W32sStatus
//   ImageList_*   masked images in device-dependent bitmaps
// The dialog templates name these classes (win32s/w32sres.cpp renames SysListView32 etc.), so a
// real COMCTL32.DLL loaded by Windows 95 can never collide with them.
// Win32s passes wParam through 16-bit USER: -1 arrives as 0xFFFF, hence Index().
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <string>
#include <vector>
#include <algorithm>

// Visual C++ 6.0 keeps a for statement's variables in the enclosing scope; this restores the
// standard scope (several case labels declare their own loop variables).
#if _MSC_VER <= 1200
#define for if (0) {} else for
#endif

extern "C" void W32sTrace(const char*, ...);

namespace {

HINSTANCE Module() { return GetModuleHandle(NULL); }

int Index(WPARAM w) { return (w == 0xFFFF || (int)w == -1) ? -1 : (int)w; }

LRESULT Notify(HWND control, NMHDR& header, UINT code)
{
	header.hwndFrom = control;
	header.idFrom = GetDlgCtrlID(control);
	header.code = code;
	return SendMessage(GetParent(control), WM_NOTIFY, header.idFrom, (LPARAM)&header);
}

HFONT DefaultFont() { return (HFONT)GetStockObject(ANSI_VAR_FONT); }

void FillColor(HDC dc, const RECT& r, int sysColor)
{
	HBRUSH b = CreateSolidBrush(GetSysColor(sysColor));
	FillRect(dc, &r, b);
	DeleteObject(b);
}

void Line(HDC dc, int x1, int y1, int x2, int y2, COLORREF color)
{
	HPEN pen = CreatePen(PS_SOLID, 1, color);
	HGDIOBJ old = SelectObject(dc, pen);
	MoveToEx(dc, x1, y1, NULL);
	LineTo(dc, x2, y2);
	SelectObject(dc, old);
	DeleteObject(pen);
}

// A raised (or, pressed, sunken) two-pixel 3D frame filled with the button face.
void Button3D(HDC dc, const RECT& r, bool pressed)
{
	FillColor(dc, r, COLOR_BTNFACE);
	COLORREF light = GetSysColor(COLOR_BTNHIGHLIGHT), shadow = GetSysColor(COLOR_BTNSHADOW), dark = GetSysColor(COLOR_WINDOWFRAME);
	if (pressed) {
		Line(dc, r.left, r.bottom - 1, r.left, r.top, shadow);
		Line(dc, r.left, r.top, r.right, r.top, shadow);
		return;
	}
	Line(dc, r.left, r.bottom - 1, r.left, r.top, light);
	Line(dc, r.left, r.top, r.right - 1, r.top, light);
	Line(dc, r.right - 1, r.top, r.right - 1, r.bottom - 1, dark);
	Line(dc, r.right - 1, r.bottom - 1, r.left - 1, r.bottom - 1, dark);
	Line(dc, r.right - 2, r.top + 1, r.right - 2, r.bottom - 2, shadow);
	Line(dc, r.right - 2, r.bottom - 2, r.left, r.bottom - 2, shadow);
}

void Sunken(HDC dc, const RECT& r)
{
	Line(dc, r.left, r.bottom - 1, r.left, r.top, GetSysColor(COLOR_BTNSHADOW));
	Line(dc, r.left, r.top, r.right - 1, r.top, GetSysColor(COLOR_BTNSHADOW));
	Line(dc, r.right - 1, r.top, r.right - 1, r.bottom - 1, GetSysColor(COLOR_BTNHIGHLIGHT));
	Line(dc, r.right - 1, r.bottom - 1, r.left - 1, r.bottom - 1, GetSysColor(COLOR_BTNHIGHLIGHT));
}

void* Data(HWND w) { return (void*)GetWindowLong(w, 0); }
void SetData(HWND w, void* p) { SetWindowLong(w, 0, (LONG)p); }

int FontHeight(HWND w, HFONT font)
{
	HDC dc = GetDC(w);
	HGDIOBJ old = SelectObject(dc, font ? font : DefaultFont());
	TEXTMETRIC tm;
	GetTextMetrics(dc, &tm);
	SelectObject(dc, old);
	ReleaseDC(w, dc);
	return tm.tmHeight;
}

}

// ---- image lists -------------------------------------------------------------------------------

struct _IMAGELIST {
	int cx, cy, count, capacity, grow;
	UINT flags;
	HBITMAP image, mask;
};

namespace {

bool Grow(HIMAGELIST il, int needed)
{
	if (needed <= il->capacity) return true;
	int capacity = il->capacity + (il->grow > 0 ? il->grow : 4);
	if (capacity < needed) capacity = needed;
	HDC screen = GetDC(NULL);
	HBITMAP image = CreateCompatibleBitmap(screen, capacity * il->cx, il->cy);
	HBITMAP mask = CreateBitmap(capacity * il->cx, il->cy, 1, 1, NULL);
	HDC to = CreateCompatibleDC(screen), from = CreateCompatibleDC(screen);
	ReleaseDC(NULL, screen);
	if (!image || !mask) {
		if (image) DeleteObject(image);
		if (mask) DeleteObject(mask);
		DeleteDC(to); DeleteDC(from);
		return false;
	}
	HGDIOBJ oldTo = SelectObject(to, image);
	PatBlt(to, 0, 0, capacity * il->cx, il->cy, BLACKNESS);
	if (il->image) {
		HGDIOBJ oldFrom = SelectObject(from, il->image);
		BitBlt(to, 0, 0, il->capacity * il->cx, il->cy, from, 0, 0, SRCCOPY);
		SelectObject(from, oldFrom);
	}
	SelectObject(to, mask);
	PatBlt(to, 0, 0, capacity * il->cx, il->cy, WHITENESS);
	if (il->mask) {
		HGDIOBJ oldFrom = SelectObject(from, il->mask);
		BitBlt(to, 0, 0, il->capacity * il->cx, il->cy, from, 0, 0, SRCCOPY);
		SelectObject(from, oldFrom);
	}
	SelectObject(to, oldTo);
	DeleteDC(to); DeleteDC(from);
	if (il->image) DeleteObject(il->image);
	if (il->mask) DeleteObject(il->mask);
	il->image = image;
	il->mask = mask;
	il->capacity = capacity;
	return true;
}

// Copies a bitmap strip into the list; pixels of color key become transparent.
int AddBitmap(HIMAGELIST il, HBITMAP bitmap, COLORREF key, bool useKey)
{
	BITMAP info;
	if (!GetObject(bitmap, sizeof(info), &info)) return -1;
	int images = info.bmWidth / il->cx;
	if (images <= 0) return -1;
	int first = il->count;
	if (!Grow(il, il->count + images)) return -1;
	HDC screen = GetDC(NULL);
	HDC src = CreateCompatibleDC(screen), dst = CreateCompatibleDC(screen), msk = CreateCompatibleDC(screen);
	ReleaseDC(NULL, screen);
	HGDIOBJ oldSrc = SelectObject(src, bitmap), oldDst = SelectObject(dst, il->image), oldMsk = SelectObject(msk, il->mask);
	int x = first * il->cx, w = images * il->cx;
	BitBlt(dst, x, 0, w, il->cy, src, 0, 0, SRCCOPY);
	if (useKey) {
		if (key == CLR_DEFAULT) key = GetPixel(src, 0, 0);
		COLORREF oldBk = SetBkColor(dst, key);
		BitBlt(msk, x, 0, w, il->cy, dst, x, 0, SRCCOPY);   // mask bits: 1 where the color key is
		SetBkColor(dst, oldBk);
		// black out the transparent pixels: dst = dst AND NOT mask
		COLORREF oldText = SetTextColor(dst, RGB(0, 0, 0));
		oldBk = SetBkColor(dst, RGB(255, 255, 255));
		BitBlt(dst, x, 0, w, il->cy, msk, x, 0, 0x00220326);
		SetTextColor(dst, oldText);
		SetBkColor(dst, oldBk);
	} else {
		PatBlt(msk, x, 0, w, il->cy, BLACKNESS);
	}
	SelectObject(src, oldSrc); SelectObject(dst, oldDst); SelectObject(msk, oldMsk);
	DeleteDC(src); DeleteDC(dst); DeleteDC(msk);
	il->count += images;
	return first;
}

}

extern "C" {

void WINAPI W32s_InitCommonControls(void);

HIMAGELIST WINAPI W32s_ImageList_Create(int cx, int cy, UINT flags, int initial, int grow)
{
	HIMAGELIST il = new _IMAGELIST;
	il->cx = cx; il->cy = cy; il->count = 0; il->capacity = 0; il->grow = grow; il->flags = flags;
	il->image = il->mask = NULL;
	if (!Grow(il, initial > 0 ? initial : 1)) { delete il; return NULL; }
	return il;
}

BOOL WINAPI W32s_ImageList_Destroy(HIMAGELIST il)
{
	if (!il) return FALSE;
	if (il->image) DeleteObject(il->image);
	if (il->mask) DeleteObject(il->mask);
	delete il;
	return TRUE;
}

int WINAPI W32s_ImageList_GetImageCount(HIMAGELIST il) { return il ? il->count : 0; }

HIMAGELIST WINAPI W32s_ImageList_LoadImageA(HINSTANCE instance, LPCSTR name, int cx, int grow, COLORREF key, UINT type, UINT)
{
	if (type != IMAGE_BITMAP) return NULL;
	HBITMAP bitmap = LoadBitmapA(instance, name);
	if (!bitmap) return NULL;
	BITMAP info;
	GetObject(bitmap, sizeof(info), &info);
	HIMAGELIST il = W32s_ImageList_Create(cx, info.bmHeight, ILC_MASK, info.bmWidth / cx, grow);
	if (il) AddBitmap(il, bitmap, key, key != CLR_NONE);
	DeleteObject(bitmap);
	return il;
}

// Draws the icon on black and on white: where the results differ the icon is transparent.
int WINAPI W32s_ImageList_ReplaceIcon(HIMAGELIST il, int index, HICON icon)
{
	if (!il || !icon) return -1;
	int size = GetSystemMetrics(SM_CXICON);
	HDC screen = GetDC(NULL);
	HDC a = CreateCompatibleDC(screen), b = CreateCompatibleDC(screen);
	HBITMAP black = CreateCompatibleBitmap(screen, size, size), white = CreateCompatibleBitmap(screen, size, size);
	HBITMAP small = CreateCompatibleBitmap(screen, il->cx, il->cy);
	ReleaseDC(NULL, screen);
	HGDIOBJ oldA = SelectObject(a, black), oldB = SelectObject(b, white);
	PatBlt(a, 0, 0, size, size, BLACKNESS);
	PatBlt(b, 0, 0, size, size, WHITENESS);
	DrawIcon(a, 0, 0, icon);
	DrawIcon(b, 0, 0, icon);
	BitBlt(b, 0, 0, size, size, a, 0, 0, SRCINVERT);   // b: white where transparent, black where opaque
	int at = index < 0 || index >= il->count ? il->count : index;
	bool append = at == il->count;
	if (append && !Grow(il, il->count + 1)) at = -1;
	if (at >= 0) {
		HDC dst = CreateCompatibleDC(a);
		HGDIOBJ oldDst = SelectObject(dst, il->image);
		SetStretchBltMode(dst, COLORONCOLOR);
		StretchBlt(dst, at * il->cx, 0, il->cx, il->cy, a, 0, 0, size, size, SRCCOPY);
		SelectObject(dst, il->mask);
		SetStretchBltMode(dst, BLACKONWHITE);
		COLORREF oldBk = SetBkColor(b, RGB(255, 255, 255));
		StretchBlt(dst, at * il->cx, 0, il->cx, il->cy, b, 0, 0, size, size, SRCCOPY);
		SetBkColor(b, oldBk);
		SelectObject(dst, oldDst);
		DeleteDC(dst);
		if (append) il->count++;
	}
	SelectObject(a, oldA); SelectObject(b, oldB);
	DeleteDC(a); DeleteDC(b);
	DeleteObject(black); DeleteObject(white); DeleteObject(small);
	return at;
}

BOOL WINAPI W32s_ImageList_Draw(HIMAGELIST il, int i, HDC dc, int x, int y, UINT)
{
	if (!il || i < 0 || i >= il->count) return FALSE;
	HDC src = CreateCompatibleDC(dc);
	HGDIOBJ old = SelectObject(src, il->mask);
	COLORREF oldText = SetTextColor(dc, RGB(0, 0, 0)), oldBk = SetBkColor(dc, RGB(255, 255, 255));
	BitBlt(dc, x, y, il->cx, il->cy, src, i * il->cx, 0, SRCAND);
	SelectObject(src, il->image);
	BitBlt(dc, x, y, il->cx, il->cy, src, i * il->cx, 0, SRCPAINT);
	SetTextColor(dc, oldText); SetBkColor(dc, oldBk);
	SelectObject(src, old);
	DeleteDC(src);
	return TRUE;
}

}

// ---- list view and header ----------------------------------------------------------------------

namespace {

struct Column {
	std::string text;
	int width, format, image;
};

struct Item {
	std::vector<std::string> text;
	LPARAM param;
	UINT state;
	int image;
};

struct ListView {
	HWND window, header;
	DWORD style, ex;
	std::vector<Column> columns;
	std::vector<Item*> items;
	HFONT font;
	int top, scrollX, focus, anchor, rowHeight, headerHeight;
	HIMAGELIST small, state, headerImages;
	bool redraw, focused;
	int sizing, sizingStart, sizingWidth;   // header divider drag
	int pressed;                            // header button held down
};

ListView* LV(HWND w) { return (ListView*)Data(w); }

int Visible(ListView* lv)
{
	RECT r;
	GetClientRect(lv->window, &r);
	int h = r.bottom - lv->headerHeight;
	return h > 0 ? h / lv->rowHeight : 0;
}

int TotalWidth(ListView* lv)
{
	int w = 0;
	for (size_t i = 0; i < lv->columns.size(); ++i) w += lv->columns[i].width;
	return w;
}

void Layout(ListView* lv)
{
	lv->rowHeight = FontHeight(lv->window, lv->font) + 3;
	int imageHeight = 0;
	if (lv->state) imageHeight = lv->state->cy;
	if (lv->small && lv->small->cy > imageHeight) imageHeight = lv->small->cy;
	if ((lv->ex & LVS_EX_CHECKBOXES) && imageHeight < 13) imageHeight = 13;
	if (lv->rowHeight < imageHeight + 1) lv->rowHeight = imageHeight + 1;
	lv->headerHeight = (lv->style & LVS_NOCOLUMNHEADER) ? 0 : FontHeight(lv->window, lv->font) + 6;
	RECT r;
	GetClientRect(lv->window, &r);
	if (lv->header) {
		MoveWindow(lv->header, -lv->scrollX, 0, max(TotalWidth(lv) + r.right + lv->scrollX, r.right + lv->scrollX), lv->headerHeight, TRUE);
		ShowWindow(lv->header, lv->headerHeight ? SW_SHOWNA : SW_HIDE);
	}
	int count = (int)lv->items.size(), page = Visible(lv);
	if (lv->top > count - page) lv->top = count - page;
	if (lv->top < 0) lv->top = 0;
	SetScrollRange(lv->window, SB_VERT, 0, count > page ? count - page : 0, FALSE);
	SetScrollPos(lv->window, SB_VERT, lv->top, lv->redraw);
	int width = TotalWidth(lv), extra = width - r.right;
	if (lv->scrollX > (extra > 0 ? extra : 0)) lv->scrollX = extra > 0 ? extra : 0;
	SetScrollRange(lv->window, SB_HORZ, 0, extra > 0 ? extra : 0, FALSE);
	SetScrollPos(lv->window, SB_HORZ, lv->scrollX, lv->redraw);
}

void Invalidate(ListView* lv)
{
	if (!lv->redraw) return;
	InvalidateRect(lv->window, NULL, TRUE);
	if (lv->header) InvalidateRect(lv->header, NULL, TRUE);
}

void Changed(ListView* lv, int item, UINT oldState, UINT newState)
{
	NMLISTVIEW nm;
	ZeroMemory(&nm, sizeof(nm));
	nm.iItem = item;
	nm.uOldState = oldState;
	nm.uNewState = newState;
	nm.uChanged = LVIF_STATE;
	nm.lParam = item >= 0 && item < (int)lv->items.size() ? lv->items[item]->param : 0;
	Notify(lv->window, nm.hdr, LVN_ITEMCHANGED);
}

void SetState(ListView* lv, int item, UINT state, UINT mask)
{
	if (item < 0 || item >= (int)lv->items.size()) return;
	if ((mask & LVIS_SELECTED) && (state & LVIS_SELECTED) && (lv->style & LVS_SINGLESEL)) {
		for (int other = 0; other < (int)lv->items.size(); ++other) {
			if (other != item && (lv->items[other]->state & LVIS_SELECTED)) {
				UINT before = lv->items[other]->state;
				lv->items[other]->state &= ~LVIS_SELECTED;
				Changed(lv, other, before, lv->items[other]->state);
			}
		}
	}
	if ((mask & LVIS_FOCUSED) && (state & LVIS_FOCUSED)) {
		if (lv->focus >= 0 && lv->focus < (int)lv->items.size() && lv->focus != item) lv->items[lv->focus]->state &= ~LVIS_FOCUSED;
		lv->focus = item;
	}
	Item* it = lv->items[item];
	UINT before = it->state;
	it->state = (it->state & ~mask) | (state & mask);
	if (it->state != before) Changed(lv, item, before, it->state);
	Invalidate(lv);
}

void EnsureVisible(ListView* lv, int item)
{
	int page = Visible(lv);
	if (item < lv->top) lv->top = item;
	else if (page > 0 && item >= lv->top + page) lv->top = item - page + 1;
	Layout(lv);
	Invalidate(lv);
}

int StateImage(ListView* lv, Item* it) { (void)lv; return (int)((it->state & LVIS_STATEIMAGEMASK) >> 12); }

void DrawCheck(HDC dc, int x, int y, bool checked)
{
	RECT box = { x, y, x + 13, y + 13 };
	FillColor(dc, box, COLOR_WINDOW);
	HBRUSH frame = CreateSolidBrush(GetSysColor(COLOR_WINDOWTEXT));
	FrameRect(dc, &box, frame);
	DeleteObject(frame);
	if (checked) {
		COLORREF c = GetSysColor(COLOR_WINDOWTEXT);
		for (int i = 0; i < 2; ++i) {
			Line(dc, x + 3, y + 6 + i, x + 5, y + 8 + i, c);
			Line(dc, x + 5, y + 8 + i, x + 10, y + 3 + i, c);
		}
	}
}

void Paint(ListView* lv)
{
	PAINTSTRUCT ps;
	HDC dc = BeginPaint(lv->window, &ps);
	RECT client;
	GetClientRect(lv->window, &client);
	HGDIOBJ oldFont = SelectObject(dc, lv->font ? lv->font : DefaultFont());
	SetBkMode(dc, TRANSPARENT);
	int y = lv->headerHeight;
	int count = (int)lv->items.size();
	COLORREF grid = GetSysColor(COLOR_BTNFACE);
	for (int row = lv->top; row < count && y < client.bottom; ++row, y += lv->rowHeight) {
		Item* it = lv->items[row];
		RECT r = { 0, y, client.right, y + lv->rowHeight };
		bool selected = (it->state & LVIS_SELECTED) && (lv->focused || (lv->style & LVS_SHOWSELALWAYS));
		FillColor(dc, r, selected ? (lv->focused ? COLOR_HIGHLIGHT : COLOR_BTNFACE) : COLOR_WINDOW);
		SetTextColor(dc, GetSysColor(selected && lv->focused ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
		int x = -lv->scrollX;
		for (size_t c = 0; c < lv->columns.size(); ++c) {
			const Column& col = lv->columns[c];
			RECT cell = { x, y, x + col.width, y + lv->rowHeight };
			int left = cell.left + 2;
			if (c == 0) {
				int si = StateImage(lv, it);
				if (lv->ex & LVS_EX_CHECKBOXES) {
					DrawCheck(dc, left, y + (lv->rowHeight - 13) / 2, si == 2);
					left += 15;
				} else if (lv->state && si > 0) {
					W32s_ImageList_Draw(lv->state, si - 1, dc, left, y + (lv->rowHeight - lv->state->cy) / 2, 0);
					left += lv->state->cx + 2;
				}
				if (lv->small && it->image >= 0) {
					W32s_ImageList_Draw(lv->small, it->image, dc, left, y + (lv->rowHeight - lv->small->cy) / 2, 0);
					left += lv->small->cx + 2;
				}
			}
			if (c < it->text.size() && !it->text[c].empty()) {
				RECT t = { left, y, cell.right - 3, y + lv->rowHeight };
				UINT align = (col.format & LVCFMT_JUSTIFYMASK) == LVCFMT_RIGHT ? DT_RIGHT : (col.format & LVCFMT_JUSTIFYMASK) == LVCFMT_CENTER ? DT_CENTER : DT_LEFT;
				DrawText(dc, it->text[c].c_str(), -1, &t, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
			}
			x += col.width;
			if (lv->ex & LVS_EX_GRIDLINES) Line(dc, x - 1, y, x - 1, y + lv->rowHeight, grid);
		}
		if (lv->ex & LVS_EX_GRIDLINES) Line(dc, 0, y + lv->rowHeight - 1, client.right, y + lv->rowHeight - 1, grid);
		if (lv->focused && row == lv->focus) {
			RECT f = { 0, y, (x < client.right ? x : client.right), y + lv->rowHeight };
			DrawFocusRect(dc, &f);
		}
	}
	if (y < client.bottom) {
		RECT rest = { 0, y, client.right, client.bottom };
		FillColor(dc, rest, COLOR_WINDOW);
	}
	SelectObject(dc, oldFont);
	EndPaint(lv->window, &ps);
}

int HitTest(ListView* lv, POINT pt, UINT* flags, int* subItem)
{
	*flags = LVHT_NOWHERE;
	if (subItem) *subItem = 0;
	RECT client;
	GetClientRect(lv->window, &client);
	if (pt.y < lv->headerHeight || pt.x < 0 || pt.x >= client.right || pt.y >= client.bottom) return -1;
	int row = lv->top + (pt.y - lv->headerHeight) / lv->rowHeight;
	if (row < 0 || row >= (int)lv->items.size()) return -1;
	int x = pt.x + lv->scrollX;
	int left = 0, column = 0;
	for (size_t c = 0; c < lv->columns.size(); ++c) {
		if (x < left + lv->columns[c].width) { column = (int)c; break; }
		left += lv->columns[c].width;
		column = (int)c + 1;
	}
	if (subItem) *subItem = column;
	if (column >= (int)lv->columns.size()) { *flags = LVHT_NOWHERE; return -1; }
	Item* it = lv->items[row];
	int stateWidth = (lv->ex & LVS_EX_CHECKBOXES) ? 15 : (lv->state && StateImage(lv, it) > 0 ? lv->state->cx + 2 : 0);
	if (column == 0 && stateWidth && x >= 2 && x < 2 + stateWidth) *flags = LVHT_ONITEMSTATEICON;
	else if (column == 0 && lv->small && it->image >= 0 && x >= 2 + stateWidth && x < 4 + stateWidth + lv->small->cx) *flags = LVHT_ONITEMICON;
	else *flags = LVHT_ONITEMLABEL;
	return row;
}

void Select(ListView* lv, int item, bool extend, bool toggle)
{
	if (item < 0 || item >= (int)lv->items.size()) return;
	if (!(lv->style & LVS_SINGLESEL) && (extend || toggle)) {
		if (toggle) SetState(lv, item, lv->items[item]->state ^ LVIS_SELECTED, LVIS_SELECTED);
		else {
			int a = lv->anchor < 0 ? item : lv->anchor, lo = min(a, item), hi = max(a, item);
			for (int i = 0; i < (int)lv->items.size(); ++i) SetState(lv, i, (i >= lo && i <= hi) ? LVIS_SELECTED : 0, LVIS_SELECTED);
		}
	} else {
		for (int i = 0; i < (int)lv->items.size(); ++i) if (i != item && (lv->items[i]->state & LVIS_SELECTED)) SetState(lv, i, 0, LVIS_SELECTED);
		SetState(lv, item, LVIS_SELECTED, LVIS_SELECTED);
		lv->anchor = item;
	}
	SetState(lv, item, LVIS_FOCUSED, LVIS_FOCUSED);
	EnsureVisible(lv, item);
}

void ToggleCheck(ListView* lv, int item)
{
	if (item < 0 || item >= (int)lv->items.size()) return;
	UINT si = (lv->items[item]->state & LVIS_STATEIMAGEMASK) >> 12;
	SetState(lv, item, INDEXTOSTATEIMAGEMASK(si == 2 ? 1 : 2), LVIS_STATEIMAGEMASK);
}

void SendItemNotify(ListView* lv, UINT code, int item, int sub, POINT pt)
{
	NMITEMACTIVATE nm;
	ZeroMemory(&nm, sizeof(nm));
	nm.iItem = item;
	nm.iSubItem = sub;
	nm.ptAction = pt;
	nm.lParam = item >= 0 && item < (int)lv->items.size() ? lv->items[item]->param : 0;
	Notify(lv->window, nm.hdr, code);
}

bool SetItem(ListView* lv, LVITEMA* in)
{
	if (in->iItem < 0 || in->iItem >= (int)lv->items.size()) return false;
	Item* it = lv->items[in->iItem];
	if (in->mask & LVIF_TEXT) {
		if (in->iSubItem < 0 || in->iSubItem > 255) return false;
		if ((int)it->text.size() <= in->iSubItem) it->text.resize(in->iSubItem + 1);
		it->text[in->iSubItem] = (in->pszText && in->pszText != LPSTR_TEXTCALLBACKA) ? in->pszText : "";
	}
	if (in->iSubItem == 0) {
		if (in->mask & LVIF_PARAM) it->param = in->lParam;
		if (in->mask & LVIF_IMAGE) it->image = in->iImage;
		if (in->mask & LVIF_STATE) SetState(lv, in->iItem, in->state, in->stateMask);
	}
	Invalidate(lv);
	return true;
}

bool GetItem(ListView* lv, LVITEMA* out)
{
	if (out->iItem < 0 || out->iItem >= (int)lv->items.size()) return false;
	Item* it = lv->items[out->iItem];
	if ((out->mask & LVIF_TEXT) && out->pszText && out->cchTextMax > 0) {
		const std::string empty;
		const std::string& t = out->iSubItem >= 0 && out->iSubItem < (int)it->text.size() ? it->text[out->iSubItem] : empty;
		lstrcpynA(out->pszText, t.c_str(), out->cchTextMax);
	}
	if (out->mask & LVIF_PARAM) out->lParam = it->param;
	if (out->mask & LVIF_IMAGE) out->iImage = it->image;
	if (out->mask & LVIF_STATE) out->state = it->state & out->stateMask;
	return true;
}

struct Sorter {
	PFNLVCOMPARE compare;
	LPARAM data;
	bool operator()(const Item* a, const Item* b) const { return compare(a->param, b->param, data) < 0; }
};

LRESULT CALLBACK HeaderProc(HWND w, UINT msg, WPARAM wp, LPARAM lp);

int ColumnAt(ListView* lv, int x, bool* divider)
{
	int left = 0;
	*divider = false;
	for (size_t c = 0; c < lv->columns.size(); ++c) {
		int right = left + lv->columns[c].width;
		if (x >= right - 3 && x <= right + 3) { *divider = true; return (int)c; }
		if (x >= left && x < right) return (int)c;
		left = right;
	}
	return -1;
}

LRESULT CALLBACK ListViewProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	ListView* lv = LV(w);
	if (msg == WM_NCCREATE) {
		lv = new ListView;
		lv->window = w;
		lv->style = ((CREATESTRUCT*)lp)->style;
		lv->ex = 0;
		lv->font = NULL;
		lv->top = lv->scrollX = 0;
		lv->focus = lv->anchor = -1;
		lv->small = lv->state = lv->headerImages = NULL;
		lv->redraw = true;
		lv->focused = false;
		lv->sizing = lv->pressed = -1;
		lv->header = NULL;
		lv->rowHeight = 16;
		lv->headerHeight = 0;
		SetData(w, lv);
		return DefWindowProc(w, msg, wp, lp);
	}
	if (!lv) return DefWindowProc(w, msg, wp, lp);
	switch (msg) {
	case WM_CREATE:
		lv->header = CreateWindow("W32sHeader", "", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, w, (HMENU)0, Module(), NULL);
		if (lv->header) SetData(lv->header, lv);
		ShowScrollBar(w, SB_BOTH, TRUE);
		Layout(lv);
		return 0;
	case WM_DESTROY:
		for (size_t i = 0; i < lv->items.size(); ++i) delete lv->items[i];
		lv->items.clear();
		return 0;
	case WM_NCDESTROY:
		SetData(w, NULL);
		delete lv;
		return DefWindowProc(w, msg, wp, lp);
	case WM_SETFONT:
		lv->font = (HFONT)wp;
		if (lv->header) SendMessage(lv->header, WM_SETFONT, wp, lp);
		Layout(lv);
		if (lp) Invalidate(lv);
		return 0;
	case WM_GETFONT:
		return (LRESULT)lv->font;
	case WM_SETREDRAW:
		lv->redraw = wp != 0;
		if (lv->redraw) { Layout(lv); Invalidate(lv); }
		return 0;
	case WM_SIZE:
		Layout(lv);
		Invalidate(lv);
		return 0;
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
		Paint(lv);
		return 0;
	case WM_SETFOCUS:
	case WM_KILLFOCUS: {
		lv->focused = msg == WM_SETFOCUS;
		if (lv->focused && lv->focus < 0 && !lv->items.empty()) lv->focus = 0;
		InvalidateRect(w, NULL, FALSE);
		NMHDR nm;
		Notify(w, nm, lv->focused ? NM_SETFOCUS : NM_KILLFOCUS);
		return 0;
	}
	case WM_GETDLGCODE:
		return DLGC_WANTARROWS | DLGC_WANTCHARS;
	case WM_VSCROLL: {
		int page = Visible(lv), top = lv->top;
		switch (LOWORD(wp)) {
		case SB_LINEUP: --top; break;
		case SB_LINEDOWN: ++top; break;
		case SB_PAGEUP: top -= page > 1 ? page - 1 : 1; break;
		case SB_PAGEDOWN: top += page > 1 ? page - 1 : 1; break;
		case SB_TOP: top = 0; break;
		case SB_BOTTOM: top = (int)lv->items.size(); break;
		case SB_THUMBTRACK: case SB_THUMBPOSITION: top = (short)HIWORD(wp); if (top < 0) top = LOWORD(wp) == SB_THUMBTRACK ? GetScrollPos(w, SB_VERT) : top; break;
		}
		if (top != lv->top) { lv->top = top; Layout(lv); InvalidateRect(w, NULL, FALSE); }
		return 0;
	}
	case WM_HSCROLL: {
		RECT r;
		GetClientRect(w, &r);
		int x = lv->scrollX;
		switch (LOWORD(wp)) {
		case SB_LINELEFT: x -= 16; break;
		case SB_LINERIGHT: x += 16; break;
		case SB_PAGELEFT: x -= r.right; break;
		case SB_PAGERIGHT: x += r.right; break;
		case SB_THUMBTRACK: case SB_THUMBPOSITION: x = (short)HIWORD(wp); break;
		}
		if (x < 0) x = 0;
		if (x != lv->scrollX) { lv->scrollX = x; Layout(lv); Invalidate(lv); }
		return 0;
	}
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
	case WM_RBUTTONDOWN: {
		SetFocus(w);
		POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
		UINT flags;
		int sub;
		int item = HitTest(lv, pt, &flags, &sub);
		if (msg == WM_LBUTTONDOWN && item >= 0 && (flags & LVHT_ONITEMSTATEICON) && (lv->ex & LVS_EX_CHECKBOXES)) ToggleCheck(lv, item);
		if (item >= 0) Select(lv, item, (wp & MK_SHIFT) != 0, (wp & MK_CONTROL) != 0);
		SendItemNotify(lv, msg == WM_RBUTTONDOWN ? NM_RCLICK : msg == WM_LBUTTONDBLCLK ? NM_DBLCLK : NM_CLICK, item, sub, pt);
		return 0;
	}
	case WM_KEYDOWN: {
		NMLVKEYDOWN kd;
		ZeroMemory(&kd, sizeof(kd));
		kd.wVKey = (WORD)wp;
		Notify(w, kd.hdr, LVN_KEYDOWN);
		int count = (int)lv->items.size(), page = Visible(lv), item = lv->focus;
		bool shift = GetKeyState(VK_SHIFT) < 0;
		switch (wp) {
		case VK_UP: item = item > 0 ? item - 1 : 0; break;
		case VK_DOWN: item = item < 0 ? 0 : item + 1; break;
		case VK_PRIOR: item -= page > 1 ? page - 1 : 1; break;
		case VK_NEXT: item = (item < 0 ? 0 : item) + (page > 1 ? page - 1 : 1); break;
		case VK_HOME: item = 0; break;
		case VK_END: item = count - 1; break;
		case VK_RETURN: { NMHDR nm; Notify(w, nm, NM_RETURN); return 0; }
		case VK_SPACE: if (lv->ex & LVS_EX_CHECKBOXES) ToggleCheck(lv, lv->focus); return 0;
		default: return 0;
		}
		if (count) {
			if (item >= count) item = count - 1;
			if (item < 0) item = 0;
			Select(lv, item, shift, false);
		}
		return 0;
	}
	case WM_CHAR:
		if (wp != ' ' && wp >= 32 && !lv->items.empty()) {
			// type-ahead on the first column
			char c = (char)CharUpper((LPSTR)(DWORD)(BYTE)wp);
			int count = (int)lv->items.size();
			for (int n = 1; n <= count; ++n) {
				int i = (lv->focus + n) % count;
				const std::string& t = lv->items[i]->text.empty() ? std::string() : lv->items[i]->text[0];
				if (!t.empty() && (char)CharUpper((LPSTR)(DWORD)(BYTE)t[0]) == c) { Select(lv, i, false, false); break; }
			}
		}
		return 0;

	case LVM_GETITEMCOUNT:
		return lv->items.size();
	case LVM_SETITEMCOUNT:
		lv->items.reserve(wp);
		return TRUE;
	case LVM_INSERTITEMA: {
		LVITEMA* in = (LVITEMA*)lp;
		if (in->iSubItem) return -1;
		int at = in->iItem < 0 || in->iItem > (int)lv->items.size() ? (int)lv->items.size() : in->iItem;
		Item* it = new Item;
		it->param = 0;
		it->state = (lv->ex & LVS_EX_CHECKBOXES) ? INDEXTOSTATEIMAGEMASK(1) : 0;
		it->image = -1;
		lv->items.insert(lv->items.begin() + at, it);
		if (lv->focus >= at) ++lv->focus;
		LVITEMA copy = *in;
		copy.iItem = at;
		UINT stateMask = copy.stateMask;
		copy.mask &= ~LVIF_STATE;
		SetItem(lv, &copy);
		if (in->mask & LVIF_STATE) { it->state = (it->state & ~stateMask) | (in->state & stateMask); if (in->state & LVIS_FOCUSED) lv->focus = at; }
		if (lv->redraw) { Layout(lv); InvalidateRect(w, NULL, FALSE); }
		return at;
	}
	case LVM_DELETEITEM: {
		int i = Index(wp);
		if (i < 0 || i >= (int)lv->items.size()) return FALSE;
		delete lv->items[i];
		lv->items.erase(lv->items.begin() + i);
		if (lv->focus == i) lv->focus = -1; else if (lv->focus > i) --lv->focus;
		Layout(lv);
		Invalidate(lv);
		return TRUE;
	}
	case LVM_DELETEALLITEMS:
		for (size_t i = 0; i < lv->items.size(); ++i) delete lv->items[i];
		lv->items.clear();
		lv->focus = lv->anchor = -1;
		lv->top = 0;
		Layout(lv);
		Invalidate(lv);
		return TRUE;
	case LVM_SETITEMA:
		return SetItem(lv, (LVITEMA*)lp);
	case LVM_GETITEMA:
		return GetItem(lv, (LVITEMA*)lp);
	case LVM_SETITEMTEXTA: {
		LVITEMA copy = *(LVITEMA*)lp;
		copy.iItem = Index(wp);
		copy.mask = LVIF_TEXT;
		return SetItem(lv, &copy);
	}
	case LVM_GETITEMTEXTA: {
		LVITEMA* out = (LVITEMA*)lp;
		LVITEMA copy = *out;
		copy.iItem = Index(wp);
		copy.mask = LVIF_TEXT;
		if (!GetItem(lv, &copy)) { if (out->pszText && out->cchTextMax) out->pszText[0] = 0; return 0; }
		return lstrlenA(out->pszText);
	}
	case LVM_SETITEMSTATE: {
		LVITEMA* in = (LVITEMA*)lp;
		int i = Index(wp);
		if (i < 0) { for (int all = 0; all < (int)lv->items.size(); ++all) SetState(lv, all, in->state, in->stateMask); }
		else SetState(lv, i, in->state, in->stateMask);
		return TRUE;
	}
	case LVM_GETITEMSTATE: {
		int i = Index(wp);
		if (i < 0 || i >= (int)lv->items.size()) return 0;
		return lv->items[i]->state & lp;
	}
	case LVM_GETNEXTITEM: {
		int start = Index(wp);
		for (int i = start + 1; i < (int)lv->items.size(); ++i) {
			UINT s = lv->items[i]->state;
			if ((lp & LVNI_SELECTED) && !(s & LVIS_SELECTED)) continue;
			if ((lp & LVNI_FOCUSED) && !(s & LVIS_FOCUSED) && i != lv->focus) continue;
			return i;
		}
		return -1;
	}
	case LVM_GETSELECTEDCOUNT: {
		int n = 0;
		for (size_t i = 0; i < lv->items.size(); ++i) if (lv->items[i]->state & LVIS_SELECTED) ++n;
		return n;
	}
	case LVM_ENSUREVISIBLE:
		EnsureVisible(lv, Index(wp));
		return TRUE;
	case LVM_GETTOPINDEX:
		return lv->top;
	case LVM_GETCOUNTPERPAGE:
		return Visible(lv);
	case LVM_REDRAWITEMS:
	case LVM_UPDATE:
		Invalidate(lv);
		return TRUE;
	case LVM_GETITEMRECT: {
		RECT* r = (RECT*)lp;
		int i = Index(wp);
		if (i < 0 || i >= (int)lv->items.size()) return FALSE;
		RECT client;
		GetClientRect(w, &client);
		r->top = lv->headerHeight + (i - lv->top) * lv->rowHeight;
		r->bottom = r->top + lv->rowHeight;
		r->left = -lv->scrollX;
		r->right = r->left + TotalWidth(lv);
		return TRUE;
	}
	case LVM_FINDITEMA: {
		LVFINDINFOA* find = (LVFINDINFOA*)lp;
		int start = Index(wp);
		for (int i = start + 1; i < (int)lv->items.size(); ++i) {
			Item* it = lv->items[i];
			if (find->flags & LVFI_PARAM) { if (it->param == find->lParam) return i; continue; }
			if ((find->flags & (LVFI_STRING | LVFI_PARTIAL)) && find->psz) {
				const char* t = it->text.empty() ? "" : it->text[0].c_str();
				int n = lstrlenA(find->psz);
				if (find->flags & LVFI_PARTIAL) { if (CompareStringA(LOCALE_USER_DEFAULT, NORM_IGNORECASE, t, min(n, lstrlenA(t)), find->psz, n) == CSTR_EQUAL && lstrlenA(t) >= n) return i; }
				else if (!lstrcmpiA(t, find->psz)) return i;
			}
		}
		return -1;
	}
	case LVM_HITTEST: {
		LVHITTESTINFO* info = (LVHITTESTINFO*)lp;
		info->iItem = HitTest(lv, info->pt, &info->flags, NULL);
		return info->iItem;
	}
	case LVM_SUBITEMHITTEST: {
		LVHITTESTINFO* info = (LVHITTESTINFO*)lp;
		info->iItem = HitTest(lv, info->pt, &info->flags, &info->iSubItem);
		return info->iItem;
	}
	case LVM_INSERTCOLUMNA: {
		LVCOLUMNA* in = (LVCOLUMNA*)lp;
		int at = Index(wp);
		if (at < 0 || at > (int)lv->columns.size()) at = (int)lv->columns.size();
		Column col;
		col.text = (in->mask & LVCF_TEXT) && in->pszText ? in->pszText : "";
		col.width = (in->mask & LVCF_WIDTH) ? in->cx : 60;
		col.format = (in->mask & LVCF_FMT) ? in->fmt : LVCFMT_LEFT;
		col.image = -1;
		lv->columns.insert(lv->columns.begin() + at, col);
		Layout(lv);
		Invalidate(lv);
		return at;
	}
	case LVM_DELETECOLUMN: {
		int i = Index(wp);
		if (i < 0 || i >= (int)lv->columns.size()) return FALSE;
		lv->columns.erase(lv->columns.begin() + i);
		for (size_t n = 0; n < lv->items.size(); ++n)
			if ((int)lv->items[n]->text.size() > i) lv->items[n]->text.erase(lv->items[n]->text.begin() + i);
		Layout(lv);
		Invalidate(lv);
		return TRUE;
	}
	case LVM_SETCOLUMNA: case LVM_GETCOLUMNA: {
		int i = Index(wp);
		if (i < 0 || i >= (int)lv->columns.size()) return FALSE;
		LVCOLUMNA* c = (LVCOLUMNA*)lp;
		Column& col = lv->columns[i];
		if (msg == LVM_SETCOLUMNA) {
			if ((c->mask & LVCF_TEXT) && c->pszText) col.text = c->pszText;
			if (c->mask & LVCF_WIDTH) col.width = c->cx;
			if (c->mask & LVCF_FMT) col.format = c->fmt;
			Layout(lv);
			Invalidate(lv);
		} else {
			if ((c->mask & LVCF_TEXT) && c->pszText && c->cchTextMax > 0) lstrcpynA(c->pszText, col.text.c_str(), c->cchTextMax);
			if (c->mask & LVCF_WIDTH) c->cx = col.width;
			if (c->mask & LVCF_FMT) c->fmt = col.format;
			if (c->mask & LVCF_SUBITEM) c->iSubItem = i;
		}
		return TRUE;
	}
	case LVM_GETCOLUMNWIDTH: {
		int i = Index(wp);
		return i >= 0 && i < (int)lv->columns.size() ? lv->columns[i].width : 0;
	}
	case LVM_SETCOLUMNWIDTH: {
		int i = Index(wp);
		if (i < 0 || i >= (int)lv->columns.size()) return FALSE;
		int width = (short)LOWORD(lp);
		if (width < 0) {
			HDC dc = GetDC(w);
			HGDIOBJ old = SelectObject(dc, lv->font ? lv->font : DefaultFont());
			SIZE s;
			width = 0;
			if (width == LVSCW_AUTOSIZE_USEHEADER || (short)LOWORD(lp) == LVSCW_AUTOSIZE_USEHEADER) {
				GetTextExtentPoint(dc, lv->columns[i].text.c_str(), (int)lv->columns[i].text.size(), &s);
				width = s.cx + 12;
			}
			for (size_t n = 0; n < lv->items.size(); ++n) {
				if ((int)lv->items[n]->text.size() <= i) continue;
				const std::string& t = lv->items[n]->text[i];
				GetTextExtentPoint(dc, t.c_str(), (int)t.size(), &s);
				if (s.cx + 8 > width) width = s.cx + 8;
			}
			SelectObject(dc, old);
			ReleaseDC(w, dc);
		}
		lv->columns[i].width = width;
		Layout(lv);
		Invalidate(lv);
		return TRUE;
	}
	case LVM_GETCOLUMNORDERARRAY: {
		int* order = (int*)lp;
		for (int i = 0; i < (int)wp && i < (int)lv->columns.size(); ++i) order[i] = i;
		return TRUE;
	}
	case LVM_SETCOLUMNORDERARRAY:
		return TRUE;
	case LVM_GETHEADER:
		return (LRESULT)lv->header;
	case LVM_SETEXTENDEDLISTVIEWSTYLE: {
		DWORD old = lv->ex, mask = wp ? (DWORD)wp : 0xFFFFFFFF;
		lv->ex = (lv->ex & ~mask) | ((DWORD)lp & mask);
		if ((lv->ex & LVS_EX_CHECKBOXES) && !(old & LVS_EX_CHECKBOXES))
			for (size_t i = 0; i < lv->items.size(); ++i)
				if (!(lv->items[i]->state & LVIS_STATEIMAGEMASK)) lv->items[i]->state |= INDEXTOSTATEIMAGEMASK(1);
		Layout(lv);
		Invalidate(lv);
		return old;
	}
	case LVM_GETEXTENDEDLISTVIEWSTYLE:
		return lv->ex;
	case LVM_SETIMAGELIST: {
		HIMAGELIST old;
		if (wp == LVSIL_STATE) { old = lv->state; lv->state = (HIMAGELIST)lp; }
		else { old = lv->small; lv->small = (HIMAGELIST)lp; }
		Layout(lv);
		Invalidate(lv);
		return (LRESULT)old;
	}
	case LVM_GETIMAGELIST:
		return (LRESULT)(wp == LVSIL_STATE ? lv->state : lv->small);
	case LVM_SORTITEMS: {
		Sorter sorter;
		sorter.compare = (PFNLVCOMPARE)lp;
		sorter.data = (LPARAM)wp;
		Item* focused = lv->focus >= 0 && lv->focus < (int)lv->items.size() ? lv->items[lv->focus] : NULL;
		std::stable_sort(lv->items.begin(), lv->items.end(), sorter);
		if (focused) lv->focus = (int)(std::find(lv->items.begin(), lv->items.end(), focused) - lv->items.begin());
		Invalidate(lv);
		return TRUE;
	}
	case LVM_SETBKCOLOR: case LVM_SETTEXTCOLOR: case LVM_SETTEXTBKCOLOR:
		return TRUE;
	case LVM_SCROLL:
		lv->top += lv->rowHeight ? (int)lp / lv->rowHeight : 0;
		lv->scrollX += (int)wp;
		Layout(lv);
		Invalidate(lv);
		return TRUE;
	}
	return DefWindowProc(w, msg, wp, lp);
}

void PaintHeader(HWND w, ListView* lv)
{
	PAINTSTRUCT ps;
	HDC dc = BeginPaint(w, &ps);
	RECT client;
	GetClientRect(w, &client);
	HGDIOBJ oldFont = SelectObject(dc, lv->font ? lv->font : DefaultFont());
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
	int x = 0;
	for (size_t c = 0; c < lv->columns.size(); ++c) {
		const Column& col = lv->columns[c];
		RECT r = { x, 0, x + col.width, client.bottom };
		Button3D(dc, r, lv->pressed == (int)c);
		RECT t = { r.left + 4, r.top, r.right - 4, r.bottom };
		bool image = (col.format & HDF_IMAGE) && col.image >= 0 && lv->headerImages;
		if (image) {
			int iy = (client.bottom - lv->headerImages->cy) / 2;
			if (col.format & HDF_BITMAP_ON_RIGHT) {
				t.right -= lv->headerImages->cx + 2;
				if (t.right > t.left) W32s_ImageList_Draw(lv->headerImages, col.image, dc, t.right + 2, iy, 0);
			} else {
				W32s_ImageList_Draw(lv->headerImages, col.image, dc, t.left, iy, 0);
				t.left += lv->headerImages->cx + 2;
			}
		}
		UINT align = (col.format & HDF_JUSTIFYMASK) == HDF_RIGHT ? DT_RIGHT : (col.format & HDF_JUSTIFYMASK) == HDF_CENTER ? DT_CENTER : DT_LEFT;
		DrawText(dc, col.text.c_str(), -1, &t, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
		x += col.width;
	}
	if (x < client.right) {
		RECT rest = { x, 0, client.right, client.bottom };
		Button3D(dc, rest, false);
	}
	SelectObject(dc, oldFont);
	EndPaint(w, &ps);
}

LRESULT CALLBACK HeaderProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	ListView* lv = LV(w);
	if (!lv || msg == WM_NCCREATE || msg == WM_NCDESTROY) return DefWindowProc(w, msg, wp, lp);
	switch (msg) {
	case WM_PAINT:
		PaintHeader(w, lv);
		return 0;
	case WM_ERASEBKGND:
		return 1;
	case WM_SETFONT:
		return 0;
	case WM_SETCURSOR: {
		POINT pt;
		GetCursorPos(&pt);
		ScreenToClient(w, &pt);
		bool divider;
		ColumnAt(lv, pt.x, &divider);
		if (divider) { SetCursor(LoadCursor(NULL, IDC_SIZEWE)); return TRUE; }
		break;
	}
	case WM_LBUTTONDOWN: {
		bool divider;
		int c = ColumnAt(lv, (short)LOWORD(lp), &divider);
		if (c < 0) return 0;
		SetCapture(w);
		if (divider) { lv->sizing = c; lv->sizingStart = (short)LOWORD(lp); lv->sizingWidth = lv->columns[c].width; }
		else if (!(lv->style & LVS_NOSORTHEADER)) { lv->pressed = c; InvalidateRect(w, NULL, FALSE); }
		return 0;
	}
	case WM_MOUSEMOVE:
		if (lv->sizing >= 0) {
			int width = lv->sizingWidth + (short)LOWORD(lp) - lv->sizingStart;
			lv->columns[lv->sizing].width = width < 0 ? 0 : width;
			Layout(lv);
			Invalidate(lv);
		}
		return 0;
	case WM_LBUTTONUP: {
		ReleaseCapture();
		if (lv->sizing >= 0) { lv->sizing = -1; return 0; }
		int c = lv->pressed;
		lv->pressed = -1;
		InvalidateRect(w, NULL, FALSE);
		bool divider;
		if (c >= 0 && ColumnAt(lv, (short)LOWORD(lp), &divider) == c) {
			NMLISTVIEW nm;
			ZeroMemory(&nm, sizeof(nm));
			nm.iItem = -1;
			nm.iSubItem = c;
			Notify(lv->window, nm.hdr, LVN_COLUMNCLICK);
		}
		return 0;
	}
	case HDM_GETITEMCOUNT:
		return lv->columns.size();
	case HDM_SETIMAGELIST: {
		HIMAGELIST old = lv->headerImages;
		lv->headerImages = (HIMAGELIST)lp;
		InvalidateRect(w, NULL, FALSE);
		return (LRESULT)old;
	}
	case HDM_GETIMAGELIST:
		return (LRESULT)lv->headerImages;
	case HDM_SETITEMA: case HDM_GETITEMA: {
		int i = Index(wp);
		if (i < 0 || i >= (int)lv->columns.size()) return FALSE;
		HDITEMA* h = (HDITEMA*)lp;
		Column& col = lv->columns[i];
		if (msg == HDM_SETITEMA) {
			if (h->mask & HDI_FORMAT) col.format = h->fmt;
			if (h->mask & HDI_IMAGE) col.image = h->iImage;
			if (h->mask & HDI_WIDTH) col.width = h->cxy;
			if ((h->mask & HDI_TEXT) && h->pszText) col.text = h->pszText;
			Layout(lv);
			Invalidate(lv);
		} else {
			if (h->mask & HDI_FORMAT) h->fmt = col.format;
			if (h->mask & HDI_IMAGE) h->iImage = col.image;
			if (h->mask & HDI_WIDTH) h->cxy = col.width;
			if ((h->mask & HDI_TEXT) && h->pszText && h->cchTextMax > 0) lstrcpynA(h->pszText, col.text.c_str(), h->cchTextMax);
		}
		return TRUE;
	}
	}
	return DefWindowProc(w, msg, wp, lp);
}

// ---- trackbar ----------------------------------------------------------------------------------

struct Trackbar {
	int low, high, pos, page, line, frequency;
	bool dragging, focused;
	DWORD style;
};

bool Vertical(Trackbar* t) { return (t->style & TBS_VERT) != 0; }

void TrackRects(HWND w, Trackbar* t, RECT& channel, RECT& thumb)
{
	RECT r;
	GetClientRect(w, &r);
	int range = t->high > t->low ? t->high - t->low : 1;
	if (!Vertical(t)) {
		int mid = (r.bottom) / 2;
		if (t->style & TBS_TOP) mid += 3;
		else if (!(t->style & TBS_BOTH) && !(t->style & TBS_NOTICKS)) mid -= 3;
		SetRect(&channel, r.left + 6, mid - 2, r.right - 6, mid + 2);
		int x = channel.left + (int)((long)(channel.right - channel.left) * (t->pos - t->low) / range);
		SetRect(&thumb, x - 5, mid - 9, x + 5, mid + 9);
	} else {
		int mid = (r.right) / 2;
		if (t->style & TBS_LEFT) mid += 3;
		else if (!(t->style & TBS_BOTH) && !(t->style & TBS_NOTICKS)) mid -= 3;
		SetRect(&channel, mid - 2, r.top + 6, mid + 2, r.bottom - 6);
		int y = channel.top + (int)((long)(channel.bottom - channel.top) * (t->pos - t->low) / range);
		SetRect(&thumb, mid - 9, y - 5, mid + 9, y + 5);
	}
}

void TrackNotify(HWND w, Trackbar* t, int code)
{
	SendMessage(GetParent(w), Vertical(t) ? WM_VSCROLL : WM_HSCROLL, MAKEWPARAM(code, t->pos), (LPARAM)w);
}

void TrackSet(HWND w, Trackbar* t, int pos, int code)
{
	if (pos < t->low) pos = t->low;
	if (pos > t->high) pos = t->high;
	if (pos != t->pos) { t->pos = pos; InvalidateRect(w, NULL, TRUE); }
	if (code >= 0) TrackNotify(w, t, code);
}

int TrackFromPoint(HWND w, Trackbar* t, POINT pt)
{
	RECT channel, thumb;
	TrackRects(w, t, channel, thumb);
	int length = Vertical(t) ? channel.bottom - channel.top : channel.right - channel.left;
	int offset = Vertical(t) ? pt.y - channel.top : pt.x - channel.left;
	if (length <= 0) return t->low;
	return t->low + (int)(((long)offset * (t->high - t->low) + length / 2) / length);
}

LRESULT CALLBACK TrackbarProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	Trackbar* t = (Trackbar*)Data(w);
	if (msg == WM_NCCREATE) {
		t = new Trackbar;
		t->low = 0; t->high = 100; t->pos = 0; t->page = 20; t->line = 1; t->frequency = 1;
		t->dragging = t->focused = false;
		t->style = ((CREATESTRUCT*)lp)->style;
		SetData(w, t);
		return DefWindowProc(w, msg, wp, lp);
	}
	if (!t) return DefWindowProc(w, msg, wp, lp);
	switch (msg) {
	case WM_NCDESTROY:
		SetData(w, NULL);
		delete t;
		break;
	case WM_GETDLGCODE:
		return DLGC_WANTARROWS;
	case WM_SETFOCUS: case WM_KILLFOCUS:
		t->focused = msg == WM_SETFOCUS;
		InvalidateRect(w, NULL, TRUE);
		return 0;
	case WM_ERASEBKGND: {
		RECT r;
		GetClientRect(w, &r);
		HBRUSH brush = (HBRUSH)SendMessage(GetParent(w), WM_CTLCOLORSTATIC, wp, (LPARAM)w);
		if (!brush) brush = (HBRUSH)(COLOR_BTNFACE + 1);
		FillRect((HDC)wp, &r, brush);
		return 1;
	}
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(w, &ps);
		RECT channel, thumb, r;
		GetClientRect(w, &r);
		TrackRects(w, t, channel, thumb);
		FillColor(dc, channel, COLOR_WINDOW);
		Sunken(dc, channel);
		if (!(t->style & TBS_NOTICKS) && (t->style & TBS_AUTOTICKS) && t->frequency > 0 && t->high > t->low) {
			COLORREF c = GetSysColor(COLOR_WINDOWFRAME);
			for (int v = t->low; v <= t->high; v += t->frequency) {
				int length = Vertical(t) ? channel.bottom - channel.top : channel.right - channel.left;
				int at = (int)((long)length * (v - t->low) / (t->high - t->low));
				if (!Vertical(t)) {
					int x = channel.left + at;
					if ((t->style & TBS_BOTH) || (t->style & TBS_TOP)) Line(dc, x, thumb.top - 4, x, thumb.top - 1, c);
					if ((t->style & TBS_BOTH) || !(t->style & TBS_TOP)) Line(dc, x, thumb.bottom + 1, x, thumb.bottom + 4, c);
				} else {
					int y = channel.top + at;
					if ((t->style & TBS_BOTH) || (t->style & TBS_LEFT)) Line(dc, thumb.left - 4, y, thumb.left - 1, y, c);
					if ((t->style & TBS_BOTH) || !(t->style & TBS_LEFT)) Line(dc, thumb.right + 1, y, thumb.right + 4, y, c);
				}
			}
		}
		Button3D(dc, thumb, false);
		if (t->focused) { RECT f = r; InflateRect(&f, -1, -1); DrawFocusRect(dc, &f); }
		EndPaint(w, &ps);
		return 0;
	}
	case WM_LBUTTONDOWN: {
		SetFocus(w);
		POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
		RECT channel, thumb;
		TrackRects(w, t, channel, thumb);
		if (PtInRect(&thumb, pt)) { t->dragging = true; SetCapture(w); return 0; }
		int target = TrackFromPoint(w, t, pt);
		if (target > t->pos) TrackSet(w, t, t->pos + t->page, TB_PAGEDOWN);
		else if (target < t->pos) TrackSet(w, t, t->pos - t->page, TB_PAGEUP);
		TrackNotify(w, t, TB_ENDTRACK);
		return 0;
	}
	case WM_MOUSEMOVE:
		if (t->dragging) {
			POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
			TrackSet(w, t, TrackFromPoint(w, t, pt), TB_THUMBTRACK);
		}
		return 0;
	case WM_LBUTTONUP:
		if (t->dragging) {
			t->dragging = false;
			ReleaseCapture();
			TrackNotify(w, t, TB_THUMBPOSITION);
			TrackNotify(w, t, TB_ENDTRACK);
		}
		return 0;
	case WM_KEYDOWN: {
		int code = -1, pos = t->pos;
		switch (wp) {
		case VK_LEFT: case VK_UP: pos -= t->line; code = TB_LINEUP; break;
		case VK_RIGHT: case VK_DOWN: pos += t->line; code = TB_LINEDOWN; break;
		case VK_PRIOR: pos -= t->page; code = TB_PAGEUP; break;
		case VK_NEXT: pos += t->page; code = TB_PAGEDOWN; break;
		case VK_HOME: pos = t->low; code = TB_TOP; break;
		case VK_END: pos = t->high; code = TB_BOTTOM; break;
		default: return 0;
		}
		TrackSet(w, t, pos, code);
		TrackNotify(w, t, TB_ENDTRACK);
		return 0;
	}
	case TBM_GETPOS: return t->pos;
	case TBM_GETRANGEMIN: return t->low;
	case TBM_GETRANGEMAX: return t->high;
	case TBM_SETPOS: TrackSet(w, t, (int)lp, -1); return 0;
	case TBM_SETRANGE: t->low = (short)LOWORD(lp); t->high = (short)HIWORD(lp); TrackSet(w, t, t->pos, -1); InvalidateRect(w, NULL, TRUE); return 0;
	case TBM_SETRANGEMIN: t->low = (int)lp; InvalidateRect(w, NULL, TRUE); return 0;
	case TBM_SETRANGEMAX: t->high = (int)lp; InvalidateRect(w, NULL, TRUE); return 0;
	case TBM_SETTICFREQ: t->frequency = (int)wp; InvalidateRect(w, NULL, TRUE); return 0;
	case TBM_SETPAGESIZE: { int old = t->page; t->page = (int)lp; return old; }
	case TBM_GETPAGESIZE: return t->page;
	case TBM_SETLINESIZE: { int old = t->line; t->line = (int)lp; return old; }
	case TBM_GETLINESIZE: return t->line;
	case TBM_CLEARTICS: case TBM_SETTIC: return TRUE;
	}
	return DefWindowProc(w, msg, wp, lp);
}

// ---- progress bar ------------------------------------------------------------------------------

struct Progress { int low, high, pos, step; };

LRESULT CALLBACK ProgressProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	Progress* p = (Progress*)Data(w);
	if (msg == WM_NCCREATE) {
		p = new Progress;
		p->low = 0; p->high = 100; p->pos = 0; p->step = 10;
		SetData(w, p);
		return DefWindowProc(w, msg, wp, lp);
	}
	if (!p) return DefWindowProc(w, msg, wp, lp);
	int old = p->pos;
	switch (msg) {
	case WM_NCDESTROY: SetData(w, NULL); delete p; break;
	case WM_ERASEBKGND: return 1;
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(w, &ps);
		RECT r;
		GetClientRect(w, &r);
		FillColor(dc, r, COLOR_BTNFACE);
		Sunken(dc, r);
		int range = p->high > p->low ? p->high - p->low : 1;
		RECT bar = { r.left + 1, r.top + 1, r.left + 1 + (int)((long)(r.right - r.left - 2) * (p->pos - p->low) / range), r.bottom - 1 };
		if (bar.right > bar.left) FillColor(dc, bar, COLOR_HIGHLIGHT);
		EndPaint(w, &ps);
		return 0;
	}
	case PBM_SETRANGE: p->low = LOWORD(lp); p->high = HIWORD(lp); InvalidateRect(w, NULL, FALSE); return MAKELONG(0, 100);
	case PBM_SETRANGE32: p->low = (int)wp; p->high = (int)lp; InvalidateRect(w, NULL, FALSE); return 0;
	case PBM_SETPOS: p->pos = (int)wp; InvalidateRect(w, NULL, FALSE); return old;
	case PBM_DELTAPOS: p->pos += (int)wp; InvalidateRect(w, NULL, FALSE); return old;
	case PBM_SETSTEP: { int s = p->step; p->step = (int)wp; return s; }
	case PBM_STEPIT: p->pos += p->step; if (p->pos > p->high) p->pos = p->low + (p->pos - p->high); InvalidateRect(w, NULL, FALSE); return old;
	case PBM_GETPOS: return p->pos;
	case PBM_GETRANGE: return wp ? p->low : p->high;
	}
	return DefWindowProc(w, msg, wp, lp);
}

// ---- up-down -----------------------------------------------------------------------------------

struct UpDown {
	int low, high, pos;
	HWND buddy;
	WNDPROC buddyProc;
	DWORD style;
	int pressed;   // 1 up, -1 down
};

const char buddyProp[] = "W32sUpDown";

void UpDownShow(HWND w, UpDown* u)
{
	if (u->buddy && (u->style & UDS_SETBUDDYINT)) {
		char text[16];
		wsprintf(text, "%d", u->pos);
		SetWindowText(u->buddy, text);
	}
}

void UpDownStep(HWND w, UpDown* u, int direction)
{
	if (u->buddy && (u->style & UDS_SETBUDDYINT)) {
		char text[16];
		GetWindowText(u->buddy, text, sizeof(text));
		u->pos = atoi(text);
	}
	int delta = (u->high >= u->low) ? direction : -direction;
	NMUPDOWN nm;
	ZeroMemory(&nm, sizeof(nm));
	nm.iPos = u->pos;
	nm.iDelta = delta;
	if (Notify(w, nm.hdr, UDN_DELTAPOS)) return;
	int lo = min(u->low, u->high), hi = max(u->low, u->high);
	int pos = u->pos + nm.iDelta;
	if (pos < lo) pos = (u->style & UDS_WRAP) ? hi : lo;
	if (pos > hi) pos = (u->style & UDS_WRAP) ? lo : hi;
	u->pos = pos;
	UpDownShow(w, u);
	SendMessage(GetParent(w), (u->style & UDS_HORZ) ? WM_HSCROLL : WM_VSCROLL, MAKEWPARAM(SB_THUMBPOSITION, u->pos), (LPARAM)w);
}

LRESULT CALLBACK BuddyProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	HWND updown = (HWND)GetProp(w, buddyProp);
	UpDown* u = updown ? (UpDown*)Data(updown) : NULL;
	if (!u) return DefWindowProc(w, msg, wp, lp);
	if (msg == WM_KEYDOWN && (wp == VK_UP || wp == VK_DOWN)) {
		UpDownStep(updown, u, wp == VK_UP ? 1 : -1);
		return 0;
	}
	if (msg == WM_GETDLGCODE) return CallWindowProc(u->buddyProc, w, msg, wp, lp) | DLGC_WANTARROWS;
	return CallWindowProc(u->buddyProc, w, msg, wp, lp);
}

void SetBuddy(HWND w, UpDown* u, HWND buddy)
{
	if (u->buddy && u->buddyProc) {
		SetWindowLong(u->buddy, GWL_WNDPROC, (LONG)u->buddyProc);
		RemoveProp(u->buddy, buddyProp);
	}
	u->buddy = buddy;
	u->buddyProc = NULL;
	if (!buddy) return;
	if (u->style & UDS_ARROWKEYS) {
		SetProp(buddy, buddyProp, (HANDLE)w);
		u->buddyProc = (WNDPROC)SetWindowLong(buddy, GWL_WNDPROC, (LONG)BuddyProc);
	}
	if (u->style & (UDS_ALIGNRIGHT | UDS_ALIGNLEFT)) {
		RECT b, me;
		GetWindowRect(buddy, &b);
		GetWindowRect(w, &me);
		POINT tl = { b.left, b.top };
		ScreenToClient(GetParent(w), &tl);
		int width = me.right - me.left, height = b.bottom - b.top;
		if (width <= 0 || width > 20) width = GetSystemMetrics(SM_CXVSCROLL);
		int bw = b.right - b.left - width;
		if (bw < 8) bw = 8;
		if (u->style & UDS_ALIGNRIGHT) {
			MoveWindow(buddy, tl.x, tl.y, bw, height, TRUE);
			MoveWindow(w, tl.x + bw, tl.y, width, height, TRUE);
		} else {
			MoveWindow(w, tl.x, tl.y, width, height, TRUE);
			MoveWindow(buddy, tl.x + width, tl.y, bw, height, TRUE);
		}
	}
}

LRESULT CALLBACK UpDownProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	UpDown* u = (UpDown*)Data(w);
	if (msg == WM_NCCREATE) {
		u = new UpDown;
		u->low = 100; u->high = 0; u->pos = 0;   // Windows' defaults: up decreases
		u->buddy = NULL; u->buddyProc = NULL;
		u->style = ((CREATESTRUCT*)lp)->style;
		u->pressed = 0;
		SetData(w, u);
		return DefWindowProc(w, msg, wp, lp);
	}
	if (!u) return DefWindowProc(w, msg, wp, lp);
	switch (msg) {
	case WM_CREATE:
		if (u->style & UDS_AUTOBUDDY) SetBuddy(w, u, GetWindow(w, GW_HWNDPREV));
		return 0;
	case WM_DESTROY:
		SetBuddy(w, u, NULL);
		return 0;
	case WM_NCDESTROY:
		SetData(w, NULL);
		delete u;
		break;
	case WM_ERASEBKGND: return 1;
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(w, &ps);
		RECT r, top, bottom;
		GetClientRect(w, &r);
		top = r; top.bottom = r.bottom / 2;
		bottom = r; bottom.top = top.bottom;
		Button3D(dc, top, u->pressed == 1);
		Button3D(dc, bottom, u->pressed == -1);
		COLORREF c = GetSysColor(COLOR_BTNTEXT);
		int cx = (r.right - 1) / 2;
		for (int i = 0; i < 3; ++i) {
			int y1 = top.top + (top.bottom - top.top) / 2 - 1 + i;
			Line(dc, cx - i, y1, cx + i + 1, y1, c);
			int y2 = bottom.top + (bottom.bottom - bottom.top) / 2 + 1 - i;
			Line(dc, cx - i, y2, cx + i + 1, y2, c);
		}
		EndPaint(w, &ps);
		return 0;
	}
	case WM_LBUTTONDOWN: {
		RECT r;
		GetClientRect(w, &r);
		u->pressed = (short)HIWORD(lp) < r.bottom / 2 ? 1 : -1;
		SetCapture(w);
		InvalidateRect(w, NULL, FALSE);
		UpDownStep(w, u, u->pressed);
		SetTimer(w, 1, 400, NULL);
		return 0;
	}
	case WM_TIMER:
		if (u->pressed) { UpDownStep(w, u, u->pressed); SetTimer(w, 1, 80, NULL); }
		return 0;
	case WM_LBUTTONUP:
		KillTimer(w, 1);
		ReleaseCapture();
		u->pressed = 0;
		InvalidateRect(w, NULL, FALSE);
		return 0;
	case UDM_SETRANGE: u->high = (short)LOWORD(lp); u->low = (short)HIWORD(lp); return 0;
	case UDM_GETRANGE: return MAKELONG(u->high, u->low);
	case UDM_SETRANGE32: u->low = (int)wp; u->high = (int)lp; return 0;
	case UDM_SETPOS: { int old = u->pos; u->pos = (short)LOWORD(lp); UpDownShow(w, u); return old; }
	case UDM_GETPOS:
		if (u->buddy && (u->style & UDS_SETBUDDYINT)) { char text[16]; GetWindowText(u->buddy, text, sizeof(text)); u->pos = atoi(text); }
		return MAKELONG(u->pos, 0);
	case UDM_SETBUDDY: { HWND old = u->buddy; SetBuddy(w, u, (HWND)wp); return (LRESULT)old; }
	case UDM_GETBUDDY: return (LRESULT)u->buddy;
	}
	return DefWindowProc(w, msg, wp, lp);
}

// ---- tab control -------------------------------------------------------------------------------

struct Tab {
	std::vector<std::string> items;
	int selected;
	HFONT font;
	bool focused;
};

int TabHeight(HWND w, Tab* t) { return FontHeight(w, t->font) + 8; }

bool TabRect(HWND w, Tab* t, int index, RECT& r)
{
	HDC dc = GetDC(w);
	HGDIOBJ old = SelectObject(dc, t->font ? t->font : DefaultFont());
	int x = 2;
	bool found = false;
	for (int i = 0; i < (int)t->items.size(); ++i) {
		SIZE s;
		GetTextExtentPoint(dc, t->items[i].c_str(), (int)t->items[i].size(), &s);
		int width = s.cx + 12;
		if (i == index) { SetRect(&r, x, 2, x + width, TabHeight(w, t)); found = true; break; }
		x += width;
	}
	SelectObject(dc, old);
	ReleaseDC(w, dc);
	return found;
}

LRESULT CALLBACK TabProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	Tab* t = (Tab*)Data(w);
	if (msg == WM_NCCREATE) {
		t = new Tab;
		t->selected = -1;
		t->font = NULL;
		t->focused = false;
		SetData(w, t);
		return DefWindowProc(w, msg, wp, lp);
	}
	if (!t) return DefWindowProc(w, msg, wp, lp);
	switch (msg) {
	case WM_NCDESTROY: SetData(w, NULL); delete t; break;
	case WM_SETFONT: t->font = (HFONT)wp; if (lp) InvalidateRect(w, NULL, TRUE); return 0;
	case WM_GETFONT: return (LRESULT)t->font;
	case WM_GETDLGCODE: return DLGC_WANTARROWS;
	case WM_SETFOCUS: case WM_KILLFOCUS: t->focused = msg == WM_SETFOCUS; InvalidateRect(w, NULL, FALSE); return 0;
	case WM_ERASEBKGND: {
		RECT r;
		GetClientRect(w, &r);
		FillColor((HDC)wp, r, COLOR_BTNFACE);
		return 1;
	}
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(w, &ps);
		RECT r;
		GetClientRect(w, &r);
		int h = TabHeight(w, t);
		RECT body = { r.left, h, r.right, r.bottom };
		Button3D(dc, body, false);
		HGDIOBJ old = SelectObject(dc, t->font ? t->font : DefaultFont());
		SetBkMode(dc, TRANSPARENT);
		SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
		COLORREF light = GetSysColor(COLOR_BTNHIGHLIGHT), dark = GetSysColor(COLOR_WINDOWFRAME), shadow = GetSysColor(COLOR_BTNSHADOW);
		for (int i = 0; i < (int)t->items.size(); ++i) {
			RECT tab;
			TabRect(w, t, i, tab);
			if (i == t->selected) { InflateRect(&tab, 2, 0); tab.top -= 2; tab.bottom += 1; }
			RECT fill = { tab.left + 1, tab.top + 1, tab.right - 1, tab.bottom };
			FillColor(dc, fill, COLOR_BTNFACE);
			Line(dc, tab.left, tab.bottom - 1, tab.left, tab.top + 2, light);
			Line(dc, tab.left, tab.top + 2, tab.left + 2, tab.top, light);
			Line(dc, tab.left + 2, tab.top, tab.right - 3, tab.top, light);
			Line(dc, tab.right - 3, tab.top, tab.right - 1, tab.top + 2, dark);
			Line(dc, tab.right - 1, tab.top + 2, tab.right - 1, tab.bottom - 1, dark);
			Line(dc, tab.right - 2, tab.top + 2, tab.right - 2, tab.bottom - 1, shadow);
			RECT text = tab;
			DrawText(dc, t->items[i].c_str(), -1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
			if (i == t->selected && t->focused) { InflateRect(&text, -3, -3); DrawFocusRect(dc, &text); }
		}
		SelectObject(dc, old);
		EndPaint(w, &ps);
		return 0;
	}
	case WM_LBUTTONDOWN: {
		POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
		for (int i = 0; i < (int)t->items.size(); ++i) {
			RECT tab;
			TabRect(w, t, i, tab);
			if (PtInRect(&tab, pt) && i != t->selected) {
				NMHDR nm;
				if (Notify(w, nm, TCN_SELCHANGING)) return 0;
				t->selected = i;
				InvalidateRect(w, NULL, TRUE);
				Notify(w, nm, TCN_SELCHANGE);
				break;
			}
		}
		SetFocus(w);
		return 0;
	}
	case WM_KEYDOWN:
		if ((wp == VK_LEFT || wp == VK_RIGHT) && !t->items.empty()) {
			int next = t->selected + (wp == VK_LEFT ? -1 : 1);
			if (next >= 0 && next < (int)t->items.size()) {
				NMHDR nm;
				if (Notify(w, nm, TCN_SELCHANGING)) return 0;
				t->selected = next;
				InvalidateRect(w, NULL, TRUE);
				Notify(w, nm, TCN_SELCHANGE);
			}
		}
		return 0;
	case TCM_GETITEMCOUNT: return t->items.size();
	case TCM_INSERTITEMA: {
		TCITEMA* item = (TCITEMA*)lp;
		int at = Index(wp);
		if (at < 0 || at > (int)t->items.size()) at = (int)t->items.size();
		t->items.insert(t->items.begin() + at, (item->mask & TCIF_TEXT) && item->pszText ? item->pszText : "");
		if (t->selected < 0) t->selected = 0;
		InvalidateRect(w, NULL, TRUE);
		return at;
	}
	case TCM_DELETEITEM: {
		int i = Index(wp);
		if (i < 0 || i >= (int)t->items.size()) return FALSE;
		t->items.erase(t->items.begin() + i);
		if (t->selected >= (int)t->items.size()) t->selected = (int)t->items.size() - 1;
		InvalidateRect(w, NULL, TRUE);
		return TRUE;
	}
	case TCM_DELETEALLITEMS: t->items.clear(); t->selected = -1; InvalidateRect(w, NULL, TRUE); return TRUE;
	case TCM_GETCURSEL: return t->selected;
	case TCM_SETCURSEL: {
		int old = t->selected, i = Index(wp);
		if (i >= 0 && i < (int)t->items.size()) { t->selected = i; InvalidateRect(w, NULL, TRUE); }
		return old;
	}
	case TCM_GETITEMRECT: return TabRect(w, t, Index(wp), *(RECT*)lp);
	case TCM_ADJUSTRECT: {
		RECT* r = (RECT*)lp;
		int h = TabHeight(w, t);
		if (wp) { r->top -= h; InflateRect(r, 2, 2); }
		else { r->top += h; InflateRect(r, -2, -2); }
		return 0;
	}
	}
	return DefWindowProc(w, msg, wp, lp);
}

// ---- status bar --------------------------------------------------------------------------------

struct Status {
	std::vector<std::string> text;
	std::vector<int> parts;
	HFONT font;
};

void StatusPlace(HWND w, Status* s)
{
	HWND parent = GetParent(w);
	RECT r;
	GetClientRect(parent, &r);
	int h = FontHeight(w, s->font) + 6;
	MoveWindow(w, 0, r.bottom - h, r.right, h, TRUE);
}

LRESULT CALLBACK StatusProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	Status* s = (Status*)Data(w);
	if (msg == WM_NCCREATE) {
		s = new Status;
		s->text.push_back(((CREATESTRUCT*)lp)->lpszName ? ((CREATESTRUCT*)lp)->lpszName : "");
		s->parts.push_back(-1);
		s->font = NULL;
		SetData(w, s);
		return DefWindowProc(w, msg, wp, lp);
	}
	if (!s) return DefWindowProc(w, msg, wp, lp);
	switch (msg) {
	case WM_NCDESTROY: SetData(w, NULL); delete s; break;
	case WM_CREATE: StatusPlace(w, s); return 0;
	case WM_SIZE:
		if (!wp && !lp) { StatusPlace(w, s); return 0; }   // a parent forwarding its WM_SIZE sends real sizes
		break;
	case WM_SETFONT: s->font = (HFONT)wp; StatusPlace(w, s); return 0;
	case WM_GETFONT: return (LRESULT)s->font;
	case WM_ERASEBKGND: return 1;
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(w, &ps);
		RECT r;
		GetClientRect(w, &r);
		FillColor(dc, r, COLOR_BTNFACE);
		Line(dc, r.left, r.top, r.right, r.top, GetSysColor(COLOR_BTNHIGHLIGHT));
		HGDIOBJ old = SelectObject(dc, s->font ? s->font : DefaultFont());
		SetBkMode(dc, TRANSPARENT);
		SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
		int left = 0;
		for (size_t i = 0; i < s->parts.size(); ++i) {
			int right = s->parts[i] < 0 ? r.right : s->parts[i];
			RECT part = { left + 2, r.top + 2, right - 2, r.bottom - 1 };
			if (i < s->text.size()) DrawText(dc, s->text[i].c_str(), -1, &part, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
			left = right;
		}
		SelectObject(dc, old);
		EndPaint(w, &ps);
		return 0;
	}
	case SB_SETTEXTA: {
		size_t part = wp & 0xFF;
		if (part == 0xFF) part = 0;   // SB_SIMPLEID
		if (s->text.size() <= part) s->text.resize(part + 1);
		s->text[part] = lp ? (const char*)lp : "";
		InvalidateRect(w, NULL, FALSE);
		return TRUE;
	}
	case SB_GETTEXTA: {
		size_t part = wp & 0xFF;
		if (part >= s->text.size()) return 0;
		if (lp) lstrcpyA((char*)lp, s->text[part].c_str());
		return (LRESULT)s->text[part].size();
	}
	case SB_SETPARTS: {
		int* edges = (int*)lp;
		s->parts.assign(edges, edges + (int)wp);
		if (s->parts.empty()) s->parts.push_back(-1);
		InvalidateRect(w, NULL, FALSE);
		return TRUE;
	}
	case SB_SIMPLE: return TRUE;
	}
	return DefWindowProc(w, msg, wp, lp);
}

void Register(const char* name, WNDPROC proc, UINT style, HBRUSH background, HINSTANCE instance = NULL)
{
	WNDCLASSA wc;
	if (!instance) instance = Module();
	if (GetClassInfoA(instance, name, &wc)) return;
	ZeroMemory(&wc, sizeof(wc));
	wc.style = style | (instance == Module() ? CS_GLOBALCLASS : 0);
	wc.lpfnWndProc = proc;
	wc.cbWndExtra = sizeof(void*);
	wc.hInstance = instance;
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hbrBackground = background;
	wc.lpszClassName = name;
	ATOM atom = RegisterClassA(&wc);
	W32sTrace("RegisterClass %s: %u (error %lu, instance %08lX)", name, atom, atom ? 0 : GetLastError(), (DWORD)wc.hInstance);
}

}

extern "C" {

void WINAPI W32s_InitCommonControls(void)
{
	static bool done = false;
	if (done) return;
	done = true;
	Register("W32sListView", ListViewProc, CS_DBLCLKS, NULL);
	Register("W32sHeader", HeaderProc, 0, NULL);
	Register("W32sTrackbar", TrackbarProc, 0, NULL);
	Register("W32sProgress", ProgressProc, 0, NULL);
	Register("W32sUpDown", UpDownProc, 0, NULL);
	Register("W32sTab", TabProc, 0, NULL);
	Register("W32sStatus", StatusProc, 0, NULL);
}

// Win32s: a dialog template in another module (English.vlp) did not find the global classes, so they are also registered for that module.
void W32sRegisterControlsFor(HINSTANCE instance)
{
	if (!instance || instance == Module()) return;
	Register("W32sListView", ListViewProc, CS_DBLCLKS, NULL, instance);
	Register("W32sHeader", HeaderProc, 0, NULL, instance);
	Register("W32sTrackbar", TrackbarProc, 0, NULL, instance);
	Register("W32sProgress", ProgressProc, 0, NULL, instance);
	Register("W32sUpDown", UpDownProc, 0, NULL, instance);
	Register("W32sTab", TabProc, 0, NULL, instance);
	Register("W32sStatus", StatusProc, 0, NULL, instance);
}

HWND WINAPI W32s_CreateStatusWindowA(LONG style, LPCSTR text, HWND parent, UINT id)
{
	W32s_InitCommonControls();
	return CreateWindowA("W32sStatus", text, style, 0, 0, 0, 0, parent, (HMENU)id, Module(), NULL);
}

}
