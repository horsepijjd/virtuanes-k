#include "KNet.h"
#include <wincrypt.h>
#include <stdio.h>
#include <string.h>

#include "VirtuaNESres.h"
#include "App.h"
#include "Archive.h"
#include "Config.h"
#include "Pathlib.h"
#include "Crclib.h"
#include "NES/Nes.h"
#include "NES/ROM.h"
#include "NES/MMU.h"

namespace {
const DWORD romSizeLimit = 8 * 1024 * 1024;
const DWORD stateSizeLimit = 512 * 1024;

class StateFile {
public:
    StateFile() : file(NULL) {
        char temp[MAX_PATH];
        path[0] = 0;
        DWORD length = GetTempPath(sizeof(temp), temp);
        if (length && length < sizeof(temp) && GetTempFileName(temp, "vnk", 0, path)) file = fopen(path, "w+b");
    }
    ~StateFile() {
        if (file) fclose(file);
        if (*path) DeleteFile(path);
    }
    FILE* file;
private:
    char path[MAX_PATH];
};

bool Hash(const BYTE* bytes, DWORD size, BYTE digest[32]) {
    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    DWORD length = 32;
    // PROV_RSA_AES and CALG_SHA_256 predate the Windows headers bundled with VC6.
    bool ok = CryptAcquireContext(&provider, NULL, NULL, 24, CRYPT_VERIFYCONTEXT) &&
              CryptCreateHash(provider, 0x800c, 0, 0, &hash) &&
              CryptHashData(hash, bytes, size, 0) && CryptGetHashParam(hash, HP_HASHVAL, digest, &length, 0) && length == 32;
    if (hash) CryptDestroyHash(hash);
    if (provider) CryptReleaseContext(provider, 0);
    return ok;
}

bool Image(KBytes& image, size_t& offset, size_t& size) {
    if (image.size() < 16 || memcmp(&image[0], "NES\x1a", 4) || !image[4] || (image[7] & 0x0c) == 8)
        return false;
    offset = (image[6] & 4) ? 528 : 16;
    size = image[4] * 16384UL + image[5] * 8192UL;
    return image.size() >= offset + size;
}

bool OriginalImage(const char* path, KBytes& image, size_t& offset, size_t& size) {
    if (!KReadFile(path, image, romSizeLimit)) return false;
    if (Image(image, offset, size)) return true;
    LPBYTE unpacked = NULL;
    DWORD length = 0;
    if (!UnCompress(path, &unpacked, &length)) return false;
    if (length <= romSizeLimit) image.assign(unpacked, unpacked + length);
    free(unpacked);
    return length <= romSizeLimit && Image(image, offset, size);
}

std::string FindName(const BYTE hash[32]) {
    HINSTANCE instance = CApp::GetInstance();
    HRSRC entry = FindResource(instance, MAKEINTRESOURCE(IDR_K_ROM_NAMES), RT_RCDATA);
    if (!entry) return "";
    HGLOBAL resource = LoadResource(instance, entry);
    const BYTE* data = static_cast<const BYTE*>(LockResource(resource));
    DWORD length = SizeofResource(instance, entry), count;
    if (!data || length < 4) return "";
    memcpy(&count, data, 4);
    if (count > (length - 4) / 36) return "";
    DWORD first = 0, last = count;
    while (first < last) {
        DWORD middle = first + (last - first) / 2;
        const BYTE* record = data + 4 + middle * 36;
        int compare = memcmp(hash, record, 32);
        if (compare > 0) first = middle + 1;
        else if (compare < 0) last = middle;
        else {
            DWORD start;
            memcpy(&start, record + 32, 4);
            if (start < 4 + count * 36 || start >= length || !memchr(data + start, 0, length - start)) return "";
            return reinterpret_cast<const char*>(data + start);
        }
    }
    return "";
}

std::string GameName(const char* path, const BYTE* rom, DWORD size) {
    BYTE hash[32];
    if (Hash(rom, size, hash)) {
        std::string title = FindName(hash);
        if (!title.empty()) return title;
    }
    char suffix[16];
    sprintf(suffix, " [%08lX]", CRC::CrcRev(size, const_cast<BYTE*>(rom)));
    return CPathlib::SplitFnameExt(path) + suffix;
}

bool ValidState(NES* nes, const KBytes& data) {
    FILEHDR2 header;
    if (data.size() < sizeof(header) || data.size() > stateSizeLimit) return false;
    memcpy(&header, &data[0], sizeof(header));
    if (nes->rom->GetMapperNo() == 20 || memcmp(header.ID, "VirtuaNES ST", 12) ||
        (header.BlockVersion != 0x0200 && header.BlockVersion != 0x0210) ||
        header.Ext0 != nes->rom->GetPROM_CRC()) return false;

    size_t position = sizeof(header);
    const char* ids[] = { "REG DATA", "RAM DATA", "MMU DATA", "MMC DATA", "CTR DATA", "SND DATA", "EXCTRDAT" };
    const WORD versions[] = { 0x0210, 0x0100, 0x0200, 0x0100, 0x0100, 0x0100, 0x0100 };
    int seen = 0;
    while (position < data.size()) {
        BLOCKHDR block;
        if (data.size() - position < sizeof(block)) return false;
        memcpy(&block, &data[position], sizeof(block));
        position += sizeof(block);
        if (block.BlockSize > data.size() - position) return false;
        int kind;
        for (kind = 0; kind < 7 && memcmp(block.ID, ids[kind], 8); ++kind) {}
        if (kind == 7 || block.BlockVersion != versions[kind] || (seen & (1 << kind))) return false;
        seen |= 1 << kind;
        size_t expected[] = { sizeof(REGSTAT), sizeof(RAMSTAT), sizeof(MMUSTAT) + 4096,
                              sizeof(MMCSTAT), sizeof(CTRSTAT), sizeof(SNDSTAT), sizeof(EXCTRSTAT) };
        if (kind == 1 && nes->rom->IsSAVERAM()) expected[1] += nes->GetSAVERAM_SIZE();
        if (kind == 2) {
            MMUSTAT banks;
            if (block.BlockSize < expected[2]) return false;
            memcpy(&banks, &data[position], sizeof(banks));
            for (int i = 3; i < 8; ++i) {
                if (banks.CPU_MEM_TYPE[i] != BANKTYPE_ROM) expected[2] += 8192;
            }
            for (int j = 0; j < 8; ++j) if (banks.CRAM_USED[j]) expected[2] += 4096;
            for (int p = 0; p < 12; ++p) {
                if (banks.PPU_MEM_TYPE[p] != BANKTYPE_VROM && banks.PPU_MEM_TYPE[p] != BANKTYPE_VRAM &&
                    banks.PPU_MEM_TYPE[p] != BANKTYPE_CRAM) return false;
                if (banks.PPU_MEM_TYPE[p] == BANKTYPE_VROM && !nes->rom->GetVROM_SIZE()) return false;
            }
        }
        if (block.BlockSize != expected[kind]) return false;
        position += block.BlockSize;
    }
    return (seen & 0x37) == 0x37;
}
}

bool KReadFile(const char* path, KBytes& data, size_t limit) {
    data.clear();
    FILE* file = fopen(path, "rb");
    if (!file) return false;
    long size = -1;
    if (!fseek(file, 0, SEEK_END)) size = ftell(file);
    bool ok = size > 0 && static_cast<unsigned long>(size) <= limit && !fseek(file, 0, SEEK_SET);
    if (ok) {
        data.resize(size);
        ok = fread(&data[0], 1, data.size(), file) == data.size();
    }
    fclose(file);
    if (!ok) data.clear();
    return ok;
}

bool KWriteFile(const char* path, const KBytes& data) {
    if (data.empty()) return false;
    FILE* file = fopen(path, "wb");
    if (!file) return false;
    bool ok = fwrite(&data[0], 1, data.size(), file) == data.size();
    return fclose(file) == 0 && ok;
}

bool KReadRom(NES* nes, KSetup& setup) {
    if (!nes || nes->rom->IsIpsPatched() || nes->rom->IsNSF() || nes->rom->GetMapperNo() == 20) return false;
    size_t offset, size;
    const char* path = nes->rom->GetFullPathName();
    if (!OriginalImage(path, setup.rom, offset, size)) return false;
    setup.rom.resize(offset + size);
    if (!Hash(&setup.rom[0], static_cast<DWORD>(setup.rom.size()), setup.identity)) return false;
    setup.title = GameName(path, &setup.rom[offset], static_cast<DWORD>(size));
    setup.settings[0] = static_cast<BYTE>(nes->GetRenderMethod());
    setup.settings[1] = static_cast<BYTE>(nes->GetIrqType());
    setup.settings[2] = nes->GetFrameIRQmode() ? 1 : 0;
    setup.settings[3] = nes->GetVideoMode() ? 1 : 0;
    setup.settings[4] = 0;
    return true;
}

bool KCheckRom(KBytes& data, const BYTE expected[32]) {
    size_t offset, size;
    BYTE hash[32];
    return Image(data, offset, size) && data.size() == offset + size &&
           Hash(&data[0], static_cast<DWORD>(data.size()), hash) && !memcmp(hash, expected, 32);
}

std::string KKailleraTitle(const char* path) {
    KBytes image;
    size_t offset, size;
    if (!OriginalImage(path, image, offset, size)) return "";
    std::string title = GameName(path, &image[offset], static_cast<DWORD>(size));
    // Preserve the CRC suffix when Kaillera's title limit trims a long filename.
    return title.size() > 120 ? title.substr(0, 109) + title.substr(title.size() - 11) : title;
}

void KScanRoms(const std::string& directory, std::map<std::string, std::string>& names) {
    WIN32_FIND_DATA item;
    std::string prefix = directory;
    if (!prefix.empty() && prefix[prefix.size() - 1] != '\\') prefix += '\\';
    HANDLE search = FindFirstFile((prefix + "*").c_str(), &item);
    if (search == INVALID_HANDLE_VALUE) return;
    do {
        if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::string path = prefix + item.cFileName;
        if (path.size() >= MAX_PATH) continue;
        std::string ext = CPathlib::SplitExt(item.cFileName);
        if (lstrcmpi(ext.c_str(), ".nes") && lstrcmpi(ext.c_str(), ".zip") &&
            lstrcmpi(ext.c_str(), ".lzh") && lstrcmpi(ext.c_str(), ".rar") && lstrcmpi(ext.c_str(), ".cab")) continue;
        std::string title = KKailleraTitle(path.c_str());
        if (title.empty()) continue;
        std::map<std::string, std::string>::iterator match = names.find(title);
        if (match == names.end() || lstrcmpi(path.c_str(), match->second.c_str()) < 0) names[title] = path;
    } while (FindNextFile(search, &item));
    FindClose(search);
}

void KCaptureSave(NES* nes, KBytes& data) {
    data.clear();
    const int length = nes->GetSAVERAM_SIZE();
    if (nes->rom->IsSAVERAM() && length > 0 && length <= sizeof(WRAM)) data.assign(WRAM, WRAM + length);
}

bool KApplySave(NES* nes, const KBytes& data) {
    if (!nes->rom->IsSAVERAM()) return data.empty();
    if (data.size() != static_cast<size_t>(nes->GetSAVERAM_SIZE()) || data.size() > sizeof(WRAM)) return false;
    if (!data.empty()) memcpy(WRAM, &data[0], data.size());
    return true;
}

bool KCaptureState(NES* nes, KBytes& data) {
    StateFile temp;
    FILE* file = temp.file;
    if (!file) return false;
    bool ok = false;
    try {
        nes->WriteNetState(file);
        long size = ftell(file);
        if (size > 0 && size <= stateSizeLimit && !fseek(file, 0, SEEK_SET)) {
            data.resize(size);
            ok = fread(&data[0], 1, data.size(), file) == data.size() && ValidState(nes, data);
        }
    } catch (...) {}
    if (!ok) data.clear();
    return ok;
}

bool KApplyState(NES* nes, const KBytes& data) {
    if (!ValidState(nes, data)) return false;
    StateFile temp;
    FILE* file = temp.file;
    if (!file) return false;
    bool ok = false;
    try {
        if (fwrite(&data[0], 1, data.size(), file) == data.size() && !fseek(file, 0, SEEK_SET)) ok = nes->ReadNetState(file) != FALSE;
    } catch (...) {}
    return ok;
}

bool KValidState(NES* nes, const KBytes& data) { return ValidState(nes, data); }
