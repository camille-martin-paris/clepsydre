// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

export module clepsydre.safety.supervision;

// Supervision du volume et de la vitesse par le canal de sécurité (#29, ADR 0003, CTRL-001,
// SYS-REQ-001) : le processeur de sécurité lit un capteur de position du piston qui lui est
// propre, en déduit le volume délivré avec la section de la seringue identifiée, le compare au
// volume attendu de la programmation figée, et compare la vitesse du piston à la borne du mode
// actif sur une fenêtre courte, pour détecter un emballement avant que l'écart cumulé n'atteigne le
// seuil. Conception détaillée : docs/design/safety-supervision.md.
//
// Ce module est celui du processeur de sécurité : il ne dépend d'aucun module du logiciel de
// commande. Arithmétique entière ; ni allocation dynamique ni exception. Une alarme et un défaut
// sont verrouillés : un nouveau superviseur est construit pour une nouvelle perfusion.

export namespace clepsydre::safety {

// Mode actif de la programmation figée. Il vient des changements de mode que le canal de sécurité
// admet : il n'est pas lu dans la commande sans contrôle (ADR 0003, tableau des changements).
enum class Mode : std::uint8_t {
    None = 0,     // aucun mouvement attendu
    Infusion = 1, // débit programmé
    Bolus = 2,
    Kvo = 3, // maintien de veine ouverte
    Purge = 4,
};

// Débits attendus de chaque mode, en microlitres par heure, et volume d'un bolus : ceux de la
// programmation figée et des limites de la bibliothèque.
struct ModeRates {
    std::uint32_t infusion = 0;
    std::uint32_t kvo = 0;
    std::uint32_t bolus = 0;
    std::uint32_t purge = 0;
    std::uint32_t bolusVolume = 0; // microlitres : volume du bolus confirmé
};

// Capteur de position du piston et seringue identifiée.
struct Geometry {
    std::uint32_t strokeVolume = 0; // volume chassé par millimètre de course, en nanolitres
    std::uint32_t resolution = 0;   // résolution du capteur de position, en micromètres
};

inline constexpr std::uint32_t maxSupervisedRate = 1'000'000;        // 1 L/h
inline constexpr std::uint32_t maxSupervisedBolusVolume = 1'000'000; // 1 L
inline constexpr std::uint32_t minStrokeVolume = 1'000;              // 1 µL/mm
inline constexpr std::uint32_t maxStrokeVolume = 10'000'000;         // 10 mL/mm
inline constexpr std::uint32_t maxPositionResolution = 100;          // 100 µm
inline constexpr std::int64_t maxPosition = 1'000'000'000; // 1 km : bien au-delà de la course

// Plages admises : elles garantissent les calculs en entiers de 64 bits sans débordement.
[[nodiscard]] bool validSupervision(const Geometry& geometry, const ModeRates& rates) noexcept;

// Seuils de SYS-REQ-001.
inline constexpr std::uint32_t volumePercent = 10;             // part du volume attendu
inline constexpr std::uint64_t volumeFloor = 500'000;          // 0,5 mL, en nanolitres
inline constexpr std::chrono::milliseconds speedWindow{2'000}; // fenêtre de vitesse
inline constexpr std::uint32_t speedMarginPercent = 10;        // marge sur la borne de débit

// Condition dangereuse détectée. Les valeurs sont stables : elles seront journalisées.
enum class SupervisionAlarm : std::uint8_t {
    VolumeDeviation = 1, // écart entre volume mesuré et volume attendu
    SpeedExceeded = 2,   // vitesse du piston au-delà de la borne du mode actif, sur 2 s
    BolusOverrun = 3,    // volume du bolus dépassé
};

// Cause d'un défaut. Les valeurs sont stables : elles seront journalisées.
enum class SupervisionFault : std::uint8_t {
    InvalidParameters = 1,   // géométrie ou débits hors des plages admises
    InvalidStep = 2,         // intervalle négatif ou supérieur à maxStep
    PositionUnavailable = 3, // capteur de position sans lecture : la surveillance serait aveugle
    PositionOutOfRange = 4,  // position hors de la course possible : capteur ou liaison corrompu
};

struct SupervisionVerdict {
    std::optional<SupervisionAlarm> alarm; // l'appelant coupe le moteur : état sûr, alarme haute
    std::optional<SupervisionFault> fault; // défaut verrouillé : même conduite
};

class Supervisor {
public:
    // Intervalle maximal entre deux appels à update().
    static constexpr std::chrono::milliseconds maxStep{100};

    // Intervalle des échantillons de position pour la vitesse, et leur nombre : la fenêtre en
    // compte un de plus que d'intervalles.
    static constexpr std::chrono::milliseconds sampleInterval{100};
    static constexpr std::size_t sampleCount = 21;

    // position : lecture du capteur de position, en micromètres, au démarrage de la supervision ;
    // elle est l'origine des volumes mesurés.
    Supervisor(const Geometry& geometry, const ModeRates& rates, std::int64_t position) noexcept;

    // À appeler à chaque période, avec l'intervalle écoulé depuis l'appel précédent, le mode actif
    // de la programmation figée et la lecture du capteur de position, en micromètres (absente si le
    // capteur ne rend rien).
    [[nodiscard]] SupervisionVerdict update(std::chrono::milliseconds elapsed, Mode mode,
                                            std::optional<std::int64_t> position) noexcept;

    [[nodiscard]] std::optional<SupervisionAlarm> alarm() const noexcept { return alarm_; }

    [[nodiscard]] std::optional<SupervisionFault> fault() const noexcept { return fault_; }

    // Volume attendu depuis le démarrage, en nanolitres.
    [[nodiscard]] std::uint64_t expectedVolume() const noexcept { return expected_; }

    // Volume mesuré depuis le démarrage, en nanolitres ; négatif si le piston recule.
    [[nodiscard]] std::int64_t measuredVolume() const noexcept { return measured_; }

private:
    struct Sample {
        std::int64_t position = 0;
        std::uint64_t rate = 0; // débit borne du mode actif, en microlitres par heure
    };

    [[nodiscard]] SupervisionVerdict verdict() const noexcept {
        return {.alarm = alarm_, .fault = fault_};
    }

    [[nodiscard]] std::uint64_t rateOf(Mode mode) const noexcept;
    [[nodiscard]] std::int64_t volumeOf(std::int64_t micrometres) const noexcept;
    [[nodiscard]] Sample& sample(std::size_t index) noexcept;
    SupervisionVerdict fail(SupervisionFault fault) noexcept;
    [[nodiscard]] std::optional<SupervisionAlarm> speed(std::int64_t position, Mode mode) noexcept;
    [[nodiscard]] std::optional<SupervisionAlarm> bolus(Mode mode, std::int64_t before) noexcept;
    [[nodiscard]] std::optional<SupervisionAlarm> deviation() const noexcept;

    Geometry geometry_;
    ModeRates rates_;
    std::optional<SupervisionAlarm> alarm_;
    std::optional<SupervisionFault> fault_;
    std::int64_t origin_ = 0;
    std::int64_t measured_ = 0;
    std::uint64_t expected_ = 0;
    std::uint64_t remainder_ = 0;
    std::optional<std::int64_t> bolusOrigin_; // volume mesuré au début du bolus en cours
    std::chrono::milliseconds sinceSample_{};
    std::array<Sample, sampleCount> samples_{};
    std::size_t sampled_ = 0; // échantillons enregistrés, au plus sampleCount
    std::size_t head_ = 0;    // rang du prochain échantillon dans l'anneau
};

} // namespace clepsydre::safety
