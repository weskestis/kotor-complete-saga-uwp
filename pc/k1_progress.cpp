// SPDX-License-Identifier: GPL-2.0-or-later
// First-run UI. Only the SDL CoreWindow thread calls this, before SDL creates
// its swap chain. Build as C++17 with C++/WinRT, /ZW disabled and no PCH.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1.h>
#include <dwrite.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Core.h>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowsapp.lib")

namespace {
using winrt::check_hresult;
using winrt::com_ptr;
using winrt::Windows::UI::Core::CoreWindow;
using winrt::Windows::UI::Core::CoreProcessEventsOption;
using D2D1::ColorF;
using D2D1::Point2F;
using D2D1::RectF;

constexpr UINT32 ice = 0xd4efff, gold = 0xe7c58a, warning = 0xffb39e;
constexpr float left = 160.0f, right = 1760.0f;

std::wstring statusText(const char* message, bool error) {
    // Preserve non-ASCII filenames. Replace malformed sequences instead of
    // letting a failure to convert one exception message hide the whole UI.
    if (message && *message) {
        const int size = MultiByteToWideChar(CP_UTF8, 0, message, -1, nullptr, 0);
        if (size > 1) {
            std::wstring result(static_cast<size_t>(size), L'\0');
            if (MultiByteToWideChar(CP_UTF8, 0, message, -1, result.data(), size)) {
                result.pop_back();
                return result;
            }
        }
    }
    return error ? L"The game could not start. Check the launch log." : L"Preparing to start the game.";
}

struct StartupScreen {
    com_ptr<ID3D11Device> gpu;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<IDXGISwapChain1> chain;
    com_ptr<ID2D1RenderTarget> canvas;
    com_ptr<ID2D1SolidColorBrush> ink;
    com_ptr<ID2D1RadialGradientBrush> sky, halo, planet;
    com_ptr<IDWriteFactory> fonts;
    com_ptr<IDWriteTextFormat> label, title, heading, body;
    ULONGLONG lastDraw = 0;
    int lastPercent = -4;

    ~StartupScreen() noexcept {
        // A CoreWindow can have only one flip-model chain. Clear every
        // back-buffer reference and drain D3D11's deferred destruction before
        // handing the same CoreWindow to SDL, including after partial setup.
        planet = nullptr;
        halo = nullptr;
        sky = nullptr;
        ink = nullptr;
        canvas = nullptr;
        chain = nullptr;
        if (context) {
            context->ClearState();
            context->Flush();
        }
        context = nullptr;
        gpu = nullptr;
    }

    com_ptr<IDWriteTextFormat> font(float size, DWRITE_FONT_WEIGHT weight) {
        com_ptr<IDWriteTextFormat> style;
        check_hresult(fonts->CreateTextFormat(L"Segoe UI", nullptr, weight,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"en-US", style.put()));
        return style;
    }

    template<size_t N>
    com_ptr<ID2D1RadialGradientBrush> radial(D2D1_POINT_2F center,
            D2D1_POINT_2F offset, float rx, float ry, const D2D1_GRADIENT_STOP (&stops)[N]) {
        com_ptr<ID2D1GradientStopCollection> colors;
        check_hresult(canvas->CreateGradientStopCollection(stops, static_cast<UINT32>(N), colors.put()));
        com_ptr<ID2D1RadialGradientBrush> brush;
        check_hresult(canvas->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(center, offset, rx, ry), colors.get(), brush.put()));
        return brush;
    }

    void initialize(const CoreWindow& window) {
        constexpr D3D_FEATURE_LEVEL feature = D3D_FEATURE_LEVEL_11_0;
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, &feature, 1, D3D11_SDK_VERSION,
            gpu.put(), nullptr, context.put()));
        auto dxgi = gpu.as<IDXGIDevice1>();
        check_hresult(dxgi->SetMaximumFrameLatency(1));
        com_ptr<IDXGIAdapter> adapter;
        check_hresult(dxgi->GetAdapter(adapter.put()));
        com_ptr<IDXGIFactory2> factory;
        check_hresult(adapter->GetParent(IID_PPV_ARGS(factory.put())));
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = 1920;
        desc.Height = 1080;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        check_hresult(factory->CreateSwapChainForCoreWindow(gpu.get(),
            reinterpret_cast<IUnknown*>(winrt::get_abi(window)), &desc, nullptr, chain.put()));

        com_ptr<IDXGISurface> back;
        check_hresult(chain->GetBuffer(0, IID_PPV_ARGS(back.put())));
        com_ptr<ID2D1Factory> draw;
        check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, draw.put()));
        const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(desc.Format, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
        check_hresult(draw->CreateDxgiSurfaceRenderTarget(back.get(), &props, canvas.put()));
        canvas->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        check_hresult(canvas->CreateSolidColorBrush(ColorF(ice), ink.put()));
        check_hresult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(fonts.put())));
        label = font(27, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        title = font(105, DWRITE_FONT_WEIGHT_LIGHT);
        heading = font(46, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        body = font(34, DWRITE_FONT_WEIGHT_NORMAL);

        const D2D1_GRADIENT_STOP night[] = {
            {0, ColorF(0x143956)}, {0.57f, ColorF(0x0a1c32)}, {1, ColorF(0x050c19)}};
        sky = radial(Point2F(1420, 245), Point2F(), 1500, 800, night);
        const D2D1_GRADIENT_STOP atmosphere[] = {
            {0, ColorF(0x74c9fe, 0.5f)}, {0.5f, ColorF(0x588edb, 0.16f)},
            {1, ColorF(0x498bdc, 0)}};
        halo = radial(Point2F(1435, 220), Point2F(), 435, 394, atmosphere);
        const D2D1_GRADIENT_STOP limb[] = {
            {0, ColorF(0x040c1a)}, {0.73f, ColorF(0x0b1d31)}, {0.93f, ColorF(0x17496b)},
            {0.99f, ColorF(0x64a9cd)}, {1, ColorF(0xc7efff)}};
        planet = radial(Point2F(1548, 319), Point2F(179, 114), 226, 226, limb);
    }

    void fill(D2D1_RECT_F box, UINT32 rgb, float alpha = 1.0f) {
        ink->SetColor(ColorF(rgb, alpha));
        canvas->FillRectangle(box, ink.get());
    }

    void background() {
        canvas->FillRectangle(RectF(0, 0, 1920, 1080), sky.get());
        // Repeat the same star field every frame. Keep the reading area quiet.
        std::uint32_t seed = 1983;
        auto random = [&]() {
            seed = 1664525u * seed + 1013904223u;
            return static_cast<float>(seed >> 8) / 16777216.0f;
        };
        for (int n = 0; n < 290; ++n) {
            const float x = 1920 * random(), y = 620 * random();
            const float size = 0.55f + 1.7f * random();
            fill(RectF(x, y, x + size, y + size), n % 6 ? ice : gold,
                 (x < 970 ? 0.14f : 0.72f) * random());
        }
        canvas->FillRectangle(RectF(0, 0, 1920, 630), halo.get());
        ink->SetColor(ColorF(ice, 0.18f));
        canvas->DrawEllipse(D2D1::Ellipse(Point2F(1690, 112), 604, 432), ink.get(), 1.5f);
        canvas->DrawEllipse(D2D1::Ellipse(Point2F(1690, 112), 658, 478), ink.get(), 1.0f);
        canvas->FillEllipse(D2D1::Ellipse(Point2F(1548, 319), 226, 226), planet.get());
        ink->SetColor(ColorF(gold));
        canvas->FillEllipse(D2D1::Ellipse(Point2F(1172, 334), 7, 7), ink.get());
    }

    void text(std::wstring_view s, IDWriteTextFormat* style, D2D1_RECT_F box,
              UINT32 color, bool alignRight = false) {
        com_ptr<IDWriteTextLayout> layout;
        const float height = box.bottom - box.top;
        check_hresult(fonts->CreateTextLayout(s.data(), static_cast<UINT32>(s.size()), style,
            box.right - box.left, height, layout.put()));
        if (alignRight) check_hresult(layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING));
        if (style == body.get()) {
            DWRITE_TEXT_METRICS metrics{};
            check_hresult(layout->GetMetrics(&metrics));
            if (metrics.height > height) {
                const DWRITE_TEXT_RANGE all{0, static_cast<UINT32>(s.size())};
                check_hresult(layout->SetFontSize(27, all));
                com_ptr<IDWriteInlineObject> dots;
                check_hresult(fonts->CreateEllipsisTrimmingSign(style, dots.put()));
                const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                check_hresult(layout->SetTrimming(&trim, dots.get()));
            }
        }
        ink->SetColor(ColorF(color));
        canvas->DrawTextLayout(Point2F(box.left, box.top), layout.get(), ink.get(),
                               D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    void paint(int percent, const char* message) {
        const auto now = GetTickCount64();
        // Avoid one blocking Present per file when unpacking thousands of files.
        if (lastPercent == percent && now - lastDraw < 75) return;
        const bool error = percent == -2;
        const auto detail = statusText(message, error);
        canvas->BeginDraw();
        try {
            background();
            fill(RectF(left, 163, left + 54, 166), gold);
            text(L"KOTOR I", label.get(), RectF(235, 146, 455, 198), gold);
            text(L"Knights of the", title.get(), RectF(left - 6, 247, 1080, 387), 0xf0f7ff);
            text(L"Old Republic", title.get(), RectF(left - 6, 360, 1080, 512), 0xf0f7ff);
            const auto state = error ? L"Launch stopped" : percent < 0 ? L"Checking game files" :
                               percent == 100 ? L"Setup complete" : L"Preparing game files";
            text(state, heading.get(), RectF(left, 603, 1410, 680), error ? warning : ice);
            if (error) {
                fill(RectF(left, 694, right, 696), warning, 0.52f);
                text(L"LocalState / K1-boot.log", label.get(), RectF(left, 914, right, 968), gold);
            } else if (percent < 0) {
                fill(RectF(left, 694, right, 696), ice, 0.32f);
            } else {
                text(std::to_wstring(percent) + L"%", heading.get(), RectF(1420, 603, right, 680),
                    gold, true);
                fill(RectF(left, 690, right, 700), 0x223e54);
                const float edge = left + (right - left) * percent / 100.0f;
                if (percent > 0) {
                    fill(RectF(left, 690, edge, 700), gold);
                    fill(RectF(edge - 3, 690, edge, 700), 0xfff7dc);
                }
            }
            text(detail, body.get(), RectF(left, 732, right, error ? 905.0f : 960.0f), 0xc4dae9);
        } catch (...) {
            (void)canvas->EndDraw();
            throw;
        }
        check_hresult(canvas->EndDraw());
        check_hresult(chain->Present(1, 0));
        lastDraw = now;
        lastPercent = percent;
    }
};
} // namespace

extern "C" __declspec(dllexport) void k1Progress(int pct, const char* message) noexcept {
    static std::unique_ptr<StartupScreen> screen;
    static ULONGLONG retryAfter = 0;
    if (pct == -1) {
        screen.reset();
        retryAfter = 0;
        return;
    }
    try {
        const auto window = CoreWindow::GetForCurrentThread();
        if (!window) return;
        window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);
        if (!screen) {
            // A lost device can also prevent the error screen from drawing.
            // Keep pumping events, but rate-limit failed device creation.
            if (GetTickCount64() < retryAfter) return;
            screen = std::make_unique<StartupScreen>();
            screen->initialize(window);
        }
        screen->paint(pct > 100 ? 100 : pct, message);
    } catch (...) {
        // A failed progress display must never prevent the game from booting.
        // A later callback can recover from a lost device, including on resume.
        screen.reset();
        retryAfter = GetTickCount64() + 1000;
        OutputDebugStringW(L"KOTOR I startup display unavailable.\n");
    }
}
