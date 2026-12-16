# Compiler et tester Clepsydre

Ce document décrit la chaîne de build du logiciel : langage, compilateurs pris en charge, commandes et outils de qualité. Issue : [#19](https://github.com/camille-martin-paris/clepsydre/issues/19).

## Prérequis

| Outil | Version minimale | Motif |
| --- | --- | --- |
| CMake | 4.0 ; **4.4 et au-delà refusés** | Plancher de [mddlog](https://github.com/ambroise-leclerc/mddlog), bibliothèque de journalisation retenue ([ADR 0005](../adr/0005-journalisation-et-evenements-d-audit.md)). mddlog utilise `import std`, encore expérimental dans CMake : son activation dépend de la série de CMake, et mddlog refuse une série qu'il n'a pas qualifiée ([Bibliothèque standard en module](#bibliothèque-standard-en-module)) |
| Ninja | 1.11 | Seul générateur CMake qui gère les dépendances entre modules C++ |
| GCC | 16.1 ; **16.2 refusé** | Plancher de mddlog : GCC 15 ne relit pas le module `std` de libstdc++ à travers un second niveau de BMI ; GCC 16.2 a corrompu les BMI de mddlog. GCC 14 provoque en outre une erreur interne sur nos modules avec `-fsanitize=address,undefined` (CI du 2026-10-09). |
| Clang | 20 | Plancher de mddlog ; clang-tidy 18 ne charge pas les modules du projet (« module not found », CI du 2026-10-09). Fournir `clang-scan-deps` de la même version. |
| clang-tidy | Même version majeure que Clang | Analyse statique ; doit lire les modules compilés par ce Clang. La configuration contrôle la version du binaire retenu et refuse une version majeure différente. |
| llvm-cov, llvm-profdata | Même version majeure que Clang | Mesure de la couverture ([Couverture](#couverture)) ; paquet `llvm-<version>` sous Ubuntu |
| clang-format | 21.1.8 exactement | Formatage selon [`.clang-format`](../../.clang-format) ; deux versions différentes peuvent formater différemment |

Ces planchers sont ceux de mddlog, intégré au simulateur par [#44](https://github.com/camille-martin-paris/clepsydre/issues/44) : un projet qui l'intègre ne peut pas admettre des compilateurs qu'il refuse.

Le langage est C++23 strict (`CMAKE_CXX_STANDARD 23`, sans extensions). Le code du projet est organisé en modules nommés (`export module clepsydre.…`). Les en-têtes de la bibliothèque standard sont inclus dans le fragment global des modules ; le code du projet n'utilise pas `import std;`, dont la prise en charge par CMake reste expérimentale.

### Bibliothèque standard en module

mddlog, lui, importe la bibliothèque standard par `import std;`. Cette règle est donc levée pour la consommation de mddlog (condition 3 de l'[ADR 0005](../adr/0005-journalisation-et-evenements-d-audit.md#conditions-à-remplir-avant-tout-usage-dans-du-code-de-classe-c)), et pour elle seule :
- [`CMakeLists.txt`](../../CMakeLists.txt) active la prise en charge expérimentale avant `project()`, avec l'identifiant propre à la série de CMake (4.0 à 4.2, ou 4.3), et refuse une série ultérieure, que mddlog n'a pas qualifiée ;
- la norme et le refus des extensions y sont aussi fixés avant `project()` : CMake compile le module `std` selon ces réglages, et Clang refuse un module compilé avec les extensions GNU dans une unité qui les exclut ;
- une unité du projet peut importer un module de mddlog après avoir inclus des en-têtes standard dans son fragment global : vérifié avec GCC 16.1 et Clang 20, avec libstdc++.

Un répertoire de build configuré avant cette activation doit être **reconfiguré depuis zéro** (`rm -rf build/<préréglage>`) : CMake garde en cache la détection du compilateur, faite sans `import std`, et mddlog refuse alors la configuration (« do not provide C++23 import std support »).

Toute autre famille de compilateurs (MSVC, compilateurs embarqués) est refusée à la configuration. La chaîne croisée de la cible embarquée sera ajoutée après le choix de l'architecture de calcul ([#14](https://github.com/camille-martin-paris/clepsydre/issues/14)).

### Versions vérifiées

| Date | Système | Compilateurs | Résultat |
| --- | --- | --- | --- |
| 2026-10-09 | Ubuntu 26.04 | GCC 16.1, Clang 20, 21 et 22, clang-tidy 20 et 21, CMake 4.2, Ninja 1.13 | Configuration, compilation, édition de liens et tests réussis |
| 2026-10-09 | Ubuntu 26.04 | GCC 15.2 | Refusé à la configuration, comme attendu |
| 2026-10-16 | Ubuntu 26.04 | GCC 16.1 et Clang 20 avec libstdc++, clang-tidy 20, llvm-cov 20, CMake 4.2.3, Ninja 1.13 ; mddlog 0.3.0 intégré | Tous les préréglages (Debug, sanitizers, couverture, clang-tidy) : configuration, compilation et tests réussis |

La CI vérifie les compilateurs planchers à chaque pull request, dans des images épinglées par empreinte : `gcc:16.1.0` (CMake 4.3.6 et Ninja 1.13.2 téléchargés et vérifiés par SHA-256) et `ubuntu:26.04` (Clang 20, CMake 4.2.3 et Ninja 1.13.2, depuis un instantané daté de l'archive). Les deux séries de CMake admises, 4.2 et 4.3, dont l'activation de `import std` diffère, sont ainsi vérifiées : la 4.3 avec GCC, la 4.2 (celle d'Ubuntu 26.04) avec Clang. Voir [Intégration continue](#intégration-continue) et [Dépendances épinglées](#dépendances-épinglées).

## Commandes

Les préréglages de [`CMakePresets.json`](../../CMakePresets.json) placent chaque configuration dans `build/<préréglage>` :

```bash
cmake --workflow --preset gcc     # configuration, compilation, édition de liens, tests
cmake --workflow --preset clang
```

Étape par étape :

```bash
cmake --preset gcc                                    # configuration
cmake --build --preset gcc --target clepsydre_compile # compilation seule, sans édition de liens
cmake --build --preset gcc                            # édition de liens des exécutables
ctest --preset gcc                                    # exécution des tests
```

Une configuration réussie ne vaut pas build réussi : chaque étape peut échouer indépendamment.

Les préréglages appellent `g++` et `clang++`. Pour un compilateur suffixé par sa version, le remplacer en ligne de commande, par exemple `cmake --preset clang -DCMAKE_CXX_COMPILER=clang++-20`, ou dans un `CMakeUserPresets.json` local, ignoré par Git.

| Préréglage | Compilateur | Type de build | Particularité |
| --- | --- | --- | --- |
| `gcc` | GCC | Debug | |
| `clang` | Clang | Debug | |
| `clang-tidy` | Clang | Debug | clang-tidy exécuté sur chaque unité de traduction |
| `gcc-release` | GCC | RelWithDebInfo | |
| `gcc-asan`, `clang-asan` | GCC, Clang | Debug | AddressSanitizer et UndefinedBehaviorSanitizer |
| `gcc-tsan`, `clang-tsan` | GCC, Clang | Debug | ThreadSanitizer |
| `clang-coverage` | Clang | Debug | Instrumentation de couverture ([Couverture](#couverture)) |

## Qualité

- **Avertissements** : l'ensemble défini dans [`cmake/ClepsydreToolchain.cmake`](../../cmake/ClepsydreToolchain.cmake) est traité comme des erreurs (`CLEPSYDRE_WARNINGS_AS_ERRORS`, activé par défaut).
- **Formatage** : `cmake --build --preset gcc --target clepsydre_format_check` échoue si un fichier n'est pas formaté ; `clepsydre_format` le reformate. La CI utilise clang-format 21.1.8 ; pour obtenir la même version localement : `uvx --from clang-format==21.1.8 clang-format -i <fichiers>`.
- **Sanitizers** : `CLEPSYDRE_SANITIZERS` accepte `address`, `undefined` et `thread`, séparés par des virgules ; `thread` et `address` sont incompatibles. Toute erreur détectée interrompt le programme (`-fno-sanitize-recover=all`), donc fait échouer le test.
- **Analyse statique** : `cmake --workflow` n'est pas disponible pour `clang-tidy` ; utiliser `cmake --preset clang-tidy && cmake --build --preset clang-tidy`. Toute remarque est une erreur. Les vérifications exclues sont justifiées dans [`.clang-tidy`](../../.clang-tidy).

### Limites connues de clang-tidy avec les modules

- `readability-redundant-declaration` signale à tort les `operator new` et `operator delete` déclarés par la bibliothèque standard dans le fragment global d'un module : vérification désactivée.
- `modernize-use-std-print` provoque un plantage de clang-tidy 20 et 21 sur un appel à `std::fprintf` dans une unité qui importe un module. Le code de test utilise `std::println` et `std::fputs`, ce qui évite le cas.

## Tests

Les tests sont des exécutables enregistrés dans CTest par `clepsydre_add_test` (voir [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt)). Un test réussit s'il effectue au moins une vérification et qu'aucune n'échoue. Le support minimal [`tests/support/expect.hpp`](../../tests/support/expect.hpp) évite toute dépendance externe ; aucun cadriciel de test n'est retenu à ce jour. Un cadriciel ajouté serait une dépendance épinglée selon [Dépendances épinglées](#dépendances-épinglées) ; il n'est pas embarqué et n'est donc pas un SOUP.

## Couverture

Le code de classe C doit être exécuté à 100 % par les tests, instructions et branches ([stratégie de vérification](../../software_development_file/verification-strategy.md#couverture), [#99](https://github.com/camille-martin-paris/clepsydre/issues/99)). La tâche CI `coverage` le contrôle à chaque pull request et échoue si le critère n'est pas atteint. Localement :

```bash
cmake --preset clang-coverage -DCMAKE_CXX_COMPILER=clang++-20
cmake --build --preset clang-coverage
ctest --preset clang-coverage
python3 tools/coverage.py --build-dir build/clang-coverage --llvm-cov llvm-cov-20 --llvm-profdata llvm-profdata-20
```

**Méthode** : couverture du code source de Clang (`-fprofile-instr-generate -fcoverage-mapping`), mesurée par [`tools/coverage.py`](../../tools/coverage.py).
- **Instructions** : chaque *région* de code, une suite d'instructions qui s'exécutent ensemble, doit être exécutée au moins une fois. La région est plus fine que la ligne : deux instructions d'une même ligne séparées par une condition sont deux régions.
- **Branches** : chaque condition du source (`if`, boucles, `?:`, `&&`, `||`) doit être évaluée vraie et fausse au moins une fois. Seules les branches du source sont comptées. Les chemins que le compilateur ajoute, pour les exceptions ou les destructeurs par exemple, ne le sont pas : ils n'ont pas de condition dans le source.
- **Profils** : chaque exécutable de test enregistre ses profils dans son propre répertoire, `coverage/<cible>/`, et il est mesuré avec ses seuls profils. Les résultats des exécutables sont ensuite réunis par emplacement dans le source : une région est couverte si au moins un exécutable l'exécute. Deux exécutables peuvent définir des fonctions de même nom et de corps différents (les lambdas de `main`, par exemple). Un profil commun en écarterait les données ; le script refuse donc tout profil incohérent avec son exécutable. Le test CTest `coverage_clean` efface les profils avant chaque exécution des tests, pour qu'une mesure ne réunisse jamais deux exécutions.
- **Fichiers objets** : les fichiers objets des cibles de `src/` sont aussi mesurés, avec un profil vide. Une fonction compilée qu'aucun exécutable de test ne lie, dans un `.cpp` comme dans un module `.cppm`, figure ainsi dans la mesure comme non couverte, au lieu d'en être absente. Un objet sans code exécutable, comme une interface qui ne contient que des déclarations, n'a pas de données de couverture et n'ajoute rien. Chaque unité `.cpp` ou `.cppm` de classe C doit avoir un fichier objet, donc appartenir à une cible déclarée par `clepsydre_register_objects` ; sinon la mesure échoue.
- **Mesure impossible** : profil absent ou incohérent, fichier objet absent, outil en échec, ou build non instrumenté. Le script renvoie alors le code 2, distinct d'un échec du critère (code 1), et le rapport indique la cause.

**Périmètre** : tout le code de `src/` est de classe C, sauf les répertoires non embarqués `src/sim/` et `src/sim_console/` ([classification](../../software_development_file/safety-classification.md#éléments-logiciels)). Un nouveau répertoire de `src/` est donc mesuré par défaut. Le code de test et les outils sont exclus. La mesure porte aujourd'hui sur tous les tests CTest. Quand viendront les essais du logiciel complet face au simulateur, qui relèvent du niveau système, ils seront écartés de la mesure : la couverture structurelle est obtenue par les tests unitaires et d'intégration.

**Exclusions** : une région ou une branche qui ne peut pas être exécutée (code défensif inatteignable, par exemple) est exclue par un commentaire sur la ligne où elle commence :

```cpp
if (index >= size) { // COUVERTURE-EXCLUE : index borné par la boucle appelante
```

Pour un bloc, la région commence à son accolade ouvrante. L'exclusion porte sur toutes les régions et les branches qui commencent sur cette ligne. La justification est obligatoire ; elle est reprise dans la pull request et approuvée par le relecteur. La mesure échoue si un marqueur n'a pas de justification, ou s'il n'exclut rien : un marqueur devenu inutile doit être retiré. Le rapport liste toutes les exclusions avec leur justification.

**Rapport** : un tableau par fichier (régions, issues de branches, exclusions), la liste de ce qui n'est pas couvert, les anomalies et les exclusions. Il est publié dans le résumé de l'exécution et comme artefact `rapport-de-couverture`. La preuve d'archive reste le rapport de vérification de la version ([#77](https://github.com/camille-martin-paris/clepsydre/issues/77)).

**Limites** :
- Une fonction `inline` libre qu'aucun test n'appelle, ou un template qu'aucun test n'instancie, n'a pas de données de couverture : elle n'apparaît pas dans la mesure, au lieu d'y figurer comme non couverte. Une fonction membre d'une classe utilisée par les tests apparaît bien, même si elle n'est jamais appelée. La revue de code vérifie donc que chaque fonction de ce genre est appelée par un test.
- Une fonction `constexpr` évaluée uniquement à la compilation (dans l'initialisation d'une table constante, par exemple) apparaît comme une région jamais exécutée. La déclarer `consteval` : elle est alors réservée à la compilation et n'a pas de code à couvrir.
- La couverture mesure ce que les tests exécutent, pas ce qu'ils vérifient. Elle complète la couverture des exigences et la revue sans les remplacer.
- La mesure est faite sur l'hôte, avec Clang. La couverture du code compilé pour la cible n'est pas mesurée.

### Contre-épreuves de la couverture

Pour vérifier que la tâche `coverage` échoue bien, trois commits temporaires ont été poussés le 2026-10-14 sur la branche de [#124](https://github.com/camille-martin-paris/clepsydre/pull/124), puis retirés :

| Défaut injecté dans `src/core/version.cpp` | Commit | Diagnostic de la tâche `coverage` | Code de sortie |
| --- | --- | --- | --- |
| Condition jamais vraie dans les tests | `b6a9dfe` | Critère non atteint : région jamais exécutée, issue vraie de la branche jamais prise | 1 |
| La même condition, exclue par un marqueur sans justification | `207692b` | Critère non atteint : exclusion sans justification | 1 |
| Module `src/core/untested.cppm`, compilé dans `clepsydre_core` mais lié par aucun test, avec une fonction non inline et une condition (cas relevé à la relecture de #124) | `42be0c6` | Critère non atteint : quatre régions jamais exécutées, deux issues de branche jamais prises | 1 |

Les tests de [`tools/tests/test_coverage.py`](../../tools/tests/test_coverage.py) couvrent en outre l'exclusion sans objet, l'unité compilée dans aucune cible, l'objet sans données de couverture, les profils incohérents ou absents et l'échec des outils.

## Dépendances épinglées

Chaque dépendance du build et de la CI est épinglée par **révision complète** : deux exécutions sur le même commit utilisent ainsi les mêmes composants ([#22](https://github.com/camille-martin-paris/clepsydre/issues/22)). La tâche `pins` le contrôle à chaque pull request avec [`tools/check_pins.py`](../../tools/check_pins.py) :

| Dépendance | Épinglage | Où |
| --- | --- | --- |
| Action GitHub | Commit complet (40 caractères), version en commentaire | `.github/workflows/` |
| Image de conteneur (dont `fsfe/reuse:6.3.0` pour la tâche `licences`) | Empreinte SHA-256 | `.github/workflows/` |
| Paquets apt (image `ubuntu:26.04`) | Instantané daté de l'archive Ubuntu (`APT_SNAPSHOT`), installé par [`tools/ci/apt-install.sh`](../../tools/ci/apt-install.sh) ; aucun appel direct à `apt` | `ci.yml` |
| Archive téléchargée (CMake, Ninja) | Version exacte ; SHA-256 vérifié par `sha256sum --check` dans le même pas | `ci.yml` |
| cppmcache ([Cache de compilation](#cache-de-compilation)) | Action par commit complet ; version exacte et SHA-256 de l'archive, contrôlé par l'action avant l'extraction | `ci.yml` |
| Outils Python (clang-format) | Verrou donnant la version exacte et les empreintes de toutes les dépendances, installé par `pip --require-hashes --only-binary=:all:` | [`tools/requirements/`](../../tools/requirements/) |
| Python des tâches | Version complète X.Y.Z dans `actions/setup-python` | `.github/workflows/` |
| Dépendance CMake (`FetchContent`, `ExternalProject`) | `GIT_TAG` de commit complet ou `URL_HASH SHA256` ; aujourd'hui mddlog seul ([Bibliothèques tierces](#bibliothèques-tierces)) | [`cmake/ClepsydreDependencies.cmake`](../../cmake/ClepsydreDependencies.cmake) |

L'instantané n'est servi qu'en HTTPS, et l'image de base n'a pas de certificats racine. Le script installe donc d'abord `ca-certificates` depuis la poche de publication de la distribution, figée depuis sa sortie. Dans les deux cas, apt authentifie les index par la clé de l'archive Ubuntu. Le script installe en outre toujours `ca-certificates` depuis l'instantané, avec ou sans cache, car les tâches téléchargent elles-mêmes en HTTPS ([Bibliothèques tierces](#bibliothèques-tierces)) : sans cache, les paquets installés depuis la poche de publication sont ensuite remplacés par leur version de l'instantané, qui entre ainsi dans le cache ; avec un cache, un conteneur neuf les installe sans réseau.

**Cache des paquets apt** ([#107](https://github.com/camille-martin-paris/clepsydre/issues/107)). Les index et les paquets de l'instantané sont mis en cache par `actions/cache`. La clé combine `APT_SNAPSHOT`, l'empreinte du script et la liste des paquets ; une même clé désigne donc toujours le même contenu. Avec un cache valide, le script installe **sans réseau** : un paquet absent du cache fait basculer vers le téléchargement. Sans cache, chaque téléchargement est tenté plusieurs fois, et un index injoignable fait échouer le script avec un message explicite. Limites :
- une panne de `snapshot.ubuntu.com` bloque encore le premier remplissage d'un cache : nouvelle valeur de `APT_SNAPSHOT`, nouvelle liste de paquets, ou cache disparu, car GitHub efface un cache inutilisé pendant 7 jours et peut en évincer avant ce délai quand la limite de stockage du dépôt est atteinte ;
- un cache n'est visible que dans sa **portée** ([restrictions d'accès](https://docs.github.com/en/actions/reference/workflows-and-actions/dependency-caching)) : un cache créé par une pull request (`refs/pull/<n>/merge`) ne sert ni à `develop` ni aux autres pull requests, tandis qu'un cache créé sur `develop` sert aux pull requests qui la ciblent. Après la fusion de cette mise en cache, ou d'une montée d'`APT_SNAPSHOT`, la première exécution sur `develop` doit donc remplir son propre cache avant que les pull requests en profitent ;
- les paquets lus dans le cache sont contrôlés par apt contre les index en cache, eux-mêmes authentifiés à leur téléchargement ; un cache n'est écrit que par les workflows du dépôt, dans la portée de sa branche.

**Monter une version** : dans une pull request dédiée, qui ne fait que cela et dont la CI est verte. La description donne la raison, l'ancienne et la nouvelle version, et l'effet sur les SOUP le cas échéant.

- Outils Python : modifier le fichier `.in`, puis régénérer le verrou en excluant les publications de moins de deux semaines, et rétablir l'en-tête du fichier :

  ```bash
  uv pip compile --generate-hashes --exclude-newer <date ISO, il y a 14 jours> \
    --python-version 3.12 --python-platform x86_64-manylinux_2_28 \
    tools/requirements/clang-format.in -o tools/requirements/clang-format.txt
  ```

- Paquets apt : avancer `APT_SNAPSHOT` dans `ci.yml`, à une date postérieure à la construction de l'image `ubuntu:26.04` épinglée : sinon, l'image contiendrait des paquets plus récents que l'instantané.
- Archive téléchargée : changer la version et l'empreinte, relevée sur la page de publication amont.

**Limites** :
- l'image des exécuteurs GitHub (`ubuntu-24.04`) évolue sans épinglage possible ; les tâches installent donc elles-mêmes leurs outils, épinglés, ou s'exécutent dans une image épinglée ;
- le contrôle est textuel : il ne remplace pas la relecture d'une montée de version ;
- l'outil reste soumis à la réserve R3 ([#89](https://github.com/camille-martin-paris/clepsydre/issues/89)).

### Bibliothèques tierces

[`cmake/ClepsydreDependencies.cmake`](../../cmake/ClepsydreDependencies.cmake) récupère les bibliothèques tierces à la configuration. Chacune est un SOUP inscrit au [registre](../../software_development_file/soup.md).

| Bibliothèque | Révision | Récupération | Cibles liées |
| --- | --- | --- | --- |
| mddlog 0.3.0 (SOUP-001) | Commit `073761b7a6d5ed29ed87bc37c85967db72386d3c`, étiquette `v0.3.0` | Archive du commit sur GitHub, vérifiée par son SHA-256 : aucun client git n'est requis dans les images de CI | `mddlog::core`, le cœur sans allocation, par `clepsydre_audit` (embarqué) ; `mddlog::mddlog`, adaptateurs de transmission et de persistance de l'audit, par `clepsydre_sim_console` (hôte seulement) |

- **Construction** : seules les cibles liées sont compilées (`EXCLUDE_FROM_ALL`), sans les tests ni les exemples de mddlog. Elles le sont avec les réglages globaux du projet, sanitizers et couverture compris, et avec les avertissements propres à mddlog, traités comme des erreurs : son cœur n'en produit aucun, ses adaptateurs un seul, décrit ci-dessous.
- **Frontière** : le code embarqué (`src/audit`) ne dépend que de `mddlog::core`. Les adaptateurs, qui allouent, ne sont liés qu'au simulateur, sur l'hôte ([ADR 0005](../adr/0005-journalisation-et-evenements-d-audit.md#usage-retenu)).
- **Outils de qualité** : clang-tidy n'analyse pas mddlog, qui a ses propres contrôles. La couverture ne le mesure pas : il est hors de `src/`.
- **Réseau** : la première configuration télécharge l'archive. Hors ligne, `-DFETCHCONTENT_SOURCE_DIR_MDDLOG=<répertoire>` désigne une copie locale du même commit ; elle n'est alors pas vérifiée par l'empreinte.
- **Empreinte** : si GitHub régénérait l'archive avec une autre empreinte, la configuration échouerait sur la vérification, sans rien construire. L'empreinte se relève alors sur une archive vérifiée par rapport au commit, dans une pull request dédiée.
- **Avertissement toléré des adaptateurs** : avec Clang et libstdc++, les adaptateurs de mddlog 0.3.0 (`SinkRegistry`) appellent `std::atomic_load_explicit` sur un `shared_ptr`, déprécié en C++20, et ne masquent cet avertissement que pour GCC et MSVC ; avec `-Werror`, leur compilation échoue. Pour la seule cible `mddlog`, et avec Clang seulement, cet avertissement (`-Wdeprecated-declarations`) reste affiché mais n'est plus une erreur ; tous les autres restent des erreurs. Le journal d'audit du simulateur n'emploie pas `SinkRegistry`. L'anomalie est signalée en amont ([mddlog#150](https://github.com/ambroise-leclerc/mddlog/issues/150), suivi par [#50](https://github.com/camille-martin-paris/clepsydre/issues/50)) ; la dérogation sera retirée avec sa correction.
- **Plantage de Clang 20 sur `Log.cppm`** : Clang 20.1.8 s'arrête par intermittence sur une erreur de segmentation (`AsmPrinter::emitXXStructorList`) en produisant le code de cette unité de mddlog avec les informations de débogage complètes. Mesuré le 2026-12-16 dans l'image de la CI : 56 compilations sur 80 avec ThreadSanitizer, 3 sur 100 sans sanitizer ; aucune sur 410 (Debug, ASan et UBSan, TSan) quand l'unité ne produit que les tables de lignes (`-gline-tables-only`). Cette option est donc posée sur cette seule unité, avec Clang 20 seulement ; les piles d'appels gardent fichiers et lignes. La cause, dans Clang, n'est pas établie.

## Cache de compilation

[cppmcache](https://github.com/ambroise-leclerc/cppmcache) 0.7.0 est un cache de compilation qui prend en charge les modules C++ : il restitue l'objet et le BMI d'une unité dont aucune entrée n'a changé ([#139](https://github.com/camille-martin-paris/clepsydre/issues/139)). C'est un outil de build, sous GPL-3.0-or-later, non incorporé au logiciel. Il est facultatif : sans lui, le build est le même.

**En local** :

```bash
cmake --preset gcc -DCMAKE_CXX_COMPILER_LAUNCHER=cppmcache
cppmcache -s    # succès, échecs et leurs motifs
```

La variable d'environnement `CMAKE_CXX_COMPILER_LAUNCHER=cppmcache` a le même effet sur une première configuration. Avec GCC, utiliser CMake 4.3 : jusqu'à la 4.2, le module `std` ne passe pas par le lanceur.

**En CI** :

| Tâche | Cache | Motif |
| --- | --- | --- |
| `build` | Oui, un cache par compilateur et par variante | |
| `clang-tidy` | Oui, pour la compilation seule | L'analyse est toujours exécutée |
| `coverage` | Non | cppmcache 0.7.0 ne prend pas en charge `-fprofile-instr-generate` ([cppmcache#141](https://github.com/ambroise-leclerc/cppmcache/issues/141)) |

- **Preuves sans cache** : une poussée sur `develop` ou `main` compile chaque unité (`CPPMCACHE_RECACHE=1`) ; aucun objet de ses binaires ne vient du cache. `develop` enregistre ensuite le résultat, que les pull requests lisent sans rien enregistrer. Les essais d'une pull request peuvent donc porter sur des objets du cache ; ceux de `develop`, après la fusion, jamais. La couverture est toujours mesurée sur un build sans cache.
- **Conteneurs** : l'action demande `curl`, absent de l'image `ubuntu:26.04` et donc ajouté aux paquets. Le dépôt y est toujours au même chemin : la réécriture des chemins (`base-directory`) est désactivée, et les commandes de compilation ne sont pas modifiées.
- **Panne** : le cache est facultatif. Si l'action échoue (téléchargement impossible, empreinte différente), la tâche compile sans cache au lieu d'échouer.
- **Statistiques** : `cppmcache -s` figure dans le résumé et dans le journal de chaque tâche.

**Réglages du build pour le cache** :

- Les bibliothèques vont dans `build/<préréglage>/lib` et les exécutables dans `build/<préréglage>/bin`. Écrits dans les répertoires qui reflètent `src/`, ils empêchaient par intermittence le stockage de quelques unités avec Clang ([cppmcache#140](https://github.com/ambroise-leclerc/cppmcache/issues/140)).
- La recherche de ccache par mddlog est désactivée : elle remplaçait le lanceur du projet.

**Mesures** du 2026-12-16, en secondes : médiane (minimum–maximum) de 5 exécutions, même code source. A : outillage antérieur ; B : outillage à jour ; C : cppmcache, cache vide ; D : cppmcache, cache rempli. Détail dans [#139](https://github.com/camille-martin-paris/clepsydre/issues/139).

Durée totale des tâches, restauration et enregistrement du cache compris :

| Tâche | A | B | C | D |
| --- | --- | --- | --- | --- |
| `build (gcc-16.1, asan-ubsan)` | 410 (406–475) | 461 (403–629) | 444 (345–609) | 338 (332–508) |
| `build (gcc-16.1, debug)` | 128 (122–198) | 126 (116–219) | 157 (131–236) | 90 (85–140) |
| `build (gcc-16.1, tsan)` | 277 (270–429) | 268 (264–461) | 424 (281–459) | 218 (206–373) |
| `build (clang-20, asan-ubsan)` | 247 (238–412) | 294 (235–401) | 261 (248–333) | 226 (199–341) |
| `build (clang-20, debug)` | 184 (110–232) | 218 (107–230) | 130 (127–257) | 88 (79–167) |
| `build (clang-20, tsan)` | 308 (299–395) | 306 (304–440) | 324 (290–468) | 275 (266–351) |
| `coverage` | 136 (116–240) | 124 (115–231) | 120 (110–229) | 144 (116–231) |
| `clang-tidy` | 827 (716–1119) | 718 (695–805) | 1118 (658–1169) | 697 (657–1060) |
| **Workflow** | 827 (716–1119) | 718 (695–805) | 1118 (658–1169) | 697 (657–1060) |

- Cache rempli, l'étape de compilation des tâches `build` passe de 41–87 s (médianes de B) à 3–4 s ; les 108 unités sont servies par le cache.
- Remplir le cache ajoute environ 15 s d'enregistrement par tâche.
- La durée du workflow est celle de `clang-tidy`, dont l'analyse n'est pas mise en cache : l'écart entre B et D y est inférieur à la dispersion des mesures.

**Limites** :

- cppmcache se déclare au stade de prototype et n'est pas qualifié ([#89](https://github.com/camille-martin-paris/clepsydre/issues/89)). Contrôle fait le 2026-12-16 avec Clang 20, en Debug : les 108 fichiers objets servis par le cache étaient identiques à ceux d'une compilation sans cache ; 39 BMI différaient, sans effet sur les objets.
- Avec Clang, toute modification d'une interface de module (`.cppm`), même un commentaire, recompile les unités qui l'importent.
- L'édition de liens et les tests ne sont pas mis en cache ; les tests occupent la plus grande part des tâches à sanitizers.

## Nomenclature logicielle (SBOM)

[`tools/sbom.py`](../../tools/sbom.py) génère la SBOM au format CycloneDX 1.6 (JSON). Elle décrit :
- le logiciel embarqué, avec sa licence et son commit ;
- chaque composant tiers (SOUP) du [registre](../../software_development_file/registry/soup.toml), avec sa version, son fournisseur, sa licence et, s'il est connu, son identifiant Package URL.

La SBOM n'est générée que si le registre est cohérent. Elle est reproductible : son horodatage est la date du commit.

- À chaque pull request, la tâche `registry` génère la SBOM de la révision et la publie comme artefact.
- À la poussée d'une étiquette `vX.Y.Z`, le workflow [`version.yml`](../../.github/workflows/version.yml) génère la SBOM de la version, après le contrôle de l'épinglage et du registre. Le processus de publication la joint à la version, avec le rapport de vérification ([#77](https://github.com/camille-martin-paris/clepsydre/issues/77)) : les artefacts d'exécution ne sont conservés que pour une durée limitée.

Les outils de build et de vérification ne figurent pas dans la SBOM, qui décrit le produit ; ils sont épinglés comme indiqué ci-dessus.

## Intégration continue

Le workflow [`.github/workflows/ci.yml`](../../.github/workflows/ci.yml) s'exécute sur chaque pull request et sur chaque poussée vers `develop` et `main`.

| Tâche | Contenu | Phases publiées séparément |
| --- | --- | --- |
| `build (<compilateur>, <variante>)` | GCC 16.1 et Clang 20 (planchers), chacun en `debug`, `asan-ubsan` et `tsan` : six combinaisons, dans les images épinglées | Configuration, compilation, édition de liens, tests ; un tableau de résultats par tâche dans le résumé de l'exécution |
| `coverage` | Clang 20 et llvm-cov 20 (image `ubuntu:26.04`), build instrumenté, tests, puis [`tools/coverage.py`](../../tools/coverage.py) : 100 % des régions et des branches du code de classe C, bloquant ([Couverture](#couverture)) | Configuration, compilation, tests, couverture ; rapport dans le résumé et comme artefact |
| `format` | clang-format 21.1.8 sur tous les fichiers C++ suivis par Git | — |
| `clang-tidy` | Clang 20 et clang-tidy 20 (image `ubuntu:26.04`), toute remarque bloquante | Configuration, analyse |
| `licences` | `reuse lint` (reuse 6.3.0) | — |
| `pins` | [`tools/check_pins.py`](../../tools/check_pins.py) : chaque dépendance du build et de la CI est épinglée par révision complète | — |
| `registry` ([`registry.yml`](../../.github/workflows/registry.yml)) | Tests des outils du dépôt, cohérence du registre de traçabilité, matrice de traçabilité publiée dans le résumé et comme artefact, SBOM de la révision publiée comme artefact | Tests, vérification, matrice, SBOM |

Chaque dépendance est épinglée ([Dépendances épinglées](#dépendances-épinglées)). Chaque tâche `build`, `coverage` et `clang-tidy` consigne en outre, dans le résumé de l'exécution, la version de CMake et la liste complète des paquets installés avec leur version.

Réglages d'exécution des sanitizers en CI : `halt_on_error=1` pour les trois, détection des fuites mémoire avec AddressSanitizer. Par précaution, les conteneurs sont lancés sans filtre seccomp : ThreadSanitizer peut désactiver l'ASLR par `personality()`, appel que le profil seccomp par défaut de Docker restreint. La nécessité de ce réglage n'a pas été démontrée.

### Contre-épreuves des sanitizers

Pour vérifier que les variantes à sanitizers détectent bien les défauts, un programme d'essai temporaire (non versionné) a été exécuté le 2026-10-09 avec GCC 16.1 et Clang 20.1 :

| Défaut injecté | Variante | Diagnostic | Code de sortie |
| --- | --- | --- | --- |
| Lecture hors d'un `std::vector` | `asan-ubsan` | `AddressSanitizer: heap-buffer-overflow` | 1 |
| Dépassement d'un entier signé | `asan-ubsan` | `runtime error: signed integer overflow` | 1 |
| Incrément concurrent sans synchronisation | `tsan` | `ThreadSanitizer: data race` | 66 |
