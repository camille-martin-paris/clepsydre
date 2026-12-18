// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

export module clepsydre.control.air;

// Détection d'air dans la ligne (#28, CTRL-006, SYS-REQ-007, RISK-004) : une bulle unitaire d'au
// moins 50 µL, ou un volume d'air cumulé d'au moins 1 mL sur 15 min, vus par le détecteur placé
// sur le prolongateur en aval de la seringue. Les seuils ne se règlent qu'à la baisse.
// Conception détaillée : docs/design/air-detection.md.
//
// Le détecteur dit seulement si de l'air se trouve devant lui. Le volume d'air est le volume que le
// pousseur chasse pendant que le détecteur voit de l'air : le moniteur reçoit donc, à chaque
// période, le volume cumulé chassé par le pousseur, déduit des pas demandés. Arithmétique entière ;
// ni allocation dynamique ni exception. Une alarme et un défaut sont verrouillés : un nouveau
// moniteur est construit pour une nouvelle perfusion.

export namespace clepsydre::control {

// Seuils de détection, en nanolitres. SYS-REQ-007 fixe les valeurs maximales ; la configuration
// ne peut que les abaisser.
struct AirSettings {
    std::uint32_t bubble = 0;     // volume d'air d'une bulle unitaire qui déclenche l'alarme
    std::uint32_t cumulative = 0; // volume d'air cumulé sur la fenêtre qui déclenche l'alarme
};

inline constexpr std::uint32_t maxBubbleThreshold = 50'000;        // 50 µL
inline constexpr std::uint32_t maxCumulativeThreshold = 1'000'000; // 1 mL
inline constexpr std::uint32_t minBubbleThreshold = 1'000;         // 1 µL

// Seuils par défaut : les valeurs de SYS-REQ-007.
inline constexpr AirSettings defaultAirSettings{.bubble = maxBubbleThreshold,
                                                .cumulative = maxCumulativeThreshold};

// Plages admises : bulle entre 1 µL et 50 µL, cumul entre la bulle et 1 mL.
[[nodiscard]] bool validAirSettings(const AirSettings& settings) noexcept;

// Condition qui a déclenché l'alarme. Les valeurs sont stables : elles seront journalisées.
enum class AirAlarm : std::uint8_t {
    Bubble = 1,     // bulle unitaire au seuil ou au-delà
    Cumulative = 2, // volume d'air cumulé au seuil ou au-delà sur la fenêtre
};

// Cause d'un défaut. Les valeurs sont stables : elles seront journalisées.
enum class AirFault : std::uint8_t {
    InvalidParameters = 1,   // seuils hors des plages admises
    InvalidStep = 2,         // intervalle négatif ou supérieur à maxStep
    DetectorUnavailable = 3, // aucune lecture du détecteur : de l'air passerait inaperçu
    VolumeRegressed = 4,     // volume chassé qui décroît
};

// Verdict d'une période. Une alarme ou un défaut reste signalé jusqu'à la fin du moniteur.
struct AirVerdict {
    std::optional<AirAlarm> alarm; // l'appelant arrête la perfusion et applique DangerDetected
    std::optional<AirFault> fault; // défaut verrouillé : même conduite, alarme technique
};

class AirMonitor {
public:
    // Intervalle maximal entre deux appels à update(), celui de l'entraînement.
    static constexpr std::chrono::milliseconds maxStep{100};

    // La fenêtre de SYS-REQ-007 est de 15 min. Elle est découpée en tranches d'une minute ; la
    // tranche en cours est comptée en plus de 15 tranches pleines, de sorte que la fenêtre couvre
    // toujours au moins 15 min (et moins de 16) : l'oubli ne peut qu'être tardif d'une tranche,
    // jamais anticipé.
    static constexpr std::chrono::seconds slice{60};
    static constexpr std::size_t sliceCount = 16;

    // Volume de liquide, sans air, que le pousseur doit chasser pour que deux lectures d'air soient
    // deux bulles : une lecture parasite du détecteur (reflet, mousse) ne coupe pas une bulle. Le
    // liquide chassé dans l'intervalle est compté comme de l'air si la bulle reprend : une lecture
    // qui retombe à faux ne peut que rapprocher l'alarme.
    static constexpr std::uint64_t bubbleGap = 5'000; // 5 µL, en nanolitres

    // delivered : volume cumulé chassé par le pousseur, en nanolitres, à la construction.
    AirMonitor(const AirSettings& settings, std::uint64_t delivered) noexcept;

    // À appeler à chaque période, avec l'intervalle écoulé depuis l'appel précédent, le volume
    // cumulé chassé par le pousseur et la lecture du détecteur (absente si le détecteur ne rend
    // rien).
    [[nodiscard]] AirVerdict update(std::chrono::milliseconds elapsed, std::uint64_t delivered,
                                    std::optional<bool> detected) noexcept;

    [[nodiscard]] std::optional<AirAlarm> alarm() const noexcept { return alarm_; }

    [[nodiscard]] std::optional<AirFault> fault() const noexcept { return fault_; }

    // Volume d'air de la bulle en cours, en nanolitres : le volume chassé pendant que le détecteur
    // voit de l'air, y compris la période de la fin de bulle (front arrière) et les interruptions
    // de moins de bubbleGap.
    [[nodiscard]] std::uint64_t bubbleVolume() const noexcept { return bubble_; }

    // Volume d'air cumulé sur la fenêtre, en nanolitres.
    [[nodiscard]] std::uint64_t cumulatedVolume() const noexcept;

private:
    [[nodiscard]] AirVerdict verdict() const noexcept { return {.alarm = alarm_, .fault = fault_}; }

    AirVerdict fail(AirFault fault) noexcept;
    [[nodiscard]] std::uint64_t& currentSlice() noexcept;
    void addAir(std::uint64_t volume) noexcept;

    AirSettings settings_;
    std::optional<AirAlarm> alarm_;
    std::optional<AirFault> fault_;
    std::array<std::uint64_t, sliceCount> slices_{};
    std::size_t current_ = 0;
    std::chrono::milliseconds sliceTime_{};
    std::uint64_t bubble_ = 0;
    std::uint64_t gap_ = 0; // volume chassé sans air depuis la dernière lecture d'air
    bool wasAir_ = false;   // la lecture précédente voyait de l'air
    bool inBubble_ = false; // une bulle est en cours, même si elle n'a encore rien chassé
    std::uint64_t delivered_ = 0;
};

} // namespace clepsydre::control
