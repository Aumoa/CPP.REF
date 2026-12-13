#pragma once

#include "NativeGameApi.h"

#include "ArchiveSchema.h"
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
#include <typeinfo>
#include <stdexcept>

namespace libe
{
    class String;

    enum class ArchiveMode
    {
        Loading,
        Saving,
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
        // The caller owns the optional context for the duration of the read.
        template<class T>
        void SetReadContext(const T* context) noexcept
        {
            m_readContext = context;
            m_readContextType = &typeid(T);
        }

        template<class T>
        const T* FindReadContext() const noexcept
        {
            return m_readContextType && *m_readContextType == typeid(T)
                ? static_cast<const T*>(m_readContext) : nullptr;
        }

        // Transfer the current scalar slot between formats when the type is known by schema only.
        void CopyScalarTo(Archive& destination, const ArchiveSchema& schema);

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
                SerializeScalar(std::is_signed_v<T> ? ArchiveScalar::Signed : ArchiveScalar::Unsigned, bytes);
            }
            else
            {
                SerializeScalar(std::is_signed_v<T> ? ArchiveScalar::Signed : ArchiveScalar::Unsigned, bytes);
                Bits bits = 0;
                for (std::size_t index = 0; index < bytes.size(); ++index)
                {
                    bits |= static_cast<Bits>(static_cast<Bits>(std::to_integer<unsigned int>(bytes[index])) << (index * 8));
                }
                value = std::bit_cast<T>(bits);
            }
            return *this;
        }

        LIBE_GAME_API Archive& operator<<(bool& value);
        LIBE_GAME_API Archive& operator<<(float& value);
        LIBE_GAME_API Archive& operator<<(double& value);
        LIBE_GAME_API Archive& operator<<(String& value);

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

        // Only the outermost type writes/checks a schema header. Base serializers share its slots.
        template<class Callback>
        void Schema(const ArchiveSchema& schema, Callback&& callback)
        {
            const bool root = m_typeDepth == 0 && m_frames.empty();
            if (root)
            {
                BeginSchema(schema);
                m_frames.push_back(Frame
                {
                    &schema,
                });
            }
            ++m_typeDepth;
            try
            {
                std::forward<Callback>(callback)();
                if (root)
                {
                    ValidateFrame();
                }
            }
            catch (...)
            {
                --m_typeDepth;
                if (root)
                {
                    m_frames.pop_back();
                }
                throw;
            }
            --m_typeDepth;
            if (root)
            {
                m_frames.pop_back();
            }
        }

        template<class Callback>
        void Record(std::size_t index, Callback&& callback)
        {
            if (!BeginSlot(index))
            {
                return;
            }
            try
            {
                std::forward<Callback>(callback)();
                ValidateFrame();
            }
            catch (...)
            {
                PopSlot();
                throw;
            }
            PopSlot();
        }

        template<class T>
        void Field(std::size_t index, T& value)
        {
            Record(index, [&]
            {
                Value(value);
            });
        }

        // Compatibility for ad hoc YAML/raw-memory fields. Positional binary archives reject it.
        template<class T>
        void Field(std::string_view name, T& value)
        {
            if (!m_frames.empty())
            {
                throw std::logic_error("Use ordinal slots inside an archive schema.");
            }
            if (!BeginField(name))
            {
                return;
            }
            m_frames.push_back(Frame
            {
                &GetArchiveSchema<T>(),
            });
            try
            {
                Value(value);
                ValidateFrame();
            }
            catch (...)
            {
                m_frames.pop_back();
                EndField();
                throw;
            }
            m_frames.pop_back();
            EndField();
        }

    protected:
        explicit Archive(ArchiveMode mode, ArchiveOptions options = ArchiveOptions()) noexcept;

        virtual void BeginSchema(const ArchiveSchema& schema);
        virtual bool UsesFieldNames() const noexcept;
        virtual bool BeginNamedSlot(const ArchiveSchema& field)
        {
            return BeginField(field.GetKey());
        }
        virtual bool BeginField(std::string_view name);
        virtual void EndField() noexcept;
        virtual void TransferScalar(ArchiveScalar kind, std::span<std::byte> bytes);
        virtual void TransferString(String& value);

    private:
        struct Frame
        {
            const ArchiveSchema* Layout;
            std::size_t Next = 0;
            bool Consumed = false;
        };

        template<class T>
        void Value(T& value)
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
        }

        LIBE_GAME_API bool BeginSlot(std::size_t index);
        LIBE_GAME_API void PopSlot() noexcept;
        LIBE_GAME_API void ValidateFrame() const;
        void ValidateValue(ArchiveScalar kind, std::size_t width);
        LIBE_GAME_API void SerializeScalar(ArchiveScalar kind, std::span<std::byte> bytes);
        std::vector<Frame> m_frames;
        std::size_t m_typeDepth = 0;
        ArchiveMode m_mode;
        ArchiveOptions m_options;
        const void* m_readContext = nullptr;
        const std::type_info* m_readContextType = nullptr;
    };
}
