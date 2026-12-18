// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <chrono>
#include <cstdint>
#include <optional>

export module clepsydre.safety.outputs;

export import clepsydre.safety.supervision;

// Sorties du canal de sécurité (#29, ADR 0003, « Coupure » et « Alarme de repli », CTRL-001,
// CTRL-016, SYS-REQ-002, SYS-REQ-020) : validation dynamique du pilote moteur, signal de vie du
// circuit d'alarme autonome, armement de ce circuit. Conception détaillée :
// docs/design/safety-outputs.md.
//
// Les deux signaux sont des créneaux de fréquences différentes : le signal de vie change à chaque
// période où ce logiciel s'exécute, la validation toutes les deux périodes.
// Un processeur bloqué, réinitialisé ou hors tension cesse de les produire, et le matériel
// retombe dans le sens sûr : moteur non validé, alarme sur réserve si le circuit est armé. Ce
// module ne dépend ni du matériel ni du logiciel de commande ; la sortie est un niveau, que le
// pilote de la cible écrit.

export namespace clepsydre::safety {

// Cause de l'état sûr, verrouillée. Les valeurs sont stables : elles seront journalisées.
enum class SafeCause : std::uint8_t {
    SupervisionAlarm = 1, // écart de volume, vitesse ou bolus
    SupervisionFault = 2, // défaut du superviseur
    LinkLost = 3,         // le processeur de commande ne donne plus signe de vie
    InvalidStep = 4,      // intervalle négatif ou supérieur à maxStep
};

// Ce que le canal de sécurité sait à cette période.
struct OutputInputs {
    bool validated = false;    // la porte de programmation valide le moteur (perfusion, purge)
    bool stopped = false;      // plus de perfusion : arrêt, fin, ou programmation figée sans moteur
    bool commandAlive = false; // un signal de vie du processeur de commande est arrivé
    std::optional<SupervisionAlarm> alarm;
    std::optional<SupervisionFault> fault;
};

// Niveaux à écrire sur les sorties.
struct OutputLevels {
    bool validation = false; // créneau de validation du pilote moteur
    bool alive = false;      // créneau de signal de vie du circuit d'alarme autonome
    bool armed = false;      // armement du circuit d'alarme autonome
    bool alarm = false;      // déclenchement direct de l'alarme, par le canal de sécurité
};

class OutputController {
public:
    // Intervalle maximal entre deux appels à update().
    static constexpr std::chrono::milliseconds maxStep{100};

    // Silence du processeur de commande toléré. L'état sûr doit tenir dans la seconde de
    // SYS-REQ-002, avec le temps de la validation matérielle.
    static constexpr std::chrono::milliseconds linkTimeout{300};

    // À appeler à chaque période, avec l'intervalle écoulé depuis l'appel précédent.
    [[nodiscard]] OutputLevels update(std::chrono::milliseconds elapsed,
                                      const OutputInputs& inputs) noexcept;

    [[nodiscard]] std::optional<SafeCause> cause() const noexcept { return cause_; }

    [[nodiscard]] bool armed() const noexcept { return armed_; }

private:
    std::optional<SafeCause> cause_;
    bool armed_ = false;
    std::uint8_t count_ = 0;
    std::chrono::milliseconds silence_{};
};

} // namespace clepsydre::safety
