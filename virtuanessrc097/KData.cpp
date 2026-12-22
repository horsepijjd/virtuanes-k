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

extern "C" void KSha256(const unsigned char* bytes, unsigned long length, unsigned char digest[32]);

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

bool Image(KBytes& image, size_t& offset, size_t& size) {
    if (!image.empty() && RawFds(&image[0], static_cast<DWORD>(image.size()))) {
        image.insert(image.begin(), 16, static_cast<BYTE>(0));
        memcpy(&image[0], "FDS\x1a", 4);
        image[4] = static_cast<BYTE>((image.size() - 16) / 65500);
    }
    if (image.size() >= 16 && !memcmp(&image[0], "FDS\x1a", 4)) {
        offset = 16;
        size = 65500UL * image[4];
        if (!size || image[4] > 8 || image.size() != offset + size) return false;
        memset(&image[5], 0, 11);
        return true;
    }
    NESHEADER header;
    if (image.size() < sizeof(header) || memcmp(&image[0], "NES\x1a", 4)) return false;
    memcpy(&header, &image[0], sizeof(header));
    if (((header.control1 >> 4) | (header.control2 & 0xf0)) == 20) return false;
    if (!header.PRG_PAGE_SIZE || (header.IsNes2() && !header.HasLegacyLayout())) return false;
    offset = sizeof(header) + ((header.control1 & ROM::ROM_TRAINER) ? 512 : 0);
    size = header.PRG_PAGE_SIZE * 16384UL + header.CHR_PAGE_SIZE * 8192UL;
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

const BYTE* RomDatabase(DWORD& length) {
    HINSTANCE instance = CApp::GetInstance();
    HRSRC entry = FindResource(instance, MAKEINTRESOURCE(IDR_K_ROM_NAMES), RT_RCDATA);
    length = entry ? SizeofResource(instance, entry) : 0;
    if (!length) return NULL;
    HGLOBAL resource = LoadResource(instance, entry);
    return resource ? static_cast<const BYTE*>(LockResource(resource)) : NULL;
}

std::string FindName(const BYTE hash[32]) {
    DWORD length, count;
    const BYTE* data = RomDatabase(length);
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

std::string GameName(const char* path, const BYTE* rom, DWORD size, const BYTE hash[32]) {
    std::string title = size % 65500 == 0 ? KDatabaseTitle(rom, size) : FindName(hash);
    if (!title.empty()) return title;
    char suffix[16];
    sprintf(suffix, " [%08lX]", CRC::CrcRev(size, const_cast<BYTE*>(rom)));
    return CPathlib::SplitFnameExt(path) + suffix;
}

std::string KailleraName(const char* path, const BYTE* rom, DWORD size, const BYTE hash[32]) {
    std::string title = GameName(path, rom, size, hash);
    // Preserve the CRC suffix when Kaillera's title limit trims a long filename.
    return title.size() > 120 ? title.substr(0, 109) + title.substr(title.size() - 11) : title;
}

struct RomStamp {
    DWORD sizeHigh, sizeLow;
    FILETIME written, created;

    bool Same(const RomStamp& other) const {
        return sizeHigh == other.sizeHigh && sizeLow == other.sizeLow &&
            !CompareFileTime(&written, &other.written) && !CompareFileTime(&created, &other.created);
    }
};

struct CachedRom {
    RomStamp stamp;
    KRomEntry game;
};

typedef std::map<std::string, CachedRom> RomCache;
const char romCacheTag[] = "VNKROM4";
const size_t maximumCacheEntries = 32768;

std::string RomFolder() {
    return Config.path.bRomPath ? CPathlib::CreatePath(CApp::GetModulePath(), Config.path.szRomPath)
                               : std::string(CApp::GetModulePath());
}

void ReadRomCache(const std::string& path, DWORD revision, RomCache& cached) {
    FILE* file = fopen(path.c_str(), "rb");
    if (!file) return;
    char signature[sizeof(romCacheTag)];
    DWORD savedRevision;
    if (fread(signature, sizeof(signature), 1, file) == 1 && !memcmp(signature, romCacheTag, sizeof(signature)) &&
        fread(&savedRevision, sizeof(savedRevision), 1, file) == 1 && savedRevision == revision) {
        for (size_t i = 0; i < maximumCacheEntries; ++i) {
            WORD lengths[2];
            CachedRom entry;
            char name[MAX_PATH], title[121];
            if (fread(lengths, sizeof(lengths), 1, file) != 1 || !lengths[0] || lengths[0] >= sizeof(name) ||
                !lengths[1] || lengths[1] >= sizeof(title) || fread(&entry.stamp, sizeof(entry.stamp), 1, file) != 1 ||
                fread(entry.game.identity, sizeof(entry.game.identity), 1, file) != 1 ||
                fread(name, lengths[0], 1, file) != 1 || fread(title, lengths[1], 1, file) != 1) break;
            if (memchr(name, 0, lengths[0]) || memchr(title, 0, lengths[1])) continue;
            entry.game.path.assign(name, lengths[0]);
            entry.game.title.assign(title, lengths[1]);
            cached[entry.game.path] = entry;
        }
    }
    fclose(file);
}

void WriteRomCache(const std::string& path, DWORD revision, const RomCache& current) {
    char temporary[MAX_PATH];
    if (!GetTempFileName(CApp::GetModulePath(), "rom", 0, temporary)) return;
    FILE* file = fopen(temporary, "wb");
    bool ok = file != NULL;
    if (file) {
        ok = fwrite(romCacheTag, sizeof(romCacheTag), 1, file) == 1 && fwrite(&revision, sizeof(revision), 1, file) == 1;
        for (RomCache::const_iterator it = current.begin(); ok && it != current.end(); ++it) {
            const CachedRom& entry = it->second;
            WORD lengths[] = { static_cast<WORD>(entry.game.path.size()), static_cast<WORD>(entry.game.title.size()) };
            ok = fwrite(lengths, sizeof(lengths), 1, file) == 1 && fwrite(&entry.stamp, sizeof(entry.stamp), 1, file) == 1 &&
                fwrite(entry.game.identity, sizeof(entry.game.identity), 1, file) == 1 &&
                fwrite(entry.game.path.data(), lengths[0], 1, file) == 1 && fwrite(entry.game.title.data(), lengths[1], 1, file) == 1;
        }
        ok = fclose(file) == 0 && ok;
    }
    if (!ok || !MoveFileEx(temporary, path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) DeleteFile(temporary);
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

std::string KDatabaseTitle(const BYTE* image, DWORD size) {
    BYTE key[32] = { 0 };
    if (size < 16) return "";
    if (!memcmp(image, "NES\x1a", 4)) {
        KSha256(image, size, key);
    } else {
        // No-Intro hashes disk sides without the optional 16-byte wrapper.
        if (!memcmp(image, "FDS\x1a", 4)) {
            image += 16;
            size -= 16;
        }
        if (!size || size % 65500 || size > 8 * 65500) return "";
        HCRYPTPROV provider;
        if (!CryptAcquireContextA(&provider, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) return "";
        HCRYPTHASH hash;
        bool ok = false;
        if (CryptCreateHash(provider, CALG_SHA1, 0, 0, &hash)) {
            DWORD length = 20;
            ok = CryptHashData(hash, image, size, 0) &&
                 CryptGetHashParam(hash, HP_HASHVAL, key, &length, 0) && length == 20;
            CryptDestroyHash(hash);
        }
        CryptReleaseContext(provider, 0);
        if (!ok) return "";
    }
    return FindName(key);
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

bool KReadRomImage(const char* path, KSetup& setup) {
    size_t offset, size;
    if (!OriginalImage(path, setup.rom, offset, size)) return false;
    setup.rom.resize(offset + size);
    setup.settings[4] = setup.rom[0] == 'F' ? 1 : 0;
    if (setup.settings[4] && setup.host)
        setup.stateTransfer = setup.allowLateJoin = setup.backBuffer = false;
    KSha256(&setup.rom[0], static_cast<DWORD>(setup.rom.size()), setup.identity);
    setup.title = GameName(path, &setup.rom[offset], static_cast<DWORD>(size), setup.identity);
    return true;
}

bool KReadRom(NES* nes, KSetup& setup) {
    if (!nes || nes->rom->IsIpsPatched() || nes->rom->IsNSF() ||
        !KReadRomImage(nes->rom->GetFullPathName(), setup)) return false;
    setup.settings[0] = static_cast<BYTE>(nes->GetRenderMethod());
    setup.settings[1] = static_cast<BYTE>(nes->GetIrqType());
    setup.settings[2] = nes->GetFrameIRQmode() ? 1 : 0;
    setup.settings[3] = nes->GetVideoMode() ? 1 : 0;
    if ((nes->rom->GetMapperNo() == 20) != (setup.rom[0] == 'F')) return false;
    return true;
}

bool KCheckRom(KBytes& data, const BYTE expected[32]) {
    size_t offset, size;
    BYTE hash[32];
    if (!Image(data, offset, size) || data.size() != offset + size) return false;
    KSha256(&data[0], static_cast<DWORD>(data.size()), hash);
    return !memcmp(hash, expected, 32);
}

std::string KKailleraTitle(const char* path) {
    KBytes image;
    size_t offset, size;
    if (!OriginalImage(path, image, offset, size)) return "";
    BYTE hash[32];
    KSha256(&image[0], static_cast<DWORD>(offset + size), hash);
    return KailleraName(path, &image[offset], static_cast<DWORD>(size), hash);
}

bool KMatchRomPath(const char* path, const BYTE identity[32]) {
    KBytes image;
    size_t offset, size;
    if (!OriginalImage(path, image, offset, size)) return false;
    image.resize(offset + size);
    return KCheckRom(image, identity);
}

void KScanRoms(std::vector<KRomEntry>& games, const volatile LONG* cancel) {
    games.clear();
    DWORD databaseSize;
    const BYTE* database = RomDatabase(databaseSize);
    const DWORD revision = database ? CRC::CrcRev(databaseSize, const_cast<BYTE*>(database)) : 0;
    const std::string cachePath = CPathlib::MakePath(CApp::GetModulePath(), VNK_ROMCACHE_FILE);
    RomCache cached, current;
    ReadRomCache(cachePath, revision, cached);
    bool changed = false;
    std::vector<std::string> folders(1, RomFolder());
    while (!folders.empty() && !(cancel && *cancel) && current.size() < maximumCacheEntries) {
        std::string prefix = folders.back();
        folders.pop_back();
        if (prefix.empty()) continue;
        if (prefix[prefix.size() - 1] != '\\') prefix += '\\';
        WIN32_FIND_DATA item;
        HANDLE search = FindFirstFile((prefix + "*").c_str(), &item);
        if (search == INVALID_HANDLE_VALUE) continue;
        do {
            std::string path = prefix + item.cFileName;
            if (path.size() >= MAX_PATH) continue;
            if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (!(item.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && strcmp(item.cFileName, ".") &&
                    strcmp(item.cFileName, "..")) folders.push_back(path);
                continue;
            }
            std::string ext = CPathlib::SplitExt(item.cFileName);
            if (lstrcmpi(ext.c_str(), ".nes") && lstrcmpi(ext.c_str(), ".fds") && lstrcmpi(ext.c_str(), ".zip") && lstrcmpi(ext.c_str(), ".lzh") &&
                lstrcmpi(ext.c_str(), ".rar") && lstrcmpi(ext.c_str(), ".cab")) continue;
            RomStamp stamp;
            stamp.sizeHigh = item.nFileSizeHigh;
            stamp.sizeLow = item.nFileSizeLow;
            stamp.written = item.ftLastWriteTime;
            stamp.created = item.ftCreationTime;
            RomCache::const_iterator previous = cached.find(path);
            if (previous != cached.end() && stamp.Same(previous->second.stamp)) {
                current.insert(*previous);
                continue;
            }
            CachedRom entry;
            KBytes image;
            size_t offset, size;
            if (!OriginalImage(path.c_str(), image, offset, size)) continue;
            KSha256(&image[0], static_cast<DWORD>(offset + size), entry.game.identity);
            entry.stamp = stamp;
            entry.game.path = path;
            entry.game.title = KailleraName(path.c_str(), &image[offset], static_cast<DWORD>(size), entry.game.identity);
            current[path] = entry;
            changed = true;
        } while (!(cancel && *cancel) && current.size() < maximumCacheEntries && FindNextFile(search, &item));
        FindClose(search);
    }
    if (cancel && *cancel) return;
    if (changed || cached.size() != current.size()) WriteRomCache(cachePath, revision, current);
    games.reserve(current.size());
    for (RomCache::const_iterator it = current.begin(); it != current.end(); ++it) games.push_back(it->second.game);
}

void KCaptureSave(NES* nes, KBytes& data, const KBytes& original) {
    data.clear();
    if (nes->rom->GetMapperNo() == 20) {
        // Only transfer changes relative to the original disk. An unchanged
        // disk compresses to a short run of zeros, even for eight sides.
        size_t length = 65500UL * nes->rom->GetDiskNo();
        if (original.size() != length + 16 || original[0] != 'F') return;
        data.resize(32 + length);
        KSha256(nes->rom->GetDISKBIOS(), 8192, &data[0]);
        for (size_t i = 0; i < length; ++i)
            data[32 + i] = original[16 + i] ^ nes->rom->GetPROM()[16 + i];
        return;
    }
    const int length = nes->GetSAVERAM_SIZE();
    if (nes->rom->IsSAVERAM() && length > 0 && length <= sizeof(WRAM)) data.assign(WRAM, WRAM + length);
}

bool KDiskSaveMatches(NES* nes, const BYTE* data, size_t size) {
    BYTE bios[32];
    KSha256(nes->rom->GetDISKBIOS(), 8192, bios);
    return size == 32 + 65500UL * nes->rom->GetDiskNo() && !memcmp(bios, data, 32);
}

bool KApplySave(NES* nes, const KSetup& setup) {
    const KBytes& data = setup.save;
    if (nes->rom->GetMapperNo() == 20) {
        size_t length = 65500UL * nes->rom->GetDiskNo();
        if (data.empty() || !KDiskSaveMatches(nes, &data[0], data.size())) return false;
        KSetup original;
        if (!KReadRomImage(nes->rom->GetFullPathName(), original) ||
            original.rom.size() != length + 16 || memcmp(original.identity, setup.identity, 32)) return false;
        for (size_t i = 0; i < length; ++i) {
            nes->rom->GetPROM()[16 + i] = original.rom[16 + i] ^ data[32 + i];
            nes->rom->GetDISK()[16 + i] = data[32 + i] ? 0xff : 0;
        }
        memset(DRAM, 0, sizeof(DRAM));
        return true;
    }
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
