#include <windows.h>
#include <shellapi.h>
#include <d3d9.h>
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
#include "FwInstaller.h"
#include "FileUpload.h"
#include "FileDownload.h"

static const int             BASE_WIDTH = 320;
static const int             BASE_HEIGHT = 240;
static const int             FB_ROW_BYTES = 40;
static const int             FB_SIZE = 9600;

static const uint8_t         PKT_OUT_PREFIX = 0xF1;
static const uint8_t         PKT_OUT_CHAR = 0x11;
static const uint8_t         PKT_OUT_KEY = 0x12;
static const uint8_t         PKT_OUT_DROP = 0x13;
static const uint8_t         PKT_OUT_SYNC = 0x14;

static const uint8_t         KEY_ENTER = 0x21;
static const uint8_t         KEY_BACKSPACE = 0x22;
static const uint8_t         KEY_TAB = 0x23;
static const uint8_t         KEY_SHIFT_TAB = 0x24;
static const uint8_t         KEY_LEFT = 0x25;
static const uint8_t         KEY_RIGHT = 0x26;
static const uint8_t         KEY_UP = 0x27;
static const uint8_t         KEY_DOWN = 0x28;
static const uint8_t         KEY_HOME = 0x29;
static const uint8_t         KEY_END = 0x2A;
static const uint8_t         KEY_ESC = 0x2B;
static const uint8_t         KEY_PGUP = 0x2C;
static const uint8_t         KEY_PGDN = 0x2D;
static const uint8_t         KEY_DELETE = 0x2E;
static const uint8_t         KEY_WHEEL_UP = 0x2F;
static const uint8_t         KEY_WHEEL_DOWN = 0x30;

static LPDIRECT3D9           g_pD3D = NULL;
static LPDIRECT3DDEVICE9     g_pd3dDevice = NULL;
static LPDIRECT3DTEXTURE9    g_DisplayTex = NULL;
static D3DPRESENT_PARAMETERS g_d3dpp = {};
static bool                  g_DeviceLost = false;
static UINT                  g_ResizeWidth = 0, g_ResizeHeight = 0;
static std::string           g_DroppedFilePath;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

static const unsigned char SPINNER_FRAMES[4][8] = {
    { 0xCF, 0xC7, 0xC0, 0x80, 0x01, 0x03, 0xE3, 0xF3 },
    { 0x3C, 0x18, 0xC3, 0xE7, 0xE7, 0xC3, 0x18, 0x3C },
    { 0xF3, 0xE3, 0x03, 0x01, 0x80, 0xC0, 0xC7, 0xCF },
    { 0xE7, 0xC3, 0x81, 0x00, 0x00, 0x81, 0xC3, 0xE7 }
};

static const unsigned char STATUS_GLYPHS[64][8] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
    { 0x18, 0x3C, 0x3C, 0x18, 0x18, 0x00, 0x18, 0x00 },
    { 0x6C, 0x6C, 0x48, 0x00, 0x00, 0x00, 0x00, 0x00 },
    { 0x6C, 0x6C, 0xFE, 0x6C, 0xFE, 0x6C, 0x6C, 0x00 },
    { 0x18, 0x7E, 0xC0, 0x7C, 0x06, 0xFC, 0x18, 0x00 },
    { 0x00, 0xC6, 0xCC, 0x18, 0x30, 0x66, 0xC6, 0x00 },
    { 0x38, 0x6C, 0x38, 0x76, 0xDC, 0xCC, 0x76, 0x00 },
    { 0x30, 0x30, 0x60, 0x00, 0x00, 0x00, 0x00, 0x00 },
    { 0x0C, 0x18, 0x30, 0x30, 0x30, 0x18, 0x0C, 0x00 },
    { 0x30, 0x18, 0x0C, 0x0C, 0x0C, 0x18, 0x30, 0x00 },
    { 0x00, 0x66, 0x3C, 0xFF, 0x3C, 0x66, 0x00, 0x00 },
    { 0x00, 0x18, 0x18, 0x7E, 0x18, 0x18, 0x00, 0x00 },
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x30 },
    { 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00 },
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00 },
    { 0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0, 0x80, 0x00 },
    { 0x7C, 0xC6, 0xCE, 0xDE, 0xF6, 0xE6, 0x7C, 0x00 },
    { 0x18, 0x38, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00 },
    { 0x7C, 0xC6, 0x06, 0x1C, 0x30, 0x66, 0xFE, 0x00 },
    { 0x7C, 0xC6, 0x06, 0x3C, 0x06, 0xC6, 0x7C, 0x00 },
    { 0x1C, 0x3C, 0x6C, 0xCC, 0xFE, 0x0C, 0x1E, 0x00 },
    { 0xFE, 0xC0, 0xFC, 0x06, 0x06, 0xC6, 0x7C, 0x00 },
    { 0x38, 0x60, 0xC0, 0xFC, 0xC6, 0xC6, 0x7C, 0x00 },
    { 0xFE, 0xC6, 0x0C, 0x18, 0x30, 0x30, 0x30, 0x00 },
    { 0x7C, 0xC6, 0xC6, 0x7C, 0xC6, 0xC6, 0x7C, 0x00 },
    { 0x7C, 0xC6, 0xC6, 0x7E, 0x06, 0x0C, 0x78, 0x00 },
    { 0x00, 0x18, 0x18, 0x00, 0x00, 0x18, 0x18, 0x00 },
    { 0x00, 0x18, 0x18, 0x00, 0x00, 0x18, 0x18, 0x30 },
    { 0x0C, 0x18, 0x30, 0x60, 0x30, 0x18, 0x0C, 0x00 },
    { 0x00, 0x00, 0x7E, 0x00, 0x7E, 0x00, 0x00, 0x00 },
    { 0x60, 0x30, 0x18, 0x0C, 0x18, 0x30, 0x60, 0x00 },
    { 0x7C, 0xC6, 0x0C, 0x18, 0x18, 0x00, 0x18, 0x00 },
    { 0x7C, 0xC6, 0xDE, 0xDE, 0xDE, 0xC0, 0x78, 0x00 },
    { 0x38, 0x6C, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0x00 },
    { 0xFC, 0x66, 0x66, 0x7C, 0x66, 0x66, 0xFC, 0x00 },
    { 0x3C, 0x66, 0xC0, 0xC0, 0xC0, 0x66, 0x3C, 0x00 },
    { 0xF8, 0x6C, 0x66, 0x66, 0x66, 0x6C, 0xF8, 0x00 },
    { 0xFE, 0x62, 0x68, 0x78, 0x68, 0x62, 0xFE, 0x00 },
    { 0xFE, 0x62, 0x68, 0x78, 0x68, 0x60, 0xF0, 0x00 },
    { 0x3C, 0x66, 0xC0, 0xC0, 0xCE, 0x66, 0x3E, 0x00 },
    { 0xC6, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0xC6, 0x00 },
    { 0x3C, 0x18, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00 },
    { 0x1E, 0x0C, 0x0C, 0x0C, 0xCC, 0xCC, 0x78, 0x00 },
    { 0xE6, 0x66, 0x6C, 0x78, 0x6C, 0x66, 0xE6, 0x00 },
    { 0xF0, 0x60, 0x60, 0x60, 0x62, 0x66, 0xFE, 0x00 },
    { 0xC6, 0xEE, 0xFE, 0xFE, 0xD6, 0xC6, 0xC6, 0x00 },
    { 0xC6, 0xE6, 0xF6, 0xDE, 0xCE, 0xC6, 0xC6, 0x00 },
    { 0x38, 0x6C, 0xC6, 0xC6, 0xC6, 0x6C, 0x38, 0x00 },
    { 0xFC, 0x66, 0x66, 0x7C, 0x60, 0x60, 0xF0, 0x00 },
    { 0x38, 0x6C, 0xC6, 0xC6, 0xD6, 0x7C, 0x0E, 0x00 },
    { 0xFC, 0x66, 0x66, 0x7C, 0x6C, 0x66, 0xE6, 0x00 },
    { 0x7C, 0xC6, 0xE0, 0x7C, 0x0E, 0xC6, 0x7C, 0x00 },
    { 0x7E, 0x5A, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00 },
    { 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00 },
    { 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x6C, 0x38, 0x00 },
    { 0xC6, 0xC6, 0xC6, 0xD6, 0xFE, 0xEE, 0xC6, 0x00 },
    { 0xC6, 0xC6, 0x6C, 0x38, 0x6C, 0xC6, 0xC6, 0x00 },
    { 0x66, 0x66, 0x66, 0x3C, 0x18, 0x18, 0x3C, 0x00 },
    { 0xFE, 0xC6, 0x8C, 0x18, 0x32, 0x66, 0xFE, 0x00 },
    { 0x3C, 0x30, 0x30, 0x30, 0x30, 0x30, 0x3C, 0x00 },
    { 0xC0, 0x60, 0x30, 0x18, 0x0C, 0x06, 0x02, 0x00 },
    { 0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3C, 0x00 },
    { 0x10, 0x38, 0x6C, 0xC6, 0x00, 0x00, 0x00, 0x00 },
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF }
};

static const unsigned char* StatusGlyph(char c) {
    unsigned char uc = (unsigned char)c;
    if (uc >= 0x20 && uc <= 0x5F)
        return STATUS_GLYPHS[uc - 0x20];
    return STATUS_GLYPHS[0];
}

static void DrawGlyph8x8(ImDrawList* dl, ImVec2 pos, const unsigned char* g, float scale, ImU32 col) {
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            if (g[y] & (0x80 >> x)) {
                ImVec2 p0(floorf(pos.x + x * scale), floorf(pos.y + y * scale));
                ImVec2 p1(floorf(pos.x + (x + 1) * scale), floorf(pos.y + (y + 1) * scale));
                dl->AddRectFilled(p0, p1, col);
            }
        }
    }
}

static void DrawStatusText(ImDrawList* dl, ImVec2 pos, const char* text, float scale, ImU32 col) {
    for (int i = 0; text[i]; i++) {
        DrawGlyph8x8(dl, ImVec2(pos.x + i * 8.0f * scale, pos.y), StatusGlyph(text[i]), scale, col);
    }
}

static void DrawSpinner(ImDrawList* dl, ImVec2 pos, float scale, ImU32 col, float speed = 6.0f) {
    int frameIndex = (int)(ImGui::GetTime() * speed) % 4;
    DrawGlyph8x8(dl, pos, SPINNER_FRAMES[frameIndex], scale, col);
}

static void SetPointSamplerCallback(const ImDrawList*, const ImDrawCmd*) {
    if (g_pd3dDevice) {
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    }
}

static bool CreateDisplayTexture() {
    if (g_DisplayTex) {
        g_DisplayTex->Release();
        g_DisplayTex = NULL;
    }
    if (!g_pd3dDevice)
        return false;
    HRESULT hr = g_pd3dDevice->CreateTexture(
        BASE_WIDTH, BASE_HEIGHT, 1, D3DUSAGE_DYNAMIC,
        D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g_DisplayTex, NULL
    );
    return SUCCEEDED(hr) && g_DisplayTex != NULL;
}

static void UpdateDisplayTexture(const uint8_t* fb) {
    if (!g_DisplayTex)
        return;
    D3DLOCKED_RECT lr;
    if (FAILED(g_DisplayTex->LockRect(0, &lr, NULL, D3DLOCK_DISCARD)))
        return;

    const uint32_t colOff = D3DCOLOR_ARGB(255, 15, 15, 15);
    const uint32_t colOn  = D3DCOLOR_ARGB(255, 255, 255, 255);

    uint8_t* dstBase = reinterpret_cast<uint8_t*>(lr.pBits);
    for (int y = 0; y < BASE_HEIGHT; y++) {
        uint32_t* dstRow = reinterpret_cast<uint32_t*>(dstBase + y * lr.Pitch);
        const uint8_t* srcRow = fb + y * FB_ROW_BYTES;
        for (int b = 0; b < FB_ROW_BYTES; b++) {
            uint8_t byteVal = srcRow[b];
            int xBase = b << 3;
            dstRow[xBase + 0] = (byteVal & 0x80) ? colOn : colOff;
            dstRow[xBase + 1] = (byteVal & 0x40) ? colOn : colOff;
            dstRow[xBase + 2] = (byteVal & 0x20) ? colOn : colOff;
            dstRow[xBase + 3] = (byteVal & 0x10) ? colOn : colOff;
            dstRow[xBase + 4] = (byteVal & 0x08) ? colOn : colOff;
            dstRow[xBase + 5] = (byteVal & 0x04) ? colOn : colOff;
            dstRow[xBase + 6] = (byteVal & 0x02) ? colOn : colOff;
            dstRow[xBase + 7] = (byteVal & 0x01) ? colOn : colOff;
        }
    }

    g_DisplayTex->UnlockRect(0);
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
                             D3DCREATE_HARDWARE_VERTEXPROCESSING, &g_d3dpp, &g_pd3dDevice) >= 0) {
        return CreateDisplayTexture();
    }
    if (g_pD3D->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
                             D3DCREATE_SOFTWARE_VERTEXPROCESSING, &g_d3dpp, &g_pd3dDevice) >= 0) {
        return CreateDisplayTexture();
    }

    g_pD3D->Release();
    g_pD3D = NULL;
    return false;
}

static void CleanupDevice() {
    if (g_DisplayTex) { g_DisplayTex->Release(); g_DisplayTex = NULL; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = NULL; }
    if (g_pD3D)       { g_pD3D->Release();       g_pD3D = NULL; }
}

static bool ResetDevice() {
    if (g_DisplayTex) {
        g_DisplayTex->Release();
        g_DisplayTex = NULL;
    }
    ImGui_ImplDX9_InvalidateDeviceObjects();
    HRESULT hr = g_pd3dDevice->Reset(&g_d3dpp);
    if (FAILED(hr))
        return false;
    ImGui_ImplDX9_CreateDeviceObjects();
    return CreateDisplayTexture();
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

enum class RxState {
    WaitMagic1,
    WaitMagic2,
    WaitCmd,
    DirtyCount,
    DirtyRowIndex,
    DirtyRowData,
    FullFrameData,
    UploadPos,
    DownloadInfo
};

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

    uint8_t framebuffer[FB_SIZE];
    memset(framebuffer, 0, sizeof(framebuffer));
    bool fbDirty = true;

    RxState rxState = RxState::WaitMagic1;
    int rxDirtyLeft = 0;
    int rxRowIndex = 0;
    int rxBytePos = 0;
    uint8_t rxUploadBuf[3] = { 0, 0, 0 };
    std::string rxDownloadLine;
    int uploadSpinnerX = 88;
    int uploadSpinnerY = 8;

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

    int menuBoardCursor = 0;
    int menuVersionCursor = 0;
    int menuEnterSkipFrames = 0;
    FwStatus prevFwStatus = FwStatus::Finding;

    auto resetRx = [&]() {
        rxState = RxState::WaitMagic1;
        rxDirtyLeft = 0;
        rxRowIndex = 0;
        rxBytePos = 0;
        rxDownloadLine.clear();
    };

    auto disconnect = [&]() {
        fileUpload.Reset();
        fileDownload.Reset();
        resetRx();
        memset(framebuffer, 0, sizeof(framebuffer));
        fbDirty = true;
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
                fbDirty = true;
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
            fbDirty = true;
        }

        if (!g_DroppedFilePath.empty()) {
            std::string dropped = g_DroppedFilePath;
            g_DroppedFilePath.clear();
            if (hSerial != INVALID_HANDLE_VALUE && !fileUpload.IsUploading() && !fileDownload.IsDownloading()) {
                uint64_t fSize = 0;
                std::string fName;
                if (fileUpload.StageFile(dropped.c_str(), fSize, fName)) {
                    std::string pkt;
                    pkt.push_back((char)PKT_OUT_PREFIX);
                    pkt.push_back((char)PKT_OUT_DROP);
                    pkt += std::to_string(fSize);
                    pkt.push_back(' ');
                    pkt += fName;
                    pkt.push_back('\n');
                    sendBytes(pkt.data(), (DWORD)pkt.size());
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
                fileDownload.Reset();
                resetRx();
                memset(framebuffer, 0, sizeof(framebuffer));
                fbDirty = true;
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
                            switch (rxState) {
                                case RxState::WaitMagic1:
                                    if (b == 0xAA)
                                        rxState = RxState::WaitMagic2;
                                    break;
                                case RxState::WaitMagic2:
                                    if (b == 0x55)
                                        rxState = RxState::WaitCmd;
                                    else if (b != 0xAA)
                                        rxState = RxState::WaitMagic1;
                                    break;
                                case RxState::WaitCmd:
                                    if (b == 0x01) {
                                        rxState = RxState::DirtyCount;
                                    } else if (b == 0x02) {
                                        rxBytePos = 0;
                                        rxState = RxState::FullFrameData;
                                    } else if (b == 0x03) {
                                        rxBytePos = 0;
                                        rxState = RxState::UploadPos;
                                    } else if (b == 0x04) {
                                        rxBytePos = 0;
                                        rxDownloadLine.clear();
                                        rxState = RxState::DownloadInfo;
                                    } else {
                                        rxState = (b == 0xAA) ? RxState::WaitMagic2 : RxState::WaitMagic1;
                                    }
                                    break;
                                case RxState::DirtyCount:
                                    if (b == 0 || b > BASE_HEIGHT) {
                                        rxState = RxState::WaitMagic1;
                                    } else {
                                        rxDirtyLeft = b;
                                        rxState = RxState::DirtyRowIndex;
                                    }
                                    break;
                                case RxState::DirtyRowIndex:
                                    rxRowIndex = b;
                                    rxBytePos = 0;
                                    rxState = RxState::DirtyRowData;
                                    break;
                                case RxState::DirtyRowData:
                                    if (rxRowIndex < BASE_HEIGHT)
                                        framebuffer[rxRowIndex * FB_ROW_BYTES + rxBytePos] = b;
                                    rxBytePos++;
                                    if (rxBytePos >= FB_ROW_BYTES) {
                                        fbDirty = true;
                                        rxDirtyLeft--;
                                        rxState = (rxDirtyLeft > 0) ? RxState::DirtyRowIndex : RxState::WaitMagic1;
                                    }
                                    break;
                                case RxState::FullFrameData:
                                    framebuffer[rxBytePos++] = b;
                                    if (rxBytePos >= FB_SIZE) {
                                        fbDirty = true;
                                        rxState = RxState::WaitMagic1;
                                    }
                                    break;
                                case RxState::UploadPos:
                                    rxUploadBuf[rxBytePos++] = b;
                                    if (rxBytePos >= 3) {
                                        uploadSpinnerX = (int)rxUploadBuf[0] | ((int)rxUploadBuf[1] << 8);
                                        uploadSpinnerY = (int)rxUploadBuf[2];
                                        rxState = RxState::WaitMagic1;
                                        if (fileUpload.StartUpload(hSerial)) {
                                            transferStarted = true;
                                        } else {
                                            const char* abortCmd = "PUT_ABORT\n";
                                            sendBytes(abortCmd, (DWORD)strlen(abortCmd));
                                        }
                                    }
                                    break;
                                case RxState::DownloadInfo:
                                    if (rxBytePos < 3) {
                                        rxUploadBuf[rxBytePos++] = b;
                                    } else if (b == '\n') {
                                        uploadSpinnerX = (int)rxUploadBuf[0] | ((int)rxUploadBuf[1] << 8);
                                        uploadSpinnerY = (int)rxUploadBuf[2];
                                        rxState = RxState::WaitMagic1;

                                        size_t sp = rxDownloadLine.find(' ');
                                        bool valid = false;
                                        uint64_t dlSize = 0;
                                        std::string dlName;
                                        if (sp != std::string::npos) {
                                            std::string szStr = rxDownloadLine.substr(0, sp);
                                            dlName = rxDownloadLine.substr(sp + 1);
                                            if (!szStr.empty() && !dlName.empty()) {
                                                char* endPtr = nullptr;
                                                dlSize = strtoull(szStr.c_str(), &endPtr, 10);
                                                if (endPtr == szStr.c_str() + szStr.size())
                                                    valid = true;
                                            }
                                        }
                                        rxDownloadLine.clear();

                                        if (valid && fileDownload.StartDownload(hSerial, dlName, dlSize)) {
                                            transferStarted = true;
                                        } else {
                                            const char* abortCmd = "GET_ABORT\n";
                                            sendBytes(abortCmd, (DWORD)strlen(abortCmd));
                                        }
                                    } else if (b != '\r') {
                                        if (rxDownloadLine.size() < 260) {
                                            rxDownloadLine.push_back((char)b);
                                        } else {
                                            rxDownloadLine.clear();
                                            rxState = RxState::WaitMagic1;
                                            const char* abortCmd = "GET_ABORT\n";
                                            sendBytes(abortCmd, (DWORD)strlen(abortCmd));
                                        }
                                    }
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
                    menuBoardCursor = 0;
                    menuEnterSkipFrames = 2;
                } else if (status == FwStatus::SelectVersion) {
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

        if (hSerial != INVALID_HANDLE_VALUE && fbDirty) {
            UpdateDisplayTexture(framebuffer);
            fbDirty = false;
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
                            DrawStatusText(dl, ioPos, "INSTALLING ", scale, white);
                            DrawSpinner(dl, ImVec2(ioPos.x + 88.0f * scale, ioPos.y), scale, white, 6.0f);
                        }
                    }
                } else if (status == FwStatus::Installing) {
                    DrawStatusText(dl, o, "INSTALLING ", scale, white);
                    DrawSpinner(dl, ImVec2(o.x + 88.0f * scale, o.y), scale, white, 6.0f);
                } else if (status == FwStatus::NoFirmware) {
                    DrawStatusText(dl, o, "NO FW FILE ", scale, white);
                    DrawSpinner(dl, ImVec2(o.x + 88.0f * scale, o.y), scale, white, 6.0f);
                } else {
                    DrawStatusText(dl, o, "FINDING ", scale, white);
                    DrawSpinner(dl, ImVec2(o.x + 64.0f * scale, o.y), scale, white, 6.0f);
                }
            } else if (g_DisplayTex) {
                ImVec2 p0 = vp->WorkPos;
                ImVec2 p1(vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y);
                dl->AddCallback(SetPointSamplerCallback, nullptr);
                dl->AddImage((ImTextureID)g_DisplayTex, p0, p1);
                dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);

                if (fileUpload.IsUploading() || fileDownload.IsDownloading()) {
                    ImVec2 sp(floorf(p0.x + uploadSpinnerX * scale), floorf(p0.y + uploadSpinnerY * scale));
                    DrawSpinner(dl, sp, scale, white, 6.0f);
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
    fileDownload.Stop();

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