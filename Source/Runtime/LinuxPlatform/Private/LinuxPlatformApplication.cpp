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
        Display* m_display = nullptr;
        Window m_window = 0;
        Atom m_protocols = 0;
        Atom m_deleteWindow = 0;
        bool m_isClosing = false;

        ~State() noexcept
        {
            if (m_display != nullptr)
            {
                if (m_window != 0)
                {
                    XDestroyWindow(m_display, m_window);
                }

                XCloseDisplay(m_display);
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

        if (desc.m_width == 0 || desc.m_height == 0 || desc.m_width > 16384 || desc.m_height > 16384 ||
            desc.m_title.empty() || desc.m_title.size() > static_cast<size_t>(std::numeric_limits<int>::max()) ||
            desc.m_title.find('\0') != std::string::npos)
        {
            throw std::invalid_argument("Invalid window description.");
        }

        auto state = std::make_unique<State>();
        state->m_display = XOpenDisplay(nullptr);
        if (state->m_display == nullptr)
        {
            throw std::runtime_error("Cannot open X11 display. Check DISPLAY and WSLg/X11 availability.");
        }

        const int screen = DefaultScreen(state->m_display);
        state->m_window = XCreateSimpleWindow(state->m_display, RootWindow(state->m_display, screen),
            100, 100, desc.m_width, desc.m_height, 0, 0, WhitePixel(state->m_display, screen));
        if (state->m_window == 0)
        {
            throw std::runtime_error("XCreateSimpleWindow failed.");
        }

        state->m_protocols = XInternAtom(state->m_display, "WM_PROTOCOLS", False);
        state->m_deleteWindow = XInternAtom(state->m_display, "WM_DELETE_WINDOW", False);
        if (XSetWMProtocols(state->m_display, state->m_window, &state->m_deleteWindow, 1) == 0)
        {
            throw std::runtime_error("XSetWMProtocols failed.");
        }

        XSelectInput(state->m_display, state->m_window, StructureNotifyMask | ExposureMask);
        XStoreName(state->m_display, state->m_window, desc.m_title.c_str());
        const Atom utf8 = XInternAtom(state->m_display, "UTF8_STRING", False);
        const Atom name = XInternAtom(state->m_display, "_NET_WM_NAME", False);
        XChangeProperty(state->m_display, state->m_window, name, utf8, 8, PropModeReplace,
            reinterpret_cast<const unsigned char*>(desc.m_title.data()), static_cast<int>(desc.m_title.size()));
        const auto processId = static_cast<unsigned long>(getpid());
        const Atom pid = XInternAtom(state->m_display, "_NET_WM_PID", False);
        XChangeProperty(state->m_display, state->m_window, pid, XA_CARDINAL, 32, PropModeReplace,
            reinterpret_cast<const unsigned char*>(&processId), 1);
        XMapWindow(state->m_display, state->m_window);
        XFlush(state->m_display);
        m_state = std::move(state);
    }

    void PlatformApplication::CloseWindow() noexcept
    {
        m_state.reset();
    }

    WindowSurface PlatformApplication::GetWindowSurface() const
    {
        if (!m_state || m_state->m_window == 0)
        {
            throw std::logic_error("No window exists.");
        }

        XWindowAttributes attributes;
        if (XGetWindowAttributes(m_state->m_display, m_state->m_window, &attributes) == 0)
        {
            throw std::runtime_error("XGetWindowAttributes failed.");
        }

        const bool visible = attributes.map_state == IsViewable;
        return WindowSurface
        {
            .m_system = WindowSystem::Xlib,
            .m_display = m_state->m_display,
            .m_window = static_cast<uintptr_t>(m_state->m_window),
            .m_width = visible ? static_cast<uint32_t>(attributes.width) : 0,
            .m_height = visible ? static_cast<uint32_t>(attributes.height) : 0,
        };
    }

    bool PlatformApplication::PollEvents()
    {
        if (!m_state || m_state->m_isClosing)
        {
            return false;
        }

        while (XPending(m_state->m_display) > 0)
        {
            XEvent event;
            XNextEvent(m_state->m_display, &event);
            if (event.xany.window != m_state->m_window)
            {
                continue;
            }

            if (event.type == ClientMessage && event.xclient.message_type == m_state->m_protocols &&
                event.xclient.format == 32 && static_cast<Atom>(event.xclient.data.l[0]) == m_state->m_deleteWindow)
            {
                m_state->m_isClosing = true;
            }
            else if (event.type == DestroyNotify)
            {
                m_state->m_window = 0;
                m_state->m_isClosing = true;
            }
        }

        return !m_state->m_isClosing;
    }

    bool PlatformApplication::WaitForEvents()
    {
        if (!m_state || m_state->m_isClosing)
        {
            return false;
        }

        if (XPending(m_state->m_display) > 0)
        {
            return PollEvents();
        }

        pollfd descriptor =
        {
        };
        descriptor.fd = ConnectionNumber(m_state->m_display);
        descriptor.events = POLLIN;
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
