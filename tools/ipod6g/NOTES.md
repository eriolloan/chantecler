# Notes du fork (iPod 6G)

## Pour plus tard : un bootloader à nous

Ce n'est pas prioritaire, et c'est risqué : il faut reflasher le bootloader
avec mks5lboot, ce que `install.sh` ne fait pas. Si le flash échoue, l'iPod
se récupère par le mode DFU.

Ce qu'un bootloader à nous permettrait :

- **Savoir ce qui a allumé l'iPod** : un bouton, ou le câble.
  - Le circuit d'alimentation (PCF50635) garde la cause du réveil dans ses
    registres `INT1` à `INT5`. Le bootloader les efface au tout début du
    démarrage, en les lisant dans `pmu_preinit()`
    (`firmware/target/arm/s5l8702/ipod6g/pmu-6g.c`), et ne la transmet pas
    au firmware.
  - Le bootloader pourrait la passer au firmware, par exemple dans un
    registre libre du circuit d'alimentation, comme le fait déjà le code du
    Nano 4G avec `0x7f`.
  - Ce qu'on en ferait : brancher un chargeur sur l'iPod éteint ouvrirait
    directement l'écran de charge. Aujourd'hui, il ne s'ouvre que si on
    éteint l'iPod pendant qu'il charge.
  - Constaté sur l'appareil : brancher un chargeur secteur sur l'iPod
    éteint le démarre sur l'accueil, avec le toast « Charging ».
- **Habiller l'écran « Low battery »** du bootloader : aujourd'hui, c'est du
  texte brut, dans `battery_trap()` (`bootloader/ipod-s5l87xx.c`).

## Clavier : mesures de la molette (iPod 6G)

Deux sessions de test (décembre 2026), prototype dans `/tmp/wheeltest_proto.diff` :

- `wheel_status()` : 96 positions, 0 sous MENU, croissant dans le sens horaire.
  Pouce immobile : la position ne bouge pas (paliers stables jusqu'à 1 s).
- Lever le pouce vers SELECT : glissement de 2 positions en médiane (max 5)
  sur les 150 dernières ms ; une case de 28 en fait 3,4.
- Retenu : anneau circulaire de 28 cases (A–Z, espace, effacer), un clic sur
  l'anneau saisit la lettre sous le pouce. Les quatre boutons se déclenchent
  sur tout leur quadrant (toutes les lettres accessibles). Le clic peut
  déplacer le pouce d'environ 3 positions entre l'appui et le relâchement :
  la case se fige à l'appui.
- Session 2 : 15 caractères en 58 s, une erreur, due à la case lue au
  relâchement.
