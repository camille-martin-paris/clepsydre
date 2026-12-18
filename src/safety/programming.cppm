// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <chrono>
#include <cstdint>
#include <optional>

export module clepsydre.safety.programming;

export import clepsydre.safety.supervision;

// Programmation figée et changements de mode admis par le canal de sécurité (#29, ADR 0003,
// « Verrouillage de la programmation confirmée », SW-REQ-013). Conception détaillée :
// docs/design/safety-programming.md.
//
// Un processeur de commande défaillant ne doit pas pouvoir fabriquer une programmation ou une
// confirmation : le canal de sécurité renvoie la copie qu'il a reçue, n'accepte la programmation
// que si un appui sur Confirmer, lu par ses propres entrées, suit le renvoi dans un délai borné, la
// fige, refuse toute autre programmation tant que le moteur est validé, et n'admet les changements
// de mode que selon le tableau de l'ADR. Arithmétique entière ; ni allocation dynamique ni
// exception. Le temps est le compteur monotone du processeur de sécurité.

export namespace clepsydre::safety {

// Programmation confirmée : ce que le soignant a vu dans la copie renvoyée.
struct Programming {
    std::uint32_t rate = 0;            // débit de perfusion, µL/h
    std::uint32_t volume = 0;          // volume à perfuser, µL ; 0 : sans limite
    std::uint32_t kvoRate = 0;         // débit de maintien de veine ouverte, µL/h ; 0 : arrêt
    std::uint32_t bolusMaxVolume = 0;  // limite de volume d'un bolus, µL ; 0 : bolus interdit
    std::uint32_t bolusMaxRate = 0;    // limite de débit d'un bolus, µL/h
    std::uint32_t syringeDiameter = 0; // diamètre de la seringue choisie, µm
};

// Limites de purge de la configuration de la pompe, que le canal de sécurité détient.
struct PumpLimits {
    std::uint32_t purgeMaxVolume = 0; // µL
    std::uint32_t purgeRate = 0;      // µL/h
};

// Touche lue directement par le canal de sécurité, sur ses propres entrées.
enum class Key : std::uint8_t {
    Start = 1,
    Confirm = 2,
    Stop = 3,
    Bolus = 4,
    Purge = 5,
};

enum class GateState : std::uint8_t {
    Empty = 1,    // aucune programmation confirmée
    Proposed = 2, // copie renvoyée, confirmation attendue
    Frozen = 3,   // programmation figée, moteur non validé, perfusion non démarrée
    Running = 4,  // moteur validé : perfusion, bolus ou maintien de veine ouverte
    Paused = 5,   // pause : validation retirée, reprise possible
    Purging = 6,  // purge, avant le démarrage : moteur validé
    Stopped = 7,  // arrêt ou fin de perfusion : validation retirée
};

enum class Request : std::uint8_t {
    Start = 1,
    Pause = 2,
    Resume = 3,
    Stop = 4,
    Bolus = 5,
    Purge = 6,
};

// Motif de refus. Les valeurs sont stables : elles seront journalisées.
enum class Refusal : std::uint8_t {
    Locked = 1,             // programmation refusée : le moteur est validé
    InvalidProgramming = 2, // programmation hors des plages admises
    StateNotAllowed = 3,    // changement de mode non admis depuis l'état courant
    KeyNotObserved = 4,     // aucun appui récent lu par le canal de sécurité
    OutOfLimits = 5,        // volume ou débit hors des limites confirmées
};

[[nodiscard]] bool validProgramming(const Programming& programming) noexcept;

class ProgrammingGate {
public:
    // Délai entre le renvoi de la copie et l'appui sur Confirmer, et validité d'un appui pour un
    // changement de mode.
    static constexpr std::chrono::milliseconds confirmWindow{30'000};
    static constexpr std::chrono::milliseconds keyWindow{5'000};

    explicit ProgrammingGate(const PumpLimits& limits) noexcept : limits_{limits} {}

    // Programmation reçue de la commande. Refusée tant que le moteur est validé. Acceptée, elle
    // efface la programmation figée et attend la confirmation ; echo() est la copie à renvoyer.
    [[nodiscard]] std::optional<Refusal> propose(const Programming& programming,
                                                 std::chrono::milliseconds now) noexcept;

    [[nodiscard]] const std::optional<Programming>& echo() const noexcept { return pending_; }

    // Appui lu sur les entrées propres du canal de sécurité.
    void observe(Key key, std::chrono::milliseconds now) noexcept;

    // Demande de changement de mode de la commande. volume (µL) et rate (µL/h) ne servent qu'au
    // bolus et à la purge. Le canal de sécurité décide : il ne croit pas la commande.
    [[nodiscard]] std::optional<Refusal> request(Request kind, std::uint32_t volume,
                                                 std::uint32_t rate,
                                                 std::chrono::milliseconds now) noexcept;

    // Volume mesuré par le superviseur depuis son démarrage (nanolitres), à chaque période : il
    // déclenche la fin d'un bolus, d'une purge et de la perfusion. Le superviseur est reconstruit
    // après un démarrage ou une purge accepté, avant le premier update() ; update() est appelé à
    // chaque période, donc juste avant toute demande, dont le bolus compte depuis ce volume.
    void update(std::uint64_t measured) noexcept;

    [[nodiscard]] GateState state() const noexcept { return state_; }

    // Moteur validé : l'état le dit, rien d'autre.
    [[nodiscard]] bool validated() const noexcept {
        return state_ == GateState::Running || state_ == GateState::Purging;
    }

    [[nodiscard]] Mode mode() const noexcept { return mode_; }

    // Programmation figée ; absente avant la confirmation.
    [[nodiscard]] const std::optional<Programming>& programming() const noexcept { return frozen_; }

    // Débits et volume de bolus que le superviseur doit appliquer : ceux de la programmation
    // figée et de la configuration de la pompe.
    [[nodiscard]] ModeRates rates() const noexcept;

private:
    void clearKeys() noexcept;
    [[nodiscard]] bool take(std::optional<std::chrono::milliseconds>& at,
                            std::chrono::milliseconds now) const noexcept;

    PumpLimits limits_;
    GateState state_ = GateState::Empty;
    Mode mode_ = Mode::None;
    Mode base_ = Mode::None; // perfusion ou maintien de veine ouverte, sous un bolus ou une pause
    std::optional<Programming> pending_;
    std::optional<Programming> frozen_;
    std::chrono::milliseconds proposedAt_{};
    std::optional<std::chrono::milliseconds> startAt_;
    std::optional<std::chrono::milliseconds> bolusAt_;
    std::optional<std::chrono::milliseconds> purgeAt_;
    std::uint64_t measured_ = 0;
    std::uint64_t bolusEnd_ = 0;
    std::uint64_t bolusTotal_ = 0;
    std::uint64_t bolusVolume_ = 0;
    std::uint64_t purgeEnd_ = 0;
};

} // namespace clepsydre::safety
