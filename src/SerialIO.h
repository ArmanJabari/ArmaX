#pragma once

#include <windows.h>
#include <string>
#include <atomic>

namespace SerialIO {

inline void SetBlockingTimeouts(HANDLE hSerial, bool blocking) {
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

inline bool WriteAll(HANDLE hSerial, const std::string& data, bool& disconnected, const std::atomic<bool>& stopRequested) {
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

inline bool ReadLine(HANDLE hSerial, ULONGLONG maxWaitMs, std::string& outLine, bool& disconnected, const std::atomic<bool>& stopRequested) {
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

} // namespace SerialIO
