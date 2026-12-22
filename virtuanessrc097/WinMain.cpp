#define	INITGUID
#define	WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <crtdbg.h>

#include <string>
#ifdef VNK_W32S
#include <memory>
#endif
using namespace std;

#include "DebugOut.h"
#include "VirtuaNESres.h"

#include "App.h"
#include "Registry.h"
#include "Pathlib.h"
#include "MMTimer.h"

#include "Wnd.h"
#include "WndHook.h"
#include "MainFrame.h"
#include "AviConvDlg.h"
#include "Plugin.h"
#include "Config.h"
#include "Recent.h"

#include "DirectDraw.h"
#include "DirectSound.h"
#include "DirectInput.h"

#include "SimpleVirusChecker.h"

static const char aviPrefix[] = "--avi-convert ";

INT WINAPI WinMain( HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, INT nCmdShow )
{
#if	_DEBUG
	// メモリリーク検出
	int	Flag = _CrtSetDbgFlag( _CRTDBG_REPORT_FLAG );
	Flag |= _CRTDBG_LEAK_CHECK_DF;
	Flag &= ~_CRTDBG_CHECK_ALWAYS_DF;
	_CrtSetDbgFlag( Flag );
#endif

	// 簡易ウィルスチェック
	W32S_TRACE(("WinMain"));
	if( SimpleVirusChecker() > 0 ) {
		if( ::GetUserDefaultLCID() == 0x0411 ) {
			if( ::MessageBox( NULL, "このPCはウィルスプログラムに感染している可能性があります。\n"
						"危険ですのでなるべく早急にウィルスチェックを行って下さい。\n\n"
						"それでも実行しますか？", "VirtuaNES 簡易ウィルスチェッカー", MB_ICONWARNING|MB_YESNO|MB_DEFBUTTON2 ) == IDNO )
				return	-1L;
		} else {
			if( ::MessageBox( NULL, "This PC may be infected with a virus program!!!\n"
						"Should become danger, and please do a check to it immediately!!!\n\n"
						"Do execute even it?", "VirtuaNES simple virus checker", MB_ICONWARNING|MB_YESNO|MB_DEFBUTTON2 ) == IDNO )
				return	-1L;
		}
	}

	// メインフレームウインドウオブジェクト
#ifdef VNK_W32S
	// On the heap: the frame is about 70 KB, and the stack commit (all WinOS/2 gives) stays small.
	std::auto_ptr<CMainFrame> mainFrameHolder( new CMainFrame );
	CMainFrame&	MainFrame = *mainFrameHolder;
#else
	CMainFrame	MainFrame;
#endif

	// Accept a quoted ROM path followed by whitespace from a shell launcher.
	while (*lpCmdLine == ' ' || *lpCmdLine == '\t') ++lpCmdLine;
	size_t cmdLength = strlen(lpCmdLine);
	while (cmdLength && (lpCmdLine[cmdLength - 1] == ' ' || lpCmdLine[cmdLength - 1] == '\t'))
		lpCmdLine[--cmdLength] = 0;
	PathUnquoteSpaces(lpCmdLine);

	// Mutex
	HANDLE	hMutex = NULL;

	// アプリケーションインスタンス等の設定
	CHAR	szPath[ _MAX_PATH ];
	GetModuleFileName( hInstance, szPath, sizeof(szPath) );
	string	ModulePath = CPathlib::SplitPath( szPath );
	CApp::SetModulePath( ModulePath.c_str() );
	DEBUGOUT( "Module Path:\"%s\"\n", ModulePath.c_str() );

	CApp::SetInstance( hInstance );
	CApp::SetPrevInstance( hPrevInstance );
	CApp::SetCmdLine( lpCmdLine );
	CApp::SetCmdShow( nCmdShow );

//DEBUGOUT( "ThreadID:%08X\n", ::GetCurrentThreadId() );

//	CRegistry::SetRegistryKey( "Emulators\\VirtuaNES" );
	CRegistry::SetRegistryKey( VNK_INI_FILE );

	if( !CPlugin::FindPlugin( CApp::GetModulePath() ) ) {
		::MessageBox( NULL, "Language plug-in is not found.", "VirtuaNES", MB_ICONERROR|MB_OK );
		goto	_Error_Exit;
	}
	DEBUGOUT( "Plugin Path:\"%s\"\n", CPlugin::GetPluginPath() );
	DEBUGOUT( "Language   :\"%s\"\n", CPlugin::GetPluginLanguage() );
	DEBUGOUT( "LCID       :\"%d\" \"0x%04X\"\n", CPlugin::GetPluginLocaleID(), CPlugin::GetPluginLocaleID() );

	HINSTANCE hPlugin;
	if( !(hPlugin = CPlugin::LoadPlugin()) ) {
		::MessageBox( NULL, "Language plug-in load failed.", "VirtuaNES", MB_ICONERROR|MB_OK );
		goto	_Error_Exit;
	}
	CApp::SetPlugin( hPlugin );
	W32S_TRACE(("plugin loaded"));

	::InitCommonControls();

	// 設定のロード
	CRegistry::SetRegistryKey( VNK_INI_FILE );
	Config.Load();
	W32S_TRACE(("config loaded"));
	if (!strncmp(lpCmdLine, aviPrefix, sizeof(aviPrefix) - 1)) {
		char* args = lpCmdLine + sizeof(aviPrefix) - 1;
		Config.movie.bPlayChat = *args == '1';
		if (*args) ++args;
		while (*args == ' ') ++args;
		PathUnquoteSpaces(args);
		DirectDraw.SetScanlineColor(Config.graphics.nScanlineColor);
		if (Config.graphics.bPaletteFile) {
			string palette = CPathlib::CreatePath(CApp::GetModulePath(), Config.graphics.szPaletteFile);
			DirectDraw.SetPaletteFile(palette.c_str());
		} else DirectDraw.CalcPaletteTable();
		CAviConvDlg dialog;
		dialog.SetRomFile(args);
		dialog.DoModal(NULL);
		::FreeLibrary(CApp::GetPlugin());
		return 0;
	}
	CRecent::Load();

	// 二重起動の防止
	hMutex = ::CreateMutex( NULL, FALSE, VIRTUANES_MUTEX );
	if( ::GetLastError() == ERROR_ALREADY_EXISTS ) {
		::CloseHandle( hMutex );
		if( Config.general.bDoubleExecute ) {
			HWND	hWnd = ::FindWindow( VIRTUANES_WNDCLASS, NULL );
//			HWND	hWnd = ::FindWindow( VIRTUANES_WNDCLASS, VIRTUANES_CAPTION );

			CHAR	szTitle[256];
			::GetWindowText( hWnd, szTitle, sizeof(szTitle)-1 );

			// タイトルバーが同じかどうかチェック
			if( ::strncmp( szTitle, VIRTUANES_CAPTION, ::strlen(VIRTUANES_CAPTION) ) == 0 ) {
				// 起動していた方をフォアグラウンドにする
				::SetForegroundWindow( hWnd );

				// コマンドライン引数があるなら動作中のVirtuaNESのウインドウにファイル名
				// メッセージを送りつけてそちらで動作させる
				// (当然の様に対応バージョンでないとダメ)
				if( ::strlen( lpCmdLine ) > 0 ) {
					CHAR	szCmdLine[_MAX_PATH];
					::lstrcpyn( szCmdLine, lpCmdLine, sizeof(szCmdLine) );
					::PathUnquoteSpaces( szCmdLine );

					COPYDATASTRUCT	cds;
					cds.dwData = 0;
					cds.lpData = (void*)szCmdLine;
					cds.cbData = ::strlen(szCmdLine)+1; //  終端のNULLも送る
					//  文字列送信
					::SendMessage( hWnd, WM_COPYDATA, (WPARAM)NULL, (LPARAM)&cds );
				}

				// 終了
				goto	_DoubleExecute_Exit;
			}
		}
	}

	W32S_TRACE(("creating main window"));
	if( !MainFrame.Create(NULL) )
		goto	_Error_Exit;
	DEBUGOUT( "CreateWindow ok.\n" );

	// メインウインドウの表示
	::ShowWindow( CApp::GetHWnd(), CApp::GetCmdShow() );
	::UpdateWindow( CApp::GetHWnd() );
	W32S_TRACE(("main window shown"));

	// フック
	CWndHook::Initialize();
#ifdef VNK_W32S
	// Dialogs larger than the screen (320x240 and up) get scroll bars (win32s/fit.cpp).
	void W32sFitDialogsInstall();
	W32sFitDialogsInstall();
	// Option > Small GUI (320x240): dialogs in Small Fonts (win32s/fallbacks.cpp).
	void W32sSmallGuiInstall(HWND main);
	W32sSmallGuiInstall( CApp::GetHWnd() );
#endif

	// ランチャー同時起動
	if( Config.general.bStartupLauncher ) {
		::PostMessage( CApp::GetHWnd(), WM_COMMAND, ID_LAUNCHER, 0 );
	}

	// コマンドライン
	if( ::strlen( lpCmdLine ) > 0 ) {
		LPSTR	pCmd = lpCmdLine;
		if( lpCmdLine[0] == '"' ) {	// Shell execute!!
			lpCmdLine++;
			if( lpCmdLine[::strlen( lpCmdLine )-1] == '"' ) {
				lpCmdLine[::strlen( lpCmdLine )-1] = '\0';
			}
		}
	}

	if( ::strlen( lpCmdLine ) > 0 ) {
		::PostMessage( CApp::GetHWnd(), WM_VNS_COMMANDLINE, 0, (LPARAM)lpCmdLine );
	}

	MSG	msg;
	BOOL	bRet;
#ifdef VNK_W32S
	// No emulator thread: run frames whenever the queue is empty.
	for( ;; ) {
		if( !::PeekMessage( &msg, NULL, 0, 0, PM_REMOVE ) ) {
			CEmuThread::Wait( Emu.Idle() );
			continue;
		}
		if( msg.message == WM_QUIT )
			break;
		void W32sInputMessage( const MSG* msg );
		W32sInputMessage( &msg );
		bRet = TRUE;
#else
	while( (bRet = ::GetMessage( &msg, NULL, 0, 0 )) != 0 ) {
#endif
		// エラー？
		if( bRet == -1 )
			break;
		// メインウインドウのメッセージフィルタリング
		if( CApp::GetHWnd() == msg.hwnd ) {
			CWnd* pWnd = (CWnd*)::GetWindowLongPtr( msg.hwnd, GWLP_USERDATA );
			if( pWnd ) {
				if( pWnd->PreTranslateMessage( &msg ) )
					continue;
			}
		}
		if( CWndList::IsDialogMessage( &msg ) )
			continue;
		::TranslateMessage( &msg );
		::DispatchMessage( &msg );
	}
	// フック
	CWndHook::Release();

	// 設定の保存
	CRegistry::SetRegistryKey( VNK_INI_FILE );
	Config.Save();
	CRecent::Save();

	// DirectX系破棄
	DirectDraw.ReleaseDDraw();
	DirectSound.ReleaseDSound();
	DirectInput.ReleaseDInput();

	if( hMutex )
		::ReleaseMutex( hMutex );
	CLOSEHANDLE( hMutex );

_DoubleExecute_Exit:
	::FreeLibrary( CApp::GetPlugin() );

	return	msg.wParam;

_Error_Exit:
	W32S_TRACE(("error exit"));
	// DirectX系破棄
	DirectDraw.ReleaseDDraw();
	DirectSound.ReleaseDSound();
	DirectInput.ReleaseDInput();

	if( CApp::GetPlugin() ) {
		::FreeLibrary( CApp::GetPlugin() );
	}

	return	-1;
}

