#include "ArchiveSchema.h"

namespace libe
{
    uint64_t CalculateArchiveSchemaIdentity(const ArchiveSchema& schema) noexcept
    {
        uint64_t hash = 14695981039346656037ull;
        const auto byte = [&](uint8_t value)
        {
            hash = (hash ^ value) * 1099511628211ull;
        };
        const auto text = [&](std::string_view value)
        {
            for (const unsigned char character : value)
            {
                byte(character);
            }
            byte(0);
        };
        byte(static_cast<uint8_t>(schema.GetKind()));
        byte(schema.GetWidth());
        text(schema.GetName());
        const auto count = static_cast<uint32_t>(schema.GetFields().size());
        for (unsigned shift = 0; shift < 32; shift += 8)
        {
            byte(static_cast<uint8_t>(count >> shift));
        }
        for (const auto& field : schema.GetFields())
        {
            text(field.GetKey());
            for (unsigned shift = 0; shift < 64; shift += 8)
            {
                byte(static_cast<uint8_t>(field.GetIdentity() >> shift));
            }
        }
        return hash;
    }
}
