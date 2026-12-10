#pragma once

#include "Type.h"
#include "BuildConfig.h"
#include "ManagedTypeInfo.h"
#include "NativeGameApi.h"
#include <memory>
#include <optional>

namespace libe
{
    class Archive;
    class ArchiveSchema;
    class ObjectReferencer;
    class PropertyVisitor;
    template<class T> class SharedPtr;
    template<class T> class SharedRef;
    template<class T> class ObjectBorrow;

    // Native root of all engine-managed classes. This bootstrap type is maintained
    // by hand and must not include or require Object.generated.h.
    class Object
    {
    public:
        Object(const Object&) = delete;
        Object(Object&&) = delete;
        LIBE_GAME_API virtual ~Object() noexcept;

        Object& operator=(const Object&) = delete;
        Object& operator=(Object&&) = delete;

        // Only MakeShared-created objects participate in reference ownership.
        LIBE_GAME_API const ObjectReferencer* GetReferencer() const noexcept;
        LIBE_GAME_API bool Destroy();

        template<class T>
        static bool Destroy(const SharedPtr<T>& object) noexcept;

        template<class T>
        static bool Destroy(const SharedRef<T>& object) noexcept;

        // Include SharedRef.h. Available after MakeShared has completed construction.
        template<class Self>
        SharedRef<Self> AsRef(this Self& self);

        LIBE_GAME_API static const Type* StaticType() noexcept;
        LIBE_GAME_API virtual const Type* GetType() const noexcept;
        // Serialize declared payload through a caller-owned archive. Runtime identity is not payload.
        LIBE_GAME_API virtual void Serialize(Archive& archive);
        LIBE_GAME_API static const ArchiveSchema& StaticArchiveSchema();
#if LIBE_EDITOR
        virtual void VisitProperties(PropertyVisitor&)
        {
        }
#endif

        // Borrowed CLR identity for authored managed subclasses; null for native instances.
        const ManagedTypeInfo* GetManagedType() const noexcept
        {
            return m_managedType.get();
        }

    protected:
        LIBE_GAME_API Object() noexcept;
        // Internal lifetime bookkeeping, not a gameplay destruction callback.
        LIBE_GAME_API virtual void OnDestroy() noexcept;
        // Legacy stack/unique-owned objects return no pin. Invalid objects return none.
        LIBE_GAME_API std::optional<ObjectBorrow<const Object>> BorrowLifetime() const noexcept;

    private:
        friend Archive& operator<<(Archive& archive, Object& object);
        friend class NativeManagedPeer;
        friend class ObjectReferencer;
        ObjectReferencer* m_referencer = nullptr;
        std::shared_ptr<const ManagedTypeInfo> m_managedType;
    };

    Archive& operator<<(Archive& archive, Object& object);
}
