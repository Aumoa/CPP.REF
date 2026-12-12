# Adaptive CPU height field

`HeightField.h` in `libe.Assets` builds and edits a triangulated surface in local XZ with Y as height. One height field owns one instance's CPU geometry and can run in a headless target. Source vertex and UV spans only need to live through `TryRebuild`. Callers serialize access on the owning thread.

```cpp
#include "HeightField.h"
#include "StaticMesh.h"

// The asset supplies a 211 by 281 vertex grid in row order.
const libe::HeightFieldSource source
{
    .CellsX = 210,
    .CellsZ = 280,
    .NominalSize = libe::Vector2<double>(21, 28),
    .Positions = mesh.GetPositions(),
    .Uv0 = mesh.GetUv0()
};
const libe::HeightFieldSettings settings
{
    .BaseSpacing = 0.1,
    .FinestSpacing = 0.02,
    .ChunkCells = 8
};
const auto plan = libe::HeightField::Plan(source, settings);
if (!plan)
{
    return ReportHeightFieldError(plan.error());
}
ShowHeightFieldEstimate(*plan);

if (auto result = field.TryRebuild(source, settings); !result)
{
    return ReportHeightFieldError(result.error());
}

const auto patch = field.Refine(toolBoundsXZ, settings.FinestSpacing);
if (!patch)
{
    return ReportHeightFieldError(patch.error());
}

const auto edits = ComputeHeightEdits(field, patch->SelectedChunks);
const auto dirty = field.ApplyHeights(edits);
if (!dirty)
{
    return ReportHeightFieldError(dirty.error());
}
RefreshChunkMeshes(field, patch->ChangedChunks, *dirty);
```

## Building

- The source has `(CellsX + 1) × (CellsZ + 1)` vertices with X varying fastest. Each source cell contains the triangles `(a, b, c)` and `(c, b, d)`, where `a = (x,z)`, `b = (x,z+1)`, `c = (x+1,z)`, and `d = (x+1,z+1)`. Projected triangles must form a non-overlapping grid. Positions can be offset from a regular grid. Convert differently ordered or triangulated assets before passing them to the API.
- `NominalSize` supplies the authored X and Z extents for resolution planning. Axis cell counts are the ceiling of the nominal extent divided by the base spacing. The source's positions determine the actual footprint and the coordinates accepted by `SampleHeight`.
- Matching source counts keep the source positions, UV0, and topology. Resampling interpolates position, height, and UV0 on the authored triangles in grid coordinates. It keeps the four corners and samples the original border. A new border segment between samples can straighten a bend in the original border. A different base resolution can change the initial shape and volume.
- `Plan` checks input dimensions and sizing without allocating surface geometry. `BaseSpacingXZ` gives the nominal extent divided by the rounded cell counts. `MaxLevel` and `FinestNominalSpacing` derive from halving the requested base spacing. For example, 0.1 to 0.02 uses three levels and a nominal spacing of 0.0125. `FullyRefinedBytes` estimates the occupied CPU arrays at full refinement. It excludes allocation overhead, spare capacity, temporary operation storage and caller meshes.
- `TryRebuild` validates projected triangle orientation and finite geometry. The new state replaces the instance once the whole build succeeds. Rebuilding clears previous edits and invalidates vertex and chunk IDs. Settings can live in a caller's scene component, which can rebuild on load or expose an editor action.

## Refining and editing

- Chunks have row-major IDs, with `ChunksX` and `ChunksZ` in the plan. Edge chunks may have fewer base cells. `Refine` selects chunks whose local XZ bounds intersect the request. It refines each selected chunk to at least the requested level, clamped to the configured maximum. A smaller physical patch can use a smaller `ChunkCells` setting. A subsequent request for coarser spacing preserves all existing topology and edits.
- Each level bisects the longest edges in logical grid space twice. Every split retains the existing piecewise-linear surface, within floating-point precision. The two triangles incident to an edge share the same midpoint vertex. When their longest edges differ, the neighbor first divides its longer edge. These transitions can add triangles to an unselected chunk. The change list reports every chunk whose topology changed.
- `GetVertices` is a borrowed view of global positions and UV0. Reacquire it after an attempted refinement or successful rebuild. `GetChunkTriangles` copies the current upward-facing triangles as global vertex IDs. The caller can remap them to a local vertex buffer per chunk. Acquire triangles before an edit or refinement if the previous topology is needed.
- `ApplyHeights` accepts finite Y values and one edit per vertex ID. It validates the batch before writing and returns the chunks that use vertices whose heights changed. Gather topology and height changes when rebuilding presentation. Rendering, normals, collision proxies and scene persistence can consume the same geometry. `SampleHeight` interpolates inside the current leaf triangles and returns an empty result outside the field.
