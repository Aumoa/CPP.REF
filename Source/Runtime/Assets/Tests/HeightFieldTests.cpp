#include "HeightField.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace
{
    using namespace libe;

    void Require(bool valid, const char* message)
    {
        if (!valid)
        {
            throw std::runtime_error(message);
        }
    }

    struct SurfaceMeasure
    {
        double Area = 0;
        double Volume = 0;
    };

    SurfaceMeasure Measure(const HeightField& field)
    {
        const auto vertices = field.GetVertices();
        const auto& plan = *field.GetPlan();
        std::map<std::array<HeightFieldVertexId, 2>, int> edgeUses;
        SurfaceMeasure total;
        for (HeightFieldChunkId chunk = 0; chunk < plan.ChunksX * plan.ChunksZ; ++chunk)
        {
            for (const auto triangle : field.GetChunkTriangles(chunk))
            {
                const auto a = vertices[triangle[0]].Position;
                const auto b = vertices[triangle[1]].Position;
                const auto c = vertices[triangle[2]].Position;
                const double area = ((b[2] - a[2]) * (c[0] - a[0]) -
                    (b[0] - a[0]) * (c[2] - a[2])) * 0.5;
                Require(area > 0, "Height field contains a degenerate or reversed triangle.");
                total.Area += area;
                total.Volume += area * (a[1] + double(b[1]) + c[1]) / 3;
                for (std::size_t side = 0; side < 3; ++side)
                {
                    const auto from = triangle[side];
                    const auto to = triangle[(side + 1) % 3];
                    ++edgeUses[{std::min(from, to), std::max(from, to)}];
                }
            }
        }
        for (auto [edge, count] : edgeUses)
        {
            const auto a = vertices[edge[0]].Position;
            const auto b = vertices[edge[1]].Position;
            const bool outer = (a[0] == b[0] && (a[0] == 0 || a[0] == plan.CellsX)) ||
                (a[2] == b[2] && (a[2] == 0 || a[2] == plan.CellsZ));
            Require(count == (outer ? 1 : 2), "A height field edge has a crack or duplicate face.");
        }
        return total;
    }

    void CheckLocalizedEdits()
    {
        constexpr uint32_t width = 10;
        constexpr uint32_t depth = 5;
        std::vector<Vector3f> positions;
        for (uint32_t z = 0; z <= depth; ++z)
        {
            for (uint32_t x = 0; x <= width; ++x)
            {
                positions.emplace_back(x, float(x) * z * 0.125f, z);
            }
        }

        const HeightFieldSource source{width, depth, Vector2<double>(width, depth), positions};
        const HeightFieldSettings settings{1.0, 0.2, 2};
        HeightField field;
        Require(field.TryRebuild(source, settings).has_value(), "Height field rebuild failed.");
        Require(field.GetPlan()->MaxLevel == 3 && field.GetPlan()->FinestNominalSpacing == 0.125 &&
            field.GetVertices().size() == positions.size(), "Rebuild did not allocate just the base grid.");
        const auto initial = Measure(field);
        Require(initial.Area == 50, "Unexpected initial projected area.");

        const auto first = field.Refine({Vector2f(1.9, 2.1), Vector2f(2.1, 2.6)}, 0.2);
        Require(first && first->SelectedChunks == std::vector<HeightFieldChunkId>{5, 6} &&
            std::ranges::find(first->ChangedChunks, HeightFieldChunkId(5)) != first->ChangedChunks.end(),
            "Refinement did not select the two chunks crossed by the request.");
        Require(field.GetChunkTriangles(7).size() < field.GetChunkTriangles(6).size() &&
            field.GetChunkTriangles(8).size() == 8,
            "Refinement did not keep the neighbor transitional and the distant chunk at base resolution.");
        const auto refined = Measure(field);
        Require(refined.Area == initial.Area && std::abs(refined.Volume - initial.Volume) < 1e-9,
            "Refinement changed projected area or volume.");

        const auto vertices = field.GetVertices();
        const auto seam = std::ranges::find_if(vertices, [](const HeightFieldVertex& vertex)
        {
            return vertex.Position[0] == 4 && vertex.Position[2] == 2.125f;
        });
        Require(seam != vertices.end(), "Refinement did not create the expected seam vertex.");
        const auto id = static_cast<HeightFieldVertexId>(seam - vertices.begin());
        const std::array edits{HeightFieldEdit{id, -1}};
        const auto edited = field.ApplyHeights(edits);
        Require(edited && *edited == std::vector<HeightFieldChunkId>{6, 7} &&
            field.SampleHeight(Vector2f(4, 2.125f)) == -1,
            "Editing a seam did not update both chunks and the height query.");

        const auto prior = Measure(field);
        Require(prior.Volume < refined.Volume, "The height edit did not reduce the integrated surface.");
        const auto coarse = field.Refine({Vector2f(1.9, 2.1), Vector2f(2.1, 2.6)}, 1.0);
        Require(coarse && coarse->ChangedChunks.empty(), "A coarse request modified a fine surface.");
        const auto other = field.Refine({Vector2f(9, 4.5), Vector2f(9.5, 4.7)}, 0.37);
        Require(other && other->SelectedChunks == std::vector<HeightFieldChunkId>{14} &&
            field.GetChunkTriangles(3).size() == 8, "A distant refinement over-refined an unrelated chunk.");
        // Chunk 7 contains a transition from the first refinement. Filling it in
        // after an edit must preserve the surface across its changing border.
        const auto transition = field.Refine({Vector2f(4.5, 2.5), Vector2f(4.5, 2.5)}, 0.2);
        const auto after = Measure(field);
        Require(transition && after.Area == prior.Area && std::abs(after.Volume - prior.Volume) < 1e-7 &&
            field.GetVertices()[id].Position[1] == -1 && field.SampleHeight(Vector2f(4, 2.125f)) == -1,
            "Later refinements discarded a height edit or modified the transition surface.");
        Require(!field.SampleHeight(Vector2f(-1, 2)), "Height query accepted a point outside the surface.");

        const std::array invalidEdits{HeightFieldEdit{id, 4}, HeightFieldEdit{id, 8}};
        const auto invalidBatch = field.ApplyHeights(invalidEdits);
        Require(!invalidBatch && invalidBatch.error() == HeightFieldError::InvalidEdit &&
            field.GetVertices()[id].Position[1] == -1, "Invalid batch applied a partial height edit.");
        const auto invalidBuild = field.TryRebuild(source, {1, 2, 2});
        Require(!invalidBuild && invalidBuild.error() == HeightFieldError::InvalidSettings &&
            field.GetVertices()[id].Position[1] == -1, "Invalid rebuild replaced the live surface.");
        const auto oversized = HeightField::Plan(source, {1, 1e-30, 2});
        Require(!oversized && oversized.error() == HeightFieldError::SizeOverflow,
            "Height field accepted an unrepresentable refinement depth.");

        const auto full = field.Refine({Vector2f(0, 0), Vector2f(width, depth)}, 0.2);
        const auto atLimit = Measure(field);
        Require(full && field.GetVertices().size() == (width * 8 + 1) * (depth * 8 + 1) &&
            atLimit.Area == prior.Area && std::abs(atLimit.Volume - prior.Volume) < 1e-7,
            "Refining the entire field introduced duplicate vertices or altered the edited surface.");
    }

    void CheckSourceResamplingAndPlan()
    {
        const std::array positions
        {
            Vector3f(-0.01f, 0, -0.02f), Vector3f(1.03f, 1, 0.02f),
            Vector3f(0.02f, 3, 1.01f), Vector3f(1.04f, 11, 1.05f)
        };
        const std::array uv{Vector2f(0, 0), Vector2f(1, 0), Vector2f(0, 1), Vector2f(1, 1)};
        const HeightFieldSource source{1, 1, Vector2<double>(1, 1), positions, uv};
        HeightField field;
        Require(field.TryRebuild(source, {1, 0.1, 2}).has_value(), "Irregular source rebuild failed.");
        for (std::size_t i = 0; i < positions.size(); ++i)
        {
            Require(field.GetVertices()[i].Position == positions[i] && field.GetVertices()[i].Uv0 == uv[i],
                "Matching source resolution changed authored vertex data.");
        }
        Require(field.TryRebuild(source, {0.5, 0.1, 2}).has_value(), "Source resampling failed.");
        Require(field.GetVertices()[4].Position.NearlyEquals((positions[1] + positions[2]) * 0.5f) &&
            field.GetVertices()[4].Uv0 == Vector2f(0.5, 0.5) && field.GetVertices().back().Position == positions.back(),
            "Source resampling did not interpolate the authored diagonal or preserve the corner.");

        HeightFieldSource larger = source;
        larger.NominalSize = Vector2<double>(21, 28);
        const auto base = HeightField::Plan(larger, {0.1, 0.02, 8});
        const auto finer = HeightField::Plan(larger, {0.08, 0.02, 8});
        Require(base && base->CellsX == 210 && base->CellsZ == 280 && base->MaxLevel == 3 &&
            base->FinestNominalSpacing == 0.0125 && base->FullyRefinedBytes > 0 &&
            finer && finer->CellsX == 263 && finer->CellsZ == 350 && finer->MaxLevel == 2,
            "Plan did not report the expected spacing, cell and level counts.");
    }

    void CheckRefinementRollback()
    {
        constexpr float edge = 16'777'216;
        const std::array positions
        {
            Vector3f(edge - 32, 1, 0), Vector3f(edge, 1, 0), Vector3f(edge + 4, 1, 0),
            Vector3f(edge - 32, 1, 2), Vector3f(edge, 1, 2), Vector3f(edge + 4, 1, 2)
        };
        const HeightFieldSource source{2, 1, Vector2<double>(2, 1), positions};
        HeightField field;
        Require(field.TryRebuild(source, {1, 0.25, 1}).has_value(), "Precision fixture failed to build.");
        const auto first = field.GetChunkTriangles(0);
        const auto second = field.GetChunkTriangles(1);
        const auto failed = field.Refine({Vector2f(edge - 32, 0), Vector2f(edge + 4, 2)}, 0.25);
        Require(!failed && failed.error() == HeightFieldError::GeometryPrecision &&
            field.GetVertices().size() == 6 && field.GetChunkTriangles(0) == first &&
            field.GetChunkTriangles(1) == second, "A failed refinement left partially split geometry.");
        Require(field.Refine({Vector2f(edge - 32, 1), Vector2f(edge - 16, 1)}, 0.5).has_value(),
            "The height field could not refine after a rolled-back operation.");
    }
}

#if LIBE_TEST_SUITE
int RunHeightFieldTests()
#else
int main()
#endif
{
    CheckLocalizedEdits();
    CheckSourceResamplingAndPlan();
    CheckRefinementRollback();
    return 0;
}
