# mod-stealth-speed

Camouflage (1784) et Rôder (5215) ne réduisent plus la vitesse de déplacement.

## Installation
1. Extraire le dossier `mod-stealth-speed` dans `azerothcore-wotlk/modules/`.
2. Relancer CMake, puis recompiler.
3. Optionnel : copier `mod_stealth_speed.conf.dist` en `mod_stealth_speed.conf`.
4. Redémarrer le worldserver.

Avec Docker : il faut reconstruire l'image du worldserver avec le module.

## Remarques
- Aucun SQL ni patch client. L'infobulle du client affichera toujours le malus.
- Le talent voleur « Camouflage » n'apporte plus de bonus de vitesse (il n'y a plus de malus à réduire).
