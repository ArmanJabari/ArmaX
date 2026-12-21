#pragma once

#include <windows.h>
#include <cstdint>
#include <string>

#include "imgui.h"
#include "Protocol.h"
#include "WindowWin32.h"

class InputHandler {
public:
    static void HandleScaleHotkeys(ImGuiIO& io, WindowWin32& window) {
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
    }

    template <typename SendBytesFn, typename SendKeyFn>
    static void HandleSerialInput(ImGuiIO& io, bool isTransferring, SendBytesFn&& sendBytes, SendKeyFn&& sendKey) {
        if (isTransferring) {
            io.InputQueueCharacters.resize(0);
            return;
        }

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
};