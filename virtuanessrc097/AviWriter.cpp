#include "AviWriter.h"
#include <stdio.h>

#pragma comment(lib, "vfw32.lib")

CAVIWriter::CAVIWriter() :
    bitmap(NULL), part(0), leadFrames(0), lagCorrection(DwStart),
    openDml(false), useAcm(false), compressingVideo(false), writeFailed(false)
{
    ZeroMemory(&compressor, sizeof(compressor));
    compressor.cbSize = sizeof(compressor);
    compressor.dwFlags = ICMF_COMPVARS_VALID;
    compressor.fccHandler = comptypeDIB;
    compressor.lQ = ICQUALITY_DEFAULT;
    compressor.lKey = 15;
    SetAudioFormat(44100, 16, 1);
    SetFrameRate(1, 60);
}

CAVIWriter::~CAVIWriter()
{
    Close();
    if (compressor.hic)
        ICCompressorFree(&compressor);
}

bool CAVIWriter::SelectVideoFormat(HWND parent)
{
    COMPVARS selected;
    ZeroMemory(&selected, sizeof(selected));
    selected.cbSize = sizeof(selected);
    if (!ICCompressorChoose(parent, ICMF_CHOOSE_DATARATE | ICMF_CHOOSE_KEYFRAME,
                            bitmap, NULL, &selected, NULL))
        return false;
    if (compressor.hic)
        ICCompressorFree(&compressor);
    compressor = selected;
    return true;
}

void CAVIWriter::SetVideoFormat(BITMAPINFOHEADER* format)
{
    bitmap = format;
}

void CAVIWriter::SetAudioFormat(DWORD rate, WORD bits, INT channels)
{
    ZeroMemory(&pcm, sizeof(pcm));
    pcm.wFormatTag = WAVE_FORMAT_PCM;
    pcm.nChannels = WORD(channels);
    pcm.nSamplesPerSec = rate;
    pcm.wBitsPerSample = bits;
    pcm.nBlockAlign = WORD(channels * bits / 8);
    pcm.nAvgBytesPerSec = rate * pcm.nBlockAlign;

    pcmFormat.handler = 0;
    pcmFormat.start = 0;
    pcmFormat.scale = pcm.nBlockAlign;
    pcmFormat.rate = pcm.nAvgBytesPerSec;
    pcmFormat.sampleSize = pcm.nBlockAlign;
    pcmFormat.bufferSize = pcm.nAvgBytesPerSec / 25;
    const BYTE* data = reinterpret_cast<const BYTE*>(&pcm);
    pcmFormat.data.assign(data, data + sizeof(pcm));
}

void CAVIWriter::SetFrameRate(DWORD scale, DWORD rate)
{
    videoFormat.scale = scale;
    videoFormat.rate = rate;
}

CAVIWriter::OpenResult CAVIWriter::Open(const char* path, bool extended, bool audioCompression,
                                       LagCorrection correction)
{
    Close();
    if (!bitmap || !videoFormat.scale || !videoFormat.rate)
        return VideoError;
    if (audioCompression && !HasAudioFormat())
        return AudioError;
    openDml = extended;
    useAcm = audioCompression;
    lagCorrection = correction;
    basePath = path;
    part = 1;
    return OpenPart(path, true);
}

CAVIWriter::OpenResult CAVIWriter::OpenPart(const char* path, bool replace)
{
    writeFailed = false;
    leadFrames = 0;
    leadSilence.clear();
    videoFormat.start = 0;
    if (useAcm) {
        if (!acm.Start(lagCorrection == TrimAudio))
            return AudioError;
        const DWORD delay = acm.DelaySamples();
        if (delay && lagCorrection != TrimAudio) {
            // Both video offsets use whole frames. Pad audio by the rounding difference.
            const unsigned __int64 clock = (unsigned __int64)pcm.nSamplesPerSec * videoFormat.scale;
            const DWORD frames = DWORD(((unsigned __int64)delay * videoFormat.rate + clock - 1) / clock);
            const DWORD silence = DWORD(frames * clock / videoFormat.rate) - delay;
            leadSilence.assign(silence * pcm.nBlockAlign, pcm.wBitsPerSample == 8 ? 128 : 0);
            if (lagCorrection == DwStart)
                videoFormat.start = frames;
            else
                leadFrames = frames;
        }
    }

    videoFormat.handler = comptypeDIB;
    videoFormat.sampleSize = 0;
    videoFormat.bufferSize = bitmap->biSizeImage;
    if (compressor.hic && compressor.fccHandler && compressor.fccHandler != comptypeDIB) {
        const LRESULT size = ICCompressGetFormatSize(compressor.hic, bitmap);
        if (size < (LRESULT)sizeof(BITMAPINFOHEADER) || size > 1024 * 1024) {
            acm.Stop();
            return VideoError;
        }
        videoFormat.data.resize(size);
        BITMAPINFOHEADER* format = reinterpret_cast<BITMAPINFOHEADER*>(&videoFormat.data[0]);
        if (ICCompressGetFormat(compressor.hic, bitmap, format) != ICERR_OK ||
            !ICSeqCompressFrameStart(&compressor, reinterpret_cast<BITMAPINFO*>(bitmap))) {
            acm.Stop();
            return VideoError;
        }
        compressingVideo = true;
        videoFormat.handler = compressor.fccHandler;
        videoFormat.bufferSize = ICCompressGetSize(compressor.hic, bitmap, format);
    } else {
        const BYTE* format = reinterpret_cast<const BYTE*>(bitmap);
        videoFormat.data.assign(format, format + bitmap->biSize + bitmap->biClrUsed * sizeof(RGBQUAD));
    }

    if (container.Open(path, openDml, replace, WORD(bitmap->biWidth), WORD(bitmap->biHeight),
                       videoFormat, useAcm ? acm.Format() : pcmFormat))
        return Opened;
    ClosePart();
    return FileError;
}

bool CAVIWriter::ClosePart()
{
    bool audioComplete = true;
    if (useAcm && !writeFailed && container.IsOpen()) {
        try {
            audioComplete = acm.Finish(container);
        } catch (...) {
            audioComplete = false;
        }
    }
    acm.Stop();
    if (compressingVideo) {
        ICSeqCompressFrameEnd(&compressor);
        compressingVideo = false;
    }
    const bool closed = container.Close();
    return !writeFailed && audioComplete && closed;
}

bool CAVIWriter::Close()
{
    const bool success = ClosePart();
    writeFailed = false;
    return success;
}

bool CAVIWriter::NextPart()
{
    if (!ClosePart())
        return false;
    std::string path = basePath;
    char suffix[24];
    sprintf(suffix, "_part%lu", ++part);
    const std::string::size_type dot = path.find_last_of('.');
    const std::string::size_type slash = path.find_last_of("/\\");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
        path.insert(dot, suffix);
    else
        path += suffix;
    return OpenPart(path.c_str(), false) == Opened;
}

bool CAVIWriter::WriteVideo(const char* video)
{
    if (!container.IsOpen() || writeFailed)
        return false;
    if (container.NeedsSplit() && !NextPart()) {
        writeFailed = true;
        return false;
    }
    const DWORD copies = leadFrames + 1;
    leadFrames = 0;
    for (DWORD i = 0; i < copies; ++i) {
        if (!WritePicture(video)) {
            writeFailed = true;
            return false;
        }
    }
    return true;
}

bool CAVIWriter::WritePicture(const char* video)
{
    if (!compressingVideo)
        return container.Append(0, video, bitmap->biSizeImage, true);
    BOOL keyFrame = FALSE;
    LONG bytes = 0;
    const void* data = ICSeqCompressFrame(&compressor, 0, (void*)video, &keyFrame, &bytes);
    return data && bytes >= 0 && container.Append(0, data, DWORD(bytes), bytes && keyFrame);
}

bool CAVIWriter::WriteAudio(const char* audio, int length)
{
    if (!container.IsOpen() || writeFailed || length < 0 || length % pcm.nBlockAlign)
        return false;
    if (!length)
        return true;
    if (!leadSilence.empty()) {
        const bool success = acm.Write(container, &leadSilence[0], DWORD(leadSilence.size()));
        leadSilence.clear();
        if (!success) {
            writeFailed = true;
            return false;
        }
    }
    const bool success = useAcm ? acm.Write(container, (const BYTE*)audio, DWORD(length)) :
                                 container.Append(1, audio, DWORD(length), true);
    writeFailed = !success;
    return success;
}
