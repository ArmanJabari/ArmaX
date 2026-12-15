#pragma once

#include <windows.h>
#include <urlmon.h>
#include <string>
#include <vector>
#include <fstream>
#include <atomic>
#include <cstdio>
#include <cstring>

enum class FwStatus {
    Finding,
    SelectBoard,
    SelectVersion,
    Installing,
    NoFirmware,
    Connected
};

struct FwVersionInfo {
    const char* label;
    const char* date;
    const char* ver;
};

struct FwInstallContext {
    std::atomic<FwStatus> status{ FwStatus::Finding };
    std::atomic<bool> isPico2{ false };
    std::atomic<int> selectedBoard{ -1 };
    std::atomic<int> selectedVersion{ -1 };
};

class FwInstaller {
public:
    static constexpr int FW_VERSION_COUNT = 5;
    static constexpr FwVersionInfo FW_VERSIONS[FW_VERSION_COUNT] = {
        { "V1.29.0 (LATEST)", "20260824", "v1.29.0" },
        { "V1.28.0", "20260406", "v1.28.0" },
        { "V1.27.0", "20251209", "v1.27.0" },
        { "V1.26.1", "20250911", "v1.26.1" },
        { "V1.26.0 (RECOMMENDED)", "20250809", "v1.26.0" }
    };

    static HANDLE ScanOrInstall(std::string& foundPortName, FwInstallContext& ctx, std::atomic<bool>& stopWorker) {
        std::vector<std::string> ports = GetActivePicoPorts();
        if (ports.empty()) {
            std::string root;
            bool pico2 = false;
            if (!FindBootselDrive(root, pico2)) {
                if (ctx.status.load() != FwStatus::NoFirmware)
                    ctx.status.store(FwStatus::Finding);
                return INVALID_HANDLE_VALUE;
            }

            ctx.isPico2.store(pico2);
            ctx.selectedBoard.store(-1);
            ctx.selectedVersion.store(-1);
            ctx.status.store(FwStatus::SelectBoard);

            while (!stopWorker.load()) {
                std::string curRoot;
                bool curPico2 = false;
                if (!FindBootselDrive(curRoot, curPico2)) {
                    ctx.selectedBoard.store(-1);
                    ctx.selectedVersion.store(-1);
                    ctx.status.store(FwStatus::Finding);
                    return INVALID_HANDLE_VALUE;
                }

                int boardIdx = ctx.selectedBoard.load();
                int verIdx = ctx.selectedVersion.load();
                if (boardIdx >= 0 && verIdx >= 0) {
                    if (InstallMicroPython(ctx, curRoot, curPico2, boardIdx, verIdx))
                        ports = GetActivePicoPorts();
                    break;
                }

                Sleep(30);
            }

            if (stopWorker.load() || ports.empty())
                return INVALID_HANDLE_VALUE;
        }

        for (const auto& port : ports) {
            std::string portPath = "\\\\.\\" + port;
            HANDLE hSerial = CreateFileA(portPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            if (hSerial == INVALID_HANDLE_VALUE)
                continue;

            if (!ConfigurePort(hSerial, false)) {
                CloseHandle(hSerial);
                continue;
            }

            if (TryIdentify(hSerial)) {
                ConfigurePort(hSerial, true);
                foundPortName = port;
                ctx.status.store(FwStatus::Connected);
                return hSerial;
            }

            std::vector<unsigned char> fontData;
            std::vector<unsigned char> displayData;
            std::vector<unsigned char> terminalData;
            std::vector<unsigned char> protocolData;
            std::vector<unsigned char> runnerData;
            std::vector<unsigned char> configData;
            std::vector<unsigned char> historyData;
            std::vector<unsigned char> tuiData;
            std::vector<unsigned char> filesData;
            std::vector<unsigned char> transferData;
            std::vector<unsigned char> cmdlineData;
            std::vector<unsigned char> commandsData;
            std::vector<unsigned char> mainData;
            if (!LoadFirmwareFile("font8x8.py", fontData) || !LoadFirmwareFile("display.py", displayData) || !LoadFirmwareFile("terminal.py", terminalData) || !LoadFirmwareFile("protocol.py", protocolData) || !LoadFirmwareFile("runner.py", runnerData) || !LoadFirmwareFile("config.py", configData) || !LoadFirmwareFile("history.py", historyData) || !LoadFirmwareFile("tui.py", tuiData) || !LoadFirmwareFile("files.py", filesData) || !LoadFirmwareFile("transfer.py", transferData) || !LoadFirmwareFile("cmdline.py", cmdlineData) || !LoadFirmwareFile("commands.py", commandsData) || !LoadFirmwareFile("main.py", mainData)) {
                ctx.status.store(FwStatus::NoFirmware);
                CloseHandle(hSerial);
                return INVALID_HANDLE_VALUE;
            }

            ctx.status.store(FwStatus::Installing);

            if (UploadFirmwareFiles(hSerial, fontData, displayData, terminalData, protocolData, runnerData, configData, historyData, tuiData, filesData, transferData, cmdlineData, commandsData, mainData)) {
                for (int attempt = 0; attempt < 12; attempt++) {
                    if (TryIdentify(hSerial)) {
                        ConfigurePort(hSerial, true);
                        foundPortName = port;
                        ctx.status.store(FwStatus::Connected);
                        return hSerial;
                    }
                    Sleep(150);
                }
            }

            CloseHandle(hSerial);
        }

        if (ctx.status.load() != FwStatus::NoFirmware)
            ctx.status.store(FwStatus::Finding);

        return INVALID_HANDLE_VALUE;
    }

private:
    static bool FindBootselDrive(std::string& outRoot, bool& outIsPico2) {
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

    static bool IsValidUf2(const std::string& path) {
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

    static bool DownloadUf2(const std::string& url, std::string& outPath) {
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

    static bool CopyUf2(const std::string& src, const std::string& root) {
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

    static bool InstallMicroPython(FwInstallContext& ctx, const std::string& root, bool isPico2, int boardIdx, int verIdx) {
        if (verIdx < 0 || verIdx >= FW_VERSION_COUNT)
            verIdx = 0;

        const char* prefix = isPico2
            ? (boardIdx == 1 ? "RPI_PICO2_W" : "RPI_PICO2")
            : (boardIdx == 1 ? "RPI_PICO_W" : "RPI_PICO");

        const FwVersionInfo& info = FW_VERSIONS[verIdx];
        std::string url = std::string("https://micropython.org/resources/firmware/") + prefix + "-" + info.date + "-" + info.ver + ".uf2";

        ctx.status.store(FwStatus::Installing);

        std::string uf2Path;
        if (!DownloadUf2(url, uf2Path)) {
            ctx.status.store(FwStatus::NoFirmware);
            return false;
        }

        if (!CopyUf2(uf2Path, root)) {
            ctx.status.store(FwStatus::Finding);
            return false;
        }

        ULONGLONG start = GetTickCount64();
        while (GetTickCount64() - start < 20000) {
            if (!GetActivePicoPorts().empty()) {
                Sleep(2000);
                return true;
            }
            Sleep(250);
        }

        ctx.status.store(FwStatus::Finding);
        return false;
    }

    static bool ConfigurePort(HANDLE hSerial, bool nonBlocking) {
        DCB dcbSerialParams = { 0 };
        dcbSerialParams.DCBlength = sizeof(dcbSerialParams);
        if (!GetCommState(hSerial, &dcbSerialParams))
            return false;

        dcbSerialParams.BaudRate = CBR_115200;
        dcbSerialParams.ByteSize = 8;
        dcbSerialParams.StopBits = ONESTOPBIT;
        dcbSerialParams.Parity = NOPARITY;
        dcbSerialParams.fDtrControl = DTR_CONTROL_ENABLE;
        dcbSerialParams.fRtsControl = RTS_CONTROL_ENABLE;

        if (!SetCommState(hSerial, &dcbSerialParams))
            return false;

        COMMTIMEOUTS timeouts = { 0 };
        if (nonBlocking) {
            timeouts.ReadIntervalTimeout = MAXDWORD;
        } else {
            timeouts.ReadIntervalTimeout = 10;
            timeouts.ReadTotalTimeoutConstant = 40;
            timeouts.ReadTotalTimeoutMultiplier = 0;
            timeouts.WriteTotalTimeoutConstant = 100;
            timeouts.WriteTotalTimeoutMultiplier = 0;
        }
        SetCommTimeouts(hSerial, &timeouts);
        return true;
    }

    static std::vector<std::string> GetActivePicoPorts() {
        std::vector<std::string> activePorts;
        HKEY hSerialComm = NULL;
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &hSerialComm) == ERROR_SUCCESS) {
            char valueName[256];
            BYTE valueData[256];
            DWORD index = 0;
            while (true) {
                DWORD nameLen = sizeof(valueName);
                DWORD dataLen = sizeof(valueData);
                DWORD type = 0;
                LONG res = RegEnumValueA(hSerialComm, index++, valueName, &nameLen, NULL, &type, valueData, &dataLen);
                if (res != ERROR_SUCCESS)
                    break;
                if (type == REG_SZ && dataLen > 1) {
                    activePorts.emplace_back(reinterpret_cast<char*>(valueData));
                }
            }
            RegCloseKey(hSerialComm);
        }

        std::vector<std::string> picoPorts;
        if (activePorts.empty())
            return picoPorts;

        HKEY hUsb = NULL;
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Enum\\USB", 0, KEY_READ, &hUsb) == ERROR_SUCCESS) {
            char vidPidName[256];
            DWORD usbIndex = 0;
            while (true) {
                DWORD vidPidLen = sizeof(vidPidName);
                if (RegEnumKeyExA(hUsb, usbIndex++, vidPidName, &vidPidLen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
                    break;

                if (_strnicmp(vidPidName, "VID_2E8A", 8) != 0)
                    continue;

                HKEY hDeviceKey = NULL;
                if (RegOpenKeyExA(hUsb, vidPidName, 0, KEY_READ, &hDeviceKey) != ERROR_SUCCESS)
                    continue;

                char instanceName[256];
                DWORD instIndex = 0;
                while (true) {
                    DWORD instLen = sizeof(instanceName);
                    if (RegEnumKeyExA(hDeviceKey, instIndex++, instanceName, &instLen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
                        break;

                    std::string paramSubKey = std::string(instanceName) + "\\Device Parameters";
                    HKEY hParamKey = NULL;
                    if (RegOpenKeyExA(hDeviceKey, paramSubKey.c_str(), 0, KEY_READ, &hParamKey) == ERROR_SUCCESS) {
                        char portBuf[64] = { 0 };
                        DWORD portBufLen = sizeof(portBuf);
                        DWORD type = 0;
                        if (RegQueryValueExA(hParamKey, "PortName", NULL, &type, reinterpret_cast<BYTE*>(portBuf), &portBufLen) == ERROR_SUCCESS && type == REG_SZ) {
                            std::string portStr(portBuf);
                            for (const auto& active : activePorts) {
                                if (_stricmp(active.c_str(), portStr.c_str()) == 0) {
                                    bool exists = false;
                                    for (const auto& p : picoPorts) {
                                        if (_stricmp(p.c_str(), portStr.c_str()) == 0) {
                                            exists = true;
                                            break;
                                        }
                                    }
                                    if (!exists)
                                        picoPorts.push_back(portStr);
                                }
                            }
                        }
                        RegCloseKey(hParamKey);
                    }
                }
                RegCloseKey(hDeviceKey);
            }
            RegCloseKey(hUsb);
        }

        return picoPorts;
    }

    static bool LoadFirmwareFile(const char* fileName, std::vector<unsigned char>& outData) {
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

    static bool ReadUntil(HANDLE hSerial, const std::string& target, ULONGLONG maxWaitMs, std::string* outAccum = nullptr) {
        std::string accum;
        ULONGLONG start = GetTickCount64();
        char buf[128];

        while (GetTickCount64() - start < maxWaitMs) {
            DWORD bytesRead = 0;
            if (ReadFile(hSerial, buf, sizeof(buf) - 1, &bytesRead, NULL) && bytesRead > 0) {
                accum.append(buf, bytesRead);
                if (accum.find(target) != std::string::npos) {
                    if (outAccum)
                        *outAccum = accum;
                    return true;
                }
            }
        }

        if (outAccum)
            *outAccum = accum;
        return false;
    }

    static bool TryIdentify(HANDLE hSerial) {
        PurgeComm(hSerial, PURGE_RXCLEAR | PURGE_TXCLEAR);
        const char* ping = "IDENTIFY\r\n";
        DWORD written = 0;
        if (!WriteFile(hSerial, ping, (DWORD)strlen(ping), &written, NULL))
            return false;

        return ReadUntil(hSerial, "PICO_OK", 90);
    }

    static bool EnterRawRepl(HANDLE hSerial) {
        for (int attempt = 0; attempt < 2; attempt++) {
            PurgeComm(hSerial, PURGE_RXCLEAR | PURGE_TXCLEAR);
            DWORD written = 0;
            const char ctrlC[] = "\r\x03\x03";
            if (!WriteFile(hSerial, ctrlC, 3, &written, NULL))
                return false;

            Sleep(60);
            PurgeComm(hSerial, PURGE_RXCLEAR);

            const char ctrlA[] = "\r\x01";
            if (!WriteFile(hSerial, ctrlA, 2, &written, NULL))
                return false;

            if (ReadUntil(hSerial, "raw REPL; CTRL-B to exit", 500)) {
                ReadUntil(hSerial, ">", 200);
                PurgeComm(hSerial, PURGE_RXCLEAR);
                return true;
            }
        }
        return false;
    }

    static bool ExecRawCommand(HANDLE hSerial, const std::string& cmd) {
        std::string payload = cmd + "\x04";
        DWORD written = 0;
        if (!WriteFile(hSerial, payload.c_str(), (DWORD)payload.size(), &written, NULL))
            return false;

        std::string resp;
        if (!ReadUntil(hSerial, "\x04\x04>", 2000, &resp))
            return false;

        if (resp.find("OK") == std::string::npos)
            return false;

        size_t firstEot = resp.find('\x04');
        size_t secondEot = resp.find('\x04', firstEot + 1);
        if (firstEot == std::string::npos || secondEot == std::string::npos || secondEot != firstEot + 1)
            return false;

        return true;
    }

    static bool UploadSingleRaw(HANDLE hSerial, const char* remoteName, const std::vector<unsigned char>& data) {
        std::string openCmd = std::string("f = open('") + remoteName + "', 'wb')";
        if (!ExecRawCommand(hSerial, openCmd))
            return false;

        const size_t chunkSize = 128;
        char hexPair[3];
        for (size_t offset = 0; offset < data.size(); offset += chunkSize) {
            size_t end = offset + chunkSize;
            if (end > data.size())
                end = data.size();

            std::string cmd = "f.write(bytes.fromhex('";
            cmd.reserve(cmd.size() + (end - offset) * 2 + 4);
            for (size_t i = offset; i < end; i++) {
                sprintf(hexPair, "%02x", data[i]);
                cmd += hexPair;
            }
            cmd += "'))";

            if (!ExecRawCommand(hSerial, cmd)) {
                ExecRawCommand(hSerial, "f.close()");
                return false;
            }
        }

        return ExecRawCommand(hSerial, "f.flush(); f.close()");
    }

    static bool UploadFirmwareFiles(HANDLE hSerial, const std::vector<unsigned char>& fontData, const std::vector<unsigned char>& displayData, const std::vector<unsigned char>& terminalData, const std::vector<unsigned char>& protocolData, const std::vector<unsigned char>& runnerData, const std::vector<unsigned char>& configData, const std::vector<unsigned char>& historyData, const std::vector<unsigned char>& tuiData, const std::vector<unsigned char>& filesData, const std::vector<unsigned char>& transferData, const std::vector<unsigned char>& cmdlineData, const std::vector<unsigned char>& commandsData, const std::vector<unsigned char>& mainData) {
        if (!EnterRawRepl(hSerial))
            return false;

        if (!UploadSingleRaw(hSerial, "font8x8.py", fontData))
            return false;

        if (!UploadSingleRaw(hSerial, "display.py", displayData))
            return false;

        if (!UploadSingleRaw(hSerial, "terminal.py", terminalData))
            return false;

        if (!UploadSingleRaw(hSerial, "protocol.py", protocolData))
            return false;

        if (!UploadSingleRaw(hSerial, "runner.py", runnerData))
            return false;

        if (!UploadSingleRaw(hSerial, "config.py", configData))
            return false;

        if (!UploadSingleRaw(hSerial, "history.py", historyData))
            return false;

        if (!UploadSingleRaw(hSerial, "tui.py", tuiData))
            return false;

        if (!UploadSingleRaw(hSerial, "files.py", filesData))
            return false;

        if (!UploadSingleRaw(hSerial, "transfer.py", transferData))
            return false;

        if (!UploadSingleRaw(hSerial, "cmdline.py", cmdlineData))
            return false;

        if (!UploadSingleRaw(hSerial, "commands.py", commandsData))
            return false;

        if (!UploadSingleRaw(hSerial, "main.py", mainData))
            return false;

        DWORD written = 0;
        const char exitRaw = '\x02';
        WriteFile(hSerial, &exitRaw, 1, &written, NULL);
        Sleep(40);

        const char softReset = '\x04';
        WriteFile(hSerial, &softReset, 1, &written, NULL);
        Sleep(250);

        PurgeComm(hSerial, PURGE_RXCLEAR | PURGE_TXCLEAR);
        return true;
    }
};
