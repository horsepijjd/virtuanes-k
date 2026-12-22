//
// Language plugin support
//
#include "VirtuaNESres.h"

#include "Pathlib.h"
#include "DebugOut.h"

#include "Plugin.h"

#pragma	comment(lib, "version.lib")

typedef	INT	(__cdecl *GETVLPVERSION)();
typedef	void	(__cdecl *GETVLPLANGUAGE)( LPSTR );
typedef LCID	(__cdecl *GETVLPLOCALEID)();

INT	CPlugin::m_PluginID = 0;
INT	CPlugin::m_PluginNum = 0;
CPlugin::PLUGIN	CPlugin::m_Plugin[PLUGIN_MAX];

HINSTANCE CPlugin::LoadPlugin()
{
	return	LoadPluginID( m_PluginID );
}

HINSTANCE CPlugin::LoadPluginID( INT nID )
{
#ifdef VNK_W32S
	// Win32s and Windows NT 3.1 have no LOAD_LIBRARY_AS_DATAFILE; the plug-in is a resource DLL.
	return ::LoadLibrary( m_Plugin[nID].Path );
#else
	return ::LoadLibraryEx( m_Plugin[nID].Path, NULL, LOAD_LIBRARY_AS_DATAFILE );
#endif
}

BOOL	CPlugin::FindPlugin( LPCSTR lpModulePath )
{
	m_PluginNum = 0;

	string	Path = CPathlib::MakePath( lpModulePath, "*.vlp" );

	WIN32_FIND_DATA	find;
	HANDLE hFind = ::FindFirstFile( Path.c_str(), &find );
	if( hFind == INVALID_HANDLE_VALUE )
		return	FALSE;

	HINSTANCE	hDLL;
	GETVLPVERSION	GetVlpVersion = NULL;
	GETVLPLANGUAGE	GetVlpLanguage = NULL;
	GETVLPLOCALEID	GetVlpLocaleID = NULL;

	BOOL	bFind = TRUE;
	while( bFind ) {
		string fullPath = CPathlib::MakePath(lpModulePath, find.cFileName);
		if (!lstrcmpi(find.cFileName, "English.vlp")) {
			m_Plugin[m_PluginNum].LocaleID = 0x0409;
			lstrcpyn(m_Plugin[m_PluginNum].Path, fullPath.c_str(), MAX_PATH);
			lstrcpy(m_Plugin[m_PluginNum++].Language, "English");
			bFind = FindNextFile(hFind, &find);
			if (m_PluginNum == PLUGIN_MAX) break;
			continue;
		}
		DWORD	dwHandle;
		DWORD	dwSize = ::GetFileVersionInfoSize( const_cast<LPSTR>(fullPath.c_str()), &dwHandle );

		if( dwSize && (hDLL = ::LoadLibrary( fullPath.c_str() )) ) {
			GetVlpVersion  = (GETVLPVERSION) ::GetProcAddress( hDLL, "GetVlpVersion" );
			GetVlpLanguage = (GETVLPLANGUAGE)::GetProcAddress( hDLL, "GetVlpLanguage" );
			GetVlpLocaleID = (GETVLPLOCALEID)::GetProcAddress( hDLL, "GetVlpLocaleID" );

			if( !(!GetVlpVersion || !GetVlpLanguage || !GetVlpLocaleID) ) {
				INT	ver = GetVlpVersion();

				if( ver >= VIRTUANES_PLUGIN_VERSION ) {
					m_Plugin[m_PluginNum].LocaleID = GetVlpLocaleID();
					string	Path = CPathlib::MakePath( lpModulePath, find.cFileName );
					::strcpy( m_Plugin[m_PluginNum].Path, Path.c_str() );
					GetVlpLanguage( m_Plugin[m_PluginNum].Language );
					m_PluginNum++;
				}
			}

			::FreeLibrary( hDLL );
		}

		bFind = ::FindNextFile( hFind, &find );

		if( m_PluginNum >= PLUGIN_MAX )
			break;
	}

	::FindClose( hFind );

	LCID	lcid = ::GetUserDefaultLCID();
	for( INT no = 0; no < m_PluginNum; no++ ) {
		if( m_Plugin[no].LocaleID == lcid ) {
			m_PluginID = no;
			return	TRUE;
		}
	}

	return m_PluginNum != 0;
}

