#ifndef VIRTUANES_AVI_CONTAINER_H
#define VIRTUANES_AVI_CONTAINER_H

#include <windows.h>
#include <vector>

struct AviTrackFormat
{
    DWORD handler, scale, rate, start, sampleSize, bufferSize;
    std::vector<BYTE> data;
};

class AviContainer
{
public:
    AviContainer();
    ~AviContainer();
    bool Open(const char* path, bool openDml, bool replace, WORD width, WORD height,
              const AviTrackFormat& video, const AviTrackFormat& audio);
    bool Append(int stream, const void* data, DWORD size, bool keyFrame);
    bool Close();
    bool IsOpen() const { return file != INVALID_HANDLE_VALUE; }
    bool NeedsSplit() const;

private:
    typedef unsigned __int64 Offset;
    struct Packet
    {
        DWORD id, flags, offset, size;
    };
    struct Track
    {
        DWORD id, sampleSize, length, riffLength, riffPackets, indexes;
        Offset lengthField, indexCount, indexTable;
    };

    void Write(const void* data, DWORD size);
    void Seek(Offset target);
    void Put(DWORD value);
    void Patch(Offset target, DWORD value);
    Offset Begin(DWORD tag);
    void End(Offset start);
    void WriteTrack(int stream, const AviTrackFormat& format, WORD width, WORD height);
    void BeginRiff(DWORD type);
    void BeginMovi();
    void EndRiff();
    void WriteStandardIndex(int stream);
    Offset RiffSizeWithPacket(DWORD size) const;

    HANDLE file;
    bool failed, extended, firstRiff;
    Offset position, riff, movi, legacyFrames, totalFrames;
    Track tracks[2];
    std::vector<Packet> packets;

    AviContainer(const AviContainer&);
    AviContainer& operator=(const AviContainer&);
};

#endif
