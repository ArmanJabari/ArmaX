#pragma once

#include <windows.h>
#include <urlmon.h>
#include <string>
#include <fstream>
#include <cstring>

namespace Uf2Flasher {

inline bool FindBootselDrive(std::string& outRoot, bool& outIsPico2) {
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (!(mask & (1u << i)))
            continue;
        char root[4] = { (char)('A' + i), ':', '\\', 0 };
        if (GetDriveTypeA(root) != DRIVE_REMOVABLE)
            continue;
        char label[MAX_PATH + 1] = { 0 };
        if (GetVolumeInformationA(root, label, sizeof(label), NULL, NULL, NULL, NULL, 0)) {
            if (_stricmp(label, "RPI-RP2") == 0) {
                outRoot = root;
                outIsPico2 = false;
                return true;
            }
            if (_stricmp(label, "RP2350") == 0) {
                outRoot = root;
                outIsPico2 = true;
                return true;
            }
        }
    }
    return false;
}

inline bool IsValidUf2(const std::string& path) {
    std::ifstream f(path.c_str(), std::ios::binary | std::ios::ate);
    if (!f.is_open())
        return false;

    std::streamoff size = f.tellg();
    if (size <= 0 || size % 512 != 0)
        return false;

    f.seekg(0);
    char magic[4] = { 0 };
    f.read(magic, 4);
    return f.gcount() == 4 && memcmp(magic, "UF2\n", 4) == 0;
}

inline bool DownloadUf2(const std::string& url, std::string& outPath) {
    char tmpDir[MAX_PATH];
    DWORD n = GetTempPathA(MAX_PATH, tmpDir);
    if (n == 0 || n >= MAX_PATH)
        return false;

    const char* baseName = strrchr(url.c_str(), '/');
    baseName = baseName ? baseName + 1 : url.c_str();
    outPath = std::string(tmpDir) + "armax_" + baseName;

    if (IsValidUf2(outPath))
        return true;

    DeleteFileA(outPath.c_str());
    if (URLDownloadToFileA(NULL, url.c_str(), outPath.c_str(), 0, NULL) != S_OK) {
        DeleteFileA(outPath.c_str());
        return false;
    }
    if (!IsValidUf2(outPath)) {
        DeleteFileA(outPath.c_str());
        return false;
    }
    return true;
}

inline bool CopyUf2(const std::string& src, const std::string& root) {
    std::string dst = root + "firmware.uf2";
    if (CopyFileA(src.c_str(), dst.c_str(), FALSE))
        return true;

    ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 3000) {
        std::string tmp;
        bool dummy = false;
        if (!FindBootselDrive(tmp, dummy))
            return true;
        Sleep(100);
    }
    return false;
}

}
