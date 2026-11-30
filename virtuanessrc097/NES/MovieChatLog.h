#ifndef VIRTUANES_K_MOVIE_CHAT_LOG_H
#define VIRTUANES_K_MOVIE_CHAT_LOG_H

#include <string>
#include <vector>

class MovieChatLog {
public:
    MovieChatLog();
    void Open(const char* movie, bool replace);
    void Record(long frame, const char* message);
    void DiscardFrom(long frame);
    void Rewind() { next = 0; }
    const char* NextAtFrame(long frame);
    bool Save() const;

private:
    struct Entry {
        long frame;
        std::string text;
    };
    std::string path;
    std::vector<Entry> entries;
    size_t next;
    bool changed;
};

#endif
