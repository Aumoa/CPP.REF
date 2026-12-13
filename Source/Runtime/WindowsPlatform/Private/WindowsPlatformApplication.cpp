#include "PlatformApplication.h"

#pragma push_macro("TEXT")
#undef TEXT
#include <Windows.h>
#include <windowsx.h>
#include <imm.h>
#pragma pop_macro("TEXT")
#include <exception>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace libe
{
    namespace
    {
        constexpr wchar_t kWindowClassName[] = L"LibeEngineWindow";

        Key TranslateKey(WPARAM key, LPARAM flags) noexcept
        {
            if (key >= 'A' && key <= 'Z')
            {
                return static_cast<Key>(static_cast<int>(Key::A) + key - 'A');
            }

            if (key >= '0' && key <= '9')
            {
                return static_cast<Key>(static_cast<int>(Key::Digit0) + key - '0');
            }

            if (key >= VK_F1 && key <= VK_F12)
            {
                return static_cast<Key>(static_cast<int>(Key::F1) + key - VK_F1);
            }

            switch (key)
            {
            case VK_OEM_MINUS:
                return Key::Minus;
            case VK_OEM_PLUS:
                return Key::Equals;
            case VK_OEM_4:
                return Key::LeftBracket;
            case VK_OEM_6:
                return Key::RightBracket;
            case VK_OEM_5:
                return Key::Backslash;
            case VK_OEM_1:
                return Key::Semicolon;
            case VK_OEM_7:
                return Key::Apostrophe;
            case VK_OEM_COMMA:
                return Key::Comma;
            case VK_OEM_PERIOD:
                return Key::Period;
            case VK_OEM_2:
                return Key::Slash;
            case VK_OEM_3:
                return Key::Grave;
            case VK_LEFT:
                return Key::Left;
            case VK_RIGHT:
                return Key::Right;
            case VK_UP:
                return Key::Up;
            case VK_DOWN:
                return Key::Down;
            case VK_SPACE:
                return Key::Space;
            case VK_RETURN:
                return Key::Enter;
            case VK_ESCAPE:
                return Key::Escape;
            case VK_TAB:
                return Key::Tab;
            case VK_BACK:
                return Key::Backspace;
            case VK_DELETE:
                return Key::Delete;
            case VK_HOME:
                return Key::Home;
            case VK_END:
                return Key::End;
            case VK_PRIOR:
                return Key::PageUp;
            case VK_NEXT:
                return Key::PageDown;
            case VK_INSERT:
                return Key::Insert;
            case VK_SHIFT:
                return MapVirtualKeyW((flags >> 16) & 0xff, MAPVK_VSC_TO_VK_EX) == VK_RSHIFT
                    ? Key::RightShift : Key::LeftShift;
            case VK_CONTROL:
                return (flags & (static_cast<LPARAM>(1) << 24)) != 0 ? Key::RightControl : Key::LeftControl;
            case VK_MENU:
                return (flags & (static_cast<LPARAM>(1) << 24)) != 0 ? Key::RightAlt : Key::LeftAlt;
            default:
                return Key::Count;
            }
        }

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
        HMENU MenuBar = nullptr;
        HWND DragPreview = nullptr;
        WindowGeometry RestoredGeometry;
        HCURSOR ClientCursor = nullptr;
        MouseCursor CursorShape = MouseCursor::Arrow;
        std::optional<POINT> MouseLookOrigin;
        bool MouseLookOwnsCapture = false;
        POINT RightButtonPosition{};
        POINT MouseLookCenter{};
        bool IsClosing = false;
        bool RedrawRequested = true;
        std::vector<PlatformEvent> Events;
        std::exception_ptr EventError;
        char16_t HighSurrogate = 0;
        std::optional<TextInputArea> InputArea;
        bool IsComposing = false;
        bool LeftShiftDown = false;
        bool RightShiftDown = false;

        void PushTextUnit(char16_t value) noexcept
        {
            if (value >= 0xd800 && value <= 0xdbff)
            {
                HighSurrogate = value;
            }
            else if (value >= 0xdc00 && value <= 0xdfff)
            {
                if (HighSurrogate != 0)
                {
                    const char32_t codePoint = 0x10000 + ((HighSurrogate - 0xd800) << 10) + (value - 0xdc00);
                    Push(TextInputEvent
                    {
                        codePoint,
                    });
                }

                HighSurrogate = 0;
            }
            else
            {
                HighSurrogate = 0;
                if (value >= 0x20 && value != 0x7f)
                {
                    Push(TextInputEvent
                    {
                        value,
                    });
                }
            }
        }

        void PositionIme() const noexcept
        {
            if (!InputArea)
            {
                return;
            }

            if (const HIMC context = ImmGetContext(WindowHandle))
            {
                CANDIDATEFORM form
                {
                    .dwIndex = 0,
                    .dwStyle = CFS_CANDIDATEPOS,
                    .ptCurrentPos =
                    {
                        InputArea->X, InputArea->Y,
                    },
                };
                ImmSetCandidateWindow(context, &form);
                ImmReleaseContext(WindowHandle, context);
            }
        }

        static std::u16string ReadImeString(HIMC context, DWORD index)
        {
            const auto bytes = ImmGetCompositionStringW(context, index, nullptr, 0);
            if (bytes <= 0)
            {
                return {};
            }

            std::u16string result(static_cast<std::size_t>(bytes) / sizeof(char16_t), u'\0');
            const auto read = ImmGetCompositionStringW(context, index, result.data(), bytes);
            result.resize(read > 0 ? static_cast<std::size_t>(read) / sizeof(char16_t) : 0);
            return result;
        }

        void UpdateIme(LPARAM flags) noexcept
        {
            if (const HIMC context = ImmGetContext(WindowHandle))
            {
                try
                {
                    if ((flags & GCS_RESULTSTR) != 0)
                    {
                        HighSurrogate = 0;
                        for (const auto unit : ReadImeString(context, GCS_RESULTSTR))
                        {
                            PushTextUnit(unit);
                        }
                        HighSurrogate = 0;
                    }

                    auto preview = (flags & GCS_COMPSTR) != 0 ? ReadImeString(context, GCS_COMPSTR) : std::u16string();
                    if ((flags & (GCS_COMPSTR | GCS_RESULTSTR)) != 0 || flags == 0)
                    {
                        Push(TextCompositionEvent{std::move(preview)});
                    }
                }
                catch (...)
                {
                    EventError = std::current_exception();
                }
                ImmReleaseContext(WindowHandle, context);
            }
        }
        std::array<bool, static_cast<std::size_t>(MouseButton::Count)> MouseButtons =
        {
        };

        template<class Event>
        void Push(Event event) noexcept
        {
            try
            {
                Events.emplace_back(std::move(event));
            }
            catch (...)
            {
                EventError = std::current_exception();
            }
        }

        void StopMouseLook() noexcept
        {
            if (MouseLookOrigin)
            {
                const auto origin = *MouseLookOrigin;
                MouseLookOrigin.reset();
                if (std::exchange(MouseLookOwnsCapture, false) && GetCapture() == WindowHandle &&
                    std::none_of(MouseButtons.begin(), MouseButtons.end(), [](bool down)
                    {
                        return down;
                    }))
                {
                    ReleaseCapture();
                }
                SetCursorPos(origin.x, origin.y);
                if (WindowFromPoint(origin) == WindowHandle)
                {
                    ::SetCursor(ClientCursor ? ClientCursor : LoadCursorW(nullptr, IDC_ARROW));
                }
            }
        }

        ~State() noexcept
        {
            StopMouseLook();
            if (DragPreview != nullptr)
            {
                ::DestroyWindow(DragPreview);
            }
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
                if (message == WM_COMMAND && lParam == 0 && HIWORD(wParam) == 0 && state->MenuBar)
                {
                    state->Push(MenuCommandEvent
                    {
                        .Command = LOWORD(wParam),
                    });
                    return 0;
                }
                if (message == WM_SETCURSOR && state->MouseLookOrigin)
                {
                    ::SetCursor(nullptr);
                    return TRUE;
                }
                if (message == WM_WINDOWPOSCHANGED && !IsIconic(window))
                {
                    RECT outer{};
                    RECT client{};
                    if (GetWindowRect(window, &outer) && GetClientRect(window, &client) &&
                        client.right > 0 && client.bottom > 0)
                    {
                        state->RestoredGeometry = WindowGeometry
                        {
                            .Position = WindowPoint{static_cast<double>(outer.left), static_cast<double>(outer.top)},
                            .Width = static_cast<uint32_t>(client.right),
                            .Height = static_cast<uint32_t>(client.bottom),
                        };
                    }
                }
                if (message == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT && state->ClientCursor != nullptr)
                {
                    ::SetCursor(state->ClientCursor);
                    return TRUE;
                }
                if (message == WM_SETFOCUS || message == WM_KILLFOCUS)
                {
                    state->HighSurrogate = 0;
                    state->Push(FocusEvent
                    {
                        message == WM_SETFOCUS,
                    });
                    if (message == WM_KILLFOCUS)
                    {
                        state->StopMouseLook();
                        state->IsComposing = false;
                        state->LeftShiftDown = false;
                        state->RightShiftDown = false;
                        state->MouseButtons.fill(false);
                        if (GetCapture() == window)
                        {
                            ReleaseCapture();
                        }
                    }
                }
                else if (message == WM_IME_SETCONTEXT)
                {
                    // Slate draws the preedit. Leave native candidate and mode UI available.
                    return DefWindowProcW(window, message, wParam, lParam & ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW));
                }
                else if (message == WM_IME_STARTCOMPOSITION)
                {
                    state->IsComposing = true;
                    if (state->InputArea)
                    {
                        state->PositionIme();
                        return 0;
                    }
                }
                else if (message == WM_IME_COMPOSITION && state->InputArea)
                {
                    state->UpdateIme(lParam);
                    return 0;
                }
                else if (message == WM_IME_ENDCOMPOSITION)
                {
                    state->IsComposing = false;
                    if (state->InputArea)
                    {
                        state->Push(TextCompositionEvent{});
                        return 0;
                    }
                }
                else if (message == WM_KEYDOWN || message == WM_KEYUP ||
                    message == WM_SYSKEYDOWN || message == WM_SYSKEYUP)
                {
                    const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
                    const Key key = TranslateKey(wParam, lParam);
                    if (key != Key::Count && (!down || !state->IsComposing || !state->InputArea))
                    {
                        bool repeat = down && (lParam & (static_cast<LPARAM>(1) << 30)) != 0;
                        if (key == Key::LeftShift || key == Key::RightShift)
                        {
                            // Disambiguate VK_SHIFT's previous-state bit only while a side is held.
                            // Otherwise keep the repeat flag, including after a focus change.
                            auto& held = key == Key::LeftShift ? state->LeftShiftDown : state->RightShiftDown;
                            if (state->LeftShiftDown || state->RightShiftDown)
                            {
                                repeat = down && held;
                            }
                            if (!repeat)
                            {
                                held = down;
                            }
                        }
                        state->Push(KeyEvent
                        {
                            .KeyCode = key,
                            .IsDown = down,
                            .IsRepeat = repeat,
                            .HasShortcutModifier = (GetKeyState(VK_CONTROL) & 0x8000) != 0 &&
                                (GetKeyState(VK_MENU) & 0x8000) == 0,
                        });
                    }
                }
                else if (message == WM_CHAR || message == WM_IME_CHAR)
                {
                    state->PushTextUnit(static_cast<char16_t>(wParam));
                    // The Unicode window receives one UTF-16 unit per committed IME character.
                    return 0;
                }
                else if (message == WM_MOUSEMOVE)
                {
                    if (!state->MouseLookOrigin)
                    {
                        state->Push(MouseMoveEvent
                        {
                            GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam),
                        });
                    }
                }
                else if (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP ||
                    message == WM_RBUTTONDOWN || message == WM_RBUTTONUP ||
                    message == WM_MBUTTONDOWN || message == WM_MBUTTONUP ||
                    message == WM_XBUTTONDOWN || message == WM_XBUTTONUP)
                {
                    const bool down = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN ||
                        message == WM_MBUTTONDOWN || message == WM_XBUTTONDOWN;
                    MouseButton button = MouseButton::Middle;
                    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP)
                    {
                        button = MouseButton::Left;
                    }
                    else if (message == WM_RBUTTONDOWN || message == WM_RBUTTONUP)
                    {
                        button = MouseButton::Right;
                    }
                    else if (message == WM_XBUTTONDOWN || message == WM_XBUTTONUP)
                    {
                        button = GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? MouseButton::X1 : MouseButton::X2;
                    }

                    state->MouseButtons[static_cast<std::size_t>(button)] = down;
                    if (button == MouseButton::Right && down)
                    {
                        state->RightButtonPosition = POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                        ClientToScreen(window, &state->RightButtonPosition);
                    }
                    if (down && GetCapture() != window)
                    {
                        SetCapture(window);
                    }

                    state->Push(MouseButtonEvent
                    {
                        button, down, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam),
                    });
                    if (!down && !state->MouseLookOwnsCapture && GetCapture() == window &&
                        std::none_of(state->MouseButtons.begin(), state->MouseButtons.end(), [](bool value)
                        {
                            return value;
                        }))
                    {
                        ReleaseCapture();
                    }
                }
                else if (message == WM_CAPTURECHANGED)
                {
                    if (reinterpret_cast<HWND>(lParam) == window)
                    {
                        // An existing button capture can be retained for mouse look.
                        return 0;
                    }
                    const bool lostMouseLook = std::exchange(state->MouseLookOwnsCapture, false);
                    state->StopMouseLook();
                    bool notified = false;
                    for (std::size_t index = 0; index < state->MouseButtons.size(); ++index)
                    {
                        if (state->MouseButtons[index])
                        {
                            state->MouseButtons[index] = false;
                            state->Push(MouseButtonEvent
                            {
                                .Button = static_cast<MouseButton>(index),
                                .IsCanceled = true,
                            });
                            notified = true;
                        }
                    }
                    if (lostMouseLook && !notified)
                    {
                        state->Push(MouseButtonEvent
                        {
                            .Button = MouseButton::Left,
                            .IsCanceled = true,
                        });
                    }
                }
                else if (message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL)
                {
                    const float amount = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA;
                    POINT point
                    {
                        GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam),
                    };
                    MouseWheelEvent wheel
                    {
                        .Horizontal = message == WM_MOUSEHWHEEL ? amount : 0.0f,
                        .Vertical = message == WM_MOUSEWHEEL ? amount : 0.0f,
                    };
                    if (ScreenToClient(window, &point))
                    {
                        wheel.Position = MouseMoveEvent
                        {
                            point.x, point.y,
                        };
                    }
                    state->Push(wheel);
                }
                else if (message == WM_DPICHANGED)
                {
                    const auto& suggested = *reinterpret_cast<const RECT*>(lParam);
                    SetWindowPos(window, nullptr, suggested.left, suggested.top,
                        suggested.right - suggested.left, suggested.bottom - suggested.top,
                        SWP_NOZORDER | SWP_NOACTIVATE);
                    return 0;
                }
                else if (message == WM_PAINT)
                {
                    state->RedrawRequested = true;
                }
                else if (message == WM_SIZE)
                {
                    state->Push(WindowResizeEvent
                    {
                        LOWORD(lParam), HIWORD(lParam),
                    });
                }

                if (message == WM_ERASEBKGND)
                {
                    return 1;
                }

                if (message == WM_CLOSE)
                {
                    state->Push(WindowCloseEvent());
                    state->IsClosing = true;
                    return 0;
                }

                if (message == WM_NCDESTROY)
                {
                    if (!state->IsClosing)
                    {
                        state->Push(WindowCloseEvent());
                    }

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

        if (!SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        {
            ThrowWindowsError("SetThreadDpiAwarenessContext");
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
        const auto position = desc.Placement ? std::optional(desc.Placement->Normal.Position) : desc.Position;
        int width = desc.Placement ? static_cast<int>(desc.Placement->Normal.Width) : rectangle.right - rectangle.left;
        int height = desc.Placement ? static_cast<int>(desc.Placement->Normal.Height) : rectangle.bottom - rectangle.top;
        int x = CW_USEDEFAULT;
        int y = CW_USEDEFAULT;
        if (position)
        {
            const POINT point{static_cast<LONG>(position->X), static_cast<LONG>(position->Y)};
            const auto display = desc.Placement ? desc.Placement->Display.value_or(*position) : *position;
            const POINT monitorPoint{static_cast<LONG>(display.X), static_cast<LONG>(display.Y)};
            MONITORINFO monitor{.cbSize = sizeof(MONITORINFO)};
            if (GetMonitorInfoW(MonitorFromPoint(monitorPoint, MONITOR_DEFAULTTONEAREST), &monitor))
            {
                const auto& work = monitor.rcWork;
                if (desc.Placement)
                {
                    width = std::min(width, static_cast<int>(work.right - work.left));
                    height = std::min(height, static_cast<int>(work.bottom - work.top));
                }
                x = std::clamp(point.x, work.left, std::max(work.left, work.right - width));
                y = std::clamp(point.y, work.top, std::max(work.top, work.bottom - height));
            }
        }
        state->WindowHandle = CreateWindowExW(0, kWindowClassName, title.c_str(), WS_OVERLAPPEDWINDOW,
            x, y, width, height,
            nullptr, nullptr, instance, state.get());
        if (state->WindowHandle == nullptr)
        {
            ThrowWindowsError("CreateWindowExW");
        }

        ShowWindow(state->WindowHandle, desc.Placement && desc.Placement->IsMaximized ? SW_SHOWMAXIMIZED : SW_SHOW);
        m_state = std::move(state);
    }

    WindowGeometry PlatformApplication::GetWindowGeometry() const noexcept
    {
        return m_state->RestoredGeometry;
    }

    std::optional<WindowPlacement> PlatformApplication::GetWindowPlacement() const noexcept
    {
        if (!m_state || !m_state->WindowHandle)
        {
            return std::nullopt;
        }
        const auto window = m_state->WindowHandle;
        WINDOWPLACEMENT placement{.length = sizeof(WINDOWPLACEMENT)};
        if (!::GetWindowPlacement(window, &placement))
        {
            return std::nullopt;
        }

        const bool minimized = IsIconic(window) != FALSE;
        const bool maximized = IsZoomed(window) != FALSE ||
            (minimized && (placement.flags & WPF_RESTORETOMAXIMIZED) != 0);
        MONITORINFO monitor{.cbSize = sizeof(MONITORINFO)};
        const bool hasDisplay = GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) != FALSE;
        auto bounds = placement.rcNormalPosition;
        if (minimized || maximized)
        {
            // Win32 reports the restore rectangle in workspace coordinates.
            if (hasDisplay)
            {
                OffsetRect(&bounds, monitor.rcWork.left - monitor.rcMonitor.left,
                    monitor.rcWork.top - monitor.rcMonitor.top);
            }
        }
        else if (!GetWindowRect(window, &bounds))
        {
            return std::nullopt;
        }
        if (bounds.right <= bounds.left || bounds.bottom <= bounds.top)
        {
            return std::nullopt;
        }
        return WindowPlacement
        {
            .Normal =
            {
                .Position = WindowPoint{static_cast<double>(bounds.left), static_cast<double>(bounds.top)},
                .Width = static_cast<uint32_t>(bounds.right - bounds.left),
                .Height = static_cast<uint32_t>(bounds.bottom - bounds.top),
            },
            .IsMaximized = maximized,
            .Display = hasDisplay ? std::optional(WindowPoint
            {
                (monitor.rcMonitor.left + monitor.rcMonitor.right) * 0.5,
                (monitor.rcMonitor.top + monitor.rcMonitor.bottom) * 0.5,
            }) : std::nullopt,
        };
    }

    WindowPoint PlatformApplication::ToScreen(WindowPoint client) const noexcept
    {
        POINT point{static_cast<LONG>(client.X), static_cast<LONG>(client.Y)};
        ::ClientToScreen(m_state->WindowHandle, &point);
        return WindowPoint{static_cast<double>(point.x), static_cast<double>(point.y)};
    }

    WindowPoint PlatformApplication::FromScreen(WindowPoint screen) const noexcept
    {
        POINT point{static_cast<LONG>(screen.X), static_cast<LONG>(screen.Y)};
        ::ScreenToClient(m_state->WindowHandle, &point);
        return WindowPoint{static_cast<double>(point.x), static_cast<double>(point.y)};
    }

    void PlatformApplication::ShowDragPreview(WindowPoint screen) const noexcept
    {
        constexpr int kWidth = 108;
        constexpr int kHeight = 26;
        constexpr int kOffset = 14;
        auto& preview = m_state->DragPreview;
        if (preview == nullptr)
        {
            preview = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                L"STATIC", L"Move tab", WS_POPUP | WS_BORDER | SS_CENTER | SS_CENTERIMAGE,
                0, 0, kWidth, kHeight, m_state->WindowHandle, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (preview == nullptr)
            {
                return;
            }
            SetLayeredWindowAttributes(preview, 0, 230, LWA_ALPHA);
            SendMessageW(preview, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), FALSE);
        }

        const POINT point{static_cast<LONG>(screen.X), static_cast<LONG>(screen.Y)};
        MONITORINFO monitor{.cbSize = sizeof(MONITORINFO)};
        const bool hasWorkArea = GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &monitor) != FALSE;
        const auto x = hasWorkArea && point.x + kOffset + kWidth > monitor.rcWork.right
            ? point.x - kOffset - kWidth : point.x + kOffset;
        const auto y = hasWorkArea && point.y + kOffset + kHeight > monitor.rcWork.bottom
            ? point.y - kOffset - kHeight : point.y + kOffset;
        SetWindowPos(preview, HWND_TOPMOST, x, y, 0, 0, SWP_NOACTIVATE | SWP_NOSIZE | SWP_SHOWWINDOW);
    }

    void PlatformApplication::HideDragPreview() const noexcept
    {
        if (m_state->DragPreview != nullptr)
        {
            ShowWindow(m_state->DragPreview, SW_HIDE);
        }
    }

    void PlatformApplication::CloseWindow() noexcept
    {
        m_state.reset();
    }

    void PlatformApplication::ActivateWindow() const noexcept
    {
        if (IsIconic(m_state->WindowHandle))
        {
            ShowWindow(m_state->WindowHandle, SW_RESTORE);
        }
        SetForegroundWindow(m_state->WindowHandle);
    }

    void PlatformApplication::SetMenuBar(std::span<const MenuBarItem> items) const
    {
        const auto menu = CreateMenu();
        if (!menu)
        {
            ThrowWindowsError("CreateMenu");
        }

        try
        {
            std::string_view current;
            HMENU submenu = nullptr;
            for (const auto& item : items)
            {
                if (item.Menu != current)
                {
                    current = item.Menu;
                    const auto title = ToWide("&" + std::string(current));
                    submenu = CreatePopupMenu();
                    if (!submenu || !AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), title.c_str()))
                    {
                        if (submenu)
                        {
                            DestroyMenu(submenu);
                        }
                        ThrowWindowsError("Create editor submenu");
                    }
                }

                const auto label = ToWide(std::string(item.Label));
                if (!AppendMenuW(submenu, MF_STRING | (item.IsEnabled ? MF_ENABLED : MF_GRAYED), item.Command, label.c_str()))
                {
                    ThrowWindowsError("AppendMenuW");
                }
            }

            if (!SetMenu(m_state->WindowHandle, menu))
            {
                ThrowWindowsError("SetMenu");
            }
        }
        catch (...)
        {
            DestroyMenu(menu);
            throw;
        }
        if (const auto previous = std::exchange(m_state->MenuBar, menu))
        {
            DestroyMenu(previous);
        }
        DrawMenuBar(m_state->WindowHandle);
    }

    void PlatformApplication::SetMenuItemEnabled(uint16_t command, bool enabled) const noexcept
    {
        if (m_state->MenuBar)
        {
            EnableMenuItem(m_state->MenuBar, command, MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
        }
    }

    uint32_t PlatformApplication::GetMenuBarHeight() const noexcept
    {
        return 0;
    }

    void PlatformApplication::SetTextInputArea(std::optional<TextInputArea> area) noexcept
    {
        if (!m_state || m_state->InputArea == area)
        {
            return;
        }

        m_state->InputArea = area;
        if (!area && m_state->IsComposing)
        {
            if (const HIMC context = ImmGetContext(m_state->WindowHandle))
            {
                ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
                ImmReleaseContext(m_state->WindowHandle, context);
            }
        }
        m_state->PositionIme();
    }

    void PlatformApplication::SetMouseCursor(MouseCursor cursor) noexcept
    {
        if (!m_state || m_state->WindowHandle == nullptr || m_state->CursorShape == cursor)
        {
            return;
        }

        m_state->CursorShape = cursor;
        switch (cursor)
        {
        case MouseCursor::Arrow: m_state->ClientCursor = LoadCursorW(nullptr, IDC_ARROW); break;
        case MouseCursor::ResizeHorizontal: m_state->ClientCursor = LoadCursorW(nullptr, IDC_SIZEWE); break;
        case MouseCursor::ResizeVertical: m_state->ClientCursor = LoadCursorW(nullptr, IDC_SIZENS); break;
        }

        const auto window = m_state->WindowHandle;
        POINT point{};
        RECT client{};
        if (GetCapture() == window ||
            (GetCursorPos(&point) && WindowFromPoint(point) == window && ScreenToClient(window, &point) &&
                GetClientRect(window, &client) && PtInRect(&client, point)))
        {
            ::SetCursor(m_state->MouseLookOrigin ? nullptr : m_state->ClientCursor);
        }
    }

    void PlatformApplication::SetMouseLook(bool enabled, std::optional<MouseMoveEvent> capturePoint) noexcept
    {
        if (!m_state || enabled == m_state->MouseLookOrigin.has_value())
        {
            return;
        }
        if (!enabled)
        {
            m_state->StopMouseLook();
            return;
        }

        const auto window = m_state->WindowHandle;
        RECT bounds{};
        if (GetFocus() != window || !GetClientRect(window, &bounds) ||
            (!capturePoint && (GetCapture() != window || !m_state->MouseButtons[static_cast<std::size_t>(MouseButton::Right)])))
        {
            return;
        }

        POINT origin = m_state->RightButtonPosition;
        if (capturePoint)
        {
            origin = POINT{capturePoint->X, capturePoint->Y};
            if (!ClientToScreen(window, &origin))
            {
                return;
            }
        }
        POINT center{bounds.right / 2, bounds.bottom / 2};
        if (ClientToScreen(window, &center) && SetCursorPos(center.x, center.y))
        {
            if (capturePoint)
            {
                if (GetCapture() != window)
                {
                    SetCapture(window);
                    if (GetCapture() != window)
                    {
                        SetCursorPos(origin.x, origin.y);
                        return;
                    }
                }
                m_state->MouseLookOwnsCapture = true;
            }
            m_state->MouseLookCenter = center;
            m_state->MouseLookOrigin = origin;
            ::SetCursor(nullptr);
        }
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
            .DpiScale = static_cast<float>(GetDpiForWindow(m_state->WindowHandle)) / USER_DEFAULT_SCREEN_DPI,
        };
    }

    std::vector<PlatformEvent> PlatformApplication::TakeEvents()
    {
        if (!m_state)
        {
            throw std::logic_error("No window exists.");
        }

        // Windows can omit the first key-up when both Shift keys are held.
        // Only repair releases for presses already delivered to this window.
        if (m_state->LeftShiftDown && !(GetKeyState(VK_LSHIFT) & 0x8000))
        {
            m_state->LeftShiftDown = false;
            m_state->Push(KeyEvent{Key::LeftShift, false});
        }
        if (m_state->RightShiftDown && !(GetKeyState(VK_RSHIFT) & 0x8000))
        {
            m_state->RightShiftDown = false;
            m_state->Push(KeyEvent{Key::RightShift, false});
        }

        if (m_state->MouseLookOrigin)
        {
            POINT point{};
            const auto center = m_state->MouseLookCenter;
            if (GetCursorPos(&point) && (point.x != center.x || point.y != center.y))
            {
                SetCursorPos(center.x, center.y);
                m_state->Push(MouseDeltaEvent
                {
                    static_cast<float>(point.x - center.x), static_cast<float>(point.y - center.y),
                });
            }
        }

        if (m_state->EventError)
        {
            std::rethrow_exception(m_state->EventError);
        }

        std::vector<PlatformEvent> result;
        result.swap(m_state->Events);
        return result;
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
                m_state->Push(WindowCloseEvent());
                m_state->IsClosing = true;
                break;
            }

            TranslateMessage(&message);
            DispatchMessageW(&message);
        }

        if (m_state->EventError)
        {
            std::rethrow_exception(m_state->EventError);
        }

        return !m_state->IsClosing;
    }

    void PlatformApplication::DispatchSentWindowMessages() noexcept
    {
        MSG message;
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }

    bool PlatformApplication::ConsumeRedrawRequest() noexcept
    {
        return m_state && std::exchange(m_state->RedrawRequested, false);
    }

    bool PlatformApplication::WaitForEvents(int timeoutMs)
    {
        if (!m_state || m_state->IsClosing)
        {
            return false;
        }

        if (!m_state->Events.empty())
        {
            return PollEvents();
        }

        MSG pending;
        if (PeekMessageW(&pending, nullptr, 0, 0, PM_NOREMOVE))
        {
            return PollEvents();
        }

        if (MsgWaitForMultipleObjectsEx(0, nullptr, timeoutMs < 0 ? INFINITE : static_cast<DWORD>(timeoutMs),
            QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_FAILED)
        {
            ThrowWindowsError("MsgWaitForMultipleObjectsEx");
        }

        return PollEvents();
    }
}
