// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>

module clepsydre.safety.supervision;

namespace clepsydre::safety {

namespace {

constexpr std::uint64_t rateTimeDivisor = 3'600;        // µL/h × ms / 3 600 = nL
constexpr std::int64_t nanolitresPerMillimetre = 1'000; // µm × nL/mm / 1 000 = nL

// L'hypothèse de update() : un intervalle admis ne franchit jamais plus d'un instant d'échantillon.
static_assert(Supervisor::maxStep <= Supervisor::sampleInterval);

} // namespace

bool validSupervision(const Geometry& geometry, const ModeRates& rates) noexcept {
    return geometry.strokeVolume >= minStrokeVolume && geometry.strokeVolume <= maxStrokeVolume &&
           geometry.resolution >= 1 && geometry.resolution <= maxPositionResolution &&
           rates.infusion <= maxSupervisedRate && rates.kvo <= maxSupervisedRate &&
           rates.bolus <= maxSupervisedRate && rates.purge <= maxSupervisedRate &&
           rates.bolusVolume <= maxSupervisedBolusVolume;
}

Supervisor::Supervisor(const Geometry& geometry, const ModeRates& rates,
                       std::int64_t position) noexcept
    : geometry_{geometry}, rates_{rates}, origin_{position} {
    if (!validSupervision(geometry, rates) || position < -maxPosition || position > maxPosition) {
        fault_ = SupervisionFault::InvalidParameters;
    }
}

SupervisionVerdict Supervisor::fail(SupervisionFault fault) noexcept {
    fault_ = fault;
    return verdict();
}

std::uint64_t Supervisor::rateOf(Mode mode) const noexcept {
    switch (mode) {
    case Mode::Infusion:
        return rates_.infusion;
    case Mode::Bolus:
        return rates_.bolus;
    case Mode::Kvo:
        return rates_.kvo;
    case Mode::Purge:
        return rates_.purge;
    default:
        return 0;
    }
}

// Les plages de la géométrie et de la position gardent le produit sous 2 × 10¹⁶.
std::int64_t Supervisor::volumeOf(std::int64_t micrometres) const noexcept {
    return micrometres * static_cast<std::int64_t>(geometry_.strokeVolume) /
           nanolitresPerMillimetre;
}

Supervisor::Sample& Supervisor::sample(std::size_t index) noexcept {
    return *std::next(samples_.begin(), static_cast<std::ptrdiff_t>(index));
}

std::optional<SupervisionAlarm> Supervisor::bolus(Mode mode, std::int64_t before) noexcept {
    if (mode != Mode::Bolus) {
        bolusOrigin_.reset();
        return std::nullopt;
    }
    if (!bolusOrigin_) {
        bolusOrigin_ = before; // le mouvement de la première période du bolus en fait partie
    }
    // Volume confirmé, avec la marge de SYS-REQ-001, et deux pas du capteur de position.
    const std::int64_t allowance = volumeOf(2 * std::int64_t{geometry_.resolution});
    const std::int64_t limit =
        (std::int64_t{rates_.bolusVolume} * 1'000 * (100 + volumePercent) / 100) + allowance;
    if (measured_ - *bolusOrigin_ > limit) {
        return SupervisionAlarm::BolusOverrun;
    }
    return std::nullopt;
}

std::optional<SupervisionAlarm> Supervisor::speed(std::int64_t position, Mode mode) noexcept {
    sample(head_) = {.position = position, .rate = rateOf(mode)};
    head_ = (head_ + 1) % sampleCount;
    if (sampled_ < sampleCount) {
        ++sampled_;
    }
    if (sampled_ < sampleCount) {
        return std::nullopt;
    }
    // Fenêtre pleine : le plus ancien est celui que le prochain échantillon remplacera. La borne
    // est la plus haute des modes actifs pendant la fenêtre : un changement de mode en son milieu
    // ne doit pas faire de fausse alarme.
    std::uint64_t bound = 0;
    for (std::size_t i = 0; i < sampleCount; ++i) {
        bound = std::max(bound, sample(i).rate);
    }
    const std::int64_t travel =
        sample((head_ + sampleCount - 1) % sampleCount).position - sample(head_).position;
    const auto window = static_cast<std::uint64_t>(speedWindow.count());
    const std::int64_t limit = static_cast<std::int64_t>(bound * (100 + speedMarginPercent) / 100 *
                                                         window / rateTimeDivisor) +
                               volumeOf(2 * std::int64_t{geometry_.resolution});
    // Dans les deux sens : un emballement en aspiration est aussi un emballement.
    if (std::max(volumeOf(travel), -volumeOf(travel)) > limit) {
        return SupervisionAlarm::SpeedExceeded;
    }
    return std::nullopt;
}

std::optional<SupervisionAlarm> Supervisor::deviation() const noexcept {
    const auto expected = static_cast<std::int64_t>(expected_);
    const std::int64_t gap = measured_ > expected ? measured_ - expected : expected - measured_;
    // Deux pas du capteur de position s'ajoutent au seuil : un pas peut dépasser le plancher.
    const std::int64_t limit =
        std::max(expected * volumePercent / 100, static_cast<std::int64_t>(volumeFloor)) +
        volumeOf(2 * std::int64_t{geometry_.resolution});
    if (gap > limit) {
        return SupervisionAlarm::VolumeDeviation;
    }
    return std::nullopt;
}

SupervisionVerdict Supervisor::update(std::chrono::milliseconds elapsed, Mode mode,
                                      std::optional<std::int64_t> position) noexcept {
    if (fault_) {
        return verdict();
    }
    if (elapsed < std::chrono::milliseconds{0} || elapsed > maxStep) {
        return fail(SupervisionFault::InvalidStep);
    }
    if (!position) {
        return fail(SupervisionFault::PositionUnavailable);
    }
    if (*position < -maxPosition || *position > maxPosition) {
        return fail(SupervisionFault::PositionOutOfRange);
    }
    const std::int64_t before = measured_;
    measured_ = volumeOf(*position - origin_);
    const std::uint64_t total =
        remainder_ + (rateOf(mode) * static_cast<std::uint64_t>(elapsed.count()));
    expected_ += total / rateTimeDivisor;
    remainder_ = total % rateTimeDivisor;
    sinceSample_ += elapsed;
    const bool sampling = sinceSample_ >= sampleInterval;
    if (sampling) {
        sinceSample_ -= sampleInterval;
    }
    if (alarm_) {
        return verdict();
    }
    alarm_ = bolus(mode, before);
    if (!alarm_ && sampling) {
        alarm_ = speed(*position, mode);
    }
    if (!alarm_) {
        alarm_ = deviation();
    }
    return verdict();
}

} // namespace clepsydre::safety
