#include "paint.h"
#include <algorithm>
#include <cstring>
#include <d3dcompiler.h>

// White with a faint dark edge, so it shows on light and dark alike. Kept simple enough for old graphics cards.
static const char kShaders[] = R"(
cbuffer Shared : register(b0) { float2 size, drift; float scale, fog, dim, flash; float visible; float3 pad; };

float hash(float2 p) {
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}
float noise(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * f * (f * (f * 6 - 15) + 10);
    return lerp(lerp(hash(i), hash(i + float2(1, 0)), f.x), lerp(hash(i + float2(0, 1)), hash(i + float2(1, 1)), f.x), f.y);
}

struct AirOut { float4 position : SV_Position; float2 uv : TEXCOORD0; };
AirOut airVertex(float2 corner : CORNER) {
    AirOut o;
    o.position = float4(corner.x, -corner.y, 0, 1);
    o.uv = corner * 0.5 + 0.5;
    return o;
}
float4 airPixel(AirOut i) : SV_Target {
    float2 p = i.uv * size;
    float2 q = float2(p.x, p.y * 2.4) / 460;
    float n = 0.58 * noise(q + float2(drift.x, 0)) + 0.28 * noise(q * 2.1 + float2(drift.y, 7)) + 0.14 * noise(q * 4.3 + float2(drift.x * 2, 3));
    float thick = clamp(fog * (0.45 + 0.55 * smoothstep(0, 1, i.uv.y)) * (0.30 + 1.4 * n), 0, 0.30);
    float glow = flash * (1 - 0.55 * i.uv.y);
    float2 c = float2(0, dim);
    c = float2(0.80 * thick, thick) + c * (1 - thick);
    c = float2(glow, glow) + c * (1 - glow);
    c = saturate(c * visible + (hash(p * scale) - 0.5) / 255);
    return float4(min(c.x, c.y).xxx, c.y);
}

struct MarkOut { float4 position : SV_Position; float2 q : TEXCOORD0; float4 shape : TEXCOORD1; };
MarkOut markVertex(float2 corner : CORNER, float4 place : PLACE, float4 shape : SHAPE) {
    float edge = shape.y * 2.6 + 1;
    float2 q = corner * float2(shape.x * 0.5 + edge, edge);
    float2 p = place.xy + place.zw * q.x + float2(-place.w, place.z) * q.y;
    MarkOut o;
    o.position = float4(p.x / size.x * 2 - 1, 1 - p.y / size.y * 2, 0, 1);
    o.q = q;
    o.shape = shape;
    return o;
}
float4 markPixel(MarkOut i) : SV_Target {
    // A snowflake, with a soft shadow below it so it shows on white.
    float2 f = i.q / i.shape.y;
    float2 flake = float2(1 - smoothstep(0.30, 1.0, length(f)), 0.34 * (1 - smoothstep(0, 1.55, length(f - float2(0.30, 0.55)))));
    // A raindrop, brightest near its leading end.
    float s = i.q.x / max(i.shape.x, 1) + 0.5;
    float body = smoothstep(0, 0.8, s) * (1 - smoothstep(0.94, 1.03, s));
    float2 drop = body * float2(exp(-f.y * f.y * 1.5), 0.62 * exp(-(f.y - 1.5) * (f.y - 1.5) * 1.1));
    float2 c = (i.shape.w > 0.5 ? flake : drop) * i.shape.z;
    return float4(c.xxx, c.x + c.y * (1 - c.x)) * visible;
}
)";

bool GraphicsCard::open() {
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 4, D3D11_SDK_VERSION,
                                 device.out(), &level, context.out()))) return false;
    if (!buildShaders()) return false;

    const float corner[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    const uint16_t index[] = {0, 1, 2, 2, 1, 3};
    D3D11_BUFFER_DESC b{};
    D3D11_SUBRESOURCE_DATA d{};
    b.Usage = D3D11_USAGE_IMMUTABLE;
    b.ByteWidth = sizeof corner; b.BindFlags = D3D11_BIND_VERTEX_BUFFER; d.pSysMem = corner;
    if (FAILED(device->CreateBuffer(&b, &d, corners.out()))) return false;
    b.ByteWidth = sizeof index; b.BindFlags = D3D11_BIND_INDEX_BUFFER; d.pSysMem = index;
    if (FAILED(device->CreateBuffer(&b, &d, order.out()))) return false;
    b = {};
    b.ByteWidth = sizeof(Air); b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&b, nullptr, constants.out()))) return false;

    D3D11_BLEND_DESC over{};
    over.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
                            D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
    if (FAILED(device->CreateBlendState(&over, blend.out()))) return false;
    D3D11_RASTERIZER_DESC both{};
    both.FillMode = D3D11_FILL_SOLID; both.CullMode = D3D11_CULL_NONE; both.DepthClipEnable = TRUE;
    return SUCCEEDED(device->CreateRasterizerState(&both, raster.out()));
}

bool GraphicsCard::buildShaders() {
    // Part of Windows since 8.1. Only ever loaded from Windows' own folder.
    static const pD3DCompile compile = [] {
        const HMODULE m = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m ? reinterpret_cast<pD3DCompile>(reinterpret_cast<void *>(GetProcAddress(m, "D3DCompile"))) : nullptr;
    }();
    if (!compile) return false;
    const auto build = [&](const char *name, const char *target, Com<ID3DBlob> &code) {
        Com<ID3DBlob> complaints;
        const HRESULT h = compile(kShaders, sizeof kShaders - 1, nullptr, nullptr, nullptr, name, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code.out(), complaints.out());
        if (FAILED(h) && complaints) OutputDebugStringA(static_cast<const char *>(complaints->GetBufferPointer()));
        return SUCCEEDED(h);
    };
    const char *vs = "vs_4_0_level_9_3", *ps = "ps_4_0_level_9_3";
    Com<ID3DBlob> a, b, c, d;
    if (!build("airVertex", vs, a) || !build("airPixel", ps, b) || !build("markVertex", vs, c) || !build("markPixel", ps, d)) return false;
    const D3D11_INPUT_ELEMENT_DESC inputs[] = {
        {"CORNER", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"PLACE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"SHAPE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    return SUCCEEDED(device->CreateVertexShader(a->GetBufferPointer(), a->GetBufferSize(), nullptr, airVertex.out()))
        && SUCCEEDED(device->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, airPixel.out()))
        && SUCCEEDED(device->CreateVertexShader(c->GetBufferPointer(), c->GetBufferSize(), nullptr, markVertex.out()))
        && SUCCEEDED(device->CreatePixelShader(d->GetBufferPointer(), d->GetBufferSize(), nullptr, markPixel.out()))
        && SUCCEEDED(device->CreateInputLayout(inputs, 1, a->GetBufferPointer(), a->GetBufferSize(), airLayout.out()))
        && SUCCEEDED(device->CreateInputLayout(inputs, 3, c->GetBufferPointer(), c->GetBufferSize(), markLayout.out()));
}

void GraphicsCard::draw(ID3D11RenderTargetView *to, UINT width, UINT height, const std::vector<Mark> &marks, const Air &air) {
    ID3D11DeviceContext *c = context.p;
    const float nothing[4] = {};
    c->OMSetRenderTargets(1, &to, nullptr);
    c->ClearRenderTargetView(to, nothing);
    const D3D11_VIEWPORT view{0, 0, float(width), float(height), 0, 1};
    c->RSSetViewports(1, &view);
    c->RSSetState(raster.p);
    c->OMSetBlendState(blend.p, nothing, 0xFFFFFFFF);
    c->UpdateSubresource(constants.p, 0, nullptr, &air, 0, 0);
    c->VSSetConstantBuffers(0, 1, &constants.p);
    c->PSSetConstantBuffers(0, 1, &constants.p);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->IASetIndexBuffer(order.p, DXGI_FORMAT_R16_UINT, 0);
    const UINT strides[] = {8, sizeof(Mark)}, offsets[] = {0, 0};

    if (air.fog + air.dim + air.flash > 0.0005f) {
        c->IASetInputLayout(airLayout.p);
        c->IASetVertexBuffers(0, 1, &corners.p, strides, offsets);
        c->VSSetShader(airVertex.p, nullptr, 0);
        c->PSSetShader(airPixel.p, nullptr, 0);
        c->DrawIndexed(6, 0, 0);
    }
    if (marks.empty()) return;
    const UINT count = UINT(marks.size());
    if (count > room) {
        room = count + count / 2;
        D3D11_BUFFER_DESC b{};
        b.Usage = D3D11_USAGE_DYNAMIC; b.ByteWidth = room * sizeof(Mark); b.BindFlags = D3D11_BIND_VERTEX_BUFFER; b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&b, nullptr, instances.out()))) { room = 0; return; }
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(c->Map(instances.p, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    std::memcpy(m.pData, marks.data(), count * sizeof(Mark));
    c->Unmap(instances.p, 0);
    ID3D11Buffer *both[] = {corners.p, instances.p};
    c->IASetInputLayout(markLayout.p);
    c->IASetVertexBuffers(0, 2, both, strides, offsets);
    c->VSSetShader(markVertex.p, nullptr, 0);
    c->PSSetShader(markPixel.p, nullptr, 0);
    c->DrawIndexedInstanced(6, count, 0, 0, 0);
}

bool CardPainter::open(GraphicsCard &with, HWND window, UINT w, UINT h) {
    card = &with; width = w; height = h;
    Com<IDXGIDevice1> dxgi;
    Com<IDXGIAdapter> adapter;
    Com<IDXGIFactory2> factory;
    if (FAILED(card->device->QueryInterface(__uuidof(IDXGIDevice1), dxgi.any())) || FAILED(dxgi->GetAdapter(adapter.out()))
        || FAILED(adapter->GetParent(__uuidof(IDXGIFactory2), factory.any()))) return false;
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = w; d.Height = h;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    d.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    d.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    Com<IDXGISwapChain1> plain;
    if (FAILED(factory->CreateSwapChainForComposition(card->device.p, &d, nullptr, plain.out()))
        || FAILED(plain->QueryInterface(__uuidof(IDXGISwapChain2), chain.any()))) return false;
    chain->SetMaximumFrameLatency(1);
    waitable = chain->GetFrameLatencyWaitableObject();
    Com<ID3D11Texture2D> buffer;
    if (!waitable || FAILED(chain->GetBuffer(0, __uuidof(ID3D11Texture2D), buffer.any()))
        || FAILED(card->device->CreateRenderTargetView(buffer.p, nullptr, target.out()))) return false;
    return SUCCEEDED(DCompositionCreateDevice(dxgi.p, __uuidof(IDCompositionDevice), compositor.any()))
        && SUCCEEDED(compositor->CreateTargetForHwnd(window, TRUE, root.out()))
        && SUCCEEDED(compositor->CreateVisual(visual.out()))
        && SUCCEEDED(visual->SetContent(chain.p))
        && SUCCEEDED(root->SetRoot(visual.p))
        && SUCCEEDED(compositor->Commit());
}

bool CardPainter::paint(const std::vector<Mark> &marks, const Air &air) {
    card->draw(target.p, width, height, marks, air);
    return SUCCEEDED(chain->Present(1, 0));
}
