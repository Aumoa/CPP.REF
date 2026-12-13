#include "PlatformApplication.h"
#include "LinuxMenuBar.h"

#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/extensions/Xrandr.h>
#include <cstdlib>
#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <X11/cursorfont.h>
#include <X11/Xutil.h>
#include <algorithm>
#include <string>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <clocale>
#include <poll.h>
#include <limits>
#include <stdexcept>
#include <utility>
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
        Display* Display_ = nullptr;
        Window WindowHandle = 0;
        Window DragPreview = 0;
        float DpiScale = 1;
        bool RedrawRequested = true;
        int RandrEvent = 0;

        void UpdateDpi() noexcept
        {
            const auto root = DefaultRootWindow(Display_);
            const auto resource = XInternAtom(Display_, "RESOURCE_MANAGER", False);
            Atom actualType = 0;
            int format = 0;
            unsigned long count = 0;
            unsigned long remaining = 0;
            unsigned char* data = nullptr;
            if (XGetWindowProperty(Display_, root, resource, 0, 16384, False, XA_STRING,
                &actualType, &format, &count, &remaining, &data) == Success && data != nullptr)
            {
                auto database = XrmGetStringDatabase(reinterpret_cast<const char*>(data));
                XFree(data);
                if (database != nullptr)
                {
                    char* type = nullptr;
                    XrmValue value;
                    if (XrmGetResource(database, "Xft.dpi", "Xft.Dpi", &type, &value))
                    {
                        const float dpi = std::strtof(value.addr, nullptr);
                        if (std::isfinite(dpi) && dpi >= 48 && dpi <= 768)
                        {
                            DpiScale = dpi / 96.0f;
                            XrmDestroyDatabase(database);
                            return;
                        }
                    }
                    XrmDestroyDatabase(database);
                }
            }

            DpiScale = 1;
            if (RandrEvent == 0)
            {
                return;
            }
            XWindowAttributes attributes;
            int x = 0;
            int y = 0;
            Window child = 0;
            if (!XGetWindowAttributes(Display_, WindowHandle, &attributes) ||
                !XTranslateCoordinates(Display_, WindowHandle, root, 0, 0, &x, &y, &child))
            {
                return;
            }
            int monitorCount = 0;
            auto* monitors = XRRGetMonitors(Display_, root, True, &monitorCount);
            double largestArea = -1;
            for (int index = 0; index < monitorCount; ++index)
            {
                const auto& monitor = monitors[index];
                const auto width = std::max(0, std::min(x + attributes.width, monitor.x + monitor.width) - std::max(x, monitor.x));
                const auto height = std::max(0, std::min(y + attributes.height, monitor.y + monitor.height) - std::max(y, monitor.y));
                const double area = static_cast<double>(width) * height;
                if (area > largestArea && monitor.mwidth > 0 && monitor.width > 0)
                {
                    largestArea = area;
                    const float dpi = monitor.width * 25.4f / monitor.mwidth;
                    DpiScale = std::clamp(dpi / 96.0f, 1.0f, 4.0f);
                }
            }
            if (monitors != nullptr)
            {
                XRRFreeMonitors(monitors);
            }
        }

        struct PlacementRequest
        {
            WindowPoint Target;
            WindowPoint Requested;
            std::chrono::steady_clock::time_point CheckAt;
            unsigned Corrections = 0;
        };
        std::optional<WindowPoint> InitialPosition;
        std::optional<PlacementRequest> Placement;
        bool MaximizeAfterPlacement = false;
        WindowGeometry NormalGeometry;
        Atom WindowState = 0;
        Atom MaximizedHorizontal = 0;
        Atom MaximizedVertical = 0;
        MouseCursor DesiredMouseCursor = MouseCursor::Arrow;
        Cursor HorizontalCursor = 0;
        Cursor VerticalCursor = 0;
        Cursor HiddenCursor = 0;
        Window MouseLookRoot = 0;
        int RightButtonRootX = 0;
        int RightButtonRootY = 0;
        int MouseLookOriginX = 0;
        int MouseLookOriginY = 0;
        int MouseLookCenterX = 0;
        int MouseLookCenterY = 0;
        bool MouseLookMoved = false;
        bool MouseLookOwnsGrab = false;
        Atom Protocols = 0;
        Atom DeleteWindow = 0;
        bool IsClosing = false;
        std::vector<PlatformEvent> Events;
        std::unique_ptr<LinuxMenuBar> MenuBar;
        KeyboardState Keyboard;
        XIM InputMethod = nullptr;
        XIC InputContext = nullptr;
        std::optional<TextInputArea> InputArea;

        void ApplyMouseCursor() noexcept
        {
            const auto cursor = MouseLookRoot != 0 ? HiddenCursor :
                (DesiredMouseCursor == MouseCursor::ResizeHorizontal ? HorizontalCursor :
                    DesiredMouseCursor == MouseCursor::ResizeVertical ? VerticalCursor : 0);
            XDefineCursor(Display_, WindowHandle, cursor);
            XFlush(Display_);
        }

        void StopMouseLook() noexcept
        {
            if (MouseLookRoot != 0)
            {
                XWarpPointer(Display_, 0, MouseLookRoot, 0, 0, 0, 0, MouseLookOriginX, MouseLookOriginY);
                MouseLookRoot = 0;
                MouseLookMoved = false;
                if (std::exchange(MouseLookOwnsGrab, false))
                {
                    XUngrabPointer(Display_, CurrentTime);
                }
                else if (WindowHandle != 0)
                {
                    XChangeActivePointerGrab(Display_, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                        0, CurrentTime);
                }
                if (WindowHandle != 0)
                {
                    ApplyMouseCursor();
                }
            }
        }

        bool IsMaximized() const noexcept
        {
            Atom type = 0;
            int format = 0;
            unsigned long count = 0;
            unsigned long remaining = 0;
            unsigned char* data = nullptr;
            bool horizontal = false;
            bool vertical = false;
            if (XGetWindowProperty(Display_, WindowHandle, WindowState, 0, 64, False, XA_ATOM,
                &type, &format, &count, &remaining, &data) == Success && type == XA_ATOM && format == 32)
            {
                const auto* atoms = reinterpret_cast<const Atom*>(data);
                for (unsigned long index = 0; index < count; ++index)
                {
                    horizontal |= atoms[index] == MaximizedHorizontal;
                    vertical |= atoms[index] == MaximizedVertical;
                }
            }
            if (data != nullptr)
            {
                XFree(data);
            }
            return horizontal && vertical;
        }

        void RequestPosition(WindowPoint position)
        {
            const auto x = static_cast<int>(position.X);
            const auto y = static_cast<int>(position.Y);
            XMoveWindow(Display_, WindowHandle, x, y);

            XEvent request{};
            request.xclient.type = ClientMessage;
            request.xclient.window = WindowHandle;
            request.xclient.message_type = XInternAtom(Display_, "_NET_MOVERESIZE_WINDOW", False);
            request.xclient.format = 32;
            constexpr long kHasPosition = (1L << 8) | (1L << 9);
            constexpr long kFromApplication = 1L << 12;
            request.xclient.data.l[0] = StaticGravity | kHasPosition | kFromApplication;
            request.xclient.data.l[1] = x;
            request.xclient.data.l[2] = y;
            XSendEvent(Display_, DefaultRootWindow(Display_), False,
                SubstructureNotifyMask | SubstructureRedirectMask, &request);
            XFlush(Display_);
        }

        void RequestMaximize()
        {
            XEvent request{};
            request.xclient.type = ClientMessage;
            request.xclient.window = WindowHandle;
            request.xclient.message_type = WindowState;
            request.xclient.format = 32;
            request.xclient.data.l[0] = 1; // Add the two maximize states.
            request.xclient.data.l[1] = static_cast<long>(MaximizedHorizontal);
            request.xclient.data.l[2] = static_cast<long>(MaximizedVertical);
            request.xclient.data.l[3] = 1; // Application request.
            XSendEvent(Display_, DefaultRootWindow(Display_), False,
                SubstructureNotifyMask | SubstructureRedirectMask, &request);
            XFlush(Display_);
        }

        ~State() noexcept
        {
            if (Display_ != nullptr)
            {
                StopMouseLook();
                MenuBar.reset();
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
                    XDestroyWindow(Display_, WindowHandle);
                }

                XCloseDisplay(Display_);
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

        static const bool supportsThreads = XInitThreads() != 0;
        if (!supportsThreads)
        {
            throw std::runtime_error("Cannot initialize concurrent X11 access.");
        }

        auto state = std::make_unique<State>();
        state->Display_ = XOpenDisplay(nullptr);
        if (state->Display_ == nullptr)
        {
            throw std::runtime_error("Cannot open X11 display. Check DISPLAY and WSLg/X11 availability.");
        }

        const int screen = DefaultScreen(state->Display_);
        const auto root = RootWindow(state->Display_, screen);
        int randrError = 0;
        int major = 1;
        int minor = 5;
        if (!XRRQueryExtension(state->Display_, &state->RandrEvent, &randrError) ||
            !XRRQueryVersion(state->Display_, &major, &minor) || major < 1 || (major == 1 && minor < 5))
        {
            state->RandrEvent = 0;
        }

        const auto position = desc.Placement ? std::optional(desc.Placement->Normal.Position) : desc.Position;
        int x = position ? static_cast<int>(position->X) : 100;
        int y = position ? static_cast<int>(position->Y) : 100;
        auto width = desc.Width;
        auto height = desc.Height;
        if (desc.Placement)
        {
            const auto display = desc.Placement->Display.value_or(desc.Placement->Normal.Position);
            int count = 0;
            auto* monitors = state->RandrEvent != 0 ? XRRGetMonitors(state->Display_, root, True, &count) : nullptr;
            int displayX = 0;
            int displayY = 0;
            int displayWidth = DisplayWidth(state->Display_, screen);
            int displayHeight = DisplayHeight(state->Display_, screen);
            auto distance = std::numeric_limits<double>::infinity();
            for (int index = 0; index < count; ++index)
            {
                const auto& monitor = monitors[index];
                if (monitor.width <= 0 || monitor.height <= 0)
                {
                    continue;
                }
                const double dx = display.X - std::clamp(display.X, static_cast<double>(monitor.x),
                    static_cast<double>(monitor.x + monitor.width - 1));
                const double dy = display.Y - std::clamp(display.Y, static_cast<double>(monitor.y),
                    static_cast<double>(monitor.y + monitor.height - 1));
                const auto squaredDistance = dx * dx + dy * dy;
                if (squaredDistance < distance)
                {
                    displayX = monitor.x;
                    displayY = monitor.y;
                    displayWidth = monitor.width;
                    displayHeight = monitor.height;
                    distance = squaredDistance;
                }
            }
            if (monitors != nullptr)
            {
                XRRFreeMonitors(monitors);
            }
            width = std::min(desc.Placement->Normal.Width, static_cast<uint32_t>(displayWidth));
            height = std::min(desc.Placement->Normal.Height, static_cast<uint32_t>(displayHeight));
            x = std::clamp(x, displayX, displayX + displayWidth - static_cast<int>(width));
            y = std::clamp(y, displayY, displayY + displayHeight - static_cast<int>(height));
        }

        state->NormalGeometry = WindowGeometry
        {
            .Position = WindowPoint{static_cast<double>(x), static_cast<double>(y)},
            .Width = width,
            .Height = height,
        };
        state->WindowHandle = XCreateSimpleWindow(state->Display_, root,
            x, y, width, height, 0, 0, WhitePixel(state->Display_, screen));
        if (state->WindowHandle == 0)
        {
            throw std::runtime_error("XCreateSimpleWindow failed.");
        }

        state->Protocols = XInternAtom(state->Display_, "WM_PROTOCOLS", False);
        state->DeleteWindow = XInternAtom(state->Display_, "WM_DELETE_WINDOW", False);
        if (XSetWMProtocols(state->Display_, state->WindowHandle, &state->DeleteWindow, 1) == 0)
        {
            throw std::runtime_error("XSetWMProtocols failed.");
        }

        std::setlocale(LC_CTYPE, "");
        XSetLocaleModifiers("");
        state->InputMethod = XOpenIM(state->Display_, nullptr, nullptr, nullptr);
        if (state->InputMethod != nullptr)
        {
            state->InputContext = XCreateIC(state->InputMethod,
                XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                XNClientWindow, state->WindowHandle, XNFocusWindow, state->WindowHandle, nullptr);
        }

        Bool detectableRepeat = False;
        XkbSetDetectableAutoRepeat(state->Display_, True, &detectableRepeat);
        long inputMask = 0;
        if (state->InputContext != nullptr)
        {
            XGetICValues(state->InputContext, XNFilterEvents, &inputMask, nullptr);
        }
        XSelectInput(state->Display_, state->WindowHandle,
            inputMask | StructureNotifyMask | ExposureMask | KeyPressMask | KeyReleaseMask | FocusChangeMask |
            PointerMotionMask | ButtonPressMask | ButtonReleaseMask | PropertyChangeMask);
        XrmInitialize();
        if (state->RandrEvent != 0)
        {
            XRRSelectInput(state->Display_, root,
                RRScreenChangeNotifyMask | RRCrtcChangeNotifyMask | RROutputChangeNotifyMask);
        }
        XSelectInput(state->Display_, root, PropertyChangeMask);
        state->UpdateDpi();
        XStoreName(state->Display_, state->WindowHandle, desc.Title.c_str());
        const Atom utf8 = XInternAtom(state->Display_, "UTF8_STRING", False);
        const Atom name = XInternAtom(state->Display_, "_NET_WM_NAME", False);
        XChangeProperty(state->Display_, state->WindowHandle, name, utf8, 8, PropModeReplace,
            reinterpret_cast<const unsigned char*>(desc.Title.data()), static_cast<int>(desc.Title.size()));
        const auto processId = static_cast<unsigned long>(getpid());
        const Atom pid = XInternAtom(state->Display_, "_NET_WM_PID", False);
        XChangeProperty(state->Display_, state->WindowHandle, pid, XA_CARDINAL, 32, PropModeReplace,
            reinterpret_cast<const unsigned char*>(&processId), 1);
        state->WindowState = XInternAtom(state->Display_, "_NET_WM_STATE", False);
        state->MaximizedHorizontal = XInternAtom(state->Display_, "_NET_WM_STATE_MAXIMIZED_HORZ", False);
        state->MaximizedVertical = XInternAtom(state->Display_, "_NET_WM_STATE_MAXIMIZED_VERT", False);
        state->MaximizeAfterPlacement = desc.Placement && desc.Placement->IsMaximized;
        if (position)
        {
            XSizeHints hints{};
            hints.flags = USPosition | PWinGravity;
            hints.win_gravity = StaticGravity;
            hints.x = x;
            hints.y = y;
            XSetWMNormalHints(state->Display_, state->WindowHandle, &hints);
            state->InitialPosition = state->NormalGeometry.Position;
        }
        XMapWindow(state->Display_, state->WindowHandle);
        XFlush(state->Display_);
        m_state = std::move(state);
    }

    WindowGeometry PlatformApplication::GetWindowGeometry() const noexcept
    {
        XWindowAttributes attributes{};
        if (XGetWindowAttributes(m_state->Display_, m_state->WindowHandle, &attributes) == 0)
        {
            return {};
        }

        return WindowGeometry
        {
            .Position = ToScreen(WindowPoint()),
            .Width = static_cast<uint32_t>(attributes.width),
            .Height = static_cast<uint32_t>(attributes.height),
        };
    }

    std::optional<WindowPlacement> PlatformApplication::GetWindowPlacement() const noexcept
    {
        if (!m_state || m_state->WindowHandle == 0)
        {
            return std::nullopt;
        }
        const bool maximized = m_state->IsMaximized();
        XWindowAttributes attributes{};
        if (XGetWindowAttributes(m_state->Display_, m_state->WindowHandle, &attributes))
        {
            const auto position = ToScreen(WindowPoint());
            return WindowPlacement
            {
                .Normal = !maximized && attributes.map_state == IsViewable ? WindowGeometry
                {
                    .Position = position,
                    .Width = static_cast<uint32_t>(attributes.width),
                    .Height = static_cast<uint32_t>(attributes.height),
                } : m_state->NormalGeometry,
                .IsMaximized = maximized,
                .Display = WindowPoint{position.X + attributes.width * 0.5, position.Y + attributes.height * 0.5},
            };
        }
        return WindowPlacement{.Normal = m_state->NormalGeometry, .IsMaximized = maximized};
    }

    WindowPoint PlatformApplication::ToScreen(WindowPoint client) const noexcept
    {
        int x = 0;
        int y = 0;
        Window unused = 0;
        XTranslateCoordinates(m_state->Display_, m_state->WindowHandle, DefaultRootWindow(m_state->Display_),
            static_cast<int>(client.X), static_cast<int>(client.Y), &x, &y, &unused);
        return WindowPoint{static_cast<double>(x), static_cast<double>(y)};
    }

    WindowPoint PlatformApplication::FromScreen(WindowPoint screen) const noexcept
    {
        int x = 0;
        int y = 0;
        Window unused = 0;
        XTranslateCoordinates(m_state->Display_, DefaultRootWindow(m_state->Display_), m_state->WindowHandle,
            static_cast<int>(screen.X), static_cast<int>(screen.Y), &x, &y, &unused);
        return WindowPoint{static_cast<double>(x), static_cast<double>(y)};
    }

    void PlatformApplication::ShowDragPreview(WindowPoint screen) const noexcept
    {
        constexpr int kWidth = 108;
        constexpr int kHeight = 26;
        constexpr int kOffset = 14;
        constexpr char kTitle[] = "Move tab";
        auto* display = m_state->Display_;
        const auto screenIndex = DefaultScreen(display);
        auto& preview = m_state->DragPreview;
        if (preview == 0)
        {
            XSetWindowAttributes attributes
            {
            };
            attributes.background_pixel = WhitePixel(display, screenIndex);
            attributes.border_pixel = BlackPixel(display, screenIndex);
            attributes.override_redirect = True;
            preview = XCreateWindow(display, DefaultRootWindow(display), 0, 0, kWidth, kHeight, 1,
                CopyFromParent, InputOutput, nullptr, CWBackPixel | CWBorderPixel | CWOverrideRedirect, &attributes);
            if (preview == 0)
            {
                return;
            }
            const auto utf8 = XInternAtom(display, "UTF8_STRING", False);
            XChangeProperty(display, preview, XInternAtom(display, "_NET_WM_NAME", False), utf8, 8, PropModeReplace,
                reinterpret_cast<const unsigned char*>(kTitle), sizeof(kTitle) - 1);
            const auto pid = static_cast<unsigned long>(getpid());
            XChangeProperty(display, preview, XInternAtom(display, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace,
                reinterpret_cast<const unsigned char*>(&pid), 1);
        }

        const auto pointerX = static_cast<int>(screen.X);
        const auto pointerY = static_cast<int>(screen.Y);
        const auto x = pointerX + kOffset + kWidth > DisplayWidth(display, screenIndex)
            ? pointerX - kOffset - kWidth : pointerX + kOffset;
        const auto y = pointerY + kOffset + kHeight > DisplayHeight(display, screenIndex)
            ? pointerY - kOffset - kHeight : pointerY + kOffset;
        XMoveWindow(display, preview, x, y);
        XMapRaised(display, preview);
        XDrawString(display, preview, DefaultGC(display, screenIndex), 28, 17, kTitle, sizeof(kTitle) - 1);
        XFlush(display);
    }

    void PlatformApplication::HideDragPreview() const noexcept
    {
        if (m_state->DragPreview != 0)
        {
            XUnmapWindow(m_state->Display_, m_state->DragPreview);
            XFlush(m_state->Display_);
        }
    }

    void PlatformApplication::CloseWindow() noexcept
    {
        m_state.reset();
    }

    void PlatformApplication::ActivateWindow() const noexcept
    {
        const auto display = m_state->Display_;
        const auto window = m_state->WindowHandle;
        XEvent request{};
        request.xclient.type = ClientMessage;
        request.xclient.window = window;
        request.xclient.message_type = XInternAtom(display, "_NET_ACTIVE_WINDOW", False);
        request.xclient.format = 32;
        request.xclient.data.l[0] = 1;
        XSendEvent(display, DefaultRootWindow(display), False,
            SubstructureNotifyMask | SubstructureRedirectMask, &request);
        XMapRaised(display, window);
        XFlush(display);
    }

    void PlatformApplication::SetMenuBar(std::span<const MenuBarItem> items) const
    {
        m_state->MenuBar = std::make_unique<LinuxMenuBar>(m_state->Display_, m_state->WindowHandle,
            items, m_state->Events);
    }

    void PlatformApplication::SetMenuItemEnabled(uint16_t command, bool enabled) const noexcept
    {
        if (m_state->MenuBar)
        {
            m_state->MenuBar->SetEnabled(command, enabled);
        }
    }

    uint32_t PlatformApplication::GetMenuBarHeight() const noexcept
    {
        return m_state && m_state->MenuBar ? m_state->MenuBar->GetHeight() : 0;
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

        auto* display = m_state->Display_;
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

    void PlatformApplication::SetMouseLook(bool enabled, std::optional<MouseMoveEvent> capturePoint) noexcept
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

        auto* display = state.Display_;
        const auto window = state.WindowHandle;
        Window root, child;
        int rootX, rootY, x, y;
        unsigned int buttons;
        XWindowAttributes bounds;
        if (!XGetWindowAttributes(display, window, &bounds) ||
            !XQueryPointer(display, window, &root, &child, &rootX, &rootY, &x, &y, &buttons) ||
            (!capturePoint && (buttons & Button3Mask) == 0))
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

        constexpr auto kPointerEvents = ButtonPressMask | ButtonReleaseMask | PointerMotionMask;
        int originX = state.RightButtonRootX;
        int originY = state.RightButtonRootY;
        if (capturePoint)
        {
            Window focused, translated;
            int revert;
            XGetInputFocus(display, &focused, &revert);
            if (focused != window || !XTranslateCoordinates(display, window, root, capturePoint->X, capturePoint->Y,
                &originX, &originY, &translated) ||
                XGrabPointer(display, window, False, kPointerEvents, GrabModeAsync, GrabModeAsync,
                    window, state.HiddenCursor, CurrentTime) != GrabSuccess)
            {
                return;
            }
            state.MouseLookOwnsGrab = true;
        }
        else
        {
            XChangeActivePointerGrab(display, kPointerEvents, state.HiddenCursor, CurrentTime);
        }
        state.MouseLookRoot = root;
        state.MouseLookOriginX = originX;
        state.MouseLookOriginY = originY;
        state.MouseLookCenterX = bounds.width / 2;
        state.MouseLookCenterY = bounds.height / 2;
        XWarpPointer(display, 0, window, 0, 0, 0, 0, state.MouseLookCenterX, state.MouseLookCenterY);
        state.ApplyMouseCursor();
    }

    WindowSurface PlatformApplication::GetWindowSurface() const
    {
        if (!m_state || m_state->WindowHandle == 0)
        {
            throw std::logic_error("No window exists.");
        }

        XWindowAttributes attributes;
        if (XGetWindowAttributes(m_state->Display_, m_state->WindowHandle, &attributes) == 0)
        {
            throw std::runtime_error("XGetWindowAttributes failed.");
        }

        const bool visible = attributes.map_state == IsViewable;
        return WindowSurface
        {
            .System = WindowSystem::Xlib,
            .DisplayHandle = m_state->Display_,
            .WindowHandle = static_cast<uintptr_t>(m_state->WindowHandle),
            .Width = visible ? static_cast<uint32_t>(attributes.width) : 0,
            .Height = visible ? static_cast<uint32_t>(attributes.height) : 0,
            .DpiScale = m_state->DpiScale,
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
            if (XQueryPointer(state.Display_, state.WindowHandle, &root, &child, &rootX, &rootY, &x, &y, &buttons) &&
                (x != state.MouseLookCenterX || y != state.MouseLookCenterY))
            {
                XWarpPointer(state.Display_, 0, state.WindowHandle, 0, 0, 0, 0,
                    state.MouseLookCenterX, state.MouseLookCenterY);
                XFlush(state.Display_);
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

        if (m_state->MenuBar)
        {
            m_state->MenuBar->Poll();
        }
        bool placementChanged = false;
        while (XPending(m_state->Display_) > 0)
        {
            XEvent event;
            XNextEvent(m_state->Display_, &event);
            if (XFilterEvent(&event, 0) || event.xany.window != m_state->WindowHandle)
            {
                continue;
            }

            if (event.type == MapNotify && m_state->InitialPosition)
            {
                const auto position = std::exchange(m_state->InitialPosition, std::nullopt).value();
                m_state->RequestPosition(position);
                m_state->Placement = State::PlacementRequest
                {
                    .Target = position,
                    .Requested = position,
                    .CheckAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(100),
                };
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
                if (event.type == KeyRelease && XPending(m_state->Display_) > 0)
                {
                    XEvent next;
                    XPeekEvent(m_state->Display_, &next);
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
                            .Horizontal = button == 6 ? -1.0f : button == 7 ? 1.0f : 0.0f,
                            .Vertical = button == 4 ? 1.0f : button == 5 ? -1.0f : 0.0f,
                            .Position = MouseMoveEvent
                            {
                                event.xbutton.x, event.xbutton.y,
                            },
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
            else if (event.type == PropertyNotify ||
                (m_state->RandrEvent != 0 && (event.type == m_state->RandrEvent + RRScreenChangeNotify ||
                    event.type == m_state->RandrEvent + RRNotify)))
            {
                if (event.type == PropertyNotify && event.xproperty.atom == m_state->WindowState)
                {
                    placementChanged = true;
                }
                else
                {
                    m_state->UpdateDpi();
                }
            }
            else if (event.type == Expose || event.type == MapNotify)
            {
                m_state->RedrawRequested = true;
            }
            else if (event.type == ConfigureNotify)
            {
                placementChanged = true;
                m_state->UpdateDpi();
                if (m_state->MenuBar)
                {
                    m_state->MenuBar->Resize(event.xconfigure.width);
                }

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

        if (placementChanged)
        {
            if (const auto placement = GetWindowPlacement(); placement && !placement->IsMaximized &&
                placement->Normal.Width != 0 && placement->Normal.Height != 0)
            {
                m_state->NormalGeometry = placement->Normal;
            }
        }

        const auto now = std::chrono::steady_clock::now();
        if (m_state->Placement && !m_state->IsClosing && now >= m_state->Placement->CheckAt)
        {
            auto& placement = *m_state->Placement;
            const auto actual = ToScreen(WindowPoint());
            const auto dx = placement.Target.X - actual.X;
            const auto dy = placement.Target.Y - actual.Y;
            const auto difference = std::max(std::abs(dx), std::abs(dy));
            // Some XWayland managers apply their decoration offset even with StaticGravity.
            if (difference > 1 && difference <= 64 && placement.Corrections < 2)
            {
                ++placement.Corrections;
                placement.Requested.X += dx;
                placement.Requested.Y += dy;
                placement.CheckAt = now + std::chrono::milliseconds(100);
                m_state->RequestPosition(placement.Requested);
            }
            else
            {
                m_state->Placement.reset();
                // Let the WM record the corrected normal position before maximizing on that display.
                if (std::exchange(m_state->MaximizeAfterPlacement, false))
                {
                    m_state->RequestMaximize();
                }
            }
        }

        return !m_state->IsClosing;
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

        if (XPending(m_state->Display_) > 0)
        {
            return PollEvents();
        }

        pollfd descriptor
        {
            .fd = ConnectionNumber(m_state->Display_),
            .events = POLLIN,
            .revents = 0,
        };
        int result;
        do
        {
            result = poll(&descriptor, 1, timeoutMs);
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
