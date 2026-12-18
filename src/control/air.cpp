// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>

module clepsydre.control.air;

namespace clepsydre::control {

namespace {

// Saturation des volumes : bien au-delà de tout seuil admis, assez bas pour que les sommes ne
// débordent jamais.
constexpr std::uint64_t saturation = 1'000'000'000'000;

// L'hypothèse de update() : un intervalle admis ne franchit jamais plus d'une limite de tranche.
static_assert(AirMonitor::maxStep < AirMonitor::slice);

} // namespace

void AirMonitor::addAir(std::uint64_t volume) noexcept {
    bubble_ = std::min(bubble_ + volume, saturation);
    currentSlice() = std::min(currentSlice() + volume, saturation);
}

bool validAirSettings(const AirSettings& settings) noexcept {
    return settings.bubble >= minBubbleThreshold && settings.bubble <= maxBubbleThreshold &&
           settings.cumulative >= settings.bubble && settings.cumulative <= maxCumulativeThreshold;
}

AirMonitor::AirMonitor(const AirSettings& settings, std::uint64_t delivered) noexcept
    : settings_{settings}, delivered_{delivered} {
    if (!validAirSettings(settings)) {
        fault_ = AirFault::InvalidParameters;
    }
}

AirVerdict AirMonitor::fail(AirFault fault) noexcept {
    fault_ = fault;
    return verdict();
}

// Accès sans indice variable, que l'analyse statique refuse sur un tableau.
std::uint64_t& AirMonitor::currentSlice() noexcept {
    return *std::next(slices_.begin(), static_cast<std::ptrdiff_t>(current_));
}

std::uint64_t AirMonitor::cumulatedVolume() const noexcept {
    std::uint64_t total = 0;
    for (const std::uint64_t volume : slices_) {
        total += volume;
    }
    return total;
}

AirVerdict AirMonitor::update(std::chrono::milliseconds elapsed, std::uint64_t delivered,
                              std::optional<bool> detected) noexcept {
    if (fault_) {
        return verdict();
    }
    if (elapsed < std::chrono::milliseconds{0} || elapsed > maxStep) {
        return fail(AirFault::InvalidStep);
    }
    if (!detected) {
        return fail(AirFault::DetectorUnavailable);
    }
    if (delivered < delivered_) {
        return fail(AirFault::VolumeRegressed);
    }
    const std::uint64_t chased = std::min(delivered - delivered_, saturation);
    delivered_ = delivered;

    // L'intervalle est au plus maxStep, bien sous une tranche : au plus un changement de tranche.
    sliceTime_ += elapsed;
    if (sliceTime_ >= slice) {
        sliceTime_ -= slice;
        current_ = (current_ + 1) % sliceCount;
        currentSlice() = 0;
    }

    if (*detected) {
        addAir(gap_ + chased);
        gap_ = 0;
        inBubble_ = true;
    } else if (wasAir_) {
        // Front arrière : le volume chassé pendant la période où la lecture tombe à faux peut
        // encore être de l'air, même si les périodes d'air n'ont encore rien chassé. Il est
        // compté, au plus d'une période de volume en excès.
        addAir(chased);
    } else if (inBubble_) {
        gap_ += chased;
        if (gap_ >= bubbleGap) {
            bubble_ = 0;
            gap_ = 0;
            inBubble_ = false;
        }
    }
    wasAir_ = *detected;

    if (!alarm_) {
        if (bubble_ >= settings_.bubble) {
            alarm_ = AirAlarm::Bubble;
        } else if (cumulatedVolume() >= settings_.cumulative) {
            alarm_ = AirAlarm::Cumulative;
        }
    }
    return verdict();
}

} // namespace clepsydre::control
