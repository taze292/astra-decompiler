#include "Tray.hpp"

#ifdef _WIN32
#include "resources/Resources.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <future>
#include <thread>

namespace Astra
{
namespace
{
constexpr UINT TrayCallback = WM_APP + 1;
constexpr UINT TrayId = 1;
constexpr UINT_PTR MinimizeWatch = 1;
constexpr UINT MinimizeWatchMs = 200;
constexpr UINT MenuToggle = 1, MenuQuit = 2;

// The console window, if it is a classic console host window that can be hidden.
// Under Windows Terminal GetConsoleWindow returns an invisible pseudo window.
HWND HideableConsole()
{
    HWND Console = GetConsoleWindow();
    if (!Console)
        return nullptr;
    wchar_t Class[64]{};
    GetClassNameW(Console, Class, int(std::size(Class)));
    return wcscmp(Class, L"ConsoleWindowClass") == 0 ? Console : nullptr;
}

void RestoreConsole(HWND Console)
{
    ShowWindow(Console, SW_SHOW);
    ShowWindow(Console, SW_RESTORE);
    SetForegroundWindow(Console);
}

// Registered tray window, so the console control handler can remove the icon
// when Windows ends the process (window closed, Ctrl+C, logoff); otherwise a
// stale icon stays in the tray until the mouse passes over it.
std::atomic<HWND> RegisteredWindow{nullptr};

BOOL WINAPI RemoveIconOnExit(DWORD)
{
    if (HWND Window = RegisteredWindow.exchange(nullptr))
    {
        NOTIFYICONDATAW Data{sizeof(Data)};
        Data.hWnd = Window;
        Data.uID = TrayId;
        Shell_NotifyIconW(NIM_DELETE, &Data);
    }
    return FALSE; // Continue with the default handling (terminate).
}

std::wstring Widen(const std::string &Text)
{
    int Size = MultiByteToWideChar(CP_UTF8, 0, Text.data(), int(Text.size()), nullptr, 0);
    std::wstring Wide(std::size_t(Size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, Text.data(), int(Text.size()), Wide.data(), Size);
    return Wide;
}
} // namespace

struct TrayIcon::State
{
    std::wstring Tooltip;
    std::thread Thread;
    HWND Window = nullptr;
    HICON Icon = nullptr;
    UINT TaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    bool HidConsole = false;

    void AddIcon()
    {
        NOTIFYICONDATAW Data{sizeof(Data)};
        Data.hWnd = Window;
        Data.uID = TrayId;
        Data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        Data.uCallbackMessage = TrayCallback;
        Data.hIcon = Icon;
        wcsncpy_s(Data.szTip, Tooltip.c_str(), _TRUNCATE);
        // Without Explorer running this fails; TaskbarCreated retries when it starts.
        Shell_NotifyIconW(NIM_ADD, &Data);
    }

    void RemoveIcon()
    {
        RegisteredWindow = nullptr;
        NOTIFYICONDATAW Data{sizeof(Data)};
        Data.hWnd = Window;
        Data.uID = TrayId;
        Shell_NotifyIconW(NIM_DELETE, &Data);
    }

    void ToggleConsole()
    {
        HWND Console = HideableConsole();
        if (!Console)
            return;
        if (IsWindowVisible(Console))
        {
            ShowWindow(Console, SW_HIDE);
            HidConsole = true;
        }
        else
        {
            RestoreConsole(Console);
            HidConsole = false;
        }
    }

    void ShowMenu()
    {
        HWND Console = HideableConsole();
        HMENU Menu = CreatePopupMenu();
        AppendMenuW(Menu, MF_STRING | (Console ? 0 : MF_GRAYED), MenuToggle,
                    Console && IsWindowVisible(Console) ? L"Hide to tray" : L"Show window");
        AppendMenuW(Menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(Menu, MF_STRING, MenuQuit, L"Quit Astra");
        SetMenuDefaultItem(Menu, MenuToggle, FALSE);
        POINT Cursor{};
        GetCursorPos(&Cursor);
        // Documented requirement for notification-area menus to dismiss correctly.
        SetForegroundWindow(Window);
        TrackPopupMenu(Menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, Cursor.x, Cursor.y, 0, Window, nullptr);
        PostMessageW(Window, WM_NULL, 0, 0);
        DestroyMenu(Menu);
    }

    void Quit()
    {
        if (HWND Console = HideableConsole(); Console && !IsWindowVisible(Console))
            RestoreConsole(Console);
        RemoveIcon();
        // The bridge blocks in accept() on the main thread with detached session
        // threads; ending the process is the same as closing the console window.
        ExitProcess(0);
    }

    LRESULT Handle(UINT Message, WPARAM WParam, LPARAM LParam)
    {
        if (Message == TaskbarCreated && TaskbarCreated)
        {
            AddIcon();
            return 0;
        }
        switch (Message)
        {
        case WM_TIMER:
            // Minimize-to-tray: a minimized console disappears from the taskbar.
            if (HWND Console = HideableConsole(); Console && IsWindowVisible(Console) && IsIconic(Console))
            {
                ShowWindow(Console, SW_HIDE);
                HidConsole = true;
            }
            return 0;
        case TrayCallback:
            if (LParam == WM_LBUTTONUP)
                ToggleConsole();
            else if (LParam == WM_RBUTTONUP || LParam == WM_CONTEXTMENU)
                ShowMenu();
            return 0;
        case WM_COMMAND:
            if (LOWORD(WParam) == MenuToggle)
                ToggleConsole();
            else if (LOWORD(WParam) == MenuQuit)
                Quit();
            return 0;
        case WM_CLOSE:
            DestroyWindow(Window);
            return 0;
        case WM_DESTROY:
            KillTimer(Window, MinimizeWatch);
            RemoveIcon();
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(Window, Message, WParam, LParam);
    }

    static LRESULT CALLBACK Procedure(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
    {
        if (Message == WM_NCCREATE)
        {
            auto *Self = static_cast<State *>(reinterpret_cast<CREATESTRUCTW *>(LParam)->lpCreateParams);
            Self->Window = Window;
            SetWindowLongPtrW(Window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(Self));
        }
        auto *Self = reinterpret_cast<State *>(GetWindowLongPtrW(Window, GWLP_USERDATA));
        return Self ? Self->Handle(Message, WParam, LParam) : DefWindowProcW(Window, Message, WParam, LParam);
    }

    // Runs on the tray thread: owns the hidden window and pumps its messages.
    void Run(std::promise<bool> &Started)
    {
        HINSTANCE Instance = GetModuleHandleW(nullptr);
        Icon = static_cast<HICON>(LoadImageW(Instance, MAKEINTRESOURCEW(ASTRA_ICON), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                             GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
        if (!Icon)
            Icon = LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION)); // ANSI macro without UNICODE
        WNDCLASSEXW Class{sizeof(Class)};
        Class.lpfnWndProc = Procedure;
        Class.hInstance = Instance;
        Class.lpszClassName = L"AstraTrayWindow";
        RegisterClassExW(&Class);
        // A hidden top-level window rather than a message-only one: only
        // top-level windows receive the TaskbarCreated broadcast.
        if (!CreateWindowExW(0, Class.lpszClassName, L"Astra", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, Instance, this))
        {
            Started.set_value(false);
            return;
        }
        AddIcon();
        RegisteredWindow = Window;
        SetTimer(Window, MinimizeWatch, MinimizeWatchMs, nullptr);
        Started.set_value(true);
        MSG Message;
        while (GetMessageW(&Message, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&Message);
            DispatchMessageW(&Message);
        }
        DestroyIcon(Icon);
    }
};

TrayIcon::TrayIcon(const std::string &Tooltip) : Impl(std::make_unique<State>())
{
    Impl->Tooltip = Widen(Tooltip);
    std::promise<bool> Started;
    auto Ready = Started.get_future();
    Impl->Thread = std::thread([Self = Impl.get(), Started = std::move(Started)]() mutable { Self->Run(Started); });
    if (!Ready.get())
    {
        // The tray is a convenience; the bridge runs the same without it.
        Impl->Thread.join();
        Impl.reset();
        return;
    }
    SetConsoleCtrlHandler(RemoveIconOnExit, TRUE);
}

TrayIcon::~TrayIcon()
{
    if (!Impl)
        return;
    SetConsoleCtrlHandler(RemoveIconOnExit, FALSE);
    PostMessageW(Impl->Window, WM_CLOSE, 0, 0);
    Impl->Thread.join();
    // Never leave the console hidden once nothing can bring it back, e.g. when
    // the bridge fails and Start.bat waits at `pause`.
    if (HWND Console = HideableConsole(); Impl->HidConsole && Console && !IsWindowVisible(Console))
        RestoreConsole(Console);
}

std::string TrayIcon::Hint() const
{
    if (!Impl)
        return {};
    return HideableConsole() ? "Minimize this window to keep Astra running in the notification area."
                             : "Astra is in the notification area; use its icon to quit.";
}

namespace
{
// Set in the environment of the copy started by OpenInClassicConsole, so that
// copy never relaunches itself again.
constexpr const wchar_t *ClassicConsoleMarker = L"ASTRA_CLASSIC_CONSOLE";

// Quote one argument for CommandLineToArgvW / the C runtime.
std::wstring QuoteArgument(const std::wstring &Argument)
{
    if (!Argument.empty() && Argument.find_first_of(L" \t\"") == std::wstring::npos)
        return Argument;
    std::wstring Quoted = L"\"";
    std::size_t Backslashes = 0;
    for (wchar_t C : Argument)
    {
        if (C == L'\\')
            ++Backslashes;
        else
        {
            Quoted.append(C == L'"' ? Backslashes * 2 + 1 : Backslashes, L'\\');
            Backslashes = 0;
        }
        Quoted += C;
    }
    Quoted.append(Backslashes * 2, L'\\');
    return Quoted + L"\"";
}
} // namespace

bool ConsoleCanHide()
{
    return HideableConsole() != nullptr;
}

bool InClassicConsoleCopy()
{
    return GetEnvironmentVariableW(ClassicConsoleMarker, nullptr, 0) != 0;
}

bool OpenInClassicConsole(const std::vector<std::string> &Arguments)
{
    std::wstring Self(MAX_PATH, L'\0');
    for (;;)
    {
        DWORD Length = GetModuleFileNameW(nullptr, Self.data(), DWORD(Self.size()));
        if (!Length)
            return false;
        if (Length < Self.size())
        {
            Self.resize(Length);
            break;
        }
        Self.resize(Self.size() * 2);
    }
    std::wstring System(MAX_PATH, L'\0');
    UINT SystemLength = GetSystemDirectoryW(System.data(), UINT(System.size()));
    if (!SystemLength || SystemLength >= System.size())
        return false;
    System.resize(SystemLength);
    // Starting conhost.exe directly always opens a classic console window, even
    // when Windows Terminal is the default terminal application.
    std::wstring Host = System + L"\\conhost.exe";
    std::wstring CommandLine = QuoteArgument(Host) + L" " + QuoteArgument(Self);
    for (const auto &Argument : Arguments)
        CommandLine += L" " + QuoteArgument(Widen(Argument));

    std::wstring Directory(MAX_PATH, L'\0');
    DWORD DirectoryLength = GetCurrentDirectoryW(DWORD(Directory.size()), Directory.data());
    Directory.resize(DirectoryLength < Directory.size() ? DirectoryLength : 0);

    SetEnvironmentVariableW(ClassicConsoleMarker, L"1");
    STARTUPINFOW Startup{sizeof(Startup)};
    PROCESS_INFORMATION Process{};
    BOOL Started = CreateProcessW(Host.c_str(), CommandLine.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr,
                                  Directory.empty() ? nullptr : Directory.c_str(), &Startup, &Process);
    SetEnvironmentVariableW(ClassicConsoleMarker, nullptr);
    if (!Started)
        return false;
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    return true;
}
} // namespace Astra
#else
namespace Astra
{
struct TrayIcon::State
{
};
TrayIcon::TrayIcon(const std::string &) {}
TrayIcon::~TrayIcon() = default;
std::string TrayIcon::Hint() const
{
    return {};
}
bool ConsoleCanHide()
{
    return false;
}
bool InClassicConsoleCopy()
{
    return false;
}
bool OpenInClassicConsole(const std::vector<std::string> &)
{
    return false;
}
} // namespace Astra
#endif
