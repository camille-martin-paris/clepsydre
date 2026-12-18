// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <chrono>
#include <cstdint>
#include <optional>

module clepsydre.control.syringe;

namespace clepsydre::control {

bool validSyringeSettings(const SyringeSettings& settings) noexcept {
    return settings.diameter >= minSyringeDiameter && settings.diameter <= maxSyringeDiameter &&
           settings.tolerance >= minSyringeTolerance && settings.tolerance <= maxSyringeTolerance &&
           settings.tolerance < settings.diameter &&
           settings.confirmation >= std::chrono::milliseconds{0} &&
           settings.confirmation <= maxSyringeConfirmation;
}

std::optional<SyringeCause> classify(const SyringeReadings& readings,
                                     const SyringeSettings& settings) noexcept {
    if (!validSyringeSettings(settings)) {
        return SyringeCause::InvalidSettings;
    }
    if (!readings.diameter) {
        return SyringeCause::Absent;
    }
    if (!readings.seated) {
        return SyringeCause::Misplaced;
    }
    if (!readings.captured) {
        return SyringeCause::PlungerNotCaptured;
    }
    const std::uint32_t measured = *readings.diameter;
    const std::uint32_t gap =
        measured > settings.diameter ? measured - settings.diameter : settings.diameter - measured;
    if (gap > settings.tolerance) {
        return SyringeCause::ModelMismatch;
    }
    return std::nullopt;
}

SyringeMonitor::SyringeMonitor(const SyringeSettings& settings) noexcept : settings_{settings} {
    if (!validSyringeSettings(settings)) {
        fault_ = SyringeFault::InvalidParameters;
    }
}

SyringeVerdict SyringeMonitor::fail(SyringeFault fault) noexcept {
    fault_ = fault;
    return verdict();
}

SyringeVerdict SyringeMonitor::update(std::chrono::milliseconds elapsed, std::optional<bool> seated,
                                      std::optional<bool> captured,
                                      std::optional<std::uint32_t> diameter) noexcept {
    if (fault_) {
        return verdict();
    }
    if (elapsed < std::chrono::milliseconds{0} || elapsed > maxStep) {
        return fail(SyringeFault::InvalidStep);
    }
    // Sans seringue, le berceau et la capture ne disent rien : leur silence n'est pas un défaut, la
    // seringue est absente.
    if (diameter && (!seated || !captured)) {
        return fail(SyringeFault::SensorUnavailable);
    }
    if (alarm_) {
        return verdict();
    }
    const std::optional<SyringeCause> cause = classify({.seated = seated.value_or(false),
                                                        .captured = captured.value_or(false),
                                                        .diameter = diameter},
                                                       settings_);
    if (!cause) {
        since_.reset();
        return verdict();
    }
    // La durée court dès le premier relevé fautif, quelle que soit la cause : des causes qui
    // alternent (capteurs qui scintillent) ne remettent pas la confirmation à zéro.
    since_ = since_ ? *since_ + elapsed : std::chrono::milliseconds{0};
    if (*since_ >= settings_.confirmation) {
        alarm_ = cause;
    }
    return verdict();
}

} // namespace clepsydre::control
