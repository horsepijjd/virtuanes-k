#include "AviAudio.h"
#include <string.h>

#pragma comment(lib, "msacm32.lib")

namespace {
    const WORD ac3Tag = 0x2000;

    MMRESULT OpenConversion(HACMSTREAM* stream, WAVEFORMATEX* source, WAVEFORMATEX* destination)
    {
        return acmStreamOpen(stream, NULL, source, destination, NULL, 0, 0, ACM_STREAMOPENF_NONREALTIME);
    }

    bool Convert(HACMSTREAM stream, BYTE* data, DWORD bytes, DWORD flags, DWORD& consumed,
                 std::vector<BYTE>& result)
    {
        DWORD capacity;
        if (acmStreamSize(stream, bytes, &capacity, ACM_STREAMSIZEF_SOURCE) || !capacity)
            return false;
        result.resize(capacity);
        ACMSTREAMHEADER header;
        ZeroMemory(&header, sizeof(header));
        header.cbStruct = sizeof(header);
        header.pbSrc = data;
        header.cbSrcLength = bytes;
        header.pbDst = &result[0];
        header.cbDstLength = capacity;
        if (acmStreamPrepareHeader(stream, &header, 0))
            return false;
        const MMRESULT converted = acmStreamConvert(stream, &header, flags);
        const MMRESULT released = acmStreamUnprepareHeader(stream, &header, 0);
        if (converted || released || header.cbSrcLengthUsed > bytes || header.cbDstLengthUsed > capacity)
            return false;
        consumed = header.cbSrcLengthUsed;
        result.resize(header.cbDstLengthUsed);
        return true;
    }

    bool ProbeConversion(WAVEFORMATEX* source, WAVEFORMATEX* destination,
                         std::vector<BYTE>& input, std::vector<BYTE>& output)
    {
        HACMSTREAM probe;
        if (OpenConversion(&probe, source, destination))
            return false;
        DWORD consumed = 0;
        const bool success = Convert(probe, &input[0], DWORD(input.size()),
            ACM_STREAMCONVERTF_START | ACM_STREAMCONVERTF_END, consumed, output);
        acmStreamClose(probe, 0);
        return success && consumed == input.size() && !output.empty();
    }

    int ProbeSample(const BYTE* data, WORD bits)
    {
        if (bits == 8)
            return (int(*data) - 128) * 256;
        short value;
        memcpy(&value, data, sizeof(value));
        return value;
    }

    DWORD MeasureDelay(WAVEFORMATEX& pcm, WAVEFORMATEX* codec, DWORD block)
    {
        const DWORD markerLength = 768;
        const DWORD markerStart = pcm.nSamplesPerSec / 10;
        const DWORD searchLength = pcm.nSamplesPerSec / 4;
        const DWORD samples = markerStart + markerLength + 2 * searchLength;
        const DWORD bytes = (samples * pcm.nBlockAlign + block - 1) / block * block;
        std::vector<BYTE> signal(bytes, pcm.wBitsPerSample == 8 ? 128 : 0);
        DWORD random = 42;
        int sample = 0;
        for (DWORD i = 0; i < markerLength; ++i) {
            random = random * 1664525u + 1013904223u;
            sample = sample / 2 + int(random >> 17) - 16384;
            BYTE* data = &signal[(markerStart + i) * pcm.nBlockAlign];
            for (WORD channel = 0; channel < pcm.nChannels; ++channel) {
                if (pcm.wBitsPerSample == 8)
                    data[channel] = BYTE(sample / 256 + 128);
                else {
                    const short value = short(sample);
                    memcpy(data + channel * 2, &value, sizeof(value));
                }
            }
        }

        std::vector<BYTE> compressed, decoded;
        if (!ProbeConversion(&pcm, codec, signal, compressed))
            return 0;
        WAVEFORMATEX decodeFormat = pcm;
        decodeFormat.wBitsPerSample = 16;
        decodeFormat.nBlockAlign = 2 * pcm.nChannels;
        decodeFormat.nAvgBytesPerSec = pcm.nSamplesPerSec * decodeFormat.nBlockAlign;
        if (!ProbeConversion(codec, &decodeFormat, compressed, decoded)) {
            decodeFormat = pcm;
            if (pcm.wBitsPerSample == 16 || !ProbeConversion(codec, &decodeFormat, compressed, decoded))
                return 0;
        }
        const DWORD frames = DWORD(decoded.size()) / decodeFormat.nBlockAlign;
        if (frames < markerStart + markerLength)
            return 0;
        const DWORD limit = min(searchLength, frames - markerStart - markerLength);
        double referenceEnergy = 0;
        int reference[markerLength];
        for (DWORD j = 0; j < markerLength; ++j) {
            reference[j] = ProbeSample(&signal[(markerStart + j) * pcm.nBlockAlign], pcm.wBitsPerSample);
            referenceEnergy += double(reference[j]) * reference[j];
        }

        // Correlate an isolated marker through both the encoder and the decoder.
        double strongest = 0.25;
        DWORD delay = 0;
        for (DWORD offset = 0; offset <= limit; ++offset) {
            __int64 dot = 0, energy = 0;
            const BYTE* data = &decoded[(markerStart + offset) * decodeFormat.nBlockAlign];
            for (DWORD k = 0; k < markerLength; ++k, data += decodeFormat.nBlockAlign) {
                const int value = ProbeSample(data, decodeFormat.wBitsPerSample);
                dot += value * reference[k];
                energy += value * value;
            }
            if (dot > 0 && energy) {
                const double score = double(dot) * double(dot) / (referenceEnergy * double(energy));
                if (score > strongest) {
                    strongest = score;
                    delay = offset;
                }
            }
        }
        return delay;
    }

    // MP3 and AC-3 may alternate packet sizes. Each packet is one AVI stream unit.
    DWORD Mp3PacketSize(const BYTE* data, DWORD sampleRate)
    {
        static const WORD rates[] = { 44100, 48000, 32000 };
        static const WORD mpeg1[] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 };
        static const WORD mpeg2[] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 };
        const unsigned version = (data[1] >> 3) & 3;
        const unsigned bitRate = data[2] >> 4;
        const unsigned rateIndex = (data[2] >> 2) & 3;
        if (data[0] != 0xff || (data[1] & 0xe6) != 0xe2 || version == 1 ||
            !bitRate || bitRate == 15 || rateIndex == 3)
            return 0;
        DWORD rate = rates[rateIndex];
        if (version != 3)
            rate /= version == 2 ? 2 : 4;
        if (rate != sampleRate)
            return 0;
        const DWORD packet = version == 3 ? 144000u * mpeg1[bitRate] : 72000u * mpeg2[bitRate];
        return packet / rate + ((data[2] >> 1) & 1);
    }

    DWORD Ac3PacketSize(const BYTE* data, DWORD sampleRate)
    {
        static const WORD bitRates[] = {
            32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 576, 640
        };
        static const DWORD rates[] = { 48000, 44100, 32000 };
        const unsigned rateIndex = data[4] >> 6;
        const unsigned code = data[4] & 63;
        if (data[0] != 0x0b || data[1] != 0x77 || rateIndex == 3 || code >= 38 || rates[rateIndex] != sampleRate)
            return 0;
        const DWORD bitRate = bitRates[code / 2];
        if (rateIndex == 1)
            return 2 * ((320 * bitRate / 147) + (code & 1));
        return bitRate * (rateIndex == 0 ? 4 : 6);
    }
}

AviAudio::AviAudio() : stream(NULL), inputBlock(0), delay(0), skipBytes(0), direct(false), started(false)
{
}

AviAudio::~AviAudio()
{
    Stop();
}

bool AviAudio::Matches(const WAVEFORMATEX& pcm) const
{
    return !format.data.empty() && source.nSamplesPerSec == pcm.nSamplesPerSec &&
           source.wBitsPerSample == pcm.wBitsPerSample && source.nChannels == pcm.nChannels;
}

MMRESULT AviAudio::Choose(HWND parent, const WAVEFORMATEX& pcm)
{
    DWORD capacity;
    MMRESULT result = acmMetrics(NULL, ACM_METRIC_MAX_SIZE_FORMAT, &capacity);
    if (result)
        return result;
    if (capacity < sizeof(WAVEFORMATEX))
        return ACMERR_NOTPOSSIBLE;

    std::vector<BYTE> choice(capacity);
    WAVEFORMATEX* selected = reinterpret_cast<WAVEFORMATEX*>(&choice[0]);
    if (Matches(pcm) && destination.size() <= capacity)
        memcpy(selected, &destination[0], destination.size());
    else
        *selected = pcm;
    WAVEFORMATEX input = pcm;
    ACMFORMATCHOOSEA chooser;
    ZeroMemory(&chooser, sizeof(chooser));
    chooser.cbStruct = sizeof(chooser);
    chooser.hwndOwner = parent;
    chooser.pwfx = selected;
    chooser.cbwfx = capacity;
    chooser.pszTitle = "AVI Audio Compression";
    chooser.fdwStyle = ACMFORMATCHOOSE_STYLEF_INITTOWFXSTRUCT;
    chooser.fdwEnum = ACM_FORMATENUMF_CONVERT | ACM_FORMATENUMF_NSAMPLESPERSEC | ACM_FORMATENUMF_NCHANNELS;
    chooser.pwfxEnum = &input;
    result = acmFormatChooseA(&chooser);
    if (result)
        return result;
    if (selected->wFormatTag == WAVE_FORMAT_PCM)
        selected->cbSize = 0;
    if (selected->cbSize > capacity - sizeof(*selected) || !selected->nBlockAlign ||
        !selected->nAvgBytesPerSec || selected->nSamplesPerSec != pcm.nSamplesPerSec ||
        selected->nChannels != pcm.nChannels)
        return ACMERR_NOTPOSSIBLE;

    const WORD tag = selected->wFormatTag;
    const bool mp3 = tag == WAVE_FORMAT_MPEGLAYER3;
    const bool ac3 = tag == ac3Tag;
    WORD samplesPerBlock = 0;
    if (tag == WAVE_FORMAT_ADPCM || tag == WAVE_FORMAT_DVI_ADPCM || tag == WAVE_FORMAT_GSM610) {
        if (selected->cbSize < sizeof(samplesPerBlock))
            return ACMERR_NOTPOSSIBLE;
        memcpy(&samplesPerBlock, selected + 1, sizeof(samplesPerBlock));
        if (!samplesPerBlock)
            return ACMERR_NOTPOSSIBLE;
    } else if (mp3) {
        samplesPerBlock = selected->nSamplesPerSec >= 32000 ? 1152 : 576;
    } else if (ac3) {
        samplesPerBlock = 1536;
    }
    const bool isDirect = tag == WAVE_FORMAT_PCM && selected->wBitsPerSample == pcm.wBitsPerSample &&
                          selected->nBlockAlign == pcm.nBlockAlign;
    HACMSTREAM testStream = NULL;
    if (!isDirect && OpenConversion(&testStream, &input, selected))
        return ACMERR_NOTPOSSIBLE;
    DWORD block = DWORD(samplesPerBlock) * pcm.nBlockAlign;
    if (!block) {
        DWORD needed;
        if (testStream && !acmStreamSize(testStream, selected->nBlockAlign, &needed, ACM_STREAMSIZEF_DESTINATION) &&
            needed && needed <= pcm.nAvgBytesPerSec / 4)
            block = (needed + pcm.nBlockAlign - 1) / pcm.nBlockAlign * pcm.nBlockAlign;
        else
            block = pcm.nBlockAlign;
    }
    if (testStream)
        acmStreamClose(testStream, 0);
    const DWORD measuredDelay = tag == WAVE_FORMAT_PCM ? 0 : MeasureDelay(input, selected, block);

    std::vector<BYTE> headerBytes(choice.begin(), choice.begin() + sizeof(*selected) + selected->cbSize);
    source = pcm;
    inputBlock = block;
    direct = isDirect;
    delay = measuredDelay;
    format.handler = 0;
    format.start = 0;
    format.scale = samplesPerBlock ? samplesPerBlock : selected->nBlockAlign;
    format.rate = samplesPerBlock ? selected->nSamplesPerSec : selected->nAvgBytesPerSec;
    format.sampleSize = mp3 || ac3 ? 0 : selected->nBlockAlign;
    format.bufferSize = max(DWORD(selected->nBlockAlign), selected->nAvgBytesPerSec / 25);
    if (mp3 || ac3) {
        // Give AVI readers a block alignment large enough for the largest packet.
        DWORD maxPacket = 640u * 192000 / selected->nSamplesPerSec + 2;
        if (mp3)
            maxPacket = (samplesPerBlock == 1152 ? 144000u * 320 : 72000u * 160) / selected->nSamplesPerSec + 1;
        WAVEFORMATEX* header = reinterpret_cast<WAVEFORMATEX*>(&headerBytes[0]);
        header->nBlockAlign = WORD(max(DWORD(selected->nBlockAlign), maxPacket));
        format.bufferSize = max(format.bufferSize, DWORD(header->nBlockAlign));
    }
    choice.resize(headerBytes.size());
    destination.swap(choice);
    format.data.swap(headerBytes);
    return MMSYSERR_NOERROR;
}

bool AviAudio::Start(bool trim)
{
    Stop();
    if (trim)
        skipBytes = delay * source.nBlockAlign;
    return direct || !OpenConversion(&stream, &source, Destination());
}

void AviAudio::Stop()
{
    if (stream) {
        acmStreamClose(stream, 0);
        stream = NULL;
    }
    pending.clear();
    packets.clear();
    skipBytes = 0;
    started = false;
}

bool AviAudio::Write(AviContainer& output, const BYTE* data, DWORD size)
{
    if (!size)
        return true;
    if (direct)
        return output.Append(1, data, size, true);
    pending.insert(pending.end(), data, data + size);
    if (skipBytes) {
        // Advance the input by the measured delay. Keep the prefix until there
        // is audio after it so that a very short export can still encode sound.
        if (pending.size() <= skipBytes)
            return true;
        pending.erase(pending.begin(), pending.begin() + skipBytes);
        skipBytes = 0;
    }
    const DWORD minimum = max(inputBlock * 2, source.nAvgBytesPerSec / 25);
    return pending.size() < minimum || Flush(output, false);
}

bool AviAudio::Finish(AviContainer& output)
{
    if (!stream || pending.empty())
        return packets.empty();
    size_t padded = delay * source.nBlockAlign;
    // Some packet encoders buffer output even after accepting a complete input block.
    if (Destination()->wFormatTag == WAVE_FORMAT_MPEGLAYER3)
        padded = max(padded, size_t(inputBlock) * 3);
    if (Destination()->wFormatTag == ac3Tag)
        padded = max(padded, static_cast<size_t>(inputBlock));
    padded += pending.size();
    pending.resize((padded + inputBlock - 1) / inputBlock * inputBlock, source.wBitsPerSample == 8 ? 128 : 0);
    return Flush(output, true) && packets.empty();
}

bool AviAudio::Flush(AviContainer& output, bool end)
{
    // Keep a whole block for the final conversion, even on an exact block boundary.
    const DWORD reserve = end ? 0 : inputBlock;
    while (pending.size() >= inputBlock + reserve) {
        const DWORD bytes = DWORD(pending.size() / inputBlock * inputBlock) - reserve;
        const DWORD flags = (started ? 0 : ACM_STREAMCONVERTF_START) |
                            (end ? ACM_STREAMCONVERTF_END : ACM_STREAMCONVERTF_BLOCKALIGN);
        DWORD consumed = 0;
        if (!Convert(stream, &pending[0], bytes, flags, consumed, converted))
            return false;
        started = true;
        if (!WritePackets(output))
            return false;
        if (!consumed)
            return !end && pending.size() <= source.nAvgBytesPerSec;
        pending.erase(pending.begin(), pending.begin() + consumed);
    }
    return !end || pending.empty();
}

bool AviAudio::WritePackets(AviContainer& output)
{
    packets.insert(packets.end(), converted.begin(), converted.end());
    if (format.sampleSize) {
        const DWORD whole = DWORD(packets.size() / format.sampleSize * format.sampleSize);
        if (whole && !output.Append(1, &packets[0], whole, true))
            return false;
        packets.erase(packets.begin(), packets.begin() + whole);
        return true;
    }
    const bool mp3 = Destination()->wFormatTag == WAVE_FORMAT_MPEGLAYER3;
    const size_t headerSize = mp3 ? 4 : 5;
    size_t offset = 0;
    while (packets.size() - offset >= headerSize) {
        const BYTE* data = &packets[offset];
        const DWORD size = mp3 ? Mp3PacketSize(data, format.rate) : Ac3PacketSize(data, format.rate);
        if (!size)
            return false;
        if (size > packets.size() - offset)
            break;
        if (!output.Append(1, data, size, true))
            return false;
        offset += size;
    }
    packets.erase(packets.begin(), packets.begin() + offset);
    return true;
}
