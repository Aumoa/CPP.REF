#include "Object.h"
#include "Archive.h"
#include "ObjectReferencer.h"
#include "ObjectBorrow.h"
#include <stdexcept>

namespace libe::reflection
{
    const Assembly* GetCoreObjectAssembly() noexcept;
}

namespace libe
{
    const ArchiveSchema& Object::StaticArchiveSchema()
    {
        static const auto schema = ArchiveSchemaBuilder("libe::Object").Build();
        return schema;
    }

    void Object::Serialize(Archive& archive)
    {
        archive.Schema(StaticArchiveSchema(), []
        {
        });
    }

    Archive& operator<<(Archive& archive, Object& object)
    {
        const auto lifetime = object.BorrowLifetime();
        object.Serialize(archive);
        return archive;
    }

    Object::Object() noexcept = default;

    Object::~Object() noexcept
    {
        if (m_referencer != nullptr)
        {
            m_referencer->ObjectDestroyed();
        }
    }

    void Object::OnDestroy() noexcept
    {
    }

    std::optional<ObjectBorrow<const Object>> Object::BorrowLifetime() const noexcept
    {
        if (m_referencer == nullptr || !m_referencer->IsAlive())
        {
            return std::nullopt;
        }

        return ObjectBorrow<const Object>(m_referencer, this);
    }

    const ObjectReferencer* Object::GetReferencer() const noexcept
    {
        return m_referencer;
    }

    bool Object::Destroy()
    {
        if (m_referencer == nullptr)
        {
            throw std::logic_error("Reference destruction requires a MakeShared-created Object.");
        }

        return m_referencer->Destroy();
    }

    const Type* Object::StaticType() noexcept
    {
        static const Type type(String(u"libe"), String(u"Object"), String(u"libe::Object"), &reflection::GetCoreObjectAssembly,
            nullptr, nullptr, false, false, &typeid(Object));
        return &type;
    }

    const Type* Object::GetType() const noexcept
    {
        return StaticType();
    }
}
