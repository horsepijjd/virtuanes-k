// DirectDraw 7 objects implemented with GDI for the Win32s / Windows NT 3.1 build.
// DirectDraw.cpp keeps using IDirectDraw7 and its surfaces; here surfaces are plain memory and
// whatever reaches the primary surface is drawn into the window with StretchDIBits.
//  * 256-color palette displays: 8-bit surfaces holding indices into the program's logical palette
//    (DIB_PAL_COLORS), as DirectDraw's 8-bit modes did.
//  * Every other display: 32-bit X8R8G8B8 surfaces. Windows 3.1's GDI (Win32s, WinOS/2) has no
//    32-bit or top-down DIBs, so frames are then converted to bottom-up 24-bit DIBs.
// Display modes cannot be changed (Win32s has no ChangeDisplaySettings): only the current one is
// offered and "full screen" is the window covering the screen.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <ddraw.h>
#include <string.h>
#include <stdlib.h>

extern "C" void W32sTrace(const char*, ...);

namespace {

HWND g_window = NULL;
HPALETTE g_palette = NULL;      // logical palette last selected into the primary's DC
int g_bits = 32;                // surface bits per pixel: 8 or 32
bool g_paletteDisplay = false;   // the display is a 256-color palette device

enum PresentMode { PRESENT_UNKNOWN, PRESENT_TOPDOWN, PRESENT_BOTTOMUP, PRESENT_24 };
PresentMode g_present = PRESENT_UNKNOWN;
BYTE* g_scratch = NULL;
DWORD g_scratchSize = 0;

void ScreenFormat()
{
	HDC dc = GetDC(NULL);
	int bits = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
	bool palette = (GetDeviceCaps(dc, RASTERCAPS) & RC_PALETTE) != 0;
	ReleaseDC(NULL, dc);
	int previous = g_bits;
	g_paletteDisplay = bits == 8 && palette;
	// Win32s (Windows 3.1's GDI) converts 24-bit DIBs very slowly; 8-bit DIBs with a color table
	// are fast at every display depth, so it always gets 8-bit surfaces.
	DWORD version = GetVersion();
	bool win32s = (version & 0x80000000) && LOBYTE(LOWORD(version)) < 4;
	g_bits = (g_paletteDisplay || win32s) ? 8 : 32;
	if (previous != g_bits) g_present = PRESENT_UNKNOWN;
}

void PixelFormat(DDPIXELFORMAT& pf)
{
	memset(&pf, 0, sizeof(pf));
	pf.dwSize = sizeof(pf);
	pf.dwFlags = DDPF_RGB | (g_bits == 8 ? DDPF_PALETTEINDEXED8 : 0);
	pf.dwRGBBitCount = g_bits;
	if (g_bits == 32) {
		pf.dwRBitMask = 0x00FF0000;
		pf.dwGBitMask = 0x0000FF00;
		pf.dwBBitMask = 0x000000FF;
	}
}

// RGB colors of an 8-bit frame: the logical palette's entries. On a display without a palette
// the static colors (indices 0-9 and 246-255, which DirectDraw.cpp copies from the system palette
// and the message text uses) are the default palette's instead.
bool FrameColors(HPALETTE palette, RGBQUAD* rgb)
{
	PALETTEENTRY entries[256];
	if (!palette || GetPaletteEntries(palette, 0, 256, entries) != 256) return false;
	if (!g_paletteDisplay) {
		PALETTEENTRY stock[20];
		if (GetPaletteEntries((HPALETTE)GetStockObject(DEFAULT_PALETTE), 0, 20, stock) == 20) {
			for (int i = 0; i < 10; ++i) { entries[i] = stock[i]; entries[246 + i] = stock[10 + i]; }
		}
	}
	for (int i = 0; i < 256; ++i) {
		rgb[i].rgbRed = entries[i].peRed;
		rgb[i].rgbGreen = entries[i].peGreen;
		rgb[i].rgbBlue = entries[i].peBlue;
		rgb[i].rgbReserved = 0;
	}
	return true;
}

BYTE* Scratch(DWORD size)
{
	if (size > g_scratchSize) {
		free(g_scratch);
		g_scratch = (BYTE*)malloc(size);
		g_scratchSize = g_scratch ? size : 0;
	}
	return g_scratch;
}

#define UNSUPPORTED { return DDERR_UNSUPPORTED; }

// ---- WinG ----------------------------------------------------------------------------------
// When WING32.DLL is installed (WinG 1.0 for Win32s, Windows NT and Windows 95), 8-bit frames go
// through a WinG bitmap, which is much faster than StretchDIBits on Windows 3.1 palette
// displays. Without WinG, or with [Win32s] WinG=0 in VNESK.INI, nothing of it is loaded.
struct WinGApi {
	bool tried, usable;
	HMODULE dll;
	HDC (WINAPI* createDC)(void);
	BOOL (WINAPI* recommend)(BITMAPINFO*);
	HBITMAP (WINAPI* createBitmap)(HDC, const BITMAPINFO*, void**);
	UINT (WINAPI* setColors)(HDC, UINT, UINT, const RGBQUAD*);
	BOOL (WINAPI* stretch)(HDC, int, int, int, int, HDC, int, int, int, int);
	BOOL (WINAPI* blit)(HDC, int, int, int, int, HDC, int, int);
	HDC dc;
	HBITMAP bitmap;
	HGDIOBJ oldBitmap;
	BYTE* bits;
	int width, height;
	bool topDown;
	RGBQUAD colors[256];
	bool colorsSet;
} g_wing;

bool WinGEnabled()
{
	char path[MAX_PATH];
	DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
	while (n && path[n - 1] != '\\') --n;
	path[n] = 0;
	lstrcatA(path, "VNESK.INI");
	return GetPrivateProfileIntA("Win32s", "WinG", 1, path) != 0;
}

bool WinGLoad()
{
	if (g_wing.tried) return g_wing.usable;
	g_wing.tried = true;
	if (!WinGEnabled()) return false;
	UINT mode = SetErrorMode(SEM_NOOPENFILEERRORBOX | SEM_FAILCRITICALERRORS);
	g_wing.dll = LoadLibraryA("WING32.DLL");
	SetErrorMode(mode);
	W32sTrace("WinG: WING32.DLL %s", g_wing.dll ? "loaded" : "not installed");
	if (!g_wing.dll) return false;
	*(FARPROC*)&g_wing.createDC = GetProcAddress(g_wing.dll, "WinGCreateDC");
	*(FARPROC*)&g_wing.recommend = GetProcAddress(g_wing.dll, "WinGRecommendDIBFormat");
	*(FARPROC*)&g_wing.createBitmap = GetProcAddress(g_wing.dll, "WinGCreateBitmap");
	*(FARPROC*)&g_wing.setColors = GetProcAddress(g_wing.dll, "WinGSetDIBColorTable");
	*(FARPROC*)&g_wing.stretch = GetProcAddress(g_wing.dll, "WinGStretchBlt");
	*(FARPROC*)&g_wing.blit = GetProcAddress(g_wing.dll, "WinGBitBlt");
	if (!g_wing.createDC || !g_wing.recommend || !g_wing.createBitmap || !g_wing.setColors || !g_wing.stretch || !g_wing.blit) return false;
	g_wing.dc = g_wing.createDC();
	g_wing.usable = g_wing.dc != NULL;
	W32sTrace("WinG: WinGCreateDC %08lX", (DWORD)g_wing.dc);
	return g_wing.usable;
}

void WinGFail()
{
	g_wing.usable = false;
	if (g_wing.dc) {
		if (g_wing.bitmap) { SelectObject(g_wing.dc, g_wing.oldBitmap); DeleteObject(g_wing.bitmap); }
		DeleteDC(g_wing.dc);
	}
	g_wing.dc = NULL;
	g_wing.bitmap = NULL;
}

// Draws w x h pixels of an 8-bit frame (rows of the given pitch) with WinG. False: use GDI.
bool WinGPresent(HDC dc, HPALETTE palette, const BYTE* pixels, LONG pitch, int w, int h, const RECT& client)
{
	if (!WinGLoad() || !g_wing.usable) return false;
	if (!g_wing.bitmap || g_wing.width != w || g_wing.height != h) {
		struct { BITMAPINFOHEADER h; RGBQUAD colors[256]; } info;
		memset(&info, 0, sizeof(info));
		info.h.biSize = sizeof(BITMAPINFOHEADER);
		if (!g_wing.recommend((BITMAPINFO*)&info)) { WinGFail(); return false; }
		g_wing.topDown = info.h.biHeight < 0;
		info.h.biWidth = w;
		info.h.biHeight = g_wing.topDown ? -h : h;
		info.h.biBitCount = 8;
		info.h.biPlanes = 1;
		info.h.biCompression = BI_RGB;
		info.h.biClrUsed = 256;
		void* bits = NULL;
		HBITMAP bitmap = g_wing.createBitmap(g_wing.dc, (BITMAPINFO*)&info, &bits);
		W32sTrace("WinG: %dx%d bitmap %08lX, %s", w, h, (DWORD)bitmap, g_wing.topDown ? "top-down" : "bottom-up");
	if (!bitmap || !bits) { WinGFail(); return false; }
		if (g_wing.bitmap) { SelectObject(g_wing.dc, g_wing.oldBitmap); DeleteObject(g_wing.bitmap); }
		g_wing.oldBitmap = SelectObject(g_wing.dc, bitmap);
		g_wing.bitmap = bitmap;
		g_wing.bits = (BYTE*)bits;
		g_wing.width = w;
		g_wing.height = h;
		g_wing.colorsSet = false;
	}
	// The WinG bitmap's colors are the frame's, so the indices match.
	RGBQUAD rgb[256];
	if (FrameColors(palette, rgb) && (!g_wing.colorsSet || memcmp(rgb, g_wing.colors, sizeof(rgb)))) {
		g_wing.setColors(g_wing.dc, 0, 256, rgb);
		memcpy(g_wing.colors, rgb, sizeof(rgb));
		g_wing.colorsSet = true;
	}
	LONG stride = (w + 3) & ~3;
	for (int y = 0; y < h; ++y) {
		BYTE* dst = g_wing.bits + (g_wing.topDown ? y : h - 1 - y) * stride;
		memcpy(dst, pixels + y * pitch, w);
	}
	int dw = client.right - client.left, dh = client.bottom - client.top;
	BOOL done = (dw == w && dh == h) ? g_wing.blit(dc, client.left, client.top, w, h, g_wing.dc, 0, 0)
	                                 : g_wing.stretch(dc, client.left, client.top, dw, dh, g_wing.dc, 0, 0, w, h);
	if (!done) { W32sTrace("WinG: blit failed, using GDI"); WinGFail(); return false; }
	return true;
}

class Clipper : public IDirectDrawClipper {
public:
	ULONG refs;
	HWND window;
	Clipper() : refs(1), window(NULL) {}
	STDMETHOD(QueryInterface)(REFIID, LPVOID*) { return E_NOINTERFACE; }
	STDMETHOD_(ULONG, AddRef)() { return ++refs; }
	STDMETHOD_(ULONG, Release)() { ULONG r = --refs; if (!r) delete this; return r; }
	STDMETHOD(GetClipList)(LPRECT, LPRGNDATA, LPDWORD) UNSUPPORTED
	STDMETHOD(GetHWnd)(HWND* w) { *w = window; return DD_OK; }
	STDMETHOD(Initialize)(LPDIRECTDRAW, DWORD) { return DD_OK; }
	STDMETHOD(IsClipListChanged)(BOOL* changed) { *changed = FALSE; return DD_OK; }
	STDMETHOD(SetClipList)(LPRGNDATA, DWORD) { return DD_OK; }
	STDMETHOD(SetHWnd)(DWORD, HWND w) { window = w; return DD_OK; }
};

class Palette : public IDirectDrawPalette {
public:
	ULONG refs;
	PALETTEENTRY entries[256];
	HPALETTE gdi;
	Palette(LPPALETTEENTRY initial) : refs(1), gdi(NULL)
	{
		memcpy(entries, initial, sizeof(entries));
		struct { WORD version, count; PALETTEENTRY e[256]; } log;
		log.version = 0x300;
		log.count = 256;
		memcpy(log.e, entries, sizeof(entries));
		gdi = CreatePalette((LOGPALETTE*)&log);
	}
	~Palette() { if (g_palette == gdi) g_palette = NULL; if (gdi) DeleteObject(gdi); }
	STDMETHOD(QueryInterface)(REFIID, LPVOID*) { return E_NOINTERFACE; }
	STDMETHOD_(ULONG, AddRef)() { return ++refs; }
	STDMETHOD_(ULONG, Release)() { ULONG r = --refs; if (!r) delete this; return r; }
	STDMETHOD(GetCaps)(LPDWORD caps) { *caps = DDPCAPS_8BIT; return DD_OK; }
	STDMETHOD(GetEntries)(DWORD, DWORD first, DWORD count, LPPALETTEENTRY out)
	{
		memcpy(out, entries + first, count * sizeof(PALETTEENTRY));
		return DD_OK;
	}
	STDMETHOD(Initialize)(LPDIRECTDRAW, DWORD, LPPALETTEENTRY) { return DD_OK; }
	STDMETHOD(SetEntries)(DWORD, DWORD first, DWORD count, LPPALETTEENTRY in)
	{
		if (first + count > 256) return DDERR_INVALIDPARAMS;
		memcpy(entries + first, in, count * sizeof(PALETTEENTRY));
		if (gdi) {
			AnimatePalette(gdi, first, count, in);   // PC_RESERVED entries
			SetPaletteEntries(gdi, first, count, in); // the others
		}
		return DD_OK;
	}
};

class Surface : public IDirectDrawSurface7 {
public:
	ULONG refs;
	bool primary;
	int width, height, bits;
	LONG pitch;
	BYTE* pixels;
	bool keyed;
	DWORD key;
	Clipper* clipper;
	Palette* palette;
	Surface* back;
	// GetDC on a memory surface
	HDC memoryDC;
	HBITMAP bitmap;
	HGDIOBJ oldBitmap;
	HWND dcWindow;

	Surface(bool isPrimary, int w, int h)
		: refs(1), primary(isPrimary), width(w), height(h), bits(g_bits), pitch(0), pixels(NULL), keyed(false), key(0),
		  clipper(NULL), palette(NULL), back(NULL), memoryDC(NULL), bitmap(NULL), oldBitmap(NULL), dcWindow(NULL)
	{
		if (!primary) {
			pitch = ((width * (bits / 8)) + 3) & ~3;
			pixels = (BYTE*)calloc(pitch, height);
		}
	}
	~Surface()
	{
		if (clipper) clipper->Release();
		if (palette) palette->Release();
		if (back) back->Release();
		free(pixels);
	}

	HWND Window() const { return clipper && clipper->window ? clipper->window : g_window; }

	void Rect(LPRECT in, RECT& out) const
	{
		if (in) out = *in;
		else SetRect(&out, 0, 0, width, height);
	}

	void Fill(const RECT& r, DWORD color)
	{
		RECT c;
		RECT all = { 0, 0, width, height };
		if (!IntersectRect(&c, &r, &all)) return;
		for (int y = c.top; y < c.bottom; ++y) {
			BYTE* row = pixels + y * pitch;
			if (bits == 8) memset(row + c.left, (BYTE)color, c.right - c.left);
			else for (int x = c.left; x < c.right; ++x) ((DWORD*)row)[x] = color;
		}
	}

	// Nearest-neighbour stretch with clipping to this surface and an optional source color key.
	void Copy(const RECT& d, Surface* s, const RECT& r, bool useKey)
	{
		int dw = d.right - d.left, dh = d.bottom - d.top, sw = r.right - r.left, sh = r.bottom - r.top;
		if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0 || s->bits != bits) return;
		int x0 = d.left < 0 ? 0 : d.left, x1 = d.right > width ? width : d.right;
		int y0 = d.top < 0 ? 0 : d.top, y1 = d.bottom > height ? height : d.bottom;
		bool key = useKey && s->keyed;
		for (int y = y0; y < y1; ++y) {
			int sy = r.top + (y - d.top) * sh / dh;
			if (sy < 0 || sy >= s->height) continue;
			BYTE* drow = pixels + y * pitch;
			const BYTE* srow = s->pixels + sy * s->pitch;
			if (bits == 8) {
				if (!key && sw == dw && x0 == d.left && x1 == d.right && r.left >= 0 && r.right <= s->width) {
					memcpy(drow + x0, srow + r.left, x1 - x0);
					continue;
				}
				for (int x = x0; x < x1; ++x) {
					int sx = r.left + (x - d.left) * sw / dw;
					if (sx < 0 || sx >= s->width) continue;
					BYTE v = srow[sx];
					if (!key || v != (BYTE)s->key) drow[x] = v;
				}
			} else {
				if (!key && sw == dw && r.left >= 0 && r.right <= s->width) {
					memcpy(drow + x0 * 4, srow + (r.left + x0 - d.left) * 4, (x1 - x0) * 4);
					continue;
				}
				for (int x = x0; x < x1; ++x) {
					int sx = r.left + (x - d.left) * sw / dw;
					if (sx < 0 || sx >= s->width) continue;
					DWORD v = ((const DWORD*)srow)[sx];
					if (!key || v != s->key) ((DWORD*)drow)[x] = v;
				}
			}
		}
	}

	// Draws part of a memory surface into the window, in client coordinates.
	void Present(Surface* s, const RECT& r, const RECT& client)
	{
		HWND window = Window();
		if (!window || !s->pixels) return;
		RECT c = r;
		RECT all = { 0, 0, s->width, s->height };
		if (!IntersectRect(&c, &r, &all)) return;
		int w = c.right - c.left, h = c.bottom - c.top;
		int dw = client.right - client.left, dh = client.bottom - client.top;
		if (dw <= 0 || dh <= 0) return;
		HDC dc = ::GetDC(window);
		HPALETTE pal = palette ? palette->gdi : g_palette, oldPal = NULL;
		{
			static DWORD lastTrace;
			if (s->bits == 8 && GetTickCount() - lastTrace > 2000) {
				lastTrace = GetTickCount();
				PALETTEENTRY e[2] = { 0 };
				if (pal) GetPaletteEntries(pal, 0x50, 2, e);
				W32sTrace("present: palette %08lX (%s), entries 50h %02X%02X%02X/%02X, 51h %02X%02X%02X, display palette %d",
				          (DWORD)pal, palette ? "surface" : "window", e[0].peRed, e[0].peGreen, e[0].peBlue, e[0].peFlags,
				          e[1].peRed, e[1].peGreen, e[1].peBlue, g_paletteDisplay ? 1 : 0);
			}
		}
		if (s->bits == 8 && pal) {
			oldPal = SelectPalette(dc, pal, FALSE);
			RealizePalette(dc);
		}
		SetStretchBltMode(dc, COLORONCOLOR);
		if (s->bits == 8 && WinGPresent(dc, pal, s->pixels + c.top * s->pitch + c.left, s->pitch, w, h, client)) {
			if (oldPal) SelectPalette(dc, oldPal, FALSE);
			::ReleaseDC(window, dc);
			return;
		}
		struct { BITMAPINFOHEADER h; RGBQUAD colors[256]; } info;
		memset(&info, 0, sizeof(info));
		info.h.biSize = sizeof(BITMAPINFOHEADER);
		info.h.biPlanes = 1;
		info.h.biCompression = BI_RGB;
		UINT usage = DIB_RGB_COLORS;
		if (s->bits == 8) {
			info.h.biClrUsed = 256;
			if (g_paletteDisplay) {
				// indices into the selected logical palette
				WORD* indices = (WORD*)info.colors;
				for (int i = 0; i < 256; ++i) indices[i] = (WORD)i;
				usage = DIB_PAL_COLORS;
			} else if (!FrameColors(pal, info.colors)) {
				for (int i = 0; i < 256; ++i) { info.colors[i].rgbRed = info.colors[i].rgbGreen = info.colors[i].rgbBlue = (BYTE)i; info.colors[i].rgbReserved = 0; }
			}
		}
		int done = 0;
		static const PresentMode order[3] = { PRESENT_TOPDOWN, PRESENT_BOTTOMUP, PRESENT_24 };
		// Probe once (the first mode GDI accepts), then keep it even if a later call draws nothing.
		for (int attempt = 0; attempt < 3; ++attempt) {
			PresentMode mode = g_present == PRESENT_UNKNOWN ? order[attempt] : g_present;
			if (mode == PRESENT_24 && s->bits == 8) break;
			if (mode == PRESENT_TOPDOWN) {
				info.h.biWidth = s->pitch / (s->bits / 8);
				info.h.biHeight = -h;
				info.h.biBitCount = (WORD)s->bits;
				done = StretchDIBits(dc, client.left, client.top, dw, dh, c.left, 0, w, h,
				                     s->pixels + c.top * s->pitch, (BITMAPINFO*)&info, usage, SRCCOPY);
			} else {
				int bytes = mode == PRESENT_24 ? 3 : s->bits / 8;
				LONG stride = ((w * bytes) + 3) & ~3;
				BYTE* out = Scratch(stride * h);
				if (!out) break;
				for (int y = 0; y < h; ++y) {
					const BYTE* src = s->pixels + (c.top + y) * s->pitch + c.left * (s->bits / 8);
					BYTE* dst = out + (h - 1 - y) * stride;
					if (bytes == 3) {
						const DWORD* p = (const DWORD*)src;
						for (int x = 0; x < w; ++x, dst += 3) {
							DWORD v = p[x];
							dst[0] = (BYTE)v; dst[1] = (BYTE)(v >> 8); dst[2] = (BYTE)(v >> 16);
						}
					} else {
						memcpy(dst, src, w * bytes);
					}
				}
				info.h.biWidth = w;
				info.h.biHeight = h;
				info.h.biBitCount = (WORD)(bytes * 8);
				done = StretchDIBits(dc, client.left, client.top, dw, dh, 0, 0, w, h, out, (BITMAPINFO*)&info, usage, SRCCOPY);
			}
			if (g_present != PRESENT_UNKNOWN) break;
			if (done && done != GDI_ERROR) { g_present = mode; break; }
		}
		if (oldPal) SelectPalette(dc, oldPal, FALSE);
		::ReleaseDC(window, dc);
	}

	// IUnknown
	STDMETHOD(QueryInterface)(REFIID, LPVOID*) { return E_NOINTERFACE; }
	STDMETHOD_(ULONG, AddRef)() { return ++refs; }
	STDMETHOD_(ULONG, Release)() { ULONG r = --refs; if (!r) delete this; return r; }
	// IDirectDrawSurface7
	STDMETHOD(AddAttachedSurface)(LPDIRECTDRAWSURFACE7) UNSUPPORTED
	STDMETHOD(AddOverlayDirtyRect)(LPRECT) UNSUPPORTED
	STDMETHOD(Blt)(LPRECT dest, LPDIRECTDRAWSURFACE7 source, LPRECT src, DWORD flags, LPDDBLTFX fx)
	{
		Surface* s = (Surface*)source;
		if (flags & DDBLT_COLORFILL) {
			if (!fx) return DDERR_INVALIDPARAMS;
			if (primary) {
				HWND window = Window();
				if (!window) return DD_OK;
				RECT r;
				GetClientRect(window, &r);
				HDC dc = ::GetDC(window);
				FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
				::ReleaseDC(window, dc);
				return DD_OK;
			}
			RECT d;
			Rect(dest, d);
			Fill(d, fx->dwFillColor);
			return DD_OK;
		}
		if (!s) return DDERR_INVALIDPARAMS;
		RECT r;
		s->Rect(src, r);
		if (primary) {
			HWND window = Window();
			if (!window) return DD_OK;
			RECT client;
			if (dest) {
				// DirectDraw's primary surface is the whole screen.
				POINT origin = { 0, 0 };
				ClientToScreen(window, &origin);
				client = *dest;
				OffsetRect(&client, -origin.x, -origin.y);
			} else {
				GetClientRect(window, &client);
			}
			Present(s, r, client);
			return DD_OK;
		}
		RECT d;
		Rect(dest, d);
		Copy(d, s, r, (flags & DDBLT_KEYSRC) != 0);
		return DD_OK;
	}
	STDMETHOD(BltBatch)(LPDDBLTBATCH, DWORD, DWORD) UNSUPPORTED
	STDMETHOD(BltFast)(DWORD x, DWORD y, LPDIRECTDRAWSURFACE7 source, LPRECT src, DWORD flags)
	{
		Surface* s = (Surface*)source;
		RECT r;
		s->Rect(src, r);
		RECT d = { (LONG)x, (LONG)y, (LONG)x + r.right - r.left, (LONG)y + r.bottom - r.top };
		return Blt(&d, source, &r, (flags & DDBLTFAST_SRCCOLORKEY) ? DDBLT_KEYSRC : 0, NULL);
	}
	STDMETHOD(DeleteAttachedSurface)(DWORD, LPDIRECTDRAWSURFACE7) UNSUPPORTED
	STDMETHOD(EnumAttachedSurfaces)(LPVOID, LPDDENUMSURFACESCALLBACK7) UNSUPPORTED
	STDMETHOD(EnumOverlayZOrders)(DWORD, LPVOID, LPDDENUMSURFACESCALLBACK7) UNSUPPORTED
	STDMETHOD(Flip)(LPDIRECTDRAWSURFACE7, DWORD)
	{
		if (!primary || !back) return DDERR_NOTFLIPPABLE;
		RECT r = { 0, 0, back->width, back->height };
		Present(back, r, r);
		return DD_OK;
	}
	STDMETHOD(GetAttachedSurface)(LPDDSCAPS2 caps, LPDIRECTDRAWSURFACE7* out)
	{
		if (!back || !(caps->dwCaps & DDSCAPS_BACKBUFFER)) return DDERR_NOTFOUND;
		back->AddRef();
		*out = back;
		return DD_OK;
	}
	STDMETHOD(GetBltStatus)(DWORD) { return DD_OK; }
	STDMETHOD(GetCaps)(LPDDSCAPS2 caps)
	{
		memset(caps, 0, sizeof(*caps));
		caps->dwCaps = primary ? DDSCAPS_PRIMARYSURFACE : (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
		return DD_OK;
	}
	STDMETHOD(GetClipper)(LPDIRECTDRAWCLIPPER* out)
	{
		if (!clipper) return DDERR_NOCLIPPERATTACHED;
		clipper->AddRef();
		*out = clipper;
		return DD_OK;
	}
	STDMETHOD(GetColorKey)(DWORD, LPDDCOLORKEY k)
	{
		if (!keyed) return DDERR_NOCOLORKEY;
		k->dwColorSpaceLowValue = k->dwColorSpaceHighValue = key;
		return DD_OK;
	}
	STDMETHOD(GetDC)(HDC* out)
	{
		if (primary) {
			HWND window = Window();
			dcWindow = window;
			*out = ::GetDC(window);
			return *out ? DD_OK : DDERR_GENERIC;
		}
		if (memoryDC) return DDERR_DCALREADYCREATED;
		HDC screen = ::GetDC(NULL);
		memoryDC = CreateCompatibleDC(screen);
		bitmap = CreateCompatibleBitmap(screen, width, height);
		::ReleaseDC(NULL, screen);
		if (!memoryDC || !bitmap) {
			if (memoryDC) DeleteDC(memoryDC);
			if (bitmap) DeleteObject(bitmap);
			memoryDC = NULL; bitmap = NULL;
			return DDERR_GENERIC;
		}
		oldBitmap = SelectObject(memoryDC, bitmap);
		PatBlt(memoryDC, 0, 0, width, height, BLACKNESS);
		*out = memoryDC;
		return DD_OK;
	}
	STDMETHOD(GetFlipStatus)(DWORD) { return DD_OK; }
	STDMETHOD(GetOverlayPosition)(LPLONG, LPLONG) UNSUPPORTED
	STDMETHOD(GetPalette)(LPDIRECTDRAWPALETTE* out)
	{
		if (!palette) return DDERR_NOPALETTEATTACHED;
		palette->AddRef();
		*out = palette;
		return DD_OK;
	}
	STDMETHOD(GetPixelFormat)(LPDDPIXELFORMAT pf) { PixelFormat(*pf); pf->dwRGBBitCount = bits; return DD_OK; }
	STDMETHOD(GetSurfaceDesc)(LPDDSURFACEDESC2 d)
	{
		DWORD size = d->dwSize;
		memset(d, 0, sizeof(DDSURFACEDESC2));
		d->dwSize = size;
		d->dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_CAPS;
		if (primary) {
			d->dwWidth = GetSystemMetrics(SM_CXSCREEN);
			d->dwHeight = GetSystemMetrics(SM_CYSCREEN);
			d->lPitch = d->dwWidth * (bits / 8);
		} else {
			d->dwWidth = width;
			d->dwHeight = height;
			d->lPitch = pitch;
		}
		PixelFormat(d->ddpfPixelFormat);
		d->ddpfPixelFormat.dwRGBBitCount = bits;
		GetCaps(&d->ddsCaps);
		return DD_OK;
	}
	STDMETHOD(Initialize)(LPDIRECTDRAW, LPDDSURFACEDESC2) { return DDERR_ALREADYINITIALIZED; }
	STDMETHOD(IsLost)() { return DD_OK; }
	STDMETHOD(Lock)(LPRECT r, LPDDSURFACEDESC2 d, DWORD, HANDLE)
	{
		if (primary) return DDERR_UNSUPPORTED;
		GetSurfaceDesc(d);
		d->lpSurface = pixels + (r ? r->top * pitch + r->left * (bits / 8) : 0);
		d->dwFlags |= DDSD_LPSURFACE;
		return DD_OK;
	}
	STDMETHOD(ReleaseDC)(HDC dc)
	{
		if (primary) {
			// Remember the logical palette DirectDraw.cpp selected for the 8-bit modes.
			HPALETTE previous = SelectPalette(dc, (HPALETTE)GetStockObject(DEFAULT_PALETTE), FALSE);
			if (previous && previous != (HPALETTE)GetStockObject(DEFAULT_PALETTE)) g_palette = previous;
			::ReleaseDC(dcWindow, dc);
			return DD_OK;
		}
		if (dc != memoryDC) return DDERR_INVALIDPARAMS;
		// Copy what GDI drew back into the surface.
		SelectObject(memoryDC, oldBitmap);
		LONG stride = width * 3;
		stride = (stride + 3) & ~3;
		BYTE* rgb = (BYTE*)malloc(stride * height);
		if (rgb) {
			BITMAPINFO info;
			memset(&info, 0, sizeof(info));
			info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
			info.bmiHeader.biWidth = width;
			info.bmiHeader.biHeight = height;
			info.bmiHeader.biPlanes = 1;
			info.bmiHeader.biBitCount = 24;
			info.bmiHeader.biCompression = BI_RGB;
			if (GetDIBits(memoryDC, bitmap, 0, height, rgb, &info, DIB_RGB_COLORS)) {
				PALETTEENTRY system[256];
				int systemCount = 0;
				if (bits == 8) {
					HDC screen = ::GetDC(NULL);
					systemCount = GetSystemPaletteEntries(screen, 0, 256, system);
					::ReleaseDC(NULL, screen);
				}
				for (int y = 0; y < height; ++y) {
					const BYTE* src = rgb + (height - 1 - y) * stride;
					BYTE* dst = pixels + y * pitch;
					for (int x = 0; x < width; ++x, src += 3) {
						if (bits == 32) {
							((DWORD*)dst)[x] = src[0] | (src[1] << 8) | (src[2] << 16);
						} else {
							// Nearest of the static colors (0-9, 246-255), as the glyphs only use those.
							int best = 0, bestDistance = 0x7FFFFFFF;
							for (int i = 0; i < 20 && systemCount == 256; ++i) {
								int index = i < 10 ? i : 236 + i;
								int db = system[index].peBlue - src[0], dg = system[index].peGreen - src[1], dr = system[index].peRed - src[2];
								int distance = db * db + dg * dg + dr * dr;
								if (distance < bestDistance) { bestDistance = distance; best = index; }
							}
							if (systemCount != 256) best = (src[0] | src[1] | src[2]) ? 255 : 0;
							dst[x] = (BYTE)best;
						}
					}
				}
			}
			free(rgb);
		}
		DeleteObject(bitmap);
		DeleteDC(memoryDC);
		memoryDC = NULL;
		bitmap = NULL;
		return DD_OK;
	}
	STDMETHOD(Restore)() { return DD_OK; }
	STDMETHOD(SetClipper)(LPDIRECTDRAWCLIPPER c)
	{
		if (c) c->AddRef();
		if (clipper) clipper->Release();
		clipper = (Clipper*)c;
		return DD_OK;
	}
	STDMETHOD(SetColorKey)(DWORD, LPDDCOLORKEY k)
	{
		keyed = k != NULL;
		key = k ? k->dwColorSpaceLowValue : 0;
		return DD_OK;
	}
	STDMETHOD(SetOverlayPosition)(LONG, LONG) UNSUPPORTED
	STDMETHOD(SetPalette)(LPDIRECTDRAWPALETTE p)
	{
		if (p) p->AddRef();
		if (palette) palette->Release();
		palette = (Palette*)p;
		if (back) back->SetPalette(p);
		return DD_OK;
	}
	STDMETHOD(Unlock)(LPRECT) { return DD_OK; }
	STDMETHOD(UpdateOverlay)(LPRECT, LPDIRECTDRAWSURFACE7, LPRECT, DWORD, LPDDOVERLAYFX) UNSUPPORTED
	STDMETHOD(UpdateOverlayDisplay)(DWORD) UNSUPPORTED
	STDMETHOD(UpdateOverlayZOrder)(DWORD, LPDIRECTDRAWSURFACE7) UNSUPPORTED
	STDMETHOD(GetDDInterface)(LPVOID*) UNSUPPORTED
	STDMETHOD(PageLock)(DWORD) { return DD_OK; }
	STDMETHOD(PageUnlock)(DWORD) { return DD_OK; }
	STDMETHOD(SetSurfaceDesc)(LPDDSURFACEDESC2, DWORD) UNSUPPORTED
	STDMETHOD(SetPrivateData)(REFGUID, LPVOID, DWORD, DWORD) UNSUPPORTED
	STDMETHOD(GetPrivateData)(REFGUID, LPVOID, LPDWORD) UNSUPPORTED
	STDMETHOD(FreePrivateData)(REFGUID) UNSUPPORTED
	STDMETHOD(GetUniquenessValue)(LPDWORD v) { *v = 1; return DD_OK; }
	STDMETHOD(ChangeUniquenessValue)() { return DD_OK; }
	STDMETHOD(SetPriority)(DWORD) UNSUPPORTED
	STDMETHOD(GetPriority)(LPDWORD) UNSUPPORTED
	STDMETHOD(SetLOD)(DWORD) UNSUPPORTED
	STDMETHOD(GetLOD)(LPDWORD) UNSUPPORTED
};

class DirectDraw : public IDirectDraw7 {
public:
	ULONG refs;
	DirectDraw() : refs(1) { ScreenFormat(); }
	STDMETHOD(QueryInterface)(REFIID, LPVOID*) { return E_NOINTERFACE; }
	STDMETHOD_(ULONG, AddRef)() { return ++refs; }
	STDMETHOD_(ULONG, Release)() { ULONG r = --refs; if (!r) delete this; return r; }
	STDMETHOD(Compact)() { return DD_OK; }
	STDMETHOD(CreateClipper)(DWORD, LPDIRECTDRAWCLIPPER* out, IUnknown*) { *out = new Clipper; return DD_OK; }
	STDMETHOD(CreatePalette)(DWORD, LPPALETTEENTRY entries, LPDIRECTDRAWPALETTE* out, IUnknown*)
	{
		*out = new Palette(entries);
		return DD_OK;
	}
	STDMETHOD(CreateSurface)(LPDDSURFACEDESC2 d, LPDIRECTDRAWSURFACE7* out, IUnknown*)
	{
		*out = NULL;
		if (d->ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE) {
			ScreenFormat();
			int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
			Surface* p = new Surface(true, w, h);
			if ((d->dwFlags & DDSD_BACKBUFFERCOUNT) && d->dwBackBufferCount) {
				p->back = new Surface(false, w, h);
				if (!p->back->pixels) { p->Release(); return DDERR_OUTOFMEMORY; }
			}
			*out = p;
			return DD_OK;
		}
		if (!(d->dwFlags & DDSD_WIDTH) || !(d->dwFlags & DDSD_HEIGHT) || !d->dwWidth || !d->dwHeight) return DDERR_INVALIDPARAMS;
		Surface* s = new Surface(false, d->dwWidth, d->dwHeight);
		if (!s->pixels) { s->Release(); return DDERR_OUTOFMEMORY; }
		*out = s;
		return DD_OK;
	}
	STDMETHOD(DuplicateSurface)(LPDIRECTDRAWSURFACE7, LPDIRECTDRAWSURFACE7*) UNSUPPORTED
	STDMETHOD(EnumDisplayModes)(DWORD, LPDDSURFACEDESC2, LPVOID context, LPDDENUMMODESCALLBACK2 callback)
	{
		DDSURFACEDESC2 d;
		GetDisplayMode(&d);
		callback(&d, context);
		return DD_OK;
	}
	STDMETHOD(EnumSurfaces)(DWORD, LPDDSURFACEDESC2, LPVOID, LPDDENUMSURFACESCALLBACK7) UNSUPPORTED
	STDMETHOD(FlipToGDISurface)() { return DD_OK; }
	STDMETHOD(GetCaps)(LPDDCAPS a, LPDDCAPS b)
	{
		if (a) { DWORD s = a->dwSize; memset(a, 0, s); a->dwSize = s; }
		if (b) { DWORD s = b->dwSize; memset(b, 0, s); b->dwSize = s; }
		return DD_OK;
	}
	STDMETHOD(GetDisplayMode)(LPDDSURFACEDESC2 d)
	{
		ScreenFormat();
		memset(d, 0, sizeof(DDSURFACEDESC2));
		d->dwSize = sizeof(DDSURFACEDESC2);
		d->dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_REFRESHRATE;
		d->dwWidth = GetSystemMetrics(SM_CXSCREEN);
		d->dwHeight = GetSystemMetrics(SM_CYSCREEN);
		d->lPitch = d->dwWidth * (g_bits / 8);
		PixelFormat(d->ddpfPixelFormat);
		return DD_OK;
	}
	STDMETHOD(GetFourCCCodes)(LPDWORD count, LPDWORD) { *count = 0; return DD_OK; }
	STDMETHOD(GetGDISurface)(LPDIRECTDRAWSURFACE7*) UNSUPPORTED
	STDMETHOD(GetMonitorFrequency)(LPDWORD f) { *f = 60; return DD_OK; }
	STDMETHOD(GetScanLine)(LPDWORD) UNSUPPORTED
	STDMETHOD(GetVerticalBlankStatus)(LPBOOL b) { *b = TRUE; return DD_OK; }
	STDMETHOD(Initialize)(GUID*) { return DD_OK; }
	STDMETHOD(RestoreDisplayMode)() { return DD_OK; }
	STDMETHOD(SetCooperativeLevel)(HWND window, DWORD) { if (window) g_window = window; return DD_OK; }
	STDMETHOD(SetDisplayMode)(DWORD, DWORD, DWORD, DWORD, DWORD) { return DD_OK; }
	STDMETHOD(WaitForVerticalBlank)(DWORD, HANDLE) { return DD_OK; }
	STDMETHOD(GetAvailableVidMem)(LPDDSCAPS2, LPDWORD total, LPDWORD available)
	{
		if (total) *total = 0;
		if (available) *available = 0;
		return DD_OK;
	}
	STDMETHOD(GetSurfaceFromDC)(HDC, LPDIRECTDRAWSURFACE7*) UNSUPPORTED
	STDMETHOD(RestoreAllSurfaces)() { return DD_OK; }
	STDMETHOD(TestCooperativeLevel)() { return DD_OK; }
	STDMETHOD(GetDeviceIdentifier)(LPDDDEVICEIDENTIFIER2, DWORD) UNSUPPORTED
	STDMETHOD(StartModeTest)(LPSIZE, DWORD, DWORD) UNSUPPORTED
	STDMETHOD(EvaluateMode)(DWORD, DWORD*) UNSUPPORTED
};

}

// DirectX is used when the system has it (Windows 95 with DirectX, NT 4 and later): the real
// DirectDrawCreateEx from DDRAW.DLL, loaded at run time so the program still loads on Win32s and
// NT 3.1. "[Win32s] DirectX=0" in VNESK.INI (Option > Use DirectX) keeps the GDI/WinG path.
bool g_realDirectDraw = false;
static bool g_forceGdi = false;   // DirectDraw failed once: GDI from then on

// Called by DirectDraw.cpp when the real DirectDraw fails to initialize: switch to GDI and retry.
bool W32sUseGdiDirectDraw(const char* reason)
{
	if (!g_realDirectDraw || g_forceGdi) return false;
	W32sTrace("video: %s, using GDI", reason);
	g_forceGdi = true;
	g_realDirectDraw = false;
	return true;
}

bool W32sDirectXAllowed()
{
	if ((GetVersion() & 0x80000000UL) && LOBYTE(LOWORD(GetVersion())) == 3) return false;   // Win32s
	char path[MAX_PATH];
	DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
	while (n && path[n - 1] != '\\') --n;
	lstrcpyA(path + n, "VNESK.INI");
	return GetPrivateProfileIntA("Win32s", "DirectX", 1, path) != 0;
}

extern "C" HRESULT WINAPI DirectDrawCreateEx(GUID* guid, LPVOID* out, REFIID iid, IUnknown* outer)
{
	if (W32sDirectXAllowed() && !g_forceGdi) {
		typedef HRESULT (WINAPI* Create)(GUID*, LPVOID*, REFIID, IUnknown*);
		UINT mode = SetErrorMode(SEM_NOOPENFILEERRORBOX | SEM_FAILCRITICALERRORS);
		HMODULE dll = LoadLibraryA("DDRAW.DLL");
		SetErrorMode(mode);
		Create create = dll ? (Create)GetProcAddress(dll, "DirectDrawCreateEx") : NULL;
		if (create && create(guid, out, iid, outer) == DD_OK && *out) {
			g_realDirectDraw = true;
			W32sTrace("video: DirectDraw (DDRAW.DLL)");
			return DD_OK;
		}
		W32sTrace("video: DirectDraw not available (%s), using GDI", dll ? "DirectDrawCreateEx failed" : "no DDRAW.DLL");
		if (dll) FreeLibrary(dll);
	}
	g_realDirectDraw = false;
	*out = static_cast<IDirectDraw7*>(new DirectDraw);
	return DD_OK;
}
