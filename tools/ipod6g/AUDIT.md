# Audit du fork — 27/12

Audit en lecture seule de `fork-main` à `77673d9222` (319 commits sur la
base amont `4e9eabb14e` du 10/12). Rien n'a été modifié, compilé ni
installé pour le produire. Six lectures en parallèle : `shell.c` en trois
plages, la concurrence entre la boucle et la tâche des pochettes, les
modifications du tronc, l'outillage et la documentation.

Chaque constat est marqué **Fait** (lu dans le code) ou **[INFÉRENCE]**
(déduit, non vérifié). **Revérifié** signale ceux que j'ai relus moi-même
après le rapport qui les a trouvés ; les autres reposent sur une seule
lecture. Les numéros de ligne sont ceux de `77673d9222` et se périmeront
au premier déplacement de code.

But : garder les fonctions et les gains de performance dans la durée.
L'audit sert à décider du découpage de `shell.c`, des tests, des budgets
de performance, des ADR, de la documentation technique et des consignes
de contribution (personnes et agents).

## 1. En bref

1. **Le lancement déplacé sur la tâche des pochettes (`dd56f033fa`) a
   ouvert trois défauts**, dont deux sérieux quand un commit de la base
   est en cours. À corriger avant tout le reste (§3).
2. **`shell.c` se découpe, mais pas tel quel** : une quinzaine d'écrans
   et de sous-systèmes ont des frontières nettes ; le graphe de scène,
   `run()` et `handle()` lisent tout l'état, qui tient en ~160 variables
   de fichier et 14 drapeaux de mode sans variable unique (§4).
3. **Le fork casse ou change les autres cibles** sans garde : keymap
   partagée par 12 iPod, défauts de réglages, quickscreen, API des
   plugins. Sans importance tant que le fork ne vise que le 6G ; à
   décider avant la publication (§5).
4. **Rien ne dit « réussi » ou « raté » automatiquement** : le
   simulateur se pilote et se photographie, `frames.txt` mesure tout,
   mais aucun script ne compare à une référence (§6).
5. **La documentation est juste mais sans plan d'ensemble** : 11 renvois
   au code vérifiés, tous exacts ; il manque la carte de l'interface, la
   liste des points d'accroche dans le cœur, la recette de build et les
   consignes de contribution (§7).

## 2. Chiffres

| Mesure | Valeur |
|---|---|
| `apps/shell/shell.c` | 18 099 lignes, ~40 sections à bannière |
| `apps/shell/widgets.c` / `widgets.h` | 1 450 / 330 lignes |
| Fonctions de `shell.c` relevées (signature sur une ligne) | 622 ; 17 de plus de 100 lignes, 4 de plus de 200 |
| Les plus longues | `run` 315, `handle` 310, `fx_for` 300, `hg_step` 219, `menu_act` 190, `header_base` 169, `art_job` 155 |
| Variables de fichier dans `shell.c` | ~200, dont ~160 modifiables (comptage par motif, approximatif) |
| Appels par la table des plugins (`rb->`) | 1 213 appels, 152 fonctions distinctes |
| Tronc hors `apps/shell` et `tools/ipod6g` | 116 fichiers, +6 770 / −2 803 |
| Fichiers du cœur qui testent `HAVE_SHELL` | 13 (le plus chargé : `apps/root_menu.c`, 9 fois) |
| Tests propres au fork | aucun |
| CI dans l'arbre | aucune |
| Remote | celui de Rockbox seulement |

## 3. Défauts à corriger

Classés par gravité. Les trois premiers viennent du commit `dd56f033fa`
(« la file et le départ de la lecture se font pendant l'ouverture »).

### 3.1 Un commit de la base en cours : deux tâches lisent la file des boutons — sérieux

**Fait, revérifié.** `launch_do()` appelle `playlist_create()` et
`playlist_start()`. Le fork a mis dans les deux un
`wait_for_db_commit()` (`apps/playlist.c:2114`, appelé en 2147 et 3257)
qui, tant que `tagcache_commit_busy()`, boucle sur `splash_progress()`
et `get_action(CONTEXT_STD, HZ/5)`. Depuis `dd56f033fa` cette boucle
tourne sur la tâche des pochettes pendant que la boucle principale
continue de lire les boutons : chaque événement va à l'une ou à l'autre.

- Des appuis se perdent tant que dure le commit.
- `SYS_USB_CONNECTED`, `SYS_POWEROFF` et les événements du chargeur
  peuvent être pris par `wait_for_db_commit()`, qui les jette : pas
  d'`art_exit()`, pas d'écran USB, pas d'arrêt propre.
- Le toast d'attente est dessiné depuis la tâche des pochettes pendant
  que la boucle compose une image ; il écrase l'état de découpe de
  `widgets.c` sans le rendre (mineur, visuel).

Quand ça arrive : un commit après un ajout de musique (Auto Update est
activé), au retour d'USB, pendant « Update Library », et un morceau
lancé avant sa fin. Avant `dd56f033fa` l'attente tournait dans la
boucle, seule à lire les boutons.

Non établi : la durée d'un commit sur cette bibliothèque, donc la
largeur de la fenêtre.

### 3.2 La boucle attend le lancement sans borne — sérieux

**Fait, revérifié.** `launch_settle()` (`shell.c:13838`) attend par
`rb->sleep(1)` que le lancement en cours finisse. Il est appelé à chaque
bouton et en tête de `load_column()`. Si la tâche des pochettes est dans
`wait_for_db_commit()` (§3.1), la boucle ne dessine plus et ne lit plus
rien jusqu'à la fin du commit. Aucun abandon possible depuis la boucle.

### 3.3 Un réveil perdu retarde le lancement jusqu'à 250 ms — sérieux

**Fait, revérifié.** `art_poke()` (`shell.c:5345`) ne poste que si
`art_idle` ; `art_thread()` ne pose `art_idle` qu'après la fin de
`art_job()`. Si l'appui tombe pendant qu'`art_job()` a déjà passé
`launch_job()` et cède dans une marche de la base (`hgp_job()`,
`hx_fill_job()`), puis rend « rien à faire », la tâche s'endort
`HZ/4` (ou `HZ/10`) avec le lancement en attente.

Ce retard entre dans `sound:` mais pas dans « its pass », chronométrée à
l'intérieur de `launch_job()` : le journal ne peut pas le montrer.
Aucun des neuf départs relevés le 27/12 ne le trahit nettement
**[INFÉRENCE]** ; la fenêtre n'existe que si la tâche travaillait à
l'appui. Même défaut pour une pochette demandée par `art_get()` dans la
même fenêtre.

### 3.4 `install.sh` vise `/dev/sda` par défaut — sérieux hors de ce poste

**Fait, revérifié.** `tools/ipod6g/install.sh:8` : `DEV=${IPOD_DEV:-/dev/sda}`,
puis `udisksctl unmount -b "${DEV}1"` et `power-off -b "$DEV"`. Sur un
poste où `sda` est un autre disque, le script le démonte et le met hors
tension. Le périphérique devrait se déduire du point de montage.

### 3.5 Défauts mineurs

- **Une tuile demandée au démarrage se perd** (`hg_boot_job`,
  `shell.c:4843`) : il repasse des emplacements à « chargé » sans
  regarder si l'accueil vient de les réserver ; la case garde la tuile
  de la session d'avant. **Fait**, une lecture.
- **Une pochette peut être réécrite pendant son dessin** :
  `art_forget()` (`shell.c:4710`) et `hero_load()` (`shell.c:4527`)
  contournent la garde « utilisée à cette image ». Suppose que le dessin
  cède la main, ce qui arrive sur un glyphe absent du cache de police.
  Visuel, une image. **Fait** pour le chemin, fréquence non établie.
- **`launch.failed` et `launch.ran`** sont écrits l'un après l'autre sans
  ordre garanti (`shell.c:13811`) ; aucun drapeau partagé n'est
  `volatile`. Latent, rien d'observable aujourd'hui **[INFÉRENCE]**.
- **Écritures non vérifiées** : `pl_order_write` (`shell.c:2646`),
  `pl_order_add` (2665), `idx_put` (3885). **Fait**, une lecture.
- **`at_slot()`** (`shell.c:2509`) boucle sans fin si la table est
  pleine ; protégé seulement parce qu'`at_add` refuse avant
  **[INFÉRENCE]**.
- **Un curseur de réglage en cours d'édition** n'est enregistré qu'à sa
  fermeture ; un branchement USB pendant l'édition perd la valeur
  **[INFÉRENCE]**.
- **`shell.h:27` promet un retour `GO_TO_*`** ; `shell_screen()` est un
  `for (;;)` qui ne rend jamais la main. **Fait, revérifié.**
- **`HOME_BELL` vaut `false`** (`shell.c:101`) : `home_indent` et sa
  table sont morts. **Fait**, une lecture.

### 3.6 Vérifié sans défaut

Utile pour ne pas y revenir : le modèle « coopératif, un seul cœur »
est exact (`firmware/kernel/thread.c`), le shell n'enregistre aucune
tâche de tick ni rappel ; les listes ne sont jamais réécrites sous un
lancement (`launch_settle()` en tête de `load_column()`) ;
`art_exit()` précède bien `write_log()` au branchement USB ; la pile de
la tâche des pochettes (16 Ko) est le double de celle où tournait le
lancement (8 Ko), pour ~2 Ko de locaux sur ce chemin — pas de
débordement à craindre, sans mesure de remplissage pour le confirmer ;
aucune allocation par image dans le dessin.

## 4. Structure de `shell.c`

### 4.1 Comment l'interface tient dans Rockbox

**Fait.** Elle est compilée dans le cœur (`apps/SOURCES:36-37`, sous
`HAVE_SHELL` défini par `firmware/export/config/ipod6g.h`), mais
appelle le cœur par la table des plugins (`rb = plugin_get_api()`),
héritage de sa vie de plugin. Une partie des appels passe pourtant en
direct (`dsp_*`, `playlist_delete/move/randomise`, `tagcache_update`,
`lang_core_load`…) : deux conventions coexistent, sans règle écrite.

Elle remplace le menu racine, l'écran Système et le WPS
(`apps/root_menu.c`), détourne les messages du cœur en toasts
(`apps/gui/splash.c`), redessine l'écran USB (`apps/gui/usb_screen.c`),
l'arrêt et la demande de redémarrage (`apps/misc.c`). Le WPS, les
navigateurs de fichiers, de base et de plugins restent compilés et
inatteignables **[INFÉRENCE]**.

### 4.2 Carte

| Sous-système | Lignes | Se détache ? |
|---|---|---|
| Jetons et constantes | 57–152 | à mettre en tête de tout découpage |
| Mesure : images, gels, journal `frames.txt` | 164–702 | presque, mais ses compteurs sont écrits depuis la logique (§4.4) |
| Données : `item`, `column`, arènes, `cols[]`, `depth` | 703–784 | socle, à exposer par un en-tête interne |
| Menus contextuels, accueil (types et tables) | 785–1038 | avec leurs écrans |
| Genres, `load_tags` | 1039–1317 | `genre_*` oui ; `load_tags` avec les listes |
| Podcasts, livres | 1318–2243 | ensemble (`fwalk`, `ep_read` partagés) |
| Playlists, lignes cochées, Add Tracks, Recent, `load_column` | 2244–3397 | en bloc seulement (`db_pass`, `pl_hs` partagés) |
| Pochettes : index, décodage, caches, tâche, réveil du disque | 3518–5792 | **oui**, le plus gros morceau autonome (~2 270 lignes), contre une quinzaine de symboles dans chaque sens |
| Mise en page par niveau, en-têtes | 5793–6213 | oui, arithmétique sans écriture d'état |
| Graphe de scène, transitions (`fx_for`) | 6213–7132 | **non tel quel** : il lit tout l'état |
| File « Up next » | 7132–7248 | avec Now Playing |
| Dessin : lignes, menus, barre d'état, toasts | 7248–8344 | oui, frontière large |
| Now Playing, écrans rapides | 8344–8949 | oui, frontière large ; la luminosité seule se détache |
| Accueil, grille de pochettes (`hg_*`) | 8949–9661 | la grille oui (~15 variables privées) |
| Time & Date, Storage, Track Info, Legal Notices, clavier | 9661–11356 | **oui, coupes les plus nettes** : `*_enter/handle/draw`, état privé |
| Fabrication des playlists, déplacement de lignes | 11356–12122 | oui |
| Égaliseur, effets, panneaux de réglages | 12123–12560, 13158–13439 | oui |
| Image complète (`draw_frame`), navigation, en-têtes | 12561–13157 | avec le graphe de scène |
| Lus/non lus, suivi de lecture, lancement (`launch_*`) | 13440–14069 | après clarification de l'état du lancement |
| Langues | 14070–14300 | oui |
| `enter`, menus (`menu_open`, `menu_act`), file, `panel_select` | 14301–15450 | avec l'entrée |
| Accueil (actions), volume, recherche dans la piste | 15451–15823 | — |
| Entrée (`handle`), mise en route, `run` | 15897–17117 | le noyau, reste en dernier |
| Écran USB, redémarrage, charge, messages, `shell_screen` | 17118–18099 | oui (points d'entrée de `shell.h`) |

### 4.3 Ce qui bloque un découpage propre

1. **L'état d'écran n'a pas de variable.** L'écran courant est la
   combinaison de 14 drapeaux (`home_on`, `np_open`, `q_open`,
   `qs_open`, `qm_open`, `editing`, `view`, `section`, `addt.on`,
   `psel.on`, `lift.c`, `seek_on`, `np_quick`, `rate_edit`) que
   `handle()` démêle par cascade de `if` (`shell.c:15933–16243`).
   **Fait.** C'est la machine à états la plus risquée du fichier.
2. **L'état du lancement** tient en une énumération et cinq booléens ou
   instants (`kind/ran/sent/busy/failed/one`) répartis sur sept
   fonctions et la fin de `run()`. §3.1 à §3.3 en sont la conséquence.
   Le parcours des panneaux (`sw`, `shell.c:16375`) a, lui, une
   énumération de phases explicite : le modèle existe dans le fichier.
3. **`run()`** (315 lignes) fait 18 choses par passe dans un ordre que
   seuls des commentaires tiennent : `launch_run()` avant `handle()`,
   les veilleurs seulement si rien ne bouge, `resume_find()` après le
   dessin, `anim` calculé deux fois pour deux usages. **Fait.**
4. **~30 variables du graphe de scène** (`sc_a/sc_b`, `tkind`, `view`,
   `launch`, `pend_*`, `qcol`…) sont lues partout. Sans les réunir dans
   une structure, chaque fichier extrait naîtra avec des dizaines
   d'`extern`.
5. **Tampons partagés** `tcs_buf`, `fn_buf`, `sub_buf`, `uniqbuf`
   (`shell.c:1027`) réutilisés par presque tous les chargeurs ; un
   commentaire (3284) reconnaît déjà un piège d'écrasement.

### 4.4 La mesure est tissée dans la logique

**Fait.** Les compteurs sont écrits depuis les chargeurs, le décodage et
le dessin (`loadstats[]`, `fw_full`, `ast`/`hst`, `art_decoding`,
`text_*_us`). Et `snd_req` n'est pas qu'un chronomètre : `art_can()` et
`art_job()` s'en servent pour retenir le décodage jusqu'au premier son.
Un simple fichier séparé ne suffit pas ; il faut un petit module de
compteurs, et sortir cette garde de la mesure.

### 4.5 Redites

**Fait**, une lecture chacune.

- Sept chargeurs de listes au même squelette (`load_shows`,
  `load_episodes`, `load_books`, `load_chapters`, `load_recent`,
  `load_pltracks`, `load_tags`) : environ 300 lignes communes.
- « Relire la colonne et retrouver la ligne » : dans `recent_sync`
  (3098) et recopié en 11407, 11433 et 13472.
- Marque d'un épisode posée par le même bloc dans `ep_set`,
  `book_mark`, `show_mark` ; `pod_watch` et `book_watch` presque
  identiques ; `sw_pod_one`, `sw_book_one`, `sw_left_one` de même.
- Trois retours à la ligne (`wrap2`, `hp_title`, `legal_wrap`), trois
  « pochette ou repli » (`draw_thumb`, `draw_pod`, `draw_book`), six
  formateurs de durée ou de taille.
- Titre et sous-titre de vue recopiés dans l'horloge, le stockage, les
  infos et les mentions légales.
- Reprise d'un cache incohérent écrite trois fois (`art_open`,
  `hx_open`, `hx_store`).
- Des dessins contournent `widgets.c` : `fill_tone` copie `veil`,
  `kb_arcs` refait les anneaux de `w_ring`, `draw_statusbar` appelle
  `rb->lcd_*` directement, `draw_hpanel` arrondit à la main.

### 4.6 Jetons de design

**Fait.** Les couleurs sont déjà toutes dans `widgets.c`, les métriques
par thème dans `theme_metrics` (`met->`), et un bloc de jetons existe en
`shell.c:101–148`, souvent nommé comme dans Penpot. Le reste est
éparpillé : une quinzaine de `#define` par écran (horloge, clavier,
grille, infos), des couleurs hors palette (`hg_pal`, `stor_colors`,
`tone_of`), et des décalages en clair dans le dessin de Now Playing.
Un en-tête unique est faisable pour les durées, rayons et espacements
globaux ; les métriques par thème doivent rester des tables.

### 4.7 Logique pure, testable sur l'ordinateur une fois extraite

Par ordre d'intérêt pour l'utilisateur :

- **Playlists** : `pl_scan`, `pl_rewrite`, `pl_copy`, `pl_resolve`,
  `pl_pretty`, `pl_name_ok`, doublons de `pl_append`, `lift_step`,
  `lift_drop` — une erreur ici perd ou abîme une playlist.
- **Genres et tri** : `genre_atom`, `genre_same`, `genres_merge`,
  `nat_cmp`, les comparateurs de `qsort`.
- **Clés et index des pochettes** : `name_key`, `album_key`,
  `track_key`, `idx_find/set/drop`, `slot_victim`, `db_match`.
- **Transitions** : `fx_for` (une table de données écrite en code),
  `node_blend`, et dans `widgets.c` `tw_*`, `env_*`, `ease`.
- **Mise en page** : `slot`, `slot_top`, `grid_focus`, `hdr_*`,
  `wrap2`, `fit_len`.
- **Divers** : `eq_custom_get/put`, `lv_current/set`, gain de recherche
  (`seek_wheel`, `seek_wind`), `clk_*`, `legal_read`, `box_scale`,
  `scale_cover`, `boot_status`.

La plupart passent par `rb->` pour `snprintf` ou `memcpy` : il faudra
soit une table `rb` factice, soit les en détacher.

## 5. Modifications du tronc

### 5.1 Inventaire

| Zone | +/− | Nature |
|---|---|---|
| tagcache (`apps/tagcache.c/.h`, dircache) | +1 131 / −319 | chemins et index en mémoire, commit non destructif, parcours incrémental ; amont + mesure + fork |
| Réglages, langues | +467 / −88 | 9 réglages `shell_*`, clés retirées, **défauts amont changés** |
| Podcasts (`apps/podcasts.c`) | +703 | écran de l'interface d'origine, hors shell |
| Décodeur PNG (`apps/recorder/png_load.c`) | +630 | pochettes ; proposable en amont |
| Panneau de réglages hors shell (`gui/panel.c`, `settings_panel.c`, `list.c`) | +610 / −14 | **jamais compilé par le fork** (`#ifndef HAVE_SHELL`) |
| Banc de rendu (`plugins/render_bench.c`) | +534 | mesure |
| Simulateur (`ctrl-sdl.c`, `sim_tasks.c`) | +280 | pilotage sans fenêtre |
| Quickscreen, WPS, menus, actions, keymap | ≈ +700 / −1 050 | interface d'avant le shell |
| Shortcuts | −907 | fonction retirée |
| LCD 6G, DMA | +151 / −9 | double tampon, sommeil pendant l'envoi ; amont + mesure |
| Panic, noyau, USB, ATA, batterie, molette, télécommande, `file.c`, `font.c` | ≈ +500 | correctifs amont pour la plupart, mesure mêlée |
| DSP, Opus, étiquettes | +200 / −100 | amont |
| Codec audio CS42L55 | +78 / −9 | vrai mute (amont) + plage à −80 dB (fork) |

### 5.2 Correctifs à proposer en amont

Seize groupes séparables, du plus simple au plus lourd : `file.c`
(transfert servi par le cache pris pour une fin de fichier),
`usb_core` (priorité à `usb_init`), `font_load_ex` (descripteur
perdu), molette, table de charge, télécommande à un bouton, série DSP
(3 changements liés), Opus, panic lisible, `thread_exit` qui nomme les
attendants, série LCD (2), attente ATA, série tagcache (~20 commits
liés, à faire précéder des deux fonctions de dircache), mute du
CS42L55, genres multiples, PNG.

Écarts avec la liste de `BACKLOG.md` (« Correctifs à proposer en
amont ») : `font_load_ex`, le panic lisible, `thread_exit` et le PNG
n'y sont pas ; `9f40eed` et `acf53ce` y sont dits « déjà atomiques »
alors qu'ils touchent `tagcache.c` et dépendent de la série tagcache.
**Fait** (`git show --stat`).

Partout, la mesure (`tc_stat.*`, `lcd_timing`, `ata_command_stats`,
anneau USB) est mêlée aux correctifs et devra en être séparée.

### 5.3 Ce que le fork change pour les autres cibles

**Fait**, par lecture des gardes ; aucune autre cible n'a été compilée.

- **`apps/keymaps/keymap-ipod.c` est partagé par 12 iPod** et réécrit
  pour le 6G : sur les autres, le navigateur depuis le WPS, le
  marquage A-B, l'arrêt par appui long et le défilement horizontal ne
  sont plus atteignables.
- **Défauts changés pour toutes les cibles** (`settings_list.c`) :
  reprise automatique, `runtimedb`, `timestretch`, clic matériel,
  anti-écrêtage ReplayGain passent à « activé ».
- **Débrancher le casque met toujours en pause** ; annuler un réglage
  le valide (`option_select.c`) ; « single mode » remplacé par « Pause
  After » non persistant ; jetons de thème `%Q*` vides.
- **`apps/gui/quickscreen.c:192`** lit `global_settings.brightness` sans
  garde : une cible avec quickscreen et sans réglage de luminosité ne
  compile plus **[INFÉRENCE]** (revérifié pour l'absence de garde).
- **API des plugins** : `PLUGIN_API_VERSION` 287 → 294, et `fsync`
  inséré au milieu de la table (`apps/plugin.h:511`) contre la consigne
  du fichier ; actions ajoutées avant `LAST_ACTION_PLACEHOLDER`.
  **Revérifié.**
- **Mesure compilée partout** : anneau de 96 entrées dans
  `firmware/usb.c`, 8 Ko statiques dans `tagcache.c`.
- **Sécurité des données selon une macro** : sous `HAVE_SHELL` la base
  est reconstruite sans demander, sans le shell le dialogue reste
  (`apps/tagcache.c`).

### 5.4 Risque à chaque reprise de l'amont

Conflits manuels quasi certains dans `apps/tagcache.c` (un sixième du
fichier réécrit), `root_menu.c`, `quickscreen.c` (réécrit), `onplay.c`,
`menu.c`, `settings_list.c`, `lang/english.lang` (+366). Le format
binaire de la base n'a pas changé de version ; `database_changelog.txt`
si, et le sens de l'artiste canonique aussi (albumartist d'abord) : une
base existante garde les anciennes valeurs jusqu'à sa reconstruction.
La compatibilité d'une base du fork avec un Rockbox d'origine n'a pas
été essayée.

### 5.5 Restes

**Fait**, une lecture : bloc vide dans `apps/plugins/SOURCES:198`
(vestige du plugin prototype) ; ~530 lignes de `gui/panel.c`,
`settings_panel.c` et `list.c` que le fork ne compile jamais ;
`F_BANFROMQS` sans effet sur une dizaine de réglages ; macro
`IF_TCRCDC` morte ; `LANG_HEADPHONE_UNPLUG_RESUME` vidé mais gardé ;
le test des chemins de reprise écrit deux fois (`misc.c`,
`playback.c`) ; `.gitignore` cite `firmware/test/buflib`, absent de
l'arbre ; `install.sh` nettoie encore `metro_proto.*`.

## 6. Outillage et tests

### 6.1 Ce qui existe

- **`sim.sh`** : simulateur sans fenêtre piloté par une fifo (`key`,
  `down`, `up`, `delay`, `quit`), captures PNG. Portable, tout se
  surcharge par l'environnement.
- **`install.sh`** : attend l'iPod, installe, vérifie par `cmp`,
  archive le `.elf`, éjecte. Voir §3.4.
- **`boot_art.py`, `toast_art.py`** : régénèrent `boot_art.h` et
  `toast_art.h` depuis des sources du dépôt (Inkscape et ImageMagick).
- **`theme_fonts.py`** : ne produit qu'Archivo et Fredoka, depuis des
  fontes à télécharger. Les neuf `RedHatDisplay-*.fnt` du thème Plat ne
  sont régénérés par aucun script du dépôt. **Revérifié.**
- **`frames.txt`** : écrit par `write_log()` au branchement USB,
  `O_TRUNC`. Le tableau des sessions a des colonnes fixes ; gels,
  images en retard, pochettes et base sont en prose à champs
  conditionnels. Ni version de format ni horodatage.
- **Dans l'amont** : `tools/database/` compile le code de tagcache pour
  l'ordinateur (`-DDBTOOL`) — un point d'appui direct pour tester la
  série tagcache hors appareil. Pas de `tools/unit_tests`, pas de
  `firmware/test`.

### 6.2 Ce qui manque

- **Aucun verdict automatique.** Ni comparaison de captures, ni lecture
  de `frames.txt` contre des seuils, ni assertion sur l'état. La fifo
  ne sait qu'injecter : elle ne lit ni l'écran courant ni une variable.
- **Le simulateur ne ressemble pas à l'appareil là où ça compte** :
  sans priorités (`art_urgent()` compilé à vide), sans réveil du disque,
  sans attente DMA, et une lecture de moins de 512 octets n'y cède
  jamais la main. Il ne peut pas montrer les défauts qui supposent une
  cession en plein dessin ; il montre §3.3 et la tuile perdue de §3.5.
  Tout ce qui dépend des priorités ne se teste que sur l'iPod.
- **La recette de build n'est écrite nulle part en entier** :
  `AGENTS.md` donne les commandes `make` mais pas l'appel à
  `tools/configure`, ni comment obtenir la chaîne `~/rbdev`, et dit que
  les deux dossiers de build ont été retouchés à la main.
- **Rien ne mesure le remplissage de la pile** de la tâche des
  pochettes, ni la fréquence des glyphes absents du cache pendant le
  dessin.

## 7. Documentation

### 7.1 État

| Fichier | Rôle | Constat |
|---|---|---|
| `AGENTS.md` | consignes aux agents, builds, cycle | seul endroit où le build est décrit ; redit `sim.sh` et `install.sh` en prose |
| `CHANGES.md` | journal, ~80 entrées au format fixe | exact ; les décisions durables y sont noyées |
| `BACKLOG.md` | reste à faire | exact ; tient aussi des décisions et des relevés datés |
| `DESIGN.md` | règles d'interface | court, à jour |
| `NOTES.md` | mesures et pistes | court |

Onze renvois au code pris au hasard dans ces fichiers sont exacts.

Écarts relevés :

- **Sujets de commit** : `AGENTS.md:14` et `:110` demandent des sujets
  en anglais ; ceux du 26 et du 27/12 au moins sont en français (les
  miens compris). La règle ou la pratique est à corriger.
- **En-tête de `frames.txt`** : imprime « Red Hat Display » quel que
  soit le thème (`shell.c:588`) ; le commentaire de tête (`shell.c:56`)
  ne connaît que le thème Plat.
- **Droits d'auteur** : les fichiers de `apps/shell/` portent
  « Copyright (C) 2026 » sans nom ; les scripts de `tools/ipod6g/`
  n'ont pas d'en-tête de licence (Rockbox est en GPLv2+).

### 7.2 Décisions qui contraignent encore le code : candidats ADR

Avec la ligne de leur entrée dans `CHANGES.md`.

1. L'interface vit dans le cœur sous `HAVE_SHELL`, remplace le menu et
   le WPS (2792)
2. La molette poste le compte réel de crans (15)
3. Pochettes rangées par album et artiste (236)
4. Processeur endormi pendant l'envoi de l'image (260)
5. Le décodage audio ne bloque pas l'interface (279)
6. L'interface hors de la priorité du codec (306)
7. Le DSP rend la main toutes les 3 ms (324)
8. Le mode faible latence ne prive plus l'interface (339)
9. Processeur rapide pendant les animations (346)
10. Pochettes décodées seulement écran immobile (359)
11. Double tampon : l'image suivante se prépare pendant l'envoi (385)
12. Défilement de lecture cadencé à l'affichage (440)
13. Pas de commit de la base s'il n'y a rien à ajouter (446)
14. Texte des mentions légales hors du firmware (458)
15. Un fichier de la base illisible n'est pas absent (512)
16. Commit au démarrage rejoué sans dialogue (558, 2231)
17. Débrancher le casque met toujours en pause (2817)
18. Pause After remplace « single » (2819)
19. Reprise automatique par défaut pour livres et podcasts (2821)
20. `frames.txt` écrit au branchement USB, instrument de référence (2823)

À ajouter, décidées depuis et absentes de cette liste : le lancement
sur la tâche des pochettes ; `recent_sync()` réservé à la boucle ; un
chargement en mémoire interrompu n'est pas un échec ; le simulateur
piloté par fifo plutôt que par conteneur ; les deux règles de
`DESIGN.md` (peu de réglages, confirmer ce qui ne se défait pas).

### 7.3 Ce qu'une documentation technique et des consignes de contribution demandent et qui n'existe pas

- La carte des sous-systèmes (§4.2) et le déroulé d'une passe de
  `run()`.
- Le contrat entre le cœur et l'interface : les points d'entrée de
  `shell.h` et les 13 fichiers du cœur qui testent `HAVE_SHELL`.
- Le modèle d'exécution : deux tâches, coopératif, priorités 16 et 20,
  où le code cède la main, ce qui a le droit de tourner sur la tâche
  des pochettes et ce qui ne l'a pas (§3.1 est exactement une règle
  non écrite enfreinte).
- La règle d'appel du cœur : `rb->` ou direct.
- La recette de build complète, chaîne ARM comprise, et la
  régénération des images et des polices.
- Le format de `frames.txt` et la façon de lire un relevé.
- Les consignes : langue des sujets de commit, « ne committer que ses
  fichiers », cycle « à confirmer sur l'appareil », ce que le
  simulateur prouve et ne prouve pas.

## 8. Ce qui est sain

- Le code de l'interface ne fait aucune allocation par image et n'a
  laissé aucune trace de débogage dans le code de l'appareil.
- Les commentaires sont denses et à jour : une seule contradiction
  franche trouvée sur 18 000 lignes (`shell.h:27`).
- Les sections à bannière donnent déjà le plan du découpage.
- `widgets.c` a extrait primitives, texte, interpolations et palette ;
  les couleurs y sont toutes.
- Les accès concurrents à la base depuis deux tâches ont déjà été
  revus et corrigés par le fork.
- Les images générées se régénèrent depuis le dépôt (hors polices du
  thème Plat).
- Le journal et le backlog sont tenus et exacts.

## 9. Ordre de travail proposé

1. **Corriger §3.1 à §3.3** (régression du lancement) et §3.4
   (`install.sh`).
2. **Pousser le fork** sur son remote privé.
3. **Budgets de performance** : donner à `frames.txt` une version de
   format et des lignes à clés pour ce qui est aujourd'hui en prose ;
   un fichier de seuils ; un script qui rend un verdict sur un relevé.
4. **Scénarios au simulateur** avec captures de référence et verdict,
   en sachant ce qu'il ne voit pas (§6.2).
5. **Écrire la documentation technique et les consignes** à partir de
   §4, §7.3 et des ADR de §7.2 — avant le découpage, pour qu'il ait une
   cible.
6. **Préparer le découpage** : énumération de l'écran courant,
   énumération de l'état du lancement, structure d'état de l'interface,
   module de compteurs.
7. **Découper** dans cet ordre : écrans autonomes (horloge, stockage,
   infos, mentions légales, clavier, langues, égaliseur, USB et
   charge), pochettes, grille de l'accueil, mise en page, listes et
   chargeurs, Now Playing ; le graphe de scène, `handle()` et `run()`
   en dernier.
8. **Tests sur l'ordinateur** de la logique pure au fil du découpage
   (§4.7), playlists d'abord.
9. **Tronc** : séparer la mesure des correctifs, corriger la liste de
   `BACKLOG.md`, puis proposer en amont dans l'ordre de §5.2.

## 10. Décisions à prendre

- **Les autres cibles** (§5.3) : le fork les abandonne-t-il
  ouvertement, ou les changements génériques doivent-ils passer sous
  `HAVE_SHELL` avant la publication ?
- **Le code d'origine devenu inatteignable** (WPS, navigateurs, panneau
  de réglages hors shell, écran podcasts d'origine) : le garder
  compilé, le retirer du build, ou le supprimer ?
- **`rb->` ou appels directs** : une seule convention, laquelle ?
- **Langue des sujets de commit** : anglais comme l'écrit `AGENTS.md`,
  ou français comme la pratique récente ?
- **Nom et licence** sur les fichiers du fork avant publication.
- **Polices du thème Plat** : script de régénération, ou fichiers
  `.fnt` assumés comme sources ?

## 11. Non établi

- Aucune autre cible n'a été compilée : §5.3 vient de la lecture des
  gardes.
- Durée d'un commit de la base sur cette bibliothèque (largeur de la
  fenêtre de §3.1 et §3.2).
- Fréquence des glyphes absents du cache pendant le dessin (dont
  dépendent deux défauts mineurs de §3.5).
- Remplissage réel de la pile de la tâche des pochettes.
- Les chemins d'appel de `splash()` dans le cœur n'ont pas tous été
  tracés : une autre tâche que celle des pochettes pourrait y passer.
- `widgets.c` a été lu en entier pour la structure, pas pour la
  concurrence.
- Les comptages de §2 sont faits par motif et approximatifs.
- Les constats non marqués « revérifié » reposent sur une seule
  lecture.
