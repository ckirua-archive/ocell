#pragma once

// work_contract.hpp — ocell::exec
//
// Adapted from cppcon-work-contracts (BSD-3-Clause), structures from
// CppCon — “The C++ Execution Model” (Mike Maniscalco).
// Upstream archive: https://github.com/ckirua-archive/cppcon-work-contracts
//
// Original file comment continues:
// work_contract.hpp — lock-free, one-shot work contract
//
// State machine (mirrors Maniscalco's "One-Shot Finalization States"):
//
//   work_contract() ──► [idle] ──schedule()──► [work] ──► [finalize] ──► ~work_contract()
//                          ▲                      │             │
//                          └──────release()────────┘             │ release()
//                          ▲                                     │ (self-arc back to finalize,
//                          └─────────────────────────────────────┘  then idle on next cycle)
//
// Key design decisions:
//   - Single std::atomic<uint32_t> encodes both state and a "pending release" flag.
//   - schedule() is wait-free (single compare_exchange_strong).
//   - do_invoke() runs finalize_fn_ while state is still work (not yet published as
//     finalize), then exchanges to finalize so release()/~work_contract cannot observe
//     finalize before finalize_fn_ completes.
//   - release() is safe to call from *any* thread at *any* time.
//   - No virtual dispatch, no heap allocation after construction.
//   - Alignas(64) ensures each contract lives on its own cache line.
//
// ── Scheduler integration (signal tree / thread pool) ───────────────────────
//
// Signal semantics (one sentence): a leaf signal means “this slot successfully
// left idle via schedule() and still needs a worker to run try_invoke() while
// state==work”; the leaf is cleared when a worker wins the invoke_runner_ claim,
// before work_fn runs, via clear_signal_fn from bind_scheduler().
// Do not clear signals on “stale” discovery (state != work): concurrent
// notify_schedule_/set_leaf from apply_pending_reschedule() can race and cause
// lost wakeups; ghost bits may cause extra descents until a successful try_invoke
// clears the leaf.
//
// Multi-worker invoke: only one thread may execute do_invoke() per schedule;
// try_invoke() uses invoke_runner_ as an exclusive claim. Others lose the CAS and
// must retry discovery (tree or scan).
//
// Teardown: destroy the contract group only after all workers stop calling
// try_invoke/execute_next_contract; the destructor spins until idle — stale tree
// bits must not outlive the group (clear signals before shutdown or join workers
// first).
//
// C++23/26 features used:
//   - std::expected (C++23) for error returns in schedule().
//   - std::move_only_function (C++23) for zero-overhead callable storage.
//   - [[nodiscard]], [[likely]], [[unlikely]] attributes.
//   - std::atomic::wait / notify_one (C++20, kept for optional blocking release).

#include <atomic>
#include <cassert>
#include <cstdint>
#include <bitset>
#include <expected>      // C++23
#include <functional>    // std::move_only_function (C++23)
#include <new>
#include <system_error>

namespace ocell::exec {

// ─── state encoding ──────────────────────────────────────────────────────────
//
//  bits [1:0] = state enum
//  bit  [2]   = pending_release flag (set by release() while in 'work')
//
//  idle     = 0b000
//  work     = 0b001
//  finalize = 0b010
//  (0b011 is the transient "work + release pending" state)

enum class contract_state : uint32_t {
    idle     = 0u,
    work     = 1u,
    finalize = 2u,
};

inline constexpr uint32_t k_state_mask    = 0x3u;
inline constexpr uint32_t k_release_flag  = 0x4u;

[[nodiscard]] inline contract_state decode_state(uint32_t raw) noexcept {
    return static_cast<contract_state>(raw & k_state_mask);
}

// ─── error codes ─────────────────────────────────────────────────────────────

enum class contract_errc : int {
    not_idle      = 1,  // schedule() called on non-idle contract
    already_idle  = 2,  // release() called on idle contract
};

struct contract_error_category final : std::error_category {
    [[nodiscard]] const char* name() const noexcept override { return "work_contract"; }
    [[nodiscard]] std::string message(int ev) const override {
        switch (static_cast<contract_errc>(ev)) {
            case contract_errc::not_idle:     return "contract is not idle";
            case contract_errc::already_idle: return "contract is already idle";
            default:                          return "unknown error";
        }
    }
};

inline const std::error_category& contract_category() noexcept {
    static contract_error_category cat;
    return cat;
}

inline std::error_code make_error_code(contract_errc e) noexcept {
    return {static_cast<int>(e), contract_category()};
}

}  // namespace ocell::exec

// Teach std about our error code enum.
template<>
struct std::is_error_code_enum<ocell::exec::contract_errc> : std::true_type {};

namespace ocell::exec {

class work_contract;

// Thread-local pointer to the contract currently executing work_fn_ (invoke path).
namespace this_contract {
    inline thread_local work_contract* current_contract = nullptr;

    // Request another schedule() after the current cycle returns to idle (deferred).
    // Valid only while running inside work_fn_ / finalize_fn_ for current_contract.
    void reschedule() noexcept;
}

// Callbacks wired by attach_signal_tree() / bind_scheduler() (see scheduler.hpp).
struct work_contract_scheduler_binding {
    std::size_t slot = static_cast<std::size_t>(-1);
    void*       ctx  = nullptr;
    // After successful schedule() from idle (including deferred self-reschedule).
    void (*notify_schedule)(void* ctx, std::size_t slot) = nullptr;
    // After winning try_invoke claim, before work_fn_; clears leaf / scan bit.
    void (*clear_signal)(void* ctx, std::size_t slot)    = nullptr;
};

// ─── work_contract ───────────────────────────────────────────────────────────

class alignas(64) work_contract {
public:
    using work_fn_t     = std::move_only_function<void() noexcept>;
    using finalize_fn_t = std::move_only_function<void() noexcept>;

    explicit work_contract(
        work_fn_t     work_fn,
        finalize_fn_t finalize_fn = []() noexcept {}
    ) noexcept
        : work_fn_{ std::move(work_fn) }
        , finalize_fn_{ std::move(finalize_fn) }
    {}

    work_contract(const work_contract&)            = delete;
    work_contract& operator=(const work_contract&) = delete;
    work_contract(work_contract&&)            = delete;
    work_contract& operator=(work_contract&&) = delete;

    ~work_contract() noexcept {
        uint32_t raw = state_.load(std::memory_order_acquire);
        while (decode_state(raw) != contract_state::idle) {
            state_.wait(raw, std::memory_order_relaxed);
            raw = state_.load(std::memory_order_acquire);
        }
    }

    void bind_scheduler(const work_contract_scheduler_binding& b) noexcept {
        slot_            = b.slot;
        scheduler_ctx_   = b.ctx;
        notify_schedule_ = b.notify_schedule;
        clear_signal_    = b.clear_signal;
    }

    [[nodiscard]]
    std::expected<void, std::error_code> schedule() noexcept {
        uint32_t expected = static_cast<uint32_t>(contract_state::idle);
        uint32_t desired  = static_cast<uint32_t>(contract_state::work);

        if (!state_.compare_exchange_strong(
                expected, desired,
                std::memory_order_release,
                std::memory_order_relaxed)) [[unlikely]]
        {
            return std::unexpected(make_error_code(contract_errc::not_idle));
        }
        return {};
    }

    // Single-thread / diagnostic path: asserts work state; claims runner then runs payload.
    void invoke() noexcept {
        assert(decode_state(state_.load(std::memory_order_relaxed))
               == contract_state::work
               && "invoke() called outside of 'work' state");
        const bool ok = try_invoke();
        assert(ok && "invoke() lost runner claim — concurrent try_invoke?");
        (void)ok;
    }

    // Worker entry: at most one thread succeeds per scheduled work unit; clears scheduler
    // signal via clear_signal_fn after claiming invoke_runner_.
    [[nodiscard]] bool try_invoke() noexcept;

    [[nodiscard]]
    std::expected<void, std::error_code> release() noexcept {
        uint32_t raw = state_.load(std::memory_order_acquire);

        while (true) {
            const contract_state st = decode_state(raw);

            if (st == contract_state::idle) [[unlikely]] {
                return std::unexpected(make_error_code(contract_errc::already_idle));
            }

            if (st == contract_state::finalize) {
                if (state_.compare_exchange_weak(
                        raw,
                        static_cast<uint32_t>(contract_state::idle),
                        std::memory_order_release,
                        std::memory_order_relaxed)) [[likely]]
                {
                    state_.notify_all();
                    apply_pending_reschedule();
                    return {};
                }
                continue;
            }

            assert(st == contract_state::work);
            uint32_t desired = raw | k_release_flag;
            if (state_.compare_exchange_weak(
                    raw, desired,
                    std::memory_order_release,
                    std::memory_order_relaxed)) [[likely]]
            {
                return {};
            }
        }
    }

    [[nodiscard]] contract_state state() const noexcept {
        return decode_state(state_.load(std::memory_order_acquire));
    }

    [[nodiscard]] bool is_idle() const noexcept {
        return state() == contract_state::idle;
    }

    // From inside work_fn / finalize_fn (this_contract::current_contract == this).
    void request_reschedule() noexcept {
        pending_reschedule_.store(true, std::memory_order_release);
    }

    [[nodiscard]] std::size_t scheduler_slot() const noexcept { return slot_; }

private:
    void do_invoke() noexcept;

    void transition_to_idle() noexcept {
        state_.store(static_cast<uint32_t>(contract_state::idle),
                     std::memory_order_release);
        state_.notify_all();
        apply_pending_reschedule();
    }

    void apply_pending_reschedule() noexcept {
        if (!pending_reschedule_.exchange(false, std::memory_order_acq_rel)) {
            return;
        }
        if (schedule().has_value()) {
            if (notify_schedule_) {
                notify_schedule_(scheduler_ctx_, slot_);
            }
        }
    }

    work_fn_t     work_fn_;
    finalize_fn_t finalize_fn_;

    std::atomic<uint32_t> state_{static_cast<uint32_t>(contract_state::idle)};
    std::atomic<uint32_t> invoke_runner_{0};

    std::atomic<bool> pending_reschedule_{false};

    std::size_t slot_{static_cast<std::size_t>(-1)};
    void*       scheduler_ctx_{nullptr};
    void (*notify_schedule_)(void*, std::size_t){nullptr};
    void (*clear_signal_)(void*, std::size_t){nullptr};

    static constexpr std::size_t k_used =
        sizeof(work_fn_t) + sizeof(finalize_fn_t)
        + sizeof(std::atomic<uint32_t>) * 2 + sizeof(std::atomic<bool>)
        + sizeof(std::size_t) + sizeof(void*) + sizeof(void*) * 2;
    static constexpr std::size_t k_pad = (64 - k_used % 64) % 64;
    [[no_unique_address]] char pad_[k_pad] = {};
};

inline bool work_contract::try_invoke() noexcept {
    if (decode_state(state_.load(std::memory_order_relaxed)) != contract_state::work) {
        return false;
    }
    uint32_t expected_runner = 0;
    if (!invoke_runner_.compare_exchange_strong(
            expected_runner,
            1u,
            std::memory_order_acq_rel,
            std::memory_order_relaxed)) [[unlikely]]
    {
        return false;
    }
    if (decode_state(state_.load(std::memory_order_acquire)) != contract_state::work) {
        invoke_runner_.store(0u, std::memory_order_release);
        return false;
    }
    if (clear_signal_) {
        clear_signal_(scheduler_ctx_, slot_);
    }
    do_invoke();
    invoke_runner_.store(0u, std::memory_order_release);
    return true;
}

inline void work_contract::do_invoke() noexcept {
    struct tls_reset {
        work_contract* prev;
        explicit tls_reset(work_contract* self) noexcept
            : prev{this_contract::current_contract} {
            this_contract::current_contract = self;
        }
        ~tls_reset() { this_contract::current_contract = prev; }
    } guard{this};

    work_fn_();

    // Run finalize while externally still in work: release() may still set
    // k_release_flag; no other thread may observe finalize until the exchange below.
    finalize_fn_();

    uint32_t prev = state_.exchange(
        static_cast<uint32_t>(contract_state::finalize),
        std::memory_order_acq_rel);

    const bool release_was_pending = (prev & k_release_flag) != 0;

    if (release_was_pending) [[unlikely]] {
        transition_to_idle();
    }
}

inline void this_contract::reschedule() noexcept {
    if (current_contract != nullptr) {
        current_contract->request_reschedule();
    }
}

static_assert(std::atomic<uint32_t>::is_always_lock_free,
    "uint32_t atomic must be lock-free on target platform");

// ─── work_contract_group ─────────────────────────────────────────────────────

template<std::size_t N>
class work_contract_group {
public:
    using contract_t = work_contract;

    work_contract_group(
        work_contract::work_fn_t     work_fn,
        work_contract::finalize_fn_t finalize_fn = []() noexcept {}
    ) = delete;

    work_contract_group() = default;

    work_contract_group(const work_contract_group&)            = delete;
    work_contract_group& operator=(const work_contract_group&) = delete;

    ~work_contract_group() noexcept {
        for (std::size_t i = 0; i < N; ++i) {
            if (!constructed_.test(i)) {
                continue;
            }
            std::launder(reinterpret_cast<work_contract*>(&slots_[i]))->~work_contract();
            constructed_.reset(i);
        }
    }

    template<typename... Args>
    void emplace(std::size_t i, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<work_contract, Args...>)
    {
        assert(i < N);
        assert(!constructed_.test(i) && "work_contract_group::emplace: slot already live");
        new (&slots_[i]) work_contract(std::forward<Args>(args)...);
        constructed_.set(i);
    }

    [[nodiscard]] work_contract& operator[](std::size_t i) noexcept {
        assert(i < N);
        assert(constructed_.test(i) && "work_contract_group::operator[] on unconstructed slot");
        return *std::launder(reinterpret_cast<work_contract*>(&slots_[i]));
    }

    [[nodiscard]] const work_contract& operator[](std::size_t i) const noexcept {
        assert(i < N);
        assert(constructed_.test(i) && "work_contract_group::operator[] on unconstructed slot");
        return *std::launder(reinterpret_cast<const work_contract*>(&slots_[i]));
    }

    [[nodiscard]] bool slot_constructed(std::size_t i) const noexcept {
        assert(i < N);
        return constructed_.test(i);
    }

    static constexpr std::size_t size() noexcept { return N; }

private:
    alignas(work_contract) std::byte slots_[N][sizeof(work_contract)] = {};
    std::bitset<N>                                               constructed_{};
};

}  // namespace ocell::exec
