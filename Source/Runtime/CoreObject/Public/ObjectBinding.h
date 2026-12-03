#pragma once

#include "PlatformDefines.h"


#include "SharedRef.h"
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>

#if PLATFORM_WINDOWS
#define LIBE_BINDING_EXPORT __declspec(dllexport)
#else
#define LIBE_BINDING_EXPORT __attribute__((visibility("default")))
#endif

namespace libe
{
    struct NativeManagedCallbacks
    {
        void* Context;
        int32_t (*Invoke)(void*, const char16_t*, uint32_t, const uint32_t*, uint32_t, uint32_t*, uint32_t, void**) noexcept;
        void (*Lifetime)(void*, std::size_t) noexcept;
        void (*Release)(void*) noexcept;
        void (*ReleaseError)(void*) noexcept;
        void* (*NativeError)(void*) noexcept;
    };

    class ManagedException final : public std::exception
    {
    public:
        struct Error
        {
            void* Token;
            void (*Release)(void*) noexcept;
            Error(void* token, void (*release)(void*) noexcept) noexcept : Token(token), Release(release)
            {
            }
            ~Error() noexcept
            {
                Release(Token);
            }
        };

        ManagedException(void* token, void (*release)(void*) noexcept)
            : m_error(std::make_shared<Error>(token, release))
        {
        }

        virtual const char* what() const noexcept override
        {
            return "A managed virtual function threw an exception.";
        }

        void* GetToken() const noexcept
        {
            return m_error->Token;
        }

    private:
        std::shared_ptr<Error> m_error;
    };

    // Only generated native subclasses implement this interface; ordinary native objects do not.
    class NativeManagedPeer
    {
    public:
        virtual ~NativeManagedPeer() noexcept;
        virtual bool InvokeNativeBase(std::u16string_view method, const uint32_t* arguments, uint32_t* output) = 0;
        void Attach(Object& object, NativeManagedCallbacks callbacks, std::shared_ptr<const ManagedTypeInfo> managedType);
        void Detach() noexcept;
        bool HasManagedPeer() const noexcept;
        void InvokeManaged(std::u16string_view method, std::span<const uint32_t> arguments, std::span<uint32_t> result) const;

    private:
        ObjectReferencer* m_referencer = nullptr;
        NativeManagedCallbacks m_callbacks = NativeManagedCallbacks();
    };

    struct NativeObjectFactory
    {
        std::u16string_view Name;
        SharedPtr<Object> (*Create)();
        std::u16string_view ManagedName;
        const Type* (*GetType)() noexcept;
        SharedPtr<Object> (*CreateManaged)() = nullptr;
    };

    // Scalar call slots preserve 32-bit int/float bits; bool is explicitly encoded as 0/1.
    static_assert(sizeof(int) == sizeof(uint32_t));
    static_assert(sizeof(float) == sizeof(uint32_t) && std::numeric_limits<float>::is_iec559);

    struct NativeObjectMethod
    {
        std::u16string_view Name;
        void (*Invoke)(Object&, const uint32_t*, uint32_t*);
    };

    using NativeObjectMethodLookup = const NativeObjectMethod* (*)(std::u16string_view);
    using NativeObjectFactoryLookup = const NativeObjectFactory* (*)(std::u16string_view);

#if LIBE_EDITOR
    namespace bindings::generated
    {
        // Supplied by the linked target's generated binding catalog.
        std::span<const Assembly* const> GetTargetObjectAssemblies();
    }
#endif

    // Versioned C ABI: no C++ or CLR exception unwinds through these functions.
    // Handles are owned opaque leases, never Object pointers or independently adopted references.
    // Start/Create/query/Collect/Stop are owner-thread operations. Release may run on foreign
    // threads while active. The host serializes Stop against releases and prevents later calls;
    // all remaining leases become invalid at Stop. The C# session provides that gate.
    // ABI callers supply valid output pointers and live leases of the appropriate kind.
    // Resolved method handles are immutable table entries valid while native code remains loaded.
    // Generated method handles must belong to the receiver's native inheritance chain.
    // InvokeMethod arguments match the generated signature and remain valid for the call;
    // an empty argument sequence may be nullptr. A void result may also be nullptr.
    // Release consumes each lease exactly once; arbitrary/stale handles are not validated.
    struct NativeObjectInfo
    {
        const void* Identity;
        const char16_t* NativeName;
        const char16_t* ManagedName;
        uint32_t NativeLength;
        uint32_t ManagedLength;
    };

    struct NativeObjectApi
    {
        uint32_t Size;
        uint32_t Version;
        int32_t (*Start)() noexcept;
        int32_t (*Create)(const char16_t*, uint32_t, void**, void**) noexcept;
        int32_t (*IsAlive)(void*, int32_t*, void**) noexcept;
        int32_t (*Destroy)(void*, int32_t*, void**) noexcept;
        void (*Release)(void*) noexcept;
        int32_t (*Collect)() noexcept;
        int32_t (*Stop)() noexcept;
        const char* (*ErrorMessage)(void*, uint32_t*) noexcept;
        int32_t (*ResolveMethod)(const char16_t*, uint32_t, const NativeObjectMethod**, void**) noexcept;
        int32_t (*InvokeMethod)(void*, const NativeObjectMethod*, const uint32_t*, uint32_t*, void**) noexcept;
        int32_t (*GetInfo)(void*, const char16_t*, uint32_t, NativeObjectInfo*, void**) noexcept;
        int32_t (*ResolveType)(const char16_t*, uint32_t, const Type**, void**) noexcept;
        int32_t (*CreateManaged)(const char16_t*, uint32_t, const char16_t*, uint32_t,
            const char16_t*, uint32_t, const NativeManagedCallbacks*, void**, void**) noexcept;
        void* (*ManagedError)(void*) noexcept;
        int32_t (*ReadTask)(void*, uint32_t*, void**) noexcept;
        int32_t (*TakeTaskSignals)() noexcept;
        int32_t (*CreateCancellation)(void**, void**) noexcept;
        void (*Cancel)(void*) noexcept;
        void (*ReleaseCancellation)(void*) noexcept;
    };

    template<class T>
    T ReadBindingValue(const void* source) noexcept
    {
        static_assert(std::is_trivial_v<T> && std::is_standard_layout_v<T>);
        T value{};
        std::memcpy(&value, source, sizeof(T));
        return value;
    }

    template<class T>
    void WriteBindingValue(void* destination, const T& value) noexcept
    {
        static_assert(std::is_trivial_v<T> && std::is_standard_layout_v<T>);
        std::memcpy(destination, &value, sizeof(T));
    }

    // Generated stubs supply session-owned leases, not native Object pointers.
    SharedPtr<Object> ResolveBindingObject(void* handle);
    void* RetainBindingObject(const SharedPtr<Object>& object);

    template<class T>
    class BindingObjectArgument final
    {
    public:
        BindingObjectArgument(const uint32_t* words, bool required)
        {
            const auto handle = ReadBindingValue<uintptr_t>(words);
            auto object = ResolveBindingObject(reinterpret_cast<void*>(handle));
            m_value = dynamic_pointer_cast<T>(object);
            if (object && !m_value)
            {
                throw std::invalid_argument("The object argument has an incompatible native type.");
            }
            if (m_value)
            {
                m_borrow.emplace(m_value.Borrow());
            }
            else if (required)
            {
                throw std::invalid_argument("SharedRef arguments cannot be null.");
            }
        }

        const SharedPtr<T>& GetPointer() const noexcept
        {
            return m_value;
        }

        SharedRef<T> GetReference() const
        {
            return m_value.AsRef();
        }

    private:
        SharedPtr<T> m_value;
        std::optional<ObjectBorrow<T>> m_borrow;
    };

    const NativeObjectApi* GetObjectBindingApi(NativeObjectFactoryLookup lookup, NativeObjectMethodLookup methods) noexcept;

    template<class T>
    SharedPtr<Object> CreateBindingObject()
    {
        return CreateObjectInstance<T>();
    }
}
