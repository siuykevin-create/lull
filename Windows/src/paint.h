// Two ways of drawing the same weather: with the graphics card, and without.
#pragma once
#include "lull.h"
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_3.h>

class Painter {
public:
    virtual ~Painter() = default;
    virtual bool paint(const std::vector<Mark> &marks, const Air &air) = 0;      // false if it can't go on
    virtual HANDLE pacer() { return nullptr; }                                   // signalled once the screen is ready for another picture
};

class GraphicsCard {
public:
    bool open();
    bool isLost() const { return device.p && device->GetDeviceRemovedReason() != S_OK; }
    void draw(ID3D11RenderTargetView *to, UINT width, UINT height, const std::vector<Mark> &marks, const Air &air);
    Com<ID3D11Device> device;
    Com<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level{};
private:
    bool buildShaders();
    Com<ID3D11VertexShader> airVertex, markVertex;
    Com<ID3D11PixelShader> airPixel, markPixel;
    Com<ID3D11InputLayout> airLayout, markLayout;
    Com<ID3D11Buffer> corners, order, constants, instances;
    Com<ID3D11BlendState> blend;
    Com<ID3D11RasterizerState> raster;
    UINT room = 0;
};

// Straight to the Windows compositor, at the full rate of the screen.
class CardPainter final : public Painter {
public:
    ~CardPainter() override { if (waitable) CloseHandle(waitable); }
    bool open(GraphicsCard &card, HWND window, UINT width, UINT height);
    bool paint(const std::vector<Mark> &marks, const Air &air) override;
    HANDLE pacer() override { return waitable; }
private:
    GraphicsCard *card = nullptr;
    UINT width = 0, height = 0;
    HANDLE waitable = nullptr;
    Com<IDXGISwapChain2> chain;
    Com<ID3D11RenderTargetView> target;
    Com<IDCompositionDevice> compositor;
    Com<IDCompositionTarget> root;
    Com<IDCompositionVisual> visual;
};

// Plain memory, handed to Windows as a see-through picture.
class SimplePainter final : public Painter {
public:
    ~SimplePainter() override;
    bool open(HWND window, int width, int height);         // no window: only draws, for checking
    bool paint(const std::vector<Mark> &marks, const Air &air) override;
    uint32_t *pixels = nullptr;
private:
    void layAir(const Air &air);
    void lay(const Mark &mark, float scale);
    HWND window = nullptr;
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old = nullptr;
    int width = 0, height = 0;
    std::vector<uint32_t> base;                            // everything but the rain and snow
    std::vector<RECT> touched;                             // where those were last drawn
    float lastFog = -1, lastDim = -1, lastFlash = -1;
    double laid = -1;
};
