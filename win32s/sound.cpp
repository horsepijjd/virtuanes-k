// CDirectSound for the Win32s / Windows NT 3.1 build: the emulator's sound stream through waveOut.
// DirectSound.cpp keeps CWaveData and the rate tables; the DirectSound object code there is not
// compiled (VNK_W32S).
//
// The emulator asks for one block (m_dwDSBlockSize bytes) at a time, as with DirectSound, but here
// a block is handed out only while fewer than m_dwWaveTarget blocks wait in the driver's queue, so
// the queue length sets the latency. Finished blocks are found by WHDR_DONE or, as Win32s may not
// copy the flag back into the 32-bit header, by the device position. No callbacks: they would run
// at interrupt time on Windows 3.1.
#include "DebugOut.h"
#include "DirectSound.h"

void CDirectSound::W32s_Construct()
{
	m_lpDS = NULL;
	m_lpDSPrimary = NULL;
	m_lpDSStream = NULL;
	m_SampleRate.Rate = 22050;
	m_SampleRate.Bits = 16;
	m_BufferSize = 1;
	m_bStreamPlay = FALSE;
	m_bStreamPause = FALSE;
	for (INT i = 0; i < ESF_FILE_MAX; i++) m_pEsfDSBuffer[i] = NULL;
	m_hWnd = NULL;
	m_hWaveOut = NULL;
	m_pWaveData = NULL;
	m_dwWaveBlocks = m_dwWaveQueued = m_dwWaveHead = m_dwWaveTarget = m_dwWaveWritten = 0;
	m_bWaveLocked = FALSE;
	m_dwDSBufferSize = m_dwDSBlockSize = m_dwDSBlockNum = m_dwDSLastBlock = 0;
	ZeroMemory(m_WaveHeader, sizeof(m_WaveHeader));
}

BOOL CDirectSound::W32s_InitialDSound(HWND hWnd)
{
	m_hWnd = hWnd;
	// Succeeds without a wave device: the emulator then runs silently.
	return TRUE;
}

void CDirectSound::W32s_ReleaseDSound()
{
	ReleaseEsfBuffer();
	ReleaseBuffer();
	m_hWnd = NULL;
}

BOOL CDirectSound::W32s_InitialBuffer()
{
	ReleaseBuffer();
	if (!waveOutGetNumDevs()) { W32sTrace("no wave output device"); return TRUE; }

	WAVEFORMATEX format;
	ZeroMemory(&format, sizeof(format));
	format.wFormatTag = WAVE_FORMAT_PCM;
	format.nChannels = 1;
	format.nSamplesPerSec = m_SampleRate.Rate;
	format.wBitsPerSample = (WORD)m_SampleRate.Bits;
	format.nBlockAlign = (WORD)(m_SampleRate.Bits / 8);
	format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

	if (m_BufferSize < 1) m_BufferSize = 1;
	// Blocks of 1/60 s per buffer-size step, as the DirectSound code computes them.
	m_dwDSBlockSize = format.nAvgBytesPerSec * m_BufferSize / 60;
	m_dwDSBlockSize -= m_dwDSBlockSize % format.nBlockAlign;
	m_dwDSBlockNum = WAVE_BLOCKS;
	m_dwWaveBlocks = WAVE_BLOCKS;
	m_dwDSBufferSize = m_dwDSBlockSize * m_dwWaveBlocks;
	// About 100 ms queued, never fewer than 3 blocks: Windows 3.1 drivers starve on less.
	m_dwWaveTarget = (format.nAvgBytesPerSec / 10 + m_dwDSBlockSize - 1) / m_dwDSBlockSize;
	if (m_dwWaveTarget < 3) m_dwWaveTarget = 3;
	if (m_dwWaveTarget > m_dwWaveBlocks - 2) m_dwWaveTarget = m_dwWaveBlocks - 2;

	MMRESULT opened = waveOutOpen(&m_hWaveOut, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL);
	W32sTrace("waveOutOpen %lu Hz %u bit, block %lu bytes, %lu queued: result %u (%u devices)", format.nSamplesPerSec, format.wBitsPerSample, m_dwDSBlockSize, m_dwWaveTarget, opened, waveOutGetNumDevs());
	if (opened != MMSYSERR_NOERROR) {
		m_hWaveOut = NULL;
		DEBUGOUT("waveOutOpen failed\n");
		return TRUE;
	}
	m_pWaveData = (LPBYTE)GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, m_dwDSBufferSize);
	if (!m_pWaveData) {
		waveOutClose(m_hWaveOut);
		m_hWaveOut = NULL;
		return TRUE;
	}
	ZeroMemory(m_WaveHeader, sizeof(m_WaveHeader));
	m_dwWaveQueued = m_dwWaveHead = m_dwWaveWritten = 0;
	return TRUE;
}

void CDirectSound::W32s_ReleaseBuffer()
{
	StreamStop();
	if (m_hWaveOut) {
		waveOutReset(m_hWaveOut);
		for (DWORD i = 0; i < m_dwWaveBlocks; i++) {
			if (m_WaveHeader[i].dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(m_hWaveOut, &m_WaveHeader[i], sizeof(WAVEHDR));
		}
		waveOutClose(m_hWaveOut);
		m_hWaveOut = NULL;
	}
	if (m_pWaveData) {
		GlobalFree((HGLOBAL)m_pWaveData);
		m_pWaveData = NULL;
	}
	m_dwWaveQueued = m_dwWaveHead = 0;
}

BOOL CDirectSound::W32s_SetSamplingRate(DWORD rate, DWORD bits)
{
	for (INT i = 0; m_SampleRateTable[i].Rate != 0; i++) {
		if (m_SampleRateTable[i].Rate == rate && m_SampleRateTable[i].Bits == bits) {
			m_SampleRate.Rate = rate;
			m_SampleRate.Bits = bits;
			return TRUE;
		}
	}
	return FALSE;
}

void CDirectSound::W32s_GetSamplingRate(DWORD& rate, DWORD& bits)
{
	rate = m_SampleRate.Rate;
	bits = m_SampleRate.Bits;
}

DWORD CDirectSound::WavePlayedBytes()
{
	MMTIME time;
	time.wType = TIME_BYTES;
	if (waveOutGetPosition(m_hWaveOut, &time, sizeof(time)) != MMSYSERR_NOERROR) return 0;
	switch (time.wType) {
		case TIME_BYTES: return time.u.cb;
		case TIME_SAMPLES: return time.u.sample * (m_SampleRate.Bits / 8);
		case TIME_MS: return (DWORD)((double)time.u.ms * m_SampleRate.Rate / 1000.0) * (m_SampleRate.Bits / 8);
	}
	return 0;
}

// Takes finished blocks off the front of the queue.
void CDirectSound::WaveCollect()
{
	if (!m_hWaveOut || !m_dwWaveQueued) return;
	DWORD played = WavePlayedBytes();
	while (m_dwWaveQueued) {
		WAVEHDR& header = m_WaveHeader[m_dwWaveHead];
		BOOL finished = (header.dwFlags & WHDR_DONE) || (LONG)(played - m_dwWaveBlockEnd[m_dwWaveHead]) >= 0;
		if (!finished) break;
		if (waveOutUnprepareHeader(m_hWaveOut, &header, sizeof(WAVEHDR)) == WAVERR_STILLPLAYING) break;
		header.dwFlags = 0;
		m_dwWaveHead = (m_dwWaveHead + 1) % m_dwWaveBlocks;
		m_dwWaveQueued--;
	}
}

BOOL CDirectSound::WaveQueue(DWORD block)
{
	WAVEHDR& header = m_WaveHeader[block];
	ZeroMemory(&header, sizeof(header));
	header.lpData = (LPSTR)(m_pWaveData + block * m_dwDSBlockSize);
	header.dwBufferLength = m_dwDSBlockSize;
	if (waveOutPrepareHeader(m_hWaveOut, &header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) return FALSE;
	if (waveOutWrite(m_hWaveOut, &header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
		waveOutUnprepareHeader(m_hWaveOut, &header, sizeof(WAVEHDR));
		return FALSE;
	}
	m_dwWaveWritten += m_dwDSBlockSize;
	static DWORD blocks = 0;
	if (++blocks % 300 == 1) W32sTrace("sound: %lu blocks written, %lu queued, %lu bytes played", blocks, m_dwWaveQueued + 1, WavePlayedBytes());
	m_dwWaveBlockEnd[block] = m_dwWaveWritten;
	m_dwWaveQueued++;
	return TRUE;
}

// The wave device may be busy (Windows' startup sound, another program): StreamPlay and the
// stream keep trying to open it every two seconds.
static bool wantStream = false;
static DWORD lastOpenTry = 0;

void CDirectSound::W32s_StreamPlay()
{
	wantStream = true;
	if (!m_hWaveOut && waveOutGetNumDevs()) { lastOpenTry = timeGetTime(); InitialBuffer(); wantStream = true; }
	if (!m_hWaveOut || m_bStreamPlay) return;
	waveOutReset(m_hWaveOut);
	m_dwWaveQueued = m_dwWaveHead = m_dwWaveWritten = 0;
	m_bStreamPlay = TRUE;
	m_bStreamPause = FALSE;
	// Start with one block of silence so the first frames do not underrun.
	FillMemory(m_pWaveData, m_dwDSBlockSize, (BYTE)(m_SampleRate.Bits == 8 ? 128 : 0));
	WaveQueue(0);
}

void CDirectSound::W32s_StreamStop()
{
	wantStream = false;
	if (!m_hWaveOut || !m_bStreamPlay) return;
	m_bStreamPlay = FALSE;
	m_bStreamPause = FALSE;
	waveOutReset(m_hWaveOut);
	for (DWORD i = 0; i < m_dwWaveBlocks; i++) {
		if (m_WaveHeader[i].dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(m_hWaveOut, &m_WaveHeader[i], sizeof(WAVEHDR));
		m_WaveHeader[i].dwFlags = 0;
	}
	m_dwWaveQueued = m_dwWaveHead = 0;
}

void CDirectSound::W32s_StreamPause()
{
	if (!m_hWaveOut || !m_bStreamPlay || m_bStreamPause) return;
	m_bStreamPause = TRUE;
	waveOutPause(m_hWaveOut);
}

void CDirectSound::W32s_StreamResume()
{
	if (!m_hWaveOut || !m_bStreamPlay || !m_bStreamPause) return;
	m_bStreamPause = FALSE;
	waveOutRestart(m_hWaveOut);
}

BOOL CDirectSound::W32s_GetStreamLockPosition(LPDWORD lpdwStart, LPDWORD lpdwSize)
{
	if (!m_hWaveOut && wantStream && waveOutGetNumDevs() && timeGetTime() - lastOpenTry > 2000) {
		lastOpenTry = timeGetTime();
		InitialBuffer();
		wantStream = true;
		if (m_hWaveOut) StreamPlay();
	}
	if (!m_hWaveOut || !m_bStreamPlay || m_bStreamPause) return FALSE;
	WaveCollect();
	if (m_dwWaveQueued >= m_dwWaveTarget || m_dwWaveQueued >= m_dwWaveBlocks) return FALSE;
	DWORD block = (m_dwWaveHead + m_dwWaveQueued) % m_dwWaveBlocks;
	*lpdwStart = block * m_dwDSBlockSize;
	*lpdwSize = m_dwDSBlockSize;
	return TRUE;
}

BOOL CDirectSound::W32s_StreamLock(DWORD dwWriteCursor, DWORD dwWriteBytes, LPVOID* lplpvPtr1, LPDWORD lpdwBytes1, LPVOID* lplpvPtr2, LPDWORD lpdwBytes2, DWORD)
{
	if (!m_pWaveData || dwWriteCursor + dwWriteBytes > m_dwDSBufferSize) return FALSE;
	*lplpvPtr1 = m_pWaveData + dwWriteCursor;
	*lpdwBytes1 = dwWriteBytes;
	if (lplpvPtr2) *lplpvPtr2 = NULL;
	if (lpdwBytes2) *lpdwBytes2 = 0;
	m_bWaveLocked = TRUE;
	return TRUE;
}

BOOL CDirectSound::W32s_StreamUnlock(LPVOID lpvPtr1, DWORD, LPVOID, DWORD)
{
	if (!m_bWaveLocked) return FALSE;
	m_bWaveLocked = FALSE;
	DWORD block = (DWORD)((LPBYTE)lpvPtr1 - m_pWaveData) / m_dwDSBlockSize;
	return WaveQueue(block);
}

// External sound files (some Famicom titles) need a second stream: not available here.
BOOL CDirectSound::W32s_LoadEsf(LPCSTR, INT) { return FALSE; }
BOOL CDirectSound::W32s_EsfPlay(INT) { return FALSE; }
BOOL CDirectSound::W32s_EsfPlayLoop(INT) { return FALSE; }
BOOL CDirectSound::W32s_EsfStop(INT) { return FALSE; }
void CDirectSound::W32s_EsfAllStop() {}
BOOL CDirectSound::W32s_CreateESFBuffer(INT, WAVEFORMATEX*, LPVOID, DWORD) { return FALSE; }
void CDirectSound::W32s_ReleaseEsfBuffer()
{
	for (INT i = 0; i < ESF_FILE_MAX; i++) m_EsfWaveFile[i].Free();
}
