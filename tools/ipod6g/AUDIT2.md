# Audit ciblé — 28/12, après le découpage

Suite de [AUDIT.md](AUDIT.md) (27/12), sur ce que ses outils ne
disaient pas : ce que l'interface a rendu inatteignable dans le cœur,
`rb->` ou appels directs, les API à extraire de `shell.c`, l'état des
redites. Fait sur `fork-main` à `5e65cf6605` plus la correction d'Up
next en attente de confirmation.

Deux sources. **Mesuré** : `tools/ipod6g/reach.py` refait le ramassage
de l'éditeur de liens sur un build iPod à une section par fonction
(`build-reach`), puis coupe des références et dit ce qui reste
inatteignable ; son graphe retrouve exactement les 7 007 sections que
l'éditeur de liens a gardées, sans quoi il le dirait. `deps.py` donne
les chiffres des modules. **Lu** : trois lectures en parallèle (cœur
sous `HAVE_SHELL`, conventions d'appel, redites) ; **Revérifié** marque
ce que j'ai relu moi-même, les autres constats reposent sur une
lecture. **[INFÉRENCE]** : déduit, non vérifié.

## 1. En bref

1. **`shell_screen()` ne rend jamais la main**, donc aucun écran du
   cœur ne peut plus s'ouvrir, aucun plugin se lancer. Ce code est
   pourtant presque tout lié : l'éditeur de liens n'en retire rien,
   parce qu'une poignée de références le retiennent (§2).
2. **Le couper retire au moins 102 Ko de code sur 853 (12 %)**, en
   cinq coupes nommées et mesurées une à une. Les 172 plugins sont la
   moitié de l'installation : 10 Mo sur 20,4 (§2).
3. **`rb->` : passer aux appels directs.** La table n'a plus qu'un
   lecteur, 28 fonctions du cœur ne peuvent déjà pas passer par elle,
   et `rb` est le symbole le plus partagé de l'interface (§3).
4. **`shell.c` n'est pas un socle, c'est sept modules encore
   collés.** 3 de ses 149 exports servent à huit modules ou plus ; 76
   ne servent qu'à un seul, dont 41 à `input.c` (§4).
5. **Les sept redites du 27/12 sont toutes encore là**, déplacées
   telles quelles. Trois se fusionnent par un paramètre (§5).
6. **Les scénarios tournent dans une configuration que l'appareil
   n'a pas** : sans copie de la base en RAM, qui est le défaut d'une
   installation neuve (§6).

## 2. Ce que l'interface a rendu inatteignable

### 2.1 À l'exécution

**Revérifié.** `shell_screen()` est une boucle sans sortie
(`apps/shell/shell.c`, `for (;;)` sans `return`), et aucun fichier de
`apps/shell/` ne nomme un code `GO_TO_*`. Les deux seuls appels
(`apps/root_menu.c`, `root_menu()` et `shellnp()`) ne reviennent donc
pas : **tous les bras de la boucle de `root_menu()` sont morts**, et
avec eux la table `items[]`.

**Fait, une lecture.** Par ces bras passaient : l'écran de lecture
(`gui_wps_show`), les navigateurs de fichiers, de la base et de
plugins, les menus (`do_menu`), les menus contextuels (`onplay`), les
signets, les raccourcis, le visualiseur de playlists, la radio,
l'enregistrement. Tous les sites qui appellent `plugin_load` sont
derrière eux : **aucun plugin ne peut être lancé.**

Restent vivants sans écran, par ce qu'ils enregistrent au démarrage :
les rappels de `tagtree_init` (`tagtree_buffer_event`,
`tagtree_track_finish_event`), ceux de `root_menu_setup_screens`, le
gestionnaire de zones d'affichage et la barre d'état à skin
(`viewportmanager_init`, `sb_skin_init`), le fil qui résout les
références des playlists.

### 2.2 À l'édition de liens

**Mesuré.** Le build iPod n'a pas `-ffunction-sections` : une fonction
morte dans un fichier vivant reste. Avec une section par fonction,
l'éditeur de liens retire déjà 19,7 Ko sans rien changer d'autre
(`size` : 1 427 160 → 1 407 412).

Puis, coupe après coupe (octets, `reach.py`) :

| | code | constantes | données | bss |
|---|---|---|---|---|
| tel que lié | 853 188 | 557 411 | 33 538 | 6 768 679 |
| les entrées de la table des plugins dont l'interface ne se sert pas | −12 040 | −154 | −4 | −20 |
| les bras morts de `root_menu()` et sa table | −19 572 | −2 356 | −384 | −1 589 |
| les entrées des écrans du cœur (13 fonctions) | −44 860 | −3 336 | −368 | −6 981 |
| les skins et la barre d'état à skin | −19 656 | −3 969 | −76 | −202 |
| le navigateur de la base (`tagtree_init`, `tagtree_mark_played`) | −5 804 | −1 110 | −12 | −154 |
| **reste** | **751 256** | **546 486** | **32 694** | **6 759 733** |

Soit **−101 932 octets de code (12 %)**. C'est un plancher : les
coupes sont celles que j'ai nommées, pas toutes celles qui existent.

Les 13 entrées : `rockbox_browse`, `onplay`, `get_hotkey`,
`open_plugin_browse`, `do_menu`, `kbd_input`, `plugin_load`,
`tagtree_enter`, `tagtree_load`, `playlist_viewer_ex`,
`bookmark_load_menu`, `simplelist_show_list`, `gui_synclist_init`.
`gui_wps_show` et `debug_menu` partent déjà avec les bras morts.

### 2.3 Ce qui retient ce code

**Mesuré** (`reach.py why`). Les bras de `root_menu()` coupés, le
vieux code tient encore par ces références :

| Ancre | Ce qu'elle retient |
|---|---|
| La table des réglages (`settings_list.c`) : le rappel de `start_in` → `open_plugin_browse` → `rockbox_browse` → `dirbrowse` → `onplay` | navigateur de fichiers, menus contextuels, visualiseur de playlists, opérations sur fichiers |
| La même table : les réglages de touche rapide → `get_hotkey` → `hotkey_items` | `onplay`, signets, catalogue de playlists, `plugin_load` |
| `main()` → `tagtree_init`, `sb_skin_init`, `filetype_init` | navigateur de la base (13 Ko, 67 Ko de bss), barre d'état à skin, types de fichiers |
| Le gestionnaire de zones (`viewportmanager_theme_undo` → `sb_skin_update` → `skin_update`) | moteur de skins (33 Ko), jetons du WPS, crête-mètre, barre d'état |
| `default_event_handler_ex` (`misc.c`) → `bookmark_autobookmark`, `playlist_resume` → oui/non | signets, `yesno` |
| Le fil audio → `audio_recording_handler` | enregistrement (7,3 Ko) |
| La table des plugins (`rb->`) | 12 Ko de fonctions dont l'interface ne se sert pas |

Le décodeur JPEG et PNG (`recorder/jpeg_load.c`, `png_load.c`) sert
aux pochettes : vivant. La voix (`talk.c`, 8,4 Ko) n'est atteinte que
par `talk_init` au changement de langue.

### 2.4 Les plugins

**Mesuré.** 172 fichiers `.rock` dans `rockbox.zip`, 9 993 348 octets
sur 20 435 694 décompressés : **49 % de l'installation**, et l'essentiel
du temps d'un build complet (un changement d'en-tête du cœur les
recompile tous : 3 min 27 s constatées après une ligne ajoutée à
`playlist.h`, contre moins de 10 s quand seule l'interface change).
Les codecs (`.codec`) sont à part et servent.

### 2.5 Ce que je conseille

Appliquer la décision 3 (« le code inatteignable sort du build, il
n'est pas effacé »), dans cet ordre, chaque coupe chiffrée avant par
`reach.py without` et vérifiée après par `check.sh` :

1. **Les plugins hors du build de l'iPod 6G.** Le gain le plus gros
   pour le moins de risque : rien ne peut les lancer.
2. **`root_menu()` sous `HAVE_SHELL`** : n'y laisser que l'appel de
   l'interface. Les bras et `items[]` sortent (−19,6 Ko).
3. **Les deux ancres de la table des réglages** (`start_in`, les
   touches rapides) sous `#ifndef HAVE_SHELL`, puis les fichiers
   qu'elles libèrent hors de `SOURCES`.
4. **La barre d'état à skin** : établir d'abord ce qu'elle fait à
   l'écran sous l'interface (§8), puis la couper.
5. **`-ffunction-sections -fdata-sections`** pour le build de l'iPod :
   19,7 Ko rendus sans toucher au code. *[INFÉRENCE] sans risque : le
   script de l'éditeur de liens garde déjà ce qu'il doit (`KEEP`), et
   `build-reach` se lie ; il n'a pas tourné sur l'appareil.*

## 3. `rb->` ou appels directs

**Mesuré, sauf mention.**

| | |
|---|---|
| Membres distincts de la table utilisés | 157 (152 le 27/12) |
| Usages de `rb->` | 1 286 dans 25 modules |
| Les plus fréquents | `strlcpy` 117, `snprintf` 106, `global_settings` 65, `fdprintf` 65, `memset` 49 |
| Fonctions du cœur appelées en direct *(lu)* | 32, dans 10 modules |
| dont absentes de la table *(lu)* | 28 : `playlist_move`, `tagcache_commit_busy`, `storage_disk_is_active`, les `dsp_*`… |
| Modules qui n'utilisent que `rb->` *(lu)* | 15 sur 25 |
| Appelée des deux façons *(revérifié)* | `tagcache_find_index` : direct dans `shell.c`, par `rb->` dans `playlists.c` et `queue.c` |
| Lecteurs de la table *(revérifié)* | les plugins et l'interface (`plugin_get_api()`, appelé de `shell.c` seulement) |
| Commits du fork qui touchent `apps/plugin.h` | 9 |
| Ce que la table retient et dont l'interface ne se sert pas | 12 Ko |
| Modules qui ne dépendent de `shell.c` que pour `rb` | 2 (`widgets.c`, `grid.c`) |

**Je conseille les appels directs**, pour quatre raisons :

- **La table est un artefact du chargeur de plugins**, et l'interface
  n'est pas un plugin. Une fois les plugins hors du build (§2.5), elle
  n'a plus qu'un lecteur.
- **La convention unique est déjà perdue** : 28 fonctions ne peuvent
  pas passer par la table, dix modules mélangent. L'autre sens
  (tout par `rb->`) demande 28 membres de plus dans `plugin.h`, le
  fichier du cœur que l'amont modifie le plus souvent.
- **`rb` est le symbole le plus partagé de l'interface** (24 modules).
  Sans lui, `widgets.c` ne dépend plus de rien dans l'interface.
- **L'éditeur de liens voit enfin ce qui sert** : c'est ce qui manque
  pour sortir le reste du build.

Le coût : 1 286 remplacements mécaniques, à faire en une vague et par
script (le nom du membre est celui de la fonction, sauf exceptions à
lire dans l'initialiseur de `plugin.c`), et `fake.c` réécrit. Les
tests hôte n'y perdent rien : `fake.c` définit déjà des fonctions du
cœur sous leur nom (`open`, `read`, `playlist_track_cached`,
`disk_up`) ; la table disparaît, la quarantaine de fonctions qu'elle
remplit deviennent des définitions, et celles de la libc viennent de
l'hôte.

## 4. Les API à extraire

### 4.1 `shell.c` n'est pas un socle

**Mesuré** (`deps.py`). `shell.c` exporte 149 symboles, 144 servent à
un autre module :

| Utilisé par | Symboles |
|---|---|
| 24 modules | `rb` |
| 15 | `ui` |
| 9 | `cols` |
| 4 à 7 | 14 (`depth`, `menu_long`, `arena_items`, `arena_str`, `hcol`, `lift`…) |
| 2 ou 3 | 51 |
| **1 seul** | **76**, dont 41 pour `input.c`, 9 pour `stats.c`, 7 pour `rows.c`, 6 pour `art.c` |

Le socle tient donc en une dizaine de symboles : l'état de l'écran
(`ui`), le chemin (`cols`, `depth`), les arènes. Le reste de ce que
`shell.c` exporte, ce sont des morceaux de fonctions restés du mauvais
côté d'une coupe. Par les noms, sept ensembles :

| Ensemble | Symboles (exemples) | Va dans |
|---|---|---|
| Compteurs de mesure | `snd_n`, `snd_max_ms`, `launch_max_ms`, `sw_*_max`, `art_prev`, `dec_prev`, `us_art`, `node_worst_*` | `stats.c`, qui les lit seul |
| Menu d'Up next | `qm_k`, `qm_p`, `qm_from`, `qm_t0`, `qm_ep`, `qm_items`, `qmcol`, `qm_reset` | `queue.c` |
| Add Tracks | `addt`, `at_add`, `at_drop`, `at_find`, `at_pack`, `at_cid`, `load_review`, `review_fill` | un module à lui |
| Panneaux de réglages | `pst`, `pcats`, `pcat_items`, `prow_label`, `panel_open`, `panel_slider`, `setting_step`, `set_is`, `fx_rows`, `battery_rows` | un module à lui |
| Lancement et reprise | `launch_ask`, `launch_cancel`, `launch_job`, `pend_*`, `shown_id3`, `resume_*`, `book_start` | un module à lui |
| État de l'accueil | `hcol`, `home_ent`, `home_items`, `home_names`, `hdrs`, `pod`, `bk`, `soon_*`, `scans_owed` | `home.c`, qui ne fait que dessiner |
| Le disque | `disk_wake_want`, `cols_busy`, et dans `art.c` : `disk_up`, `disk_for_user`, `ram_coming` | un module à lui : rien de cela n'est une pochette |

`input.c` tire 87 symboles de `shell.c` : les deux fichiers sont un
seul module coupé au milieu. Chaque ensemble sorti réduit ce nombre,
et le cliquet le montre.

### 4.2 Une table des vues

**Mesuré.** Six vues (`clock`, `diskuse`, `eq`, `trackinfo`, `legal`,
`keyboard`) sont nommées une à une par trois modules :

| Qui | Ce qu'il appelle de chacune |
|---|---|
| `input.c` | l'entrée (`clk_enter`, `stor_enter`, `info_open`…) et les boutons (`*_handle`) |
| `scene.c` | le dessin (`draw_clock`, `draw_storage`, `draw_eq`, `draw_info`, `draw_legal`, `draw_kb`) |
| `shell.c` | ce qui bouge (`clk_moving`, `eq_moving`, `stor_busy`, `kb_following`) et les pas (`stor_walk`, `kb_step`, `kb_wheel`) |

Seize dépendances, et quatre modifications dans trois fichiers pour
ajouter une vue. Les six ont déjà la même forme. Une table
`{ handle, draw, moving, step }` indexée par `V_*` ramène cela à six
dépendances d'un seul fichier vers les vues, et à une ligne par vue
nouvelle. Les vues elles-mêmes ne demandent à `shell.c` que 2 à 5
symboles (`rb`, `ui`, `menu_long`, `tick`…) : après §3 et la table,
ce sont des feuilles.

### 4.3 Ce qui reste hors de portée d'une extraction simple

`scene.c` (29 symboles de `shell.c`) et `rows.c` (30) lisent l'état de
tout le monde pour dessiner : c'est leur rôle. Les découpler demande
que chaque écran décrive ce qu'il montre au lieu d'être lu, ce qui est
une réécriture du graphe de scène et non un déplacement. *Je ne le
conseille pas maintenant.*

## 5. Redites

**Fait, une lecture** ; la première ligne **revérifiée**.

| Redite du 27/12 | Aujourd'hui | Fusion |
|---|---|---|
| La marque d'un épisode posée par le même bloc | 5 lignes identiques, 3 fois : `ep_set` (`shows.c`), `book_mark` et `show_mark` (`input.c`) | **un paramètre** : `ep_mark_set(idx, played)` |
| Titre et sous-titre de vue | 2 lignes, 4 fois : `clock.c`, `diskuse.c`, `trackinfo.c`, `legal.c` | **un paramètre** : le sous-titre |
| Six formateurs de durée ou de taille | `dur_str` (`loaders.c`) et `fmt_hm` (`rows.c`) identiques au type près ; 5 calculs de minutes en ligne | **un paramètre** |
| « Relire la colonne et retrouver la ligne » | 4 fois : `load_keep` (le général), dans `recent_sync`, `pl_reload`, `pl_sync` | le prédicat de correspondance |
| `pod_watch` / `book_watch` | ~40 lignes presque identiques (`shows.c`) | le genre (épisode, livre) |
| Sept chargeurs au même squelette | prologue et épilogue communs, 8 à 15 lignes chacun ; les corps diffèrent | faible : la source diffère |
| Trois retours à la ligne, trois « pochette ou repli » | `draw_pod` / `draw_book` ~25 lignes communes (`home.c`) ; les trois retours à la ligne rendent des choses différentes | `draw_pod`/`draw_book` seulement |
| Reprise d'un cache incohérent, trois fois | `art_open`, `hx_open`, `hx_store` (`art.c`) : 6 à 10 lignes voisines | faible |
| Dessins qui contournent `widgets.c` | `fill_tone` (`rows.c`) copie `veil` ; `kb_arcs` refait `w_ring` ; `draw_statusbar` appelle `rb->lcd_*` ; `draw_hpanel` arrondit à la main | cas par cas |

Nouvelle depuis le découpage : trois façons de nommer une ligne de
piste depuis la base — `review_fill` (`shell.c`), `queue_step`
(`queue.c`), `pl_name_now` (`playlists.c`). Le cœur est déjà commun
(`pl_pretty`, `pltrack_hit`) ; ce qui diffère est le pilote, et seul
celui d'Up next regarde si la copie de la base est en RAM avant de
lire.

## 6. Trouvé au passage

- **La copie de la base en RAM est éteinte par défaut**
  (`tagcache_ram`, `settings_list.c`), et l'interface n'a pas de
  réglage pour elle. L'appareil mesuré l'a allumée par un ancien
  fichier de configuration. Tout ce qui a été optimisé sur l'appareil
  l'a été copie allumée ; une installation neuve lit la base sur le
  disque. **Et dix scénarios sur onze tournent copie éteinte** :
  `queue-ram` est le seul qui tourne comme l'appareil.
- **Deux lectures de la base sans garde** restent dans un dessin ou un
  appui : `review_fill` (Add Tracks) et la passe des têtes de
  playlists (`load_playlists`). Copie absente, elles lisent le disque
  là où Up next n'en a plus le droit.
- **La table Unicode pèse 343 Ko** (`lib/utf8proc`, tirée par
  `get_metadata` pour normaliser les tags) : le quart de l'image
  chargée en RAM, la plus grosse pièce du firmware. Elle vient de
  l'amont et sert aux accents décomposés ; *constat, pas une demande.*
- **Le bss de l'interface est de 5,4 Mo**, sur 6,8 : l'arène
  (`shell_mem`), dont le partage est fixé à la main dans `setup()`.

## 7. Ordre de travail proposé

Chaque vague a son filet avant de commencer, se mesure
(`reach.py`, `deps.py`) et se ferme par `check.sh`.

1. **Sortir du build ce qui ne s'exécute plus** (§2.5, cinq coupes).
   Filet : les 11 scénarios ; aucun ne doit bouger.
2. **Appels directs** (§3), en une vague mécanique. Filet : les 96 cas
   hôte après réécriture de `fake.c`, les scénarios.
3. **Les sept ensembles de `shell.c` chez leur propriétaire** (§4.1),
   du plus simple au plus gros : compteurs, menu d'Up next, disque,
   Add Tracks, lancement, panneaux, accueil. Filet : un scénario par
   écran touché avant d'y toucher — Add Tracks a `tristate`, les
   panneaux n'ont que `about` et `eq`, le lancement `launch`, l'accueil
   rien.
4. **La table des vues** (§4.2). Filet : `about`, `eq`, `keyboard`,
   `trackinfo` existent ; l'horloge et le stockage n'en ont pas.
5. **Les trois redites à un paramètre** (§5), au fil des vagues qui
   touchent leurs fichiers.

Hors vagues, à décider : le défaut de `tagcache_ram` sous l'interface
et la configuration des scénarios (§6).

## 8. Non établi

- **Ce que la barre d'état à skin fait à l'écran sous l'interface** :
  l'interface appelle `viewportmanager_theme_enable` et
  `viewportmanager_theme_undo`, qui mènent à `sb_skin_update` ; si un
  skin est chargé, il est analysé et rendu sous un écran que
  l'interface recouvre. Ni le coût ni l'effet ne sont mesurés.
- **La sûreté de `-ffunction-sections` sur l'appareil** : lié, pas
  exécuté.
- **Les 28 fonctions appelées en direct et la répartition par
  module** reposent sur une lecture ; les totaux `rb->` sont mesurés.
- **Le code que seul un réglage retient**, au-delà des deux ancres
  nommées : la table des réglages a des centaines d'entrées, je n'ai
  suivi que les deux que `reach.py why` a montrées.
