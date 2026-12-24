#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <cstring>

namespace PicoPorts {

inline std::vector<std::string> GetActive() {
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

}
