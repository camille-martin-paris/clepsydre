// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

// Présence et position de la seringue (#28, SYS-REQ-006, SYS-REQ-047) : plages des réglages ;
// classement des lectures (absente, mal placée, piston non capturé, modèle différent) avec ses
// bornes de tolérance ; confirmation par la durée ; alarme verrouillée ; défauts verrouillés. Les
// attendus sont calculés à la main, avec un modèle de 16,5 mm de diamètre extérieur, 0,5 mm de
// tolérance et 100 ms de confirmation, et une période de 10 ms.

#include <chrono>
#include <cstdint>
#include <expect.hpp>
#include <format>
#include <optional>

import clepsydre.control.syringe;

namespace {

using namespace clepsydre::control;
using namespace std::chrono_literals;
using clepsydre::test::Expectations;

SyringeSettings settings() {
    return {.diameter = 16'500, .tolerance = 500, .confirmation = 100ms};
}

// Seringue en place, piston capturé, de 16,5 mm.
SyringeReadings healthy() {
    return {.seated = true, .captured = true, .diameter = 16'500};
}

bool is(std::optional<SyringeCause> actual, SyringeCause expected) {
    return actual && *actual == expected;
}

void parameters(Expectations& t) {
    t.expect(validSyringeSettings(settings()), "réglages d'exemple admis");
    const auto with = [](auto change) {
        SyringeSettings result = settings();
        change(result);
        return validSyringeSettings(result);
    };
    t.expect(!with([](SyringeSettings& s) { s.diameter = 999; }), "diamètre sous 1 mm refusé");
    t.expect(with([](SyringeSettings& s) {
                 s.diameter = 1'000;
                 s.tolerance = 999;
             }),
             "diamètre de 1 mm admis, avec une tolérance sous le diamètre");
    t.expect(with([](SyringeSettings& s) { s.diameter = 100'000; }), "diamètre de 100 mm admis");
    t.expect(!with([](SyringeSettings& s) { s.diameter = 100'001; }),
             "diamètre au-delà de 100 mm refusé");
    t.expect(!with([](SyringeSettings& s) { s.tolerance = 0; }), "tolérance nulle refusée");
    t.expect(with([](SyringeSettings& s) { s.tolerance = 1; }), "tolérance de 1 µm admise");
    t.expect(with([](SyringeSettings& s) { s.tolerance = 5'000; }), "tolérance de 5 mm admise");
    t.expect(!with([](SyringeSettings& s) { s.tolerance = 5'001; }),
             "tolérance au-delà de 5 mm refusée");
    t.expect(!with([](SyringeSettings& s) {
        s.diameter = 1'000;
        s.tolerance = 1'000;
    }),
             "tolérance égale au diamètre refusée");
    t.expect(!with([](SyringeSettings& s) { s.confirmation = -1ms; }),
             "confirmation négative refusée");
    t.expect(with([](SyringeSettings& s) { s.confirmation = 0ms; }), "confirmation nulle admise");
    t.expect(with([](SyringeSettings& s) { s.confirmation = 500ms; }),
             "confirmation de 500 ms admise");
    t.expect(!with([](SyringeSettings& s) { s.confirmation = 501ms; }),
             "confirmation au-delà de 500 ms refusée");

    SyringeMonitor refused{{.diameter = 0, .tolerance = 0, .confirmation = 0ms}};
    t.expect(refused.fault() == SyringeFault::InvalidParameters,
             "réglages refusés : défaut dès la construction");
    const SyringeVerdict verdict = refused.update(10ms, true, true, 16'500);
    t.expect(verdict.fault == SyringeFault::InvalidParameters && !verdict.alarm,
             "défaut verrouillé, sans alarme, même avec des lectures conformes");
}

void classification(Expectations& t) {
    t.expect(!classify(healthy(), settings()),
             "seringue en place, capturée, au bon diamètre : rien");

    for (const SyringeSettings& refused :
         {SyringeSettings{.diameter = 0, .tolerance = 0, .confirmation = 0ms},
          SyringeSettings{.diameter = 16'500, .tolerance = 0, .confirmation = 0ms},
          SyringeSettings{.diameter = 16'500, .tolerance = 500, .confirmation = 501ms}}) {
        t.expect(is(classify(healthy(), refused), SyringeCause::InvalidSettings),
                 "réglages refusés : aucune seringue n'est conforme, même celle qui l'est");
        const SyringeReadings none;
        t.expect(is(classify(none, refused), SyringeCause::InvalidSettings),
                 "réglages refusés prime sur l'absence de seringue");
    }

    SyringeReadings absent = healthy();
    absent.diameter.reset();
    t.expect(is(classify(absent, settings()), SyringeCause::Absent), "aucun diamètre : absente");
    absent.seated = false;
    absent.captured = false;
    t.expect(is(classify(absent, settings()), SyringeCause::Absent),
             "absente prime sur berceau et capture, qui ne disent rien sans seringue");

    SyringeReadings misplaced = healthy();
    misplaced.seated = false;
    t.expect(is(classify(misplaced, settings()), SyringeCause::Misplaced),
             "seringue présente hors du berceau : mal placée");
    misplaced.captured = false;
    t.expect(is(classify(misplaced, settings()), SyringeCause::Misplaced),
             "mal placée prime sur le piston non capturé");

    SyringeReadings released = healthy();
    released.captured = false;
    t.expect(is(classify(released, settings()), SyringeCause::PlungerNotCaptured),
             "piston non capturé");
    released.diameter = 18'000;
    t.expect(is(classify(released, settings()), SyringeCause::PlungerNotCaptured),
             "piston non capturé prime sur le modèle différent");

    for (const std::uint32_t diameter : {16'000U, 16'500U, 17'000U}) {
        SyringeReadings readings = healthy();
        readings.diameter = diameter;
        t.expect(!classify(readings, settings()),
                 std::format("diamètre de {} µm, dans la tolérance : conforme", diameter));
    }
    for (const std::uint32_t diameter : {15'999U, 17'001U, 21'500U, 1U}) {
        SyringeReadings readings = healthy();
        readings.diameter = diameter;
        t.expect(is(classify(readings, settings()), SyringeCause::ModelMismatch),
                 std::format("diamètre de {} µm, hors tolérance : modèle différent", diameter));
    }
}

// Lectures conformes, pendant duration, par périodes de 10 ms.
void feedHealthy(SyringeMonitor& monitor, std::chrono::milliseconds duration) {
    for (std::chrono::milliseconds at = 0ms; at < duration; at += 10ms) {
        static_cast<void>(monitor.update(10ms, true, true, 16'500));
    }
}

void confirmation(Expectations& t) {
    {
        SyringeMonitor monitor{settings()};
        feedHealthy(monitor, 10s);
        t.expect(!monitor.alarm() && !monitor.fault(), "seringue conforme pendant 10 s : rien");
    }
    {
        // Une cause qui persiste 100 ms : alarme au onzième relevé.
        SyringeMonitor monitor{settings()};
        SyringeVerdict verdict;
        for (int i = 0; i < 10; ++i) {
            verdict = monitor.update(10ms, true, true, std::nullopt);
        }
        t.expect(!verdict.alarm, "seringue retirée depuis 90 ms : pas encore d'alarme");
        verdict = monitor.update(10ms, true, true, std::nullopt);
        t.expect(verdict.alarm == SyringeCause::Absent && !verdict.fault,
                 "seringue retirée depuis 100 ms : alarme d'absence");
        verdict = monitor.update(10ms, true, true, 16'500);
        t.expect(verdict.alarm == SyringeCause::Absent && monitor.alarm() == SyringeCause::Absent,
                 "alarme verrouillée, même si la seringue revient");
        verdict = monitor.update(10ms, false, false, 21'500);
        t.expect(verdict.alarm == SyringeCause::Absent, "la première cause reste signalée");
    }
    {
        // Une lecture conforme remet la confirmation à zéro.
        SyringeMonitor monitor{settings()};
        for (int i = 0; i < 10; ++i) {
            static_cast<void>(monitor.update(10ms, false, true, 16'500));
        }
        static_cast<void>(monitor.update(10ms, true, true, 16'500));
        for (int i = 0; i < 10; ++i) {
            static_cast<void>(monitor.update(10ms, false, true, 16'500));
        }
        t.expect(!monitor.alarm(), "pointe de 90 ms, lecture conforme, pointe de 90 ms : rien");
        static_cast<void>(monitor.update(10ms, false, true, 16'500));
        t.expect(monitor.alarm() == SyringeCause::Misplaced,
                 "la seconde pointe atteint 100 ms : alarme de seringue mal placée");
    }
    {
        // La durée court quelle que soit la cause : la cause signalée est celle de la
        // confirmation.
        SyringeMonitor monitor{settings()};
        for (int i = 0; i < 10; ++i) {
            static_cast<void>(monitor.update(10ms, false, true, 16'500));
        }
        for (int i = 0; i < 10; ++i) {
            static_cast<void>(monitor.update(10ms, true, false, 16'500));
        }
        t.expect(monitor.alarm() == SyringeCause::PlungerNotCaptured,
                 "90 ms de seringue mal placée, puis 100 ms de piston libéré : alarme");
    }
    {
        // Capteurs qui scintillent : des causes qui alternent à chaque période se confirment.
        SyringeMonitor monitor{settings()};
        for (int i = 0; i < 10; ++i) {
            static_cast<void>(i % 2 == 0 ? monitor.update(10ms, true, true, std::nullopt)
                                         : monitor.update(10ms, false, true, 16'500));
        }
        t.expect(!monitor.alarm(), "scintillement entre absente et mal placée : 90 ms, rien");
        static_cast<void>(monitor.update(10ms, true, true, std::nullopt));
        t.expect(monitor.alarm() == SyringeCause::Absent,
                 "le scintillement atteint 100 ms : alarme, cause lue à la confirmation");
    }
    {
        // Confirmation nulle : alarme à la première lecture fautive.
        SyringeMonitor monitor{{.diameter = 16'500, .tolerance = 500, .confirmation = 0ms}};
        t.expect(monitor.update(10ms, true, true, 18'000).alarm == SyringeCause::ModelMismatch,
                 "confirmation nulle : alarme de modèle différent à la première lecture");
    }
}

void faults(Expectations& t) {
    {
        SyringeMonitor monitor{settings()};
        const SyringeVerdict lost = monitor.update(10ms, std::nullopt, true, 16'500);
        const SyringeVerdict later = monitor.update(10ms, true, true, 16'500);
        t.expect(lost.fault == SyringeFault::SensorUnavailable && !lost.alarm &&
                     later.fault == SyringeFault::SensorUnavailable,
                 "berceau muet : défaut verrouillé, même si la lecture revient");
    }
    {
        SyringeMonitor monitor{settings()};
        t.expect(monitor.update(10ms, true, std::nullopt, 16'500).fault ==
                     SyringeFault::SensorUnavailable,
                 "capture du piston muette : défaut");
    }
    {
        SyringeMonitor monitor{{.diameter = 16'500, .tolerance = 500, .confirmation = 0ms}};
        static_cast<void>(monitor.update(10ms, true, true, std::nullopt));
        const SyringeVerdict lost = monitor.update(10ms, std::nullopt, true, 16'500);
        t.expect(lost.alarm == SyringeCause::Absent &&
                     lost.fault == SyringeFault::SensorUnavailable,
                 "défaut après une alarme : l'alarme reste signalée");
    }
    {
        // Sans seringue, le silence du berceau et de la capture n'est pas un défaut : absente.
        SyringeMonitor monitor{{.diameter = 16'500, .tolerance = 500, .confirmation = 0ms}};
        const SyringeVerdict verdict =
            monitor.update(10ms, std::nullopt, std::nullopt, std::nullopt);
        t.expect(verdict.alarm == SyringeCause::Absent && !verdict.fault,
                 "aucun diamètre, capteurs muets : seringue absente, pas de défaut");
    }
    for (const auto elapsed : {0ms, 100ms}) {
        SyringeMonitor monitor{settings()};
        t.expect(!monitor.update(elapsed, true, true, 16'500).fault,
                 std::format("intervalle de {} admis", elapsed));
    }
    for (const auto elapsed : {-1ms, 101ms}) {
        SyringeMonitor monitor{settings()};
        t.expect(monitor.update(elapsed, true, true, 16'500).fault == SyringeFault::InvalidStep,
                 std::format("intervalle de {} refusé", elapsed));
    }
}

} // namespace

int main() {
    return Expectations{}.run([](Expectations& t) {
        parameters(t);
        classification(t);
        confirmation(t);
        faults(t);
    });
}
