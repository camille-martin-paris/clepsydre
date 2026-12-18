// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <chrono>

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
    // La ligne qu'aucune phase n'attend reste au repos : le courant de l'avertisseur pendant la
    // coupure, le niveau de validation pendant l'alarme (le moteur n'y est jamais validé).
    if (spec.onValidation ? readings.alarmCurrent : readings.validation) {
        failure_ = spec.onValidation ? TestFailure::SpuriousAlarm : TestFailure::SpuriousValidation;
        phase_ = TestPhase::Failed;
        return verdict();
    }
    // Le délai est une borne : un effet qui arrive après lui est un échec.
    if (timer_ > spec.delay) {
        failure_ = spec.failure;
        phase_ = TestPhase::Failed;
        return verdict();
    }
    // Deux relevés consécutifs : un relevé isolé, parasite ou périmé, ne vaut pas l'effet.
    const bool observed = (spec.onValidation ? readings.validation : readings.alarmCurrent);
    agreeing_ = observed == spec.expected ? agreeing_ + 1 : 0;
    if (agreeing_ >= confirmSamples) {
        phase_ = next(phase_);
        timer_ = std::chrono::milliseconds{0};
        agreeing_ = 0;
    }
    return verdict();
}

} // namespace clepsydre::safety
