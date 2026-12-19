#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>
#include <thread>
#include <mutex>
#include <atomic>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx9.h"
#include "Font8x8.h"
#include "DisplayDX9.h"
#include "WindowWin32.h"
#include "FwInstaller.h"
#include "FileUpload.h"
#include "FileDownload.h"
#include "Protocol.h"
#include "FrameParser.h"
#include "PathQuery.h"

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    WindowWin32 window;
    if (!window.Create(hInstance, "Armax-Display"))
        return 1;

    DisplayDX9 display;
    if (!display.Create(window.Handle(), (UINT)(BASE_WIDTH * window.Scale()), (UINT)(BASE_HEIGHT * window.Scale())))
        return 1;

    UINT initW = 0, initH = 0;
    window.ConsumeResize(initW, initH);
    window.Show();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = NULL;
    ImGui::StyleColorsDark();

    ImGui_ImplWin32_Init(window.Handle());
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

        if (window.ResizeWidth() != 0 && window.ResizeHeight() != 0) {
            UINT newW = 0, newH = 0;
            window.ConsumeResize(newW, newH);
            if (!display.Reset(newW, newH)) {
                display.SetDeviceLost(true);
                continue;
            }
            parser.MarkDirty();
        }

        if (window.HasDroppedFile()) {
            std::string dropped = window.TakeDroppedFile();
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
                window.ApplyScale(1);
                io.InputQueueCharacters.resize(0);
            } else if (ImGui::IsKeyPressed(ImGuiKey_2, false) || ImGui::IsKeyPressed(ImGuiKey_Keypad2, false)) {
                window.ApplyScale(2);
                io.InputQueueCharacters.resize(0);
            } else if (ImGui::IsKeyPressed(ImGuiKey_3, false) || ImGui::IsKeyPressed(ImGuiKey_Keypad3, false)) {
                window.ApplyScale(3);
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
    window.Destroy();

    if (hSerial != INVALID_HANDLE_VALUE) {
        CloseHandle(hSerial);
    }

    return 0;
}