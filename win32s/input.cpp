// CDirectInput for the Win32s / Windows NT 3.1 build. DirectInput.cpp keeps the key name tables
// and SearchKeyName; the DirectInput object code there is not compiled (VNK_W32S).
//  * Keyboard: GetKeyboardState, translated from virtual keys to the DIK_ scan codes the
//    configuration stores. The message loop runs every frame, so the state is current.
//  * Joysticks: the multimedia joystick API (joyGetDevCaps/joyGetPos), which Win32s passes to the
//    Windows 3.1 joystick driver (IBMJOY.DRV, KPJOY.DRV ...) and Windows NT/95 to theirs.
//    Axes are scaled to the -10000..10000 range DirectInput was given.
#include "DebugOut.h"
#include "DirectInput.h"
#include "Config.h"

CDirectInput::CDirectInput()
{
	m_lpDI = NULL;
	m_lpKeyboard = NULL;
	m_nJoystickNum = 0;
	m_bInitialized = FALSE;
	ZEROMEMORY(m_lpJoystick, sizeof(m_lpJoystick));
	ZEROMEMORY(m_Sw, sizeof(m_Sw));
	ZEROMEMORY(m_JoyAxisMode, sizeof(m_JoyAxisMode));
	ZEROMEMORY(m_JoyAxis, sizeof(m_JoyAxis));
	ZEROMEMORY(m_JoyID, sizeof(m_JoyID));
	ZEROMEMORY(m_JoyCaps, sizeof(m_JoyCaps));
	ZEROMEMORY(m_VkToDik, sizeof(m_VkToDik));
}

CDirectInput::~CDirectInput()
{
	ReleaseDInput();
}

BOOL CDirectInput::AddJoystickDevice(GUID)
{
	return FALSE;
}

BOOL CDirectInput::InitialDInput(HWND, HINSTANCE)
{
	// Scan codes of the main keyboard block come from the keyboard driver; keys whose DIK_ code
	// has the extended bit (0x80) cannot be told apart by MapVirtualKey on Windows 3.1.
	for (INT vk = 1; vk < 256; vk++) {
		UINT scan = MapVirtualKey(vk, 0);
		if (scan > 0 && scan < 0x80) m_VkToDik[vk][0] = (BYTE)scan;
	}
	static const BYTE extended[][3] = {
		{ VK_INSERT, DIK_INSERT, 0 }, { VK_DELETE, DIK_DELETE, 0 }, { VK_HOME, DIK_HOME, 0 }, { VK_END, DIK_END, 0 },
		{ VK_PRIOR, DIK_PRIOR, 0 }, { VK_NEXT, DIK_NEXT, 0 }, { VK_UP, DIK_UP, 0 }, { VK_DOWN, DIK_DOWN, 0 },
		{ VK_LEFT, DIK_LEFT, 0 }, { VK_RIGHT, DIK_RIGHT, 0 }, { VK_DIVIDE, DIK_DIVIDE, 0 },
		{ VK_SNAPSHOT, DIK_SYSRQ, 0 }, { VK_PAUSE, DIK_PAUSE, 0 }, { 0x5B, DIK_LWIN, 0 }, { 0x5C, DIK_RWIN, 0 },
		{ 0x5D, DIK_APPS, 0 }, { VK_SHIFT, DIK_LSHIFT, DIK_RSHIFT }, { VK_CONTROL, DIK_LCONTROL, DIK_RCONTROL },
		{ VK_MENU, DIK_LMENU, DIK_RMENU }, { VK_RETURN, DIK_RETURN, 0 }, { VK_NUMLOCK, DIK_NUMLOCK, 0 },
		{ VK_MULTIPLY, DIK_MULTIPLY, 0 }, { VK_SUBTRACT, DIK_SUBTRACT, 0 }, { VK_ADD, DIK_ADD, 0 },
		{ VK_DECIMAL, DIK_DECIMAL, 0 }, { VK_NUMPAD0, DIK_NUMPAD0, 0 }, { VK_NUMPAD1, DIK_NUMPAD1, 0 },
		{ VK_NUMPAD2, DIK_NUMPAD2, 0 }, { VK_NUMPAD3, DIK_NUMPAD3, 0 }, { VK_NUMPAD4, DIK_NUMPAD4, 0 },
		{ VK_NUMPAD5, DIK_NUMPAD5, 0 }, { VK_NUMPAD6, DIK_NUMPAD6, 0 }, { VK_NUMPAD7, DIK_NUMPAD7, 0 },
		{ VK_NUMPAD8, DIK_NUMPAD8, 0 }, { VK_NUMPAD9, DIK_NUMPAD9, 0 },
	};
	for (INT i = 0; i < sizeof(extended) / sizeof(extended[0]); i++) {
		m_VkToDik[extended[i][0]][0] = extended[i][1];
		m_VkToDik[extended[i][0]][1] = extended[i][2];
	}
	// MapVirtualKey also answers for the numeric keypad's navigation keys; drop the ones that
	// would report a scan code shared with a letter key on odd keyboard drivers.
	m_VkToDik[VK_CAPITAL][0] = 0;
	m_VkToDik[VK_SCROLL][0] = 0;

	m_nJoystickNum = 0;
	UINT devices = joyGetNumDevs();
	for (UINT id = 0; id < devices && m_nJoystickNum < DIJOYSTICK_MAX; id++) {
		JOYCAPS caps;
		ZeroMemory(&caps, sizeof(caps));
		if (joyGetDevCaps(id, &caps, sizeof(caps)) != JOYERR_NOERROR &&
		    joyGetDevCaps(id, &caps, FIELD_OFFSET(JOYCAPS, wRmin)) != JOYERR_NOERROR) continue;   // Windows 3.1 JOYCAPS
		JOYINFO info;
		if (joyGetPos(id, &info) != JOYERR_NOERROR) continue;
		if (caps.wXmax <= caps.wXmin) { caps.wXmin = 0; caps.wXmax = 65535; }
		if (caps.wYmax <= caps.wYmin) { caps.wYmin = 0; caps.wYmax = 65535; }
		INT n = m_nJoystickNum++;
		m_JoyID[n] = id;
		m_JoyCaps[n] = caps;
		m_lpJoystick[n] = (LPDIRECTINPUTDEVICE7)(INT_PTR)(id + 1);	// marks the slot as present
		CHAR name[64];
		if (caps.szPname[0]) wsprintf(name, "%s (%u)", caps.szPname, id + 1);
		else wsprintf(name, "Joystick %u", id + 1);
		m_JoyName[n] = name;
		DEBUGOUT("Joystick %u: %s\n", id, name);
	}
	m_bInitialized = TRUE;
	return TRUE;
}

void CDirectInput::ReleaseDInput()
{
	ZEROMEMORY(m_lpJoystick, sizeof(m_lpJoystick));
	m_nJoystickNum = 0;
	m_bInitialized = FALSE;
}

void CDirectInput::Acquire() {}
void CDirectInput::Unacquire() {}

// Keys seen as WM_KEYDOWN/WM_KEYUP in the message loop (W32sInputMessage). Posted key messages,
// which do not change GetKeyboardState, count too; cleared when the program is not active.
// A key pressed and released between two polls stays down for one poll (0x40), so short taps
// are not lost when a slow frame leaves both messages to the same message loop pass.
static BYTE messageKeys[256];
static BYTE messageUnpolled[256];

void W32sInputMessage(const MSG* msg)
{
	BYTE vk = (BYTE)(msg->wParam & 0xFF);
	if (msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN) { messageKeys[vk] = 0x80; messageUnpolled[vk] = 1; }
	else if (msg->message == WM_KEYUP || msg->message == WM_SYSKEYUP) messageKeys[vk] = messageUnpolled[vk] ? 0x40 : 0;
}

// -10000..10000 around center: an uncalibrated Windows 3.1 driver (IBMJOY) reports 0-65535 as
// its range but rests far from the middle, so the center is the first reading of each axis.
static LONG ScaleCentered(UINT value, UINT low, UINT high, UINT center)
{
	if (high <= low) return 0;
	if (center <= low || center >= high) center = low + (high - low) / 2;
	if (value >= center) return value >= high ? 10000 : (LONG)((double)(value - center) * 10000.0 / (double)(high - center));
	return value <= low ? -10000 : -(LONG)((double)(center - value) * 10000.0 / (double)(center - low));
}

static LONG Scale(UINT value, UINT low, UINT high)
{
	if (high <= low) return 0;
	if (value <= low) return -10000;
	if (value >= high) return 10000;
	return (LONG)(((double)(value - low) / (double)(high - low)) * 20000.0 - 10000.0);
}

void CDirectInput::Poll()
{
	ZEROMEMORY(m_Sw, sizeof(m_Sw));
	if (!m_bInitialized) return;

	BYTE keys[256];
	if (!GetActiveWindow()) ZEROMEMORY(messageKeys, sizeof(messageKeys));
	if (GetKeyboardState(keys)) {
		for (INT m = 0; m < 256; m++) {
			if (messageKeys[m]) keys[m] |= 0x80;
			if (messageKeys[m] == 0x40) messageKeys[m] = 0;
			messageUnpolled[m] = 0;
		}

		for (INT vk = 1; vk < 256; vk++) {
			if (!(keys[vk] & 0x80)) continue;
			if (m_VkToDik[vk][0]) m_Sw[m_VkToDik[vk][0]] = 0x80;
			if (m_VkToDik[vk][1]) m_Sw[m_VkToDik[vk][1]] = 0x80;
		}
	}

	for (INT i = 0; i < m_nJoystickNum; i++) {
		if (!m_lpJoystick[i]) continue;
		INT idx = 256 + i * 64;
		JOYINFO info;
		if (joyGetPos(m_JoyID[i], &info) != JOYERR_NOERROR) {
			ZEROMEMORY(m_JoyAxis[i], sizeof(m_JoyAxis[i]));
			continue;
		}
		const JOYCAPS& caps = m_JoyCaps[i];
		{
			static UINT lastButtons[16], lastX[16], lastY[16];
			if (i < 16 && (info.wButtons != lastButtons[i] || (info.wXpos > lastX[i] ? info.wXpos - lastX[i] : lastX[i] - info.wXpos) > (caps.wXmax - caps.wXmin) / 4
			               || (info.wYpos > lastY[i] ? info.wYpos - lastY[i] : lastY[i] - info.wYpos) > (caps.wYmax - caps.wYmin) / 4)) {
				W32S_TRACE(("joystick %d: x %u y %u buttons %X (x %u-%u, y %u-%u)", i, info.wXpos, info.wYpos, info.wButtons, caps.wXmin, caps.wXmax, caps.wYmin, caps.wYmax));
				lastButtons[i] = info.wButtons; lastX[i] = info.wXpos; lastY[i] = info.wYpos;
			}
		}
		static UINT centerX[16], centerY[16];
		static bool centered[16];
		if (i < 16 && !centered[i] && !info.wButtons) { centerX[i] = info.wXpos; centerY[i] = info.wYpos; centered[i] = true; }
		LONG x = i < 16 && centered[i] ? ScaleCentered(info.wXpos, caps.wXmin, caps.wXmax, centerX[i]) : Scale(info.wXpos, caps.wXmin, caps.wXmax);
		LONG y = i < 16 && centered[i] ? ScaleCentered(info.wYpos, caps.wYmin, caps.wYmax, centerY[i]) : Scale(info.wYpos, caps.wYmin, caps.wYmax);
		LONG z = caps.wZmax > caps.wZmin ? Scale(info.wZpos, caps.wZmin, caps.wZmax) : 0;
		m_JoyAxis[i][0] = x;
		m_JoyAxis[i][1] = y;
		m_JoyAxis[i][2] = z;
		m_JoyAxis[i][3] = m_JoyAxis[i][4] = m_JoyAxis[i][5] = 0;
		if (!(m_JoyAxisMode[i] & (1 << 0))) {
			if (x > 8000) m_Sw[idx + DI_XAXIS + 0] = 0x80;
			if (x < -8000) m_Sw[idx + DI_XAXIS + 1] = 0x80;
		}
		if (!(m_JoyAxisMode[i] & (1 << 1))) {
			if (y > 8000) m_Sw[idx + DI_YAXIS + 0] = 0x80;
			if (y < -8000) m_Sw[idx + DI_YAXIS + 1] = 0x80;
		}
		if (!(m_JoyAxisMode[i] & (1 << 2))) {
			if (z > 8000) m_Sw[idx + DI_ZAXIS + 0] = 0x80;
			if (z < -8000) m_Sw[idx + DI_ZAXIS + 1] = 0x80;
		}
		for (INT b = 0; b < 4; b++) {
			if (info.wButtons & (1 << b)) m_Sw[idx + DI_BUTTON + b] = 0x80;
		}
	}
}
