#include <PlatformApplication.h>

#include <Windows.h>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace libe
{
    namespace
    {
        constexpr wchar_t kWindowClassName[] = L"LibeEngineWindow";

        [[noreturn]] void ThrowWindowsError(const char* operation)
        {
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
        }

        std::wstring ToWide(const std::string& text)
        {
            if (text.empty() || text.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
            {
                throw std::invalid_argument("Window title must be nonempty UTF-8 text.");
            }

            const auto length = static_cast<int>(text.size());
            const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, nullptr, 0);
            if (count == 0)
            {
                ThrowWindowsError("MultiByteToWideChar");
            }

            std::wstring result(static_cast<size_t>(count), L'\0');
            if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, result.data(), count) == 0)
            {
                ThrowWindowsError("MultiByteToWideChar");
            }

            return result;
        }
    }

    struct PlatformApplication::State
    {
        HWND WindowHandle = nullptr;
        bool IsClosing = false;
        KeyboardState Keyboard;

        ~State() noexcept
        {
            if (WindowHandle != nullptr)
            {
                ::DestroyWindow(WindowHandle);
            }
        }

        static LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
        {
            auto* state = reinterpret_cast<State*>(GetWindowLongPtrW(window, GWLP_USERDATA));
            if (message == WM_NCCREATE)
            {
                state = static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
                SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
            }

            if (state != nullptr)
            {
                if (message == WM_KILLFOCUS)
                {
                    state->Keyboard.Clear();
                }
                else if (message == WM_KEYDOWN || message == WM_KEYUP ||
                    message == WM_SYSKEYDOWN || message == WM_SYSKEYUP)
                {
                    Key key = Key::Count;
                    switch (wParam)
                    {
                    case 'W':
                        key = Key::W;
                        break;
                    case 'A':
                        key = Key::A;
                        break;
                    case 'S':
                        key = Key::S;
                        break;
                    case 'D':
                        key = Key::D;
                        break;
                    case 'Q':
                        key = Key::Q;
                        break;
                    case 'E':
                        key = Key::E;
                        break;
                    case VK_LEFT:
                        key = Key::Left;
                        break;
                    case VK_RIGHT:
                        key = Key::Right;
                        break;
                    case VK_UP:
                        key = Key::Up;
                        break;
                    case VK_DOWN:
                        key = Key::Down;
                        break;
                    }

                    state->Keyboard.SetDown(key, message == WM_KEYDOWN || message == WM_SYSKEYDOWN);
                }

                if (message == WM_ERASEBKGND)
                {
                    return 1;
                }

                if (message == WM_CLOSE)
                {
                    state->IsClosing = true;
                    return 0;
                }

                if (message == WM_NCDESTROY)
                {
                    state->WindowHandle = nullptr;
                    state->IsClosing = true;
                    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
                }
            }

            return DefWindowProcW(window, message, wParam, lParam);
        }
    };

    PlatformApplication::PlatformApplication() noexcept = default;
    PlatformApplication::~PlatformApplication() noexcept = default;

    void PlatformApplication::OpenWindow(const WindowDesc& desc)
    {
        if (m_state)
        {
            throw std::logic_error("A window already exists.");
        }

        if (desc.Width == 0 || desc.Height == 0 || desc.Width > 16384 || desc.Height > 16384 ||
            desc.Title.find('\0') != std::string::npos)
        {
            throw std::invalid_argument("Invalid window description.");
        }

        const auto title = ToWide(desc.Title);
        const auto instance = GetModuleHandleW(nullptr);
        const WNDCLASSEXW windowClass
        {
            .cbSize = sizeof(windowClass),
            .lpfnWndProc = State::WindowProcedure,
            .hInstance = instance,
            .hCursor = LoadCursorW(nullptr, IDC_ARROW),
            .hbrBackground = nullptr,
            .lpszClassName = kWindowClassName,
        };
        if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            ThrowWindowsError("RegisterClassExW");
        }

        RECT rectangle =
        {
            0,
            0,
            static_cast<LONG>(desc.Width),
            static_cast<LONG>(desc.Height),
        };
        if (!AdjustWindowRectEx(&rectangle, WS_OVERLAPPEDWINDOW, FALSE, 0))
        {
            ThrowWindowsError("AdjustWindowRectEx");
        }

        auto state = std::make_unique<State>();
        state->WindowHandle = CreateWindowExW(0, kWindowClassName, title.c_str(), WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, rectangle.right - rectangle.left, rectangle.bottom - rectangle.top,
            nullptr, nullptr, instance, state.get());
        if (state->WindowHandle == nullptr)
        {
            ThrowWindowsError("CreateWindowExW");
        }

        ShowWindow(state->WindowHandle, SW_SHOW);
        m_state = std::move(state);
    }

    void PlatformApplication::CloseWindow() noexcept
    {
        m_state.reset();
    }

    WindowSurface PlatformApplication::GetWindowSurface() const
    {
        if (!m_state || m_state->WindowHandle == nullptr)
        {
            throw std::logic_error("No window exists.");
        }

        RECT rectangle;
        if (!GetClientRect(m_state->WindowHandle, &rectangle))
        {
            ThrowWindowsError("GetClientRect");
        }

        const bool visible = !IsIconic(m_state->WindowHandle);
        return WindowSurface
        {
            .System = WindowSystem::Win32,
            .WindowHandle = reinterpret_cast<uintptr_t>(m_state->WindowHandle),
            .Width = visible ? static_cast<uint32_t>(rectangle.right - rectangle.left) : 0,
            .Height = visible ? static_cast<uint32_t>(rectangle.bottom - rectangle.top) : 0,
        };
    }

    const KeyboardState& PlatformApplication::GetKeyboardState() const
    {
        if (!m_state)
        {
            throw std::logic_error("No window exists.");
        }

        return m_state->Keyboard;
    }

    bool PlatformApplication::PollEvents()
    {
        if (!m_state || m_state->IsClosing)
        {
            return false;
        }

        MSG message =
        {
        };
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            if (message.message == WM_QUIT)
            {
                m_state->IsClosing = true;
                break;
            }

            TranslateMessage(&message);
            DispatchMessageW(&message);
        }

        return !m_state->IsClosing;
    }

    bool PlatformApplication::WaitForEvents()
    {
        if (!m_state || m_state->IsClosing)
        {
            return false;
        }

        MSG pending;
        if (PeekMessageW(&pending, nullptr, 0, 0, PM_NOREMOVE))
        {
            return PollEvents();
        }

        if (MsgWaitForMultipleObjectsEx(0, nullptr, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_FAILED)
        {
            ThrowWindowsError("MsgWaitForMultipleObjectsEx");
        }

        return PollEvents();
    }
}
