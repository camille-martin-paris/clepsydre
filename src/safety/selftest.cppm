// SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
// SPDX-License-Identifier: EUPL-1.2

module;

#include <chrono>
#include <cstdint>
#include <optional>

export module clepsydre.safety.selftest;

// Tests de coupure et d'alarme autonome au démarrage (#29, ADR 0003, section « Alarme de repli »,
// SW-REQ-010, SYS-REQ-017, SYS-REQ-020). Conception détaillée : docs/design/safety-selftest.md.
//
// À chaque démarrage, avant toute perfusion, le canal de sécurité vérifie les deux chaînes dont
// dépend l'état sûr, par leur effet mesuré et non par leur commande :
//   1. la coupure : le créneau de validation fait monter le niveau de validation du pilote, son
//      arrêt le fait retomber ;
//   2. l'alarme autonome : le circuit armé, sans signal de vie, fait passer un courant dans
//      l'avertisseur ; désarmé, il n'en passe plus.
// Un échec, y compris un délai dépassé, met la pompe hors service : l'état est verrouillé. Ce
// module ne dépend ni du matériel ni de la commande ; il rend ce qu'il faut écrire sur les sorties
// et reçoit ce qui est mesuré.

export namespace clepsydre::safety {

enum class TestPhase : std::uint8_t {
    CutoffEnable = 1,  // créneau de validation émis : le niveau doit monter
    CutoffRelease = 2, // créneau arrêté : le niveau doit retomber
    AlarmArm = 3,      // circuit armé, signal de vie arrêté : l'avertisseur doit être traversé
    AlarmRelease = 4,  // circuit désarmé, signal de vie rétabli : le courant doit cesser
    Passed = 5,        // tests réussis
    Failed = 6,        // un test a échoué : pompe hors service
};

// Cause d'échec. Les valeurs sont stables : elles seront journalisées.
enum class TestFailure : std::uint8_t {
    ValidationNotRaised = 1,   // le niveau de validation ne monte pas
    ValidationNotReleased = 2, // le niveau de validation ne retombe pas : la coupure ne coupe pas
    AlarmSilent = 3,           // circuit armé sans signal de vie : aucun courant dans l'avertisseur
    AlarmNotReleased = 4,      // circuit désarmé : le courant persiste
    SpuriousAlarm = 5,         // courant dans l'avertisseur pendant le test de la coupure
    InvalidStep = 6,           // intervalle négatif ou supérieur à maxStep
    SpuriousValidation = 7,    // niveau de validation du pilote pendant le test de l'alarme
};

// Ce que le test commande sur les sorties.
struct TestDrive {
    bool validation = false; // émettre le créneau de validation du pilote
    bool alive = true;       // émettre le signal de vie du circuit d'alarme autonome
    bool armed = false;      // armer le circuit d'alarme autonome
};

// Ce que le test mesure.
struct TestReadings {
    bool validation = false;   // niveau de validation du pilote, relu
    bool alarmCurrent = false; // courant dans l'avertisseur du circuit d'alarme autonome
};

struct TestVerdict {
    TestPhase phase = TestPhase::CutoffEnable;
    TestDrive drive;
    std::optional<TestFailure> failure;
};

class StartupTest {
public:
    // Intervalle maximal entre deux appels à update().
    static constexpr std::chrono::milliseconds maxStep{100};

    // Délais d'obtention de l'effet attendu de chaque phase. Celui de l'alarme couvre la
    // temporisation matérielle du signal de vie, à fixer avec l'électronique (#60).
    static constexpr std::chrono::milliseconds validationDelay{200};
    static constexpr std::chrono::milliseconds alarmDelay{1'000};
    static constexpr std::chrono::milliseconds releaseDelay{500};

    // Relevés consécutifs conformes pour valoir l'effet ; ils comptent dans le délai.
    static constexpr int confirmSamples = 2;

    // À appeler à chaque période, avec l'intervalle écoulé et les mesures.
    [[nodiscard]] TestVerdict update(std::chrono::milliseconds elapsed,
                                     const TestReadings& readings) noexcept;

    [[nodiscard]] TestPhase phase() const noexcept { return phase_; }

    [[nodiscard]] bool passed() const noexcept { return phase_ == TestPhase::Passed; }

    [[nodiscard]] std::optional<TestFailure> failure() const noexcept { return failure_; }

    // Ce qu'il faut écrire sur les sorties dans la phase courante.
    [[nodiscard]] TestVerdict verdict() const noexcept;

private:
    TestPhase phase_ = TestPhase::CutoffEnable;
    std::optional<TestFailure> failure_;
    std::chrono::milliseconds timer_{};
    int agreeing_ = 0;
};

} // namespace clepsydre::safety
