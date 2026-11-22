#include "GlyphCurveData.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <iostream>
#include <limits>
#include <source_location>
#include <stdexcept>

namespace
{
    void Require(bool condition, std::source_location location = std::source_location::current())
    {
        if (!condition)
        {
            throw std::runtime_error(std::format("Glyph curve check failed at line {}.", location.line()));
        }
    }

    template<typename Action>
    void RequireFailure(Action action)
    {
        bool failed = false;
        try
        {
            action();
        }
        catch (const std::invalid_argument&)
        {
            failed = true;
        }
        Require(failed);
    }

    // Float evaluation matching the shader, tested against independent double bisection
    // of the original Bezier. Includes stationary endpoints and near-linear curves.
    float CrossingX(const libe::GlyphCurveData& curve, float y)
    {
        const auto& p = curve.Polynomial;
        const auto& range = curve.Range;
        const float u = std::clamp((y - range[0]) * range[2], 0.0f, 1.0f);
        const float k = p[3];
        const float denominator = k + std::sqrt(std::max(0.0f, k * k + (1 - 2 * k) * u));
        const float t = std::clamp(u / std::max(denominator, 1.0e-20f), 0.0f, 1.0f);
        return (p[0] * t + p[1]) * t + p[2];
    }

    double Bezier(double a, double b, double c, double t)
    {
        return (1 - t) * (1 - t) * a + 2 * (1 - t) * t * b + t * t * c;
    }
}

#if defined(LIBE_TEST_SUITE)
int RunGlyphCurveDataTests()
#else
int main()
#endif
{
    try
    {
        for (const float k :
        {
            0.0f, 0.000001f, 0.25f, 0.499999f, 0.5f, 0.500001f, 0.75f, 0.999999f, 1.0f,
        })
        {
            for (const bool reverse :
            {
                false, true,
            })
            {
                libe::GlyphCurve curve
                {
                    .Start =
                    {
                        -0.25f, -1.0f,
                    },
                    .Control =
                    {
                        1.25f, -1.0f + 2 * k,
                    },
                    .End =
                    {
                        0.75f, 1.0f,
                    },
                };
                if (reverse)
                {
                    std::swap(curve.Start, curve.End);
                }
                const auto data = libe::PrepareGlyphCurve(curve);
                Require(data.Range[0] == -1 && data.Range[1] == 1 && data.Range[2] == 0.5f);
                Require(data.Range[3] == (reverse ? -1 : 1));
                for (uint32_t sample = 0; sample <= 1024; ++sample)
                {
                    const float y = -1 + 2.0f * sample / 1024;
                    double lower = 0;
                    double upper = 1;
                    for (uint32_t iteration = 0; iteration < 64; ++iteration)
                    {
                        const double t = (lower + upper) / 2;
                        const double candidate = Bezier(curve.Start[1], curve.Control[1], curve.End[1], t);
                        if ((candidate < y) != reverse)
                        {
                            lower = t;
                        }
                        else
                        {
                            upper = t;
                        }
                    }
                    const double expected = Bezier(curve.Start[0], curve.Control[0], curve.End[0], (lower + upper) / 2);
                    const float actual = CrossingX(data, y);
                    Require(std::isfinite(actual) && std::abs(actual - expected) < 0.00005);
                }
            }
        }

        libe::GlyphCurve horizontal
        {
            .Start =
            {
                0, 0,
            },
            .Control =
            {
                0.5f, 0,
            },
            .End =
            {
                1, 0,
            },
        };
        RequireFailure([&]
        {
            libe::PrepareGlyphCurve(horizontal);
        });
        horizontal.End[1] = 1;
        horizontal.Control[0] = std::numeric_limits<float>::quiet_NaN();
        RequireFailure([&]
        {
            libe::PrepareGlyphCurve(horizontal);
        });
        horizontal.Control[0] = 0.5f;
        horizontal.End[1] = std::numeric_limits<float>::denorm_min();
        RequireFailure([&]
        {
            libe::PrepareGlyphCurve(horizontal);
        });
        std::cout << "Glyph curve checks passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
