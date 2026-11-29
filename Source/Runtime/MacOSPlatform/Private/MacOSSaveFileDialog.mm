#include "PlatformApplication.h"

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <stdexcept>

namespace libe
{
    std::optional<std::filesystem::path> PlatformApplication::ShowBuildFolderDialog(
        const std::filesystem::path& initialFolder) const
    {
        @autoreleasepool
        {
            NSOpenPanel* panel = [NSOpenPanel openPanel];
            [panel setTitle:@"Choose an empty build folder"];
            [panel setCanCreateDirectories:YES];
            [panel setCanChooseDirectories:YES];
            [panel setCanChooseFiles:NO];
            [panel setDirectoryURL:[NSURL fileURLWithFileSystemRepresentation:initialFolder.c_str()
                isDirectory:YES relativeToURL:nil]];
            if ([panel runModal] != NSModalResponseOK)
            {
                return std::nullopt;
            }
            const auto* path = [[panel URL] fileSystemRepresentation];
            if (!path)
            {
                throw std::runtime_error("macOS folder picker returned no path.");
            }
            return std::filesystem::path(path);
        }
    }

    std::optional<std::filesystem::path> PlatformApplication::ShowSaveFileDialog(
        const std::filesystem::path& suggestedPath) const
    {
        @autoreleasepool
        {
            NSSavePanel* panel = [NSSavePanel savePanel];
            [panel setCanCreateDirectories:YES];

            const auto folder = suggestedPath.parent_path();
            [panel setDirectoryURL:[NSURL fileURLWithFileSystemRepresentation:folder.c_str()
                isDirectory:YES relativeToURL:nil]];

            const auto name = suggestedPath.filename();
            NSFileManager* fileSystem = [NSFileManager defaultManager];
            [panel setNameFieldStringValue:[fileSystem stringWithFileSystemRepresentation:name.c_str()
                length:name.native().size()]];
            const auto extension = suggestedPath.extension().native();
            if (!extension.empty())
            {
                NSString* suffix = [NSString stringWithUTF8String:extension.c_str() + 1];
                UTType* type = [UTType typeWithFilenameExtension:suffix conformingToType:UTTypeData];
                if (type)
                {
                    [panel setAllowedContentTypes:@[type]];
                }
            }

            if ([panel runModal] != NSModalResponseOK)
            {
                return std::nullopt;
            }
            const auto* path = [[panel URL] fileSystemRepresentation];
            if (!path)
            {
                throw std::runtime_error("macOS save panel returned no file path.");
            }
            return std::filesystem::path(path);
        }
    }
}
