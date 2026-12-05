#ifndef VIRTUANES_AVI_WRITER_H
#define VIRTUANES_AVI_WRITER_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vfw.h>
#include <string>
#include "AviAudio.h"

class CAVIWriter
{
public:
    enum OpenResult { Opened, VideoError, AudioError, FileError };
    enum LagCorrection { DwStart, ExtraFrames, TrimAudio };

    CAVIWriter();
    ~CAVIWriter();
    OpenResult Open(const char* path, bool openDml, bool useAcm, LagCorrection correction = DwStart);
    bool Close();

    bool SelectVideoFormat(HWND parent);
    MMRESULT SelectAudioFormat(HWND parent) { return acm.Choose(parent, pcm); }
    bool HasAudioFormat() const { return acm.Matches(pcm); }
    void SetVideoFormat(BITMAPINFOHEADER* bitmap);
    void SetAudioFormat(DWORD rate, WORD bits, INT channels);
    void SetFrameRate(DWORD scale, DWORD rate);

    bool WriteVideo(const char* video);
    bool WriteAudio(const char* audio, int length);

private:
    OpenResult OpenPart(const char* path, bool replace);
    bool ClosePart();
    bool NextPart();
    bool WritePicture(const char* video);

    AviContainer container;
    AviAudio acm;
    COMPVARS compressor;
    BITMAPINFOHEADER* bitmap;
    WAVEFORMATEX pcm;
    AviTrackFormat videoFormat, pcmFormat;
    std::string basePath;
    DWORD part, leadFrames;
    std::vector<BYTE> leadSilence;
    LagCorrection lagCorrection;
    bool openDml, useAcm, compressingVideo, writeFailed;

    CAVIWriter(const CAVIWriter&);
    CAVIWriter& operator=(const CAVIWriter&);
};

#endif
