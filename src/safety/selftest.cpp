// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <chrono>
#include <cstdint>
#include <optional>

module clepsydre.safety.selftest;

namespace clepsydre::safety {

namespace {

// Une phase : ce qu'elle commande, ce qu'elle attend, et ce qui arrive si cela n'arrive pas.
struct Spec {
    TestDrive drive;
    bool onValidation = false; // l'effet attendu est le niveau de validation, sinon le courant
    bool expected = false;     // niveau attendu de la ligne observée
    std::chrono::milliseconds delay{};
    TestFailure failure = TestFailure::ValidationNotRaised;
};

Spec specOf(TestPhase phase) noexcept {
    switch (phase) {
    case TestPhase::CutoffEnable:
        return {.drive = {.validation = true, .alive = true, .armed = false},
                .onValidation = true,
                .expected = true,
                .delay = StartupTest::validationDelay,
                .failure = TestFailure::ValidationNotRaised};
    case TestPhase::CutoffRelease:
        return {.drive = {.validation = false, .alive = true, .armed = false},
                .onValidation = true,
                .expected = false,
                .delay = StartupTest::validationDelay,
                .failure = TestFailure::ValidationNotReleased};
    case TestPhase::AlarmArm:
        return {.drive = {.validation = false, .alive = false, .armed = true},
                .onValidation = false,
                .expected = true,
                .delay = StartupTest::alarmDelay,
                .failure = TestFailure::AlarmSilent};
    default: // TestPhase::AlarmRelease
        return {.drive = {.validation = false, .alive = true, .armed = false},
                .onValidation = false,
                .expected = false,
                .delay = StartupTest::releaseDelay,
                .failure = TestFailure::AlarmNotReleased};
    }
}

TestPhase next(TestPhase phase) noexcept {
    switch (phase) {
    case TestPhase::CutoffEnable:
        return TestPhase::CutoffRelease;
    case TestPhase::CutoffRelease:
        return TestPhase::AlarmArm;
    case TestPhase::AlarmArm:
        return TestPhase::AlarmRelease;
    default:
        return TestPhase::Passed;
    }
}

} // namespace

TestVerdict StartupTest::verdict() const noexcept {
    // Les phases terminées laissent les sorties au repos : moteur non validé, circuit désarmé,
    // signal de vie émis.
    const bool running = phase_ != TestPhase::Passed && phase_ != TestPhase::Failed;
    return {.phase = phase_,
            .drive = running ? specOf(phase_).drive : TestDrive{},
            .failure = failure_};
}

TestVerdict StartupTest::update(std::chrono::milliseconds elapsed,
                                const TestReadings& readings) noexcept {
    if (phase_ == TestPhase::Passed || phase_ == TestPhase::Failed) {
        return verdict();
    }
    if (elapsed < std::chrono::milliseconds{0} || elapsed > maxStep) {
        failure_ = TestFailure::InvalidStep;
        phase_ = TestPhase::Failed;
        return verdict();
    }
    timer_ += elapsed;
    const Spec spec = specOf(phase_);
    // Aucun courant dans l'avertisseur tant que seule la coupure est testée.
    if (spec.onValidation && readings.alarmCurrent) {
        failure_ = TestFailure::SpuriousAlarm;
        phase_ = TestPhase::Failed;
    } else if ((spec.onValidation ? readings.validation : readings.alarmCurrent) == spec.expected) {
        phase_ = next(phase_);
        timer_ = std::chrono::milliseconds{0};
    } else if (timer_ > spec.delay) {
        failure_ = spec.failure;
        phase_ = TestPhase::Failed;
    }
    return verdict();
}

} // namespace clepsydre::safety
