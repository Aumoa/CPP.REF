#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace libe
{
    // One stream per local ownership interval. Simulate(const State&, const Input&) returns the next State.
    template<class Input, class State>
    class ClientPrediction final
    {
    public:
        struct PendingInput
        {
            uint64_t Sequence;
            Input Value;
        };

        explicit ClientPrediction(State initialState, size_t maxPending = 128)
            : m_current(std::move(initialState))
            , m_maxPending(maxPending)
        {
            if (maxPending == 0)
            {
                throw std::invalid_argument("Prediction requires a positive input history limit.");
            }
        }

        [[nodiscard]] const State& Current() const noexcept
        {
            return m_current;
        }

        // Oldest first. Borrow only until the next prediction or correction.
        [[nodiscard]] std::span<const PendingInput> Pending() const noexcept
        {
            return m_pending;
        }

        // Never evict an unconfirmed input. Empty means no simulation step was taken.
        template<class Simulate>
        [[nodiscard]] std::optional<uint64_t> Predict(Input input, Simulate&& simulate)
        {
            const uint64_t last = m_lastProcessed + m_pending.size();
            if (m_pending.size() == m_maxPending || last == std::numeric_limits<uint64_t>::max())
            {
                return std::nullopt;
            }

            State next = std::invoke(simulate, std::as_const(m_current), std::as_const(input));
            m_pending.push_back(PendingInput
            {
                .Sequence = last + 1,
                .Value = std::move(input),
            });
            m_current = std::move(next);
            return last + 1;
        }

        // A newer tick can change authoritative state even when no more inputs were processed.
        template<class Simulate>
        [[nodiscard]] bool Reconcile(uint64_t serverTick, uint64_t lastProcessed, State authoritative,
            Simulate&& simulate)
        {
            if ((m_serverTick && serverTick <= *m_serverTick) || lastProcessed < m_lastProcessed ||
                lastProcessed - m_lastProcessed > m_pending.size())
            {
                return false;
            }

            const auto count = static_cast<size_t>(lastProcessed - m_lastProcessed);
            for (const auto& input : Pending().subspan(count))
            {
                authoritative = std::invoke(simulate, std::as_const(authoritative), input.Value);
            }

            m_pending.erase(m_pending.begin(), m_pending.begin() + count);
            m_lastProcessed = lastProcessed;
            m_serverTick = serverTick;
            m_current = std::move(authoritative);
            return true;
        }

    private:
        State m_current;
        size_t m_maxPending;
        std::vector<PendingInput> m_pending;
        uint64_t m_lastProcessed = 0;
        std::optional<uint64_t> m_serverTick;
    };
}
