#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <cstdint>
#include <cstring>
#include <cmath>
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
#include "Font8x8.h"
#include "DisplayDX9.h"
#include "FwInstaller.h"
#include "FileUpload.h"
#include "FileDownload.h"
#include "Protocol.h"
#include "FrameParser.h"
#include "PathQuery.h"

static UINT        g_ResizeWidth = 0, g_ResizeHeight = 0;
static std::string g_DroppedFilePath;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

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

    DisplayDX9 display;
    if (!display.Create(hwnd, (UINT)(BASE_WIDTH * currentScale), (UINT)(BASE_HEIGHT * currentScale))) {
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
    ImGui_ImplDX9_Init(display.Device());

    const D3DCOLOR clear_col = D3DCOLOR_RGBA(15, 15, 15, 255);

    FrameParser parser;
    std::string lastDroppedPath;

    std::string connectedPort = "";
    HANDLE hSerial = INVALID_HANDLE_VALUE;
    FileUpload fileUpload;
    FileDownload fileDownload;

    std::atomic<bool> stopWorker(false);
    std::atomic<bool> scanRequested(true);
    FwInstallContext fwCtx;
    std::mutex serialMutex;
    HANDLE pendingSerial = INVALID_HANDLE_VALUE;
    std::string pendingPort = "";
    bool isUpdating = false;

    int menuBoardCursor = 0;
    int menuVersionCursor = 0;
    int menuEnterSkipFrames = 0;
    FwStatus prevFwStatus = FwStatus::Finding;

    auto disconnect = [&]() {
        fileUpload.Reset();
        fileDownload.Reset();
        parser.Reset();
        parser.ClearFramebuffer();
        if (hSerial != INVALID_HANDLE_VALUE) {
            CloseHandle(hSerial);
            hSerial = INVALID_HANDLE_VALUE;
        }
        fwCtx.selectedBoard.store(-1);
        fwCtx.selectedVersion.store(-1);
        fwCtx.status.store(FwStatus::Finding);
        scanRequested.store(true);
    };

    auto sendBytes = [&](const void* data, DWORD len) -> bool {
        if (hSerial == INVALID_HANDLE_VALUE)
            return false;
        DWORD written = 0;
        if (!WriteFile(hSerial, data, len, &written, NULL)) {
            disconnect();
            return false;
        }
        return true;
    };

    auto sendKey = [&](uint8_t code) {
        uint8_t pkt[3] = { PKT_OUT_PREFIX, PKT_OUT_KEY, code };
        sendBytes(pkt, 3);
    };

    std::thread workerThread([&]() {
        while (!stopWorker.load()) {
            if (scanRequested.load()) {
                std::string foundPort;
                HANDLE h = FwInstaller::ScanOrInstall(foundPort, fwCtx, stopWorker);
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

        if (display.IsDeviceLost()) {
            if (!display.RecoverLostDevice()) {
                Sleep(10);
                continue;
            }
            parser.MarkDirty();
        }

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            UINT newW = g_ResizeWidth;
            UINT newH = g_ResizeHeight;
            g_ResizeWidth = g_ResizeHeight = 0;
            if (!display.Reset(newW, newH)) {
                display.SetDeviceLost(true);
                continue;
            }
            parser.MarkDirty();
        }

        if (!g_DroppedFilePath.empty()) {
            std::string dropped = g_DroppedFilePath;
            g_DroppedFilePath.clear();
            if (hSerial != INVALID_HANDLE_VALUE && !fileUpload.IsUploading() && !fileDownload.IsDownloading()) {
                lastDroppedPath = dropped;
                std::string pkt = PathQuery::BuildDropPath(dropped);
                sendBytes(pkt.data(), (DWORD)pkt.size());
            }
        }

        if (hSerial == INVALID_HANDLE_VALUE) {
            std::lock_guard<std::mutex> lock(serialMutex);
            if (pendingSerial != INVALID_HANDLE_VALUE) {
                hSerial = pendingSerial;
                connectedPort = pendingPort;
                pendingSerial = INVALID_HANDLE_VALUE;
                pendingPort.clear();
                isUpdating = false;
                fileUpload.Reset();
                fileDownload.Reset();
                parser.Reset();
                parser.ClearFramebuffer();
                uint8_t syncPkt[2] = { PKT_OUT_PREFIX, PKT_OUT_SYNC };
                sendBytes(syncPkt, 2);
            }
        } else {
            FileUpload::Event upEvent = fileUpload.PollEvent();
            if (upEvent == FileUpload::Event::Disconnected) {
                disconnect();
            }

            FileDownload::Event downEvent = fileDownload.PollEvent();
            if (downEvent == FileDownload::Event::Disconnected) {
                disconnect();
            }

            if (hSerial != INVALID_HANDLE_VALUE && !fileUpload.IsUploading() && !fileDownload.IsDownloading()) {
                DWORD commErrors = 0;
                COMSTAT commStat;
                if (!ClearCommError(hSerial, &commErrors, &commStat)) {
                    disconnect();
                } else {
                    uint8_t chunk[1024];
                    bool transferStarted = false;
                    for (int iter = 0; iter < 16 && !transferStarted; iter++) {
                        DWORD bytesRead = 0;
                        BOOL ok = ReadFile(hSerial, chunk, sizeof(chunk), &bytesRead, NULL);
                        if (!ok) {
                            disconnect();
                            break;
                        }
                        if (bytesRead == 0)
                            break;

                        for (DWORD i = 0; i < bytesRead; i++) {
                            uint8_t b = chunk[i];
                            switch (parser.Feed(b)) {
                                case FrameParser::Event::UploadRequested:
                                    if (fileUpload.StartUpload(hSerial)) {
                                        transferStarted = true;
                                    } else {
                                        const char* abortCmd = "PUT_ABORT\n";
                                        sendBytes(abortCmd, (DWORD)strlen(abortCmd));
                                    }
                                    break;
                                case FrameParser::Event::DownloadRequested:
                                    if (fileDownload.StartDownload(hSerial, parser.DownloadName(), parser.DownloadSize())) {
                                        transferStarted = true;
                                    } else {
                                        const char* abortCmd = "GET_ABORT\n";
                                        sendBytes(abortCmd, (DWORD)strlen(abortCmd));
                                    }
                                    break;
                                case FrameParser::Event::DownloadInvalid: {
                                    const char* abortCmd = "GET_ABORT\n";
                                    sendBytes(abortCmd, (DWORD)strlen(abortCmd));
                                    break;
                                }
                                case FrameParser::Event::PathRequested: {
                                    std::string fullPath = PathQuery::Resolve(parser.PathText(), lastDroppedPath);
                                    uint64_t fSize = 0;
                                    std::string fName;
                                    FileUpload::StageResult sr = fullPath.empty()
                                        ? FileUpload::StageResult::NotFound
                                        : fileUpload.StageFile(fullPath.c_str(), fSize, fName);
                                    std::string reply;
                                    if (sr == FileUpload::StageResult::Ok) {
                                        if (PathQuery::IsPlainAscii(fName))
                                            reply = PathQuery::BuildFileInfo(fSize, fName);
                                        else
                                            reply = PathQuery::BuildPathErr(PathQuery::ErrBadName);
                                    } else if (sr == FileUpload::StageResult::NotFound) {
                                        reply = PathQuery::BuildPathErr(PathQuery::ErrNotFound);
                                    } else if (sr == FileUpload::StageResult::IsDirectory) {
                                        reply = PathQuery::BuildPathErr(PathQuery::ErrIsDirectory);
                                    } else {
                                        reply = PathQuery::BuildPathErr(PathQuery::ErrFailed);
                                    }
                                    sendBytes(reply.data(), (DWORD)reply.size());
                                    break;
                                }
                                case FrameParser::Event::PathInvalid: {
                                    std::string reply = PathQuery::BuildPathErr(PathQuery::ErrNotFound);
                                    sendBytes(reply.data(), (DWORD)reply.size());
                                    break;
                                }
                                case FrameParser::Event::UpdateRequested:
                                    isUpdating = true;
                                    break;
                                case FrameParser::Event::None:
                                    break;
                            }
                            if (transferStarted)
                                break;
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

        if (hSerial == INVALID_HANDLE_VALUE) {
            FwStatus status = fwCtx.status.load();
            if (status != prevFwStatus) {
                if (status == FwStatus::SelectBoard) {
                    isUpdating = false;
                    menuBoardCursor = 0;
                    menuEnterSkipFrames = 2;
                } else if (status == FwStatus::SelectVersion) {
                    isUpdating = false;
                    menuVersionCursor = 0;
                    menuEnterSkipFrames = 2;
                }
                prevFwStatus = status;
            }

            if (menuEnterSkipFrames > 0)
                menuEnterSkipFrames--;

            bool enterPressed = (menuEnterSkipFrames == 0) &&
                (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));

            if (status == FwStatus::SelectBoard) {
                if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, false) || ImGui::IsKeyPressed(ImGuiKey_DownArrow, false))
                    menuBoardCursor = (menuBoardCursor + 1) % 2;
                if (enterPressed) {
                    fwCtx.selectedBoard.store(menuBoardCursor);
                    menuVersionCursor = 0;
                    menuEnterSkipFrames = 2;
                    fwCtx.status.store(FwStatus::SelectVersion);
                    prevFwStatus = FwStatus::SelectVersion;
                }
            } else if (status == FwStatus::SelectVersion) {
                if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, false))
                    menuVersionCursor = (menuVersionCursor + FwInstaller::FW_VERSION_COUNT - 1) % FwInstaller::FW_VERSION_COUNT;
                if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, false))
                    menuVersionCursor = (menuVersionCursor + 1) % FwInstaller::FW_VERSION_COUNT;
                if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                    fwCtx.selectedBoard.store(-1);
                    menuEnterSkipFrames = 2;
                    fwCtx.status.store(FwStatus::SelectBoard);
                    prevFwStatus = FwStatus::SelectBoard;
                }
                if (enterPressed) {
                    fwCtx.selectedVersion.store(menuVersionCursor);
                    fwCtx.status.store(FwStatus::Installing);
                    prevFwStatus = FwStatus::Installing;
                }
            }
        } else {
            if (fileUpload.IsUploading() || fileDownload.IsDownloading()) {
                io.InputQueueCharacters.resize(0);
            } else {
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C)) {
                    const uint8_t ctrlC = 0x03;
                    sendBytes(&ctrlC, 1);
                }

                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V)) {
                    const char* clipText = ImGui::GetClipboardText();
                    if (clipText != nullptr) {
                        std::string batch;
                        while (*clipText) {
                            unsigned char c = (unsigned char)*clipText++;
                            if (c == '\r' || c == '\n')
                                break;
                            if (c >= 0x20 && c <= 0x7E) {
                                batch.push_back((char)PKT_OUT_PREFIX);
                                batch.push_back((char)PKT_OUT_CHAR);
                                batch.push_back((char)c);
                            }
                        }
                        if (!batch.empty())
                            sendBytes(batch.data(), (DWORD)batch.size());
                    }
                }

                if (io.InputQueueCharacters.Size > 0) {
                    std::string batch;
                    for (int i = 0; i < io.InputQueueCharacters.Size; i++) {
                        unsigned int c = io.InputQueueCharacters[i];
                        if (c >= 0x20 && c <= 0x7E) {
                            batch.push_back((char)PKT_OUT_PREFIX);
                            batch.push_back((char)PKT_OUT_CHAR);
                            batch.push_back((char)c);
                        }
                    }
                    if (!batch.empty())
                        sendBytes(batch.data(), (DWORD)batch.size());
                }

                if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))
                    sendKey(KEY_ENTER);
                if (ImGui::IsKeyPressed(ImGuiKey_Backspace))
                    sendKey(KEY_BACKSPACE);
                if (ImGui::IsKeyPressed(ImGuiKey_Delete))
                    sendKey(KEY_DELETE);
                if (ImGui::IsKeyPressed(ImGuiKey_Tab, false))
                    sendKey(io.KeyShift ? KEY_SHIFT_TAB : KEY_TAB);
                if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
                    sendKey(KEY_LEFT);
                if (ImGui::IsKeyPressed(ImGuiKey_RightArrow))
                    sendKey(KEY_RIGHT);
                if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
                    sendKey(KEY_UP);
                if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
                    sendKey(KEY_DOWN);
                if (ImGui::IsKeyPressed(ImGuiKey_Home))
                    sendKey(KEY_HOME);
                if (ImGui::IsKeyPressed(ImGuiKey_End))
                    sendKey(KEY_END);
                if (ImGui::IsKeyPressed(ImGuiKey_Escape))
                    sendKey(KEY_ESC);
                if (ImGui::IsKeyPressed(ImGuiKey_PageUp))
                    sendKey(KEY_PGUP);
                if (ImGui::IsKeyPressed(ImGuiKey_PageDown))
                    sendKey(KEY_PGDN);

                if (io.MouseWheel != 0.0f) {
                    int steps = (int)(io.MouseWheel * 3.0f);
                    if (steps > 0) {
                        for (int s = 0; s < steps; s++)
                            sendKey(KEY_WHEEL_UP);
                    } else if (steps < 0) {
                        for (int s = 0; s < -steps; s++)
                            sendKey(KEY_WHEEL_DOWN);
                    }
                }
            }
        }

        if (hSerial != INVALID_HANDLE_VALUE && parser.IsDirty()) {
            display.UpdateTexture(parser.Framebuffer());
            parser.ClearDirty();
        }

        int renderScale = (int)(display.BackBufferWidth() / BASE_WIDTH);
        if (renderScale < 1) renderScale = 1;
        const float scale = (float)renderScale;

        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);

        ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));

        ImGui::Begin("Display", nullptr, flags);
        {
            const ImU32 white = IM_COL32(255, 255, 255, 255);
            const ImU32 black = IM_COL32(15, 15, 15, 255);
            ImDrawList* dl = ImGui::GetWindowDrawList();

            if (hSerial == INVALID_HANDLE_VALUE) {
                ImVec2 o(floorf(vp->WorkPos.x + 8.0f * scale), floorf(vp->WorkPos.y + 8.0f * scale));
                FwStatus status = fwCtx.status.load();
                int selBoard = fwCtx.selectedBoard.load();
                int selVer = fwCtx.selectedVersion.load();
                bool showMenu = (status == FwStatus::SelectBoard) ||
                                (status == FwStatus::SelectVersion) ||
                                (status == FwStatus::Installing && selBoard >= 0 && selVer >= 0);

                if (showMenu) {
                    int activeBoard = (status == FwStatus::SelectBoard) ? menuBoardCursor : selBoard;
                    if (activeBoard < 0) activeBoard = menuBoardCursor;

                    DrawStatusText(dl, o, "SELECT BOARD:", scale, white);
                    bool pico2 = fwCtx.isPico2.load();
                    const char* boards[2] = {
                        pico2 ? "RASPBERRY PI PICO 2" : "RASPBERRY PI PICO",
                        pico2 ? "RASPBERRY PI PICO 2 W" : "RASPBERRY PI PICO W"
                    };
                    for (int i = 0; i < 2; i++) {
                        float itemY = o.y + (16.0f + i * 14.0f) * scale;
                        if (i == activeBoard) {
                            ImVec2 r0(floorf(o.x), floorf(itemY - 2.0f * scale));
                            ImVec2 r1(floorf(vp->WorkPos.x + (BASE_WIDTH - 8.0f) * scale), floorf(itemY + 10.0f * scale));
                            dl->AddRectFilled(r0, r1, white);
                            DrawStatusText(dl, ImVec2(floorf(o.x + 4.0f * scale), floorf(itemY)), boards[i], scale, black);
                        } else {
                            DrawStatusText(dl, ImVec2(floorf(o.x + 4.0f * scale), floorf(itemY)), boards[i], scale, white);
                        }
                    }

                    if (status == FwStatus::SelectVersion || (status == FwStatus::Installing && selVer >= 0)) {
                        int activeVer = (status == FwStatus::SelectVersion) ? menuVersionCursor : selVer;
                        ImVec2 vo(o.x, floorf(o.y + 56.0f * scale));
                        DrawStatusText(dl, vo, "SELECT VERSION:", scale, white);
                        for (int i = 0; i < FwInstaller::FW_VERSION_COUNT; i++) {
                            float itemY = vo.y + (16.0f + i * 14.0f) * scale;
                            if (i == activeVer) {
                                ImVec2 r0(floorf(vo.x), floorf(itemY - 2.0f * scale));
                                ImVec2 r1(floorf(vp->WorkPos.x + (BASE_WIDTH - 8.0f) * scale), floorf(itemY + 10.0f * scale));
                                dl->AddRectFilled(r0, r1, white);
                                DrawStatusText(dl, ImVec2(floorf(vo.x + 4.0f * scale), floorf(itemY)), FwInstaller::FW_VERSIONS[i].label, scale, black);
                            } else {
                                DrawStatusText(dl, ImVec2(floorf(vo.x + 4.0f * scale), floorf(itemY)), FwInstaller::FW_VERSIONS[i].label, scale, white);
                            }
                        }

                        if (status == FwStatus::Installing) {
                            ImVec2 ioPos(o.x, floorf(vo.y + 98.0f * scale));
                            DrawSpinner(dl, ioPos, scale, white, 6.0f);
                            DrawStatusText(dl, ImVec2(ioPos.x + 16.0f * scale, ioPos.y), "INSTALLING", scale, white);
                        }
                    }
                } else if (status == FwStatus::NoFirmware) {
                    DrawStatusText(dl, o, "! NO FW FILE", scale, white);
                } else if (isUpdating) {
                    DrawSpinner(dl, o, scale, white, 6.0f);
                    DrawStatusText(dl, ImVec2(o.x + 16.0f * scale, o.y), "UPDATING", scale, white);
                } else if (status == FwStatus::Installing) {
                    DrawSpinner(dl, o, scale, white, 6.0f);
                    DrawStatusText(dl, ImVec2(o.x + 16.0f * scale, o.y), "INSTALLING", scale, white);
                } else {
                    DrawSpinner(dl, o, scale, white, 6.0f);
                    DrawStatusText(dl, ImVec2(o.x + 16.0f * scale, o.y), "FINDING", scale, white);
                }
            } else if (display.Texture()) {
                ImVec2 p0 = vp->WorkPos;
                ImVec2 p1(vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y);
                display.DrawFramebuffer(dl, p0, p1);

                if (fileUpload.IsUploading() || fileDownload.IsDownloading()) {
                    ImVec2 sp(floorf(p0.x + parser.SpinnerX() * scale), floorf(p0.y + parser.SpinnerY() * scale));
                    DrawSpinner(dl, sp, scale, white, 6.0f);
                }
            }
        }
        ImGui::End();

        ImGui::PopStyleVar(2);

        ImGui::Render();

        display.RenderAndPresent(clear_col);
    }

    stopWorker.store(true);
    if (workerThread.joinable())
        workerThread.join();

    fileUpload.Stop();
    fileDownload.Stop();

    if (pendingSerial != INVALID_HANDLE_VALUE) {
        CloseHandle(pendingSerial);
    }

    ImGui_ImplDX9_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    display.Cleanup();
    UnregisterClassA(wc.lpszClassName, wc.hInstance);

    if (hIconBig) DestroyIcon(hIconBig);
    if (hIconSmall) DestroyIcon(hIconSmall);

    if (hSerial != INVALID_HANDLE_VALUE) {
        CloseHandle(hSerial);
    }

    return 0;
}