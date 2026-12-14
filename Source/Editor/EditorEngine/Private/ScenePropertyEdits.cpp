#include "SceneEdits.h"
#include "AssetRegistry.h"
#include "EditHistory.h"
#include "PlatformProcess.h"
#include "ScriptComponentInspectorBridge.h"
#include <algorithm>
#include <map>

namespace libe
{
    namespace
    {
        using FieldPath = std::vector<std::string>;
        using SerializedFields = std::map<FieldPath, std::vector<std::byte>>;

        // The normal serializer supplies field paths. Keep the encoded values in memory
        // so sparse replay can omit unchanged fields without losing floating-point bits.
        class FieldArchive final : public Archive
        {
        public:
            FieldArchive() noexcept : Archive(ArchiveMode::Saving)
            {
            }

            explicit FieldArchive(const SerializedFields& input) noexcept : Archive(ArchiveMode::Loading), m_input(&input)
            {
            }

            SerializedFields TakeFields()
            {
                return std::move(m_output);
            }

            virtual std::size_t GetPosition() const noexcept override
            {
                return m_position;
            }

            virtual void WriteBytes(std::span<const std::byte> bytes) override
            {
                if (!bytes.empty())
                {
                    auto& field = m_output[m_path];
                    field.insert(field.end(), bytes.begin(), bytes.end());
                    m_position += bytes.size();
                }
            }

            virtual void ReadBytes(std::span<std::byte> bytes) override
            {
                if (bytes.empty())
                {
                    return;
                }
                const auto& field = m_input->at(m_path);
                auto& offset = m_offsets.back();
                if (bytes.size() > field.size() - offset)
                {
                    throw std::runtime_error("An edit field has a different serialized size.");
                }
                std::ranges::copy(std::span(field).subspan(offset, bytes.size()), bytes.begin());
                offset += bytes.size();
                m_position += bytes.size();
            }

        protected:
            virtual bool BeginField(std::string_view name) override
            {
                m_path.emplace_back(name);
                if (m_input)
                {
                    const auto entry = m_input->lower_bound(m_path);
                    if (entry == m_input->end() || entry->first.size() < m_path.size() ||
                        !std::ranges::equal(m_path, std::span(entry->first).first(m_path.size())))
                    {
                        m_path.pop_back();
                        return false;
                    }
                }
                m_offsets.push_back(0);
                return true;
            }

            virtual void EndField() noexcept override
            {
                m_offsets.pop_back();
                m_path.pop_back();
            }

        private:
            const SerializedFields* m_input = nullptr;
            SerializedFields m_output;
            FieldPath m_path;
            std::vector<std::size_t> m_offsets = std::vector<std::size_t>(1);
            std::size_t m_position = 0;
        };

        struct FieldDelta
        {
            SerializedFields Before;
            SerializedFields After;

            const SerializedFields& At(bool redo) const noexcept
            {
                return redo ? After : Before;
            }
        };

        FieldDelta CompareFields(const SerializedFields& before, const SerializedFields& after)
        {
            if (before.size() != after.size())
            {
                throw std::logic_error("The archive field layout changed during an edit.");
            }

            FieldDelta delta;
            for (const auto& [path, next] : after)
            {
                const auto& previous = before.at(path);
                if (previous != next)
                {
                    delta.Before.emplace(path, previous);
                    delta.After.emplace(path, next);
                }
            }
            return delta;
        }

        SerializedFields CaptureFields(Object& object)
        {
            FieldArchive archive;
            object.Serialize(archive);
            return archive.TakeFields();
        }

        void ApplyFields(Object& object, const SerializedFields& fields, const AssetRegistry* assets)
        {
            if (!fields.empty())
            {
                FieldArchive archive(fields);
                archive.SetReadContext(assets);
                object.Serialize(archive);
            }
        }

        SerializedFields CaptureTransform(Transformf value)
        {
            FieldArchive archive;
            archive.Schema(GetArchiveSchema<Transformf>(), [&]
            {
                SerializeArchive(archive, value);
            });
            return archive.TakeFields();
        }

        struct PropertyState
        {
            SerializedFields Native;
            SharedPtr<InspectorScriptState> Managed;
        };

        struct PropertyDelta
        {
            FieldDelta Native;
            SharedPtr<InspectorScriptState> Managed;
        };

        PropertyState CaptureProperties(Object& object, ScriptComponentInspectorBridge* inspector)
        {
            return PropertyState
            {
                .Native = CaptureFields(object),
                .Managed = object.GetManagedType() && inspector ? inspector->CaptureState(object) : nullptr,
            };
        }

        PropertyDelta CompareProperties(const PropertyState& before, const PropertyState& after,
            ScriptComponentInspectorBridge* inspector)
        {
            return PropertyDelta
            {
                .Native = CompareFields(before.Native, after.Native),
                .Managed = before.Managed || after.Managed ? inspector->CreateDelta(before.Managed, after.Managed) : nullptr,
            };
        }

        void ReplayProperties(Object& object, const PropertyDelta& delta, bool redo,
            ScriptComponentInspectorBridge* inspector, const AssetRegistry* assets)
        {
            const auto& fields = delta.Native.At(redo);
            if (!delta.Managed)
            {
                ApplyFields(object, fields, assets);
                return;
            }

            const auto original = CaptureFields(object);
            auto desired = original;
            for (const auto& [path, value] : fields)
            {
                desired.at(path) = value;
            }

            try
            {
                inspector->RestoreState(object, delta.Managed, redo);
                // Managed setters may write native fields. Repair only the values that now differ.
                ApplyFields(object, CompareFields(CaptureFields(object), desired).After, assets);
            }
            catch (...)
            {
                ApplyFields(object, CompareFields(CaptureFields(object), original).After, assets);
                throw;
            }
        }
    }

    void SceneEdits::TrackObjectEdits(PropertiesEditor& view, std::size_t firstRow, const SharedRef<Object>& target)
    {
        view.TrackEdits(firstRow, [this, target = WeakPtr<Object>(target)] -> PropertiesEditor::EditCallbacks
        {
            try
            {
                const auto object = target.Lock();
                if (!object)
                {
                    return PropertiesEditor::EditCallbacks
                    {
                        .CanEdit = false,
                    };
                }

                const auto id = GetId(object.AsRef());
                const auto before = std::make_shared<const PropertyState>(CaptureProperties(*object, m_inspector));
                return PropertiesEditor::EditCallbacks
                {
                    .Commit = [this, id, before]
                    {
                        if (const auto edited = Resolve(id))
                        {
                            auto delta = CompareProperties(*before, CaptureProperties(*edited, m_inspector), m_inspector);
                            if (delta.Native.Before.empty() && !delta.Managed)
                            {
                                return;
                            }
                            m_history.Record(EditHistory::Scope::Scene, [this, id]
                            {
                                return static_cast<bool>(Resolve(id));
                            }, [this, id, delta = std::move(delta)](bool redo)
                            {
                                const auto assets = m_assets.lock();
                                ReplayProperties(*Resolve(id), delta, redo, m_inspector, assets.get());
                            });
                        }
                    },
                    .Cancel = [this, id, before]
                    {
                        if (const auto edited = Resolve(id))
                        {
                            const auto delta = CompareProperties(*before, CaptureProperties(*edited, m_inspector), m_inspector);
                            const auto assets = m_assets.lock();
                            ReplayProperties(*edited, delta, false, m_inspector, assets.get());
                        }
                    },
                };
            }
            catch (const std::exception& error)
            {
                PlatformProcess::WriteError(error.what());
                return PropertiesEditor::EditCallbacks
                {
                    .CanEdit = false,
                };
            }
        });
    }

    void SceneEdits::RecordTransform(const WeakPtr<Actor>& target, const Transformf& before, const Transformf& after)
    {
        const auto actor = target.Lock();
        if (!actor)
        {
            return;
        }

        auto delta = CompareFields(CaptureTransform(before), CaptureTransform(after));
        if (delta.Before.empty())
        {
            return;
        }
        const auto id = GetId(actor.AsRef());
        m_history.Record(EditHistory::Scope::Scene, [this, id]
        {
            return static_cast<bool>(Resolve(id));
        }, [this, id, delta = std::move(delta)](bool redo)
        {
            const auto actor = static_pointer_cast<Actor>(Resolve(id));
            auto transform = actor->GetTransform();
            FieldArchive archive(delta.At(redo));
            archive.Schema(GetArchiveSchema<Transformf>(), [&]
            {
                SerializeArchive(archive, transform);
            });
            actor->SetTransform(transform);
        });
    }
}
