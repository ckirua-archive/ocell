#pragma once

// scheduler.hpp — signal tree, linear-scan baseline, execute_next_contract (ocell::exec)
//
// Adapted from cppcon-work-contracts (BSD-3-Clause).
// Upstream: https://github.com/ckirua-archive/cppcon-work-contracts
//
// Include after <ocell/exec/work_contract.hpp> (or include this header alone).

#include <ocell/exec/work_contract.hpp>

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>

namespace ocell::exec {

template<std::size_t N>
class signal_tree {
    static_assert(N >= 1, "signal_tree requires N >= 1");

    static constexpr std::size_t constexpr_ceil_pow2(std::size_t x) noexcept {
        std::size_t p = 1;
        while (p < x) {
            p <<= 1;
        }
        return p;
    }

public:
    static constexpr std::size_t leaf_cap  = constexpr_ceil_pow2(N);
    static constexpr std::size_t node_last = 2 * leaf_cap - 1;

    signal_tree() noexcept {
        for (std::size_t i = 1; i <= node_last; ++i) {
            nodes_[i].store(0u, std::memory_order_relaxed);
        }
    }

    signal_tree(const signal_tree&)            = delete;
    signal_tree& operator=(const signal_tree&) = delete;

    static void trampoline_notify(void* ctx, std::size_t slot) noexcept {
        static_cast<signal_tree*>(ctx)->set_leaf(slot);
    }

    static void trampoline_clear(void* ctx, std::size_t slot) noexcept {
        static_cast<signal_tree*>(ctx)->clear_leaf(slot);
    }

    void set_leaf(std::size_t slot) noexcept {
        assert(slot < N);
        const std::size_t pos = leaf_cap + slot;
        nodes_[pos].store(1u, std::memory_order_release);
        propagate_up(pos);
    }

    void clear_leaf(std::size_t slot) noexcept {
        assert(slot < N);
        const std::size_t pos = leaf_cap + slot;
        nodes_[pos].store(0u, std::memory_order_release);
        propagate_up(pos);
    }

    // Fair descent: thread_local round-robin when both subtrees are non-empty.
    [[nodiscard]] bool try_descend_to_leaf(std::size_t& out) noexcept {
        static thread_local std::uint32_t fair_hint = 0;
        if (nodes_[1].load(std::memory_order_acquire) == 0u) {
            return false;
        }
        std::size_t i = 1;
        while (i < leaf_cap) {
            const uint32_t L = nodes_[2 * i].load(std::memory_order_acquire);
            const uint32_t R = nodes_[2 * i + 1].load(std::memory_order_acquire);
            if (L == 0u && R == 0u) {
                return false;
            }
            if (L == 0u) {
                i = 2 * i + 1;
            } else if (R == 0u) {
                i = 2 * i;
            } else {
                ++fair_hint;
                i = (fair_hint & 1u) ? (2 * i) : (2 * i + 1);
            }
        }
        out = i - leaf_cap;
        return out < N;
    }

private:
    void propagate_up(std::size_t pos) noexcept {
        while (pos > 1) {
            pos /= 2;
            for (;;) {
                const uint32_t l = nodes_[2 * pos].load(std::memory_order_acquire);
                const uint32_t r = nodes_[2 * pos + 1].load(std::memory_order_acquire);
                const uint32_t want = (l | r) != 0 ? 1u : 0u;
                uint32_t cur = nodes_[pos].load(std::memory_order_relaxed);
                if (cur == want) {
                    break;
                }
                if (nodes_[pos].compare_exchange_weak(
                        cur,
                        want,
                        std::memory_order_release,
                        std::memory_order_relaxed)) {
                    break;
                }
            }
        }
    }

    // 1-based indexing; nodes_[0] unused.
    std::array<std::atomic<uint32_t>, node_last + 1> nodes_{};
};

template<std::size_t N>
void attach_signal_tree(work_contract_group<N>& group, signal_tree<N>& tree) noexcept {
    for (std::size_t i = 0; i < N; ++i) {
        group[i].bind_scheduler({
            i,
            &tree,
            &signal_tree<N>::trampoline_notify,
            &signal_tree<N>::trampoline_clear
        });
    }
}

// schedule() does not invoke notify_schedule_; set_leaf is required here.
// apply_pending_reschedule() uses notify_schedule_ (same as set_leaf) — not duplicated
// with this path because deferred reschedule never goes through schedule_slot().
template<std::size_t N>
[[nodiscard]] bool schedule_slot(work_contract_group<N>& group, signal_tree<N>& tree, std::size_t slot) noexcept {
    assert(slot < N);
    if (!group[slot].schedule().has_value()) {
        return false;
    }
    tree.set_leaf(slot);
    return true;
}

template<std::size_t N>
[[nodiscard]] bool execute_next_contract(work_contract_group<N>& group, signal_tree<N>& tree) noexcept {
    std::size_t slot = 0;
    if (!tree.try_descend_to_leaf(slot)) {
        return false;
    }
    // Stale descent: do not clear_leaf — concurrent notify_schedule_/set_leaf after
    // apply_pending_reschedule() can interleave and lose a legitimate wakeup.
    if (group[slot].state() != contract_state::work) {
        return false;
    }
    return group[slot].try_invoke();
}

// ─── Linear-scan baseline (O(N) signals) ───────────────────────────────────

template<std::size_t N>
void attach_linear_signals(
    work_contract_group<N>&                       group,
    std::array<std::atomic<bool>, N>&             signals) noexcept
{
    for (std::size_t i = 0; i < N; ++i) {
        group[i].bind_scheduler({
            i,
            &signals,
            +[](void* ctx, std::size_t s) noexcept {
                static_cast<std::array<std::atomic<bool>, N>*>(ctx)->at(s).store(
                    true, std::memory_order_release);
            },
            +[](void* ctx, std::size_t s) noexcept {
                static_cast<std::array<std::atomic<bool>, N>*>(ctx)->at(s).store(
                    false, std::memory_order_release);
            }
        });
    }
}

template<std::size_t N>
[[nodiscard]] bool schedule_slot_linear(
    work_contract_group<N>&           group,
    std::array<std::atomic<bool>, N>& signals,
    std::size_t                       slot) noexcept
{
    assert(slot < N);
    if (!group[slot].schedule().has_value()) {
        return false;
    }
    signals[slot].store(true, std::memory_order_release);
    return true;
}

template<std::size_t N>
[[nodiscard]] bool execute_next_contract_linear(
    work_contract_group<N>&           group,
    std::array<std::atomic<bool>, N>& signals) noexcept
{
    for (std::size_t i = 0; i < N; ++i) {
        if (!signals[i].load(std::memory_order_acquire)) {
            continue;
        }
        // Same lost-wakeup hazard as tree clear_leaf if we force false here while a
        // concurrent notify_schedule_ stores true for a fresh schedule.
        if (group[i].state() != contract_state::work) {
            continue;
        }
        (void)group[i].try_invoke();
        return true;
    }
    return false;
}

}  // namespace ocell::exec
