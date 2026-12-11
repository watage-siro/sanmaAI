#include "engine.h"

namespace sim {

// Exercise run_main's reporting and exit status with a deterministic violation.
HanchanResult playHanchan(std::array<Player*, 3>, uint64_t,
                          const EngineOptions& opt) {
    HanchanResult result;
    result.violations = opt.validate ? 1 : 0;
    return result;
}

} // namespace sim
