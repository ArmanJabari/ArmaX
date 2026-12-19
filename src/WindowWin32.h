#pragma once

#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <cstring>
#include <string>

#include "imgui_impl_win32.h"
#include "Protocol.h"

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

class WindowWin32 {
public:
    WindowWin32() = default;

    ~WindowWin32() {
        Destroy();
    }

    HWND Handle() const { return hwnd; }
    int Scale() const { return currentScale; }
    UINT ResizeWidth() const { return resizeWidth; }
    UINT ResizeHeight() const { return resizeHeight; }

    void ConsumeResize(UINT& w, UINT& h) {
        w = resizeWidth;
        h = resizeHeight;
        resizeWidth = 0;
        resizeHeight = 0;
    }

    bool HasDroppedFile() const {
        return !droppedFilePath.empty();
    }

    std::string TakeDroppedFile() {
        std::string out = droppedFilePath;
        droppedFilePath.clear();
        return out;
    }

    bool Create(HINSTANCE hInstance, const char* title) {
        ImGui_ImplWin32_EnableDpiAwareness();

        char iconPath[MAX_PATH];
        GetModuleFileNameA(NULL, iconPath, MAX_PATH);
        char* slash = strrchr(iconPath, '\\');
        if (slash) {
            *(slash + 1) = '\0';
            strncat(iconPath, "assets\\icon.ico", sizeof(iconPath) - strlen(iconPath) - 1);
        }

        hIconBig = (HICON)LoadImageA(NULL, iconPath, IMAGE_ICON,
                                     GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE);
        hIconSmall = (HICON)LoadImageA(NULL, iconPath, IMAGE_ICON,
                                       GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE);

        wc = { sizeof(WNDCLASSEXA), CS_CLASSDC, WndProc, 0L, 0L, hInstance, hIconBig, NULL, NULL, NULL, title, hIconSmall };
        RegisterClassExA(&wc);

        currentScale = GetInitialScale();
        style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        RECT wr = { 0, 0, BASE_WIDTH * currentScale, BASE_HEIGHT * currentScale };
        AdjustWindowRect(&wr, style, FALSE);

        hwnd = CreateWindowA(wc.lpszClassName, title, style, 100, 100,
                             wr.right - wr.left, wr.bottom - wr.top, NULL, NULL, wc.hInstance, this);
        if (!hwnd) {
            UnregisterClassA(wc.lpszClassName, wc.hInstance);
            wc.lpszClassName = nullptr;
            return false;
        }

        ResizeClientArea(BASE_WIDTH * currentScale, BASE_HEIGHT * currentScale, false);
        DragAcceptFiles(hwnd, TRUE);

        BOOL darkMode = TRUE;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));

        SendMessageA(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIconBig);
        SendMessageA(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIconSmall);
        return true;
    }

    void Show() {
        if (hwnd) {
            ShowWindow(hwnd, SW_SHOWDEFAULT);
            UpdateWindow(hwnd);
        }
    }

    void ApplyScale(int newScale) {
        if (newScale < 1) newScale = 1;
        if (newScale > 3) newScale = 3;
        if (newScale == currentScale)
            return;

        currentScale = newScale;
        ResizeClientArea(BASE_WIDTH * currentScale, BASE_HEIGHT * currentScale, true);
    }

    void Destroy() {
        if (hwnd) {
            DestroyWindow(hwnd);
            hwnd = NULL;
        }
        if (wc.lpszClassName) {
            UnregisterClassA(wc.lpszClassName, wc.hInstance);
            wc.lpszClassName = nullptr;
        }
        if (hIconBig) {
            DestroyIcon(hIconBig);
            hIconBig = NULL;
        }
        if (hIconSmall) {
            DestroyIcon(hIconSmall);
            hIconSmall = NULL;
        }
    }

private:
    HWND hwnd = NULL;
    WNDCLASSEXA wc = {};
    DWORD style = 0;
    HICON hIconBig = NULL;
    HICON hIconSmall = NULL;
    int currentScale = 1;
    UINT resizeWidth = 0;
    UINT resizeHeight = 0;
    std::string droppedFilePath;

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

    void ResizeClientArea(int clientW, int clientH, bool preservePos) {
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

    static LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_NCCREATE) {
            CREATESTRUCTA* cs = reinterpret_cast<CREATESTRUCTA*>(lParam);
            SetWindowLongPtrA(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }

        WindowWin32* self = reinterpret_cast<WindowWin32*>(GetWindowLongPtrA(hWnd, GWLP_USERDATA));

        if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
            return true;

        switch (msg) {
            case WM_DROPFILES: {
                HDROP hDrop = (HDROP)wParam;
                char filePath[MAX_PATH] = { 0 };
                if (self && DragQueryFileA(hDrop, 0, filePath, MAX_PATH) > 0) {
                    self->droppedFilePath = filePath;
                }
                DragFinish(hDrop);
                return 0;
            }
            case WM_SIZE:
                if (self && wParam != SIZE_MINIMIZED) {
                    self->resizeWidth = LOWORD(lParam);
                    self->resizeHeight = HIWORD(lParam);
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
};