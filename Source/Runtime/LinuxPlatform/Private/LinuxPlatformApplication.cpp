#include <PlatformApplication.h>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <cerrno>
#include <poll.h>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

namespace libe
{
    struct PlatformApplication::State
    {
        Display* DisplayHandle = nullptr;
        Window WindowHandle = 0;
        Atom Protocols = 0;
        Atom DeleteWindow = 0;
        bool IsClosing = false;

        ~State() noexcept
        {
            if (DisplayHandle != nullptr)
            {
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

        XSelectInput(state->DisplayHandle, state->WindowHandle, StructureNotifyMask | ExposureMask);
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
            if (event.xany.window != m_state->WindowHandle)
            {
                continue;
            }

            if (event.type == ClientMessage && event.xclient.message_type == m_state->Protocols &&
                event.xclient.format == 32 && static_cast<Atom>(event.xclient.data.l[0]) == m_state->DeleteWindow)
            {
                m_state->IsClosing = true;
            }
            else if (event.type == DestroyNotify)
            {
                m_state->WindowHandle = 0;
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
