# Backlog du fork (iPod 6G)

Ce qui reste à faire, par thème. Les décisions prises sont notées sous
chaque point ; les questions ouvertes aussi.

## Démarrage

- **Écran de démarrage** : logo de `art/boot_logo.svg`, peint dans l'accent du
  thème sur son fond, variante claire ou sombre selon l'heure en mode auto.
  - Fait : il s'affiche dès que les réglages sont lus (option A) ; écran
    noir avant. Mesuré sur l'iPod : logo à 0,43-0,54 s, accueil à
    1,42-1,53 s après le démarrage du firmware.
  - **À explorer : garder le thème en mémoire hors du disque**, pour peindre
    le bon écran dès 0,15 s au lieu d'attendre les réglages. Piste : un
    octet (thème, accent ou colorway, mode clair/sombre/auto) dans un
    registre du PCF50635 qui survit à l'extinction, écrit par l'interface
    quand ces réglages changent, lu par `show_logo_boot()`. Il faut d'abord
    la documentation du circuit pour trouver un registre vraiment libre : un
    mauvais choix peut dérégler l'horloge ou l'alarme.
- **Fichier de démarrage modifié** : proposer « Redémarrer ? Oui / Non »,
  puis l'écran ROLO.
  - Fait, en texte (U1, U2 dans Penpot). Reste : une illustration
    (pistes : le logo de démarrage, une flèche circulaire, l'anneau du logo
    qui se referme, l'ancienne et la nouvelle version).

## Interface

- **Widgets réutilisables** (gros chantier) : un seul sélecteur, un seul
  curseur, une seule liste, etc., partagés par tous les écrans, pour que
  chacun se comporte pareil (l'écran de redémarrage avait son propre
  sélecteur, qui ne glissait pas comme celui de Time & Date).
- **Menu contextuel** : maquettes d'abord (board « MC - Menu contextuel » :
  le menu remplace la pochette sur la moitié droite, 144 px de texte,
  8 lignes au plus). SELECT maintenu l'ouvre. Tri fait sur l'inventaire
  des menus de Rockbox :
  - Bibliothèque (artiste, album, genre, piste, playlist) : Play Next,
    Play Later (le « Add » de Rockbox : après les derniers ajouts, dans
    l'ordre), Add to Playlist, Show Track Info. Pas de Play Last, Queue,
    variantes Shuffled, Play, PictureFlow, Show in Files ni Delete.
  - Now Playing n'a pas de menu (SELECT maintenu garde les puces) : ses
    entrées vont dans la file (PLAY maintenu). Sur une piste de la file :
    Remove, Move ; pour la liste : Shuffle, Save Current Playlist,
    Pause After ; pour la piste en cours : Set Song Rating. Pas de
    View Current Playlist, Cuesheet, Bookmarks ni Pitch.
  - Épisodes : Mark Played / Unplayed passe dans le menu. Livres : même
    geste, le menu contient Chapters et Mark Finished / Unfinished.
  - Pas d'opérations sur les fichiers.
  - Add to Playlist et Save Current Playlist attendent la création de
    playlists et le clavier.
- **Replay gain** : à discuter avant de coder.
- **Défilement du texte ON/OFF** : dans Display. L'interface coupe les textes
  longs avec « ... » et ne les fait pas défiler : le défilement est à créer.
- **Création de playlists**.
- **Clavier à l'écran** : maquettes d'abord.

## Architecture

- **Supprimer les extensions ?**
- **Garder un mécanisme d'apps (jeux, etc.) ?**
- **mpegplayer**, fonctions vidéo comprises. Il coupe l'égaliseur sans
  passer par `eq_precut_apply()` : la compensation du precut resterait
  active pendant la lecture.
- **Interface vocale**.
- **iAP Auth Bypass**.

Le bootloader à nous et l'écran « Low battery » sont dans `NOTES.md`.
