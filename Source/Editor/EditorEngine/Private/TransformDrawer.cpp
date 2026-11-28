#include "TransformDrawer.h"
#include "PropertiesEditor.h"
#include <array>
#include <cmath>
#include <memory>
#include <numbers>

namespace libe
{
    namespace
    {
        constexpr std::array<char16_t, 3> kAxes
        {
            u'X', u'Y', u'Z',
        };
        // Field IDs are shared with the authored TransformDrawerLayout API.
        enum class TransformField
        {
            Position,
            Rotation,
            Scale,
        };

        // Local Euler angles in X, Y, Z order (qZ * qY * qX). At gimbal lock, keep Z at zero.
        Vector3f GetRotationDegrees(const Quaternionf& rotation) noexcept
        {
            const double x = rotation.Imaginary[0];
            const double y = rotation.Imaginary[1];
            const double z = rotation.Imaginary[2];
            const double w = rotation.W;
            const auto norm = x * x + y * y + z * z + w * w;
            const auto cosineY = std::hypot(norm - 2 * (y * y + z * z), 2 * (x * y + w * z));
            const auto angleY = std::atan2(2 * (w * y - x * z), cosineY);
            constexpr double kToDegrees = 180 / std::numbers::pi;
            if (cosineY <= 1e-6 * norm)
            {
                return Vector3f(static_cast<float>(std::remainder(2 * std::atan2(x, w) * kToDegrees, 360.0)),
                    static_cast<float>(angleY * kToDegrees), 0);
            }

            const auto angleX = std::atan2(2 * (w * x + y * z), norm - 2 * (x * x + y * y));
            const auto angleZ = std::atan2(2 * (w * z + x * y), norm - 2 * (y * y + z * z));
            return Vector3f(static_cast<float>(angleX * kToDegrees), static_cast<float>(angleY * kToDegrees),
                static_cast<float>(angleZ * kToDegrees));
        }

        Quaternionf MakeRotation(const Vector3f& degrees) noexcept
        {
            constexpr double kToHalfRadians = std::numbers::pi / 360;
            const auto x = std::remainder(static_cast<double>(degrees[0]), 360.0) * kToHalfRadians;
            const auto y = std::remainder(static_cast<double>(degrees[1]), 360.0) * kToHalfRadians;
            const auto z = std::remainder(static_cast<double>(degrees[2]), 360.0) * kToHalfRadians;
            return Quaternionf(0, 0, static_cast<float>(std::sin(z)), static_cast<float>(std::cos(z))) *
                Quaternionf(0, static_cast<float>(std::sin(y)), 0, static_cast<float>(std::cos(y))) *
                Quaternionf(static_cast<float>(std::sin(x)), 0, 0, static_cast<float>(std::cos(x)));
        }

        struct RotationFields
        {
            Quaternionf Rotation;
            Vector3f Degrees;
        };

        void AddVectorFields(PropertiesEditor& view, String label, const TypedPropertyHandle<Transformf>& property,
            Vector3f Transformf::* member)
        {
            std::vector<PropertiesEditor::NumberField> fields;
            fields.reserve(kAxes.size());
            for (std::size_t axis = 0; axis < kAxes.size(); ++axis)
            {
                fields.push_back(PropertiesEditor::NumberField
                {
                    .Label = String(kAxes[axis]),
                    .Binding = PropertiesEditor::NumberBinding<float>
                    {
                        .Read = [property, member, axis]
                        {
                            const auto transform = property.Read();
                            return transform ? ((*transform).*member)[axis] : 0.0f;
                        },
                        .Write = [property, member, axis](float value)
                        {
                            if (auto transform = property.Read())
                            {
                                ((*transform).*member)[axis] = value;
                                property.Write(*transform);
                            }
                        },
                    },
                });
            }
            view.AddRow(std::move(label), std::move(fields));
        }

        void AddRotationFields(PropertiesEditor& view, const TypedPropertyHandle<Transformf>& property)
        {
            // The rows share per-property Euler display state for as long as this view exists.
            const auto cached = std::make_shared<std::optional<RotationFields>>();
            const auto readRotation = [cached](const Quaternionf& rotation)
            {
                if (!*cached || (*cached)->Rotation != rotation)
                {
                    *cached = RotationFields
                    {
                        .Rotation = rotation,
                        .Degrees = GetRotationDegrees(rotation),
                    };
                }
                return **cached;
            };

            std::vector<PropertiesEditor::NumberField> fields;
            fields.reserve(kAxes.size());
            for (std::size_t axis = 0; axis < kAxes.size(); ++axis)
            {
                fields.push_back(PropertiesEditor::NumberField
                {
                    .Label = String(kAxes[axis]),
                    .Binding = PropertiesEditor::NumberBinding<float>
                    {
                        .Read = [property, readRotation, axis]
                        {
                            const auto transform = property.Read();
                            return transform ? readRotation(transform->Rotation).Degrees[axis] : 0.0f;
                        },
                        .Write = [property, readRotation, cached, axis](float value)
                        {
                            if (auto transform = property.Read())
                            {
                                auto angles = readRotation(transform->Rotation).Degrees;
                                angles[axis] = value;
                                transform->Rotation = MakeRotation(angles);
                                property.Write(*transform);
                                *cached = RotationFields
                                {
                                    .Rotation = transform->Rotation,
                                    .Degrees = angles,
                                };
                            }
                        },
                    },
                    .DragStep = 1,
                    .CaptureRestore = [property, readRotation, cached]() -> PropertiesEditor::Restore
                    {
                        const auto transform = property.Read();
                        if (!transform)
                        {
                            return {};
                        }

                        const auto original = readRotation(transform->Rotation);
                        return [property, cached, original]
                        {
                            if (auto current = property.Read())
                            {
                                current->Rotation = original.Rotation;
                                property.Write(*current);
                                *cached = original;
                            }
                        };
                    },
                });
            }
            view.AddRow(String(u"Rotation"), std::move(fields));
        }
    }

    std::type_index TransformDrawer::GetValueType() const noexcept
    {
        return typeid(Transformf);
    }

    void TransformDrawer::Build(PropertiesEditor& view, const PropertyHandle& property) const
    {
        constexpr std::array fields
        {
            static_cast<int>(TransformField::Position),
            static_cast<int>(TransformField::Rotation),
            static_cast<int>(TransformField::Scale),
        };
        BuildFields(view, dynamic_cast<const TypedPropertyHandle<Transformf>&>(property), fields);
    }

    bool TransformDrawer::SupportsField(int field) noexcept
    {
        return field >= static_cast<int>(TransformField::Position) && field <= static_cast<int>(TransformField::Scale);
    }

    void TransformDrawer::BuildFields(PropertiesEditor& view, const TypedPropertyHandle<Transformf>& transform,
        std::span<const int> fields)
    {
        view.Observe([transform, displayed = std::optional<Transformf>()]() mutable
        {
            const auto next = transform.Read();
            const bool changed = next.has_value() != displayed.has_value() ||
                (next && displayed && (next->Position != displayed->Position ||
                    next->Rotation != displayed->Rotation || next->Scale != displayed->Scale));
            if (changed)
            {
                displayed = next;
            }
            return changed;
        });

        for (const auto field : fields)
        {
            switch (static_cast<TransformField>(field))
            {
            case TransformField::Position:
                AddVectorFields(view, String(u"Position"), transform, &Transformf::Position);
                break;
            case TransformField::Rotation:
                AddRotationFields(view, transform);
                break;
            case TransformField::Scale:
                AddVectorFields(view, String(u"Scale"), transform, &Transformf::Scale);
                break;
            }
        }
    }
}
