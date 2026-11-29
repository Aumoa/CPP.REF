#include "LinuxMenuBar.h"

#include "PlatformLibrary.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        struct GtkMenuApi
        {
            using Callback = void(*)(void*, void*);

            PlatformLibrary Library
            {
                "libgtk-3.so.0",
            };
            void (*AllowBackends)(const char*) = Load<decltype(AllowBackends)>("gdk_set_allowed_backends");
            int (*Initialize)(int*, char***) = Load<decltype(Initialize)>("gtk_init_check");
            unsigned long (*X11DisplayType)() = Load<decltype(X11DisplayType)>("gdk_x11_display_get_type");
            int (*IsInstance)(void*, unsigned long) = Load<decltype(IsInstance)>("g_type_check_instance_is_a");
            void* (*WindowNew)(int) = Load<decltype(WindowNew)>("gtk_window_new");
            void* (*MenuBarNew)() = Load<decltype(MenuBarNew)>("gtk_menu_bar_new");
            void* (*MenuNew)() = Load<decltype(MenuNew)>("gtk_menu_new");
            void* (*ItemNew)(const char*) = Load<decltype(ItemNew)>("gtk_menu_item_new_with_label");
            void (*ContainerAdd)(void*, void*) = Load<decltype(ContainerAdd)>("gtk_container_add");
            void (*Append)(void*, void*) = Load<decltype(Append)>("gtk_menu_shell_append");
            void (*SetSubmenu)(void*, void*) = Load<decltype(SetSubmenu)>("gtk_menu_item_set_submenu");
            void (*SetSensitive)(void*, int) = Load<decltype(SetSensitive)>("gtk_widget_set_sensitive");
            unsigned long (*Connect)(void*, const char*, Callback, void*, void*, unsigned) =
                Load<decltype(Connect)>("g_signal_connect_data");
            void (*ShowAll)(void*) = Load<decltype(ShowAll)>("gtk_widget_show_all");
            void (*Realize)(void*) = Load<decltype(Realize)>("gtk_widget_realize");
            void (*GetHeight)(void*, int*, int*) = Load<decltype(GetHeight)>("gtk_widget_get_preferred_height");
            void* (*GetDisplay)(void*) = Load<decltype(GetDisplay)>("gtk_widget_get_display");
            void* (*GetWindow)(void*) = Load<decltype(GetWindow)>("gtk_widget_get_window");
            Window (*GetXid)(void*) = Load<decltype(GetXid)>("gdk_x11_window_get_xid");
            void (*Sync)(void*) = Load<decltype(Sync)>("gdk_display_sync");
            void (*Destroy)(void*) = Load<decltype(Destroy)>("gtk_widget_destroy");
            int (*Pending)() = Load<decltype(Pending)>("gtk_events_pending");
            int (*Iterate)(int) = Load<decltype(Iterate)>("gtk_main_iteration_do");

        private:
            template<typename T>
            T Load(const char* name) const
            {
                return reinterpret_cast<T>(Library.GetSymbol(name));
            }
        };

        const GtkMenuApi& Gtk()
        {
            static const GtkMenuApi api;
            return api;
        }
    }

    LinuxMenuBar::LinuxMenuBar(Display* display, Window parent, std::span<const MenuBarItem> items,
        std::vector<PlatformEvent>& events)
        : m_display(display)
        , m_events(events)
    {
        const auto& gtk = Gtk();
        gtk.AllowBackends("x11");
        if (!gtk.Initialize(nullptr, nullptr))
        {
            throw std::runtime_error("Could not initialize GTK for the native menu bar.");
        }

        constexpr int kPopupWindow = 1;
        m_window = gtk.WindowNew(kPopupWindow);
        try
        {
            auto* gdkDisplay = gtk.GetDisplay(m_window);
            if (!gtk.IsInstance(gdkDisplay, gtk.X11DisplayType()))
            {
                throw std::runtime_error("The GTK menu bar requires a GTK X11 display.");
            }

            auto* bar = gtk.MenuBarNew();
            gtk.ContainerAdd(m_window, bar);
            m_entries.reserve(items.size());
            std::string_view current;
            void* submenu = nullptr;
            for (const auto& item : items)
            {
                if (item.Menu != current)
                {
                    current = item.Menu;
                    auto* heading = gtk.ItemNew(std::string(current).c_str());
                    gtk.Append(bar, heading);
                    submenu = gtk.MenuNew();
                    gtk.SetSubmenu(heading, submenu);
                }
                auto* widget = gtk.ItemNew(std::string(item.Label).c_str());
                gtk.Append(submenu, widget);
                gtk.SetSensitive(widget, item.IsEnabled);
                m_entries.push_back(Entry
                {
                    .Owner = this,
                    .Command = item.Command,
                    .Widget = widget,
                });
                gtk.Connect(widget, "activate", Activate, &m_entries.back(), nullptr, 0);
            }

            gtk.ShowAll(bar);
            gtk.Realize(m_window);
            int height = 0;
            gtk.GetHeight(bar, nullptr, &height);
            m_height = static_cast<uint32_t>(std::max(1, height));
            m_child = gtk.GetXid(gtk.GetWindow(m_window));
            gtk.Sync(gdkDisplay);
            XReparentWindow(m_display, m_child, parent, 0, 0);
            XWindowAttributes geometry;
            XGetWindowAttributes(m_display, parent, &geometry);
            Resize(geometry.width);
            XSync(m_display, False);
            gtk.ShowAll(m_window);
            gtk.Sync(gdkDisplay);
            XMapRaised(m_display, m_child);
            XFlush(m_display);
        }
        catch (...)
        {
            gtk.Destroy(m_window);
            throw;
        }
    }

    LinuxMenuBar::~LinuxMenuBar() noexcept
    {
        const auto& gtk = Gtk();
        auto* display = gtk.GetDisplay(m_window);
        gtk.Destroy(m_window);
        gtk.Sync(display);
    }

    void LinuxMenuBar::Activate(void*, void* data) noexcept
    {
        const auto& entry = *static_cast<Entry*>(data);
        try
        {
            entry.Owner->m_events.emplace_back(MenuCommandEvent
            {
                .Command = entry.Command,
            });
        }
        catch (...)
        {
            entry.Owner->m_error = std::current_exception();
        }
    }

    uint32_t LinuxMenuBar::GetHeight() const noexcept
    {
        return m_height;
    }

    void LinuxMenuBar::Resize(int width) const noexcept
    {
        XResizeWindow(m_display, m_child, static_cast<unsigned>(std::max(1, width)), m_height);
        XFlush(m_display);
    }

    void LinuxMenuBar::SetEnabled(uint16_t command, bool enabled) const noexcept
    {
        const auto entry = std::ranges::find(m_entries, command, &Entry::Command);
        if (entry != m_entries.end())
        {
            Gtk().SetSensitive(entry->Widget, enabled);
        }
    }

    void LinuxMenuBar::Poll()
    {
        const auto& gtk = Gtk();
        while (gtk.Pending())
        {
            gtk.Iterate(false);
        }
        if (m_error)
        {
            std::rethrow_exception(std::exchange(m_error, nullptr));
        }
    }
}
