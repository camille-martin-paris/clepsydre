// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

// Tests de coupure et d'alarme autonome au démarrage (#29, ADR 0003) : séquence des phases et des
// commandes, réussite avec un matériel sain et lent, échec pour chaque défaut, bornes des délais,
// intervalle invalide, états terminaux verrouillés.

#include <array>
#include <chrono>
#include <cstdint>
#include <expect.hpp>
#include <format>
#include <optional>
#include <string_view>

import clepsydre.safety.selftest;

namespace {

using namespace clepsydre::safety;
using namespace std::chrono_literals;
using clepsydre::test::Expectations;

// Défauts du matériel simulé.
struct Defects {
    bool validationStuckLow = false;  // le niveau de validation ne monte jamais
    bool validationStuckHigh = false; // le niveau de validation ne retombe jamais
    bool alarmSilent = false;         // l'avertisseur n'est jamais traversé
    bool alarmStuck = false;          // l'avertisseur reste traversé une fois le circuit armé
    bool spurious = false;            // l'avertisseur est traversé dès le départ
    std::chrono::milliseconds lag{50};
};

// Fait tourner le test contre un matériel simulé, par périodes de 10 ms.
StartupTest run(const Defects& defects) {
    StartupTest test;
    TestVerdict verdict = test.verdict();
    bool validationLevel = false;
    bool alarmLevel = false;
    bool lastValidation = false;
    bool lastAlarm = false;
    bool armedOnce = false;
    std::chrono::milliseconds validationAge{};
    std::chrono::milliseconds alarmAge{};
    for (int i = 0; i < 1'000 && !test.passed() && !test.failure(); ++i) {
        const TestDrive drive = verdict.drive;
        armedOnce = armedOnce || drive.armed;
        bool validationTarget = drive.validation;
        if (defects.validationStuckLow) {
            validationTarget = false;
        } else if (defects.validationStuckHigh) {
            validationTarget = true;
        }
        bool alarmTarget = drive.armed && !drive.alive;
        if (defects.alarmSilent) {
            alarmTarget = false;
        } else if (defects.alarmStuck) {
            alarmTarget = armedOnce;
        }
        validationAge = validationTarget == lastValidation ? validationAge + 10ms : 0ms;
        lastValidation = validationTarget;
        alarmAge = alarmTarget == lastAlarm ? alarmAge + 10ms : 0ms;
        lastAlarm = alarmTarget;
        if (validationAge >= defects.lag) {
            validationLevel = validationTarget;
        }
        if (alarmAge >= defects.lag) {
            alarmLevel = alarmTarget;
        }
        verdict = test.update(
            10ms, {.validation = validationLevel, .alarmCurrent = alarmLevel || defects.spurious});
    }
    return test;
}

void sequence(Expectations& t) {
    StartupTest test;
    TestVerdict verdict = test.verdict();
    t.expect(verdict.phase == TestPhase::CutoffEnable && verdict.drive.validation &&
                 verdict.drive.alive && !verdict.drive.armed && !verdict.failure,
             "départ : créneau de validation émis, signal de vie émis, circuit désarmé");
    verdict = test.update(10ms, {.validation = false, .alarmCurrent = false});
    t.expect(verdict.phase == TestPhase::CutoffEnable, "niveau pas encore monté : on attend");
    verdict = test.update(10ms, {.validation = true, .alarmCurrent = false});
    t.expect(verdict.phase == TestPhase::CutoffRelease && !verdict.drive.validation &&
                 verdict.drive.alive && !verdict.drive.armed,
             "niveau monté : créneau arrêté");
    verdict = test.update(10ms, {.validation = false, .alarmCurrent = false});
    t.expect(verdict.phase == TestPhase::AlarmArm && !verdict.drive.validation &&
                 !verdict.drive.alive && verdict.drive.armed,
             "niveau retombé : circuit armé, signal de vie arrêté");
    verdict = test.update(10ms, {.validation = false, .alarmCurrent = true});
    t.expect(verdict.phase == TestPhase::AlarmRelease && verdict.drive.alive &&
                 !verdict.drive.armed,
             "avertisseur traversé : circuit désarmé, signal de vie rétabli");
    verdict = test.update(10ms, {.validation = false, .alarmCurrent = false});
    t.expect(verdict.phase == TestPhase::Passed && test.passed() && !verdict.failure &&
                 !verdict.drive.validation && verdict.drive.alive && !verdict.drive.armed,
             "courant coupé : tests réussis, sorties au repos");
    static_cast<void>(test.update(1'000ms, {.validation = true, .alarmCurrent = true}));
    t.expect(test.passed() && !test.failure(), "réussite verrouillée, quoi qu'on mesure ensuite");
}

void plant(Expectations& t) {
    t.expect(run({}).passed(), "matériel sain, lent de 50 ms : réussite");
    t.expect(run({.lag = 0ms}).passed(), "matériel instantané : réussite");
    t.expect(run({.lag = 190ms}).passed(), "niveau de validation lent de 190 ms : réussite");

    const auto fails = [&t](const Defects& defects, TestFailure expected, std::string_view what) {
        const StartupTest test = run(defects);
        t.expect(!test.passed() && test.phase() == TestPhase::Failed && test.failure() == expected,
                 std::format("{} : échec, pompe hors service", what));
    };
    fails({.validationStuckLow = true}, TestFailure::ValidationNotRaised,
          "validation qui ne monte pas");
    fails({.validationStuckHigh = true}, TestFailure::ValidationNotReleased,
          "validation qui ne retombe pas : la coupure ne coupe pas");
    fails({.alarmSilent = true}, TestFailure::AlarmSilent, "avertisseur muet");
    fails({.alarmStuck = true}, TestFailure::AlarmNotReleased, "avertisseur qui ne s'arrête pas");
    fails({.spurious = true}, TestFailure::SpuriousAlarm,
          "courant dans l'avertisseur pendant la coupure");
    fails({.lag = 300ms}, TestFailure::ValidationNotRaised, "niveau de validation trop lent");
}

TestReadings reading(bool validation, bool alarmCurrent) {
    return {.validation = validation, .alarmCurrent = alarmCurrent};
}

// Amène le test dans la phase voulue, avec des mesures conformes.
StartupTest reach(TestPhase phase) {
    StartupTest test;
    const std::array steps{reading(true, false), reading(false, false), reading(false, true)};
    for (const TestReadings& readings : steps) {
        if (test.phase() != phase) {
            static_cast<void>(test.update(10ms, readings));
        }
    }
    return test;
}

struct Case {
    TestPhase phase;
    std::chrono::milliseconds delay;
    TestReadings waiting;
    TestReadings reached;
    TestFailure failure;
};

void deadlines(Expectations& t) {
    const std::array cases{
        Case{.phase = TestPhase::CutoffEnable,
             .delay = 200ms,
             .waiting = reading(false, false),
             .reached = reading(true, false),
             .failure = TestFailure::ValidationNotRaised},
        Case{.phase = TestPhase::CutoffRelease,
             .delay = 200ms,
             .waiting = reading(true, false),
             .reached = reading(false, false),
             .failure = TestFailure::ValidationNotReleased},
        Case{.phase = TestPhase::AlarmArm,
             .delay = 1'000ms,
             .waiting = reading(false, false),
             .reached = reading(false, true),
             .failure = TestFailure::AlarmSilent},
        Case{.phase = TestPhase::AlarmRelease,
             .delay = 500ms,
             .waiting = reading(false, true),
             .reached = reading(false, false),
             .failure = TestFailure::AlarmNotReleased},
    };
    for (const Case& c : cases) {
        StartupTest atLimit = reach(c.phase);
        t.expect(atLimit.phase() == c.phase, "phase atteinte");
        for (std::chrono::milliseconds at = 0ms; at < c.delay; at += 100ms) {
            static_cast<void>(atLimit.update(100ms, c.waiting));
        }
        t.expect(atLimit.phase() == c.phase && !atLimit.failure(),
                 std::format("phase {} : délai de {} atteint, pas encore échoué",
                             static_cast<int>(c.phase), c.delay));
        static_cast<void>(atLimit.update(0ms, c.reached));
        t.expect(atLimit.phase() != c.phase && !atLimit.failure(),
                 std::format("phase {} : effet obtenu à la limite du délai, admis",
                             static_cast<int>(c.phase)));

        StartupTest beyond = reach(c.phase);
        for (std::chrono::milliseconds at = 0ms; at < c.delay; at += 100ms) {
            static_cast<void>(beyond.update(100ms, c.waiting));
        }
        static_cast<void>(beyond.update(1ms, c.waiting));
        t.expect(beyond.failure() == c.failure && beyond.phase() == TestPhase::Failed,
                 std::format("phase {} : délai dépassé d'une milliseconde, échec",
                             static_cast<int>(c.phase)));
    }
}

void steps(Expectations& t) {
    for (const auto elapsed : {0ms, 100ms}) {
        StartupTest test;
        static_cast<void>(test.update(elapsed, {.validation = false, .alarmCurrent = false}));
        t.expect(!test.failure(), std::format("intervalle de {} admis", elapsed));
    }
    for (const auto elapsed : {-1ms, 101ms}) {
        StartupTest test;
        const TestVerdict verdict =
            test.update(elapsed, {.validation = true, .alarmCurrent = false});
        t.expect(verdict.failure == TestFailure::InvalidStep &&
                     verdict.phase == TestPhase::Failed && !verdict.drive.validation &&
                     verdict.drive.alive && !verdict.drive.armed,
                 std::format("intervalle de {} refusé : échec, sorties au repos", elapsed));
        const TestVerdict later = test.update(10ms, {.validation = true, .alarmCurrent = false});
        t.expect(later.phase == TestPhase::Failed && later.failure == TestFailure::InvalidStep,
                 "échec verrouillé");
    }
}

} // namespace

int main() {
    return Expectations{}.run([](Expectations& t) {
        sequence(t);
        plant(t);
        deadlines(t);
        steps(t);
    });
}
