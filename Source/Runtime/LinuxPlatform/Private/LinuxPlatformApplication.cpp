#include "PlatformApplication.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <X11/cursorfont.h>
#include <X11/Xutil.h>
#include <string>
#include <cerrno>
#include <clocale>
#include <poll.h>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

namespace libe
{
    namespace
    {
        Key TranslateKey(KeySym symbol) noexcept
        {
            if (symbol >= XK_a && symbol <= XK_z)
            {
                return static_cast<Key>(static_cast<int>(Key::A) + symbol - XK_a);
            }

            if (symbol >= XK_A && symbol <= XK_Z)
            {
                return static_cast<Key>(static_cast<int>(Key::A) + symbol - XK_A);
            }

            if (symbol >= XK_0 && symbol <= XK_9)
            {
                return static_cast<Key>(static_cast<int>(Key::Digit0) + symbol - XK_0);
            }

            if (symbol >= XK_F1 && symbol <= XK_F12)
            {
                return static_cast<Key>(static_cast<int>(Key::F1) + symbol - XK_F1);
            }

            switch (symbol)
            {
            case XK_minus:
                return Key::Minus;
            case XK_equal:
                return Key::Equals;
            case XK_bracketleft:
                return Key::LeftBracket;
            case XK_bracketright:
                return Key::RightBracket;
            case XK_backslash:
                return Key::Backslash;
            case XK_semicolon:
                return Key::Semicolon;
            case XK_apostrophe:
                return Key::Apostrophe;
            case XK_comma:
                return Key::Comma;
            case XK_period:
                return Key::Period;
            case XK_slash:
                return Key::Slash;
            case XK_grave:
                return Key::Grave;
            case XK_Left:
                return Key::Left;
            case XK_Right:
                return Key::Right;
            case XK_Up:
                return Key::Up;
            case XK_Down:
                return Key::Down;
            case XK_space:
                return Key::Space;
            case XK_Return:
                return Key::Enter;
            case XK_Escape:
                return Key::Escape;
            case XK_ISO_Left_Tab:
            case XK_Tab:
                return Key::Tab;
            case XK_BackSpace:
                return Key::Backspace;
            case XK_Delete:
                return Key::Delete;
            case XK_Home:
                return Key::Home;
            case XK_End:
                return Key::End;
            case XK_Page_Up:
                return Key::PageUp;
            case XK_Page_Down:
                return Key::PageDown;
            case XK_Insert:
                return Key::Insert;
            case XK_Shift_L:
                return Key::LeftShift;
            case XK_Shift_R:
                return Key::RightShift;
            case XK_Control_L:
                return Key::LeftControl;
            case XK_Control_R:
                return Key::RightControl;
            case XK_Alt_L:
                return Key::LeftAlt;
            case XK_Alt_R:
                return Key::RightAlt;
            default:
                return Key::Count;
            }
        }

        void AppendUtf8(std::vector<PlatformEvent>& events, const char* text, int length)
        {
            for (int index = 0; index < length;)
            {
                const auto first = static_cast<unsigned char>(text[index++]);
                char32_t value = first;
                int remaining = 0;
                if ((first & 0xe0) == 0xc0)
                {
                    value = first & 0x1f;
                    remaining = 1;
                }
                else if ((first & 0xf0) == 0xe0)
                {
                    value = first & 0x0f;
                    remaining = 2;
                }
                else if ((first & 0xf8) == 0xf0)
                {
                    value = first & 0x07;
                    remaining = 3;
                }
                else if (first >= 0x80)
                {
                    continue;
                }

                if (index + remaining > length)
                {
                    break;
                }

                const int count = remaining;
                bool valid = true;
                while (remaining-- > 0)
                {
                    const auto next = static_cast<unsigned char>(text[index++]);
                    valid &= (next & 0xc0) == 0x80;
                    value = (value << 6) | (next & 0x3f);
                }

                if (valid && value >= 0x20 && value != 0x7f && value <= 0x10ffff &&
                    !(value >= 0xd800 && value <= 0xdfff) &&
                    (count == 0 || value >= (count == 1 ? 0x80 : count == 2 ? 0x800 : 0x10000)))
                {
                    events.emplace_back(TextInputEvent
                    {
                        value,
                    });
                }
            }
        }
    }

    struct PlatformApplication::State
    {
        Display* DisplayHandle = nullptr;
        Window WindowHandle = 0;
        MouseCursor DesiredMouseCursor = MouseCursor::Arrow;
        Cursor HorizontalCursor = 0;
        Cursor VerticalCursor = 0;
        Cursor HiddenCursor = 0;
        Window MouseLookRoot = 0;
        int RightButtonRootX = 0;
        int RightButtonRootY = 0;
        int MouseLookCenterX = 0;
        int MouseLookCenterY = 0;
        bool MouseLookMoved = false;
        Atom Protocols = 0;
        Atom DeleteWindow = 0;
        bool IsClosing = false;
        std::vector<PlatformEvent> Events;
        KeyboardState Keyboard;
        XIM InputMethod = nullptr;
        XIC InputContext = nullptr;
        std::optional<TextInputArea> InputArea;

        void ApplyMouseCursor() noexcept
        {
            const auto cursor = MouseLookRoot != 0 ? HiddenCursor :
                (DesiredMouseCursor == MouseCursor::ResizeHorizontal ? HorizontalCursor :
                    DesiredMouseCursor == MouseCursor::ResizeVertical ? VerticalCursor : 0);
            XDefineCursor(DisplayHandle, WindowHandle, cursor);
            XFlush(DisplayHandle);
        }

        void StopMouseLook() noexcept
        {
            if (MouseLookRoot != 0)
            {
                XWarpPointer(DisplayHandle, 0, MouseLookRoot, 0, 0, 0, 0, RightButtonRootX, RightButtonRootY);
                MouseLookRoot = 0;
                MouseLookMoved = false;
                if (WindowHandle != 0)
                {
                    XChangeActivePointerGrab(DisplayHandle, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                        0, CurrentTime);
                    ApplyMouseCursor();
                }
            }
        }

        ~State() noexcept
        {
            if (DisplayHandle != nullptr)
            {
                StopMouseLook();
                if (InputContext != nullptr)
                {
                    XDestroyIC(InputContext);
                }

                if (InputMethod != nullptr)
                {
                    XCloseIM(InputMethod);
                }

                if (WindowHandle != 0)
                {
                    XDestroyWindow(DisplayHandle, WindowHandle);
                }

                XCloseDisplay(DisplayHandle);
            }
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
            desc.Title.empty() || desc.Title.size() > static_cast<size_t>(std::numeric_limits<int>::max()) ||
            desc.Title.find('\0') != std::string::npos)
        {
            throw std::invalid_argument("Invalid window description.");
        }

        auto state = std::make_unique<State>();
        state->DisplayHandle = XOpenDisplay(nullptr);
        if (state->DisplayHandle == nullptr)
        {
            throw std::runtime_error("Cannot open X11 display. Check DISPLAY and WSLg/X11 availability.");
        }

        const int screen = DefaultScreen(state->DisplayHandle);
        state->WindowHandle = XCreateSimpleWindow(state->DisplayHandle, RootWindow(state->DisplayHandle, screen),
            100, 100, desc.Width, desc.Height, 0, 0, WhitePixel(state->DisplayHandle, screen));
        if (state->WindowHandle == 0)
        {
            throw std::runtime_error("XCreateSimpleWindow failed.");
        }

        state->Protocols = XInternAtom(state->DisplayHandle, "WM_PROTOCOLS", False);
        state->DeleteWindow = XInternAtom(state->DisplayHandle, "WM_DELETE_WINDOW", False);
        if (XSetWMProtocols(state->DisplayHandle, state->WindowHandle, &state->DeleteWindow, 1) == 0)
        {
            throw std::runtime_error("XSetWMProtocols failed.");
        }

        std::setlocale(LC_CTYPE, "");
        XSetLocaleModifiers("");
        state->InputMethod = XOpenIM(state->DisplayHandle, nullptr, nullptr, nullptr);
        if (state->InputMethod != nullptr)
        {
            state->InputContext = XCreateIC(state->InputMethod,
                XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                XNClientWindow, state->WindowHandle, XNFocusWindow, state->WindowHandle, nullptr);
        }

        Bool detectableRepeat = False;
        XkbSetDetectableAutoRepeat(state->DisplayHandle, True, &detectableRepeat);
        long inputMask = 0;
        if (state->InputContext != nullptr)
        {
            XGetICValues(state->InputContext, XNFilterEvents, &inputMask, nullptr);
        }
        XSelectInput(state->DisplayHandle, state->WindowHandle,
            inputMask | StructureNotifyMask | ExposureMask | KeyPressMask | KeyReleaseMask | FocusChangeMask |
            PointerMotionMask | ButtonPressMask | ButtonReleaseMask);
        XStoreName(state->DisplayHandle, state->WindowHandle, desc.Title.c_str());
        const Atom utf8 = XInternAtom(state->DisplayHandle, "UTF8_STRING", False);
        const Atom name = XInternAtom(state->DisplayHandle, "_NET_WM_NAME", False);
        XChangeProperty(state->DisplayHandle, state->WindowHandle, name, utf8, 8, PropModeReplace,
            reinterpret_cast<const unsigned char*>(desc.Title.data()), static_cast<int>(desc.Title.size()));
        const auto processId = static_cast<unsigned long>(getpid());
        const Atom pid = XInternAtom(state->DisplayHandle, "_NET_WM_PID", False);
        XChangeProperty(state->DisplayHandle, state->WindowHandle, pid, XA_CARDINAL, 32, PropModeReplace,
            reinterpret_cast<const unsigned char*>(&processId), 1);
        XMapWindow(state->DisplayHandle, state->WindowHandle);
        XFlush(state->DisplayHandle);
        m_state = std::move(state);
    }

    void PlatformApplication::CloseWindow() noexcept
    {
        m_state.reset();
    }

    void PlatformApplication::SetTextInputArea(std::optional<TextInputArea> area) noexcept
    {
        if (!m_state || m_state->InputArea == area)
        {
            return;
        }

        if (!area && m_state->InputContext != nullptr)
        {
            // Leave the XIM active for ordinary text input but discard unfinished preedit.
            if (auto* discarded = Xutf8ResetIC(m_state->InputContext))
            {
                XFree(discarded);
            }
        }
        m_state->InputArea = area;
    }

    void PlatformApplication::SetMouseCursor(MouseCursor cursor) noexcept
    {
        if (!m_state || m_state->WindowHandle == 0 || m_state->DesiredMouseCursor == cursor)
        {
            return;
        }

        auto* display = m_state->DisplayHandle;
        m_state->DesiredMouseCursor = cursor;
        if (cursor != MouseCursor::Arrow)
        {
            const bool horizontal = cursor == MouseCursor::ResizeHorizontal;
            auto& shape = horizontal ? m_state->HorizontalCursor : m_state->VerticalCursor;
            if (shape == 0)
            {
                shape = XCreateFontCursor(display, horizontal ? XC_sb_h_double_arrow : XC_sb_v_double_arrow);
            }
        }
        m_state->ApplyMouseCursor();
    }

    void PlatformApplication::SetMouseLook(bool enabled) noexcept
    {
        if (!m_state || m_state->WindowHandle == 0 || enabled == (m_state->MouseLookRoot != 0))
        {
            return;
        }
        auto& state = *m_state;
        if (!enabled)
        {
            state.StopMouseLook();
            return;
        }

        auto* display = state.DisplayHandle;
        const auto window = state.WindowHandle;
        Window root, child;
        int rootX, rootY, x, y;
        unsigned int buttons;
        XWindowAttributes bounds;
        if (!XGetWindowAttributes(display, window, &bounds) ||
            !XQueryPointer(display, window, &root, &child, &rootX, &rootY, &x, &y, &buttons) ||
            (buttons & Button3Mask) == 0)
        {
            return;
        }

        if (state.HiddenCursor == 0)
        {
            const char empty = 0;
            const auto bitmap = XCreateBitmapFromData(display, window, &empty, 1, 1);
            XColor color{};
            state.HiddenCursor = XCreatePixmapCursor(display, bitmap, bitmap, &color, &color, 0, 0);
            XFreePixmap(display, bitmap);
        }
        state.MouseLookRoot = root;
        state.MouseLookCenterX = bounds.width / 2;
        state.MouseLookCenterY = bounds.height / 2;
        XWarpPointer(display, 0, window, 0, 0, 0, 0, state.MouseLookCenterX, state.MouseLookCenterY);
        XChangeActivePointerGrab(display, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
            state.HiddenCursor, CurrentTime);
        state.ApplyMouseCursor();
    }

    WindowSurface PlatformApplication::GetWindowSurface() const
    {
        if (!m_state || m_state->WindowHandle == 0)
        {
            throw std::logic_error("No window exists.");
        }

        XWindowAttributes attributes;
        if (XGetWindowAttributes(m_state->DisplayHandle, m_state->WindowHandle, &attributes) == 0)
        {
            throw std::runtime_error("XGetWindowAttributes failed.");
        }

        const bool visible = attributes.map_state == IsViewable;
        return WindowSurface
        {
            .System = WindowSystem::Xlib,
            .DisplayHandle = m_state->DisplayHandle,
            .WindowHandle = static_cast<uintptr_t>(m_state->WindowHandle),
            .Width = visible ? static_cast<uint32_t>(attributes.width) : 0,
            .Height = visible ? static_cast<uint32_t>(attributes.height) : 0,
        };
    }

    std::vector<PlatformEvent> PlatformApplication::TakeEvents()
    {
        if (!m_state)
        {
            throw std::logic_error("No window exists.");
        }

        auto& state = *m_state;
        if (state.MouseLookMoved)
        {
            state.MouseLookMoved = false;
            Window root, child;
            int rootX, rootY, x, y;
            unsigned int buttons;
            if (XQueryPointer(state.DisplayHandle, state.WindowHandle, &root, &child, &rootX, &rootY, &x, &y, &buttons) &&
                (x != state.MouseLookCenterX || y != state.MouseLookCenterY))
            {
                XWarpPointer(state.DisplayHandle, 0, state.WindowHandle, 0, 0, 0, 0,
                    state.MouseLookCenterX, state.MouseLookCenterY);
                XFlush(state.DisplayHandle);
                state.Events.emplace_back(MouseDeltaEvent
                {
                    static_cast<float>(x - state.MouseLookCenterX), static_cast<float>(y - state.MouseLookCenterY),
                });
            }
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

        while (XPending(m_state->DisplayHandle) > 0)
        {
            XEvent event;
            XNextEvent(m_state->DisplayHandle, &event);
            if (XFilterEvent(&event, 0) || event.xany.window != m_state->WindowHandle)
            {
                continue;
            }

            if (event.type == FocusIn || event.type == FocusOut)
            {
                const bool focused = event.type == FocusIn;
                m_state->Events.emplace_back(FocusEvent
                {
                    focused,
                });
                if (!focused)
                {
                    m_state->StopMouseLook();
                    m_state->Keyboard.Clear();
                }

                if (m_state->InputContext != nullptr)
                {
                    if (focused)
                    {
                        XSetICFocus(m_state->InputContext);
                    }
                    else
                    {
                        XUnsetICFocus(m_state->InputContext);
                    }
                }
            }
            else if (event.type == KeyPress || event.type == KeyRelease)
            {
                if (event.type == KeyRelease && XPending(m_state->DisplayHandle) > 0)
                {
                    XEvent next;
                    XPeekEvent(m_state->DisplayHandle, &next);
                    if (next.type == KeyPress && next.xkey.window == event.xkey.window &&
                        next.xkey.keycode == event.xkey.keycode && next.xkey.time == event.xkey.time)
                    {
                        continue;
                    }
                }

                const bool down = event.type == KeyPress;
                bool inputMethodHandledKey = false;
                if (down)
                {
                    if (m_state->InputContext != nullptr)
                    {
                        char buffer[128];
                        Status status;
                        KeySym symbol;
                        int length = Xutf8LookupString(m_state->InputContext, &event.xkey,
                            buffer, sizeof(buffer), &symbol, &status);
                        if (status == XBufferOverflow)
                        {
                            std::string text(static_cast<std::size_t>(length), '\0');
                            length = Xutf8LookupString(m_state->InputContext, &event.xkey,
                                text.data(), length, &symbol, &status);
                            if (status == XLookupChars || status == XLookupBoth)
                            {
                                AppendUtf8(m_state->Events, text.data(), length);
                            }
                        }
                        else if (status == XLookupChars || status == XLookupBoth)
                        {
                            AppendUtf8(m_state->Events, buffer, length);
                        }
                        inputMethodHandledKey = status == XLookupChars;
                    }
                    else
                    {
                        char buffer[32];
                        const int length = XLookupString(&event.xkey, buffer, sizeof(buffer), nullptr, nullptr);
                        AppendUtf8(m_state->Events, buffer, length);
                    }
                }

                const Key key = TranslateKey(XLookupKeysym(&event.xkey, 0));
                if (key != Key::Count && !inputMethodHandledKey)
                {
                    const bool repeat = down && m_state->Keyboard.IsDown(key);
                    m_state->Keyboard.SetDown(key, down);
                    m_state->Events.emplace_back(KeyEvent
                    {
                        .KeyCode = key,
                        .IsDown = down,
                        .IsRepeat = repeat,
                        .HasShortcutModifier = (event.xkey.state & ControlMask) != 0 &&
                            (event.xkey.state & Mod1Mask) == 0,
                    });
                }
            }
            else if (event.type == MotionNotify)
            {
                if (m_state->MouseLookRoot != 0)
                {
                    m_state->MouseLookMoved = true;
                }
                else
                {
                    m_state->Events.emplace_back(MouseMoveEvent
                    {
                        event.xmotion.x, event.xmotion.y,
                    });
                }
            }
            else if (event.type == ButtonPress || event.type == ButtonRelease)
            {
                const bool down = event.type == ButtonPress;
                if (event.xbutton.button >= 4 && event.xbutton.button <= 7)
                {
                    if (down)
                    {
                        const auto button = event.xbutton.button;
                        m_state->Events.emplace_back(MouseWheelEvent
                        {
                            button == 6 ? -1.0f : button == 7 ? 1.0f : 0.0f,
                            button == 4 ? 1.0f : button == 5 ? -1.0f : 0.0f,
                        });
                    }
                }
                else
                {
                    MouseButton button = MouseButton::Count;
                    switch (event.xbutton.button)
                    {
                    case 1:
                        button = MouseButton::Left;
                        break;
                    case 2:
                        button = MouseButton::Middle;
                        break;
                    case 3:
                        button = MouseButton::Right;
                        break;
                    case 8:
                        button = MouseButton::X1;
                        break;
                    case 9:
                        button = MouseButton::X2;
                        break;
                    }

                    if (button != MouseButton::Count)
                    {
                        if (button == MouseButton::Right && down)
                        {
                            m_state->RightButtonRootX = event.xbutton.x_root;
                            m_state->RightButtonRootY = event.xbutton.y_root;
                        }
                        m_state->Events.emplace_back(MouseButtonEvent
                        {
                            button, down, event.xbutton.x, event.xbutton.y,
                        });
                    }
                }
            }
            else if (event.type == ConfigureNotify)
            {
                m_state->Events.emplace_back(WindowResizeEvent
                {
                    static_cast<uint32_t>(event.xconfigure.width), static_cast<uint32_t>(event.xconfigure.height),
                });
            }
            else if (event.type == ClientMessage && event.xclient.message_type == m_state->Protocols &&
                event.xclient.format == 32 && static_cast<Atom>(event.xclient.data.l[0]) == m_state->DeleteWindow)
            {
                m_state->Events.emplace_back(WindowCloseEvent());
                m_state->IsClosing = true;
            }
            else if (event.type == DestroyNotify)
            {
                if (!m_state->IsClosing)
                {
                    m_state->Events.emplace_back(WindowCloseEvent());
                }

                m_state->WindowHandle = 0;
                m_state->StopMouseLook();
                m_state->IsClosing = true;
            }
        }

        return !m_state->IsClosing;
    }

    bool PlatformApplication::WaitForEvents()
    {
        if (!m_state || m_state->IsClosing)
        {
            return false;
        }

        if (XPending(m_state->DisplayHandle) > 0)
        {
            return PollEvents();
        }

        pollfd descriptor
        {
            .fd = ConnectionNumber(m_state->DisplayHandle),
            .events = POLLIN,
            .revents = 0,
        };
        int result;
        do
        {
            result = poll(&descriptor, 1, -1);
        }
        while (result < 0 && errno == EINTR);

        if (result < 0)
        {
            throw std::system_error(errno, std::generic_category(), "poll(X11)");
        }

        if ((descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0)
        {
            throw std::runtime_error("X11 display connection failed.");
        }

        return PollEvents();
    }
}
