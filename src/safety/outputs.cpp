// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <chrono>
#include <optional>

module clepsydre.safety.outputs;

namespace clepsydre::safety {

OutputLevels OutputController::update(std::chrono::milliseconds elapsed,
                                      const OutputInputs& inputs) noexcept {
    const bool validStep = elapsed >= std::chrono::milliseconds{0} && elapsed <= maxStep;
    silence_ = inputs.commandAlive ? std::chrono::milliseconds{0} : silence_ + elapsed;
    if (!cause_) {
        // Première cause gardée ; l'alarme du superviseur prime sur son défaut.
        if (inputs.alarm) {
            cause_ = SafeCause::SupervisionAlarm;
        } else if (inputs.fault) {
            cause_ = SafeCause::SupervisionFault;
        } else if (silence_ > linkTimeout) {
            cause_ = SafeCause::LinkLost;
        } else if (!validStep) {
            cause_ = SafeCause::InvalidStep;
        }
    }
    if (!cause_) {
        if (inputs.validated) {
            // Armé avant que le moteur ne soit validé, et jusqu'à l'arrêt normal.
            armed_ = true;
        } else if (inputs.stopped) {
            armed_ = false;
        }
    }
    phase_ = !phase_;
    return {.validation = phase_ && inputs.validated && !cause_.has_value(),
            .alive = phase_,
            .armed = armed_,
            .alarm = armed_ && cause_.has_value()};
}

} // namespace clepsydre::safety
