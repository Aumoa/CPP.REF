#pragma once

#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <type_traits>

namespace libe
{
    class String;

    enum class ArchiveMode
    {
        Loading,
        Saving,
    };

    enum class ArchiveScalar
    {
        Unsigned,
        Signed,
        Floating,
        Boolean,
    };

    struct ArchiveOptions
    {
        uint32_t Version = 0;
        std::size_t MaxStringCodeUnits = 16 * 1024 * 1024;
    };

    // Format-independent typed values. The enclosing file/record owns its schema and version.
    class Archive
    {
    public:
        virtual ~Archive() noexcept = default;
        Archive(const Archive&) = delete;
        Archive& operator=(const Archive&) = delete;

        bool IsLoading() const noexcept
        {
            return m_mode == ArchiveMode::Loading;
        }

        bool IsSaving() const noexcept
        {
            return m_mode == ArchiveMode::Saving;
        }

        uint32_t GetVersion() const noexcept
        {
            return m_options.Version;
        }

        virtual std::size_t GetPosition() const noexcept = 0;
        virtual std::optional<std::size_t> GetRemainingBytes() const noexcept;
        void SerializeBytes(std::span<std::byte> bytes);
        // Consume/fill the complete range synchronously; unsupported directions throw.
        virtual void ReadBytes(std::span<std::byte> bytes);
        virtual void WriteBytes(std::span<const std::byte> bytes);

        template<std::integral T>
            requires (!std::same_as<T, bool> && !std::is_const_v<T> &&
                (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8))
        Archive& operator<<(T& value)
        {
            using Bits = std::make_unsigned_t<T>;
            std::array<std::byte, sizeof(T)> bytes
            {
            };
            if (IsSaving())
            {
                const auto bits = std::bit_cast<Bits>(value);
                for (std::size_t index = 0; index < bytes.size(); ++index)
                {
                    bytes[index] = static_cast<std::byte>((bits >> (index * 8)) & Bits(0xff));
                }
                TransferScalar(std::is_signed_v<T> ? ArchiveScalar::Signed : ArchiveScalar::Unsigned, bytes);
            }
            else
            {
                TransferScalar(std::is_signed_v<T> ? ArchiveScalar::Signed : ArchiveScalar::Unsigned, bytes);
                Bits bits = 0;
                for (std::size_t index = 0; index < bytes.size(); ++index)
                {
                    bits |= static_cast<Bits>(static_cast<Bits>(std::to_integer<unsigned int>(bytes[index])) << (index * 8));
                }
                value = std::bit_cast<T>(bits);
            }
            return *this;
        }

        Archive& operator<<(bool& value);
        Archive& operator<<(float& value);
        Archive& operator<<(double& value);
        Archive& operator<<(String& value);

        template<class T>
            requires (std::is_enum_v<T> && !std::is_const_v<T>)
        Archive& operator<<(T& value)
        {
            using Underlying = std::underlying_type_t<T>;
            auto underlying = IsSaving() ? static_cast<Underlying>(value) : Underlying(0);
            *this << underlying;
            if (IsLoading())
            {
                value = static_cast<T>(underlying);
            }
            return *this;
        }

        template<class Callback>
        void Record(std::string_view name, Callback&& callback)
        {
            if (!BeginField(name))
            {
                return;
            }
            struct Scope
            {
                Archive& Owner;
                ~Scope() noexcept
                {
                    Owner.EndField();
                }
            } scope
            {
                *this,
            };
            std::forward<Callback>(callback)();
        }

        // Missing named fields preserve the destination's existing/default value.
        template<class T>
        void Field(std::string_view name, T& value)
        {
            Record(name, [&]
            {
                if constexpr (requires { SerializeArchive(*this, value); })
                {
                    SerializeArchive(*this, value);
                }
                else if constexpr (requires { value.Serialize(*this); })
                {
                    value.Serialize(*this);
                }
                else
                {
                    *this << value;
                }
            });
        }

    protected:
        explicit Archive(ArchiveMode mode, ArchiveOptions options = ArchiveOptions()) noexcept;

        virtual bool BeginField(std::string_view name);
        virtual void EndField() noexcept;
        virtual void TransferScalar(ArchiveScalar kind, std::span<std::byte> bytes);
        virtual void TransferString(String& value);

    private:
        ArchiveMode m_mode;
        ArchiveOptions m_options;
    };
}
