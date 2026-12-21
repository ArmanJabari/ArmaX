#pragma once

#include <cmath>

#include "imgui.h"
#include "Font8x8.h"
#include "FwInstaller.h"
#include "Protocol.h"

#ifdef DrawStatusText
#undef DrawStatusText
#endif

class Status {
public:
    void Update(FwInstallContext& fwCtx, bool& isUpdating) {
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
    }

    void Draw(ImDrawList* dl, const ImGuiViewport* vp, float scale, FwInstallContext& fwCtx, bool isUpdating) const {
        const ImU32 white = IM_COL32(255, 255, 255, 255);
        const ImU32 black = IM_COL32(15, 15, 15, 255);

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
    }

private:
    int menuBoardCursor = 0;
    int menuVersionCursor = 0;
    int menuEnterSkipFrames = 0;
    FwStatus prevFwStatus = FwStatus::Finding;
};
