// w32sres: makes resources usable on Windows 3.1 (Win32s) and Windows NT 3.1. Host tool (VS2019).
//   w32sres res <in.res> <out.res>      convert a compiled resource file
//   w32sres pe  <in.dll|exe> <out.res>  extract and convert the resources of a PE image
// Conversions:
//   DIALOGEX -> DIALOG: helpIDs, font weight/italic/charset dropped; style bits Windows 3.1 does
//     not know are removed (DS_3DLOOK, DS_CENTER, BS_ alignment, SS_ETCHED* -> SS_GRAYFRAME ...);
//     WS_EX_CLIENTEDGE/STATICEDGE become WS_BORDER; "MS Shell Dlg" becomes "MS Sans Serif".
//   MENUEX -> MENU.
//   RT_MANIFEST is dropped.
// Prints the size of every dialog in dialog units (the 320x240 layout check uses it).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string>
#include <vector>

typedef std::vector<BYTE> Bytes;

struct Id {
	bool ordinal;
	WORD number;
	std::wstring name;
};

struct Resource {
	Id type, name;
	WORD language, flags;
	Bytes data;
};

static int warnings = 0;

static void Align(Bytes& b, size_t to) { while (b.size() % to) b.push_back(0); }
static void PutW(Bytes& b, WORD v) { b.push_back((BYTE)v); b.push_back((BYTE)(v >> 8)); }
static void PutD(Bytes& b, DWORD v) { PutW(b, (WORD)v); PutW(b, (WORD)(v >> 16)); }
static void PutS(Bytes& b, const std::wstring& s) { for (size_t i = 0; i < s.size(); ++i) PutW(b, s[i]); PutW(b, 0); }

struct Reader {
	const BYTE* p;
	size_t size, at;
	bool bad;
	Reader(const Bytes& b) : p(b.empty() ? NULL : &b[0]), size(b.size()), at(0), bad(false) {}
	WORD W() { if (at + 2 > size) { bad = true; return 0; } WORD v = p[at] | (p[at + 1] << 8); at += 2; return v; }
	DWORD D() { WORD lo = W(); return lo | ((DWORD)W() << 16); }
	BYTE B() { if (at + 1 > size) { bad = true; return 0; } return p[at++]; }
	void Align(size_t to) { while (at % to) ++at; }
	std::wstring S() { std::wstring s; for (;;) { WORD c = W(); if (bad || !c) break; s += (wchar_t)c; } return s; }
	// sz_Or_Ord
	void SzOrOrd(Bytes& out) {
		WORD first = W();
		if (first == 0xFFFF) { PutW(out, 0xFFFF); PutW(out, W()); }
		else if (first == 0) PutW(out, 0);
		else { PutW(out, first); for (;;) { WORD c = W(); PutW(out, c); if (bad || !c) break; } }
	}
	Id SzOrOrdId() {
		Id id; id.ordinal = false; id.number = 0;
		WORD first = W();
		if (first == 0xFFFF) { id.ordinal = true; id.number = W(); }
		else if (first) { id.name += (wchar_t)first; for (;;) { WORD c = W(); if (bad || !c) break; id.name += (wchar_t)c; } }
		return id;
	}
};

static const DWORD dialogStyleMask = ~(DWORD)(DS_3DLOOK | DS_FIXEDSYS | DS_NOFAILCREATE | DS_SETFOREGROUND | DS_CONTROL | DS_CENTER | DS_CENTERMOUSE | DS_CONTEXTHELP);
static const DWORD exStyleMask = WS_EX_DLGMODALFRAME | WS_EX_NOPARENTNOTIFY | WS_EX_TOPMOST | WS_EX_ACCEPTFILES | WS_EX_TRANSPARENT;

static std::wstring Font(const std::wstring& face)
{
	if (face == L"MS Shell Dlg" || face == L"MS Shell Dlg 2" || face == L"Tahoma" || face == L"Segoe UI") return L"MS Sans Serif";
	return face;
}

// The statically linked common controls (comctl.cpp) use their own class names, so a real
// COMCTL32.DLL that Windows 95 loads into the process (common dialogs) never collides with them.
static std::wstring ControlClass(const std::wstring& cls)
{
	static const wchar_t* map[][2] = {
		{ L"SysListView32", L"W32sListView" }, { L"SysHeader32", L"W32sHeader" },
		{ L"msctls_trackbar32", L"W32sTrackbar" }, { L"msctls_progress32", L"W32sProgress" },
		{ L"msctls_updown32", L"W32sUpDown" }, { L"SysTabControl32", L"W32sTab" },
		{ L"msctls_statusbar32", L"W32sStatus" },
	};
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i) if (!_wcsicmp(cls.c_str(), map[i][0])) return map[i][1];
	if (!cls.empty()) { fprintf(stderr, "warning: unknown control class %ls\n", cls.c_str()); ++warnings; }
	return cls;
}

static DWORD ItemStyle(WORD atom, const std::wstring& cls, DWORD style, DWORD ex)
{
	if (!atom) printf("  %ls style %08lX ex %08lX\n", cls.c_str(), style, ex);
	bool edge = (ex & (WS_EX_CLIENTEDGE | WS_EX_STATICEDGE)) != 0;
	switch (atom) {
	case 0x80: // button
		style &= ~(DWORD)(BS_ICON | BS_BITMAP | BS_FLAT | BS_PUSHLIKE | BS_MULTILINE | BS_NOTIFY | BS_LEFT | BS_RIGHT | BS_TOP | BS_BOTTOM | BS_VCENTER);
		break;
	case 0x81: // edit
		style &= ~(DWORD)ES_NUMBER;
		if (edge) style |= WS_BORDER;
		break;
	case 0x82: { // static
		DWORD type = style & SS_TYPEMASK;
		if (type == SS_ETCHEDHORZ || type == SS_ETCHEDVERT || type == SS_ETCHEDFRAME) type = SS_GRAYFRAME;
		if (type > SS_LEFTNOWORDWRAP && type != SS_GRAYFRAME) { fprintf(stderr, "warning: static type %lu kept\n", type); ++warnings; }
		if (style & SS_SUNKEN) edge = true;
		style = (style & ~(DWORD)(SS_TYPEMASK | SS_NOTIFY | SS_CENTERIMAGE | SS_RIGHTJUST | SS_REALSIZEIMAGE | SS_SUNKEN | SS_ENDELLIPSIS | SS_PATHELLIPSIS | SS_WORDELLIPSIS)) | type;
		if (edge && type <= SS_RIGHT) style |= WS_BORDER;
		break;
	}
	case 0x83: // listbox
		if (edge) style |= WS_BORDER;
		break;
	case 0x85: // combobox
		break;
	case 0: // custom class: the statically linked common controls draw their own border for WS_BORDER
		if (edge) style |= WS_BORDER;
		break;
	}
	return style;
}

// Classic DIALOG template: same field order as the output, so only the styles and the font change.
static void SanitizeDialog(const Id& name, Bytes& data)
{
	Reader r(data);
	Bytes out;
	DWORD style = r.D(), ex = r.D();
	WORD count = r.W();
	short x = (short)r.W(), y = (short)r.W(), cx = (short)r.W(), cy = (short)r.W();
	printf("dialog %ls%u: %dx%d DLU\n", name.ordinal ? L"" : name.name.c_str(), name.ordinal ? name.number : 0, cx, cy);
	PutD(out, style & dialogStyleMask);
	PutD(out, ex & exStyleMask);
	PutW(out, count);
	PutW(out, x); PutW(out, y); PutW(out, cx); PutW(out, cy);
	r.SzOrOrd(out);
	r.SzOrOrd(out);
	PutS(out, r.S());
	if (style & DS_SETFONT) {
		PutW(out, r.W());
		PutS(out, Font(r.S()));
	}
	for (WORD i = 0; i < count && !r.bad; ++i) {
		r.Align(4);
		Align(out, 4);
		DWORD istyle = r.D(), iex = r.D();
		short ix = (short)r.W(), iy = (short)r.W(), icx = (short)r.W(), icy = (short)r.W();
		WORD id = r.W();
		Bytes cls;
		size_t clsAt = r.at;
		r.SzOrOrd(cls);
		WORD atom = 0;
		std::wstring clsName;
		if (cls.size() == 4 && cls[0] == 0xFF && cls[1] == 0xFF) atom = cls[2] | (cls[3] << 8);
		else { Reader cr(data); cr.at = clsAt; clsName = cr.S(); }
		Bytes title;
		r.SzOrOrd(title);
		WORD extra = r.W();
		PutD(out, ItemStyle(atom, clsName, istyle, iex));
		PutD(out, iex & exStyleMask);
		PutW(out, ix); PutW(out, iy); PutW(out, icx); PutW(out, icy);
		PutW(out, id);
		if (atom) out.insert(out.end(), cls.begin(), cls.end());
		else PutS(out, ControlClass(clsName));
		out.insert(out.end(), title.begin(), title.end());
		PutW(out, extra);
		for (WORD e = 0; e < extra; ++e) out.push_back(r.B());
	}
	if (r.bad) { fprintf(stderr, "error: truncated DIALOG\n"); exit(1); }
	data = out;
}

// Returns false when the dialog was a classic DIALOG template (sanitized in place).
static bool ConvertDialog(const Id& name, Bytes& data)
{
	Reader r(data);
	WORD version = r.W(), signature = r.W();
	if (version != 1 || signature != 0xFFFF) {
		SanitizeDialog(name, data);
		return false;
	}
	Bytes out;
	r.D(); // helpID
	DWORD ex = r.D(), style = r.D();
	WORD count = r.W();
	short x = (short)r.W(), y = (short)r.W(), cx = (short)r.W(), cy = (short)r.W();
	printf("dialog %ls%u: %dx%d DLU\n", name.ordinal ? L"" : name.name.c_str(), name.ordinal ? name.number : 0, cx, cy);
	bool font = (style & DS_SETFONT) != 0;
	PutD(out, style & dialogStyleMask);
	PutD(out, ex & exStyleMask);
	PutW(out, count);
	PutW(out, x); PutW(out, y); PutW(out, cx); PutW(out, cy);
	r.SzOrOrd(out); // menu
	r.SzOrOrd(out); // class
	PutS(out, r.S()); // title
	if (font) {
		WORD points = r.W();
		r.W(); r.B(); r.B(); // weight, italic, charset
		PutW(out, points);
		PutS(out, Font(r.S()));
	}
	for (WORD i = 0; i < count && !r.bad; ++i) {
		r.Align(4);
		Align(out, 4);
		r.D(); // helpID
		DWORD iex = r.D(), istyle = r.D();
		short ix = (short)r.W(), iy = (short)r.W(), icx = (short)r.W(), icy = (short)r.W();
		DWORD id = r.D();
		Bytes cls;
		size_t clsAt = r.at;
		r.SzOrOrd(cls);
		WORD atom = 0;
		std::wstring clsName;
		if (cls.size() == 4 && cls[0] == 0xFF && cls[1] == 0xFF) atom = cls[2] | (cls[3] << 8);
		else { Reader cr(data); cr.at = clsAt; clsName = cr.S(); }
		Bytes title;
		r.SzOrOrd(title);
		WORD extra = r.W();
		PutD(out, ItemStyle(atom, clsName, istyle, iex));
		PutD(out, iex & exStyleMask);
		PutW(out, ix); PutW(out, iy); PutW(out, icx); PutW(out, icy);
		if (id > 0xFFFF && id != 0xFFFFFFFF) { fprintf(stderr, "warning: control id %lu truncated\n", id); ++warnings; }
		PutW(out, (WORD)id);
		if (atom) out.insert(out.end(), cls.begin(), cls.end());
		else PutS(out, ControlClass(clsName));
		out.insert(out.end(), title.begin(), title.end());
		PutW(out, extra);
		for (WORD e = 0; e < extra; ++e) out.push_back(r.B());
	}
	if (r.bad) { fprintf(stderr, "error: truncated DIALOGEX\n"); exit(1); }
	data = out;
	return true;
}

static void MenuItems(Reader& r, Bytes& out, int depth)
{
	for (;;) {
		r.Align(4);
		DWORD type = r.D(), state = r.D(), id = r.D();
		WORD info = r.W();
		std::wstring text = r.S();
		if (r.bad) { fprintf(stderr, "error: truncated MENUEX\n"); exit(1); }
		WORD flags = 0;
		if (type & MFT_SEPARATOR) { flags = 0; text.clear(); id = 0; }
		if (state & MFS_GRAYED) flags |= MF_GRAYED;
		if (state & MFS_CHECKED) flags |= MF_CHECKED;
		if (type & MFT_MENUBARBREAK) flags |= MF_MENUBARBREAK;
		if (type & MFT_MENUBREAK) flags |= MF_MENUBREAK;
		if (type & MFT_RIGHTJUSTIFY) flags |= MF_HELP;
		if (info & 0x80) flags |= MF_END;
		if (info & 0x01) {
			PutW(out, flags | MF_POPUP);
			PutS(out, text);
			r.Align(4);
			r.D(); // helpID
			MenuItems(r, out, depth + 1);
		} else {
			PutW(out, flags);
			PutW(out, (WORD)id);
			PutS(out, text);
		}
		if (info & 0x80) return;
	}
}

static bool ConvertMenu(Bytes& data)
{
	Reader r(data);
	WORD version = r.W(), offset = r.W();
	if (version != 1) return false;
	r.at = 4 + offset;
	Bytes out;
	PutW(out, 0); PutW(out, 0);
	MenuItems(r, out, 0);
	data = out;
	return true;
}

static bool Convert(Resource& res)
{
	if (res.type.ordinal && res.type.number == 24) return false;   // RT_MANIFEST
	if (res.type.ordinal && res.type.number == 5) ConvertDialog(res.name, res.data);
	if (res.type.ordinal && res.type.number == 4) { if (ConvertMenu(res.data)) printf("menu %u: MENUEX converted\n", res.name.number); }
	return true;
}

static void PutId(Bytes& b, const Id& id)
{
	if (id.ordinal) { PutW(b, 0xFFFF); PutW(b, id.number); }
	else PutS(b, id.name);
}

static void Write(const char* path, const std::vector<Resource>& list)
{
	Bytes file;
	// empty first entry
	PutD(file, 0); PutD(file, 32); PutW(file, 0xFFFF); PutW(file, 0); PutW(file, 0xFFFF); PutW(file, 0);
	PutD(file, 0); PutW(file, 0); PutW(file, 0); PutD(file, 0); PutD(file, 0);
	for (size_t i = 0; i < list.size(); ++i) {
		const Resource& res = list[i];
		Bytes header;
		PutId(header, res.type);
		PutId(header, res.name);
		Align(header, 4);
		PutD(header, 0); PutW(header, res.flags); PutW(header, res.language); PutD(header, 0); PutD(header, 0);
		PutD(file, (DWORD)res.data.size());
		PutD(file, (DWORD)header.size() + 8);
		file.insert(file.end(), header.begin(), header.end());
		file.insert(file.end(), res.data.begin(), res.data.end());
		Align(file, 4);
	}
	FILE* f = fopen(path, "wb");
	if (!f || fwrite(&file[0], 1, file.size(), f) != file.size()) { fprintf(stderr, "error: cannot write %s\n", path); exit(1); }
	fclose(f);
}

static std::vector<Resource> ReadRes(const char* path)
{
	std::vector<Resource> list;
	FILE* f = fopen(path, "rb");
	if (!f) { fprintf(stderr, "error: cannot read %s\n", path); exit(1); }
	Bytes all;
	BYTE buf[65536];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0) all.insert(all.end(), buf, buf + n);
	fclose(f);
	size_t at = 0;
	while (at + 32 <= all.size()) {
		Bytes hdr(all.begin() + at, all.end());
		Reader r(hdr);
		DWORD dataSize = r.D(), headerSize = r.D();
		Resource res;
		res.type = r.SzOrOrdId();
		res.name = r.SzOrOrdId();
		r.Align(4);
		r.D();
		res.flags = r.W();
		res.language = r.W();
		size_t data = at + headerSize;
		if (data + dataSize > all.size()) { fprintf(stderr, "error: bad .res\n"); exit(1); }
		res.data.assign(all.begin() + data, all.begin() + data + dataSize);
		if (dataSize || !(res.type.ordinal && res.type.number == 0)) list.push_back(res);
		at = data + dataSize;
		at = (at + 3) & ~(size_t)3;
	}
	return list;
}

static std::vector<Resource>* g_list;

static Id MakeId(LPCWSTR p)
{
	Id id; id.ordinal = IS_INTRESOURCE(p) != 0; id.number = id.ordinal ? (WORD)(ULONG_PTR)p : 0;
	if (!id.ordinal) id.name = p;
	return id;
}

static BOOL CALLBACK Lang(HMODULE module, LPCWSTR type, LPCWSTR name, WORD lang, LONG_PTR)
{
	HRSRC found = FindResourceExW(module, type, name, lang);
	HGLOBAL loaded = found ? LoadResource(module, found) : NULL;
	DWORD size = found ? SizeofResource(module, found) : 0;
	const BYTE* p = loaded ? (const BYTE*)LockResource(loaded) : NULL;
	if (!p && size) { fprintf(stderr, "error: cannot load a resource\n"); exit(1); }
	Resource res;
	res.type = MakeId(type);
	res.name = MakeId(name);
	res.language = lang;
	res.flags = 0x1030;
	if (res.type.ordinal && (res.type.number == 1 || res.type.number == 3 || res.type.number == 12 || res.type.number == 14)) res.flags = 0x1010;
	res.data.assign(p, p + size);
	g_list->push_back(res);
	return TRUE;
}

static BOOL CALLBACK Name(HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR)
{
	EnumResourceLanguagesW(module, type, name, Lang, 0);
	return TRUE;
}

static BOOL CALLBACK Type(HMODULE module, LPWSTR type, LONG_PTR)
{
	EnumResourceNamesW(module, type, Name, 0);
	return TRUE;
}

static std::vector<Resource> ReadPe(const char* path)
{
	std::vector<Resource> list;
	g_list = &list;
	HMODULE module = LoadLibraryExA(path, NULL, LOAD_LIBRARY_AS_DATAFILE);
	if (!module) { fprintf(stderr, "error: cannot load %s\n", path); exit(1); }
	EnumResourceTypesW(module, Type, 0);
	FreeLibrary(module);
	return list;
}

int main(int argc, char** argv)
{
	if (argc != 4) { fprintf(stderr, "usage: w32sres res|pe <in> <out.res>\n"); return 2; }
	std::vector<Resource> in = !strcmp(argv[1], "pe") ? ReadPe(argv[2]) : ReadRes(argv[2]);
	std::vector<Resource> out;
	for (size_t i = 0; i < in.size(); ++i) if (Convert(in[i])) out.push_back(in[i]);
	Write(argv[3], out);
	printf("%u resources written, %d warnings\n", (unsigned)out.size(), warnings);
	return 0;
}
