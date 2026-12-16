#pragma once

#include "NativeGameApi.h"
#include "Assembly.h"
#include "String_.h"

#include <typeinfo>
#include <utility>

namespace libe
{
    class Object;
    template<class T> class SharedRef;

    // Immutable metadata with owned UTF-16 names.
    LIBE_BEGIN_HOST_API
    class COREOBJECT_API Type final
    {
    public:
        Type(String namespaceName, String name, String fullName,
            const Assembly* (*getAssembly)() noexcept, const Type* (*getBaseType)() noexcept = nullptr,
            SharedRef<Object> (*createInstance)() = nullptr, bool isValueType = false, bool isEnum = false,
            const std::type_info* nativeType = nullptr) noexcept
            : m_namespace(std::move(namespaceName)), m_name(std::move(name)), m_fullName(std::move(fullName)),
              m_getAssembly(getAssembly), m_getBaseType(getBaseType), m_createInstance(createInstance),
              m_isValueType(isValueType), m_isEnum(isEnum), m_nativeType(nativeType)
        {
        }

        Type(const Type&) = delete;
        Type(Type&&) = delete;
        Type& operator=(const Type&) = delete;
        Type& operator=(Type&&) = delete;

        const String& GetNamespace() const noexcept
        {
            return m_namespace;
        }

        const String& GetName() const noexcept
        {
            return m_name;
        }

        const String& GetFullName() const noexcept
        {
            return m_fullName;
        }

        const Assembly* GetAssembly() const noexcept
        {
            return m_getAssembly();
        }

        const Type* GetBaseType() const noexcept
        {
            return m_getBaseType == nullptr ? nullptr : m_getBaseType();
        }

        bool IsAssignableFrom(const Type& candidate) const noexcept;
        bool IsExactNativeType(const Object& object) const noexcept;
        bool IsValueType() const noexcept
        {
            return m_isValueType || m_isEnum;
        }
        bool IsEnum() const noexcept
        {
            return m_isEnum;
        }
        bool CanCreateInstance() const noexcept
        {
            return m_createInstance != nullptr;
        }
        SharedRef<Object> CreateInstance() const;

    private:
        String m_namespace;
        String m_name;
        String m_fullName;
        const Assembly* (*m_getAssembly)() noexcept;
        const Type* (*m_getBaseType)() noexcept;
        SharedRef<Object> (*m_createInstance)();
        bool m_isValueType;
        bool m_isEnum;
        const std::type_info* m_nativeType;
    };
    LIBE_END_HOST_API
}
