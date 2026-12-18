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
           settings.tolerance >= 1 && settings.tolerance <= maxSyringeTolerance &&
           settings.tolerance < settings.diameter &&
           settings.confirmation >= std::chrono::milliseconds{0} &&
           settings.confirmation <= maxSyringeConfirmation;
}

std::optional<SyringeCause> classify(const SyringeReadings& readings,
                                     const SyringeSettings& settings) noexcept {
    if (!readings.diameter) {
        return SyringeCause::Absent;
    }
    if (!readings.seated) {
        return SyringeCause::Misplaced;
    }
    if (!readings.captured) {
        return SyringeCause::PlungerNotCaptured;
    }
    // Les plages des réglages gardent ces différences dans l'intervalle d'un entier de 64 bits.
    const std::int64_t gap = static_cast<std::int64_t>(*readings.diameter) -
                             static_cast<std::int64_t>(settings.diameter);
    if (gap > static_cast<std::int64_t>(settings.tolerance) ||
        gap < -static_cast<std::int64_t>(settings.tolerance)) {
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
    if (!seated || !captured) {
        return fail(SyringeFault::SensorUnavailable);
    }
    if (alarm_) {
        return verdict();
    }
    const std::optional<SyringeCause> cause =
        classify({.seated = *seated, .captured = *captured, .diameter = diameter}, settings_);
    if (!cause) {
        pending_.reset();
        return verdict();
    }
    if (cause == pending_) {
        pendingFor_ += elapsed;
    } else {
        pending_ = cause;
        pendingFor_ = std::chrono::milliseconds{0};
    }
    if (pendingFor_ >= settings_.confirmation) {
        alarm_ = cause;
    }
    return verdict();
}

} // namespace clepsydre::control
