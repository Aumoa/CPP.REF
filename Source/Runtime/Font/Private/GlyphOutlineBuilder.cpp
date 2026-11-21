#include "GlyphOutlineBuilder.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        using Point = std::array<float, 2>;

        Point Lerp(const Point& a, const Point& b, float t)
        {
            return Point
            {
                std::lerp(a[0], b[0], t), std::lerp(a[1], b[1], t),
            };
        }

        struct Builder
        {
            GlyphOutline Result;
            float Scale;
            Point Current
            {
            };
            Point Start
            {
            };
            bool HasContour = false;
            std::exception_ptr Error;

            Point Convert(const FT_Vector* point) const
            {
                return Point
                {
                    static_cast<float>(point->x) * Scale, -static_cast<float>(point->y) * Scale,
                };
            }

            void AddMonotone(const Point& a, const Point& b, const Point& c)
            {
                // Horizontal edges never cross a horizontal ray. Nonzero winding preserves holes.
                if (a[1] == c[1])
                {
                    return;
                }
                if (Result.Curves.size() >= 32768)
                {
                    throw std::runtime_error("Glyph outline exceeds the supported curve budget.");
                }
                Result.Curves.push_back(GlyphCurve
                {
                    .Start = a,
                    .Control = b,
                    .End = c,
                });
            }

            void AddQuadratic(const Point& a, const Point& b, const Point& c)
            {
                const float denominator = a[1] - 2 * b[1] + c[1];
                const float t = denominator != 0 ? (a[1] - b[1]) / denominator : 0;
                if (t > 0 && t < 1)
                {
                    const auto ab = Lerp(a, b, t);
                    const auto bc = Lerp(b, c, t);
                    const auto middle = Lerp(ab, bc, t);
                    AddMonotone(a, ab, middle);
                    AddMonotone(middle, bc, c);
                }
                else
                {
                    AddMonotone(a, b, c);
                }
            }

            void AddCubic(const Point& a, const Point& b, const Point& c, const Point& d, uint32_t depth = 0)
            {
                const Point control
                {
                    (3 * (b[0] + c[0]) - a[0] - d[0]) / 4,
                    (3 * (b[1] + c[1]) - a[1] - d[1]) / 4,
                };
                // Degree-elevate the candidate quadratic. The control-point difference bounds
                // the component-wise deviation over the entire curve, in size-independent em units.
                const auto elevatedB = Lerp(a, control, 2.0f / 3);
                const auto elevatedC = Lerp(d, control, 2.0f / 3);
                const float error = std::max(
                    std::max(std::abs(b[0] - elevatedB[0]), std::abs(b[1] - elevatedB[1])),
                    std::max(std::abs(c[0] - elevatedC[0]), std::abs(c[1] - elevatedC[1])));
                if (error <= 1.0f / 65536)
                {
                    AddQuadratic(a, control, d);
                    return;
                }
                if (depth >= 16)
                {
                    throw std::runtime_error("Cannot approximate the cubic font outline within tolerance.");
                }

                const auto ab = Lerp(a, b, 0.5f);
                const auto bc = Lerp(b, c, 0.5f);
                const auto cd = Lerp(c, d, 0.5f);
                const auto abc = Lerp(ab, bc, 0.5f);
                const auto bcd = Lerp(bc, cd, 0.5f);
                const auto middle = Lerp(abc, bcd, 0.5f);
                AddCubic(a, ab, abc, middle, depth + 1);
                AddCubic(middle, bcd, cd, d, depth + 1);
            }

            void Close()
            {
                if (HasContour && Current != Start)
                {
                    AddQuadratic(Current, Lerp(Current, Start, 0.5f), Start);
                }
            }

            template<typename Action>
            static int Invoke(void* context, Action action) noexcept
            {
                auto& self = *static_cast<Builder*>(context);
                try
                {
                    action(self);
                    return 0;
                }
                catch (...)
                {
                    self.Error = std::current_exception();
                    return 1;
                }
            }
        };
    }

    std::shared_ptr<const GlyphOutline> BuildGlyphOutline(FT_Face face, uint32_t glyphIndex, uint32_t pixelHeight)
    {
        const float scale = pixelHeight == 0 ? 1.0f / face->units_per_EM : 1.0f / (64 * pixelHeight);
        Builder builder
        {
            .Result =
            {
                .GlyphIndex = glyphIndex,
                .AdvanceX = static_cast<float>(face->glyph->metrics.horiAdvance) * scale,
                .PixelHeight = pixelHeight,
                .EvenOddFill = (face->glyph->outline.flags & FT_OUTLINE_EVEN_ODD_FILL) != 0,
                .Curves = std::vector<GlyphCurve>(),
            },
            .Scale = scale,
            .Error = std::exception_ptr(),
        };
        FT_BBox box;
        FT_Outline_Get_CBox(&face->glyph->outline, &box);
        builder.Result.Bounds = std::array<float, 4>
        {
            static_cast<float>(box.xMin) * builder.Scale, -static_cast<float>(box.yMax) * builder.Scale,
            static_cast<float>(box.xMax) * builder.Scale, -static_cast<float>(box.yMin) * builder.Scale,
        };
        const FT_Outline_Funcs callbacks
        {
            .move_to = [](const FT_Vector* point, void* context)
            {
                return Builder::Invoke(context, [&](Builder& self)
                {
                    self.Close();
                    self.Current = self.Convert(point);
                    self.Start = self.Current;
                    self.HasContour = true;
                });
            },
            .line_to = [](const FT_Vector* point, void* context)
            {
                return Builder::Invoke(context, [&](Builder& self)
                {
                    const auto end = self.Convert(point);
                    self.AddQuadratic(self.Current, Lerp(self.Current, end, 0.5f), end);
                    self.Current = end;
                });
            },
            .conic_to = [](const FT_Vector* control, const FT_Vector* point, void* context)
            {
                return Builder::Invoke(context, [&](Builder& self)
                {
                    const auto end = self.Convert(point);
                    self.AddQuadratic(self.Current, self.Convert(control), end);
                    self.Current = end;
                });
            },
            .cubic_to = [](const FT_Vector* a, const FT_Vector* b, const FT_Vector* point, void* context)
            {
                return Builder::Invoke(context, [&](Builder& self)
                {
                    const auto end = self.Convert(point);
                    self.AddCubic(self.Current, self.Convert(a), self.Convert(b), end);
                    self.Current = end;
                });
            },
            .shift = 0,
            .delta = 0,
        };
        const auto error = FT_Outline_Decompose(&face->glyph->outline, &callbacks, &builder);
        if (builder.Error)
        {
            std::rethrow_exception(builder.Error);
        }
        if (error != 0)
        {
            throw std::runtime_error("Cannot decompose font outline.");
        }
        builder.Close();

        const float top = builder.Result.Bounds[1];
        const float height = builder.Result.Bounds[3] - top;
        if (height > 0)
        {
            for (uint32_t index = 0; index < builder.Result.Curves.size(); ++index)
            {
                const auto& curve = builder.Result.Curves[index];
                const float minimum = std::min(curve.Start[1], curve.End[1]);
                const float maximum = std::max(curve.Start[1], curve.End[1]);
                for (uint32_t band = 0; band < GlyphOutline::kBandCount; ++band)
                {
                    const float begin = top + height * static_cast<float>(band) / GlyphOutline::kBandCount;
                    const float end = top + height * static_cast<float>(band + 1) / GlyphOutline::kBandCount;
                    if (minimum <= end && maximum >= begin)
                    {
                        builder.Result.Bands[band].push_back(index);
                    }
                }
            }
        }
        return std::make_shared<const GlyphOutline>(std::move(builder.Result));
    }
}
