#include "HeightField.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <utility>

namespace libe
{
    namespace
    {
        constexpr auto NoNode = std::numeric_limits<uint32_t>::max();

        struct GridPoint
        {
            uint32_t X;
            uint32_t Z;
        };

        struct TriangleNode
        {
            HeightFieldTriangle Vertices;
            uint32_t Children = NoNode;
        };

        struct ChunkState
        {
            HeightFieldBounds Bounds;
            uint32_t RefinedDepth = 0;
        };

        struct CellRange
        {
            uint32_t First;
            uint32_t Last;
        };

        bool IsPositive(double value) noexcept
        {
            return std::isfinite(value) && value > 0;
        }

        bool IsFinite(Vector2f point) noexcept
        {
            return std::isfinite(point[0]) && std::isfinite(point[1]);
        }

        uint32_t DivideUp(uint32_t value, uint32_t divisor) noexcept
        {
            return value / divisor + (value % divisor != 0);
        }

        uint32_t FindLevel(double baseSpacing, double spacing, uint32_t limit) noexcept
        {
            uint32_t level = 0;
            while (baseSpacing > spacing && level < limit)
            {
                baseSpacing *= 0.5;
                ++level;
            }
            return level;
        }

        // Cells whose closed intervals contain the whole segment on this axis.
        CellRange ContainingCells(uint32_t a, uint32_t b, uint32_t scale, uint32_t count) noexcept
        {
            const uint32_t end = DivideUp(std::max(a, b), scale);
            return {end == 0 ? 0 : end - 1, std::min(std::min(a, b) / scale, count - 1)};
        }

        int64_t Cross(GridPoint a, GridPoint b, GridPoint c) noexcept
        {
            return (int64_t(b.X) - a.X) * (int64_t(c.Z) - a.Z) -
                (int64_t(b.Z) - a.Z) * (int64_t(c.X) - a.X);
        }

        Vector2f Project(Vector3f position) noexcept
        {
            return Vector2f(position[0], position[2]);
        }

        double Cross(Vector2f a, Vector2f b, Vector2f c) noexcept
        {
            return (double(b[0]) - a[0]) * (double(c[1]) - a[1]) -
                (double(b[1]) - a[1]) * (double(c[0]) - a[0]);
        }

        HeightFieldBounds PointBounds(Vector2f point) noexcept
        {
            return {point, point};
        }

        void Extend(HeightFieldBounds& bounds, Vector2f point) noexcept
        {
            bounds.Min = Vector2f(std::min(bounds.Min[0], point[0]), std::min(bounds.Min[1], point[1]));
            bounds.Max = Vector2f(std::max(bounds.Max[0], point[0]), std::max(bounds.Max[1], point[1]));
        }

        bool Overlaps(HeightFieldBounds a, HeightFieldBounds b) noexcept
        {
            return a.Min[0] <= b.Max[0] && b.Min[0] <= a.Max[0] &&
                a.Min[1] <= b.Max[1] && b.Min[1] <= a.Max[1];
        }

        void SortUnique(std::vector<HeightFieldChunkId>& chunks)
        {
            std::ranges::sort(chunks);
            chunks.erase(std::unique(chunks.begin(), chunks.end()), chunks.end());
        }

        template <typename VectorType>
        VectorType Interpolate(VectorType a, VectorType b, VectorType c, double wb, double wc) noexcept
        {
            VectorType result{};
            const double wa = 1 - wb - wc;
            for (std::size_t i = 0; i < result.Values.size(); ++i)
            {
                result[i] = static_cast<float>(a[i] * wa + b[i] * wb + c[i] * wc);
            }
            return result;
        }

        template <typename VectorType>
        VectorType Midpoint(VectorType a, VectorType b) noexcept
        {
            return Interpolate(a, b, b, 0.5, 0);
        }

        HeightFieldVertex SampleSource(HeightFieldSource source, const HeightFieldPlan& plan,
            uint32_t x, uint32_t z) noexcept
        {
            auto read = [&](uint32_t column, uint32_t row)
            {
                const std::size_t index = std::size_t(row) * (source.CellsX + 1) + column;
                return HeightFieldVertex
                {
                    source.Positions[index],
                    source.Uv0.empty() ? Vector2f{} : source.Uv0[index]
                };
            };

            const uint64_t sourceX = uint64_t(x) * source.CellsX;
            const uint64_t sourceZ = uint64_t(z) * source.CellsZ;
            if (sourceX % plan.CellsX == 0 && sourceZ % plan.CellsZ == 0)
            {
                return read(static_cast<uint32_t>(sourceX / plan.CellsX),
                    static_cast<uint32_t>(sourceZ / plan.CellsZ));
            }

            const auto column = std::min(static_cast<uint32_t>(sourceX / plan.CellsX), source.CellsX - 1);
            const auto row = std::min(static_cast<uint32_t>(sourceZ / plan.CellsZ), source.CellsZ - 1);
            const double u = double(sourceX - uint64_t(column) * plan.CellsX) / plan.CellsX;
            const double v = double(sourceZ - uint64_t(row) * plan.CellsZ) / plan.CellsZ;
            const auto across = read(column + 1, row);
            const auto down = read(column, row + 1);
            const bool lower = u + v <= 1;
            const auto corner = lower ? read(column, row) : read(column + 1, row + 1);
            const double wb = lower ? u : 1 - v;
            const double wc = lower ? v : 1 - u;
            return
            {
                Interpolate(corner.Position, across.Position, down.Position, wb, wc),
                Interpolate(corner.Uv0, across.Uv0, down.Uv0, wb, wc)
            };
        }

        bool IsValidSourceGeometry(HeightFieldSource source) noexcept
        {
            for (const auto position : source.Positions)
            {
                if (!IsFinite(Project(position)) || !std::isfinite(position[1]))
                {
                    return false;
                }
            }
            if (!std::ranges::all_of(source.Uv0, IsFinite))
            {
                return false;
            }

            const std::size_t width = std::size_t(source.CellsX) + 1;
            for (uint32_t z = 0; z < source.CellsZ; ++z)
            {
                for (uint32_t x = 0; x < source.CellsX; ++x)
                {
                    const std::size_t i = std::size_t(z) * width + x;
                    const auto a = Project(source.Positions[i]);
                    const auto b = Project(source.Positions[i + width]);
                    const auto c = Project(source.Positions[i + 1]);
                    const auto d = Project(source.Positions[i + width + 1]);
                    if (Cross(a, b, c) >= 0 || Cross(c, b, d) >= 0)
                    {
                        return false;
                    }
                }
            }
            return true;
        }
    }

    struct HeightField::State
    {
        HeightFieldPlan Plan;
        HeightFieldSettings Settings;
        uint32_t Scale;
        bool HasUv;
        std::vector<HeightFieldVertex> Vertices;
        std::vector<GridPoint> Points;
        std::vector<TriangleNode> Nodes;
        std::vector<ChunkState> Chunks;

        uint32_t Root(uint32_t x, uint32_t z) const noexcept
        {
            return (z * Plan.CellsX + x) * 2;
        }

        HeightFieldChunkId Chunk(uint32_t x, uint32_t z) const noexcept
        {
            return (z / Settings.ChunkCells) * Plan.ChunksX + x / Settings.ChunkCells;
        }

        template <class Visitor>
        void VisitChunkRoots(HeightFieldChunkId chunk, Visitor visit) const
        {
            const uint32_t x0 = (chunk % Plan.ChunksX) * Settings.ChunkCells;
            const uint32_t z0 = (chunk / Plan.ChunksX) * Settings.ChunkCells;
            const uint32_t x1 = x0 + std::min(Settings.ChunkCells, Plan.CellsX - x0);
            const uint32_t z1 = z0 + std::min(Settings.ChunkCells, Plan.CellsZ - z0);
            for (uint32_t z = z0; z < z1; ++z)
            {
                for (uint32_t x = x0; x < x1; ++x)
                {
                    const auto root = Root(x, z);
                    if (!visit(root) || !visit(root + 1))
                    {
                        return;
                    }
                }
            }
        }

        bool Build(HeightFieldSource source)
        {
            const uint32_t width = Plan.CellsX + 1;
            const std::size_t count = std::size_t(width) * (Plan.CellsZ + 1);
            Vertices.reserve(count);
            Points.reserve(count);
            Nodes.reserve(std::size_t(Plan.CellsX) * Plan.CellsZ * 2);
            for (uint32_t z = 0; z <= Plan.CellsZ; ++z)
            {
                for (uint32_t x = 0; x <= Plan.CellsX; ++x)
                {
                    Vertices.push_back(SampleSource(source, Plan, x, z));
                    Points.push_back({x * Scale, z * Scale});
                }
            }

            for (uint32_t z = 0; z < Plan.CellsZ; ++z)
            {
                for (uint32_t x = 0; x < Plan.CellsX; ++x)
                {
                    const auto i = z * width + x;
                    Nodes.push_back({{i, i + width, i + 1}});
                    Nodes.push_back({{i + 1, i + width, i + width + 1}});
                    if (Area(Nodes[Nodes.size() - 2].Vertices) >= 0 || Area(Nodes.back().Vertices) >= 0)
                    {
                        return false;
                    }
                }
            }

            const auto chunkCount = Plan.ChunksX * Plan.ChunksZ;
            Chunks.reserve(chunkCount);
            for (HeightFieldChunkId chunk = 0; chunk < chunkCount; ++chunk)
            {
                auto bounds = HeightFieldBounds
                {
                    Vector2f(std::numeric_limits<float>::max(), std::numeric_limits<float>::max()),
                    Vector2f(std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest())
                };
                VisitChunkRoots(chunk, [&](uint32_t root)
                {
                    for (const auto vertex : Nodes[root].Vertices)
                    {
                        Extend(bounds, Project(Vertices[vertex].Position));
                    }
                    return true;
                });
                Chunks.push_back({bounds});
            }
            return true;
        }

        double Area(HeightFieldTriangle triangle) const noexcept
        {
            return Cross(Project(Vertices[triangle[0]].Position), Project(Vertices[triangle[1]].Position),
                Project(Vertices[triangle[2]].Position));
        }

        float Sample(uint32_t node, Vector2f point) const noexcept
        {
            const auto& triangle = Nodes[node].Vertices;
            const auto a = Project(Vertices[triangle[0]].Position);
            const auto b = Project(Vertices[triangle[1]].Position);
            const auto c = Project(Vertices[triangle[2]].Position);
            const double wa = Cross(b, c, point);
            const double wb = Cross(c, a, point);
            const double wc = Cross(a, b, point);

            const auto children = Nodes[node].Children;
            if (children != NoNode)
            {
                // A float midpoint can round a little off its parent's edge. Keep that
                // candidate during traversal and use the actual leaf for the final test.
                const auto edgeTolerance = [](Vector2f from, Vector2f to)
                {
                    const double x = std::max(std::abs(double(from[0])), std::abs(double(to[0])));
                    const double z = std::max(std::abs(double(from[1])), std::abs(double(to[1])));
                    return 2 * std::numeric_limits<float>::epsilon() *
                        (x * std::abs(double(to[1]) - from[1]) + z * std::abs(double(to[0]) - from[0]));
                };
                if (wa <= edgeTolerance(b, c) && wb <= edgeTolerance(c, a) && wc <= edgeTolerance(a, b))
                {
                    const float first = Sample(children, point);
                    return std::isfinite(first) ? first : Sample(children + 1, point);
                }
            }
            else if (wa <= 0 && wb <= 0 && wc <= 0)
            {
                return static_cast<float>((Vertices[triangle[0]].Position[1] * wa +
                    Vertices[triangle[1]].Position[1] * wb + Vertices[triangle[2]].Position[1] * wc) /
                    (wa + wb + wc));
            }
            return std::numeric_limits<float>::quiet_NaN();
        }

        void Collect(uint32_t node, std::vector<HeightFieldTriangle>& triangles) const
        {
            const auto& entry = Nodes[node];
            if (entry.Children == NoNode)
            {
                triangles.push_back(entry.Vertices);
                return;
            }
            Collect(entry.Children, triangles);
            Collect(entry.Children + 1, triangles);
        }

        bool Contains(uint32_t node, GridPoint point) const noexcept
        {
            const auto& v = Nodes[node].Vertices;
            return Cross(Points[v[0]], Points[v[1]], point) <= 0 &&
                Cross(Points[v[1]], Points[v[2]], point) <= 0 &&
                Cross(Points[v[2]], Points[v[0]], point) <= 0;
        }

        uint32_t FindEdge(uint32_t node, uint32_t except, HeightFieldVertexId a, HeightFieldVertexId b) const noexcept
        {
            if (node == except || !Contains(node, Points[a]) || !Contains(node, Points[b]))
            {
                return NoNode;
            }

            const auto& entry = Nodes[node];
            if (entry.Children == NoNode)
            {
                return std::ranges::find(entry.Vertices, a) != entry.Vertices.end() &&
                    std::ranges::find(entry.Vertices, b) != entry.Vertices.end() ? node : NoNode;
            }
            const uint32_t first = FindEdge(entry.Children, except, a, b);
            return first == NoNode ? FindEdge(entry.Children + 1, except, a, b) : first;
        }

        uint32_t FindNeighbor(uint32_t node, HeightFieldVertexId a, HeightFieldVertexId b) const noexcept
        {
            const auto from = Points[a];
            const auto to = Points[b];
            const auto xCells = ContainingCells(from.X, to.X, Scale, Plan.CellsX);
            const auto zCells = ContainingCells(from.Z, to.Z, Scale, Plan.CellsZ);
            for (uint32_t z = zCells.First; z <= zCells.Last; ++z)
            {
                for (uint32_t x = xCells.First; x <= xCells.Last; ++x)
                {
                    const auto root = Root(x, z);
                    for (uint32_t side = 0; side < 2; ++side)
                    {
                        const auto other = FindEdge(root + side, node, a, b);
                        if (other != NoNode)
                        {
                            return other;
                        }
                    }
                }
            }
            return NoNode;
        }

        // The ordered triple starts with the hypotenuse in the logical grid, regardless
        // of the physical source's spacing and distortion.
        HeightFieldTriangle LongestEdgeFirst(uint32_t node) const noexcept
        {
            auto vertices = Nodes[node].Vertices;
            auto squaredLength = [&](uint32_t a, uint32_t b)
            {
                const int64_t dx = int64_t(Points[a].X) - Points[b].X;
                const int64_t dz = int64_t(Points[a].Z) - Points[b].Z;
                return dx * dx + dz * dz;
            };
            const auto ab = squaredLength(vertices[0], vertices[1]);
            const auto bc = squaredLength(vertices[1], vertices[2]);
            const auto ca = squaredLength(vertices[2], vertices[0]);
            if (bc > ab && bc > ca)
            {
                std::ranges::rotate(vertices, vertices.begin() + 1);
            }
            else if (ca > ab)
            {
                std::ranges::rotate(vertices, vertices.begin() + 2);
            }
            return vertices;
        }

        HeightFieldChunkId Owner(HeightFieldTriangle triangle) const noexcept
        {
            const auto a = Points[triangle[0]];
            const auto b = Points[triangle[1]];
            const auto c = Points[triangle[2]];
            return Chunk(std::min({a.X, b.X, c.X}) / Scale, std::min({a.Z, b.Z, c.Z}) / Scale);
        }

        struct Refinement
        {
            State& Terrain;
            std::size_t OldVertexCount = Terrain.Vertices.size();
            std::size_t OldNodeCount = Terrain.Nodes.size();
            std::vector<uint32_t> SplitParents;
            std::vector<HeightFieldChunkId> DirtyChunks;
            bool Committed = false;

            ~Refinement()
            {
                if (!Committed)
                {
                    for (const auto parent : SplitParents)
                    {
                        Terrain.Nodes[parent].Children = NoNode;
                    }
                    Terrain.Nodes.resize(OldNodeCount);
                    Terrain.Vertices.resize(OldVertexCount);
                    Terrain.Points.resize(OldVertexCount);
                }
            }

            bool AddChildren(uint32_t parent, HeightFieldTriangle triangle, HeightFieldVertexId midpoint)
            {
                const auto [a, b, c] = triangle;
                const HeightFieldTriangle left{a, midpoint, c};
                const HeightFieldTriangle right{midpoint, b, c};
                if (Terrain.Area(left) >= 0 || Terrain.Area(right) >= 0)
                {
                    return false;
                }

                DirtyChunks.push_back(Terrain.Owner(triangle));
                SplitParents.push_back(parent);
                const auto first = static_cast<uint32_t>(Terrain.Nodes.size());
                Terrain.Nodes.push_back({left});
                Terrain.Nodes.push_back({right});
                Terrain.Nodes[parent].Children = first;
                return true;
            }

            bool Bisect(uint32_t node)
            {
                const auto triangle = Terrain.LongestEdgeFirst(node);
                const auto [a, b, c] = triangle;
                auto neighbor = Terrain.FindNeighbor(node, a, b);
                HeightFieldTriangle other{};
                while (neighbor != NoNode)
                {
                    other = Terrain.LongestEdgeFirst(neighbor);
                    if (other[0] == b && other[1] == a)
                    {
                        break;
                    }
                    // The neighbor's hypotenuse is longer; split it before bisecting
                    // the shared edge. This recursion moves only to longer edges.
                    if (!Bisect(neighbor))
                    {
                        return false;
                    }
                    neighbor = Terrain.FindNeighbor(node, a, b);
                }

                const auto p = Terrain.Points[a];
                const auto q = Terrain.Points[b];
                const auto& first = Terrain.Vertices[a];
                const auto& second = Terrain.Vertices[b];
                const auto midpoint = static_cast<HeightFieldVertexId>(Terrain.Vertices.size());
                Terrain.Vertices.push_back(
                    {Midpoint(first.Position, second.Position), Midpoint(first.Uv0, second.Uv0)});
                Terrain.Points.push_back(
                    {static_cast<uint32_t>((uint64_t(p.X) + q.X) / 2),
                     static_cast<uint32_t>((uint64_t(p.Z) + q.Z) / 2)});
                return AddChildren(node, triangle, midpoint) &&
                    (neighbor == NoNode || AddChildren(neighbor, other, midpoint));
            }

            bool RefineNode(uint32_t node, uint32_t depth)
            {
                if (depth == 0)
                {
                    return true;
                }
                if (Terrain.Nodes[node].Children == NoNode && !Bisect(node))
                {
                    return false;
                }
                const auto first = Terrain.Nodes[node].Children;
                return RefineNode(first, depth - 1) && RefineNode(first + 1, depth - 1);
            }
        };
    };

    HeightField::HeightField() noexcept = default;
    HeightField::~HeightField() = default;
    HeightField::HeightField(HeightField&&) noexcept = default;
    HeightField& HeightField::operator=(HeightField&&) noexcept = default;

    std::expected<HeightFieldPlan, HeightFieldError> HeightField::Plan(
        HeightFieldSource source, HeightFieldSettings settings) noexcept
    {
        if (!IsPositive(settings.BaseSpacing) || !IsPositive(settings.FinestSpacing) ||
            settings.FinestSpacing > settings.BaseSpacing || settings.ChunkCells == 0)
        {
            return std::unexpected(HeightFieldError::InvalidSettings);
        }

        if (source.CellsX == 0 || source.CellsZ == 0 || !IsPositive(source.NominalSize[0]) ||
            !IsPositive(source.NominalSize[1]))
        {
            return std::unexpected(HeightFieldError::InvalidSource);
        }
        const uint64_t sourceWidth = uint64_t(source.CellsX) + 1;
        const uint64_t sourceHeight = uint64_t(source.CellsZ) + 1;
        if (source.CellsX == NoNode || source.CellsZ == NoNode ||
            sourceWidth > std::numeric_limits<std::size_t>::max() / sourceHeight)
        {
            return std::unexpected(HeightFieldError::SizeOverflow);
        }
        if (sourceWidth * sourceHeight != source.Positions.size() ||
            (!source.Uv0.empty() && source.Uv0.size() != source.Positions.size()))
        {
            return std::unexpected(HeightFieldError::InvalidSource);
        }

        const double x = std::ceil(source.NominalSize[0] / settings.BaseSpacing);
        const double z = std::ceil(source.NominalSize[1] / settings.BaseSpacing);
        const uint32_t level = FindLevel(settings.BaseSpacing, settings.FinestSpacing, 16);
        // Each fully split level has 4x the triangles. The binary trees use fewer
        // than twice as many nodes as leaves; even a one-cell field cannot reach level 16.
        if (level == 16 || x >= NoNode || z >= NoNode)
        {
            return std::unexpected(HeightFieldError::SizeOverflow);
        }

        const auto cellsX = static_cast<uint32_t>(std::max(1.0, x));
        const auto cellsZ = static_cast<uint32_t>(std::max(1.0, z));
        const uint64_t finestX = uint64_t(cellsX) << level;
        const uint64_t finestZ = uint64_t(cellsZ) << level;
        if (finestX > (NoNode / 4) / finestZ)
        {
            return std::unexpected(HeightFieldError::SizeOverflow);
        }

        const auto chunksX = DivideUp(cellsX, settings.ChunkCells);
        const auto chunksZ = DivideUp(cellsZ, settings.ChunkCells);
        const uint64_t maxVertices = (finestX + 1) * (finestZ + 1);
        const uint64_t maxNodes = 4 * finestX * finestZ - 2 * uint64_t(cellsX) * cellsZ;
        const uint64_t bytes = maxVertices * (sizeof(HeightFieldVertex) + sizeof(GridPoint)) +
            maxNodes * sizeof(TriangleNode) + uint64_t(chunksX) * chunksZ * sizeof(ChunkState);
        if (std::cmp_greater(bytes, std::numeric_limits<std::ptrdiff_t>::max()))
        {
            return std::unexpected(HeightFieldError::SizeOverflow);
        }

        return HeightFieldPlan
        {
            .CellsX = cellsX,
            .CellsZ = cellsZ,
            .ChunksX = chunksX,
            .ChunksZ = chunksZ,
            .MaxLevel = level,
            .FinestNominalSpacing = std::ldexp(settings.BaseSpacing, -static_cast<int>(level)),
            .BaseSpacingXZ = Vector2<double>(source.NominalSize[0] / cellsX, source.NominalSize[1] / cellsZ),
            .FullyRefinedBytes = static_cast<std::size_t>(bytes)
        };
    }

    std::expected<void, HeightFieldError> HeightField::TryRebuild(
        HeightFieldSource source, HeightFieldSettings settings)
    {
        const auto plan = Plan(source, settings);
        if (!plan)
        {
            return std::unexpected(plan.error());
        }
        if (!IsValidSourceGeometry(source))
        {
            return std::unexpected(HeightFieldError::InvalidSource);
        }

        try
        {
            auto next = std::make_unique<State>(State
            {
                .Plan = *plan,
                .Settings = settings,
                .Scale = uint32_t(1) << plan->MaxLevel,
                .HasUv = !source.Uv0.empty(),
                .Vertices = {},
                .Points = {},
                .Nodes = {},
                .Chunks = {}
            });
            if (!next->Build(source))
            {
                return std::unexpected(HeightFieldError::GeometryPrecision);
            }
            m_state = std::move(next);
            return {};
        }
        catch (const std::bad_alloc&)
        {
            return std::unexpected(HeightFieldError::AllocationFailed);
        }
    }

    const HeightFieldPlan* HeightField::GetPlan() const noexcept
    {
        return m_state ? &m_state->Plan : nullptr;
    }

    bool HeightField::HasUv0() const noexcept
    {
        return m_state && m_state->HasUv;
    }

    std::span<const HeightFieldVertex> HeightField::GetVertices() const noexcept
    {
        return m_state ? std::span<const HeightFieldVertex>(m_state->Vertices) : std::span<const HeightFieldVertex>{};
    }

    std::optional<HeightFieldBounds> HeightField::GetChunkBounds(HeightFieldChunkId chunk) const noexcept
    {
        if (m_state && chunk < m_state->Chunks.size())
        {
            return m_state->Chunks[chunk].Bounds;
        }
        return std::nullopt;
    }

    std::vector<HeightFieldTriangle> HeightField::GetChunkTriangles(HeightFieldChunkId chunk) const
    {
        std::vector<HeightFieldTriangle> result;
        if (m_state && chunk < m_state->Chunks.size())
        {
            m_state->VisitChunkRoots(chunk, [&](uint32_t root)
            {
                m_state->Collect(root, result);
                return true;
            });
        }
        return result;
    }

    std::optional<float> HeightField::SampleHeight(Vector2f localXZ) const noexcept
    {
        if (m_state && IsFinite(localXZ))
        {
            for (HeightFieldChunkId chunk = 0; chunk < m_state->Chunks.size(); ++chunk)
            {
                if (!Overlaps(m_state->Chunks[chunk].Bounds, PointBounds(localXZ)))
                {
                    continue;
                }
                float height = std::numeric_limits<float>::quiet_NaN();
                m_state->VisitChunkRoots(chunk, [&](uint32_t root)
                {
                    height = m_state->Sample(root, localXZ);
                    return !std::isfinite(height);
                });
                if (std::isfinite(height))
                {
                    return height;
                }
            }
        }
        return std::nullopt;
    }

    std::expected<HeightFieldRefinement, HeightFieldError> HeightField::Refine(
        HeightFieldBounds boundsXZ, double targetSpacing)
    {
        if (!m_state)
        {
            return std::unexpected(HeightFieldError::Unbuilt);
        }
        if (!IsPositive(targetSpacing) || !IsFinite(boundsXZ.Min) || !IsFinite(boundsXZ.Max) ||
            boundsXZ.Min[0] > boundsXZ.Max[0] || boundsXZ.Min[1] > boundsXZ.Max[1])
        {
            return std::unexpected(HeightFieldError::InvalidRegion);
        }

        try
        {
            State::Refinement transaction{.Terrain = *m_state, .SplitParents = {}, .DirtyChunks = {}};
            HeightFieldRefinement result;
            const auto depth = 2 * FindLevel(m_state->Settings.BaseSpacing, targetSpacing, m_state->Plan.MaxLevel);
            for (HeightFieldChunkId chunk = 0; chunk < m_state->Chunks.size(); ++chunk)
            {
                const auto& entry = m_state->Chunks[chunk];
                if (!Overlaps(entry.Bounds, boundsXZ))
                {
                    continue;
                }

                result.SelectedChunks.push_back(chunk);
                if (entry.RefinedDepth >= depth)
                {
                    continue;
                }
                bool valid = true;
                m_state->VisitChunkRoots(chunk, [&](uint32_t root)
                {
                    valid = transaction.RefineNode(root, depth);
                    return valid;
                });
                if (!valid)
                {
                    return std::unexpected(HeightFieldError::GeometryPrecision);
                }
            }
            SortUnique(transaction.DirtyChunks);
            result.ChangedChunks = std::move(transaction.DirtyChunks);
            for (const auto chunk : result.SelectedChunks)
            {
                auto& entry = m_state->Chunks[chunk];
                entry.RefinedDepth = std::max(entry.RefinedDepth, depth);
            }
            transaction.Committed = true;
            return result;
        }
        catch (const std::bad_alloc&)
        {
            return std::unexpected(HeightFieldError::AllocationFailed);
        }
    }

    std::expected<std::vector<HeightFieldChunkId>, HeightFieldError> HeightField::ApplyHeights(
        std::span<const HeightFieldEdit> edits)
    {
        if (!m_state)
        {
            return std::unexpected(HeightFieldError::Unbuilt);
        }

        try
        {
            std::vector<HeightFieldEdit> sorted(edits.begin(), edits.end());
            std::ranges::sort(sorted, {}, &HeightFieldEdit::Vertex);
            bool first = true;
            HeightFieldVertexId previous = 0;
            std::vector<HeightFieldChunkId> changed;
            for (const auto edit : sorted)
            {
                if (edit.Vertex >= m_state->Vertices.size() || !std::isfinite(edit.Height) ||
                    (!first && edit.Vertex == previous))
                {
                    return std::unexpected(HeightFieldError::InvalidEdit);
                }
                first = false;
                previous = edit.Vertex;
                if (m_state->Vertices[edit.Vertex].Position[1] == edit.Height)
                {
                    continue;
                }

                const auto point = m_state->Points[edit.Vertex];
                const auto x = ContainingCells(point.X, point.X, m_state->Scale, m_state->Plan.CellsX);
                const auto z = ContainingCells(point.Z, point.Z, m_state->Scale, m_state->Plan.CellsZ);
                for (uint32_t row = z.First; row <= z.Last; ++row)
                {
                    for (uint32_t col = x.First; col <= x.Last; ++col)
                    {
                        changed.push_back(m_state->Chunk(col, row));
                    }
                }
            }
            SortUnique(changed);
            for (const auto edit : sorted)
            {
                m_state->Vertices[edit.Vertex].Position[1] = edit.Height;
            }
            return changed;
        }
        catch (const std::bad_alloc&)
        {
            return std::unexpected(HeightFieldError::AllocationFailed);
        }
    }
}
