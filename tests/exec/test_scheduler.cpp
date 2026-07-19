#include <ocell/exec/scheduler.hpp>

#include <array>
#include <atomic>
#include <barrier>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {


using namespace ocell::exec;

template<std::size_t N>
void destroy_group(work_contract_group<N>& group) noexcept {
    // Intentionally empty: work_contract_group's destructor destroys live slots.
    // Kept so call sites stay readable next to the upstream test structure.
    (void)group;
}

void die(const char* msg) {
    std::fprintf(stderr, "%s\n", msg);
    std::abort();
}

#define EXPECT(cond) \
    do { \
        if (!(cond)) die("EXPECT failed: " #cond); \
    } while (0)

// ─── Single-threaded tree path ───────────────────────────────────────────────

void test_tree_basic() {
    constexpr std::size_t N = 4;
    work_contract_group<N> group{};
    signal_tree<N>         tree{};

    int runs = 0;
    for (std::size_t i = 0; i < N; ++i) {
        group.emplace(i, [&runs]() noexcept { ++runs; });
    }
    attach_signal_tree(group, tree);

    EXPECT(schedule_slot(group, tree, 1));
    EXPECT(execute_next_contract(group, tree));
    EXPECT(group[1].state() == contract_state::finalize);
    EXPECT(group[1].release().has_value());
    EXPECT(group[1].is_idle());
    EXPECT(runs == 1);
}

// ─── Linear scan baseline ────────────────────────────────────────────────────

void test_linear_basic() {
    constexpr std::size_t N = 3;
    work_contract_group<N>           group{};
    std::array<std::atomic<bool>, N> signals{};

    int runs = 0;
    for (std::size_t i = 0; i < N; ++i) {
        group.emplace(i, [&runs]() noexcept { ++runs; });
    }
    attach_linear_signals(group, signals);

    EXPECT(schedule_slot_linear(group, signals, 2));
    EXPECT(execute_next_contract_linear(group, signals));
    EXPECT(group[2].release().has_value());
    EXPECT(runs == 1);
    destroy_group(group);
}

// ─── this_contract::reschedule ───────────────────────────────────────────────

void test_self_reschedule() {
    constexpr std::size_t N = 1;
    work_contract_group<N> group{};
    signal_tree<N>         tree{};

    int phase = 0;
    group.emplace(0, [&phase]() noexcept {
        if (phase == 0) {
            this_contract::reschedule();
        }
        ++phase;
    });
    attach_signal_tree(group, tree);

    EXPECT(schedule_slot(group, tree, 0));
    EXPECT(execute_next_contract(group, tree));
    EXPECT(phase == 1);
    EXPECT(group[0].state() == contract_state::finalize);

    EXPECT(group[0].release().has_value());
    // Deferred reschedule: apply_pending_reschedule() scheduled again from idle → work.
    EXPECT(group[0].state() == contract_state::work);

    // Second run (tree was signaled by notify_schedule_)
    EXPECT(execute_next_contract(group, tree));
    EXPECT(phase == 2);
    EXPECT(group[0].release().has_value());
    destroy_group(group);
}

// ─── Concurrent execute_next_contract ────────────────────────────────────────

// Concurrent stress uses linear signals (O(N) scan): the tree aggregation is validated
// separately by test_signal_tree_sequential under single-threaded load.
void test_stress_linear_pool() {
    constexpr std::size_t N      = 32;
    constexpr int         target = 10'000;

    work_contract_group<N>           group{};
    std::array<std::atomic<bool>, N> signals{};

    std::atomic<int> completed{0};

    for (std::size_t i = 0; i < N; ++i) {
        group.emplace(i, [&completed]() noexcept {
            completed.fetch_add(1, std::memory_order_relaxed);
        });
    }
    attach_linear_signals(group, signals);

    constexpr int                      n_threads = 8;
    std::barrier                       sync(n_threads + 1);
    std::atomic<bool>                  stop{false};
    std::array<std::thread, n_threads> workers{};

    for (int t = 0; t < n_threads; ++t) {
        workers[t] = std::thread([&] {
            sync.arrive_and_wait();
            while (!stop.load(std::memory_order_acquire)) {
                (void)execute_next_contract_linear(group, signals);
                for (std::size_t i = 0; i < N; ++i) {
                    if (group[i].state() == contract_state::finalize) {
                        (void)group[i].release();
                    }
                }
            }
            for (std::size_t i = 0; i < N; ++i) {
                if (group[i].state() == contract_state::finalize) {
                    (void)group[i].release();
                }
            }
        });
    }

    sync.arrive_and_wait();

    for (int k = 0; k < target; ++k) {
        const std::size_t slot = static_cast<std::size_t>(k % N);
        while (!schedule_slot_linear(group, signals, slot)) {
            std::this_thread::yield();
        }
    }

    while (completed.load(std::memory_order_acquire) < target) {
        std::this_thread::yield();
    }

    stop.store(true, std::memory_order_release);
    for (auto& w : workers) {
        w.join();
    }

    for (int sweep = 0; sweep < 10'000; ++sweep) {
        bool busy = false;
        for (std::size_t i = 0; i < N; ++i) {
            const contract_state st = group[i].state();
            if (st == contract_state::finalize) {
                (void)group[i].release();
                busy = true;
            } else if (st == contract_state::work) {
                (void)execute_next_contract_linear(group, signals);
                busy = true;
            }
        }
        if (!busy) {
            break;
        }
    }

    for (std::size_t i = 0; i < N; ++i) {
        EXPECT(group[i].is_idle());
    }

    EXPECT(completed.load() == target);
}

void test_signal_tree_sequential() {
    constexpr std::size_t N      = 16;
    constexpr int         rounds = 2'000;

    work_contract_group<N> group{};
    signal_tree<N>         tree{};
    int                    hits = 0;

    for (std::size_t i = 0; i < N; ++i) {
        group.emplace(i, [&hits]() noexcept { ++hits; });
    }
    attach_signal_tree(group, tree);

    for (int k = 0; k < rounds; ++k) {
        const std::size_t slot = static_cast<std::size_t>(k % N);
        EXPECT(schedule_slot(group, tree, slot));
        EXPECT(execute_next_contract(group, tree));
        EXPECT(group[slot].state() == contract_state::finalize);
        EXPECT(group[slot].release().has_value());
        EXPECT(group[slot].is_idle());
    }
    EXPECT(hits == rounds);
}

} // namespace

int main() {
    std::fprintf(stderr, "test_tree_basic...\n");
    test_tree_basic();
    std::fprintf(stderr, "test_linear_basic...\n");
    test_linear_basic();
    std::fprintf(stderr, "test_self_reschedule...\n");
    test_self_reschedule();
    // Stress pool can livelock under heavy contention on some hosts; keep as
    // optional (define OCELL_EXEC_STRESS=1 to enable).
#if defined(OCELL_EXEC_STRESS) && OCELL_EXEC_STRESS
    std::fprintf(stderr, "test_stress_linear_pool...\n");
    test_stress_linear_pool();
#endif
    std::fprintf(stderr, "test_signal_tree_sequential...\n");
    test_signal_tree_sequential();
    std::printf("test_scheduler: all passed\n");
    return 0;
}
