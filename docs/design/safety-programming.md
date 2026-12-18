# Programmation figée et changements de mode du canal de sécurité

Module `clepsydre.safety.programming` (`src/safety/`), issue #29, ADR 0003 (« Verrouillage de la programmation confirmée »), SW-REQ-013.

## Rôle

Le code de détection d'erreur de la liaison protège la transmission, pas contre un processeur de commande défaillant qui enverrait, après la confirmation, une programmation erronée mais bien formée. `ProgrammingGate` applique donc les quatre règles de l'ADR, avec pour seules entrées ce que le canal de sécurité **lit lui-même** : ses touches, son horloge, le volume que son superviseur mesure ([supervision](safety-supervision.md)).

## Programmation figée

1. `propose()` reçoit la programmation de la commande, la valide (`validProgramming` : débit non nul, plages de la supervision, diamètre non nul, un bolus permis a un débit) et en garde la copie : `echo()` est la copie à renvoyer, celle que l'écran de récapitulatif affiche. Elle **efface** la programmation figée : il faudra la confirmer de nouveau.
2. `observe(Key::Confirm)` fige la copie si l'appui suit le renvoi d'au plus 30 s (`confirmWindow`). Plus tard, la copie est abandonnée : le soignant n'a plus sous les yeux ce que le canal de sécurité surveillerait. Un appui hors attente est ignoré.
3. Tant que le moteur est validé (`Running` ou `Purging`), `propose()` répond `Locked` et ne change rien. La modification passe par une pause ou un arrêt, puis le même chemin : renvoi, nouvelle confirmation.

## Changements de mode

| Demande | Condition | Effet |
|---|---|---|
| `Pause` | en perfusion (ou en purge) | validation retirée, sans appui : sens sûr |
| `Stop` | en perfusion, en pause, en purge ou avant le démarrage | validation retirée, sans appui |
| `Start` | programmation figée, appui sur Démarrer lu depuis au plus 5 s | perfusion, volume mesuré remis à zéro |
| `Resume` | en pause, appui sur Démarrer lu | retour au mode d'avant la pause (perfusion ou maintien) |
| `Bolus` | en perfusion continue, volume et débit non nuls et dans les limites confirmées, appui sur Bolus lu | mode bolus, jusqu'au volume demandé |
| `Purge` | programmation figée, **avant** le démarrage (SYS-REQ-014), volume dans les limites de la pompe, appui sur Purge lu | purge, jusqu'au volume demandé |

L'appui sur la touche **Arrêt**, lu directement, retire la validation sans demande de la commande, y compris avant le démarrage. Un appui n'autorise qu'**un** changement : il est consommé, même périmé. Il n'est **retenu que dans un état où il peut servir** (Démarrer : programmation figée ou pause ; Bolus : perfusion ; Purge : programmation figée) et il est **effacé** à chaque nouvelle programmation et à sa confirmation : un appui d'avant ne vaut rien pour la programmation qu'on vient de confirmer.

`update(measured)` reçoit le volume mesuré par le superviseur (nanolitres) et déclenche, sans la commande : la fin du bolus (retour à la consigne continue), la fin de la purge (retour à la programmation figée) et la fin de la perfusion, qui passe au maintien de veine ouverte prévu par la programmation, ou s'arrête s'il n'en prévoit pas. Le volume des bolus n'est pas compté dans le volume à perfuser, y compris la partie délivrée d'un bolus interrompu par une pause. Un volume à perfuser nul n'a pas de fin.

## Ordre des appels

`update()` est appelé à chaque période, donc juste avant toute demande : le volume d'un bolus se compte depuis le dernier volume reçu. Le superviseur est reconstruit après un démarrage ou une purge accepté, **avant** le premier `update()` qui suit : une valeur de l'ancien superviseur serait prise pour du volume de la nouvelle perfusion. La commande ne peut pas inverser cet ordre, qui est celui du logiciel du canal de sécurité lui-même.

## Superviseur

`rates()` donne au superviseur les débits de la programmation figée (perfusion, maintien, borne de bolus et son volume) et de la purge de la pompe, que la commande ne peut pas changer. Le superviseur est reconstruit à chaque démarrage et à chaque purge ; `mode()` lui donne le mode actif. Le bolus est supervisé avec la **borne** de la programmation, jamais avec ce que la commande demande.

## Essais

`tests/safety_programming_test.cpp` : validité de chaque champ ; confirmation dans la fenêtre (borne comprise), trop tardive, hors attente ; verrouillage en perfusion et en purge, déverrouillage après pause et arrêt ; démarrage, pause et reprise avec appui frais, périmé, absent ; arrêt par demande et par touche dans chaque état ; bolus dans chaque limite et chaque état ; fin de bolus, de perfusion avec et sans maintien, volume nul, bolus compté à part ; purge, interrompue, avant le démarrage seulement ; débits du superviseur.

## Reste à faire pour #29

Lecture directe des touches par le matériel, validation dynamique du pilote, signal de vie, armement du circuit d'alarme autonome, tests au démarrage, exécutable hôte contre le simulateur (#21), messages de la liaison (`Programming`, `Echo`, `ModeChangeRequest`, `SupervisionState`).
