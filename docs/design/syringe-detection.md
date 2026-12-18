# Détection de la seringue : absence, position, piston et modèle

| Champ | Valeur |
| --- | --- |
| Statut | Conception détaillée, soumise à relecture |
| Issue | [#28](https://github.com/camille-martin-paris/clepsydre/issues/28) |
| Exigences et mesures | SYS-REQ-006 (CTRL-005, RISK-002, RISK-003), SYS-REQ-047 (CTRL-026) de la [spécification](../requirements/requirements-specification.md) |
| Décisions | [ADR 0002](../adr/0002-principe-de-pompage.md) : « porte ouverte » et « absence de consommable » deviennent seringue absente ou mal positionnée dans le berceau, piston non capturé, modèle en désaccord avec le diamètre mesuré |
| Code | [`src/control/`](../../src/control/) : module `clepsydre.control.syringe` |
| Classe de sécurité | C ([classification](../../software_development_file/safety-classification.md)) |

> [!CAUTION]
> Clepsydre ne doit pas être utilisé sur un être humain ni sur un animal. Les capteurs du berceau, de la capture du piston et du diamètre ne sont pas encore choisis ([#58](https://github.com/camille-martin-paris/clepsydre/issues/58)) ; la vérification de SYS-REQ-006 et de SYS-REQ-047 se fait sur banc ([VER-008](../../software_development_file/registry/verifications.toml), VER-113).

## Objet

L'unité décide si la seringue est en état de perfuser. SYS-REQ-006 exige de **refuser de démarrer**, ou d'**arrêter la perfusion** avec une alarme de priorité haute, si :
- la seringue est **absente** ;
- la seringue est **mal positionnée** dans le berceau : le pousseur entraînerait la seringue entière sans rien délivrer (RISK-002) ;
- le piston **n'est pas capturé** par le pousseur : il ne suivrait pas le pousseur en retrait, et un écoulement libre devient possible (RISK-003).

SYS-REQ-047 exige en outre de refuser de démarrer si le **diamètre mesuré** ne correspond pas au **modèle choisi** dans la liste des seringues vérifiées : la section, donc le volume délivré par millimètre de course, serait fausse (RISK-001, RISK-002).

Comme les autres unités de détection, elle ne lit aucun capteur : l'appelant lui donne les lectures. Elle ne fait ni allocation dynamique ni exception.

## Lectures et réglages

| Lecture | Type | Sens |
| --- | --- | --- |
| Berceau | booléen, absent si le capteur ne rend rien | Corps de la seringue tenu par le berceau |
| Capture | booléen, absent si le capteur ne rend rien | Piston capturé par le pousseur |
| Diamètre | micromètres, absent sans seringue | Diamètre extérieur mesuré du corps |

| Réglage | Plage admise | Rôle |
| --- | --- | --- |
| `diameter` | 1 à 100 mm | Diamètre extérieur attendu du modèle choisi |
| `tolerance` | 1 µm à 5 mm, et moins que `diameter` | Écart admis de part et d'autre du diamètre attendu |
| `confirmation` | 0 à 500 ms | Durée pendant laquelle une même cause doit persister avant l'alarme |

Le diamètre et la tolérance de chaque modèle sont des données de la liste vérifiée, établies sur banc ([#73](https://github.com/camille-martin-paris/clepsydre/issues/73)) ; la tolérance doit séparer les modèles de la liste. `validSyringeSettings()` vérifie les plages. La confirmation filtre une lecture isolée d'un capteur mécanique ; plafonnée à 500 ms, elle laisse sa marge au délai de l'état sûr de 1 s (SYS-REQ-002).

## Classement des lectures

`classify()` rend la cause qui interdit la perfusion, ou rien. Les causes sont reconnues dans cet ordre, qui est celui de leur gravité diagnostique : une cause plus haute rend les suivantes sans objet.

| Ordre | Cause | Valeur | Condition |
| --- | --- | --- | --- |
| 1 | `Absent` | 1 | Aucun diamètre mesuré : pas de seringue dans le berceau. Le berceau et la capture ne disent rien sans seringue |
| 2 | `Misplaced` | 2 | Seringue présente, corps non tenu par le berceau |
| 3 | `PlungerNotCaptured` | 3 | Piston non capturé par le pousseur |
| 4 | `ModelMismatch` | 4 | Diamètre mesuré à plus de `tolerance` du diamètre attendu |

Les valeurs sont stables : elles seront journalisées dans la clé `cause` de l'alarme `alarm.syringe` ([vocabulaire](../event-vocabulary.md)).

Le diamètre d'un modèle différent n'est contrôlé qu'une fois la seringue en place et le piston capturé : un diamètre mesuré sur une seringue mal tenue n'est pas fiable.

## Avant le démarrage et pendant la perfusion

- **Avant le démarrage**, l'appelant appelle `classify()` avec les réglages du modèle choisi et refuse la demande si une cause est rendue. La cause est consignée avec le refus.
- **Pendant la perfusion**, un `SyringeMonitor` est construit au démarrage, avec les mêmes réglages. À chaque période, il classe les lectures. Une cause qui persiste `confirmation` devient l'**alarme** : l'appelant arrête la perfusion en appliquant `DangerDetected` à la [machine à états](state-machine.md), déclenche l'alarme de priorité haute et journalise la cause. L'alarme est verrouillée, et c'est la **première** cause confirmée qui reste signalée ; une seconde cause qui s'y ajoute ne l'écrase pas.
- Une autre cause, ou une lecture conforme, **remet la confirmation à zéro** : seule une cause qui persiste est confirmée.

## Défauts

Tout défaut est **verrouillé** et conduit à l'état sûr avec une alarme technique, comme pour les autres unités. Une alarme déclenchée avant le défaut reste signalée.

| Défaut | Valeur | Cause |
| --- | --- | --- |
| `InvalidParameters` | 1 | Réglages hors des plages admises |
| `InvalidStep` | 2 | Intervalle négatif ou supérieur à `maxStep` (100 ms) |
| `SensorUnavailable` | 3 | Berceau ou capture du piston sans lecture : un défaut de capteur n'est pas une seringue en place |

Un **diamètre absent** n'est pas un défaut : il signale l'absence de seringue (cause `Absent`). Un capteur de diamètre perdu rend donc la même alarme qu'une seringue retirée, ce qui est le sens sûr ; la distinction de ces deux causes viendra avec le capteur retenu (#58).

## Ressources

- **Mémoire** : un moniteur occupe une quarantaine d'octets ; aucune allocation dynamique.
- **Exceptions** : toutes les fonctions sont `noexcept`.
- **Temps d'exécution** : constant, sans boucle.

## Vérification

[`tests/control_syringe_test.cpp`](../../tests/control_syringe_test.cpp) calcule ses attendus à la main, avec un modèle de 16,5 mm de diamètre extérieur, 0,5 mm de tolérance et 100 ms de confirmation, et une période de 10 ms.

| Critère (IEC 62304 §5.5.4) | Couverture par les tests |
| --- | --- |
| Valeurs et limites | Chaque borne de chaque réglage, admise puis refusée d'un cran ; tolérance égale au diamètre refusée ; diamètre mesuré à la tolérance exacte admis, un micromètre au-delà refusé, de part et d'autre |
| Classement | Chaque cause seule ; priorité de chaque cause sur les suivantes ; absente avec berceau et capture quelconques ; seringue conforme |
| Confirmation | Seringue conforme 10 s : rien ; cause qui persiste 90 ms puis 100 ms ; pointe interrompue par une lecture conforme ; deux causes successives de 90 ms ; confirmation nulle |
| Alarme verrouillée | Lectures conformes ou autres causes après l'alarme : la première cause reste signalée |
| Défauts | Réglages refusés, berceau ou capture muets (verrouillés, alarme précédente conservée), intervalles nul et maximal admis, négatif et trop long refusés |
| Couverture structurelle | 100 % des régions et des branches visés, sans exclusion (tâche CI `coverage`) |

La vérification en boucle fermée avec le [modèle physique](../development/simulator.md) (seringue mal placée, piston libéré, seringue retirée) accompagne l'intégration dans la commande simulée.

## Limites

- **Capteurs.** Les capteurs du berceau et de la capture ne sont pas choisis ; leurs faux positifs, leur temps de réponse et leur mode de défaillance (collé, ouvert) restent à établir (#58). Un capteur de capture collé à « capturé » cache un piston libéré : la plausibilité croisée avec la force et la position du piston relève de SW-REQ-011 et du canal de sécurité ([#29](https://github.com/camille-martin-paris/clepsydre/issues/29)).
- **Écoulement libre.** L'unité ne remplace pas la valve anti-siphon du prolongateur (SYS-REQ-005), seule protection qui agit quand le piston est libéré ou la seringue retirée, ni sa vérification avec la mécanique de [#53](https://github.com/camille-martin-paris/clepsydre/issues/53).
- **Cas intermédiaires.** Un corps à demi tenu ou des ailettes mal engagées ne sont lus que comme le capteur les voit : tenu ou non.
