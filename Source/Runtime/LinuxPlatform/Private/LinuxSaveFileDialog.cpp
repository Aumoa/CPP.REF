#include "PlatformApplication.h"
#include "PlatformLibrary.h"

#include <memory>
#include <stdexcept>

namespace libe
{
    namespace
    {
        // Load GTK on demand so headless tools and games do not require a desktop toolkit.
        struct GtkFileDialogApi
        {
            PlatformLibrary Library{"libgtk-3.so.0"};
            int (*Initialize)(int*, char***) = Load<decltype(Initialize)>("gtk_init_check");
            void* (*Create)(const char*, void*, int, const char*, const char*) =
                Load<decltype(Create)>("gtk_file_chooser_native_new");
            int (*SetFolder)(void*, const char*) = Load<decltype(SetFolder)>("gtk_file_chooser_set_current_folder");
            void (*SetName)(void*, const char*) = Load<decltype(SetName)>("gtk_file_chooser_set_current_name");
            void (*SetModal)(void*, int) = Load<decltype(SetModal)>("gtk_native_dialog_set_modal");
            void* (*CreateFilter)() = Load<decltype(CreateFilter)>("gtk_file_filter_new");
            void (*NameFilter)(void*, const char*) = Load<decltype(NameFilter)>("gtk_file_filter_set_name");
            void (*FilterPattern)(void*, const char*) = Load<decltype(FilterPattern)>("gtk_file_filter_add_pattern");
            void (*AddFilter)(void*, void*) = Load<decltype(AddFilter)>("gtk_file_chooser_add_filter");
            int (*Run)(void*) = Load<decltype(Run)>("gtk_native_dialog_run");
            char* (*GetPath)(void*) = Load<decltype(GetPath)>("gtk_file_chooser_get_filename");
            void (*Release)(void*) = Load<decltype(Release)>("g_object_unref");
            void (*Free)(void*) = Load<decltype(Free)>("g_free");

        private:
            template<typename T>
            T Load(const char* name) const
            {
                return reinterpret_cast<T>(Library.GetSymbol(name));
            }
        };

        std::optional<std::filesystem::path> ReadDialogPath(const GtkFileDialogApi& gtk, void* dialog)
        {
            constexpr int kGtkResponseAccept = -3;
            if (gtk.Run(dialog) != kGtkResponseAccept)
            {
                return std::nullopt;
            }
            const std::unique_ptr<char, decltype(gtk.Free)> path(gtk.GetPath(dialog), gtk.Free);
            if (!path)
            {
                throw std::runtime_error("GTK file dialog returned no path.");
            }
            return std::filesystem::path(path.get());
        }
    }

    std::optional<std::filesystem::path> PlatformApplication::ShowSaveFileDialog(
        const std::filesystem::path& suggestedPath) const
    {
        static const GtkFileDialogApi gtk;
        if (!gtk.Initialize(nullptr, nullptr))
        {
            throw std::runtime_error("Could not initialize GTK for the save dialog.");
        }

        constexpr int kGtkFileChooserActionSave = 1;
        const std::unique_ptr<void, decltype(gtk.Release)> dialog(
            gtk.Create("Save As", nullptr, kGtkFileChooserActionSave, nullptr, nullptr), gtk.Release);
        if (!dialog)
        {
            throw std::runtime_error("Could not create the GTK save dialog.");
        }

        gtk.SetModal(dialog.get(), true);
        const auto folder = suggestedPath.parent_path();
        if (!gtk.SetFolder(dialog.get(), folder.c_str()))
        {
            throw std::runtime_error("Could not open the initial save folder.");
        }
        const auto name = suggestedPath.filename().u8string();
        gtk.SetName(dialog.get(), reinterpret_cast<const char*>(name.c_str()));

        const auto extension = suggestedPath.extension().native();
        if (!extension.empty())
        {
            const auto pattern = "*" + extension;
            auto* filter = gtk.CreateFilter();
            gtk.NameFilter(filter, extension.c_str());
            gtk.FilterPattern(filter, pattern.c_str());
            gtk.AddFilter(dialog.get(), filter);
        }

        return ReadDialogPath(gtk, dialog.get());
    }

    std::optional<std::filesystem::path> PlatformApplication::ShowBuildFolderDialog(
        const std::filesystem::path& initialFolder) const
    {
        static const GtkFileDialogApi gtk;
        constexpr int kGtkFileChooserActionSelectFolder = 2;
        if (!gtk.Initialize(nullptr, nullptr))
        {
            throw std::runtime_error("Could not initialize GTK for the folder picker.");
        }
        const std::unique_ptr<void, decltype(gtk.Release)> dialog(gtk.Create("Choose an empty build folder", nullptr,
            kGtkFileChooserActionSelectFolder, "Select", nullptr), gtk.Release);
        if (!dialog || !gtk.SetFolder(dialog.get(), initialFolder.c_str()))
        {
            throw std::runtime_error("Could not open the initial build folder.");
        }
        gtk.SetModal(dialog.get(), true);
        return ReadDialogPath(gtk, dialog.get());
    }
}
