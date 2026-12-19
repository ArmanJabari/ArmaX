#pragma once

#include <windows.h>
#include <d3d9.h>
#include <cstdint>

#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "Protocol.h"

class DisplayDX9 {
public:
    DisplayDX9() = default;

    ~DisplayDX9() {
        Cleanup();
    }

    LPDIRECT3DDEVICE9 Device() const { return device; }
    LPDIRECT3DTEXTURE9 Texture() const { return displayTex; }
    UINT BackBufferWidth() const { return d3dpp.BackBufferWidth; }
    UINT BackBufferHeight() const { return d3dpp.BackBufferHeight; }
    bool IsDeviceLost() const { return deviceLost; }

    void SetDeviceLost(bool lost) { deviceLost = lost; }

    bool Create(HWND hwnd, UINT width, UINT height) {
        pD3D = Direct3DCreate9(D3D_SDK_VERSION);
        if (!pD3D)
            return false;

        ZeroMemory(&d3dpp, sizeof(d3dpp));
        d3dpp.Windowed = TRUE;
        d3dpp.SwapEffect = D3DSWAPEFFECT_DISCARD;
        d3dpp.BackBufferWidth = width;
        d3dpp.BackBufferHeight = height;
        d3dpp.BackBufferFormat = D3DFMT_UNKNOWN;
        d3dpp.EnableAutoDepthStencil = FALSE;
        d3dpp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;

        if (pD3D->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
                               D3DCREATE_HARDWARE_VERTEXPROCESSING, &d3dpp, &device) >= 0) {
            return CreateDisplayTexture();
        }
        if (pD3D->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
                               D3DCREATE_SOFTWARE_VERTEXPROCESSING, &d3dpp, &device) >= 0) {
            return CreateDisplayTexture();
        }

        pD3D->Release();
        pD3D = NULL;
        return false;
    }

    void Cleanup() {
        if (displayTex) { displayTex->Release(); displayTex = NULL; }
        if (device)     { device->Release();     device = NULL; }
        if (pD3D)       { pD3D->Release();       pD3D = NULL; }
    }

    bool Reset(UINT newWidth = 0, UINT newHeight = 0) {
        if (newWidth != 0 && newHeight != 0) {
            d3dpp.BackBufferWidth = newWidth;
            d3dpp.BackBufferHeight = newHeight;
        }
        if (displayTex) {
            displayTex->Release();
            displayTex = NULL;
        }
        ImGui_ImplDX9_InvalidateDeviceObjects();
        HRESULT hr = device->Reset(&d3dpp);
        if (FAILED(hr))
            return false;
        ImGui_ImplDX9_CreateDeviceObjects();
        return CreateDisplayTexture();
    }

    bool RecoverLostDevice() {
        HRESULT hr = device->TestCooperativeLevel();
        if (hr == D3DERR_DEVICELOST)
            return false;
        if (hr == D3DERR_DEVICENOTRESET) {
            if (!Reset())
                return false;
        }
        deviceLost = false;
        return true;
    }

    void UpdateTexture(const uint8_t* fb) {
        if (!displayTex)
            return;
        D3DLOCKED_RECT lr;
        if (FAILED(displayTex->LockRect(0, &lr, NULL, D3DLOCK_DISCARD)))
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

        displayTex->UnlockRect(0);
    }

    void RenderAndPresent(D3DCOLOR clearCol) {
        device->Clear(0, NULL, D3DCLEAR_TARGET, clearCol, 1.0f, 0);
        if (device->BeginScene() >= 0) {
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            device->EndScene();
        }
        HRESULT result = device->Present(NULL, NULL, NULL, NULL);
        if (result == D3DERR_DEVICELOST)
            deviceLost = true;
    }

    void DrawFramebuffer(ImDrawList* dl, ImVec2 p0, ImVec2 p1) {
        if (!displayTex)
            return;
        dl->AddCallback(SetPointSamplerCallback, device);
        dl->AddImage((ImTextureID)displayTex, p0, p1);
        dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
    }

private:
    LPDIRECT3D9           pD3D = NULL;
    LPDIRECT3DDEVICE9     device = NULL;
    LPDIRECT3DTEXTURE9    displayTex = NULL;
    D3DPRESENT_PARAMETERS d3dpp = {};
    bool                  deviceLost = false;

    static void SetPointSamplerCallback(const ImDrawList*, const ImDrawCmd* cmd) {
        LPDIRECT3DDEVICE9 dev = static_cast<LPDIRECT3DDEVICE9>(cmd->UserCallbackData);
        if (dev) {
            dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
            dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
            dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        }
    }

    bool CreateDisplayTexture() {
        if (displayTex) {
            displayTex->Release();
            displayTex = NULL;
        }
        if (!device)
            return false;
        HRESULT hr = device->CreateTexture(
            BASE_WIDTH, BASE_HEIGHT, 1, D3DUSAGE_DYNAMIC,
            D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &displayTex, NULL
        );
        return SUCCEEDED(hr) && displayTex != NULL;
    }
};