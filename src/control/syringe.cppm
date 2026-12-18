// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <chrono>
#include <cstdint>
#include <optional>

export module clepsydre.control.syringe;

// Présence et position de la seringue (#28, CTRL-005, CTRL-026, SYS-REQ-006, SYS-REQ-047) : la
// pompe refuse de démarrer, ou arrête la perfusion, si la seringue est absente ou mal positionnée
// dans le berceau, si le piston n'est pas capturé par le pousseur, ou si le diamètre mesuré ne
// correspond pas au modèle choisi. Conception détaillée : docs/design/syringe-detection.md.
//
// L'unité ne lit aucun capteur : elle reçoit les lectures du berceau, de la capture du piston et du
// diamètre. Arithmétique entière ; ni allocation dynamique ni exception. Une alarme et un défaut
// sont verrouillés : un nouveau moniteur est construit pour une nouvelle perfusion.

export namespace clepsydre::control {

// Modèle de seringue choisi dans la liste des seringues vérifiées (SYS-REQ-047), et réglage de la
// confirmation. Diamètre et tolérance sont établis sur banc pour chaque modèle (#73).
struct SyringeSettings {
    std::uint32_t diameter = 0;  // diamètre extérieur attendu du corps, en micromètres
    std::uint32_t tolerance = 0; // écart admis, en micromètres, de part et d'autre
    // Durée pendant laquelle une cause, quelle qu'elle soit, doit persister avant l'alarme : filtre
    // une lecture isolée d'un capteur mécanique. Le délai de l'état sûr (SYS-REQ-002) est de 1 s.
    std::chrono::milliseconds confirmation{};
};

inline constexpr std::uint32_t minSyringeDiameter = 1'000;   // 1 mm
inline constexpr std::uint32_t maxSyringeDiameter = 100'000; // 100 mm
inline constexpr std::uint32_t minSyringeTolerance = 1;      // 1 µm
inline constexpr std::uint32_t maxSyringeTolerance = 5'000;  // 5 mm
inline constexpr std::chrono::milliseconds maxSyringeConfirmation{500};

// Plages admises : diamètre de 1 à 100 mm, tolérance d'au moins 1 µm, d'au plus 5 mm et de moins
// que le diamètre, confirmation de 0 à 500 ms.
[[nodiscard]] bool validSyringeSettings(const SyringeSettings& settings) noexcept;

// Ce que lisent les capteurs de la seringue.
struct SyringeReadings {
    bool seated = false;                   // corps tenu dans le berceau
    bool captured = false;                 // piston capturé par le pousseur
    std::optional<std::uint32_t> diameter; // diamètre extérieur mesuré, en micromètres ; absent
                                           // sans seringue
};

// Cause d'un refus de démarrer ou d'une alarme. Elles sont reconnues dans l'ordre de leurs valeurs,
// sauf InvalidSettings, qui prime sur toute lecture. Les valeurs sont stables : elles seront
// journalisées.
enum class SyringeCause : std::uint8_t {
    Absent = 1,             // aucun diamètre mesuré : pas de seringue dans le berceau
    Misplaced = 2,          // seringue présente mais corps non tenu par le berceau
    PlungerNotCaptured = 3, // piston non capturé par le pousseur
    ModelMismatch = 4,      // diamètre mesuré différent du modèle choisi
    InvalidSettings = 5,    // réglages du modèle hors des plages admises : aucune seringue n'est
                            // conforme
};

// Cause qui interdit la perfusion, ou rien si la seringue est en place, capturée et conforme au
// modèle. Avant de démarrer, c'est le contrôle de SYS-REQ-006 et de SYS-REQ-047. Des réglages hors
// des plages admises interdisent toute perfusion (InvalidSettings), avant toute lecture.
[[nodiscard]] std::optional<SyringeCause> classify(const SyringeReadings& readings,
                                                   const SyringeSettings& settings) noexcept;

// Cause d'un défaut. Les valeurs sont stables : elles seront journalisées.
enum class SyringeFault : std::uint8_t {
    InvalidParameters = 1, // réglages hors des plages admises
    InvalidStep = 2,       // intervalle négatif ou supérieur à maxStep
    SensorUnavailable = 3, // berceau ou capture du piston sans lecture
};

// Verdict d'une période. Une alarme ou un défaut reste signalé jusqu'à la fin du moniteur.
struct SyringeVerdict {
    std::optional<SyringeCause> alarm; // l'appelant arrête la perfusion et applique DangerDetected
    std::optional<SyringeFault> fault; // défaut verrouillé : même conduite, alarme technique
};

class SyringeMonitor {
public:
    // Intervalle maximal entre deux appels à update(), celui de l'entraînement.
    static constexpr std::chrono::milliseconds maxStep{100};

    explicit SyringeMonitor(const SyringeSettings& settings) noexcept;

    // À appeler à chaque période, avec l'intervalle écoulé depuis l'appel précédent et les lectures
    // du berceau, de la capture du piston et du diamètre. Le berceau et la capture sont absents si
    // leur capteur ne rend rien, ce qui est un défaut tant qu'une seringue est présente ; un
    // diamètre absent signale l'absence de seringue, et le silence des deux autres capteurs ne
    // compte alors pas.
    [[nodiscard]] SyringeVerdict update(std::chrono::milliseconds elapsed,
                                        std::optional<bool> seated, std::optional<bool> captured,
                                        std::optional<std::uint32_t> diameter) noexcept;

    [[nodiscard]] std::optional<SyringeCause> alarm() const noexcept { return alarm_; }

    [[nodiscard]] std::optional<SyringeFault> fault() const noexcept { return fault_; }

private:
    [[nodiscard]] SyringeVerdict verdict() const noexcept {
        return {.alarm = alarm_, .fault = fault_};
    }

    SyringeVerdict fail(SyringeFault fault) noexcept;

    SyringeSettings settings_;
    std::optional<SyringeCause> alarm_;
    std::optional<SyringeFault> fault_;
    std::optional<std::chrono::milliseconds>
        since_; // durée écoulée depuis le premier relevé fautif
};

} // namespace clepsydre::control
