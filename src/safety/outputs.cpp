// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <chrono>
#include <optional>

module clepsydre.safety.outputs;

namespace clepsydre::safety {

// Les deux unités jugent de la même façon un intervalle valide.
static_assert(OutputController::maxStep == Supervisor::maxStep);

OutputLevels OutputController::update(std::chrono::milliseconds elapsed,
                                      const OutputInputs& inputs) noexcept {
    const bool validStep = elapsed >= std::chrono::milliseconds{0} && elapsed <= maxStep;
    // Le silence ne s'accumule que sur un intervalle de confiance et tant qu'aucune cause n'est
    // gardée : un intervalle négatif ne doit pas le raccourcir, un intervalle énorme ne le fait
    // pas déborder.
    if (inputs.commandAlive) {
        silence_ = std::chrono::milliseconds{0};
    } else if (validStep && !cause_) {
        silence_ += elapsed;
    }
    if (!cause_) {
        // Première cause gardée. L'alarme du superviseur prime sur son défaut, puis l'intervalle
        // invalide, dont le silence ne dit rien, puis la perte du processeur de commande.
        if (inputs.alarm) {
            cause_ = SafeCause::SupervisionAlarm;
        } else if (inputs.fault) {
            cause_ = SafeCause::SupervisionFault;
        } else if (!validStep) {
            cause_ = SafeCause::InvalidStep;
        } else if (silence_ > linkTimeout) {
            cause_ = SafeCause::LinkLost;
        }
    }
    // Le moteur n'est validé qu'une période après l'armement : le circuit est armé avant que le
    // pilote ne puisse tourner, quel que soit l'ordre dans lequel la cible écrit les sorties.
    const bool wasArmed = armed_;
    if (inputs.validated) {
        armed_ = true;
    } else if (inputs.stopped && !cause_) {
        armed_ = false;
    }
    // Deux motifs différents : un défaut qui ferait suivre les deux lignes à un même niveau ne
    // passe pas pour un fonctionnement normal. Le signal de vie change à chaque période, la
    // validation toutes les deux.
    ++count_;
    return {.validation = (count_ & 2U) != 0 && inputs.validated && wasArmed && !cause_,
            .alive = (count_ & 1U) != 0,
            .armed = armed_,
            .alarm = armed_ && cause_.has_value()};
}

} // namespace clepsydre::safety
