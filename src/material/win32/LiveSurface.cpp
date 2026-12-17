#include "LiveSurface.h"
#include "DesktopBackdrop.h"
#include "SceneEvent.h"
#include "SurfaceVisibility.h"
#include "diag/Log.h"
#include "material/Appearance.h"
#include "material/d3d11/GlassRenderer.h"
#include "material/d3d11/SwapChain.h"
#include "utils/Handle.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <d3d11_4.h>
#include <mutex>
#include <roapi.h>
#include <thread>

namespace glass::material::win32 {
using namespace d3d11;
namespace {
thread_local HANDLE sceneChanged = nullptr;
thread_local HANDLE trackedWake = nullptr;
thread_local HWND trackedWindow = nullptr;

std::uint64_t Micros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void DispatchMessages() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

bool ValidPlacement(const SurfacePlacement& placement) {
    if (placement.samplingArea) {
        const auto& area = *placement.samplingArea;
        if (!std::isfinite(area.x) || !std::isfinite(area.y) || std::abs(area.x) > 1000000 ||
            std::abs(area.y) > 1000000 || !std::isfinite(area.width) || area.width <= 0 ||
            area.width > 16384 || !std::isfinite(area.height) || area.height <= 0 || area.height > 16384)
            return false;
    }
    return IsWindow(placement.window) && placement.blurRegion.IsValid() && std::isfinite(placement.x) &&
           std::isfinite(placement.y) && std::abs(placement.x) <= 1000000 &&
           std::abs(placement.y) <= 1000000 && std::isfinite(placement.width) && placement.width > 0 &&
           placement.width <= 16384 && std::isfinite(placement.height) && placement.height > 0 &&
           placement.height <= 16384 && std::isfinite(placement.radius) && placement.radius >= 0 &&
           placement.radius <= 8192 && std::isfinite(placement.edgeInset) && placement.edgeInset >= 0 &&
           placement.edgeInset <= 4 && std::isfinite(placement.edgeSoftness) && placement.edgeSoftness >= 1 &&
           placement.edgeSoftness <= 4;
}

GlassSurface SurfaceFor(const SurfacePlacement& placement, POINT origin, UINT dpi) {
    double scale = dpi / 96.0;
    GlassSurface surface{static_cast<float>(origin.x + placement.x * scale),
                         static_cast<float>(origin.y + placement.y * scale),
                         static_cast<float>(placement.width * scale),
                         static_cast<float>(placement.height * scale),
                         {}};
    surface.radii.fill(static_cast<float>(placement.radius * scale));
    surface.edgeInset = placement.edgeInset;
    surface.edgeSoftness = placement.edgeSoftness;
    surface.opaque = placement.opaque;
    surface.blurRegion = placement.blurRegion;
    surface.blurRegion.x *= scale;
    surface.blurRegion.y *= scale;
    surface.blurRegion.width *= scale;
    surface.blurRegion.height *= scale;
    surface.blurRegion.feather *= scale;
    return surface;
}

RECT SamplingBounds(const GlassSurface& surface, const GlassStyle& style) {
    int margin = static_cast<int>(std::ceil(std::max(style.blurRadius, style.regionBlurRadius) * 3 +
                                            std::abs(style.refractionAmount) * (1 + style.dispersion) + 4));
    return {static_cast<LONG>(std::floor(surface.x)) - margin,
            static_cast<LONG>(std::floor(surface.y)) - margin,
            static_cast<LONG>(std::ceil(surface.x + surface.width)) + margin,
            static_cast<LONG>(std::ceil(surface.y + surface.height)) + margin};
}

void CALLBACK WindowChanged(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD,
                            DWORD) noexcept {
    if (trackedWake && window && window == trackedWindow && object == OBJID_WINDOW && child == CHILDID_SELF &&
        (event == EVENT_OBJECT_LOCATIONCHANGE || event == EVENT_OBJECT_SHOW || event == EVENT_OBJECT_HIDE)) {
        SetEvent(trackedWake);
    }
    if (sceneChanged && ChangesScene(event, window, object, child)) {
        SetEvent(sceneChanged);
    }
}

} // namespace

struct LiveSurface::State {
    struct Request {
        SurfacePlacement placement;
        GlassStyle style;
        POINT origin{};
        RECT bounds{};
        UINT dpi = 0;
    };
    Handle stop{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle wake{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Handle scene{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    d3d11::SwapChain swap;
    std::shared_ptr<Output> output;
    Texture outputTexture;
    std::mutex mutex;
    SurfacePlacement placement;
    GlassStyle style;
    POINT notifiedOrigin{};
    RECT notifiedBounds{};
    UINT notifiedDpi = 0;
    bool notifiedVisible = false;
    std::uint64_t started = Micros();
    std::function<void(HRESULT)> changed;
    std::atomic<std::uint64_t> frames{0}, updates{0};
    std::atomic<std::uint64_t> firstFrameMicros{0}, submitMicros{0}, presentMicros{0}, geometryUpdates{0};
    std::atomic<std::uint64_t> bufferResizes{0}, backdropResizes{0};
    std::atomic<std::uint64_t> pendingUpdates{0};
    std::atomic<unsigned> captures{0};
    std::atomic<DWORD> threadId{0};
    std::atomic<HRESULT> status{S_FALSE};
    std::thread worker;
    SurfaceVisibility visibility;
    bool observesScene = false;
    ULONGLONG lastDiagnostic = 0;
    diag::Context diagnosticContext = diag::Current();

    bool Covered(const Request& request, bool sceneDirty) {
        if (!observesScene)
            return false;
        auto surface = SurfaceFor(request.placement, request.origin, request.dpi);
        RECT bounds{static_cast<LONG>(std::floor(surface.x)), static_cast<LONG>(std::floor(surface.y)),
                    static_cast<LONG>(std::ceil(surface.x + surface.width)),
                    static_cast<LONG>(std::ceil(surface.y + surface.height))};
        return visibility.Covered(request.placement.window, bounds, sceneDirty);
    }

    bool Read(Request& request) {
        {
            std::lock_guard lock(mutex);
            request = {placement, style, notifiedOrigin, notifiedBounds, notifiedDpi};
        }
        HWND window = request.placement.window;
        RECT actual{};
        if (!request.dpi || !IsWindowVisible(window) || IsIconic(window) || !GetWindowRect(window, &actual))
            return false;
        if (actual.right - actual.left <= 8 || actual.bottom - actual.top <= 8)
            return false;
        MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
        RECT visibleArea{};
        if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) &&
            !IntersectRect(&visibleArea, &actual, &monitor.rcMonitor))
            return false;
        // Follow live window origin even when height changes (such as taskbar auto-hide collapse/expand).
        if (GetDpiForWindow(window) == request.dpi) {
            if (actual.right - actual.left == request.bounds.right - request.bounds.left &&
                actual.bottom - actual.top == request.bounds.bottom - request.bounds.top) {
                request.origin.x += actual.left - request.bounds.left;
                request.origin.y += actual.top - request.bounds.top;
            } else {
                POINT liveOrigin{};
                if (ClientToScreen(window, &liveOrigin))
                    request.origin = liveOrigin;
            }
        }
        return true;
    }

    bool WaitForFrame() {
        HANDLE events[]{stop.Get(), swap.ReadyEvent()};
        for (;;) {
            DWORD wait = MsgWaitForMultipleObjectsEx(2, events, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_FAILED)
                return false;
            DispatchMessages();
            Request request;
            if (wait == WAIT_OBJECT_0 + 1 || !Read(request) || Covered(request, true))
                return true;
        }
    }

    void Publish(HRESULT value) noexcept {
        if (status.exchange(value) != value && changed) {
            try {
                changed(value);
            } catch (...) {
            }
        }
    }

    void Run() noexcept {
        diag::Activity activity(diagnosticContext);
        threadId = GetCurrentThreadId();
        HRESULT initialized = RoInitialize(RO_INIT_MULTITHREADED);
        if (FAILED(initialized)) {
            Publish(initialized);
            return;
        }
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        try {
            RunFrames();
        } catch (...) {
            Publish(E_FAIL);
        }
        RoUninitialize();
    }

    void RunFrames() {
        GlassRenderer renderer;
        DesktopBackdrop backdrop;
        HRESULT hr = renderer.Initialize(device.Get());
        if (SUCCEEDED(hr)) {
            hr = backdrop.Initialize(device.Get(), stop.Get());
        }
        if (SUCCEEDED(hr) && !backdrop.IsRemote())
            hr = RequestBorderlessCapture(stop.Get());
        if (FAILED(hr)) {
            Publish(hr);
            return;
        }
        sceneChanged = scene.Get();
        trackedWake = wake.Get();
        trackedWindow = nullptr;
        observesScene = !backdrop.IsRemote();
        HWINEVENTHOOK objects = backdrop.IsRemote()
                                    ? nullptr
                                    : SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_UNCLOAKED, nullptr,
                                                      WindowChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        HWINEVENTHOOK foreground = backdrop.IsRemote()
                                       ? nullptr
                                       : SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                                         nullptr, WindowChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        struct Hooks {
            HWINEVENTHOOK objects, foreground;
            ~Hooks() {
                if (objects)
                    UnhookWinEvent(objects);
                if (foreground)
                    UnhookWinEvent(foreground);
                sceneChanged = nullptr;
                trackedWake = nullptr;
                trackedWindow = nullptr;
            }
        } hooks{objects, foreground};
        if (!backdrop.IsRemote() && (!objects || !foreground)) {
            Publish(E_FAIL);
            return;
        }
        SurfacePlacement previous;
        GlassStyle previousStyle;
        POINT previousOrigin{};
        UINT previousDpi = 0;
        bool presented = false;
        bool queued = false;
        bool suspended = false;
        HANDLE events[]{stop.Get(), wake.Get(), scene.Get()};
        bool sceneDirty = true;
        while (WaitForSingleObject(stop.Get(), 0) != WAIT_OBJECT_0) {
            if (queued && !WaitForFrame())
                break;
            queued = false;
            sceneDirty |= WaitForSingleObject(scene.Get(), 0) == WAIT_OBJECT_0;
            ++updates;
            Request request;
            bool visible = Read(request);
            trackedWindow = request.placement.window;
            if (visible)
                visible = !Covered(request, sceneDirty);
            auto& current = request.placement;
            auto& currentStyle = request.style;
            auto& origin = request.origin;
            auto& dpi = request.dpi;
            if (!visible) {
                if (!suspended) {
                    backdrop.Suspend();
                    renderer.DiscardCache();
                    context->Flush();
                    suspended = true;
                }
                presented = false;
                hr = S_FALSE;
                Publish(S_FALSE);
            } else {
                suspended = false;
                double scale = dpi / 96.0;
                GlassSurface surface = SurfaceFor(current, origin, dpi);
                GlassStyle optical = currentStyle;
                optical.blurRadius = std::min(128.f, optical.blurRadius * static_cast<float>(scale));
                optical.regionBlurRadius =
                    std::min(128.f, optical.regionBlurRadius * static_cast<float>(scale));
                optical.refractionHeight *= static_cast<float>(scale);
                optical.refractionAmount *= static_cast<float>(scale);
                bool moved = current != previous || currentStyle != previousStyle || dpi != previousDpi ||
                             origin.x != previousOrigin.x || origin.y != previousOrigin.y;
                RECT region = SamplingBounds(surface, optical);
                if (current.samplingArea) {
                    const auto& area = *current.samplingArea;
                    auto target = current;
                    target.x = area.x;
                    target.y = area.y;
                    target.width = area.width;
                    target.height = area.height;
                    RECT ahead = SamplingBounds(SurfaceFor(target, origin, dpi), optical);
                    UnionRect(&region, &region, &ahead);
                }
                // Keep the blur grid and texture extents stable across small geometry changes.
                region.left = static_cast<LONG>(std::floor(region.left / 128.0)) * 128;
                region.top = static_cast<LONG>(std::floor(region.top / 128.0)) * 128;
                region.right = static_cast<LONG>(std::ceil(region.right / 128.0)) * 128;
                region.bottom = static_cast<LONG>(std::ceil(region.bottom / 128.0)) * 128;
                MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
                bool fresh = false;
                if (!GetMonitorInfoW(MonitorFromWindow(current.window, MONITOR_DEFAULTTONEAREST), &monitor)) {
                    hr = HRESULT_FROM_WIN32(GetLastError());
                } else {
                    if (current.samplingArea && monitor.rcMonitor.right - region.right <= 128)
                        region.right = monitor.rcMonitor.right;
                    if (!IntersectRect(&region, &region, &monitor.rcMonitor)) {
                        hr = S_FALSE;
                    } else {
                        hr = backdrop.Update(current.window, region, wake.Get(), fresh, sceneDirty,
                                             current.matchDisplayRate);
                        backdropResizes = backdrop.Allocations();
                    }
                }
                if (hr == S_OK) {
                    Request latest;
                    bool compatible = Read(latest) && latest.placement.window == current.window &&
                                      latest.dpi == dpi && latest.style == currentStyle &&
                                      latest.placement.matchDisplayRate == current.matchDisplayRate;
                    auto next = SurfaceFor(latest.placement, latest.origin, latest.dpi);
                    RECT needed = SamplingBounds(next, optical);
                    compatible = compatible && IntersectRect(&needed, &needed, &monitor.rcMonitor) &&
                                 needed.left >= region.left && needed.top >= region.top &&
                                 needed.right <= region.right && needed.bottom <= region.bottom;
                    if (compatible) {
                        // Reuse captured pixels at the latest position instead of dropping moving frames.
                        moved |= latest.placement != current || latest.origin.x != origin.x ||
                                 latest.origin.y != origin.y;
                        request = latest;
                        surface = next;
                    } else if (presented) {
                        hr = S_FALSE;
                        SetEvent(wake.Get());
                    } else {
                        SetEvent(wake.Get());
                    }
                }
                if (hr == S_OK && (fresh || moved || !presented)) {
                    UINT nextWidth = static_cast<UINT>(std::ceil(surface.width));
                    UINT nextHeight = static_cast<UINT>(std::ceil(surface.height));
                    if (output) {
                        auto previousTexture = outputTexture.Resource();
                        hr = outputTexture.Reserve(device.Get(), nextWidth, nextHeight);
                        if (previousTexture != outputTexture.Resource())
                            ++bufferResizes;
                    } else {
                        hr = swap.Resize(nextWidth, nextHeight);
                        bufferResizes = swap.Allocations();
                    }
                    if (SUCCEEDED(hr)) {
                        auto begin = Micros();
                        hr = renderer.Render(backdrop.Frame(), surface, optical,
                                             output ? outputTexture.Target() : swap.Target(), nextWidth,
                                             nextHeight);
                        submitMicros += Micros() - begin;
                    }
                    if (SUCCEEDED(hr)) {
                        auto begin = Micros();
                        float x = current.canvasOrigin ? surface.x - current.canvasOrigin->x : 0;
                        float y = current.canvasOrigin ? surface.y - current.canvasOrigin->y : 0;
                        hr = output ? output->Submit(outputTexture.Resource(), nextWidth, nextHeight)
                                    : swap.Present(x, y);
                        presentMicros += Micros() - begin;
                        if (hr == S_OK) {
                            presented = true;
                            ++frames;
                            queued = !output;
                            if (!firstFrameMicros.load())
                                firstFrameMicros = Micros() - started;
                        }
                    }
                }
                if (hr == S_FALSE)
                    ++pendingUpdates;
                HRESULT removed = device->GetDeviceRemovedReason();
                if (FAILED(removed))
                    hr = removed;
                if (FAILED(hr))
                    presented = false;
                // Pending capture does not invalidate the frame already owned by the compositor.
                Publish(hr == S_FALSE && presented ? S_OK : hr);
                if (FAILED(removed)) {
                    break;
                }
                if (hr == S_OK) {
                    previous = current;
                    previousStyle = currentStyle;
                    previousOrigin = origin;
                    previousDpi = dpi;
                }
            }
            captures = backdrop.CaptureCount();
            if (diag::Enabled(diag::Level::Trace) && GetTickCount64() - lastDiagnostic >= 1000) {
                wchar_t detail[512]{};
                std::swprintf(detail, std::size(detail),
                              L"surface=%p rect=%ld,%ld,%.1f,%.1f dpi=%u frames=%llu updates=%llu "
                              L"pending=%llu captures=%u submit_us=%llu present_us=%llu resizes=%llu",
                              static_cast<void*>(current.window), origin.x, origin.y, current.width,
                              current.height, dpi, frames.load(), updates.load(), pendingUpdates.load(),
                              captures.load(), submitMicros.load(), presentMicros.load(),
                              bufferResizes.load());
                diag::Write(diag::Level::Trace, "render", "surface.stats", diag::Code::HResult(hr), detail);
                lastDiagnostic = GetTickCount64();
            }
            DWORD timeout = FAILED(hr) ? 1000 : (visible && hr == S_FALSE ? 16 : INFINITE);
            DWORD wait = MsgWaitForMultipleObjectsEx(3, events, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            sceneDirty = wait == WAIT_OBJECT_0 + 2;
            if (wait == WAIT_OBJECT_0) {
                break;
            }
            DispatchMessages();
        }
    }
};

LiveSurface::LiveSurface() = default;
LiveSurface::~LiveSurface() {
    Stop();
}

HRESULT LiveSurface::Start(const SurfacePlacement& placement, const GlassStyle& style,
                           std::function<void(HRESULT)> changed, std::shared_ptr<Output> output) {
    Stop();
    if (!ValidPlacement(placement) || !style.IsValid()) {
        return E_INVALIDARG;
    }
    auto next = std::make_unique<State>();
    if (!next->stop || !next->wake || !next->scene) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    next->placement = placement;
    next->style = ResolveGlassStyle(style);
    ClientToScreen(placement.window, &next->notifiedOrigin);
    GetWindowRect(placement.window, &next->notifiedBounds);
    next->notifiedDpi = GetDpiForWindow(placement.window);
    next->notifiedVisible = IsWindowVisible(placement.window) && !IsIconic(placement.window);
    next->changed = std::move(changed);
    next->output = std::move(output);
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                   next->device.GetAddressOf(), nullptr, next->context.GetAddressOf());
    diag::Write(FAILED(hr) ? diag::Level::Error : diag::Level::Info, "render", "device.create",
                diag::Code::HResult(hr),
                L"backend=d3d11 feature_level=" +
                    std::to_wstring(SUCCEEDED(hr) ? next->device->GetFeatureLevel() : 0));
    ComPtr<ID3D11Multithread> multithread;
    if (SUCCEEDED(hr)) {
        hr = next->context.As(&multithread);
    }
    if (SUCCEEDED(hr)) {
        multithread->SetMultithreadProtected(TRUE);
    }
    if (SUCCEEDED(hr))
        hr = next->output ? next->output->Initialize(next->device.Get())
                          : next->swap.Initialize(next->device.Get());
    if (FAILED(hr)) {
        return hr;
    }
    auto* state = next.get();
    state->worker = std::thread([state] { state->Run(); });
    m_state = std::move(next);
    return S_OK;
}

HRESULT LiveSurface::Update(const SurfacePlacement& placement, const GlassStyle& style) {
    if (!m_state)
        return E_UNEXPECTED;
    if (!ValidPlacement(placement) || !style.IsValid())
        return E_INVALIDARG;
    auto resolved = ResolveGlassStyle(style);
    POINT origin{};
    RECT bounds{};
    UINT dpi = GetDpiForWindow(placement.window);
    if (!dpi || !ClientToScreen(placement.window, &origin) || !GetWindowRect(placement.window, &bounds))
        return E_FAIL;
    bool visible = IsWindowVisible(placement.window) && !IsIconic(placement.window);
    std::lock_guard lock(m_state->mutex);
    bool moved = origin.x != m_state->notifiedOrigin.x || origin.y != m_state->notifiedOrigin.y ||
                 dpi != m_state->notifiedDpi || !EqualRect(&bounds, &m_state->notifiedBounds) ||
                 m_state->placement != placement;
    if (!moved && visible == m_state->notifiedVisible && m_state->placement == placement &&
        m_state->style == resolved)
        return S_FALSE;
    if (moved)
        ++m_state->geometryUpdates;
    m_state->notifiedOrigin = origin;
    m_state->notifiedBounds = bounds;
    m_state->notifiedDpi = dpi;
    m_state->notifiedVisible = visible;
    m_state->placement = placement;
    m_state->style = resolved;
    SetEvent(m_state->wake.Get());
    return S_OK;
}

IUnknown* LiveSurface::SwapChain() const {
    return m_state ? m_state->swap.Get() : nullptr;
}
HRESULT LiveSurface::Status() const {
    return m_state ? m_state->status.load() : S_FALSE;
}

LiveSurface::Statistics LiveSurface::Stats() const {
    Statistics result;
    if (!m_state)
        return result;
    result.frames = m_state->frames.load();
    result.updates = m_state->updates.load();
    result.captures = m_state->captures.load();
    result.firstFrameMicros = m_state->firstFrameMicros.load();
    result.submitMicros = m_state->submitMicros.load();
    result.presentMicros = m_state->presentMicros.load();
    result.geometryUpdates = m_state->geometryUpdates.load();
    result.bufferResizes = m_state->bufferResizes.load();
    result.backdropResizes = m_state->backdropResizes.load();
    result.pendingUpdates = m_state->pendingUpdates.load();
    FILETIME created{}, exited{}, kernel{}, user{};
    Handle thread(OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, m_state->threadId.load()));
    if (thread && GetThreadTimes(thread.Get(), &created, &exited, &kernel, &user)) {
        auto ticks = [](FILETIME time) {
            return (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        };
        result.cpuMicros = (ticks(kernel) + ticks(user)) / 10;
    }
    return result;
}

void LiveSurface::Stop() {
    if (m_state) {
        SetEvent(m_state->stop.Get());
        if (m_state->worker.joinable()) {
            m_state->worker.join();
        }
        m_state.reset();
    }
}

} // namespace glass::material::win32
