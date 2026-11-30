#include "renderer.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <limits>
#include <string_view>

namespace {

namespace fs = std::filesystem;
constexpr wchar_t appName[] = L"WinScreenWiper";
constexpr wchar_t windowClass[] = L"WinScreenWiperWindow";

enum class Mode { development, fullscreen, preview, settings, invalid };

struct Launch {
    Mode mode;
    HWND parent = nullptr;
};

struct WindowState {
    Mode mode;
    POINT initialCursor{};
    bool reload = false;
};

class ComApartment {
public:
    ComApartment() : result(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    const HRESULT result;
};

fs::path executablePath() {
    std::wstring path(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) return {};
    path.resize(size);
    return path;
}

Launch launchMode(const fs::path& executable) {
    int count = 0;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return {Mode::invalid};

    Launch launch{Mode::invalid};
    if (count == 1) {
        launch.mode = _wcsicmp(executable.extension().c_str(), L".scr") == 0
            ? Mode::settings : Mode::development;
    } else {
        const std::wstring_view option(args[1]);
        if (option.size() >= 2 && (option[0] == L'/' || option[0] == L'-') &&
            (option.size() == 2 || option[2] == L':')) {
            switch (option[1]) {
            case L's': case L'S':
                launch.mode = Mode::fullscreen;
                break;
            case L'c': case L'C':
                launch.mode = Mode::settings;
                break;
            case L'p': case L'P': {
                const wchar_t* handle = option.size() > 2 ? args[1] + 3
                                       : count >= 3 ? args[2] : L"";
                wchar_t* end = nullptr;
                errno = 0;
                const auto value = std::wcstoull(handle, &end, 10);
                if (*handle >= L'0' && *handle <= L'9' && *end == L'\0' && errno != ERANGE &&
                    value <= std::numeric_limits<std::uintptr_t>::max()) {
                    const auto parent = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(value));
                    if (IsWindow(parent)) launch = {Mode::preview, parent};
                }
                break;
            }
            }
        }
    }
    LocalFree(args);
    return launch;
}

fs::path settingsPath() {
    PWSTR folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &folder))) return {};
    fs::path path(folder);
    CoTaskMemFree(folder);
    return path / appName / L"settings.ini";
}

bool openSettings(const fs::path& path) {
    std::error_code error;
    if (path.empty()) return false;
    fs::create_directories(path.parent_path(), error);
    if (error) return false;

    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        // A UTF-16 BOM lets the Win32 INI reader preserve Unicode filenames.
        constexpr wchar_t contents[] = L"\xfeff"
            L"[Shader]\r\nPath=\r\nSpritePath=\r\nSparkleIncludePath=\r\n\r\n"
            L"[Texture]\r\nPath=\r\n\r\n"
            L"[Sparkle]\r\nPath=\r\n\r\n"
            L"[Sprites]\r\nSheetPath=\r\nTileCount=0\r\nSpawnCount=12\r\nSpeedMultiplier=1.0\r\n";
        constexpr DWORD size = sizeof(contents) - sizeof(wchar_t);
        DWORD written = 0;
        const BOOL success = WriteFile(file, contents, size, &written, nullptr);
        CloseHandle(file);
        if (!success || written != size) {
            DeleteFileW(path.c_str());
            return false;
        }
    } else if (GetLastError() != ERROR_FILE_EXISTS) {
        return false;
    }

    const std::wstring quotedPath = L"\"" + path.wstring() + L"\"";
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"notepad.exe",
        quotedPath.c_str(), nullptr, SW_SHOWNORMAL)) > 32;
}

std::wstring settingsValue(const fs::path& settings, const wchar_t* section, const wchar_t* key) {
    std::wstring value(32768, L'\0');
    const DWORD size = GetPrivateProfileStringW(section, key, L"", value.data(),
                                               static_cast<DWORD>(value.size()), settings.c_str());
    if (size == value.size() - 1) return {};
    value.resize(size);
    return value;
}

fs::path configuredPath(const fs::path& settings, const wchar_t* section, const wchar_t* key) {
    if (settings.empty()) return {};
    const fs::path path(settingsValue(settings, section, key));
    if (path.empty()) return {};
    return path.is_relative() ? settings.parent_path() / path : path;
}

UINT spriteCount(const fs::path& settings, const wchar_t* key, UINT fallback, long maximum) {
    const auto value = settingsValue(settings, L"Sprites", key);
    const wchar_t* text = value.c_str();
    wchar_t* end = nullptr;
    const long number = std::wcstol(text, &end, 10);
    if (end == text || *end != L'\0') return fallback;
    return static_cast<UINT>(std::clamp(number, 0L, maximum));
}

float spriteSpeedMultiplier(const fs::path& settings) {
    const auto value = settingsValue(settings, L"Sprites", L"SpeedMultiplier");
    const wchar_t* text = value.c_str();
    wchar_t* end = nullptr;
    const float multiplier = std::wcstof(text, &end);
    if (end == text || *end != L'\0' || !std::isfinite(multiplier) || multiplier < 0.0f) return 1.0f;
    return multiplier;
}

RendererSettings readSettings(const fs::path& path) {
    if (path.empty()) return {};
    return {
        configuredPath(path, L"Texture", L"Path"),
        configuredPath(path, L"Sparkle", L"Path"),
        configuredPath(path, L"Sprites", L"SheetPath"),
        spriteCount(path, L"TileCount", 0, 16),
        spriteCount(path, L"SpawnCount", 12, 1024),
        spriteSpeedMultiplier(path)
    };
}

ShaderPaths shaderPaths(const fs::path& settings, const fs::path& executableDirectory) {
    const auto withDefault = [&](const wchar_t* key, const wchar_t* filename) {
        auto path = configuredPath(settings, L"Shader", key);
        if (path.empty()) path = executableDirectory / filename;
        return path;
    };
    return {
        withDefault(L"Path", L"effect.hlsl"),
        withDefault(L"SpritePath", L"sprite.hlsl"),
        withDefault(L"SparkleIncludePath", L"sparkle.hlsli")
    };
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* state = reinterpret_cast<WindowState*>(GetWindowLongPtrW(window, GWLP_USERDATA));

    switch (message) {
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (state && (state->mode == Mode::fullscreen ||
                      (state->mode == Mode::development && wParam == VK_ESCAPE))) {
            DestroyWindow(window);
            return 0;
        }
        if (state && state->mode == Mode::development && wParam == VK_F5 &&
            message == WM_KEYDOWN && !(lParam & (1L << 30))) {
            state->reload = true;
            return 0;
        }
        break;
    case WM_SETCURSOR:
        if (state && state->mode == Mode::fullscreen) {
            SetCursor(nullptr);
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        if (state && state->mode == Mode::fullscreen) {
            POINT cursor{};
            if (GetCursorPos(&cursor) && (std::abs(cursor.x - state->initialCursor.x) >= 4 ||
                                         std::abs(cursor.y - state->initialCursor.y) >= 4)) {
                DestroyWindow(window);
            }
            return 0;
        }
        break;
    case WM_LBUTTONDOWN: case WM_MBUTTONDOWN: case WM_RBUTTONDOWN:
    case WM_XBUTTONDOWN: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        if (state && state->mode == Mode::fullscreen) {
            DestroyWindow(window);
            return 0;
        }
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

HWND createWindow(HINSTANCE instance, const Launch& launch, WindowState& state) {
    WNDCLASSW window{};
    window.hInstance = instance;
    window.lpszClassName = windowClass;
    window.lpfnWndProc = windowProc;
    window.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&window)) return nullptr;

    DWORD style = WS_OVERLAPPEDWINDOW;
    DWORD extendedStyle = 0;
    int x = CW_USEDEFAULT;
    int y = CW_USEDEFAULT;
    int width = 960;
    int height = 540;
    if (launch.mode == Mode::fullscreen) {
        style = WS_POPUP;
        extendedStyle = WS_EX_TOPMOST;
        x = y = 0; // The primary monitor contains the screen origin.
        width = GetSystemMetrics(SM_CXSCREEN);
        height = GetSystemMetrics(SM_CYSCREEN);
    } else if (launch.mode == Mode::preview) {
        RECT bounds{};
        if (!GetClientRect(launch.parent, &bounds)) return nullptr;
        style = WS_CHILD;
        x = y = 0;
        width = bounds.right > 0 ? bounds.right : 1;
        height = bounds.bottom > 0 ? bounds.bottom : 1;
    }

    return CreateWindowExW(extendedStyle, windowClass, appName, style, x, y, width, height,
                           launch.parent, nullptr, instance, &state);
}

void waitForMessages(DWORD timeout) {
    MsgWaitForMultipleObjectsEx(0, nullptr, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

HRESULT renderLoop(HWND window, HWND parent, Renderer& renderer, WindowState& state,
                   const ShaderPaths& shaders) {
    using Clock = std::chrono::steady_clock;
    using Seconds = std::chrono::duration<float>;
    const auto start = Clock::now();
    auto previous = start;

    for (;;) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) return S_OK;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }

        if (state.reload) {
            state.reload = false;
            const auto error = renderer.reloadShaders(shaders);
            if (!error.empty()) {
                MessageBoxW(window, error.c_str(), appName, MB_OK | MB_ICONERROR);
            }
        }

        RECT client{};
        if (!GetClientRect(window, &client)) return S_OK;
        if (parent) {
            RECT bounds{};
            if (!GetClientRect(parent, &bounds)) return S_OK;
            if (bounds.right != client.right || bounds.bottom != client.bottom) {
                SetWindowPos(window, nullptr, 0, 0, bounds.right, bounds.bottom,
                             SWP_NOACTIVATE | SWP_NOZORDER);
                if (!GetClientRect(window, &client)) return S_OK;
            }
        }

        if (IsIconic(window) || !IsWindowVisible(window) || !client.right || !client.bottom) {
            waitForMessages(parent ? 100 : INFINITE);
            continue;
        }

        const auto now = Clock::now();
        const float delta = previous == start ? 0.0f : Seconds(now - previous).count();
        const HRESULT result = renderer.draw(client.right, client.bottom, Seconds(now - start).count(), delta);
        if (FAILED(result)) return result;
        if (result == DXGI_STATUS_OCCLUDED) {
            waitForMessages(100);
        } else {
            previous = now;
        }
    }
}

int reportError(HWND window, Mode mode, const std::wstring& error) {
    OutputDebugStringW((error + L"\n").c_str());
    if (mode == Mode::development || mode == Mode::settings) {
        MessageBoxW(window, error.c_str(), appName, MB_OK | MB_ICONERROR);
    }
    return 1;
}

std::wstring graphicsError(HRESULT result) {
    wchar_t code[16]{};
    std::swprintf(code, 16, L"0x%08lX", static_cast<unsigned long>(result));
    return std::wstring(L"Direct3D could not render the screensaver (") + code + L").";
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    const auto executable = executablePath();
    const Launch launch = launchMode(executable);
    if (launch.mode == Mode::invalid) return 1;

    const ComApartment com;
    if (FAILED(com.result)) return reportError(nullptr, launch.mode, L"Could not initialize COM.");
    const auto settings = settingsPath();
    if (launch.mode == Mode::settings) {
        return openSettings(settings) ? 0 :
            reportError(nullptr, launch.mode, L"Could not open the settings file.");
    }

    SetProcessDPIAware();
    WindowState state{launch.mode};
    HWND window = createWindow(instance, launch, state);
    if (!window) return reportError(nullptr, launch.mode, L"Could not create a window.");
    Renderer renderer;
    HRESULT result = renderer.initialize(window, readSettings(settings));
    if (FAILED(result)) {
        DestroyWindow(window);
        return reportError(nullptr, launch.mode, graphicsError(result));
    }

    const auto shaders = shaderPaths(settings, executable.parent_path());
    const auto shaderError = renderer.reloadShaders(shaders);
    GetCursorPos(&state.initialCursor);
    ShowWindow(window, launch.mode == Mode::preview ? SW_SHOWNA :
                       launch.mode == Mode::fullscreen ? SW_SHOW : showCommand);
    if (!shaderError.empty()) {
        OutputDebugStringW((shaderError + L"\n").c_str());
        if (launch.mode == Mode::development) {
            MessageBoxW(window, shaderError.c_str(), appName, MB_OK | MB_ICONERROR);
        }
    }

    result = renderLoop(window, launch.parent, renderer, state, shaders);
    if (IsWindow(window)) DestroyWindow(window);
    return FAILED(result) ? reportError(nullptr, launch.mode, graphicsError(result)) : 0;
}
