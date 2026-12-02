#include "PlatformApplication.h"

#pragma push_macro("TEXT")
#undef TEXT
#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>
#pragma pop_macro("TEXT")
#include <memory>
#include <system_error>

namespace libe
{
    namespace
    {
        void CheckDialogResult(HRESULT result)
        {
            if (FAILED(result))
            {
                throw std::system_error(result, std::system_category(), "Windows file dialog");
            }
        }

        class SaveDialogApartment final
        {
        public:
            SaveDialogApartment()
            {
                CheckDialogResult(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
            }

            ~SaveDialogApartment()
            {
                CoUninitialize();
            }

            SaveDialogApartment(const SaveDialogApartment&) = delete;
            SaveDialogApartment& operator=(const SaveDialogApartment&) = delete;
        };

        std::optional<std::filesystem::path> PickPath(IFileDialog& dialog, HWND owner,
            const std::filesystem::path& folder)
        {
            using Microsoft::WRL::ComPtr;
            ComPtr<IShellItem> directory;
            CheckDialogResult(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&directory)));
            CheckDialogResult(dialog.SetFolder(directory.Get()));
            const auto result = dialog.Show(owner);
            if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED))
            {
                return std::nullopt;
            }
            CheckDialogResult(result);

            ComPtr<IShellItem> item;
            CheckDialogResult(dialog.GetResult(&item));
            PWSTR path = nullptr;
            CheckDialogResult(item->GetDisplayName(SIGDN_FILESYSPATH, &path));
            const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(path, CoTaskMemFree);
            return std::filesystem::path(owned.get());
        }
    }

    std::optional<std::filesystem::path> PlatformApplication::ShowSaveFileDialog(
        const std::filesystem::path& suggestedPath) const
    {
        using Microsoft::WRL::ComPtr;

        const SaveDialogApartment apartment;
        ComPtr<IFileSaveDialog> dialog;
        CheckDialogResult(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
        FILEOPENDIALOGOPTIONS options;
        CheckDialogResult(dialog->GetOptions(&options));
        CheckDialogResult(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST));
        const auto fileName = suggestedPath.filename().native();
        CheckDialogResult(dialog->SetFileName(fileName.c_str()));
        const auto extension = suggestedPath.extension().native();
        if (!extension.empty())
        {
            const auto pattern = L"*" + extension;
            const COMDLG_FILTERSPEC filter
            {
                extension.c_str(), pattern.c_str(),
            };
            CheckDialogResult(dialog->SetFileTypes(1, &filter));
            CheckDialogResult(dialog->SetDefaultExtension(extension.c_str() + 1));
        }

        return PickPath(*dialog.Get(), reinterpret_cast<HWND>(GetWindowSurface().WindowHandle), suggestedPath.parent_path());
    }

    std::optional<std::filesystem::path> PlatformApplication::ShowBuildFolderDialog(
        const std::filesystem::path& initialFolder) const
    {
        using Microsoft::WRL::ComPtr;
        const SaveDialogApartment apartment;
        ComPtr<IFileOpenDialog> dialog;
        CheckDialogResult(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
        FILEOPENDIALOGOPTIONS options;
        CheckDialogResult(dialog->GetOptions(&options));
        CheckDialogResult(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST));
        CheckDialogResult(dialog->SetTitle(L"Choose an empty build folder"));
        return PickPath(*dialog.Get(), reinterpret_cast<HWND>(GetWindowSurface().WindowHandle), initialFolder);
    }
}
