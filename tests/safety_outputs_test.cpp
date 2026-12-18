// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

// Sorties du canal de sécurité (#29, ADR 0003) : créneau de validation du pilote, signal de vie,
// armement du circuit d'alarme autonome, état sûr verrouillé sur alarme, défaut, perte du
// processeur de commande et intervalle invalide.

#include <chrono>
#include <cstdint>
#include <expect.hpp>
#include <format>
#include <optional>

import clepsydre.safety.outputs;

namespace {

using namespace clepsydre::safety;
using namespace std::chrono_literals;
using clepsydre::test::Expectations;

OutputInputs healthy() {
    OutputInputs inputs;
    inputs.commandAlive = true;
    return inputs;
}

OutputInputs running() {
    OutputInputs inputs = healthy();
    inputs.validated = true;
    return inputs;
}

void squareWaves(Expectations& t) {
    OutputController controller;
    // Moteur non validé : aucun créneau de validation, mais le signal de vie bat.
    bool aliveChanges = true;
    bool previous = false;
    for (int i = 0; i < 6; ++i) {
        const OutputLevels levels = controller.update(10ms, healthy());
        t.expect(!levels.validation && !levels.armed && !levels.alarm,
                 "moteur non validé : validation basse, circuit désarmé, pas d'alarme");
        aliveChanges = aliveChanges && levels.alive != previous;
        previous = levels.alive;
    }
    t.expect(aliveChanges, "le signal de vie change à chaque période");

    // Moteur validé : le créneau de validation bat, à la moitié de la fréquence au plus.
    int highs = 0;
    int lows = 0;
    bool last = true;
    bool toggling = true;
    for (int i = 0; i < 10; ++i) {
        const OutputLevels levels = controller.update(10ms, running());
        (levels.validation ? highs : lows) += 1;
        toggling = toggling && levels.alive != previous;
        previous = levels.alive;
        last = levels.armed;
    }
    t.expect(highs == 5 && lows == 5 && toggling && last,
             "moteur validé : validation en créneau, signal de vie, circuit armé");
}

void arming(Expectations& t) {
    OutputController controller;
    OutputInputs stopped = healthy();
    stopped.stopped = true;
    t.expect(!controller.update(10ms, stopped).armed && !controller.armed(),
             "arrêt sans perfusion : rien à désarmer");
    const OutputLevels started = controller.update(10ms, running());
    t.expect(started.armed && controller.armed(), "armé dès que le moteur est validé");
    t.expect(controller.update(10ms, healthy()).armed,
             "pause : le circuit reste armé, la perfusion n'est pas finie");
    const OutputLevels done = controller.update(10ms, stopped);
    t.expect(!done.armed && !done.validation && !done.alarm && !controller.cause(),
             "arrêt normal : désarmé, sans alarme");
}

void safeState(Expectations& t) {
    for (const bool alarm : {true, false}) {
        OutputController controller;
        static_cast<void>(controller.update(10ms, running()));
        OutputInputs inputs = running();
        if (alarm) {
            inputs.alarm = SupervisionAlarm::VolumeDeviation;
            inputs.fault = SupervisionFault::InvalidStep;
        } else {
            inputs.fault = SupervisionFault::PositionUnavailable;
        }
        const OutputLevels levels = controller.update(10ms, inputs);
        t.expect(!levels.validation && levels.armed && levels.alarm,
                 "alarme ou défaut en perfusion : moteur non validé, alarme directe");
        t.expect(controller.cause() ==
                     (alarm ? SafeCause::SupervisionAlarm : SafeCause::SupervisionFault),
                 "l'alarme du superviseur prime sur son défaut");
        // Verrouillé : la porte voudrait encore valider, un arrêt voudrait désarmer.
        OutputInputs stopped = healthy();
        stopped.stopped = true;
        const OutputLevels later = controller.update(10ms, stopped);
        t.expect(later.armed && later.alarm && !later.validation,
                 "état sûr verrouillé : le circuit reste armé, l'alarme continue");
        t.expect(!controller.update(10ms, running()).validation,
                 "état sûr verrouillé : la validation ne revient pas");
    }
    OutputController before;
    OutputInputs fault = healthy();
    fault.fault = SupervisionFault::InvalidParameters;
    const OutputLevels levels = before.update(10ms, fault);
    t.expect(before.cause() == SafeCause::SupervisionFault && !levels.alarm && !levels.armed,
             "défaut avant la perfusion : état sûr, circuit non armé donc sans alarme");
}

void linkLoss(Expectations& t) {
    OutputController controller;
    static_cast<void>(controller.update(10ms, running()));
    OutputInputs silent = running();
    silent.commandAlive = false;
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(controller.update(100ms, silent));
    }
    t.expect(!controller.cause(), "300 ms de silence : toléré");
    const OutputLevels levels = controller.update(1ms, silent);
    t.expect(controller.cause() == SafeCause::LinkLost && levels.alarm && !levels.validation,
             "301 ms de silence : perte du processeur de commande, alarme");

    OutputController resets;
    static_cast<void>(resets.update(10ms, running()));
    for (int i = 0; i < 10; ++i) {
        static_cast<void>(resets.update(100ms, silent));
        static_cast<void>(resets.update(100ms, running()));
    }
    t.expect(!resets.cause(), "un signe de vie remet le silence à zéro");
}

void steps(Expectations& t) {
    for (const auto elapsed : {0ms, 100ms}) {
        OutputController controller;
        static_cast<void>(controller.update(elapsed, running()));
        t.expect(!controller.cause(), std::format("intervalle de {} admis", elapsed));
    }
    for (const auto elapsed : {-1ms, 101ms}) {
        OutputController controller;
        static_cast<void>(controller.update(10ms, running()));
        const OutputLevels levels = controller.update(elapsed, running());
        t.expect(controller.cause() == SafeCause::InvalidStep && levels.alarm && !levels.validation,
                 std::format("intervalle de {} refusé : état sûr", elapsed));
    }
}

} // namespace

int main() {
    return Expectations{}.run([](Expectations& t) {
        squareWaves(t);
        arming(t);
        safeState(t);
        linkLoss(t);
        steps(t);
    });
}
