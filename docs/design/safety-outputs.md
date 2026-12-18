# Sorties du canal de sécurité : validation du pilote, signal de vie, armement

Module `clepsydre.safety.outputs` (`src/safety/`), issue #29, ADR 0003 (« Coupure », « Alarme de repli »), CTRL-001, CTRL-016, SYS-REQ-002, SYS-REQ-020.

## Principe

Le canal de sécurité ne commande pas le matériel par un niveau qu'un processeur bloqué laisserait en place : il produit deux **créneaux**. Un niveau change à chaque période où ce logiciel s'exécute (`OutputController::update`). Un processeur bloqué, réinitialisé ou hors tension cesse de les produire, et le matériel retombe dans le sens sûr :

| Sortie | Rôle | Si le créneau cesse |
|---|---|---|
| `validation` | validation du pilote moteur, en ET avec le signal du processeur de commande | moteur non validé |
| `alive` | signal de vie du circuit d'alarme autonome | circuit armé : alarme sur réserve |
| `armed` | armement du circuit d'alarme autonome | (niveau mémorisé par le circuit) |
| `alarm` | déclenchement direct de l'alarme | — |

Le module ne dépend ni du matériel ni de la commande : les niveaux sont rendus à l'appelant, le pilote de la cible les écrit.

## Règles

- **Validation** : un créneau seulement si la porte de programmation valide le moteur ([programmation figée](safety-programming.md)) et qu'aucun état sûr n'est verrouillé. Dans les deux cas contraires, le niveau est bas.
- **Armement** : le circuit est armé dès que le moteur est validé, avant le premier créneau de validation observable, et le reste, **pause comprise**, jusqu'à un arrêt normal ou une fin de perfusion (`stopped`). Un arrêt avant toute perfusion n'a rien à désarmer. Un état sûr verrouillé empêche le désarmement.
- **Signal de vie** : il bat à chaque période, état sûr compris : le circuit ne doit pas retentir deux fois, par le signal et par le déclenchement direct.
- **État sûr verrouillé**, première cause gardée (`SafeCause`) : alarme du superviseur (1), défaut du superviseur (2), perte du processeur de commande (3), intervalle invalide (4). L'alarme prime sur le défaut. Le moteur n'est plus validé, et l'alarme directe retentit **si le circuit est armé** : hors perfusion, un état sûr ne sonne pas.
- **Perte du processeur de commande** : plus de signe de vie depuis plus de 300 ms (`linkTimeout`). Avec une période de 10 ms, l'état sûr est atteint 310 ms au plus après le dernier signe ; la seconde de SYS-REQ-002 doit encore couvrir la validation matérielle.
- **Intervalle** hors de 0 à 100 ms : état sûr, comme pour les autres unités.

## Essais

`tests/safety_outputs_test.cpp` : créneaux de validation et de vie ; armement, pause, arrêt normal ; état sûr sur alarme et sur défaut, priorité, verrouillage ; état sûr avant la perfusion, sans alarme ; perte du processeur de commande à 300 et 301 ms, remise à zéro par un signe de vie ; bornes de l'intervalle.

## Reste à faire pour #29

Tests de coupure et d'alarme au démarrage, lecture matérielle des touches, exécutable hôte contre le simulateur (#21), messages de la liaison.
