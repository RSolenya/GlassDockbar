#include "AppSettings.h"
#include "app/BundleResources.h"
#include "app/ControllerStop.h"
#include "app/ExplorerService.h"
#include "app/ExplorerSession.h"
#include "app/MenuSession.h"
#include "app/ModuleFile.h"
#include "app/ModuleLoader.h"
#include "app/ModuleUpdate.h"
#include "app/ReadySignal.h"
#include "app/ShellHosts.h"
#include "app/ShellLifecycle.h"
#include "app/ShellMonitor.h"
#include "app/diag/Service.h"
#include "app/gui/settings/SettingsWindow.h"
#include "diag/Log.h"
#include "utils/Error.h"
#include "utils/Paths.h"
#include "utils/Pipe.h"
#include <cstdio>
#include <iostream>
#include <objbase.h>
#include <shellapi.h>
#include <string_view>

namespace {

HANDLE stopEvent = nullptr;

bool Pending(HRESULT result) {
    return result == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) || result == HRESULT_FROM_WIN32(ERROR_NOT_READY) ||
           result == HRESULT_FROM_WIN32(ERROR_TIMEOUT) || result == HRESULT_FROM_WIN32(ERROR_BUSY);
}

int FailureCode(HRESULT result) {
    glass::diag::Write(glass::diag::Level::Error, "controller", "operation.failed",
                       glass::diag::Code::HResult(result));
    for (DWORD code : {ERROR_REVISION_MISMATCH, ERROR_SHARING_VIOLATION, ERROR_ACCESS_DENIED, ERROR_TIMEOUT})
        if (result == HRESULT_FROM_WIN32(code))
            return static_cast<int>(code);
    return static_cast<int>(result);
}

BOOL WINAPI OnConsoleControl(DWORD control) {
    if (control == CTRL_C_EVENT || control == CTRL_BREAK_EVENT || control == CTRL_CLOSE_EVENT) {
        SetEvent(stopEvent);
        return TRUE;
    }
    return FALSE;
}

void PrintStatus(const glass::Response& response) {
    std::wcout << (response.enabled ? L"Enabled" : L"Disabled") << L" | taskbars: " << response.taskbars
               << L" | styled elements: " << response.styledElements << L" | errors: " << response.failures
               << L'\n';
    std::wcout << L"Watching: " << response.watching << L" | elements: " << response.elements << L" | added: "
               << response.created << L" | removed: " << response.removed << L'\n';
    std::wcout.flush();
}

int Run(int argc, wchar_t** argv) {
    using namespace glass;
    std::wstring_view option = argc > 1 ? argv[1] : L"--enable";
    if (argc > 2 || option == L"--help") {
        std::wcout << L"GlassDockbar [--gui | --enable | --inspect | --disable | --status | --tree | "
                      L"--verify | --update-modules | --diag-on | --diag-off | --export-logs | --help]\n"
                      L"Default: open settings. --enable runs the effects controller in the background.\n"
                      L"Settings: GlassDockbar.ini beside the executable.\n";
        return argc > 2 ? 1 : 0;
    }
    if (option == L"--diag-on" || option == L"--diag-off") {
        HRESULT hr = diag::DetailedMode(option == L"--diag-on");
        std::wcout << (SUCCEEDED(hr) ? L"Diagnostic mode updated (detailed mode expires after 5 minutes).\n"
                                     : L"Cannot update diagnostic mode.\n");
        return FAILED(hr) ? 1 : 0;
    }
    if (option == L"--export-logs") {
        std::wcout << diag::ExportReport().c_str() << L'\n';
        return 0;
    }
    if (option == L"--update-modules") {
        HRESULT result = UpdateModules(ExecutableDirectory());
        if (FAILED(result)) {
            std::wcerr << L"Cannot update modules: " << ErrorText(result) << L'\n';
            return HRESULT_FACILITY(result) == FACILITY_WIN32 ? HRESULT_CODE(result) : 1;
        }
        std::wcout << L"Modules updated.\n";
        return 0;
    }
    if (option == L"--verify") {
        HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_MINHOOK_LICENSE), RT_RCDATA);
        if (!resource || !SizeofResource(nullptr, resource)) {
            std::wcerr << L"Bundled license is missing.\n";
            return 1;
        }
        auto directory = ExecutableDirectory();
        for (const auto& module : BundledModules) {
            const auto* name = module.name;
            std::filesystem::path cached;
            HRESULT hr = PrepareModuleFile(GetCurrentProcessId(), directory / name, cached);
            if (FAILED(hr)) {
                std::wcerr << L"Cannot verify " << name << L": " << ErrorText(hr) << L'\n';
                return 1;
            }
            std::wcout << L"Verified " << name << L": " << cached.c_str() << L'\n';
        }
        return 0;
    }
    if (option != L"--enable" && option != L"--inspect" && option != L"--disable" && option != L"--status" &&
        option != L"--tree") {
        std::wcerr << L"Unknown argument. Use --help.\n";
        return 1;
    }
    if (option != L"--enable" && option != L"--inspect") {
        Request request;
        request.command = option == L"--disable" ? Command::Disable
                          : option == L"--tree"  ? Command::Dump
                                                 : Command::Status;
        HRESULT cleanup = S_OK;
        if (request.command == Command::Disable) {
            HRESULT hr = ControllerStop::Request(SessionObjectName(L""), cleanup);
            if (FAILED(hr)) {
                std::wcerr << L"Cannot complete controller stop: " << ErrorText(hr) << L'\n';
                return FailureCode(hr);
            }
            if (FAILED(cleanup))
                std::wcerr << L"Controller restore failed: " << ErrorText(cleanup) << L'\n';
            HRESULT restored = ExplorerService::Disable();
            if (FAILED(restored)) {
                if (SUCCEEDED(cleanup))
                    cleanup = restored;
                std::wcerr << L"Cannot restore Explorer: " << ErrorText(restored) << L'\n';
            }
            restored = MenuSession::Disable();
            if (FAILED(restored)) {
                if (SUCCEEDED(cleanup))
                    cleanup = restored;
                std::wcerr << L"Cannot restore context menus: " << ErrorText(restored) << L'\n';
            }
        }
        DWORD processId = FindExplorer();
        Response response;
        HRESULT result =
            processId ? Exchange(processId, request, response) : HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
        auto absent = [](HRESULT hr) {
            return hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
                   hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND) ||
                   hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
        };
        if (absent(result)) {
            Handle controller(OpenMutexW(SYNCHRONIZE, FALSE, SessionObjectName(L"App").c_str()));
            if (request.command == Command::Disable || (request.command == Command::Status && controller))
                result = S_OK;
        }
        for (DWORD host : ShellHosts()) {
            if (request.command == Command::Disable)
                WakeShellHost(host);
            Response shell;
            HRESULT hr = Exchange(host, request, shell);
            if (SUCCEEDED(hr))
                std::wcout << L"Shell " << host << L": " << (shell.enabled ? L"enabled" : L"disabled")
                           << L" | errors: " << shell.failures << L'\n';
            else if (!absent(hr)) {
                if (SUCCEEDED(cleanup))
                    cleanup = hr;
                std::wcerr << L"Shell " << host << L": " << ErrorText(hr) << L'\n';
            }
        }
        if (FAILED(result)) {
            std::wcerr << L"Module unavailable: " << ErrorText(result) << L'\n';
            return FailureCode(FAILED(cleanup) ? cleanup : result);
        }
        PrintStatus(response);
        std::wcout << L"Explorer glass service: " << (ExplorerService::IsRunning() ? L"running" : L"stopped")
                   << L'\n';
        if (request.command == Command::Dump) {
            std::wcout << L"Tree files: " << LogDirectory().c_str() << L"\\tree-" << processId
                       << L"-*.json\n";
        }
        return FAILED(cleanup) ? FailureCode(cleanup) : 0;
    }
    Handle instance(CreateMutexW(nullptr, FALSE, SessionObjectName(L"App").c_str()));
    if (!instance || GetLastError() == ERROR_ALREADY_EXISTS) {
        std::wcerr << L"GlassDockbar is already running. Stop it with --disable before restarting.\n";
        return 1;
    }
    ReadySignal ready(option == L"--enable");
    ControllerStop stopped;
    HRESULT published = stopped.Publish(SessionObjectName(L""));
    if (FAILED(published))
        return FailureCode(published);
    stopEvent = stopped.Event();
    SetConsoleCtrlHandler(OnConsoleControl, TRUE);
    auto directory = ExecutableDirectory();
    auto settings = LoadSettings(directory / L"GlassDockbar.ini");
    if (option == L"--enable" && !settings.HasEffects()) {
        std::wcout << L"No effects selected.\n";
        return 0;
    }
    bool dockEnabled = option == L"--inspect" || settings.dockEnabled;
    for (const auto& module : BundledModules) {
        bool needed = module.resource == IDR_DOCK_MODULE ? dockEnabled || settings.shellGlass
                      : module.resource == IDR_EXPLORER_MODULE
                          ? settings.explorerGlass || settings.contextMenuGlass
                          : settings.contextMenuGlass;
        if (!needed)
            continue;
        std::filesystem::path target;
        HRESULT hr = PrepareModuleFile(GetCurrentProcessId(), directory / module.name, target);
        if (FAILED(hr)) {
            std::wcerr << L"Cannot prepare " << module.name << L": " << ErrorText(hr) << L'\n';
            return FailureCode(hr);
        }
    }
    ExplorerService explorerService;
    if (option == L"--enable" && settings.explorerGlass) {
        HRESULT hr = explorerService.Start(directory / ExplorerModuleName,
                                           settings.glass[GlassComponent::Explorer], settings.corners);
        if (FAILED(hr)) {
            std::wcerr << L"Cannot enable Explorer glass: " << ErrorText(hr) << L'\n';
            return FailureCode(hr);
        }
    }
    window::DesktopLayout desktop;
    MenuSession menus;
    Request request;
    request.command = option == L"--inspect" ? Command::Observe : Command::Enable;
    request.settings = settings.dock;
    request.glass = settings.glass;
    request.corners = settings.corners;
    request.flags = (settings.shellGlass ? ShellGlass : 0) | (settings.dockEnabled ? DockEffect : 0) |
                    (settings.notificationAboveTaskbar ? NotificationAboveTaskbar : 0) |
                    (settings.dockCrystalGlass ? DockCrystalGlass : 0);
    ShellMonitor shell;
    HRESULT shellResult =
        dockEnabled || settings.shellGlass ? shell.Start(directory / DockModuleName, request) : S_OK;
    if (FAILED(shellResult)) {
        std::wcerr << L"Cannot monitor shell panels: " << ErrorText(shellResult) << L'\n';
        return FailureCode(shellResult);
    }
    HRESULT outcome = S_OK;
    auto record = [&](HRESULT hr) {
        if (FAILED(hr) && SUCCEEDED(outcome))
            outcome = hr;
    };
    auto stopDesktop = [&] {
        record(menus.Stop());
        HRESULT hr = desktop.Stop();
        if (FAILED(hr))
            std::wcerr << L"Desktop restore failed: " << ErrorText(hr) << L'\n';
        record(hr);
    };
    std::wcout << L"GlassDockbar starting. Ctrl+C or --disable restores the taskbar.\n";
    while (WaitForSingleObject(stopped.Event(), 0) != WAIT_OBJECT_0) {
        DWORD processId = FindExplorer();
        if (!processId) {
            WaitForSingleObject(stopped.Event(), 500);
            continue;
        }
        auto explorer = OpenExplorer(processId);
        HRESULT result = explorer ? S_OK : HRESULT_FROM_WIN32(GetLastError());
        Response response;
        if (explorer && dockEnabled) {
            ULONGLONG deadline = GetTickCount64() + 15000;
            do {
                result = EnsureModule(processId, directory / DockModuleName, stopped.Event());
                if (SUCCEEDED(result)) {
                    result = Exchange(processId, request, response);
                    if (result == S_FALSE && !response.taskbars)
                        result = HRESULT_FROM_WIN32(ERROR_NOT_READY);
                }
                if (!Pending(result)) {
                    break;
                }
                if (WaitForSingleObject(stopped.Event(), 500) == WAIT_OBJECT_0) {
                    result = HRESULT_FROM_WIN32(ERROR_CANCELLED);
                    break;
                }
            } while (GetTickCount64() < deadline);
        }
        if (FAILED(result)) {
            if (WaitForSingleObject(stopped.Event(), 0) == WAIT_OBJECT_0)
                break;
            if (Pending(result) || FindExplorer() != processId) {
                std::wcout << L"Taskbar not ready; retrying: " << ErrorText(result) << L'\n' << std::flush;
                if (WaitForSingleObject(stopped.Event(), 1000) == WAIT_OBJECT_0)
                    break;
                continue;
            }
            std::wcerr << L"Cannot enable Dock: " << ErrorText(result) << L'\n';
            if (result == HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH))
                std::wcerr
                    << L"The host has a different DLL build loaded. Restart that host before updating.\n";
            record(result);
            break;
        }
        if (request.command == Command::Enable) {
            if (settings.contextMenuGlass) {
                HRESULT hr = menus.Start(processId, directory / MenuModuleName,
                                         settings.glass[GlassComponent::Menu], settings.corners);
                if (FAILED(hr))
                    diag::Write(diag::Level::Warning, "menu", "native.attach", diag::Code::HResult(hr));
            }
            result = dockEnabled ? desktop.Start(settings.desktop) : S_OK;
            if (FAILED(result)) {
                std::wcerr << L"Cannot configure maximized windows: " << ErrorText(result) << L'\n';
                record(result);
                break;
            }
        }
        PrintStatus(response);
        ready.Set(true);
        std::wcout << L"Ready.\n" << std::flush;
        HANDLE events[]{stopped.Event(), explorer.Get()};
        DWORD wait = WaitForMultipleObjects(2, events, FALSE, INFINITE);
        if (wait == WAIT_FAILED)
            record(HRESULT_FROM_WIN32(GetLastError()));
        ready.Set(false);
        if (wait != WAIT_OBJECT_0 + 1) {
            break;
        }
        stopDesktop();
        std::wcout << L"Explorer exited; waiting for its taskbar to return.\n";
        WaitForSingleObject(stopped.Event(), 500);
    }
    Request disable;
    disable.command = Command::Disable;
    stopDesktop();
    record(explorerService.Stop());
    Response response;
    DWORD processId = FindExplorer();
    HRESULT result = processId && dockEnabled ? Exchange(processId, disable, response) : S_OK;
    record(result);
    record(shell.Stop());
    SetConsoleCtrlHandler(OnConsoleControl, FALSE);
    if (FAILED(outcome)) {
        std::wcerr << L"Controller did not complete: " << ErrorText(outcome) << L'\n';
        return FailureCode(outcome);
    }
    std::wcout << L"Taskbar restored.\n";
    return 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    glass::diag::InitializeService();
    auto context = glass::diag::NewContext();
    if (argc == 3 && std::wstring_view(argv[2]).starts_with(L"--diag-parent=")) {
        wchar_t* end = nullptr;
        auto value = std::wcstoull(argv[2] + 14, &end, 10);
        if (end != argv[2] + 14 && *end == L'\0') {
            context.parent = value;
            --argc;
        }
    }
    glass::diag::Activity activity(context);
    bool gui = argc == 1 || (argc == 2 && std::wstring_view(argv[1]) == L"--gui");
    glass::diag::Write(glass::diag::Level::Info, "app", "process.start", {}, gui ? L"gui" : L"cli");
    if (!gui) {
        auto missing = [](DWORD kind) {
            HANDLE value = GetStdHandle(kind);
            return !value || value == INVALID_HANDLE_VALUE;
        };
        bool output = missing(STD_OUTPUT_HANDLE), errors = missing(STD_ERROR_HANDLE);
        if ((output || errors) && AttachConsole(ATTACH_PARENT_PROCESS)) {
            if (output)
                std::freopen("CONOUT$", "w", stdout);
            if (errors)
                std::freopen("CONOUT$", "w", stderr);
        }
    }
    HRESULT apartment = CoInitializeEx(nullptr, gui ? COINIT_APARTMENTTHREADED : COINIT_MULTITHREADED);
    if (FAILED(apartment)) {
        glass::diag::Write(glass::diag::Level::Error, "app", "com.initialize",
                           glass::diag::Code::HResult(apartment));
        glass::diag::Stop();
        return static_cast<int>(apartment);
    }
    int result = 1;
    try {
        result = gui ? glass::gui::RunSettingsWindow() : Run(argc, argv);
    } catch (const std::exception& error) {
        glass::diag::Write(glass::diag::Level::Error, "app", "unhandled.exception",
                           glass::diag::Code::HResult(E_FAIL));
        if (gui)
            MessageBoxA(nullptr, error.what(), "GlassDockbar", MB_OK | MB_ICONERROR);
        else
            std::cerr << error.what() << '\n';
    }
    CoUninitialize();
    glass::diag::Write(result ? glass::diag::Level::Error : glass::diag::Level::Info, "app", "process.exit",
                       glass::diag::Code::Exit(result));
    glass::diag::Stop();
    return result;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int count = 0;
    auto arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!arguments)
        return 1;
    int result = wmain(count, arguments);
    LocalFree(arguments);
    return result;
}
