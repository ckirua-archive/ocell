#include <ocell/ocell.hpp>
#include <ocell/timer.h>

namespace ocell {

uint64_t nano_time() { return ::NanoTime(); }

}  // namespace ocell
