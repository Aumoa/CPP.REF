#pragma once

#include "AssetRef.h"
#include "SharedRef.h"
#include "PropertiesEditor.h"
#include <functional>
#include <memory>
#include <optional>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include "PropertyDrawer.generated.h"

namespace libe
{
    class AssetRegistry;
    class Material;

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
        void SetAssetRegistry(const std::shared_ptr<AssetRegistry>& assets);
        template<class T>
        void BuildAssetReference(PropertiesEditor& view, const TypedPropertyHandle<AssetRef<T>>& property) const
        {
            BuildAssetPicker(view, property.Label, kAssetRefType<T>, [property]
            {
                const auto value = property.Read();
                return value ? value->GetGuid() : std::string();
            }, [property](std::string_view guid)
            {
                property.Write(AssetRef<T>(guid));
            });
        }

        void BuildAssetReference(PropertiesEditor& view, const TypedPropertyHandle<SharedPtr<Material>>& property) const;
        bool TryBuild(PropertiesEditor& view, const PropertyHandle& property) const;
        void Build(PropertiesEditor& view, const PropertyHandle& property, DrawField custom = nullptr) const;

        template<class T>
        void BuildValue(PropertiesEditor& view, const TypedPropertyHandle<T>& property) const
        {
            if (TryBuild(view, property))
            {
                return;
            }

            auto binding = Bind(view, property);
            if constexpr (std::same_as<T, bool>)
            {
                view.AddCheckbox(property.Label, std::move(binding));
            }
            else if constexpr (std::same_as<T, String>)
            {
                view.AddText(property.Label, std::move(binding));
            }
            else
            {
                view.AddRow(property.Label,
                {
                    PropertiesEditor::NumberField
                    {
                        .Binding = std::move(binding),
                    },
                });
            }
        }

        template<class T>
        static PropertiesEditor::ValueBinding<T> Bind(PropertiesEditor& view, const TypedPropertyHandle<T>& property)
        {
            auto read = [property]
            {
                return property.Read().value_or(T());
            };
            view.Observe([read, previous = read()]() mutable
            {
                const auto value = read();
                return std::exchange(previous, value) != value;
            });

            return PropertiesEditor::ValueBinding<T>
            {
                .Read = std::move(read),
                .Write = [property](T value)
                {
                    property.Write(value);
                },
            };
        }

    private:
        void BuildAssetPicker(PropertiesEditor& view, const String& label, std::string_view assetType,
            std::function<std::string()> readGuid,
            std::function<void(std::string_view)> assign) const;
        std::weak_ptr<AssetRegistry> m_assets;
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
