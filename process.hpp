#pragma once
// Runs FFmpeg without a console window, with pipes to feed it and read from it.
#include "edit.hpp"

#include <filesystem>
#include <memory>
#include <string>

namespace hfw {

class Process {
public:
    Process();
    ~Process();                       // leaves the program running
    Process(Process const&) = delete;
    Process& operator=(Process const&) = delete;

    struct Pipes { bool in = false, out = false; };
    // The program's messages go to `log`, if there is one.
    bool start(std::filesystem::path const& program, Args const& args, Pipes pipes, std::filesystem::path const& log = {});
    bool write(void const* data, size_t size);
    size_t read(void* data, size_t size);          // as much as there is, 0 at the end
    bool readAll(void* data, size_t size);         // exactly that much, false if it ends first
    void closeInput();
    int wait();                                    // exit code
    void kill();                                   // from any thread, once started

private:
    struct Handles;
    std::unique_ptr<Handles> m;
};

std::string utf8(std::filesystem::path const& path);
std::filesystem::path fromUtf8(std::string const& path);
std::string readText(std::filesystem::path const& path);
std::filesystem::path saveFolder();                // the mod's own folder
std::filesystem::path scratchFile(char const* name, char const* extension); // a new name in it each time
// `name`.mp4 in the folder, or with a number behind it if that's taken.
std::filesystem::path freeName(std::filesystem::path const& folder, std::string const& name, char const* extension);

} // namespace hfw
