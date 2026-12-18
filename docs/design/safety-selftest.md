# Tests de coupure et d'alarme autonome au démarrage

Module `clepsydre.safety.selftest` (`src/safety/`), issue #29, ADR 0003 (« Alarme de repli », « Test »), SW-REQ-010, SYS-REQ-017, SYS-REQ-020.

## Rôle

À chaque démarrage, avant toute perfusion, le canal de sécurité vérifie les deux chaînes dont dépend l'état sûr, **par leur effet mesuré** et non par leur commande : une sortie écrite ne prouve pas que le matériel a réagi. `StartupTest` est une machine à phases, sans matériel : elle rend ce qu'il faut écrire sur les sorties (`TestDrive`) et reçoit ce qui est mesuré (`TestReadings`), à chaque période (10 ms nominales, `maxStep` = 100 ms).

| Phase | Commande | Effet attendu | Délai | Échec |
|---|---|---|---|---|
| `CutoffEnable` | créneau de validation émis, signal de vie émis, circuit désarmé | niveau de validation du pilote **haut** | 200 ms | `ValidationNotRaised` (1) |
| `CutoffRelease` | créneau arrêté | niveau de validation **bas** | 200 ms | `ValidationNotReleased` (2) : la coupure ne coupe pas |
| `AlarmArm` | circuit armé, signal de vie arrêté | courant dans l'avertisseur | 1 s | `AlarmSilent` (3) |
| `AlarmRelease` | circuit désarmé, signal de vie rétabli | plus de courant | 500 ms | `AlarmNotReleased` (4) |

Pendant les deux phases de coupure, un courant dans l'avertisseur est un échec immédiat (`SpuriousAlarm`, 5) : le circuit d'alarme ne doit pas sonner sans avoir été armé. Symétriquement, pendant les deux phases d'alarme, un niveau de validation haut est un échec immédiat (`SpuriousValidation`, 7) : le moteur n'y est jamais validé. Un intervalle négatif ou supérieur à `maxStep` est aussi un échec (`InvalidStep`, 6).

## Conduite

- Un effet vaut s'il est observé sur **deux relevés consécutifs** : un relevé isolé, parasite ou périmé, ne fait pas passer à la phase suivante. Le délai est une **borne dure** qui se compte depuis le début de la phase, jusqu'au second relevé : un effet confirmé après lui est un échec, même s'il est bien là ; un effet confirmé exactement à la limite est admis. Un délai peut donc être dépassé d'au plus un intervalle avant d'être constaté.
- Un échec, ou la réussite, est **verrouillé** : `Failed` met la pompe hors service (aucune perfusion), `Passed` n'est plus remis en cause. Les sorties sont alors au repos : moteur non validé, circuit désarmé, signal de vie émis.
- Le délai de l'alarme couvre la temporisation matérielle du signal de vie, à fixer avec l'électronique (#60) ; le test sonne l'avertisseur, ce qui est voulu : il prouve que l'alarme de repli peut retentir (RISK-014).

## Essais

`tests/safety_selftest_test.cpp` : séquence des phases et des commandes ; matériel simulé sain, instantané, lent de 190 ms, qui réussit ; un matériel simulé en défaut pour chaque cause d'échec ; chaque délai à sa limite (admis) et dépassé d'une milliseconde (échec) ; intervalles ; états terminaux verrouillés.

## Reste à faire pour #29

Lecture matérielle des touches, messages de la liaison (`Programming`, `Echo`, `ModeChangeRequest`, `SupervisionState`, `Test`), exécutable hôte contre le simulateur (#21).
