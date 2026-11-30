#include "MovieChatLog.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "Pathlib.h"

namespace {
const char header[] = "VirtuaNES-K chat 1\n";
const size_t messageLimit = 200;
}

MovieChatLog::MovieChatLog() : next(0), changed(false) {}

void MovieChatLog::Open(const char* movie, bool replace) {
    path = std::string(movie) + ".chat";
    entries.clear();
    next = 0;
    changed = replace;
    if (replace) return;

    FILE* file = fopen(path.c_str(), "rb");
    if (!file) return;
    char line[224];
    if (fgets(line, sizeof(line), file) && !strcmp(line, header)) {
        while (fgets(line, sizeof(line), file)) {
            char* newline = strchr(line, '\n');
            if (!newline) break;
            *newline = 0;
            if (newline > line && newline[-1] == '\r') newline[-1] = 0;
            char* end;
            errno = 0;
            long frame = strtol(line, &end, 10);
            if (end != line && *end == '\t' && !errno && frame >= 0) Record(frame, end + 1);
        }
    }
    fclose(file);
    changed = false;
}

void MovieChatLog::Record(long frame, const char* message) {
    if (!entries.empty() && frame < entries.back().frame) return;
    Entry entry;
    entry.frame = frame;
    for (size_t i = 0; i < messageLimit && message[i]; ++i) {
        unsigned char c = message[i];
        if (c >= 32 && c != 127) entry.text += message[i];
    }
    if (entry.text.empty()) return;
    entries.push_back(entry);
    changed = true;
}

void MovieChatLog::DiscardFrom(long frame) {
    while (!entries.empty() && entries.back().frame >= frame) {
        entries.pop_back();
        changed = true;
    }
}

const char* MovieChatLog::AtFrame(long frame) {
    const char* text = NULL;
    while (next < entries.size() && entries[next].frame <= frame) {
        if (entries[next].frame == frame) text = entries[next].text.c_str();
        ++next;
    }
    return text;
}

bool MovieChatLog::Save() const {
    if (!changed) return true;
    if (entries.empty()) {
        return DeleteFile(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
    }

    std::string folder = CPathlib::SplitPath(path.c_str());
    char temporary[MAX_PATH];
    if (!GetTempFileName(folder.empty() ? "." : folder.c_str(), "vmv", 0, temporary)) return false;
    FILE* file = fopen(temporary, "wb");
    bool ok = file != NULL;
    if (file) {
        ok = fputs(header, file) >= 0;
        for (size_t i = 0; ok && i < entries.size(); ++i) {
            ok = fprintf(file, "%ld\t%s\n", entries[i].frame, entries[i].text.c_str()) >= 0;
        }
        ok = fclose(file) == 0 && ok;
    }
    if (ok && MoveFileEx(temporary, path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFile(temporary);
    return false;
}
