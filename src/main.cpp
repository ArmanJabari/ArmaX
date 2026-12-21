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
#include "Status.h"
#include "InputHandler.h"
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
    Status statusUI;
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

        InputHandler::HandleScaleHotkeys(io, window);

        if (hSerial == INVALID_HANDLE_VALUE) {
            statusUI.Update(fwCtx, isUpdating);
        } else {
            bool isTransferring = fileUpload.IsUploading() || fileDownload.IsDownloading();
            InputHandler::HandleSerialInput(io, isTransferring, sendBytes, sendKey);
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
            ImDrawList* dl = ImGui::GetWindowDrawList();

            if (hSerial == INVALID_HANDLE_VALUE) {
                statusUI.Draw(dl, vp, scale, fwCtx, isUpdating);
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