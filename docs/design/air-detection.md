# Détection d'air dans la ligne

| Champ | Valeur |
| --- | --- |
| Statut | Conception détaillée, soumise à relecture |
| Issue | [#28](https://github.com/camille-martin-paris/clepsydre/issues/28) |
| Exigence et mesure | SYS-REQ-007 (CTRL-006, RISK-004) de la [spécification](../requirements/requirements-specification.md) |
| Code | [`src/control/`](../../src/control/) : module `clepsydre.control.air` |
| Classe de sécurité | C ([classification](../../software_development_file/safety-classification.md)) |

> [!CAUTION]
> Clepsydre ne doit pas être utilisé sur un être humain ni sur un animal. Les seuils sont ceux de SYS-REQ-007 ; le détecteur n'est pas encore choisi ([#58](https://github.com/camille-martin-paris/clepsydre/issues/58)) et le délai de détection se mesure sur banc ([VER-009](../../software_development_file/registry/verifications.toml)).

## Objet

L'unité décide, à partir de la lecture du détecteur d'air et du volume chassé par le pousseur, si la ligne contient assez d'air pour arrêter la perfusion (SYS-REQ-007) :
- **bulle unitaire** : au moins 50 µL d'air d'un seul tenant ;
- **air cumulé** : au moins 1 mL d'air sur 15 min.

Comme l'[asservissement](drive.md) et la [détection d'occlusion](occlusion.md), elle ne lit aucun capteur et ne pilote aucun matériel elle-même. Elle ne fait ni allocation dynamique ni exception.

## Principe

Le détecteur, placé sur le prolongateur en aval de la seringue, rend un booléen : de l'air se trouve, ou non, devant lui. Il ne mesure pas le volume. Le volume d'air est donc celui que le pousseur chasse pendant que le détecteur voit de l'air : le liquide déplacé par le pousseur fait avancer la bulle d'autant (la ligne est incompressible, hors compliance, que le modèle ne fait pas intervenir).

À chaque période, le moniteur reçoit :
- l'intervalle écoulé, mesuré sur le compteur monotone (SW-REQ-018) ;
- le **volume cumulé chassé par le pousseur**, en nanolitres, que l'appelant déduit des pas demandés et de la section de la seringue ;
- la lecture du détecteur, absente si le détecteur ne rend rien.

Il rend un verdict (`AirVerdict`) : l'alarme déclenchée, et le défaut éventuel. L'alarme garde la **première** cause confirmée, bulle unitaire ou cumul : l'appelant journalise toujours les deux volumes (`bubbleVolume()`, `cumulatedVolume()`), de sorte que les deux conditions sont lisibles dans l'événement même si la seconde est atteinte après la première.

## Seuils

| Seuil | Valeur par défaut | Plage admise | Rôle |
| --- | --- | --- | --- |
| `bubble` | 50 µL | 1 µL à 50 µL | Volume d'air continu qui déclenche l'alarme de bulle |
| `cumulative` | 1 mL | `bubble` à 1 mL | Volume d'air cumulé sur la fenêtre qui déclenche l'alarme de cumul |

SYS-REQ-007 n'admet de configuration qu'**à la baisse** : `validAirSettings()` refuse tout seuil au-delà de ses valeurs par défaut. La borne basse de 1 µL évite un seuil nul, qui déclencherait l'alarme sans air. Le cumul ne peut pas être inférieur à la bulle : une bulle qui atteint son seuil déclenche déjà l'alarme. Des seuils refusés verrouillent le moniteur en défaut dès sa construction.

## Bulle unitaire

Tant que le détecteur voit de l'air, le volume chassé s'ajoute à la bulle en cours. L'alarme se déclenche quand la bulle atteint `bubble` : à 50 µL, pas à 51, dans le cas idéal où les lectures sont fidèles. Deux écarts de la lecture à la réalité sont traités du côté sûr :

- **Front arrière.** Le volume chassé pendant la période où la lecture tombe à faux peut encore être de l'air : la bulle passait devant le détecteur pendant une partie de la période. Il est **compté comme de l'air**, y compris quand les relevés d'air qui précèdent n'ont encore rien chassé (bas débit), ce qui surestime la bulle d'au plus le volume d'une période (0,56 µL pour une période de 10 ms au débit maximal de la pompe, 200 mL/h ; 5,6 µL pour les 100 ms de `maxStep`).
- **Lecture parasite.** Un reflet ou de la mousse peut faire retomber la lecture à faux pendant quelques périodes au milieu d'une bulle. La bulle n'est **remise à zéro que lorsque le pousseur a chassé `bubbleGap` (5 µL) de liquide sans air** depuis la dernière lecture d'air : en dessous, deux lectures d'air sont une seule bulle, et le liquide chassé dans l'intervalle est compté comme de l'air. Au-delà, ce sont deux bulles, comptées chacune. La condition porte sur le **volume**, pas sur le temps, et elle vaut dès la première lecture d'air, même si celle-ci n'a encore rien chassé (bas débit). À très bas débit, 5 µL demandent des heures : deux bulles très éloignées dans le temps se confondent alors en une seule, ce qui est du côté sûr (fausse alarme plutôt qu'alarme manquée).

Le volume de liquide chassé pendant que le détecteur ne voit pas d'air, hors front arrière et interruption d'une bulle, ne compte nulle part.

## Cumul sur 15 min

Le moniteur découpe le temps en **tranches d'une minute** et garde le volume d'air de chacune dans un anneau de 16 tranches : la tranche en cours, et les 15 précédentes. Le cumul est la somme des 16 tranches ; l'alarme se déclenche quand il atteint `cumulative`.

Le choix de 16 tranches et non de 15 est volontaire : avec 15, la fenêtre couvrirait entre 14 et 15 min, et une bulle de 14 min 30 s aurait déjà été oubliée. Avec 16, la fenêtre couvre **au moins 15 min** (entre 15 et 16 min) : l'oubli ne peut qu'être tardif d'une tranche, jamais anticipé. L'erreur est du côté sûr, au prix d'une alarme possible pour 1 mL réparti sur un peu plus de 15 min.

Un changement de tranche remet à zéro la tranche qui s'ouvre, qui contenait l'air d'il y a 16 min.

## Défauts

Tout défaut est **verrouillé** : l'appelant applique `DangerDetected` à la [machine à états](state-machine.md) (SYS-REQ-002) et le moniteur rend à chaque appel la même cause. Une alarme déclenchée avant le défaut reste signalée. Un intervalle hors de `maxStep` est un défaut, comme pour l'[asservissement](drive.md#défauts) et la [détection d'occlusion](occlusion.md#défauts) : une période de la boucle qui manque son échéance est elle-même une défaillance de la commande, et la perfusion s'arrête. Les valeurs sont stables : elles seront journalisées dans le détail d'un événement `fault.air-monitor`, que le [vocabulaire](../event-vocabulary.md) ne contient pas encore : l'action est ajoutée avec l'intégration dans la commande simulée.

| Défaut | Valeur | Cause |
| --- | --- | --- |
| `InvalidParameters` | 1 | Seuils hors des plages admises |
| `InvalidStep` | 2 | Intervalle négatif ou supérieur à `maxStep` (100 ms) |
| `DetectorUnavailable` | 3 | Aucune lecture du détecteur : de l'air passerait inaperçu |
| `VolumeRegressed` | 4 | Le volume cumulé chassé décroît : compteur de pas incohérent |

Un intervalle de `maxStep` au plus franchit au plus une limite de tranche, ce qu'un `static_assert` garantit. Les volumes saturent à 10¹² nL (1 000 L), bien au-delà de tout seuil : aucune somme ne déborde.

## Ce que l'unité ne fait pas

- **Elle n'arrête pas la perfusion** : l'appelant lit le verdict, applique `DangerDetected`, journalise l'alarme `alarm.air` avec `bubble_ul` et `cumulated_ul` ([vocabulaire](../event-vocabulary.md)) et immobilise le moteur. L'intégration dans la commande simulée est faite par une pull request suivante de la pile de [#28](https://github.com/camille-martin-paris/clepsydre/issues/28) ; ce module n'est pas encore appelé.
- **Elle ne détecte pas l'air dans la seringue** : l'air déjà dans le corps de la seringue au démarrage passe devant le détecteur comme n'importe quelle bulle. Il relève de la préparation de la seringue (purge, SYS-REQ-014).
- **Elle ne compense pas la compliance** : le volume chassé par le pousseur est le volume délivré en régime établi. Pendant une occlusion, le pousseur avance sans que rien ne sorte ; le moniteur n'est plus appelé après l'occlusion.

## Ressources

- **Mémoire** : un moniteur occupe environ 200 octets (16 tranches de 8 octets, et une vingtaine de champs) ; aucune allocation dynamique.
- **Exceptions** : toutes les fonctions sont `noexcept`.
- **Temps d'exécution** : borné par la somme de 16 tranches, à chaque période.

## Vérification

[`tests/control_air_test.cpp`](../../tests/control_air_test.cpp) calcule ses attendus à la main : une période de 10 ms qui chasse 1 µL, vue par le détecteur, ajoute 1 µL à la bulle.

| Critère (IEC 62304 §5.5.4) | Couverture par les tests |
| --- | --- |
| Valeurs et limites | Chaque borne de chaque seuil, admise puis refusée d'un cran ; cumul égal à la bulle ; seuils par défaut |
| Bulle unitaire | 49 µL sans alarme, 50 µL alarme au seuil exact ; seuil abaissé à 20 µL ; bulle séparée par 10 µL de liquide qui repart de zéro ; interruption de 4,999 µL qui ne coupe pas la bulle, de 5 µL qui la coupe ; lecture parasite au milieu d'un bouchon de 51 µL : alarme ; front arrière compté, aussi après des relevés d'air à volume nul ; liquide sans air ignoré ; volume démesuré saturé |
| Cumul | Bulles de 30 µL toutes les 20 s, 31 µL comptés avec le front arrière : alarme de cumul à 1 mL exactement, sans bulle unitaire ; une bulle de 30 µL par minute pendant 40 min : jamais d'alarme ; 840 µL puis 160 µL à 14 min 50 s : alarme ; les mêmes 840 µL puis 160 µL après 16 min : tranche oubliée, aucune alarme |
| Défauts | Seuils refusés, détecteur muet (verrouillé même si la lecture revient, alarme précédente conservée), intervalles nul et maximal admis, négatif et trop long refusés, volume décroissant |
| Couverture structurelle | 100 % des régions et des branches visés, sans exclusion (tâche CI `coverage`) |

La vérification en boucle fermée avec le [modèle physique](../development/simulator.md) (bulle de 60 µL à 10 mL/h) accompagne l'intégration dans la commande simulée.

## Limites

- **Détecteur.** Un détecteur réel a un seuil de sensibilité, une réponse en temps et un faux positif propres, qui dépendent de sa technologie et du prolongateur ([#58](https://github.com/camille-martin-paris/clepsydre/issues/58)). Le modèle est idéal : l'unité attend du détecteur une lecture fidèle, et seul le banc dira si les seuils de 50 µL et 1 mL sont tenables avec lui (VER-009).
- **Lecture parasite plus longue que 5 µL.** Un détecteur qui retombe à faux pendant plus de 5 µL de liquide au milieu d'une bulle la coupe en deux : seul le cumul de 1 mL la rattrape alors. Le choix de `bubbleGap` est à confirmer avec le détecteur retenu (#58).
- **Micro-bulles.** Un détecteur qui ne voit pas les bulles de moins d'un certain volume laisse passer de l'air que le cumul ne compte pas. Le seuil de détection du capteur doit donc être au moins aussi bas que `bubble`.
- **Fenêtre.** La fenêtre glissante est approchée à la minute près, du côté sûr (voir [Cumul](#cumul-sur-15-min)).
- **Détection d'air et RISK-004.** La [révision de l'analyse des dangers](../requirements/preliminary-hazard-analysis.md) qui doit trancher la détection d'air (#28) reste ouverte ; cette unité implémente la mesure maintenue par la révision C.
