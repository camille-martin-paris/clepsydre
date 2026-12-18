// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

// Détection d'air dans la ligne (#28, SYS-REQ-007) : plages des seuils ; bulle unitaire au seuil ;
// bulle interrompue ; cumul sur la fenêtre de 15 min, découpée en tranches d'une minute ; oubli
// des tranches anciennes ; lectures parasites du détecteur et front arrière d'une bulle ; défauts
// verrouillés. Les attendus sont calculés à la main : une période de 10 ms qui chasse 1 000 nL, vue
// par le détecteur, ajoute 1 µL à la bulle.

#include <chrono>
#include <cstdint>
#include <expect.hpp>
#include <format>
#include <optional>

import clepsydre.control.air;

namespace {

using namespace clepsydre::control;
using namespace std::chrono_literals;
using clepsydre::test::Expectations;

constexpr std::uint64_t microlitre = 1'000; // nanolitres

// Pilote d'un moniteur : volume cumulé chassé, et dernier verdict.
struct Bench {
    explicit Bench(const AirSettings& settings = defaultAirSettings) : monitor{settings, 0} {}

    // Une période qui chasse chased nanolitres, détecteur lu.
    AirVerdict step(std::chrono::milliseconds elapsed, std::uint64_t chased,
                    std::optional<bool> detected) {
        delivered += chased;
        last = monitor.update(elapsed, delivered, detected);
        return last;
    }

    // Une bulle de volume nanolitres devant le détecteur, puis 10 µL de liquide qui la séparent de
    // la suivante : trois relevés de 100 ms, soit 300 ms par bulle.
    void puff(std::uint64_t volume) {
        step(100ms, volume, true);
        step(100ms, 0, false);
        step(100ms, 10 * microlitre, false);
    }

    // Du temps sans air, par périodes de 100 ms.
    void idle(std::chrono::milliseconds duration) {
        for (std::int64_t i = 0; i < duration.count() / 100; ++i) {
            step(100ms, 0, false);
        }
    }

    // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
    AirMonitor monitor;
    std::uint64_t delivered = 0;
    AirVerdict last;
    // NOLINTEND(misc-non-private-member-variables-in-classes)
};

void parameters(Expectations& t) {
    t.expect(validAirSettings(defaultAirSettings), "les valeurs de SYS-REQ-007 sont admises");
    t.expect(defaultAirSettings.bubble == 50'000 && defaultAirSettings.cumulative == 1'000'000,
             "seuils par défaut : 50 µL et 1 mL");
    t.expect(validAirSettings({.bubble = 1'000, .cumulative = 1'000}),
             "bulle au minimum, cumul égal à la bulle : admis");
    t.expect(validAirSettings({.bubble = 50'000, .cumulative = 50'000}),
             "bulle au maximum, cumul égal : admis");
    t.expect(validAirSettings({.bubble = 20'000, .cumulative = 1'000'000}),
             "cumul au maximum : admis");
    t.expect(!validAirSettings({.bubble = 999, .cumulative = 500'000}), "bulle sous 1 µL refusée");
    t.expect(!validAirSettings({.bubble = 50'001, .cumulative = 500'000}),
             "bulle au-delà de 50 µL refusée : les seuils ne se règlent qu'à la baisse");
    t.expect(!validAirSettings({.bubble = 10'000, .cumulative = 9'999}),
             "cumul sous la bulle refusé");
    t.expect(!validAirSettings({.bubble = 10'000, .cumulative = 1'000'001}),
             "cumul au-delà de 1 mL refusé : les seuils ne se règlent qu'à la baisse");

    Bench refused{{.bubble = 0, .cumulative = 0}};
    t.expect(refused.monitor.fault() == AirFault::InvalidParameters,
             "seuils refusés : défaut dès la construction");
    const AirVerdict verdict = refused.step(10ms, 0, false);
    t.expect(verdict.fault == AirFault::InvalidParameters && !verdict.alarm,
             "défaut verrouillé, sans alarme, même avec des entrées valides");
}

void bubble(Expectations& t) {
    {
        Bench bench;
        for (int i = 0; i < 49; ++i) {
            bench.step(10ms, microlitre, true);
        }
        t.expect(!bench.last.alarm && !bench.last.fault && bench.monitor.bubbleVolume() == 49'000,
                 "49 µL d'air devant le détecteur : aucune alarme");
        bench.step(10ms, microlitre, true);
        t.expect(bench.last.alarm == AirAlarm::Bubble && !bench.last.fault &&
                     bench.monitor.bubbleVolume() == 50'000,
                 "50 µL : alarme de bulle, au seuil exact");
        bench.step(10ms, 0, false);
        t.expect(bench.last.alarm == AirAlarm::Bubble && bench.monitor.alarm() == AirAlarm::Bubble,
                 "alarme verrouillée : le détecteur ne voit plus d'air");
    }
    {
        Bench bench{{.bubble = 20'000, .cumulative = 100'000}};
        for (int i = 0; i < 19; ++i) {
            bench.step(10ms, microlitre, true);
        }
        t.expect(!bench.last.alarm, "seuil abaissé à 20 µL : 19 µL sans alarme");
        bench.step(10ms, microlitre, true);
        t.expect(bench.last.alarm == AirAlarm::Bubble, "seuil abaissé à 20 µL : alarme à 20 µL");
    }
    {
        // Deux bulles de 30 µL séparées par du liquide : aucune n'atteint 50 µL.
        Bench bench;
        bench.puff(30 * microlitre);
        t.expect(bench.monitor.bubbleVolume() == 0,
                 "le détecteur ne voit plus d'air : la bulle repart de zéro");
        bench.puff(30 * microlitre);
        t.expect(!bench.last.alarm, "deux bulles de 30 µL : aucune alarme de bulle");
        t.expect(bench.monitor.cumulatedVolume() == 60'000, "elles s'ajoutent au cumul");
    }
    {
        // Lecture parasite : le détecteur retombe à faux pendant une période toutes les ~40 µL d'un
        // bouchon d'air. Le front arrière compte (41 µL), la bulle reprend sans perdre de volume,
        // et l'alarme se déclenche à 51 µL au lieu de ne jamais se déclencher.
        Bench bench;
        for (int i = 0; i < 20; ++i) {
            bench.step(10ms, 2 * microlitre, true);
        }
        bench.step(10ms, microlitre, false);
        t.expect(bench.monitor.bubbleVolume() == 41'000 && !bench.last.alarm,
                 "front arrière : le volume de la période comptée comme de l'air (41 µL)");
        for (int i = 0; i < 4; ++i) {
            bench.step(10ms, 2 * microlitre, true);
        }
        t.expect(bench.monitor.bubbleVolume() == 49'000 && !bench.last.alarm,
                 "la bulle reprend après la lecture parasite : 49 µL");
        bench.step(10ms, 2 * microlitre, true);
        t.expect(bench.last.alarm == AirAlarm::Bubble && bench.monitor.bubbleVolume() == 51'000,
                 "alarme de bulle malgré la lecture parasite");
    }
    {
        // Interruption de 4,999 µL de liquide : la bulle continue, et le liquide est compté.
        Bench bench;
        bench.step(10ms, 30 * microlitre, true);
        bench.step(10ms, 0, false);
        bench.step(10ms, 4'999, false);
        t.expect(bench.monitor.bubbleVolume() == 30'000,
                 "interruption sous 5 µL : la bulle n'est pas remise à zéro");
        bench.step(10ms, 10 * microlitre, true);
        t.expect(bench.monitor.bubbleVolume() == 44'999 && !bench.last.alarm,
                 "la bulle reprend : l'interruption est comptée comme de l'air");
    }
    {
        // Interruption de 5 µL de liquide exactement : deux bulles.
        Bench bench;
        bench.step(10ms, 30 * microlitre, true);
        bench.step(10ms, 0, false);
        bench.step(10ms, 5'000, false);
        t.expect(bench.monitor.bubbleVolume() == 0,
                 "interruption de 5 µL : la bulle repart de zéro");
        bench.step(10ms, 10 * microlitre, true);
        t.expect(bench.monitor.bubbleVolume() == 10'000, "la nouvelle bulle ne reprend rien");
    }
    {
        // Front arrière sans volume avant : la lecture d'air n'a encore rien chassé (bas débit).
        Bench bench;
        bench.step(10ms, 0, true);
        bench.step(10ms, 49 * microlitre, false);
        t.expect(bench.monitor.bubbleVolume() == 49'000 && !bench.last.alarm,
                 "front arrière après des relevés d'air à volume nul : 49 µL comptés");
        Bench alarming;
        alarming.step(10ms, 0, true);
        alarming.step(10ms, 51 * microlitre, false);
        t.expect(alarming.last.alarm == AirAlarm::Bubble,
                 "front arrière de 51 µL après des relevés d'air à volume nul : alarme");
    }
    {
        // Interruption de plusieurs périodes après des relevés d'air qui n'ont rien chassé : le
        // volume chassé pendant l'interruption est de l'air tant que 5 µL de liquide ne se sont pas
        // écoulés, même si la bulle vaut encore 0.
        Bench bench;
        bench.step(10ms, 0, true);
        bench.step(10ms, 0, false);
        bench.step(10ms, 3 * microlitre, false);
        bench.step(10ms, 10 * microlitre, true);
        t.expect(bench.monitor.bubbleVolume() == 13'000,
                 "air, interruption de 3 µL, air de 10 µL : une seule bulle de 13 µL");
        Bench separated;
        separated.step(10ms, 0, true);
        separated.step(10ms, 0, false);
        separated.step(10ms, 6 * microlitre, false);
        separated.step(10ms, 10 * microlitre, true);
        t.expect(separated.monitor.bubbleVolume() == 10'000,
                 "6 µL de liquide entre les deux : deux bulles distinctes");
    }
    {
        // Front arrière : 2 µL chassés pendant la période où la lecture tombe à faux, alors que la
        // bulle passait encore devant le détecteur.
        Bench bench;
        bench.step(10ms, 49 * microlitre, true);
        bench.step(10ms, 2 * microlitre, false);
        t.expect(bench.last.alarm == AirAlarm::Bubble && bench.monitor.bubbleVolume() == 51'000,
                 "front arrière à 49 µL, 2 µL chassés : 51 µL, alarme");
    }
    {
        // Du liquide sans air, quel que soit son volume, ne compte pas.
        Bench bench;
        bench.step(10ms, 10'000 * microlitre, false);
        t.expect(!bench.last.alarm && bench.monitor.bubbleVolume() == 0 &&
                     bench.monitor.cumulatedVolume() == 0,
                 "10 mL de liquide devant le détecteur : ni bulle ni cumul");
    }
    {
        // Un volume énorme en une période : l'alarme, et les volumes saturent sans déborder.
        Bench bench;
        bench.step(10ms, 2'000'000'000'000, true);
        t.expect(bench.last.alarm == AirAlarm::Bubble &&
                     bench.monitor.bubbleVolume() == 1'000'000'000'000 &&
                     bench.monitor.cumulatedVolume() == 1'000'000'000'000,
                 "volume démesuré : alarme, volumes saturés");
        bench.step(10ms, 2'000'000'000'000, true);
        t.expect(bench.monitor.bubbleVolume() == 1'000'000'000'000 &&
                     bench.monitor.cumulatedVolume() == 1'000'000'000'000,
                 "volumes toujours saturés à l'appel suivant");
    }
}

void cumulative(Expectations& t) {
    {
        // Une bulle de 30 µL toutes les 20 s, suivie de 10 µL de liquide : la première période de
        // liquide est la fin de la bulle et compte comme de l'air, soit 31 µL par bulle. Le cumul
        // atteint 1 mL à la 33e bulle (32 × 31 = 992 µL, puis 8 µL), à 10 min 40 s.
        Bench bench;
        bool alarmed = false;
        for (int bubbleNumber = 1; bubbleNumber <= 40 && !alarmed; ++bubbleNumber) {
            for (int i = 0; i < 2'000 && !alarmed; ++i) {
                const std::uint64_t chased = i < 40 ? microlitre : 0;
                bench.step(10ms, chased, i < 30);
                alarmed = bench.last.alarm.has_value();
            }
            if (!alarmed) {
                t.expect(bench.monitor.cumulatedVolume() ==
                             static_cast<std::uint64_t>(bubbleNumber) * 31'000,
                         std::format("cumul après {} bulles", bubbleNumber));
            }
        }
        t.expect(bench.last.alarm == AirAlarm::Cumulative && !bench.last.fault &&
                     bench.monitor.cumulatedVolume() == 1'000'000 &&
                     bench.monitor.bubbleVolume() == 8'000,
                 "alarme de cumul à 1 mL exactement, sans bulle unitaire (8 µL en cours)");
    }
    {
        // Une bulle de 30 µL par minute pendant 40 min : 16 tranches au plus, 480 µL.
        Bench bench;
        for (int minute = 0; minute < 40; ++minute) {
            bench.puff(30 * microlitre);
            bench.idle(59'700ms);
        }
        t.expect(!bench.last.alarm && bench.monitor.cumulatedVolume() <= 480'000,
                 "1 mL réparti sur plus de 15 min : jamais d'alarme de cumul");
    }
    {
        // 840 µL en 6,3 s, puis 160 µL à 14 min 50 s : tout est dans la fenêtre de 15 min.
        Bench bench;
        for (int i = 0; i < 21; ++i) {
            bench.puff(40 * microlitre);
        }
        t.expect(bench.monitor.cumulatedVolume() == 840'000 && !bench.last.alarm,
                 "840 µL en 6,3 s : sous le seuil");
        bench.idle(885'000ms);
        for (int i = 0; i < 3; ++i) {
            bench.puff(40 * microlitre);
        }
        t.expect(!bench.last.alarm && bench.monitor.cumulatedVolume() == 960'000,
                 "120 µL de plus : 960 µL, 1 mL pas encore atteint");
        bench.puff(40 * microlitre);
        t.expect(bench.last.alarm == AirAlarm::Cumulative,
                 "160 µL de plus en moins de 15 min : alarme de cumul");
    }
    {
        // Les mêmes 840 µL, puis 160 µL après 16 min : la première tranche est oubliée.
        Bench bench;
        for (int i = 0; i < 21; ++i) {
            bench.puff(40 * microlitre);
        }
        bench.idle(960'000ms);
        t.expect(bench.monitor.cumulatedVolume() == 0,
                 "après 16 min, la tranche des 840 µL est oubliée");
        for (int i = 0; i < 4; ++i) {
            bench.puff(40 * microlitre);
        }
        t.expect(!bench.last.alarm && bench.monitor.cumulatedVolume() == 160'000,
                 "160 µL de plus : aucune alarme, les 840 µL sont hors fenêtre");
    }
}

void faults(Expectations& t) {
    {
        Bench bench;
        const AirVerdict lost = bench.step(10ms, 0, std::nullopt);
        const AirVerdict later = bench.step(10ms, 0, false);
        t.expect(lost.fault == AirFault::DetectorUnavailable && !lost.alarm &&
                     later.fault == AirFault::DetectorUnavailable,
                 "détecteur muet : défaut verrouillé, même si la lecture revient");
    }
    {
        Bench bench;
        bench.step(10ms, 50 * microlitre, true);
        const AirVerdict lost = bench.step(10ms, 0, std::nullopt);
        t.expect(lost.alarm == AirAlarm::Bubble && lost.fault == AirFault::DetectorUnavailable,
                 "défaut après une alarme : l'alarme reste signalée");
    }
    for (const auto elapsed : {0ms, 100ms}) {
        Bench bench;
        t.expect(!bench.step(elapsed, 0, false).fault,
                 std::format("intervalle de {} admis", elapsed));
    }
    for (const auto elapsed : {-1ms, 101ms}) {
        Bench bench;
        t.expect(bench.step(elapsed, 0, false).fault == AirFault::InvalidStep,
                 std::format("intervalle de {} refusé", elapsed));
    }
    {
        Bench bench;
        bench.step(10ms, 5 * microlitre, false);
        t.expect(!bench.step(10ms, 0, false).fault, "volume chassé inchangé : admis");
        bench.delivered -= 1;
        t.expect(bench.step(10ms, 0, false).fault == AirFault::VolumeRegressed,
                 "volume chassé qui décroît : défaut");
        t.expect(bench.step(10ms, 10 * microlitre, false).fault == AirFault::VolumeRegressed,
                 "défaut verrouillé");
    }
}

} // namespace

int main() {
    return Expectations{}.run([](Expectations& t) {
        parameters(t);
        bubble(t);
        cumulative(t);
        faults(t);
    });
}
