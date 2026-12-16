#pragma once

#include "NativeGameApi.h"
#include "Archive.h"
#include <vector>

namespace libe
{
    LIBE_BEGIN_HOST_API
    class CORE_API MemoryWriter final : public Archive
    {
    public:
        explicit MemoryWriter(ArchiveOptions options = ArchiveOptions()) noexcept;
        virtual std::size_t GetPosition() const noexcept override;
        // Borrowed; the next write or writer destruction invalidates this view.
        std::span<const std::byte> GetData() const noexcept;

        virtual void WriteBytes(std::span<const std::byte> bytes) override;

    private:
        std::vector<std::byte> m_data;
    };
    LIBE_END_HOST_API

    LIBE_BEGIN_HOST_API
    class CORE_API MemoryReader final : public Archive
    {
    public:
        // The source storage must remain alive and unchanged for the reader's lifetime.
        explicit MemoryReader(std::span<const std::byte> data, ArchiveOptions options = ArchiveOptions()) noexcept;
        virtual std::size_t GetPosition() const noexcept override;
        virtual std::optional<std::size_t> GetRemainingBytes() const noexcept override;

        virtual void ReadBytes(std::span<std::byte> bytes) override;

    private:
        std::span<const std::byte> m_data;
        std::size_t m_position = 0;
    };
    LIBE_END_HOST_API
}
