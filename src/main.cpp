#include <windows.h>
#include <shellapi.h>
#include <d3d9.h>
#include <string.h>
#include <dwmapi.h>
#include <cmath>
#include <vector>
#include <string>
#include <thread>
#include <mutex>
#include <atomic>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx9.h"
#include "font8x8.h"
#include "FwInstaller.h"
#include "FileUpload.h"
#include "History.h"

static const int             BASE_WIDTH = 320;
static const int             BASE_HEIGHT = 240;

static LPDIRECT3D9           g_pD3D = NULL;
static LPDIRECT3DDEVICE9     g_pd3dDevice = NULL;
static D3DPRESENT_PARAMETERS g_d3dpp = {};
static bool                  g_DeviceLost = false;
static UINT                  g_ResizeWidth = 0, g_ResizeHeight = 0;
static std::string           g_DroppedFilePath;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

struct Row {
    std::string text;
    bool prompt;
    bool uploading;
};

static char ToLowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static char ToUpperAscii(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

static bool IsAllUpperInput(const std::string& s) {
    bool hasUpper = false;
    bool hasLower = false;
    for (char c : s) {
        if (c >= 'A' && c <= 'Z') hasUpper = true;
        if (c >= 'a' && c <= 'z') hasLower = true;
    }
    return hasUpper && !hasLower;
}

static std::vector<std::string> GetCommandMatches(const std::string& prefix) {
    static const char* const COMMANDS[] = {
        "led 0",
        "led 1",
        "cpu -t",
        "cpu -f",
        "ram -f",
        "ram -a",
        "ram -t",
        "disk -f",
        "disk -a",
        "disk -t",
        "uptime",
        "cd ",
        "ls",
        "mk -f ",
        "mk -d ",
        "rm -f ",
        "rm -d ",
        "write ",
        "view ",
        "run ",
        "upload",
        "clear",
        "sys -u",
        "help"
    };

    std::vector<std::string> matches;
    if (prefix.empty())
        return matches;

    std::string lowerPrefix;
    lowerPrefix.reserve(prefix.size());
    for (char c : prefix)
        lowerPrefix.push_back(ToLowerAscii(c));

    bool upperMode = IsAllUpperInput(prefix);

    for (const char* cmd : COMMANDS) {
        std::string cand(cmd);
        if (cand.size() >= lowerPrefix.size() &&
            cand.compare(0, lowerPrefix.size(), lowerPrefix) == 0) {
            if (upperMode) {
                for (char& ch : cand)
                    ch = ToUpperAscii(ch);
            }
            matches.push_back(cand);
        }
    }
    return matches;
}

static std::string LongestCommonPrefix(const std::vector<std::string>& items) {
    if (items.empty())
        return "";
    std::string lcp = items[0];
    for (size_t i = 1; i < items.size(); i++) {
        size_t j = 0;
        while (j < lcp.size() && j < items[i].size() && lcp[j] == items[i][j])
            j++;
        lcp.resize(j);
    }
    return lcp;
}

static int GetInitialScale() {
    HDC hdc = GetDC(NULL);
    int dpi = 96;
    if (hdc) {
        dpi = GetDeviceCaps(hdc, LOGPIXELSX);
        ReleaseDC(NULL, hdc);
    }
    int scale = (dpi + 48) / 96;
    if (scale < 1) scale = 1;
    if (scale > 3) scale = 3;
    return scale;
}

static void ResizeClientArea(HWND hwnd, DWORD style, int clientW, int clientH, bool preservePos) {
    RECT wr = { 0, 0, clientW, clientH };
    AdjustWindowRect(&wr, style, FALSE);
    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;

    RECT curWin = { 100, 100, 100 + winW, 100 + winH };
    RECT curClient = { 0, 0, 0, 0 };
    if (GetWindowRect(hwnd, &curWin) && GetClientRect(hwnd, &curClient)) {
        int frameW = (curWin.right - curWin.left) - (curClient.right - curClient.left);
        int frameH = (curWin.bottom - curWin.top) - (curClient.bottom - curClient.top);
        winW = clientW + frameW;
        winH = clientH + frameH;
    }

    int x = preservePos ? curWin.left : 100;
    int y = preservePos ? curWin.top : 100;

    HMONITOR hMon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(MONITORINFO) };
    if (GetMonitorInfoA(hMon, &mi)) {
        if (x + winW > mi.rcWork.right)  x = mi.rcWork.right - winW;
        if (y + winH > mi.rcWork.bottom) y = mi.rcWork.bottom - winH;
        if (x < mi.rcWork.left)          x = mi.rcWork.left;
        if (y < mi.rcWork.top)           y = mi.rcWork.top;
    }

    SetWindowPos(hwnd, NULL, x, y, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);
}

static bool CreateDevice(HWND hwnd, UINT width, UINT height) {
    g_pD3D = Direct3DCreate9(D3D_SDK_VERSION);
    if (!g_pD3D)
        return false;

    ZeroMemory(&g_d3dpp, sizeof(g_d3dpp));
    g_d3dpp.Windowed = TRUE;
    g_d3dpp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    g_d3dpp.BackBufferWidth = width;
    g_d3dpp.BackBufferHeight = height;
    g_d3dpp.BackBufferFormat = D3DFMT_UNKNOWN;
    g_d3dpp.EnableAutoDepthStencil = FALSE;
    g_d3dpp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;

    if (g_pD3D->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
                             D3DCREATE_HARDWARE_VERTEXPROCESSING, &g_d3dpp, &g_pd3dDevice) >= 0)
        return true;
    if (g_pD3D->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
                             D3DCREATE_SOFTWARE_VERTEXPROCESSING, &g_d3dpp, &g_pd3dDevice) >= 0)
        return true;

    g_pD3D->Release();
    g_pD3D = NULL;
    return false;
}

static void CleanupDevice() {
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = NULL; }
    if (g_pD3D)       { g_pD3D->Release();       g_pD3D = NULL; }
}

static bool ResetDevice() {
    ImGui_ImplDX9_InvalidateDeviceObjects();
    HRESULT hr = g_pd3dDevice->Reset(&g_d3dpp);
    if (FAILED(hr))
        return false;
    ImGui_ImplDX9_CreateDeviceObjects();
    return true;
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg) {
        case WM_DROPFILES: {
            HDROP hDrop = (HDROP)wParam;
            char filePath[MAX_PATH] = { 0 };
            if (DragQueryFileA(hDrop, 0, filePath, MAX_PATH) > 0) {
                g_DroppedFilePath = filePath;
            }
            DragFinish(hDrop);
            return 0;
        }
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) {
                g_ResizeWidth = LOWORD(lParam);
                g_ResizeHeight = HIWORD(lParam);
            }
            return 0;
        case WM_MENUCHAR:
            return MAKELRESULT(0, MNC_CLOSE);
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU)
                return 0;
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    ImGui_ImplWin32_EnableDpiAwareness();

    char iconPath[MAX_PATH];
    GetModuleFileNameA(NULL, iconPath, MAX_PATH);
    char* slash = strrchr(iconPath, '\\');
    if (slash) {
        *(slash + 1) = '\0';
        strncat(iconPath, "assets\\icon.ico", sizeof(iconPath) - strlen(iconPath) - 1);
    }

    HICON hIconBig = (HICON)LoadImageA(NULL, iconPath, IMAGE_ICON,
                                       GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE);
    HICON hIconSmall = (HICON)LoadImageA(NULL, iconPath, IMAGE_ICON,
                                         GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE);

    WNDCLASSEXA wc = { sizeof(WNDCLASSEXA), CS_CLASSDC, WndProc, 0L, 0L, hInstance, hIconBig, NULL, NULL, NULL, "Armax-Display", hIconSmall };
    RegisterClassExA(&wc);

    int currentScale = GetInitialScale();
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr = { 0, 0, BASE_WIDTH * currentScale, BASE_HEIGHT * currentScale };
    AdjustWindowRect(&wr, style, FALSE);

    HWND hwnd = CreateWindowA(wc.lpszClassName, "Armax-Display", style, 100, 100,
                              wr.right - wr.left, wr.bottom - wr.top, NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        UnregisterClassA(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    ResizeClientArea(hwnd, style, BASE_WIDTH * currentScale, BASE_HEIGHT * currentScale, false);

    DragAcceptFiles(hwnd, TRUE);

    BOOL darkMode = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));

    SendMessageA(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIconBig);
    SendMessageA(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIconSmall);

    if (!CreateDevice(hwnd, (UINT)(BASE_WIDTH * currentScale), (UINT)(BASE_HEIGHT * currentScale))) {
        DestroyWindow(hwnd);
        UnregisterClassA(wc.lpszClassName, wc.hInstance);
        return 1;
    }
    g_ResizeWidth = g_ResizeHeight = 0;

    auto applyWindowScale = [&](int newScale) {
        if (newScale < 1) newScale = 1;
        if (newScale > 3) newScale = 3;
        if (newScale == currentScale)
            return;

        currentScale = newScale;
        ResizeClientArea(hwnd, style, BASE_WIDTH * currentScale, BASE_HEIGHT * currentScale, true);
    };

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = NULL;
    ImGui::StyleColorsDark();

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX9_Init(g_pd3dDevice);

    const D3DCOLOR clear_col = D3DCOLOR_RGBA(15, 15, 15, 255);

    const size_t COLS = 36;
    const size_t MAXROWS = 19;
    const size_t MAXHISTORY = 256;
    const size_t SCROLL_STEP = 1;
    size_t scrollOffset = 0;

    std::vector<std::string> history;
    std::string currentLine = "";
    size_t cursorPos = 0;
    std::string incomingBuffer = "";

    bool tabActive = false;
    std::string tabBase = "";
    int tabIndex = -1;
    auto resetTab = [&]() {
        tabActive = false;
        tabBase.clear();
        tabIndex = -1;
    };

    std::string connectedPort = "";
    HANDLE hSerial = INVALID_HANDLE_VALUE;
    FileUpload fileUpload;
    CmdHistory cmdHistory;
    bool scriptRunning = false;
    bool singleKeyMode = false;

    std::atomic<bool> stopWorker(false);
    std::atomic<bool> scanRequested(true);
    std::atomic<FwStatus> fwStatus(FwStatus::Finding);
    std::mutex serialMutex;
    HANDLE pendingSerial = INVALID_HANDLE_VALUE;
    std::string pendingPort = "";

    auto disconnect = [&]() {
        fileUpload.Reset();
        resetTab();
        scriptRunning = false;
        singleKeyMode = false;
        scrollOffset = 0;
        if (hSerial != INVALID_HANDLE_VALUE) {
            CloseHandle(hSerial);
            hSerial = INVALID_HANDLE_VALUE;
        }
        fwStatus.store(FwStatus::Finding);
        scanRequested.store(true);
    };

    std::thread workerThread([&]() {
        while (!stopWorker.load()) {
            if (scanRequested.load()) {
                std::string foundPort;
                HANDLE h = FwInstaller::ScanOrInstall(foundPort, fwStatus);
                if (h != INVALID_HANDLE_VALUE) {
                    std::lock_guard<std::mutex> lock(serialMutex);
                    pendingSerial = h;
                    pendingPort = foundPort;
                    scanRequested.store(false);
                } else {
                    for (int i = 0; i < 30 && !stopWorker.load(); i++) {
                        Sleep(50);
                    }
                }
            } else {
                Sleep(50);
            }
        }
    });

    MSG msg;
    ZeroMemory(&msg, sizeof(msg));
    while (msg.message != WM_QUIT) {
        if (PeekMessage(&msg, NULL, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            continue;
        }

        if (g_DeviceLost) {
            HRESULT hr = g_pd3dDevice->TestCooperativeLevel();
            if (hr == D3DERR_DEVICELOST) {
                Sleep(10);
                continue;
            }
            if (hr == D3DERR_DEVICENOTRESET) {
                if (!ResetDevice()) {
                    Sleep(10);
                    continue;
                }
            }
            g_DeviceLost = false;
        }

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            g_d3dpp.BackBufferWidth = g_ResizeWidth;
            g_d3dpp.BackBufferHeight = g_ResizeHeight;
            g_ResizeWidth = g_ResizeHeight = 0;
            if (!ResetDevice()) {
                g_DeviceLost = true;
                continue;
            }
        }

        if (!g_DroppedFilePath.empty()) {
            std::string dropped = g_DroppedFilePath;
            g_DroppedFilePath.clear();
            bool uploadReady = fileUpload.HasPendingDrop() ||
                               _stricmp(currentLine.c_str(), "upload") == 0 ||
                               _stricmp(currentLine.c_str(), "upload ") == 0;
            if (hSerial != INVALID_HANDLE_VALUE && !fileUpload.IsUploading() && !scriptRunning && !singleKeyMode && uploadReady) {
                bool upperPrefix = !currentLine.empty() && currentLine[0] == 'U';
                std::string uploadCmd;
                if (fileUpload.StageFile(dropped.c_str(), uploadCmd, upperPrefix)) {
                    cmdHistory.ResetBrowse();
                    resetTab();
                    currentLine = uploadCmd;
                    cursorPos = currentLine.length();
                }
            }
        }

        if (hSerial == INVALID_HANDLE_VALUE) {
            std::lock_guard<std::mutex> lock(serialMutex);
            if (pendingSerial != INVALID_HANDLE_VALUE) {
                hSerial = pendingSerial;
                connectedPort = pendingPort;
                pendingSerial = INVALID_HANDLE_VALUE;
                pendingPort.clear();
                fileUpload.Reset();
                resetTab();
                scriptRunning = false;
                singleKeyMode = false;
                history.clear();
                scrollOffset = 0;
                currentLine.clear();
                cursorPos = 0;
                incomingBuffer.clear();
            }
        } else {
            FileUpload::Event upEvent = fileUpload.PollEvent();
            if (upEvent == FileUpload::Event::Disconnected) {
                disconnect();
            }

            if (hSerial != INVALID_HANDLE_VALUE && !fileUpload.IsUploading()) {
                DWORD commErrors = 0;
                COMSTAT commStat;
                if (!ClearCommError(hSerial, &commErrors, &commStat)) {
                    disconnect();
                } else {
                    char chunk[128];
                    DWORD bytesRead = 0;
                    BOOL ok = ReadFile(hSerial, chunk, sizeof(chunk) - 1, &bytesRead, NULL);
                    if (!ok) {
                        disconnect();
                    } else if (bytesRead > 0) {
                        scrollOffset = 0;
                        chunk[bytesRead] = '\0';
                        incomingBuffer.append(chunk, bytesRead);

                        size_t nl;
                        while ((nl = incomingBuffer.find('\n')) != std::string::npos) {
                            std::string line = incomingBuffer.substr(0, nl);
                            if (!line.empty() && line.back() == '\r')
                                line.pop_back();

                            incomingBuffer.erase(0, nl + 1);

                            if (line == "__clear__") {
                                history.clear();
                            } else if (line == "__run_start__") {
                                scriptRunning = true;
                                resetTab();
                            } else if (line == "__run_end__") {
                                scriptRunning = false;
                                singleKeyMode = false;
                            } else if (line == "__key_start__") {
                                singleKeyMode = true;
                                resetTab();
                                currentLine.clear();
                                cursorPos = 0;
                            } else if (line == "__key_end__") {
                                singleKeyMode = false;
                            } else if (line == "__send_file__") {
                                if (fileUpload.StartUpload(hSerial)) {
                                    break;
                                } else {
                                    const char* abortCmd = "PUT_ABORT\n";
                                    DWORD bytesWritten = 0;
                                    if (!WriteFile(hSerial, abortCmd, (DWORD)strlen(abortCmd), &bytesWritten, NULL)) {
                                        disconnect();
                                        break;
                                    }
                                }
                            } else if (line == "__put_ready__" || line == "__ack__" || line == "__put_ok__" || line == "__put_err__") {
                            } else if (!line.empty()) {
                                history.push_back(line);
                                while (history.size() > MAXHISTORY)
                                    history.erase(history.begin());
                            }
                        }
                    }
                }
            }
        }

        ImGui_ImplDX9_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        if (io.KeyAlt && !io.KeyCtrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_1, false) || ImGui::IsKeyPressed(ImGuiKey_Keypad1, false)) {
                applyWindowScale(1);
                io.InputQueueCharacters.resize(0);
            } else if (ImGui::IsKeyPressed(ImGuiKey_2, false) || ImGui::IsKeyPressed(ImGuiKey_Keypad2, false)) {
                applyWindowScale(2);
                io.InputQueueCharacters.resize(0);
            } else if (ImGui::IsKeyPressed(ImGuiKey_3, false) || ImGui::IsKeyPressed(ImGuiKey_Keypad3, false)) {
                applyWindowScale(3);
                io.InputQueueCharacters.resize(0);
            }
        }

        if (hSerial != INVALID_HANDLE_VALUE) {
            if (ImGui::IsKeyPressed(ImGuiKey_PageUp))
                scrollOffset += SCROLL_STEP;
            if (ImGui::IsKeyPressed(ImGuiKey_PageDown))
                scrollOffset = scrollOffset > SCROLL_STEP ? scrollOffset - SCROLL_STEP : 0;

            if (io.MouseWheel != 0.0f) {
                int steps = (int)(io.MouseWheel * 3.0f);
                if (steps > 0)
                    scrollOffset += (size_t)steps;
                else if (steps < 0) {
                    size_t d = (size_t)(-steps);
                    scrollOffset = scrollOffset > d ? scrollOffset - d : 0;
                }
            }

            if (ImGui::IsKeyPressed(ImGuiKey_Enter))
                scrollOffset = 0;

            if (fileUpload.IsUploading()) {
                io.InputQueueCharacters.resize(0);
            } else if (singleKeyMode) {
                if (ImGui::IsKeyPressed(ImGuiKey_Escape) || (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C))) {
                    io.InputQueueCharacters.resize(0);
                    const char ctrlC = '\x03';
                    DWORD bytesWritten = 0;
                    if (!WriteFile(hSerial, &ctrlC, 1, &bytesWritten, NULL)) {
                        disconnect();
                    }
                } else if (ImGui::IsKeyPressed(ImGuiKey_Enter)) {
                    io.InputQueueCharacters.resize(0);
                    const char nlChar = '\n';
                    DWORD bytesWritten = 0;
                    if (!WriteFile(hSerial, &nlChar, 1, &bytesWritten, NULL)) {
                        disconnect();
                    }
                } else {
                    for (int i = 0; i < io.InputQueueCharacters.Size; i++) {
                        unsigned int c = io.InputQueueCharacters[i];
                        if (c >= 0x20 && c <= 0x7E) {
                            char ch = (char)c;
                            DWORD bytesWritten = 0;
                            if (!WriteFile(hSerial, &ch, 1, &bytesWritten, NULL)) {
                                disconnect();
                            }
                            break;
                        }
                    }
                    io.InputQueueCharacters.resize(0);
                }
            } else {
                if (scriptRunning && (ImGui::IsKeyPressed(ImGuiKey_Escape) || (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C)))) {
                    std::string activeText = incomingBuffer + currentLine;
                    if (!activeText.empty()) {
                        history.push_back(activeText);
                        while (history.size() > MAXHISTORY)
                            history.erase(history.begin());
                    }
                    incomingBuffer.clear();
                    currentLine.clear();
                    cursorPos = 0;
                    resetTab();
                    const char ctrlC = '\x03';
                    DWORD bytesWritten = 0;
                    if (!WriteFile(hSerial, &ctrlC, 1, &bytesWritten, NULL)) {
                        disconnect();
                    }
                }

                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V)) {
                    const char* clipText = ImGui::GetClipboardText();
                    if (clipText != nullptr) {
                        while (*clipText) {
                            char c = *clipText++;
                            if (c == '\r' || c == '\n') break;
                            if (c >= 0x20 && c <= 0x7E) {
                                currentLine.insert(cursorPos, 1, c);
                                cursorPos++;
                                resetTab();
                            }
                        }
                    }
                }

                for (int i = 0; i < io.InputQueueCharacters.Size; i++) {
                    unsigned int c = io.InputQueueCharacters[i];
                    if (c >= 0x20 && c <= 0x7E) {
                        currentLine.insert(cursorPos, 1, (char)c);
                        cursorPos++;
                        resetTab();
                    }
                }

                if (!scriptRunning && !fileUpload.HasPendingDrop() && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
                    if (!tabActive) {
                        if (!currentLine.empty() && cursorPos == currentLine.length()) {
                            std::vector<std::string> matches = GetCommandMatches(currentLine);
                            if (matches.size() == 1) {
                                currentLine = matches[0];
                                cursorPos = currentLine.length();
                            } else if (matches.size() > 1) {
                                std::string lcp = LongestCommonPrefix(matches);
                                if (lcp.length() > currentLine.length()) {
                                    currentLine = lcp;
                                    cursorPos = currentLine.length();
                                    tabBase = lcp;
                                    tabIndex = -1;
                                    tabActive = true;
                                } else {
                                    tabBase = currentLine;
                                    tabIndex = io.KeyShift ? (int)matches.size() - 1 : 0;
                                    currentLine = matches[tabIndex];
                                    cursorPos = currentLine.length();
                                    tabActive = true;
                                }
                            }
                        }
                    } else {
                        std::vector<std::string> matches = GetCommandMatches(tabBase);
                        if (!matches.empty()) {
                            if (io.KeyShift) {
                                tabIndex = (tabIndex <= 0) ? (int)matches.size() - 1 : tabIndex - 1;
                            } else {
                                tabIndex = (tabIndex < 0) ? 0 : (tabIndex + 1) % (int)matches.size();
                            }
                            currentLine = matches[tabIndex];
                            cursorPos = currentLine.length();
                        } else {
                            resetTab();
                        }
                    }
                }

                if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
                    if (cursorPos > 0)
                        cursorPos--;
                    resetTab();
                }

                if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
                    if (cursorPos < currentLine.length())
                        cursorPos++;
                    resetTab();
                }

                if (ImGui::IsKeyPressed(ImGuiKey_Home)) {
                    cursorPos = 0;
                    resetTab();
                }

                if (ImGui::IsKeyPressed(ImGuiKey_End)) {
                    cursorPos = currentLine.length();
                    resetTab();
                }

                if (!scriptRunning && ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
                    std::string recalled;
                    if (cmdHistory.Prev(currentLine, recalled)) {
                        currentLine = recalled;
                        cursorPos = currentLine.length();
                        resetTab();
                    }
                }

                if (!scriptRunning && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
                    std::string recalled;
                    if (cmdHistory.Next(currentLine, recalled)) {
                        currentLine = recalled;
                        cursorPos = currentLine.length();
                        resetTab();
                    }
                }

                if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && cursorPos > 0) {
                    currentLine.erase(cursorPos - 1, 1);
                    cursorPos--;
                    resetTab();
                }

                if (!scriptRunning && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    if (fileUpload.HasPendingDrop())
                        fileUpload.Reset();
                    cmdHistory.ResetBrowse();
                    resetTab();
                    currentLine.clear();
                    cursorPos = 0;
                }

                if (ImGui::IsKeyPressed(ImGuiKey_Enter)) {
                    cmdHistory.ResetBrowse();
                    resetTab();
                    if (scriptRunning) {
                        std::string fullLine = incomingBuffer + currentLine;
                        history.push_back(fullLine);
                        while (history.size() > MAXHISTORY)
                            history.erase(history.begin());
                        incomingBuffer.clear();
                        std::string inputToSend = currentLine + "\n";
                        DWORD bytesWritten = 0;
                        if (!WriteFile(hSerial, inputToSend.c_str(), (DWORD)inputToSend.length(), &bytesWritten, NULL)) {
                            disconnect();
                        }
                        currentLine.clear();
                        cursorPos = 0;
                    } else if (fileUpload.HasPendingDrop() && fileUpload.MatchesCommand(currentLine)) {
                        history.push_back(currentLine);
                        while (history.size() > MAXHISTORY)
                            history.erase(history.begin());
                        std::string dropCmd;
                        if (fileUpload.ConsumeDropCommand(dropCmd)) {
                            DWORD bytesWritten = 0;
                            if (!WriteFile(hSerial, dropCmd.c_str(), (DWORD)dropCmd.length(), &bytesWritten, NULL)) {
                                disconnect();
                            }
                        }
                        currentLine.clear();
                        cursorPos = 0;
                    } else {
                        if (fileUpload.HasPendingDrop())
                            fileUpload.Reset();
                        cmdHistory.Push(currentLine);
                        history.push_back(currentLine);
                        while (history.size() > MAXHISTORY)
                            history.erase(history.begin());
                        std::string commandToSend = currentLine + "\n";
                        DWORD bytesWritten = 0;
                        if (!WriteFile(hSerial, commandToSend.c_str(), (DWORD)commandToSend.length(), &bytesWritten, NULL)) {
                            disconnect();
                        }
                        currentLine.clear();
                        cursorPos = 0;
                    }
                }
            }
        }

        int renderScale = (int)(g_d3dpp.BackBufferWidth / BASE_WIDTH);
        if (renderScale < 1) renderScale = 1;
        const float scale = (float)renderScale;

        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);

        ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f * scale, 8.0f * scale));

        ImGui::Begin("Display", nullptr, flags);
        {
            const ImU32 white = IM_COL32(255, 255, 255, 255);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 o(floorf(vp->WorkPos.x + 8.0f * scale), floorf(vp->WorkPos.y + 8.0f * scale));

            if (hSerial == INVALID_HANDLE_VALUE) {
                FwStatus status = fwStatus.load();
                if (status == FwStatus::Installing) {
                    Font8x8::Draw(dl, ImVec2(o.x, o.y), "INSTALLING ", scale, white);
                    Font8x8::DrawSpinner(dl, ImVec2(o.x + 88.0f * scale, o.y), scale, white, 6.0f);
                } else if (status == FwStatus::NoFirmware) {
                    Font8x8::Draw(dl, ImVec2(o.x, o.y), "NO FW FILE ", scale, white);
                    Font8x8::DrawSpinner(dl, ImVec2(o.x + 88.0f * scale, o.y), scale, white, 6.0f);
                } else {
                    Font8x8::Draw(dl, ImVec2(o.x, o.y), "FINDING ", scale, white);
                    Font8x8::DrawSpinner(dl, ImVec2(o.x + 64.0f * scale, o.y), scale, white, 6.0f);
                }
            } else {
                std::vector<Row> rows;
                for (const auto& entry : history) {
                    if (entry.empty()) {
                        rows.push_back({ "", true, false });
                        continue;
                    }
                    for (size_t pos = 0; pos < entry.length(); pos += COLS)
                        rows.push_back({ entry.substr(pos, COLS), pos == 0, false });
                }

                size_t inputStartRow = rows.size();
                bool showCursor = false;
                size_t visualCursorPos = cursorPos;

                if (fileUpload.IsUploading()) {
                    rows.push_back({ "UPLOADING ", false, true });
                } else if (singleKeyMode) {
                    if (!incomingBuffer.empty()) {
                        for (size_t pos = 0; pos < incomingBuffer.length(); pos += COLS)
                            rows.push_back({ incomingBuffer.substr(pos, COLS), pos == 0, false });
                    }
                } else {
                    showCursor = true;
                    std::string activeLine = scriptRunning ? (incomingBuffer + currentLine) : currentLine;
                    visualCursorPos = scriptRunning ? (incomingBuffer.length() + cursorPos) : cursorPos;
                    if (activeLine.empty()) {
                        rows.push_back({ "", true, false });
                    } else {
                        for (size_t pos = 0; pos < activeLine.length(); pos += COLS)
                            rows.push_back({ activeLine.substr(pos, COLS), pos == 0, false });
                        if (activeLine.length() % COLS == 0)
                            rows.push_back({ "", false, false });
                    }
                }

                size_t histCount = inputStartRow;
                size_t activeCount = rows.size() - inputStartRow;
                size_t visibleHist = MAXROWS > activeCount ? MAXROWS - activeCount : 0;
                size_t maxScroll = histCount > visibleHist ? histCount - visibleHist : 0;
                if (scrollOffset > maxScroll)
                    scrollOffset = maxScroll;

                size_t histEnd = histCount - scrollOffset;
                size_t histBegin = histEnd > visibleHist ? histEnd - visibleHist : 0;
                size_t activeBegin = activeCount > MAXROWS ? rows.size() - MAXROWS : inputStartRow;

                std::vector<size_t> visibleRows;
                for (size_t i = histBegin; i < histEnd; i++)
                    visibleRows.push_back(i);
                for (size_t i = activeBegin; i < rows.size(); i++)
                    visibleRows.push_back(i);
                size_t cursorRowIndex = inputStartRow + (visualCursorPos / COLS);
                size_t cursorCol = visualCursorPos % COLS;

                float yOffset = 0.0f;
                for (size_t i : visibleRows) {
                    if (rows[i].uploading) {
                        Font8x8::Draw(dl, ImVec2(o.x, o.y + yOffset), "UPLOADING ", scale, white);
                        Font8x8::DrawSpinner(dl, ImVec2(o.x + 80.0f * scale, o.y + yOffset), scale, white, 6.0f);
                    } else {
                        if (rows[i].prompt)
                            Font8x8::Draw(dl, ImVec2(o.x, o.y + yOffset), ">", scale, white);
                        if (!rows[i].text.empty())
                            Font8x8::Draw(dl, ImVec2(o.x + 16.0f * scale, o.y + yOffset), rows[i].text.c_str(), scale, white);

                        if (showCursor && i == cursorRowIndex && ((int)(ImGui::GetTime() * 2.0)) % 2 == 0)
                            Font8x8::Draw(dl, ImVec2(o.x + (16.0f + (float)cursorCol * 8.0f) * scale, o.y + yOffset), "_", scale, white);
                    }

                    yOffset += 12.0f * scale;
                }
            }
        }
        ImGui::End();

        ImGui::PopStyleVar(2);

        ImGui::Render();

        g_pd3dDevice->Clear(0, NULL, D3DCLEAR_TARGET, clear_col, 1.0f, 0);
        if (g_pd3dDevice->BeginScene() >= 0) {
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            g_pd3dDevice->EndScene();
        }

        HRESULT result = g_pd3dDevice->Present(NULL, NULL, NULL, NULL);
        if (result == D3DERR_DEVICELOST)
            g_DeviceLost = true;
    }

    stopWorker.store(true);
    if (workerThread.joinable())
        workerThread.join();

    fileUpload.Stop();

    if (pendingSerial != INVALID_HANDLE_VALUE) {
        CloseHandle(pendingSerial);
    }

    ImGui_ImplDX9_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDevice();
    UnregisterClassA(wc.lpszClassName, wc.hInstance);

    if (hIconBig) DestroyIcon(hIconBig);
    if (hIconSmall) DestroyIcon(hIconSmall);

    if (hSerial != INVALID_HANDLE_VALUE) {
        CloseHandle(hSerial);
    }

    return 0;
}
