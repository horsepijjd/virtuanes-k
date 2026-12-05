#ifndef VIRTUANES_AVI_AUDIO_H
#define VIRTUANES_AVI_AUDIO_H

#include "AviContainer.h"
#include <mmsystem.h>
#include <mmreg.h>
#include <msacm.h>

class AviAudio
{
public:
    AviAudio();
    ~AviAudio();
    MMRESULT Choose(HWND parent, const WAVEFORMATEX& pcm);
    bool Matches(const WAVEFORMATEX& pcm) const;
    bool Start(bool trim);
    bool Write(AviContainer& output, const BYTE* data, DWORD size);
    bool Finish(AviContainer& output);
    void Stop();
    const AviTrackFormat& Format() const { return format; }
    DWORD DelaySamples() const { return delay; }

private:
    bool Flush(AviContainer& output, bool end);
    bool WritePackets(AviContainer& output);
    WAVEFORMATEX* Destination() { return reinterpret_cast<WAVEFORMATEX*>(&destination[0]); }

    WAVEFORMATEX source;
    std::vector<BYTE> destination;
    AviTrackFormat format;
    HACMSTREAM stream;
    DWORD inputBlock, delay, skipBytes;
    bool direct, started;
    std::vector<BYTE> pending, converted, packets;

    AviAudio(const AviAudio&);
    AviAudio& operator=(const AviAudio&);
};

#endif
