#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <fstream>
#include <iterator>
#include <cstring>

namespace FwFiles {

inline constexpr const char* FW_FILES[] = {
    "font8x8.py",
    "display.py",
    "terminal.py",
    "protocol.py",
    "runner.py",
    "config.py",
    "history.py",
    "tui.py",
    "files.py",
    "transfer.py",
    "cmdline.py",
    "commands.py",
    "wifi.py",
    "main.py"
};
inline constexpr size_t FW_FILE_COUNT = sizeof(FW_FILES) / sizeof(FW_FILES[0]);

struct LoadedFwFile {
    const char* name;
    std::vector<unsigned char> data;
};

inline bool LoadFirmwareFile(const char* fileName, std::vector<unsigned char>& outData) {
    char fwPath[MAX_PATH];
    GetModuleFileNameA(NULL, fwPath, MAX_PATH);
    char* slash = strrchr(fwPath, '\\');
    if (!slash)
        return false;

    *(slash + 1) = '\0';
    std::string full = std::string(fwPath) + "firmware\\" + fileName;

    std::ifstream file(full.c_str(), std::ios::binary);
    if (!file.is_open())
        return false;

    outData.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return !outData.empty();
}

inline bool LoadAllFirmwareFiles(std::vector<LoadedFwFile>& outFiles) {
    outFiles.clear();
    outFiles.reserve(FW_FILE_COUNT);

    for (size_t i = 0; i < FW_FILE_COUNT; i++) {
        std::vector<unsigned char> data;
        if (!LoadFirmwareFile(FW_FILES[i], data))
            return false;
        outFiles.push_back({ FW_FILES[i], std::move(data) });
    }

    return true;
}

}
