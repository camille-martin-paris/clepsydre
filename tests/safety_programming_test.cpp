// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

// Programmation figée et changements de mode du canal de sécurité (#29, ADR 0003, SW-REQ-013) :
// confirmation observée par ses propres entrées, verrouillage tant que le moteur est validé,
// tableau des changements de mode, fin de bolus, de purge et de perfusion déclenchées par le volume
// qu'il mesure.

#include <chrono>
#include <cstdint>
#include <expect.hpp>
#include <format>
#include <optional>

import clepsydre.safety.programming;

namespace {

using namespace clepsydre::safety;
using namespace std::chrono_literals;
using clepsydre::test::Expectations;

constexpr PumpLimits pumpLimits{.purgeMaxVolume = 2'000, .purgeRate = 50'000};

// 10 mL/h jusqu'à 5 mL, puis maintien à 2 mL/h ; bolus de 1 mL au plus, à 100 mL/h au plus.
Programming programming() {
    return {.rate = 10'000,
            .volume = 5'000,
            .kvoRate = 2'000,
            .bolusMaxVolume = 1'000,
            .bolusMaxRate = 100'000,
            .syringeDiameter = 16'500};
}

bool is(const std::optional<Refusal>& refusal, Refusal expected) {
    return refusal && *refusal == expected;
}

// Programmation proposée à 0 s, confirmée à 1 s.
ProgrammingGate frozen(const Programming& p = programming()) {
    ProgrammingGate gate{pumpLimits};
    static_cast<void>(gate.propose(p, 0ms));
    gate.observe(Key::Confirm, 1'000ms);
    return gate;
}

// Perfusion démarrée à 2 s.
ProgrammingGate running(const Programming& p = programming()) {
    ProgrammingGate gate = frozen(p);
    gate.observe(Key::Start, 2'000ms);
    static_cast<void>(gate.request(Request::Start, 0, 0, 2'000ms));
    return gate;
}

void validity(Expectations& t) {
    t.expect(validProgramming(programming()), "programmation d'exemple admise");
    const auto with = [](auto change) {
        Programming p = programming();
        change(p);
        return validProgramming(p);
    };
    t.expect(!with([](Programming& p) { p.rate = 0; }), "débit nul refusé");
    t.expect(with([](Programming& p) { p.rate = 1'000'000; }), "débit de 1 L/h admis");
    t.expect(!with([](Programming& p) { p.rate = 1'000'001; }), "débit au-delà de 1 L/h refusé");
    t.expect(!with([](Programming& p) { p.kvoRate = 1'000'001; }),
             "maintien au-delà de 1 L/h refusé");
    t.expect(!with([](Programming& p) { p.bolusMaxVolume = 1'000'001; }),
             "bolus au-delà de 1 L refusé");
    t.expect(!with([](Programming& p) { p.bolusMaxRate = 1'000'001; }),
             "débit de bolus au-delà de 1 L/h refusé");
    t.expect(!with([](Programming& p) { p.syringeDiameter = 0; }), "diamètre nul refusé");
    t.expect(!with([](Programming& p) { p.bolusMaxRate = 0; }), "bolus permis sans débit : refusé");
    t.expect(with([](Programming& p) {
                 p.bolusMaxVolume = 0;
                 p.bolusMaxRate = 0;
             }),
             "bolus interdit : admis");
}

void confirmation(Expectations& t) {
    ProgrammingGate gate{pumpLimits};
    t.expect(gate.state() == GateState::Empty && !gate.programming() && !gate.echo(),
             "au départ : aucune programmation");
    t.expect(!gate.propose(programming(), 0ms), "programmation reçue");
    t.expect(gate.state() == GateState::Proposed && gate.echo() && gate.echo()->rate == 10'000 &&
                 gate.echo()->syringeDiameter == 16'500,
             "copie renvoyée, confirmation attendue");
    t.expect(!gate.programming() && !gate.validated(),
             "rien n'est figé avant l'appui sur Confirmer");
    gate.observe(Key::Confirm, 30'000ms);
    t.expect(gate.state() == GateState::Frozen && gate.programming() &&
                 gate.programming()->volume == 5'000,
             "appui à 30 s, borne comprise : programmation figée");
    gate.observe(Key::Confirm, 31'000ms);
    t.expect(gate.state() == GateState::Frozen, "un appui hors attente est ignoré");

    ProgrammingGate late{pumpLimits};
    static_cast<void>(late.propose(programming(), 0ms));
    late.observe(Key::Confirm, 30'001ms);
    t.expect(late.state() == GateState::Empty && !late.echo() && !late.programming(),
             "appui trop tardif : programmation abandonnée");
    late.observe(Key::Confirm, 30'002ms);
    t.expect(late.state() == GateState::Empty, "un appui sans programmation est ignoré");

    ProgrammingGate invalid{pumpLimits};
    Programming bad = programming();
    bad.rate = 0;
    t.expect(is(invalid.propose(bad, 0ms), Refusal::InvalidProgramming) &&
                 invalid.state() == GateState::Empty && !invalid.echo(),
             "programmation hors plage : refusée, rien n'est attendu");
}

void locking(Expectations& t) {
    ProgrammingGate gate = running();
    Programming other = programming();
    other.rate = 200'000;
    t.expect(is(gate.propose(other, 3'000ms), Refusal::Locked), "moteur validé : refusée");
    t.expect(gate.state() == GateState::Running &&
                 gate.programming().value_or(Programming{}).rate == 10'000,
             "la programmation figée est intacte");

    ProgrammingGate purging = frozen();
    purging.observe(Key::Purge, 2'000ms);
    static_cast<void>(purging.request(Request::Purge, 500, 0, 2'000ms));
    t.expect(is(purging.propose(other, 3'000ms), Refusal::Locked),
             "purge : moteur validé, refusée");

    // Après une pause, le chemin est le même : copie renvoyée, nouvelle confirmation.
    ProgrammingGate paused = running();
    static_cast<void>(paused.request(Request::Pause, 0, 0, 3'000ms));
    t.expect(!paused.propose(other, 4'000ms) && paused.state() == GateState::Proposed &&
                 !paused.programming(),
             "pause : nouvelle programmation admise, l'ancienne est effacée");
    paused.observe(Key::Start, 4'500ms);
    t.expect(is(paused.request(Request::Resume, 0, 0, 4'600ms), Refusal::StateNotAllowed),
             "reprise impossible avant la nouvelle confirmation");
    paused.observe(Key::Confirm, 5'000ms);
    t.expect(paused.state() == GateState::Frozen &&
                 paused.programming().value_or(Programming{}).rate == 200'000,
             "nouvelle confirmation : nouvelle programmation figée");

    ProgrammingGate stopped = running();
    static_cast<void>(stopped.request(Request::Stop, 0, 0, 3'000ms));
    t.expect(!stopped.propose(other, 4'000ms), "arrêt : nouvelle programmation admise");
}

void startAndPause(Expectations& t) {
    ProgrammingGate empty{pumpLimits};
    t.expect(is(empty.request(Request::Start, 0, 0, 0ms), Refusal::StateNotAllowed),
             "démarrage sans programmation : refusé");

    ProgrammingGate gate = frozen();
    t.expect(is(gate.request(Request::Start, 0, 0, 2'000ms), Refusal::KeyNotObserved),
             "démarrage demandé sans appui lu : refusé");
    gate.observe(Key::Start, 2'000ms);
    t.expect(is(gate.request(Request::Start, 0, 0, 7'001ms), Refusal::KeyNotObserved),
             "appui trop ancien : refusé");
    gate.observe(Key::Start, 8'000ms);
    t.expect(!gate.request(Request::Start, 0, 0, 13'000ms), "appui de moins de 5 s : admis");
    t.expect(gate.state() == GateState::Running && gate.validated() &&
                 gate.mode() == Mode::Infusion,
             "perfusion : moteur validé, mode perfusion");

    t.expect(!gate.request(Request::Pause, 0, 0, 14'000ms), "pause toujours admise");
    t.expect(gate.state() == GateState::Paused && !gate.validated() && gate.mode() == Mode::None,
             "pause : validation retirée");
    t.expect(is(gate.request(Request::Pause, 0, 0, 14'100ms), Refusal::StateNotAllowed),
             "pause de ce qui est déjà en pause : sans objet");
    t.expect(is(gate.request(Request::Resume, 0, 0, 15'000ms), Refusal::KeyNotObserved),
             "l'appui du démarrage a servi : la reprise exige le sien");
    gate.observe(Key::Start, 15'000ms);
    t.expect(!gate.request(Request::Resume, 0, 0, 15'500ms) && gate.validated() &&
                 gate.mode() == Mode::Infusion,
             "reprise avec appui observé");
    t.expect(is(gate.request(Request::Resume, 0, 0, 16'000ms), Refusal::StateNotAllowed),
             "reprise sans pause : refusée");
}

void stopping(Expectations& t) {
    {
        ProgrammingGate gate = running();
        t.expect(!gate.request(Request::Stop, 0, 0, 3'000ms) &&
                     gate.state() == GateState::Stopped && !gate.validated(),
                 "arrêt demandé en perfusion");
        t.expect(is(gate.request(Request::Stop, 0, 0, 3'100ms), Refusal::StateNotAllowed),
                 "arrêt de ce qui est arrêté : sans objet");
    }
    {
        ProgrammingGate gate = running();
        static_cast<void>(gate.request(Request::Pause, 0, 0, 3'000ms));
        t.expect(!gate.request(Request::Stop, 0, 0, 3'100ms) && gate.state() == GateState::Stopped,
                 "arrêt demandé en pause");
    }
    {
        ProgrammingGate gate = frozen();
        gate.observe(Key::Purge, 2'000ms);
        static_cast<void>(gate.request(Request::Purge, 500, 0, 2'100ms));
        t.expect(!gate.request(Request::Stop, 0, 0, 2'200ms) && gate.state() == GateState::Stopped,
                 "arrêt demandé pendant la purge");
    }
    {
        ProgrammingGate gate = frozen();
        t.expect(!gate.request(Request::Stop, 0, 0, 2'000ms) && gate.state() == GateState::Stopped,
                 "arrêt demandé avant le démarrage");
    }
    {
        ProgrammingGate gate{pumpLimits};
        t.expect(is(gate.request(Request::Stop, 0, 0, 0ms), Refusal::StateNotAllowed),
                 "arrêt sans programmation : sans objet");
    }
    // L'appui lu sur la touche Arrêt suffit, sans demande de la commande.
    for (const GateState wanted : {GateState::Running, GateState::Paused, GateState::Purging}) {
        ProgrammingGate gate = running();
        if (wanted == GateState::Paused) {
            static_cast<void>(gate.request(Request::Pause, 0, 0, 3'000ms));
        } else if (wanted == GateState::Purging) {
            gate = frozen();
            gate.observe(Key::Purge, 2'000ms);
            static_cast<void>(gate.request(Request::Purge, 500, 0, 2'100ms));
        }
        t.expect(gate.state() == wanted, "état de départ de l'appui sur Arrêt");
        gate.observe(Key::Stop, 4'000ms);
        t.expect(gate.state() == GateState::Stopped && !gate.validated() &&
                     gate.mode() == Mode::None,
                 std::format("touche Arrêt lue : validation retirée (état {})",
                             static_cast<int>(wanted)));
    }
    ProgrammingGate idle = frozen();
    idle.observe(Key::Stop, 4'000ms);
    t.expect(idle.state() == GateState::Stopped, "touche Arrêt avant le démarrage : arrêt");
    idle.observe(Key::Stop, 4'100ms);
    t.expect(idle.state() == GateState::Stopped, "touche Arrêt sans rien à arrêter : sans effet");
}

void staleKeys(Expectations& t) {
    // Un appui d'avant la confirmation n'autorise rien pour la programmation confirmée.
    ProgrammingGate gate{pumpLimits};
    gate.observe(Key::Start, 0ms);
    gate.observe(Key::Purge, 0ms);
    gate.observe(Key::Bolus, 0ms);
    static_cast<void>(gate.propose(programming(), 100ms));
    gate.observe(Key::Confirm, 200ms);
    t.expect(is(gate.request(Request::Start, 0, 0, 300ms), Refusal::KeyNotObserved),
             "appui sur Démarrer avant la programmation : ignoré");
    t.expect(is(gate.request(Request::Purge, 500, 0, 300ms), Refusal::KeyNotObserved),
             "appui sur Purge avant la programmation : ignoré");

    // Un appui lu avant la proposition, dans un état où il pouvait servir, est effacé.
    ProgrammingGate again = frozen();
    again.observe(Key::Start, 2'000ms);
    again.observe(Key::Purge, 2'000ms);
    static_cast<void>(again.propose(programming(), 2'100ms));
    again.observe(Key::Confirm, 2'200ms);
    t.expect(is(again.request(Request::Start, 0, 0, 2'300ms), Refusal::KeyNotObserved) &&
                 is(again.request(Request::Purge, 500, 0, 2'300ms), Refusal::KeyNotObserved),
             "appuis d'avant la nouvelle programmation : effacés");

    // Un appui sur Démarrer ne sert pas à l'arrêt ni au bolus ; un appui sur Bolus avant le
    // démarrage ne sert pas non plus.
    ProgrammingGate early = frozen();
    early.observe(Key::Bolus, 2'000ms);
    early.observe(Key::Start, 2'000ms);
    static_cast<void>(early.request(Request::Start, 0, 0, 2'100ms));
    t.expect(is(early.request(Request::Bolus, 500, 50'000, 2'200ms), Refusal::KeyNotObserved),
             "appui sur Bolus avant le démarrage : ignoré");
}

void bolus(Expectations& t) {
    ProgrammingGate gate = running();
    t.expect(is(gate.request(Request::Bolus, 500, 50'000, 3'000ms), Refusal::KeyNotObserved),
             "bolus sans appui lu : refusé");
    gate.observe(Key::Bolus, 3'000ms);
    t.expect(is(gate.request(Request::Bolus, 0, 50'000, 3'100ms), Refusal::OutOfLimits),
             "bolus de volume nul : refusé");
    t.expect(is(gate.request(Request::Bolus, 1'001, 50'000, 3'100ms), Refusal::OutOfLimits),
             "bolus au-delà de la limite confirmée : refusé");
    t.expect(is(gate.request(Request::Bolus, 500, 0, 3'100ms), Refusal::OutOfLimits),
             "bolus de débit nul : refusé");
    t.expect(is(gate.request(Request::Bolus, 500, 100'001, 3'100ms), Refusal::OutOfLimits),
             "bolus au-delà du débit confirmé : refusé");
    t.expect(!gate.request(Request::Bolus, 500, 50'000, 3'200ms) && gate.mode() == Mode::Bolus &&
                 gate.validated(),
             "bolus dans les limites, appui observé");
    t.expect(is(gate.request(Request::Bolus, 500, 50'000, 3'300ms), Refusal::StateNotAllowed),
             "bolus pendant un bolus : refusé");
    gate.update(499'999);
    t.expect(gate.mode() == Mode::Bolus, "bolus : 499 999 nL sur 500 000 : pas fini");
    gate.update(500'000);
    t.expect(gate.mode() == Mode::Infusion && gate.state() == GateState::Running,
             "bolus délivré : retour à la consigne continue confirmée");
    gate.observe(Key::Bolus, 4'000ms);
    t.expect(is(gate.request(Request::Bolus, 500, 50'000, 10'000ms), Refusal::KeyNotObserved),
             "appui de plus de 5 s : refusé");

    // Pause pendant un bolus : la partie délivrée ne compte pas dans le volume à perfuser.
    ProgrammingGate interrupted = running();
    interrupted.observe(Key::Bolus, 3'000ms);
    static_cast<void>(interrupted.request(Request::Bolus, 1'000, 100'000, 3'100ms));
    interrupted.update(800'000);
    static_cast<void>(interrupted.request(Request::Pause, 0, 0, 3'200ms));
    interrupted.observe(Key::Start, 4'000ms);
    static_cast<void>(interrupted.request(Request::Resume, 0, 0, 4'100ms));
    interrupted.update(5'799'999);
    t.expect(interrupted.mode() == Mode::Infusion,
             "bolus interrompu à 0,8 mL : 4 999 999 nL de perfusion, pas finie");
    interrupted.update(5'800'000);
    t.expect(interrupted.mode() == Mode::Kvo,
             "5 mL de perfusion en plus des 0,8 mL de bolus : fin");

    ProgrammingGate none = frozen();
    t.expect(is(none.request(Request::Bolus, 500, 50'000, 2'000ms), Refusal::StateNotAllowed),
             "bolus avant le démarrage : refusé");
    ProgrammingGate paused = running();
    static_cast<void>(paused.request(Request::Pause, 0, 0, 3'000ms));
    t.expect(is(paused.request(Request::Bolus, 500, 50'000, 3'100ms), Refusal::StateNotAllowed),
             "bolus en pause : refusé");

    Programming forbidden = programming();
    forbidden.bolusMaxVolume = 0;
    forbidden.bolusMaxRate = 0;
    ProgrammingGate noBolus = running(forbidden);
    noBolus.observe(Key::Bolus, 3'000ms);
    t.expect(is(noBolus.request(Request::Bolus, 1, 1, 3'100ms), Refusal::OutOfLimits),
             "bolus interdit par la programmation : refusé");
}

void endOfInfusion(Expectations& t) {
    ProgrammingGate gate = running();
    gate.update(4'999'999);
    t.expect(gate.mode() == Mode::Infusion, "4 999 999 nL sur 5 mL : la perfusion continue");
    gate.update(5'000'000);
    t.expect(gate.mode() == Mode::Kvo && gate.state() == GateState::Running && gate.validated(),
             "5 mL mesurés : maintien de veine ouverte prévu par la programmation");
    gate.update(1'000'000'000'000);
    t.expect(gate.mode() == Mode::Kvo, "le maintien de veine ouverte n'a pas de fin");
    static_cast<void>(gate.request(Request::Pause, 0, 0, 3'000ms));
    gate.observe(Key::Start, 4'000ms);
    t.expect(!gate.request(Request::Resume, 0, 0, 4'100ms) && gate.mode() == Mode::Kvo,
             "reprise après une pause du maintien : retour au maintien");

    Programming stopAtEnd = programming();
    stopAtEnd.kvoRate = 0;
    ProgrammingGate stop = running(stopAtEnd);
    stop.update(5'000'000);
    t.expect(stop.state() == GateState::Stopped && !stop.validated() && stop.mode() == Mode::None,
             "sans maintien prévu : arrêt à la fin du volume");

    Programming unlimited = programming();
    unlimited.volume = 0;
    ProgrammingGate endless = running(unlimited);
    endless.update(1'000'000'000'000);
    t.expect(endless.mode() == Mode::Infusion, "volume nul : pas de fin de perfusion");

    // Le volume du bolus ne compte pas dans le volume à perfuser.
    ProgrammingGate withBolus = running();
    withBolus.observe(Key::Bolus, 3'000ms);
    static_cast<void>(withBolus.request(Request::Bolus, 1'000, 100'000, 3'100ms));
    withBolus.update(1'000'000);
    withBolus.update(5'999'999);
    t.expect(withBolus.mode() == Mode::Infusion, "bolus de 1 mL compté à part : 5 mL de perfusion");
    withBolus.update(6'000'000);
    t.expect(withBolus.mode() == Mode::Kvo, "5 mL de perfusion en plus du bolus : fin");
}

void purge(Expectations& t) {
    ProgrammingGate gate = frozen();
    t.expect(is(gate.request(Request::Purge, 500, 0, 2'000ms), Refusal::KeyNotObserved),
             "purge sans appui lu : refusée");
    gate.observe(Key::Purge, 2'000ms);
    t.expect(is(gate.request(Request::Purge, 0, 0, 2'100ms), Refusal::OutOfLimits),
             "purge de volume nul : refusée");
    t.expect(is(gate.request(Request::Purge, 2'001, 0, 2'100ms), Refusal::OutOfLimits),
             "purge au-delà de la limite de la pompe : refusée");
    t.expect(!gate.request(Request::Purge, 2'000, 0, 2'200ms) &&
                 gate.state() == GateState::Purging && gate.mode() == Mode::Purge &&
                 gate.validated(),
             "purge dans les limites de la pompe, appui observé");
    gate.update(1'999'999);
    t.expect(gate.state() == GateState::Purging, "purge : 1 999 999 nL sur 2 mL : pas finie");
    gate.update(2'000'000);
    t.expect(gate.state() == GateState::Frozen && !gate.validated() && gate.mode() == Mode::None,
             "purge faite : retour à la programmation figée, moteur non validé");
    gate.observe(Key::Start, 3'000ms);
    t.expect(!gate.request(Request::Start, 0, 0, 3'100ms) && gate.mode() == Mode::Infusion,
             "la perfusion démarre après la purge");
    gate.observe(Key::Purge, 4'000ms);
    t.expect(is(gate.request(Request::Purge, 500, 0, 4'100ms), Refusal::StateNotAllowed),
             "purge pendant la perfusion : refusée (SYS-REQ-014)");

    ProgrammingGate interrupted = frozen();
    interrupted.observe(Key::Purge, 2'000ms);
    static_cast<void>(interrupted.request(Request::Purge, 500, 0, 2'100ms));
    t.expect(!interrupted.request(Request::Pause, 0, 0, 2'200ms) &&
                 interrupted.state() == GateState::Frozen && !interrupted.validated(),
             "pause pendant la purge : retour à la programmation figée");
}

void rates(Expectations& t) {
    const ProgrammingGate empty{pumpLimits};
    const ModeRates before = empty.rates();
    t.expect(before.infusion == 0 && before.kvo == 0 && before.bolus == 0 &&
                 before.bolusVolume == 0 && before.purge == 50'000,
             "avant la confirmation : seule la purge de la pompe");
    const ProgrammingGate gate = frozen();
    const ModeRates after = gate.rates();
    t.expect(after.infusion == 10'000 && after.kvo == 2'000 && after.bolus == 100'000 &&
                 after.bolusVolume == 1'000 && after.purge == 50'000,
             "après la confirmation : débits de la programmation figée");
    t.expect(validSupervision({.strokeVolume = 500'000, .resolution = 1}, after),
             "les débits du canal de sécurité sont admis par le superviseur");
}

} // namespace

int main() {
    return Expectations{}.run([](Expectations& t) {
        validity(t);
        confirmation(t);
        locking(t);
        startAndPause(t);
        stopping(t);
        bolus(t);
        endOfInfusion(t);
        purge(t);
        rates(t);
        staleKeys(t);
    });
}
