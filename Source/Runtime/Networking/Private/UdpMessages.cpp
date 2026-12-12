#include "UdpMessages.h"
#include "MemoryArchive.h"
#include <cstring>
#include <limits>

namespace libe::udp
{
    namespace
    {
        struct MessageTooLarge
        {
        };

        // Stop on the first write that cannot fit, including a single oversized string.
        class MessageWriter final : public Archive
        {
        public:
            explicit MessageWriter(std::span<std::byte> buffer) noexcept
                : Archive(ArchiveMode::Saving, ArchiveOptions
                {
                    .MaxStringCodeUnits = std::numeric_limits<size_t>::max(),
                })
                , m_buffer(buffer)
            {
            }

            virtual size_t GetPosition() const noexcept override
            {
                return m_position;
            }

            virtual void WriteBytes(std::span<const std::byte> bytes) override
            {
                if (bytes.size() > m_buffer.size() - m_position)
                {
                    throw MessageTooLarge();
                }

                if (!bytes.empty())
                {
                    std::memcpy(m_buffer.data() + m_position, bytes.data(), bytes.size());
                    m_position += bytes.size();
                }
            }

        private:
            std::span<std::byte> m_buffer;
            size_t m_position = 0;
        };
    }

    size_t EncodeMessage(std::span<std::byte> buffer, uint16_t id, const std::function<void(Archive&)>& serialize)
    {
        if (buffer.size() < sizeof(id))
        {
            return 0;
        }

        buffer[0] = static_cast<std::byte>(id >> 8);
        buffer[1] = static_cast<std::byte>(id & 0xff);
        MessageWriter writer(buffer.subspan(sizeof(id)));
        try
        {
            serialize(writer);
            return sizeof(id) + writer.GetPosition();
        }
        catch (const MessageTooLarge&)
        {
            return 0;
        }
    }

    bool DecodeMessage(std::span<const std::byte> body, const std::function<void(Archive&)>& serialize)
    {
        MemoryReader reader(body, ArchiveOptions
        {
            .MaxStringCodeUnits = body.size() / sizeof(char16_t),
        });
        try
        {
            serialize(reader);
            return reader.GetPosition() == body.size();
        }
        catch (const std::runtime_error&)
        {
            return false;
        }
    }
}
