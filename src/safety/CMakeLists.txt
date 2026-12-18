# SPDX-FileCopyrightText: 2026 Contributeurs du projet Clepsydre
# SPDX-License-Identifier: EUPL-1.2

# Logiciel du processeur de sécurité (#29, ADR 0003) : code embarqué, de classe C, distinct du
# logiciel de commande. Il ne dépend pas de clepsydre_control : une erreur de la commande ne doit
# pas être partagée par le canal qui la supervise.
add_library(clepsydre_safety)
add_library(clepsydre::safety ALIAS clepsydre_safety)
target_sources(clepsydre_safety
    PUBLIC FILE_SET CXX_MODULES FILES supervision.cppm programming.cppm outputs.cppm selftest.cppm
    PRIVATE supervision.cpp programming.cpp outputs.cpp selftest.cpp)
target_link_libraries(clepsydre_safety PRIVATE clepsydre_warnings)
clepsydre_register_objects(clepsydre_safety)
