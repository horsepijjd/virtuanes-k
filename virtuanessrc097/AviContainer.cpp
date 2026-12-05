#include "AviContainer.h"
#include <mmsystem.h>

namespace {
    const DWORD riffLimit = 1024u * 1024 * 1024;
    const DWORD splitAt = 2000u * 1024 * 1024;
    const DWORD indexCapacity = 4096;
    const DWORD deltaFrame = 0x80000000u;
    const DWORD keyFrameFlag = 0x10;
    const DWORD listTag = mmioFOURCC('L','I','S','T');
}

AviContainer::AviContainer() : file(INVALID_HANDLE_VALUE), failed(false)
{
}

AviContainer::~AviContainer()
{
    Close();
}

void AviContainer::Write(const void* data, DWORD size)
{
    if (!failed && size) {
        DWORD written;
        if (!WriteFile(file, data, size, &written, NULL) || written != size)
            failed = true;
        else
            position += size;
    }
}

void AviContainer::Seek(Offset target)
{
    if (failed)
        return;
    LONG high = LONG(target >> 32);
    SetLastError(NO_ERROR);
    DWORD low = SetFilePointer(file, LONG(target), &high, FILE_BEGIN);
    if (low == 0xffffffffu && GetLastError() != NO_ERROR)
        failed = true;
    else
        position = target;
}

void AviContainer::Put(DWORD value)
{
    Write(&value, sizeof(value));
}

void AviContainer::Patch(Offset target, DWORD value)
{
    const Offset end = position;
    Seek(target);
    Put(value);
    Seek(end);
}

AviContainer::Offset AviContainer::Begin(DWORD tag)
{
    const Offset start = position;
    Put(tag);
    Put(0);
    return start;
}

void AviContainer::End(Offset start)
{
    const BYTE zero = 0;
    if (failed)
        return;
    const Offset size = position - start - 8;
    if (size > 0xffffffffu) {
        failed = true;
        return;
    }
    Patch(start + 4, DWORD(size));
    if (size & 1)
        Write(&zero, 1);
}

bool AviContainer::Open(const char* path, bool openDml, bool replace, WORD width, WORD height,
                        const AviTrackFormat& video, const AviTrackFormat& audio)
{
    if (IsOpen() || !width || !height || !video.scale || !video.rate || !audio.scale || !audio.rate ||
        video.data.empty() || audio.data.empty())
        return false;
    file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                       replace ? CREATE_ALWAYS : CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (!IsOpen())
        return false;

    failed = false;
    extended = openDml;
    position = 0;
    firstRiff = true;
    ZeroMemory(tracks, sizeof(tracks));
    BeginRiff(mmioFOURCC('A','V','I',' '));

    const Offset headers = Begin(listTag);
    Put(mmioFOURCC('h','d','r','l'));
    const Offset main = Begin(mmioFOURCC('a','v','i','h'));
    const DWORD mainHeader[] = {
        DWORD(Offset(1000000) * video.scale / video.rate), 0, 0, 0x110,
        0, 0, 2, video.bufferSize, width, height, 0, 0, 0, 0
    };
    legacyFrames = position + 4 * sizeof(DWORD);
    Write(mainHeader, sizeof(mainHeader));
    End(main);
    WriteTrack(0, video, width, height);
    WriteTrack(1, audio, 0, 0);

    if (extended) {
        const Offset odml = Begin(listTag);
        Put(mmioFOURCC('o','d','m','l'));
        const Offset dmlh = Begin(mmioFOURCC('d','m','l','h'));
        totalFrames = position;
        static const DWORD reserved[62] = { 0 };
        Write(reserved, sizeof(reserved));
        End(dmlh);
        End(odml);
    }
    End(headers);
    BeginMovi();
    if (failed) {
        Close();
        return false;
    }
    return true;
}

void AviContainer::WriteTrack(int stream, const AviTrackFormat& format, WORD width, WORD height)
{
    Track& track = tracks[stream];
    track.sampleSize = format.sampleSize;
    track.id = stream ? mmioFOURCC('0','1','w','b') : mmioFOURCC('0','0','d','c');
    if (!stream && format.handler == mmioFOURCC('D','I','B',' '))
        track.id = mmioFOURCC('0','0','d','b');

    const Offset strl = Begin(listTag);
    Put(mmioFOURCC('s','t','r','l'));
    const Offset strh = Begin(mmioFOURCC('s','t','r','h'));
    const DWORD header[] = {
        stream ? mmioFOURCC('a','u','d','s') : mmioFOURCC('v','i','d','s'),
        format.handler, 0, 0, 0, format.scale, format.rate, format.start,
        0, format.bufferSize, 0xffffffffu, format.sampleSize, 0, MAKELONG(width, height)
    };
    track.lengthField = position + 8 * sizeof(DWORD);
    Write(header, sizeof(header));
    End(strh);
    const Offset strf = Begin(mmioFOURCC('s','t','r','f'));
    Write(&format.data[0], DWORD(format.data.size()));
    End(strf);

    if (extended) {
        const Offset indx = Begin(mmioFOURCC('i','n','d','x'));
        Put(4); // Four DWORDs per entry, AVI_INDEX_OF_INDEXES.
        track.indexCount = position;
        const DWORD header[] = { 0, track.id, 0, 0, 0 };
        Write(header, sizeof(header));
        track.indexTable = position;
        static const BYTE empty[4096] = { 0 };
        for (DWORD left = indexCapacity * 16; left; left -= sizeof(empty))
            Write(empty, sizeof(empty));
        End(indx);
    }
    End(strl);
}

void AviContainer::BeginRiff(DWORD type)
{
    riff = Begin(mmioFOURCC('R','I','F','F'));
    Put(type);
}

void AviContainer::BeginMovi()
{
    movi = Begin(listTag);
    Put(mmioFOURCC('m','o','v','i'));
}

void AviContainer::WriteStandardIndex(int stream)
{
    Track& track = tracks[stream];
    if (!track.riffPackets)
        return;
    if (track.indexes >= indexCapacity) {
        failed = true;
        return;
    }

    const Offset ix = Begin(mmioFOURCC('i','x','0',char('0' + stream)));
    const Offset base = movi + 8;
    const DWORD header[] = { 0x01000002, track.riffPackets, track.id,
                             DWORD(base), DWORD(base >> 32), 0 };
    Write(header, sizeof(header));
    DWORD index[512];
    DWORD used = 0;
    for (size_t i = 0; i < packets.size(); ++i) {
        const Packet& packet = packets[i];
        if (packet.id == track.id) {
            index[used++] = packet.offset + 8; // OpenDML indexes point to payloads.
            index[used++] = packet.size | (packet.flags ? 0 : deltaFrame);
            if (used == sizeof(index) / sizeof(index[0])) {
                Write(index, sizeof(index));
                used = 0;
            }
        }
    }
    Write(index, used * sizeof(index[0]));
    End(ix);

    const Offset end = position;
    const DWORD entry[] = { DWORD(ix), DWORD(ix >> 32), DWORD(end - ix), track.riffLength };
    Seek(track.indexTable + track.indexes * sizeof(entry));
    Write(entry, sizeof(entry));
    Seek(end);
    ++track.indexes;
}

void AviContainer::EndRiff()
{
    if (extended) {
        WriteStandardIndex(0);
        WriteStandardIndex(1);
    }
    End(movi);

    if (firstRiff) {
        Patch(legacyFrames, tracks[0].riffLength);
        const Offset oldIndex = Begin(mmioFOURCC('i','d','x','1'));
        if (!packets.empty())
            Write(&packets[0], DWORD(packets.size() * sizeof(Packet)));
        End(oldIndex);
        firstRiff = false;
    }
    End(riff);
    packets.clear();
    for (int i = 0; i < 2; ++i)
        tracks[i].riffLength = tracks[i].riffPackets = 0;
}

AviContainer::Offset AviContainer::RiffSizeWithPacket(DWORD size) const
{
    const DWORD indexBytes = (extended ? 8 : 0) + (firstRiff ? sizeof(Packet) : 0);
    return position - riff + 8 + size + (size & 1) + Offset(packets.size() + 1) * indexBytes + 72;
}

bool AviContainer::NeedsSplit() const
{
    return !extended && RiffSizeWithPacket(0) >= splitAt;
}

bool AviContainer::Append(int stream, const void* data, DWORD size, bool keyFrame)
{
    if (!IsOpen() || failed || size >= deltaFrame)
        return false;
    Track& track = tracks[stream];
    if (track.sampleSize && size % track.sampleSize)
        return false;
    const DWORD units = track.sampleSize ? size / track.sampleSize : 1;
    if (units > 0xffffffffu - track.length)
        return false;

    if (extended && !packets.empty() && RiffSizeWithPacket(size) > riffLimit) {
        EndRiff();
        if (failed || track.indexes >= indexCapacity)
            return false;
        BeginRiff(mmioFOURCC('A','V','I','X'));
        BeginMovi();
    }
    const DWORD limit = extended ? riffLimit : deltaFrame - 1;
    if (RiffSizeWithPacket(size) > limit)
        return false;

    Packet packet;
    packet.id = track.id;
    packet.flags = keyFrame ? keyFrameFlag : 0;
    packet.offset = DWORD(position - movi - 8); // idx1 points to the chunk header.
    packet.size = size;
    const DWORD header[] = { track.id, size };
    Write(header, sizeof(header));
    Write(data, size);
    const BYTE zero = 0;
    if (size & 1)
        Write(&zero, 1);
    if (failed)
        return false;
    packets.push_back(packet);
    track.length += units;
    track.riffLength += units;
    ++track.riffPackets;
    return true;
}

bool AviContainer::Close()
{
    if (!IsOpen())
        return true;
    if (!failed) {
        EndRiff();
        if (extended)
            Patch(totalFrames, tracks[0].length);
        for (int i = 0; i < 2; ++i) {
            Patch(tracks[i].lengthField, tracks[i].length);
            if (extended)
                Patch(tracks[i].indexCount, tracks[i].indexes);
        }
    }
    const BOOL closed = CloseHandle(file);
    file = INVALID_HANDLE_VALUE;
    packets.clear();
    return !failed && closed != FALSE;
}
