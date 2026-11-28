#pragma once

#include "SharedRef.h"
#include <functional>
#include <optional>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include "PropertyDrawer.generated.h"

namespace libe
{
    class PropertiesEditor;

    class PropertyHandle
    {
    public:
        virtual ~PropertyHandle() = default;
        virtual std::type_index GetValueType() const noexcept = 0;

        String Label;
    };

    template<class T>
    class TypedPropertyHandle final : public PropertyHandle
    {
    public:
        // An empty read means the target has expired. Writes to an expired target are ignored.
        TypedPropertyHandle(std::function<std::optional<T>()> read, std::function<void(const T&)> write)
            : m_read(std::move(read))
            , m_write(std::move(write))
        {
        }

        virtual std::type_index GetValueType() const noexcept override
        {
            return typeid(T);
        }

        std::optional<T> Read() const
        {
            return m_read();
        }

        void Write(const T& value) const
        {
            m_write(value);
        }

    private:
        std::function<std::optional<T>()> m_read;
        std::function<void(const T&)> m_write;
    };

    LIBECLASS()
    class PropertyDrawer : public Object
    {
        GENERATED_BODY()

    public:
        virtual std::type_index GetValueType() const noexcept = 0;
        virtual void Build(PropertiesEditor& view, const PropertyHandle& property) const = 0;
    };

    class PropertyDrawerRegistry
    {
    public:
        using DrawField = void (*)(PropertiesEditor&, const PropertyHandle&);

        void RegisterAssembly(const Assembly& assembly);
        void Build(PropertiesEditor& view, const PropertyHandle& property, DrawField custom = nullptr) const;

    private:
        std::unordered_map<std::type_index, SharedRef<PropertyDrawer>> m_drawers;
    };

    LIBECLASS()
    class FloatPropertyDrawer final : public PropertyDrawer
    {
        GENERATED_BODY()

    public:
        virtual std::type_index GetValueType() const noexcept override;
        virtual void Build(PropertiesEditor& view, const PropertyHandle& property) const override;
        static void BuildNumber(PropertiesEditor& view, const PropertyHandle& property, double dragStep);
    };
}
