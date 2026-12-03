#pragma once

#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <fstream>
#include <thread>
#include <mutex>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

class FileDownload {
public:
    enum class Event {
        None,
        Done,
        Disconnected
    };

    FileDownload()
        : downloading(false),
          stopRequested(false),
          pendingEvent(Event::None),
          fileSize(0) {}

    ~FileDownload() {
        Stop();
    }

    void Stop() {
        stopRequested.store(true);
        if (worker.joinable())
            worker.join();
        stopRequested.store(false);
        downloading.store(false);
    }

    void Reset() {
        Stop();
        std::lock_guard<std::mutex> lock(mtx);
        pendingEvent.store(Event::None);
        fileName.clear();
        fileSize = 0;
    }

    bool IsDownloading() const {
        return downloading.load();
    }

    Event PollEvent() {
        return pendingEvent.exchange(Event::None);
    }

    bool StartDownload(HANDLE hSerial, const std::string& name, uint64_t size) {
        if (hSerial == INVALID_HANDLE_VALUE || IsDownloading() || name.empty())
            return false;

        if (worker.joinable())
            worker.join();

        {
            std::lock_guard<std::mutex> lock(mtx);
            fileName = name;
            fileSize = size;
        }

        stopRequested.store(false);
        pendingEvent.store(Event::None);
        downloading.store(true);
        worker = std::thread(&FileDownload::RunDownload, this, hSerial);
        return true;
    }

private:
    std::atomic<bool> downloading;
    std::atomic<bool> stopRequested;
    std::atomic<Event> pendingEvent;

    mutable std::mutex mtx;
    std::thread worker;

    std::string fileName;
    uint64_t fileSize;

    static void SetBlockingTimeouts(HANDLE hSerial, bool blocking) {
        COMMTIMEOUTS timeouts = { 0 };
        if (blocking) {
            timeouts.ReadIntervalTimeout = 10;
            timeouts.ReadTotalTimeoutConstant = 40;
            timeouts.ReadTotalTimeoutMultiplier = 0;
            timeouts.WriteTotalTimeoutConstant = 500;
            timeouts.WriteTotalTimeoutMultiplier = 0;
        } else {
            timeouts.ReadIntervalTimeout = MAXDWORD;
        }
        SetCommTimeouts(hSerial, &timeouts);
    }

    static std::string GetDownloadFolder() {
        char exePath[MAX_PATH] = { 0 };
        if (GetModuleFileNameA(NULL, exePath, MAX_PATH) == 0)
            return "";
        char* slash = strrchr(exePath, '\\');
        if (!slash)
            return "";
        *(slash + 1) = '\0';
        std::string folder = std::string(exePath) + "download";
        CreateDirectoryA(folder.c_str(), NULL);
        DWORD attrs = GetFileAttributesA(folder.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY))
            return "";
        return folder;
    }

    static std::string SanitizeFileName(const std::string& raw) {
        size_t slash = raw.find_last_of("\\/");
        std::string clean = (slash == std::string::npos) ? raw : raw.substr(slash + 1);
        for (size_t i = 0; i < clean.size(); i++) {
            char c = clean[i];
            if (c == '<' || c == '>' || c == ':' || c == '"' || c == '|' || c == '?' || c == '*')
                clean[i] = '_';
        }
        return clean;
    }

    static bool DecodeHexLine(const std::string& hex, std::vector<unsigned char>& out) {
        if (hex.empty() || (hex.size() & 1) != 0)
            return false;
        out.clear();
        out.reserve(hex.size() / 2);
        for (size_t i = 0; i < hex.size(); i += 2) {
            unsigned int byteVal = 0;
            char pair[3] = { hex[i], hex[i + 1], '\0' };
            char* endPtr = nullptr;
            byteVal = static_cast<unsigned int>(strtoul(pair, &endPtr, 16));
            if (endPtr != pair + 2)
                return false;
            out.push_back(static_cast<unsigned char>(byteVal));
        }
        return true;
    }

    bool WriteAll(HANDLE hSerial, const std::string& data, bool& disconnected) {
        DWORD totalWritten = 0;
        DWORD totalSize = static_cast<DWORD>(data.size());
        while (totalWritten < totalSize && !stopRequested.load()) {
            DWORD errors = 0;
            COMSTAT stat;
            if (!ClearCommError(hSerial, &errors, &stat)) {
                disconnected = true;
                return false;
            }
            DWORD written = 0;
            if (!WriteFile(hSerial, data.data() + totalWritten, totalSize - totalWritten, &written, NULL)) {
                disconnected = true;
                return false;
            }
            if (written == 0)
                return false;
            totalWritten += written;
        }
        return totalWritten == totalSize;
    }

    bool ReadLine(HANDLE hSerial, ULONGLONG maxWaitMs, std::string& outLine, bool& disconnected) {
        outLine.clear();
        ULONGLONG start = GetTickCount64();
        char ch = 0;

        while (!stopRequested.load() && (GetTickCount64() - start < maxWaitMs)) {
            DWORD errors = 0;
            COMSTAT stat;
            if (!ClearCommError(hSerial, &errors, &stat)) {
                disconnected = true;
                return false;
            }

            DWORD bytesRead = 0;
            if (!ReadFile(hSerial, &ch, 1, &bytesRead, NULL)) {
                disconnected = true;
                return false;
            }

            if (bytesRead > 0) {
                if (ch == '\n') {
                    if (!outLine.empty() && outLine.back() == '\r')
                        outLine.pop_back();
                    return true;
                }
                outLine.push_back(ch);
            }
        }
        return false;
    }

    void RunDownload(HANDLE hSerial) {
        std::string nameCopy;
        uint64_t expectedSize = 0;
        {
            std::lock_guard<std::mutex> lock(mtx);
            nameCopy = fileName;
            expectedSize = fileSize;
        }

        bool disconnected = false;
        bool transferOk = false;
        SetBlockingTimeouts(hSerial, true);
        PurgeComm(hSerial, PURGE_RXCLEAR | PURGE_TXCLEAR);

        std::string folder = GetDownloadFolder();
        std::string safeName = SanitizeFileName(nameCopy);
        if (folder.empty() || safeName.empty()) {
            WriteAll(hSerial, "GET_ABORT\n", disconnected);
            SetBlockingTimeouts(hSerial, false);
            downloading.store(false);
            if (!stopRequested.load())
                pendingEvent.store(disconnected ? Event::Disconnected : Event::Done);
            return;
        }

        std::string fullPath = folder + "\\" + safeName;
        std::ofstream outFile(fullPath.c_str(), std::ios::binary | std::ios::trunc);
        if (!outFile.is_open()) {
            WriteAll(hSerial, "GET_ABORT\n", disconnected);
            SetBlockingTimeouts(hSerial, false);
            downloading.store(false);
            if (!stopRequested.load())
                pendingEvent.store(disconnected ? Event::Disconnected : Event::Done);
            return;
        }

        if (WriteAll(hSerial, "GET_GO\n", disconnected)) {
            uint64_t received = 0;
            std::string line;
            std::vector<unsigned char> chunk;
            bool loopOk = true;

            while (received < expectedSize && !stopRequested.load()) {
                if (!ReadLine(hSerial, 3000, line, disconnected)) {
                    loopOk = false;
                    break;
                }
                if (line.empty())
                    continue;
                if (line == "__get_err__" || !DecodeHexLine(line, chunk)) {
                    loopOk = false;
                    break;
                }
                outFile.write(reinterpret_cast<const char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
                if (!outFile.good()) {
                    loopOk = false;
                    break;
                }
                received += chunk.size();
                if (!WriteAll(hSerial, "__ack__\n", disconnected)) {
                    loopOk = false;
                    break;
                }
            }

            outFile.close();

            if (loopOk && received == expectedSize && !stopRequested.load() && !disconnected) {
                std::string finalResp;
                if (ReadLine(hSerial, 3000, finalResp, disconnected) && finalResp == "__get_ok__") {
                    transferOk = true;
                }
            }
        } else {
            outFile.close();
        }

        if (!transferOk) {
            DeleteFileA(fullPath.c_str());
        }

        SetBlockingTimeouts(hSerial, false);
        downloading.store(false);

        if (stopRequested.load())
            return;

        if (transferOk) {
            ShellExecuteA(NULL, "open", folder.c_str(), NULL, NULL, SW_SHOWNORMAL);
        }

        pendingEvent.store(disconnected ? Event::Disconnected : Event::Done);
    }
};