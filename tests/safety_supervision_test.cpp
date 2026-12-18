// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

// Supervision du volume et de la vitesse par le canal de sécurité (#29, SYS-REQ-001) : plages des
// paramètres ; volume attendu exact ; écart de volume par excès, par défaut et par aspiration ;
// emballement sur la fenêtre de 2 s ; changements de mode et bolus ; défauts verrouillés. Les
// attendus sont calculés à la main, avec une seringue de 500 mm² (500 nL par micromètre de course)
// et un capteur de position au micromètre : à 10 mL/h, le piston avance de 5,56 µm par seconde.

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <expect.hpp>
#include <format>
#include <optional>

import clepsydre.safety.supervision;

namespace {

using namespace clepsydre::safety;
using namespace std::chrono_literals;
using clepsydre::test::Expectations;

constexpr double nanolitresPerMicrometre = 500.0;

Geometry geometry() {
    return {.strokeVolume = 500'000, .resolution = 1};
}

// Débits de la programmation figée : 10 mL/h, maintien de veine ouverte à 2 mL/h, bolus de 1 mL à
// 100 mL/h, purge à 50 mL/h.
ModeRates rates() {
    return {
        .infusion = 10'000, .kvo = 2'000, .bolus = 100'000, .purge = 50'000, .bolusVolume = 1'000};
}

// Piston simulé : il avance du volume que son débit réel lui fait chasser, que le mode commandé
// soit le même ou non. Le capteur de position le lit au micromètre.
struct Bench {
    explicit Bench(const Geometry& g = geometry(), const ModeRates& r = rates())
        : supervisor{g, r, 0} {}

    // Avance de duration, par pas de step, au débit réel actualRate (µL/h), sous le mode commandé.
    // S'arrête à la première alarme ou au premier défaut.
    SupervisionVerdict run(std::chrono::milliseconds duration, Mode mode, double actualRate,
                           std::chrono::milliseconds step = 100ms) {
        for (std::chrono::milliseconds at = 0ms; at < duration; at += step) {
            volume += actualRate * static_cast<double>(step.count()) / 3'600.0;
            last = supervisor.update(step, mode, std::llround(volume / nanolitresPerMicrometre));
            elapsed += step;
            if (last.alarm || last.fault) {
                break;
            }
        }
        return last;
    }

    // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
    Supervisor supervisor;
    double volume = 0.0; // volume réellement chassé, en nanolitres
    std::chrono::milliseconds elapsed{};
    SupervisionVerdict last;
    // NOLINTEND(misc-non-private-member-variables-in-classes)
};

void parameters(Expectations& t) {
    t.expect(validSupervision(geometry(), rates()), "paramètres d'exemple admis");
    const auto with = [](auto change) {
        Geometry g = geometry();
        ModeRates r = rates();
        change(g, r);
        return validSupervision(g, r);
    };
    t.expect(!with([](Geometry& g, ModeRates&) { g.strokeVolume = 999; }),
             "section sous 1 µL/mm refusée");
    t.expect(with([](Geometry& g, ModeRates&) { g.strokeVolume = 1'000; }), "section de 1 µL/mm");
    t.expect(with([](Geometry& g, ModeRates&) { g.strokeVolume = 10'000'000; }),
             "section de 10 mL/mm admise");
    t.expect(!with([](Geometry& g, ModeRates&) { g.strokeVolume = 10'000'001; }),
             "section au-delà de 10 mL/mm refusée");
    t.expect(!with([](Geometry& g, ModeRates&) { g.resolution = 0; }), "résolution nulle refusée");
    t.expect(with([](Geometry& g, ModeRates&) { g.resolution = 100; }),
             "résolution de 100 µm admise");
    t.expect(!with([](Geometry& g, ModeRates&) { g.resolution = 101; }),
             "résolution au-delà de 100 µm refusée");
    t.expect(with([](Geometry&, ModeRates& r) { r.infusion = 1'000'000; }), "débit de 1 L/h admis");
    t.expect(!with([](Geometry&, ModeRates& r) { r.infusion = 1'000'001; }),
             "débit de perfusion au-delà de 1 L/h refusé");
    t.expect(!with([](Geometry&, ModeRates& r) { r.kvo = 1'000'001; }), "débit de maintien refusé");
    t.expect(!with([](Geometry&, ModeRates& r) { r.bolus = 1'000'001; }), "débit de bolus refusé");
    t.expect(!with([](Geometry&, ModeRates& r) { r.purge = 1'000'001; }), "débit de purge refusé");
    t.expect(with([](Geometry&, ModeRates& r) { r.bolusVolume = 1'000'000; }),
             "volume de bolus de 1 L admis");
    t.expect(!with([](Geometry&, ModeRates& r) { r.bolusVolume = 1'000'001; }),
             "volume de bolus au-delà de 1 L refusé");

    Supervisor refused{Geometry{}, ModeRates{}, 0};
    t.expect(refused.fault() == SupervisionFault::InvalidParameters,
             "paramètres refusés : défaut dès la construction");
    const SupervisionVerdict verdict = refused.update(10ms, Mode::None, 0);
    t.expect(verdict.fault == SupervisionFault::InvalidParameters && !verdict.alarm,
             "défaut verrouillé, sans alarme");
    for (const std::int64_t origin : {-1'000'000'001LL, 1'000'000'001LL}) {
        const Supervisor outOfRange{geometry(), rates(), origin};
        t.expect(outOfRange.fault() == SupervisionFault::InvalidParameters,
                 std::format("origine de {} µm hors de la course : refusée", origin));
    }
    const Supervisor atLimit{geometry(), rates(), 1'000'000'000};
    t.expect(!atLimit.fault(), "origine à la limite admise");
}

void expectedVolume(Expectations& t) {
    {
        // 10 mL/h pendant 1 h : 10 mL attendus, exactement ; le piston en a chassé autant.
        Bench bench;
        const SupervisionVerdict verdict = bench.run(3'600'000ms, Mode::Infusion, 10'000.0);
        t.expect(!verdict.alarm && !verdict.fault, "perfusion nominale pendant 1 h : rien");
        t.expect(bench.supervisor.expectedVolume() == 10'000'000, "10 mL attendus, exactement");
        t.expect(std::llabs(bench.supervisor.measuredVolume() - 10'000'000) <= 500,
                 "volume mesuré au micromètre près (500 nL)");
    }
    {
        // 0,1 mL/h pendant 36 s, par pas de 10 ms : le reste de la division est reporté, 1 000 nL.
        Bench bench{geometry(),
                    {.infusion = 100, .kvo = 0, .bolus = 0, .purge = 0, .bolusVolume = 0}};
        static_cast<void>(bench.run(36'000ms, Mode::Infusion, 100.0, 10ms));
        t.expect(bench.supervisor.expectedVolume() == 1'000,
                 "0,1 mL/h pendant 36 s en pas de 10 ms : 1 000 nL, sans dérive");
    }
    {
        // Maintien de veine ouverte et purge : leurs propres débits.
        Bench kvo;
        static_cast<void>(kvo.run(1'800'000ms, Mode::Kvo, 2'000.0));
        t.expect(kvo.supervisor.expectedVolume() == 1'000'000 && !kvo.last.alarm,
                 "maintien de veine ouverte : 2 mL/h pendant 30 min, 1 mL");
        Bench purge;
        static_cast<void>(purge.run(60'000ms, Mode::Purge, 50'000.0));
        t.expect(purge.supervisor.expectedVolume() == 833'333 && !purge.last.alarm,
                 "purge : 50 mL/h pendant 1 min, 833 333 nL (reste reporté)");
        Bench none;
        static_cast<void>(none.run(60'000ms, Mode::None, 0.0));
        t.expect(none.supervisor.expectedVolume() == 0 && !none.last.alarm,
                 "aucun mode : rien n'est attendu ni mesuré");
    }
}

void deviation(Expectations& t) {
    {
        // 12 mL/h réels pour 10 mL/h programmés : le piston reste sous la borne de vitesse (marge
        // de 10 %), l'écart de 20 % passe 0,5 mL à 900 s.
        Bench bench;
        const SupervisionVerdict verdict = bench.run(3'600'000ms, Mode::Infusion, 12'000.0);
        t.expect(verdict.alarm == SupervisionAlarm::VolumeDeviation && !verdict.fault,
                 "20 % de trop : écart de volume");
        t.expect(bench.elapsed >= 899'000ms && bench.elapsed <= 902'000ms,
                 std::format("écart détecté à 0,5 mL, soit 900 s (trouvé : {})", bench.elapsed));
    }
    {
        // Moteur calé, ou pas perdus sur un piston bloqué : le piston ne bouge pas.
        Bench bench;
        const SupervisionVerdict verdict = bench.run(3'600'000ms, Mode::Infusion, 0.0);
        t.expect(verdict.alarm == SupervisionAlarm::VolumeDeviation,
                 "piston immobile : écart de volume");
        t.expect(
            bench.elapsed >= 179'000ms && bench.elapsed <= 182'000ms,
            std::format("écart détecté à 0,5 mL attendu, soit 180 s (trouvé : {})", bench.elapsed));
    }
    {
        // Piston qui recule : aspiration, volume mesuré négatif.
        Bench bench;
        const SupervisionVerdict verdict = bench.run(3'600'000ms, Mode::Infusion, -10'000.0);
        t.expect(verdict.alarm == SupervisionAlarm::VolumeDeviation &&
                     bench.supervisor.measuredVolume() < 0,
                 "piston qui recule : écart de volume, volume mesuré négatif");
    }
    {
        // 5 % de trop pendant 1 h : sous le seuil de 10 %, sous la borne de vitesse.
        Bench bench;
        const SupervisionVerdict verdict = bench.run(3'600'000ms, Mode::Infusion, 10'500.0);
        t.expect(!verdict.alarm && !verdict.fault, "5 % de trop pendant 1 h : aucune alarme");
    }
    {
        // Intervalles de 10 ms et de 0 ms : l'échantillonnage de la vitesse ne change pas le
        // volume.
        Bench bench;
        static_cast<void>(bench.run(60'000ms, Mode::Infusion, 10'000.0, 10ms));
        t.expect(!bench.last.alarm && bench.supervisor.expectedVolume() == 166'666,
                 "pas de 10 ms : 166 666 nL attendus en 1 min");
        t.expect(
            !bench.supervisor
                 .update(0ms, Mode::Infusion, std::llround(bench.volume / nanolitresPerMicrometre))
                 .alarm,
            "intervalle nul admis");
    }
}

void speed(Expectations& t) {
    {
        // Emballement à 200 mL/h pour 10 mL/h : la fenêtre de 2 s se remplit, la borne est franchie
        // avant que l'écart n'atteigne 0,5 mL.
        Bench bench;
        const SupervisionVerdict verdict = bench.run(60'000ms, Mode::Infusion, 200'000.0);
        t.expect(verdict.alarm == SupervisionAlarm::SpeedExceeded && !verdict.fault,
                 "emballement : vitesse hors borne");
        t.expect(bench.elapsed >= 2'000ms && bench.elapsed <= 2'200ms,
                 std::format("détecté dès que la fenêtre de 2 s est pleine (trouvé : {})",
                             bench.elapsed));
    }
    {
        // Emballement en aspiration : même borne, dans l'autre sens.
        Bench bench;
        const SupervisionVerdict verdict = bench.run(60'000ms, Mode::Infusion, -200'000.0);
        t.expect(verdict.alarm == SupervisionAlarm::SpeedExceeded && bench.elapsed <= 2'200ms,
                 "emballement en aspiration : vitesse hors borne dès la fenêtre pleine");
    }
    {
        // Un pas du capteur de 1 mL (section de 10 mL/mm, 100 µm) : le bruit d'un pas, à l'arrêt,
        // ne fait pas d'alarme.
        Supervisor coarse{{.strokeVolume = 10'000'000, .resolution = 100}, rates(), 0};
        const SupervisionVerdict verdict = coarse.update(10ms, Mode::None, 100);
        t.expect(!verdict.alarm && !verdict.fault && coarse.measuredVolume() == 1'000'000,
                 "un pas de capteur de 1 mL à l'arrêt : sous le seuil, plancher compris");
    }
    {
        // Mouvement sans mode actif : la borne est nulle, au bruit du capteur près.
        Bench bench;
        const SupervisionVerdict verdict = bench.run(60'000ms, Mode::None, 10'000.0);
        t.expect(verdict.alarm == SupervisionAlarm::SpeedExceeded,
                 "piston qui avance sans mode actif : vitesse hors borne");
        const SupervisionVerdict later = bench.supervisor.update(10ms, Mode::None, 0);
        t.expect(later.alarm == SupervisionAlarm::SpeedExceeded && !later.fault,
                 "alarme verrouillée : elle reste signalée aux appels suivants");
        t.expect(bench.supervisor.alarm() == SupervisionAlarm::SpeedExceeded &&
                     !bench.supervisor.fault(),
                 "accesseurs : alarme levée, aucun défaut");
    }
    {
        // Mode sans débit attendu, piston immobile : rien.
        Bench bench;
        t.expect(!bench.run(60'000ms, Mode::None, 0.0).alarm, "aucun mode, piston immobile");
    }
}

void modes(Expectations& t) {
    {
        // Perfusion, bolus de 1 mL à 100 mL/h (36 s), retour à la perfusion : la fenêtre de 2 s qui
        // chevauche le changement de mode ne fait pas de fausse alarme.
        Bench bench;
        static_cast<void>(bench.run(10'000ms, Mode::Infusion, 10'000.0));
        static_cast<void>(bench.run(36'000ms, Mode::Bolus, 100'000.0));
        static_cast<void>(bench.run(60'000ms, Mode::Infusion, 10'000.0));
        t.expect(!bench.last.alarm && !bench.last.fault,
                 "bolus de 1 mL puis retour à la perfusion : aucune alarme");
        t.expect(bench.supervisor.expectedVolume() == 1'194'444,
                 "volume attendu : 27 777 nL de perfusion, 1 mL de bolus, 166 667 nL de perfusion");
    }
    {
        // Bolus qui dépasse son volume : à 1 100 µL et deux pas du capteur, au débit de bolus.
        Bench bench;
        static_cast<void>(bench.run(5'000ms, Mode::Infusion, 10'000.0));
        const SupervisionVerdict verdict = bench.run(120'000ms, Mode::Bolus, 100'000.0);
        t.expect(verdict.alarm == SupervisionAlarm::BolusOverrun && !verdict.fault,
                 "bolus au-delà du volume confirmé : alarme de bolus");
        t.expect(bench.elapsed >= 44'000ms && bench.elapsed <= 46'000ms,
                 std::format("bolus dépassé à 1 100 µL (39,6 s de bolus), soit vers 45 s "
                             "(trouvé : {})",
                             bench.elapsed));
    }
    {
        // Deux bolus successifs : chacun a sa propre origine.
        Bench bench;
        static_cast<void>(bench.run(36'000ms, Mode::Bolus, 100'000.0));
        static_cast<void>(bench.run(10'000ms, Mode::Infusion, 10'000.0));
        static_cast<void>(bench.run(36'000ms, Mode::Bolus, 100'000.0));
        t.expect(!bench.last.alarm, "deux bolus de 1 mL séparés : chacun compté depuis son début");
    }
}

void faults(Expectations& t) {
    {
        Bench bench;
        const SupervisionVerdict lost = bench.supervisor.update(10ms, Mode::None, std::nullopt);
        const SupervisionVerdict later = bench.supervisor.update(10ms, Mode::None, 0);
        t.expect(lost.fault == SupervisionFault::PositionUnavailable && !lost.alarm &&
                     later.fault == SupervisionFault::PositionUnavailable,
                 "capteur de position muet : défaut verrouillé, même si la lecture revient");
    }
    {
        Bench bench;
        static_cast<void>(bench.run(10'000ms, Mode::None, 10'000.0));
        const SupervisionVerdict lost = bench.supervisor.update(10ms, Mode::None, std::nullopt);
        t.expect(lost.alarm == SupervisionAlarm::SpeedExceeded &&
                     lost.fault == SupervisionFault::PositionUnavailable,
                 "défaut après une alarme : l'alarme reste signalée");
    }
    for (const std::int64_t position : {-1'000'000'001LL, 1'000'000'001LL}) {
        Bench bench;
        t.expect(bench.supervisor.update(10ms, Mode::None, position).fault ==
                     SupervisionFault::PositionOutOfRange,
                 std::format("position de {} µm hors de la course : défaut", position));
    }
    for (const std::int64_t position : {-1'000'000'000LL, 1'000'000'000LL}) {
        Supervisor supervisor{geometry(), rates(), position};
        t.expect(!supervisor.update(10ms, Mode::None, position).fault,
                 std::format("position de {} µm à la limite : admise", position));
    }
    for (const auto elapsed : {0ms, 100ms}) {
        Bench bench;
        t.expect(!bench.supervisor.update(elapsed, Mode::None, 0).fault,
                 std::format("intervalle de {} admis", elapsed));
    }
    for (const auto elapsed : {-1ms, 101ms}) {
        Bench bench;
        t.expect(bench.supervisor.update(elapsed, Mode::None, 0).fault ==
                     SupervisionFault::InvalidStep,
                 std::format("intervalle de {} refusé", elapsed));
    }
}

} // namespace

int main() {
    return Expectations{}.run([](Expectations& t) {
        parameters(t);
        expectedVolume(t);
        deviation(t);
        speed(t);
        modes(t);
        faults(t);
    });
}
