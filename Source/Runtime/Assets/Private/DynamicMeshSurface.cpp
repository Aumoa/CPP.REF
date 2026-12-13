#include "DynamicMeshSurface.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace libe
{
    namespace
    {
        struct Corner
        {
            uint32_t Section;
            uint32_t Index;
            auto operator<=>(const Corner&) const = default;
        };

        struct Vertex
        {
            Vector3f Position{};
            std::vector<Corner> Corners;
        };

        void Validate(const DynamicMeshSection& section)
        {
            const auto& mesh = section.Geometry;
            const auto count = mesh.Positions.size();
            if (section.SourceVertexIds.size() != count || mesh.Indices.empty() || mesh.Indices.size() % 3 != 0 ||
                mesh.Indices.size() > std::numeric_limits<uint32_t>::max() ||
                (!mesh.Uv0.empty() && mesh.Uv0.size() != count) ||
                (!mesh.Colors0.empty() && mesh.Colors0.size() != count) ||
                std::ranges::any_of(mesh.Indices, [count](uint32_t index)
                {
                    return index >= count;
                }))
            {
                throw std::invalid_argument("Invalid dynamic mesh triangle list or channels.");
            }
        }

        uint32_t SourceId(const DynamicMeshSection& source, uint32_t corner)
        {
            return source.SourceVertexIds[source.Geometry.Indices[corner]];
        }

        struct SectionChanges
        {
            std::shared_ptr<DynamicMeshSnapshot> Snapshot;
            std::unordered_map<uint32_t, std::shared_ptr<DynamicMeshPage>> Pages;
        };
    }

    struct DynamicMeshState
    {
        uint64_t Revision = 0;
        std::vector<std::shared_ptr<const DynamicMeshSnapshot>> Sections;
        std::unordered_map<uint32_t, Vertex> Vertices;
    };

    DynamicMeshSurface::DynamicMeshSurface(std::vector<DynamicMeshSection> sections)
        : m_state(std::make_shared<DynamicMeshState>())
    {
        if (sections.empty() || sections.size() > std::numeric_limits<uint32_t>::max())
        {
            throw std::invalid_argument("Invalid dynamic mesh section count.");
        }
        m_state->Sections.resize(sections.size());
        auto update = BeginUpdate();
        for (uint32_t i = 0; i < sections.size(); ++i)
        {
            update.ReplaceSection(i, std::move(sections[i]));
        }
        update.Commit();
    }

    DynamicMeshUpdate DynamicMeshSurface::BeginUpdate()
    {
        return DynamicMeshUpdate(m_state);
    }

    std::shared_ptr<const DynamicMeshSnapshot> DynamicMeshSurface::GetSection(uint32_t section) const
    {
        return m_state->Sections.at(section);
    }

    DynamicMeshUpdate::DynamicMeshUpdate(const std::shared_ptr<DynamicMeshState>& state)
        : m_state(state)
        , m_revision(state->Revision)
    {
    }

    void DynamicMeshUpdate::SetPositions(std::span<const DynamicMeshPositionEdit> edits)
    {
        for (const auto& edit : edits)
        {
            m_edits.push_back({edit.Vertex, edit.Position, false});
        }
    }

    void DynamicMeshUpdate::SetHeights(std::span<const HeightFieldEdit> edits)
    {
        for (const auto& edit : edits)
        {
            m_edits.push_back({edit.Vertex, Vector3f(0, edit.Height, 0), true});
        }
    }

    void DynamicMeshUpdate::ReplaceSection(uint32_t section, DynamicMeshSection source)
    {
        Validate(source);
        source.Geometry.Normals.clear();
        auto replacement = std::make_shared<const DynamicMeshSection>(std::move(source));
        for (auto& [id, previous] : m_replacements)
        {
            if (id == section)
            {
                previous = std::move(replacement);
                return;
            }
        }
        m_replacements.emplace_back(section, std::move(replacement));
    }

    bool DynamicMeshUpdate::Commit()
    {
        const auto state = m_state.lock();
        if (!state || state->Revision != m_revision)
        {
            return false;
        }

        // Stage only touched incidences. Removing old corners first allows a vertex
        // to move between sections in one transaction without leaving a stale fan.
        const uint64_t revision = m_revision + 1;
        std::unordered_map<uint32_t, SectionChanges> changes;
        std::unordered_map<uint32_t, Vertex> staged;
        const auto stage = [&](uint32_t id) -> Vertex&
        {
            const auto [entry, inserted] = staged.try_emplace(id);
            if (inserted)
            {
                const auto previous = state->Vertices.find(id);
                if (previous != state->Vertices.end())
                {
                    entry->second = previous->second;
                }
            }
            return entry->second;
        };

        for (const auto& [section, source] : m_replacements)
        {
            const auto& old = state->Sections.at(section);
            if (old)
            {
                for (const auto id : old->Source->SourceVertexIds)
                {
                    std::erase_if(stage(id).Corners, [section](Corner corner)
                    {
                        return corner.Section == section;
                    });
                }
            }
            auto& next = changes[section].Snapshot;
            next = std::make_shared<DynamicMeshSnapshot>();
            next->Source = source;
            next->Minimum = Vector3f(std::numeric_limits<float>::infinity());
            next->Maximum = Vector3f(-std::numeric_limits<float>::infinity());
            next->Pages.resize((source->Geometry.Indices.size() + DynamicMeshPage::kSize - 1) / DynamicMeshPage::kSize);
        }

        std::unordered_set<uint32_t> conflicting;
        std::unordered_set<uint32_t> conflictingHorizontal;
        for (const auto& [section, source] : m_replacements)
        {
            const auto& mesh = source->Geometry;
            for (uint32_t i = 0; i < mesh.Indices.size(); ++i)
            {
                const auto id = SourceId(*source, i);
                auto& vertex = stage(id);
                const auto& position = mesh.Positions[mesh.Indices[i]];
                if (vertex.Corners.empty())
                {
                    vertex.Position = position;
                }
                else if (vertex.Position != position)
                {
                    conflicting.insert(id);
                    if (vertex.Position[0] != position[0] || vertex.Position[2] != position[2])
                    {
                        conflictingHorizontal.insert(id);
                    }
                }
                vertex.Corners.push_back({section, i});
            }
        }

        for (const auto& edit : m_edits)
        {
            auto& vertex = stage(edit.Vertex);
            if (vertex.Corners.empty())
            {
                throw std::invalid_argument("Unknown dynamic mesh vertex ID.");
            }
            if (edit.HeightOnly)
            {
                vertex.Position[1] = edit.Position[1];
            }
            else
            {
                vertex.Position = edit.Position;
                conflictingHorizontal.erase(edit.Vertex);
            }
            conflicting.erase(edit.Vertex);
        }
        if (!conflicting.empty() || !conflictingHorizontal.empty())
        {
            throw std::invalid_argument("Shared dynamic mesh positions disagree.");
        }

        const auto vertexAt = [&](uint32_t id) -> const Vertex&
        {
            const auto found = staged.find(id);
            return found == staged.end() ? state->Vertices.at(id) : found->second;
        };
        const auto sourceAt = [&](uint32_t section) -> const DynamicMeshSection&
        {
            const auto found = changes.find(section);
            return *(found == changes.end() ? state->Sections[section] : found->second.Snapshot)->Source;
        };

        std::unordered_set<uint32_t> dirty;
        for (auto& [id, vertex] : staged)
        {
            if (!std::ranges::all_of(vertex.Position.Values, [](float value)
            {
                return std::isfinite(value);
            }))
            {
                throw std::invalid_argument("Non-finite dynamic mesh position.");
            }
            if (!m_replacements.empty())
            {
                std::ranges::sort(vertex.Corners);
            }
            dirty.insert(id);
            for (const auto corner : vertex.Corners)
            {
                const auto& source = sourceAt(corner.Section);
                const auto first = corner.Index - corner.Index % 3;
                for (uint32_t j = 0; j < 3; ++j)
                {
                    dirty.insert(SourceId(source, first + j));
                }
            }
        }

        // Accumulate unnormalized face normals in stable section/triangle order.
        for (const auto id : dirty)
        {
            const auto& vertex = vertexAt(id);
            Vector3f normal{};
            for (const auto corner : vertex.Corners)
            {
                const auto& source = sourceAt(corner.Section);
                const auto first = corner.Index - corner.Index % 3;
                const auto a = vertexAt(SourceId(source, first)).Position;
                const auto b = vertexAt(SourceId(source, first + 1)).Position;
                const auto c = vertexAt(SourceId(source, first + 2)).Position;
                normal = normal + Vector3f::Cross(b - a, c - a);
            }
            const float length = normal.Length();
            normal = length > 0 && std::isfinite(length) ? normal / length : Vector3f{};

            uint32_t lastSection = std::numeric_limits<uint32_t>::max();
            for (const auto corner : vertex.Corners)
            {
                const bool first = lastSection != corner.Section;
                lastSection = corner.Section;
                const auto pageIndex = corner.Index / DynamicMeshPage::kSize;
                const auto offset = corner.Index % DynamicMeshPage::kSize;
                const auto& old = state->Sections[corner.Section];
                const auto& source = sourceAt(corner.Section);
                const bool replace = !old || old->Source.get() != &source;
                const auto* previous = replace ? nullptr : old->Pages[pageIndex].get();
                const bool moved = !previous || previous->Positions[offset] != vertex.Position;
                if (!moved && previous->Normals[offset] == normal)
                {
                    continue;
                }

                auto& change = changes[corner.Section];
                if (!change.Snapshot)
                {
                    change.Snapshot = std::make_shared<DynamicMeshSnapshot>(*old);
                }
                auto& next = *change.Snapshot;
                auto& page = change.Pages[pageIndex];
                if (!page)
                {
                    page = previous ? std::make_shared<DynamicMeshPage>(*previous) : std::make_shared<DynamicMeshPage>();
                    page->Revision = revision;
                    next.Pages[pageIndex] = page;
                }
                page->Positions[offset] = vertex.Position;
                page->Normals[offset] = normal;
                if (first && source.PreferCompute)
                {
                    page->FanRevisions[offset] = revision;
                    const auto bit = 1u << offset;
                    const bool shared = vertex.Corners.front().Section != vertex.Corners.back().Section;
                    page->SharedFans = shared ? page->SharedFans | bit : page->SharedFans & ~bit;
                }
                next.Revision = revision;
                if (moved)
                {
                    next.PositionRevision = revision;
                    for (std::size_t axis = 0; axis < 3; ++axis)
                    {
                        next.Minimum[axis] = std::min(next.Minimum[axis], vertex.Position[axis]);
                        next.Maximum[axis] = std::max(next.Maximum[axis], vertex.Position[axis]);
                    }
                }
            }
        }

        if (!changes.empty())
        {
            if (m_replacements.empty())
            {
                for (const auto& [id, vertex] : staged)
                {
                    state->Vertices.at(id).Position = vertex.Position;
                }
            }
            else
            {
                state->Vertices.reserve(state->Vertices.size() + staged.size());
                for (const auto& [id, vertex] : staged)
                {
                    state->Vertices.erase(id);
                }
                std::erase_if(staged, [](const auto& entry)
                {
                    return entry.second.Corners.empty();
                });
                state->Vertices.merge(staged);
            }
            for (auto& [section, change] : changes)
            {
                state->Sections[section] = std::move(change.Snapshot);
            }
            state->Revision = revision;
        }
        m_state.reset();
        return true;
    }
}
