/// Minimal work_contract example (ocell::exec).

#include <ocell/exec/work_contract.hpp>

#include <cassert>
#include <cstdio>

int main() {
    using namespace ocell::exec;

    bool work_ran = false;
    bool finalize_ran = false;

    work_contract c(
        [&]() noexcept {
            work_ran = true;
            std::puts("[work]");
        },
        [&]() noexcept {
            finalize_ran = true;
            std::puts("[finalize]");
        });

    assert(c.is_idle());
    assert(c.schedule().has_value());
    assert(c.state() == contract_state::work);
    c.invoke();
    assert(c.state() == contract_state::finalize);
    assert(c.release().has_value());
    assert(c.is_idle());
    assert(work_ran && finalize_ran);
    std::puts("ok");
    return 0;
}
