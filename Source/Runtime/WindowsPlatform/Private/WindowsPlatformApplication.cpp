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
        HWND m_window = nullptr;
        bool m_isClosing = false;

        ~State() noexcept
        {
            if (m_window != nullptr)
            {
                ::DestroyWindow(m_window);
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
                if (message == WM_ERASEBKGND)
                {
                    return 1;
                }

                if (message == WM_CLOSE)
                {
                    state->m_isClosing = true;
                    return 0;
                }

                if (message == WM_NCDESTROY)
                {
                    state->m_window = nullptr;
                    state->m_isClosing = true;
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

        if (desc.m_width == 0 || desc.m_height == 0 || desc.m_width > 16384 || desc.m_height > 16384 ||
            desc.m_title.find('\0') != std::string::npos)
        {
            throw std::invalid_argument("Invalid window description.");
        }

        const auto title = ToWide(desc.m_title);
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW windowClass =
        {
        };
        windowClass.cbSize = sizeof(windowClass);
        windowClass.lpfnWndProc = State::WindowProcedure;
        windowClass.hInstance = instance;
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.hbrBackground = nullptr;
        windowClass.lpszClassName = kWindowClassName;
        if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            ThrowWindowsError("RegisterClassExW");
        }

        RECT rectangle =
        {
            0,
            0,
            static_cast<LONG>(desc.m_width),
            static_cast<LONG>(desc.m_height),
        };
        if (!AdjustWindowRectEx(&rectangle, WS_OVERLAPPEDWINDOW, FALSE, 0))
        {
            ThrowWindowsError("AdjustWindowRectEx");
        }

        auto state = std::make_unique<State>();
        state->m_window = CreateWindowExW(0, kWindowClassName, title.c_str(), WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, rectangle.right - rectangle.left, rectangle.bottom - rectangle.top,
            nullptr, nullptr, instance, state.get());
        if (state->m_window == nullptr)
        {
            ThrowWindowsError("CreateWindowExW");
        }

        ShowWindow(state->m_window, SW_SHOW);
        m_state = std::move(state);
    }

    void PlatformApplication::CloseWindow() noexcept
    {
        m_state.reset();
    }

    WindowSurface PlatformApplication::GetWindowSurface() const
    {
        if (!m_state || m_state->m_window == nullptr)
        {
            throw std::logic_error("No window exists.");
        }

        RECT rectangle;
        if (!GetClientRect(m_state->m_window, &rectangle))
        {
            ThrowWindowsError("GetClientRect");
        }

        const bool visible = !IsIconic(m_state->m_window);
        return WindowSurface
        {
            .m_system = WindowSystem::Win32,
            .m_window = reinterpret_cast<uintptr_t>(m_state->m_window),
            .m_width = visible ? static_cast<uint32_t>(rectangle.right - rectangle.left) : 0,
            .m_height = visible ? static_cast<uint32_t>(rectangle.bottom - rectangle.top) : 0,
        };
    }

    bool PlatformApplication::PollEvents()
    {
        if (!m_state || m_state->m_isClosing)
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
                m_state->m_isClosing = true;
                break;
            }

            TranslateMessage(&message);
            DispatchMessageW(&message);
        }

        return !m_state->m_isClosing;
    }

    bool PlatformApplication::WaitForEvents()
    {
        if (!m_state || m_state->m_isClosing)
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
