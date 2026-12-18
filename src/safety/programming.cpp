// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <chrono>
#include <cstdint>
#include <optional>

module clepsydre.safety.programming;

namespace clepsydre::safety {

namespace {

constexpr std::uint64_t nanolitresPerMicrolitre = 1'000;

// Un appui frais, consommé : il n'autorise qu'un changement.
bool take(std::optional<std::chrono::milliseconds>& at, std::chrono::milliseconds now) noexcept {
    const bool fresh = at && now - *at <= ProgrammingGate::keyWindow;
    at.reset(); // un appui n'autorise qu'un changement
    return fresh;
}

} // namespace

bool validProgramming(const Programming& programming) noexcept {
    // Les plages gardent les calculs de la supervision en 64 bits.
    return programming.rate > 0 && programming.rate <= maxSupervisedRate &&
           programming.kvoRate <= maxSupervisedRate &&
           programming.bolusMaxVolume <= maxSupervisedBolusVolume &&
           programming.bolusMaxRate <= maxSupervisedRate && programming.syringeDiameter > 0 &&
           (programming.bolusMaxVolume == 0 || programming.bolusMaxRate > 0);
}

std::optional<Refusal> ProgrammingGate::propose(const Programming& programming,
                                                std::chrono::milliseconds now) noexcept {
    if (validated()) {
        return Refusal::Locked;
    }
    if (!validProgramming(programming)) {
        return Refusal::InvalidProgramming;
    }
    // La programmation figée disparaît : il faudra la confirmer de nouveau.
    pending_ = programming;
    frozen_.reset();
    clearKeys(); // un appui d'avant n'autorise rien pour cette programmation
    proposedAt_ = now;
    state_ = GateState::Proposed;
    mode_ = Mode::None;
    return std::nullopt;
}

void ProgrammingGate::observe(Key key, std::chrono::milliseconds now) noexcept {
    switch (key) {
    case Key::Confirm:
        if (state_ == GateState::Proposed) {
            if (now - proposedAt_ <= confirmWindow) {
                frozen_ = pending_;
                state_ = GateState::Frozen;
                clearKeys();
            } else {
                // Trop tard : la copie renvoyée n'est plus celle que le soignant a sous les yeux.
                pending_.reset();
                state_ = GateState::Empty;
            }
        }
        break;
    case Key::Start:
        // Un appui n'est retenu que dans un état où il peut servir.
        if (state_ == GateState::Frozen || state_ == GateState::Paused) {
            startAt_ = now;
        }
        break;
    case Key::Bolus:
        if (state_ == GateState::Running) {
            bolusAt_ = now;
        }
        break;
    case Key::Purge:
        if (state_ == GateState::Frozen) {
            purgeAt_ = now;
        }
        break;
    default: // Key::Stop
        // Sens sûr : l'appui lu suffit, sans demande de la commande.
        if (state_ == GateState::Running || state_ == GateState::Purging ||
            state_ == GateState::Paused || state_ == GateState::Frozen) {
            state_ = GateState::Stopped;
            mode_ = Mode::None;
        }
        break;
    }
}

void ProgrammingGate::clearKeys() noexcept {
    startAt_.reset();
    bolusAt_.reset();
    purgeAt_.reset();
}

std::optional<Refusal> ProgrammingGate::request(Request kind, std::uint32_t volume,
                                                std::uint32_t rate,
                                                std::chrono::milliseconds now) noexcept {
    switch (kind) {
    case Request::Pause:
        // Toujours admise, car dans le sens sûr : la validation est retirée.
        if (state_ == GateState::Running) {
            if (mode_ == Mode::Bolus) {
                // Le bolus interrompu a délivré une partie de son volume : elle ne compte pas dans
                // le volume à perfuser.
                bolusTotal_ += measured_ - (bolusEnd_ - bolusVolume_);
            }
            state_ = GateState::Paused;
            mode_ = Mode::None;
            return std::nullopt;
        }
        if (state_ == GateState::Purging) {
            state_ = GateState::Frozen;
            mode_ = Mode::None;
            return std::nullopt;
        }
        return Refusal::StateNotAllowed;
    case Request::Stop:
        if (state_ == GateState::Running || state_ == GateState::Purging ||
            state_ == GateState::Paused || state_ == GateState::Frozen) {
            state_ = GateState::Stopped;
            mode_ = Mode::None;
            return std::nullopt;
        }
        return Refusal::StateNotAllowed;
    case Request::Start:
    case Request::Resume: {
        const bool start = kind == Request::Start;
        if (state_ != (start ? GateState::Frozen : GateState::Paused)) {
            return Refusal::StateNotAllowed;
        }
        if (!take(startAt_, now)) {
            return Refusal::KeyNotObserved;
        }
        if (start) {
            base_ = Mode::Infusion;
            measured_ = 0;
            bolusTotal_ = 0;
        }
        state_ = GateState::Running;
        mode_ = base_;
        return std::nullopt;
    }
    case Request::Bolus: {
        if (state_ != GateState::Running || mode_ != Mode::Infusion) {
            return Refusal::StateNotAllowed;
        }
        const Programming program = frozen_.value_or(Programming{});
        if (volume == 0 || volume > program.bolusMaxVolume || rate == 0 ||
            rate > program.bolusMaxRate) {
            return Refusal::OutOfLimits;
        }
        if (!take(bolusAt_, now)) {
            return Refusal::KeyNotObserved;
        }
        bolusVolume_ = std::uint64_t{volume} * nanolitresPerMicrolitre;
        bolusEnd_ = measured_ + bolusVolume_;
        mode_ = Mode::Bolus;
        return std::nullopt;
    }
    default: { // Request::Purge
        // Uniquement avant le démarrage de la perfusion (SYS-REQ-014).
        if (state_ != GateState::Frozen) {
            return Refusal::StateNotAllowed;
        }
        if (volume == 0 || volume > limits_.purgeMaxVolume) {
            return Refusal::OutOfLimits;
        }
        if (!take(purgeAt_, now)) {
            return Refusal::KeyNotObserved;
        }
        measured_ = 0; // le superviseur de la purge repart de zéro
        purgeEnd_ = std::uint64_t{volume} * nanolitresPerMicrolitre;
        state_ = GateState::Purging;
        mode_ = Mode::Purge;
        return std::nullopt;
    }
    }
}

void ProgrammingGate::update(std::uint64_t measured) noexcept {
    measured_ = measured;
    if (mode_ == Mode::Purge && measured_ >= purgeEnd_) {
        state_ = GateState::Frozen;
        mode_ = Mode::None;
    } else if (mode_ == Mode::Bolus && measured_ >= bolusEnd_) {
        // Retour à la consigne continue confirmée.
        bolusTotal_ += bolusVolume_;
        mode_ = base_;
    }
    const Programming program = frozen_.value_or(Programming{});
    if (mode_ == Mode::Infusion && program.volume > 0 &&
        measured_ - bolusTotal_ >= std::uint64_t{program.volume} * nanolitresPerMicrolitre) {
        // Fin de perfusion, déclenchée par le volume que le canal de sécurité mesure.
        if (program.kvoRate > 0) {
            base_ = Mode::Kvo;
            mode_ = Mode::Kvo;
        } else {
            state_ = GateState::Stopped;
            mode_ = Mode::None;
        }
    }
}

ModeRates ProgrammingGate::rates() const noexcept {
    const Programming program = frozen_.value_or(Programming{});
    ModeRates rates;
    rates.infusion = program.rate;
    rates.kvo = program.kvoRate;
    rates.bolus = program.bolusMaxRate;
    rates.purge = limits_.purgeRate;
    rates.bolusVolume = program.bolusMaxVolume;
    return rates;
}

} // namespace clepsydre::safety
