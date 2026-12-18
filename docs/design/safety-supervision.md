# Supervision du volume et de la vitesse par le canal de sécurité

Module `clepsydre.safety.supervision` (`src/safety/`), issue #29, ADR 0003, exigence SYS-REQ-001, mesure de maîtrise CTRL-001.

## Rôle

Le processeur de sécurité mesure le volume délivré **indépendamment de la commande** : un capteur de position du piston, lu par lui seul, donne la course, et la section de la seringue identifiée donne le volume. Il le compare à ce que la programmation figée prévoit, et il surveille la vitesse du piston sur une fenêtre courte, pour détecter un emballement avant que l'écart cumulé n'atteigne le seuil.

Le module ne dépend d'aucun module de la commande : une erreur de la commande ne doit pas se retrouver dans le canal qui la supervise.

## Entrées

| Entrée | Origine |
|---|---|
| `Geometry` (volume par millimètre de course, résolution du capteur) | seringue identifiée, caractéristique du capteur |
| `ModeRates` (débits de perfusion, maintien, bolus, purge, volume du bolus) | programmation figée et confirmée |
| `Mode` actif | changements de mode admis par le canal de sécurité (ADR 0003) |
| Position du piston, en micromètres | capteur propre au canal de sécurité |

Les plages admises (`validSupervision`) tiennent tous les calculs dans 64 bits : section de 1 µL/mm à 10 mL/mm, résolution de 1 à 100 µm, débits jusqu'à 1 L/h, bolus jusqu'à 1 L, position à ±10⁹ µm. Des paramètres refusés donnent le défaut `InvalidParameters` dès la construction.

## Volume attendu

À chaque appel, `update()` ajoute au volume attendu `débit du mode × intervalle / 3 600` (microlitres par heure × millisecondes → nanolitres). Le reste de la division est reporté : la perfusion à 0,1 mL/h en pas de 10 ms ne dérive pas.

## Alarmes

Les trois sont verrouillées, et l'appelant coupe le moteur et passe en état sûr.

| Alarme | Valeur | Condition |
|---|---|---|
| `VolumeDeviation` | 1 | écart absolu entre volume mesuré et attendu supérieur à `max(10 % du volume attendu, 0,5 mL)` plus deux pas du capteur de position (SYS-REQ-001) : un pas peut dépasser le plancher, avec une section de 10 mL/mm et une résolution de 100 µm ; un piston qui recule donne un volume mesuré négatif, donc un écart |
| `SpeedExceeded` | 2 | course du piston, dans un sens ou dans l'autre, sur la fenêtre de 2 s supérieure à la borne du mode, avec 10 % de marge et deux pas du capteur |
| `BolusOverrun` | 3 | volume du bolus en cours supérieur au volume confirmé plus 10 % et deux pas du capteur ; le mouvement de la première période du bolus en fait partie |

La **borne de vitesse** est le plus haut des débits des modes actifs pendant la fenêtre : un changement de mode (bolus puis retour à la perfusion) ne doit pas faire de fausse alarme. Sans mode actif elle est nulle, au bruit du capteur près : un piston qui avance sans raison est détecté.

La fenêtre est un anneau de 21 échantillons pris toutes les 100 ms ; elle n'est évaluée que pleine : un emballement n'est donc détecté qu'**environ 2,1 s après son début** (21 échantillons à 100 ms), ce qui n'est pas une borne dure. Le délai de détection d'un emballement à 200 mL/h est de 2,1 s ; l'écart de volume le détecterait plus tard, ce qui est le rôle de la fenêtre.

## Défauts

Verrouillés, sans effacer l'alarme déjà levée : `InvalidParameters` (1), `InvalidStep` (2, intervalle négatif ou supérieur à `maxStep` = 100 ms, comme pour les autres unités), `PositionUnavailable` (3, capteur muet : la surveillance serait aveugle), `PositionOutOfRange` (4, position hors de ±10⁹ µm : capteur ou liaison corrompus). L'appelant les traite comme une alarme : moteur coupé, état sûr.

## Essais

`tests/safety_supervision_test.cpp` : plages des paramètres, volume attendu exact (1 h, 0,1 mL/h en pas de 10 ms, maintien, purge), écart par excès, par défaut (piston immobile) et par aspiration, 5 % de trop sans alarme, emballement, mouvement sans mode, bolus nominal et dépassé, deux bolus, changement de mode, défauts verrouillés et bornes de position.

## Reste à faire pour #29

Programmation figée et changements de mode, lecture directe des touches, validation dynamique du pilote, signal de vie, armement du circuit d'alarme autonome, tests au démarrage, exécutable hôte contre le simulateur (#21).
