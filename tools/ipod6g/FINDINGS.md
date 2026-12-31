# Constats

Ce que les sondes de simplification ont trouvé et qui **n'est pas encore
corrigé**. Le protocole est dans
`.agents/skills/chantecler-simplify/SKILL.md` ; la file d'attente des
sondes est `tools/ipod6g/hotspots.py`.

Ce fichier ne garde que les constats ouverts. Un constat corrigé **sort
du fichier** dans le commit qui le corrige ; ce qu'il valait se raconte
dans l'entrée de CHANGES.md de ce commit. Rien ne s'y accumule, et le
fichier décrit le code tel qu'il est : `docsync.py` le tient comme
ARCHITECTURE ou DECISIONS, donc chaque nom écrit ici entre `backticks`
doit exister dans les sources. Un constat s'ancre sur un symbole — une
fonction avec ses parenthèses, une structure avec son mot-clé —, jamais
sur un fichier suivi d'un numéro de ligne, que la porte refuse et qui
est faux dès demain.

Un constat qui demande plus d'un commit prend en plus un point dans
BACKLOG.md, qui le nomme. Une règle que la sonde a dû découvrir prend une
entrée dans DECISIONS.md, dans le même commit.

Forme d'un constat :

    ### `symbole()` — titre court
    - **Classe** : une des six de la sonde A, « sonde B », ou « défaut »
      (un défaut croisé en chemin : la sonde le consigne, ne le corrige pas)
    - **Constat** : ce qui est là, et pourquoi c'est de trop
    - **Vérifié** : la commande ou le document qui l'établit
    - **Remède** : la coupe proposée, et ce qu'elle touche
    - **Risque** : ce qui casse si le constat est faux, et le filet qui
      prouvera la coupe (test hôte, scénario, appareil) — ou son absence
    - **Sondé** : date, module

## Constats ouverts

Sondes B du 29/12 sur `input`, `art` et `shell` : vingt constats, dont
seize restent, par module puis par gravité. Les quatre reproduits au
simulateur sont corrigés (CHANGES.md, les quatre entrées du 29/12) ;
ceux qui restent sont établis par la lecture seule. Le compte rendu,
les propriétés des trois concepteurs et ce qui a été réfuté sont au
BACKLOG.md, « Sondes B du 29/12 ».

Sonde A du 30/12 sur `art` (deux moitiés par classe, puis
l'intégration), lue à 471efe7c24 : quatre défauts, deux constats de
la veille complétés et neuf retraits. Les quatre défauts sont
corrigés et sortis du fichier, avec la garde du premier son de la
veille ; les retraits aussi (les clés dans `loaders.c`, les symboles
rendus à leur module, les commentaires, les gardes mortes, les deux
exports, les paramètres, le tampon d'`art_check()`, les deux
passerelles du 21/12, les redites, dont l'écriture d'un fichier
entier le 31/12). Les six restes du cache, relevés le
29/12 et le 30/12, sont réglés le 31/12 (décision 62). Le défaut de
`art_decode()`, trouvé le 31/12 en écrivant le filet du tampon, est
corrigé le même jour (décision 63) : il ne reste aucun constat
ouvert sur `art`. Le compte rendu et
ce qui a été réfuté sont au BACKLOG.md, « Sonde A du 30/12 ».

Sonde du 29/12 sur `playlists` (A en deux moitiés, B) : dix-sept
constats et celui trouvé en passant dans `pq_play()`, tous traités ou
écartés depuis. Ce que la sonde a réfuté, et ce que l'application a
écarté, est au BACKLOG.md, « Sonde du 29/12 ».

Sondes A du 31/12 sur `input` puis `shell` (deux moitiés par classe,
puis l'intégration), lues à b4e750d052. `input` : deux défauts, sept
retraits et trois constats du 29/12 complétés (`pq_play()`,
`menu_confirm()`, `ep_press`). `shell` : six retraits ou fusions,
deux constats du 29/12 complétés (`snd_start()`, `load_recent()`),
aucun défaut nouveau, et une règle découverte (décision 64). Les
comptes rendus et ce qui a été réfuté sont au BACKLOG.md, « Sonde A
du 31/12 : `input` » et « … : `shell` ».

## `input`

### `menu_enqueue()` — une liste différée est prise pour une liste chargée
- **Classe** : défaut
- **Constat** : pendant que la base tient le disque, `load_column()`
  rend vrai pour une liste qu'il n'a pas chargée : zéro rangée, à
  relire par `db_watch()`. `menu_enqueue()` et `at_group()` chargent
  dans une colonne à eux, que `db_watch()` ne voit pas, et ne
  regardent que ce vrai. Play Next ou Queue sur un album, Select sur
  un artiste : rien n'est ajouté, aucun toast, le menu se referme.
- **Vérifié** : lu. Non reproduit : il faut un commit en cours, la
  copie en RAM sortie.
- **Remède** : que les deux appelants refusent une colonne `stale`, et
  le disent.
- **Risque** : faible. Filet : un cas de test hôte le jour où
  `input.c` en a un ; sinon l'appareil, pendant une mise à jour.
- **Sondé** : 29/12, `input`

### `pq_play()` — l'échange des files a trois fenêtres et un nom que personne ne relit
- **Classe** : défaut
- **Constat** : l'échange est trois renommages puis `pq_write()`.
  Coupé après le premier, la file en cours n'existe plus que sous
  `PQ_TMP`, que rien d'autre ne lit, ni au démarrage ni ailleurs.
  Coupé après le deuxième, « Previous Queue » disparaît (`pq_read()`
  ne trouve plus son fichier). Coupé avant `pq_write()`, la fiche
  décrit l'autre file. La fiche elle-même s'écrit en place, hors de la
  décision 35. Et si `pq_write()` échoue, les files sont déjà
  échangées et la lecture arrêtée : « Can't start playback », sans
  transition. Le tout se fait dans l'appui, `recent_sync()` compris.
  Complété le 31/12 : `audio_stop()` et les quatre `resume_*` du
  cœur sont écrits **avant** le premier renommage vérifié — un
  échec sans aucun octet bougé coûte déjà la lecture et la reprise
  de la file qui jouait ; `play_failed()` n'est qu'un toast, rien ne
  les restaure.
- **Vérifié** : lu ; `PQ_TMP` n'a que deux mentions dans `apps/`,
  dans la même expression.
- **Remède** : reprendre `PQ_TMP` au prochain `pq_read()` quand le
  fichier de la file manque ; écrire la fiche à côté et la renommer.
- **Risque** : les fenêtres sont de quelques millisecondes ; ce qui
  s'y perd est une file. Sans filet : ni `input.c` ni `shell.c` n'ont
  de test hôte, alors que c'est l'espèce que `t_playlists.c` couvre
  (voir `load_recent()` plus bas).
- **Sondé** : 29/12, `input`

### `show_mark()` — un parcours de la base dans l'appui, sans garde
- **Classe** : défaut
- **Constat** : Mark All Played et, par `book_mark()`, Mark Finished
  parcourent tous les fichiers de la base dans l'appui. `fw_begin()`
  ne regarde ni `db_blocked()` ni le disque. La copie en RAM sortie,
  c'est le parcours sur la carte que la décision 22 interdit à la
  boucle ; pendant le commit lui-même la recherche est refusée et le
  geste ne fait rien, sans le dire.
- **Vérifié** : lu. La mesure connue (104 ms, CHANGES.md, « Marquer
  une émission entière… ») est faite la copie présente.
- **Remède** : refuser, et le dire par un toast, tant que
  `db_blocked()`.
- **Risque** : faible. Filet : l'appareil, pendant une mise à jour.
- **Sondé** : 29/12, `input`

### `home_refresh()` — la reprise relue dans l'appui qui ramène à l'accueil
- **Classe** : défaut
- **Constat** : `home_refresh()` appelle `resume_find()` quand rien ne
  joue, depuis MENU à la racine et depuis la fermeture de Now Playing
  sur l'accueil. `np_resume_open()`, deux fonctions plus haut, dit
  pourquoi il ne le fait pas : la lecture de la carte gèlerait
  l'appui (308 ms, CHANGES.md, « L'appui sur PLAY gelait l'écran… »).
  `resume_find()` ne garde sa réponse que si elle était bonne : une
  reprise qui ne se lit pas est relue à chaque retour.
- **Vérifié** : lu. Même famille que le gel de 4,7 s au démarrage
  (BACKLOG.md, « La reprise au démarrage pendant l'indexation »).
- **Remède** : la voie de `np_resume_open()` : après l'image, la
  transition finie.
- **Risque** : la rangée Resume apparaît une image plus tard. Filet :
  l'appareil, le relevé.
- **Sondé** : 29/12, `input`

### `np_select()` — la préséance est écrite six fois, et les six ne disent pas la même chose
- **Classe** : sonde B
- **Constat** : l'ordre est au-dessus de `struct shell_ui`, puis une
  fois par bouton dans `handle()`, puis encore dans `np_select()`.
  Les écarts : MENU met le curseur d'un réglage avant l'accueil, la
  molette et SELECT après (sans effet tant que les deux ne coexistent
  pas) ; le menu d'Up next et sa note ont leur rang dans le code, pas
  dans le commentaire ; une rangée d'Up next soulevée laisse passer
  PLAY, qui referme Up next et abandonne le déplacement, là où
  `pl_move_handle()` garde tout ; un appui long sur PLAY, le quick
  screen ouvert, ouvre Now Playing ou Up next sous la bande.
- **Vérifié** : lu, bouton par bouton.
- **Remède** : aucun dessin d'ensemble (décision 40). Le commentaire
  mis d'accord avec le code, et les deux écarts qui se voient
  corrigés chacun pour lui.
- **Risque** : tout changement d'ordre se voit sur l'appareil. Sans
  filet : ni l'accueil ni Now Playing n'ont de scénario.
- **Sondé** : 29/12, `input`

### `menu_confirm()` — six gestes faits de deux façons
- **Classe** : demi-convention
- **Constat** : demander deux fois s'écrit par `menu_confirm()` et à
  la main dans `pq_select()`, `qm_act()` et `panel_select()` ;
  annuler une recherche par `seek_cancel()` et, sur MENU, par une
  affectation qui laisse `ui.seek_hold` — et une troisième fois
  (31/12) : PREV/NEXT relâchés font `ui.seek_on = false;` nu, qui
  n'équivaut à `seek_cancel()` que parce que la branche au-dessus a
  déjà drainé `seek_hold` et `seek_peek` ; refermer un menu par
  `start_level()` et, pour Switch Queues et Chapters, par un `depth`
  décrémenté que rien ne suit si `pq_play()` sort tôt ; marquer un
  épisode par `ep_toggle()` ou `ep_set()` ; Add to Playlist par
  `pick_open()` ou en réécrivant le menu d'Up next ; la rangée du
  menu relue au moment d'agir (`menu_act()`) ou gardée à l'ouverture
  (`qm_open_for()`).
- **Vérifié** : lu.
- **Remède** : les deux premiers et le troisième sont des fusions
  d'une ligne ; les autres tiennent à ce qu'Up next n'est pas un
  niveau de la bibliothèque, et restent.
- **Risque** : nul pour les trois fusions.
- **Sondé** : 29/12, `input`

### `ep_press` — trois verrous du noyau que seul `input.c` touche
- **Classe** : indirection
- **Constat** : `play_long`, `sel_long` et `ep_press` sont définis
  dans `shell.c` et ne sont lus et écrits que par `input.c` ; leur
  commentaire les dit « à `handle()`, dans `shell.c` ». `menu_long`,
  que cinq vues lisent, doit rester. Du même ordre : `input.h`
  déclare `recent_sync()`, `pq_read()`, `pq_write()` et
  `pq_capture()`, que `shell.c` définit, et dit de `handle()` qu'elle
  rend faux quand rien ne prend l'appui, alors qu'elle ne rend rien.
- **Vérifié** : `deps.py why input shell` ; `grep` des quatre noms.
- **Remède** : les trois verrous en `static` dans `input.c` (trois
  exports de moins, aucune arête de plus) ; les quatre déclarations
  là où sont leurs fonctions. Du même ménage (31/12) : `input.c`
  redéclare `home_refresh()` qu'`input.h`, inclus en tête, déclare
  déjà.
- **Risque** : nul ; `check.sh` le dit.
- **Sondé** : 29/12, `input`

### `qm_act()` — Reshuffle mélange la file sans la question que la règle exige
- **Classe** : défaut
- **Constat** : DESIGN.md (« Confirmer ce qui ne se défait pas »)
  étend depuis le 19/12 la confirmation à Remove dans Up next avec
  pour raison « la file d'attente n'est pas un fichier, mais rien ne
  la refait ». L'ordre de la file ne se refait pas davantage :
  MA_RESHUFFLE appelle `playlist_randomise()` sans la question en
  deux lignes que MA_REMOVE, dans le même menu, reçoit. Un SELECT de
  trop mélange la file entière, Play Next compris.
- **Vérifié** : lu ; `grep MA_RESHUFFLE` — aucune mention ne passe
  par le motif Cancel/OK. L'exemption de la règle (« ce qui se refait
  en un geste ») ne le couvre pas.
- **Remède** : le motif de MA_REMOVE → MA_REMOVE_OK, deux lignes.
- **Risque** : si la règle est lue au pied de la lettre (« efface des
  données sur le disque »), Reshuffle n'y tombe pas ; son extension
  Remove repose pourtant sur « rien ne la refait ». Filet : le
  scénario `queue` prolongé d'une ligne.
- **Sondé** : 31/12, `input`

### `book_mark()` — le fichier qui joue n'est pas signalé au cœur
- **Classe** : défaut
- **Constat** : `ep_set()` et `show_mark()` appellent
  `tagtree_mark_played()` quand le fichier marqué est celui qui joue,
  pour qu'à sa fin il ne laisse pas de point de reprise derrière lui.
  `book_mark()` parcourt les fichiers du livre sans regarder
  `playing_id3()` : Mark Finished sur le livre dont un chapitre joue
  peut être défait par le point de reprise que le cœur écrit à la fin
  du chapitre ; Mark Unfinished a le miroir (pas de `-1` pour annuler
  une marque en attente).
- **Vérifié** : lu ; `grep tagtree_mark_played apps/` — trois
  appelants, `book_mark()` absent. La dérivation exacte de « en
  cours » après l'événement de fin n'a pas été relue.
- **Remède** : la ligne des jumelles, dans la boucle de
  `book_mark()`.
- **Risque** : si la fin d'un chapitre n'écrit pas de point de
  reprise pour un fichier marqué, la ligne est inutile mais
  inoffensive. Filet : le simulateur — marquer fini un livre dont un
  chapitre joue, sauter, rouvrir les chapitres ; c'est le brouillon
  du scénario qui gardera la correction.
- **Sondé** : 31/12, `input`

### `qm_open_for()` — quatre gardes contre une file qui ne peut pas être vide
- **Classe** : garde d'un état impossible
- **Constat** : trois `k < qcol.count` dans `qm_open_for()` et le
  `MAX(q_amount, 1)` de `qm_act()`. Or `k` est toujours `qcol.sel`,
  que `queue_load()` pose dans `[0, count)` et que `move_sel()` y
  garde ; le menu ne s'ouvre que si `ui.q_open`, que `queue_load()`
  refuse quand `q_amount <= 0 && !q_book` ; rien ne relit la file
  sous son menu (BACKLOG, réfutation du 29/12). Les voisins le savent
  déjà : `q_drop()` et `queue_play()` font `% q_amount` nu,
  `qm_file()` indexe sans borne. Soit les quatre gardes sont de trop,
  soit les voisins divisent par zéro.
- **Vérifié** : lu ; `grep` des écrivains de `q_amount`
  (`queue_load()` seul) et des bornes de `qcol.sel` ; CHANGES.md
  fouillé (`qm_open_for`, `qcol`, « Up next ») : aucun crash n'a posé
  ces gardes. `reach.py` : statiques absorbées dans `input.o`, aucun
  symbole ne sortirait, pas de chiffre.
- **Remède** : retirer les quatre expressions. Nuance : `qm_act()`
  calcule `idx` à l'entrée, y compris en mode livre où `q_amount`
  ne tient qu'à « quelque chose joue ⇒ `playlist_amount()` ≥ 1 » ;
  la coupe repose sur cette implication.
- **Risque** : si l'état est possible, la lecture hors borne existe
  déjà chez les voisins nus — la coupe aligne, elle n'ajoute pas de
  chemin. Filet : les scénarios `queue` et `queue-disk`.
- **Sondé** : 31/12, `input`

### `home_refresh()` — une condition que rien n'atteint
- **Classe** : code mort
- **Constat** : `if (s != hcol.sel || !hcol.count)` — le second terme
  est inatteignable : la boucle au-dessus pose `hcol.count = n` où
  seul H_NP peut être sauté, donc `n >= H_COUNT - 1 = 5` toujours.
- **Vérifié** : lu (l'enum à six entrées, le seul `continue`
  conditionné à H_NP) ; `reach.py why home_refresh` — la coupe est
  intra-fonction, aucun symbole ne sort, pas de chiffre.
- **Remède** : la condition se replie sur `s != hcol.sel`.
- **Risque** : nul ; le compilateur et `check.sh` suffisent.
- **Sondé** : 31/12, `input`

### `section_list()` — deux compteurs que seule la ligne du log relit
- **Classe** : écriture seule
- **Constat** : `ram_waits` et `ram_wait_max` sont écrits par
  `section_list()` (avec la statique `wait_t0` qui n'existe que pour
  eux), déclarés dans `stats.c`, lus en un seul point : la ligne du
  frame log, à côté de `db_defers`. Rien dans le firmware ne décide
  sur eux.
- **Vérifié** : `grep` — trois écritures, une lecture ;
  `reach.py without ram_waits ram_wait_max` : 8 octets de bss, 0 de
  texte.
- **Remède** : les deux compteurs, `wait_t0`, les cinq lignes de
  `section_list()`, le champ de la ligne de log.
- **Risque** : c'est de la télémétrie que le protocole lui-même lit
  (les relevés de l'appareil gardés sur l'hôte) ; si la question
  « les sections attendent-elles la copie en RAM ? » n'a pas encore
  sa réponse dans un `frames.txt` collecté, la coupe la rend muette.
  À trancher dans le balayage classes 1-2 de `stats.c` que le
  protocole prévoit, pas seule.
- **Sondé** : 31/12, `input`

### `kb_open()` — un paramètre que personne ne fait varier
- **Classe** : généralité
- **Constat** : `presel` vaut `true` aux trois sites de l'arbre
  (« Save as Playlist », « New Playlist », « Rename Playlist ») ; il
  ne sert qu'à `kb.presel = presel && kb.len`. Aucun test ne le
  varie : pas même une affordance testée.
- **Vérifié** : `grep kb_open(` — trois appels, tous `true` ;
  `deps.py why input keyboard` → `kb_open`, `kb_swallow`.
- **Remède** : retirer le paramètre ; `kb.presel = kb.len != 0` dans
  `kb_open()`. Trois sites, une signature.
- **Risque** : nul ; le jour où un clavier veut s'ouvrir sans
  présélection, le paramètre revient avec son premier vrai site.
  Filet : `check.sh`.
- **Sondé** : 31/12, `input`

### `section_list()` — la colonne passée est toujours la racine
- **Classe** : généralité
- **Constat** : les deux appelants passent `&cols[0]`
  (`home_select()`, la reprise de `db_watch()` dans `shell.c`), et le
  corps écrit déjà le niveau 0 en dur : `reset_column(c, 0)` — une
  colonne d'un autre niveau serait déjà fausse.
- **Vérifié** : `grep section_list(` — deux sites, tous deux
  `&cols[0]` ; le `reset_column(c, 0)` du corps.
- **Remède** : retirer le paramètre `c`, `&cols[0]` dans le corps ;
  `e`, lui, varie et reste. `input.h` et deux sites.
- **Risque** : nul ; la fonction devient ce qu'elle était déjà.
  Filet : `check.sh`, Podcasts/Audiobooks au simulateur.
- **Sondé** : 31/12, `input`

### `book_mark()` — le troisième marqueur diverge de ses deux jumelles
- **Classe** : demi-convention
- **Constat** : trois fonctions posent des marques en série :
  `ep_set()`, `show_mark()`, `book_mark()`. Les deux premières
  marquent, préviennent le cœur si le fichier joue, toastent et
  posent leur drapeau (`scans_owed`) elles-mêmes. `book_mark()` prend
  `const struct item *` et n'en lit que `->key` là où `show_mark()`
  prend la clé, et laisse `OWE_BOOK` à son seul appelant
  (`menu_act()`, cas MA_FINISHED). Le troisième écart est le défaut
  `book_mark()` ci-dessus.
- **Vérifié** : lu ; `grep scans_owed` — les jumelles posent le leur,
  `OWE_BOOK` est chez l'appelant ; `deps.py why input marks` →
  `ep_mark_set` seul.
- **Remède** : aligner sur `show_mark()` : `book_mark(uint32_t key,
  bool done)`, `scans_owed |= OWE_BOOK` dans le corps. Un site, deux
  lignes.
- **Risque** : nul (appelant unique, mêmes écritures dans le même
  appui). Filet : `check.sh`, Audiobooks au simulateur.
- **Sondé** : 31/12, `input`

### `np_resume_open()` — « une reprise existe » s'écrit trois fois
- **Classe** : demi-convention
- **Constat** : `resume_ok || global_status.resume_index >= 0` est
  écrit dans `play_selected()` (branche accueil), dans `handle()`
  (PLAY relâché, rien ne joue), et à l'envers dans
  `np_resume_open()`. La définition du prédicat appartient à
  `launch.c` (`resume_find()`, `resume_ok`) : si elle change, trois
  sites à retrouver, dont un nié.
- **Vérifié** : `grep resume_index` — les trois sites d'`input.c`,
  plus la définition côté cœur dans `resume_find()`.
- **Remède** : un prédicat d'une ligne à côté de `resume_find()` dans
  `launch.c`, trois sites migrés.
- **Risque** : nul ; même expression, un nom. Filet : `check.sh`,
  l'accueil au simulateur après arrêt.
- **Sondé** : 31/12, `input`

## `art`

Aucun constat ouvert.

## `shell`

### `stor_pass()` — le parcours de Storage échappe à trois règles
- **Classe** : défaut
- **Constat** : ses répertoires restent ouverts quand l'écran passe à
  l'hôte ou que le cœur s'éteint : les trois endroits qui ferment
  n'appellent que `plf_stop()` et `sw_stop()`, et `stor_stop()` ne
  l'est que par la vue. `stor_step()` lit des répertoires sans
  `disk_up()`. Et `VS_BUSY` fait tourner la boucle sans attente alors
  que rien n'est à dessiner : la passe ne rend la main que si la
  lecture le fait.
- **Vérifié** : lu. Le scénario `storage` (pixels) ne voit rien de
  cela.
- **Remède** : fermer le parcours avec les deux autres (voir `run()`
  plus bas) ; le reste à mesurer d'abord.
- **Risque** : le parcours touche le disque : l'appareil seul répond.
- **Sondé** : 29/12, `shell`

### `load_column()` — pendant un commit, ouvrir une émission ne fait rien
- **Classe** : défaut
- **Constat** : les niveaux des podcasts et des livres ne sont pas
  différés (décision 48). Pendant le commit, leur recherche est
  refusée : zéro rangée, mais sans la marque qui les ferait relire, et
  l'appui s'arrête avant d'ouvrir le niveau. Il faut appuyer de
  nouveau une fois le commit fini.
- **Vérifié** : lu.
- **Remède** : la marque `stale`, et le niveau ouvert vide comme pour
  la bibliothèque.
- **Risque** : faible. Filet : l'appareil, pendant une mise à jour.
- **Sondé** : 29/12, `shell`

### `queue_new()` — le fil des pochettes écrit l'état de l'interface
- **Classe** : défaut
- **Constat** : le corps d'un lancement tourne sur le fil des
  pochettes et passe par `queue_new()`. De là : `snd_start()` écrit
  `ui.art_hold`, contre le commentaire de `struct shell_ui` ; et
  `pq_capture()`, quand rien ne joue, appelle `resume_find()`, qui
  remplit la piste de reprise à travers des lectures du disque
  pendant que la boucle la dessine. Ce qui tient : `resume_ok` est mis
  à faux d'abord et à vrai à la fin, et un bouton autre que la molette
  attend la fin du lancement. Le même chemin peut faire dessiner un
  toast du cœur depuis ce fil (`toast_still()`).
- **Vérifié** : lu.
- **Remède** : relever la file précédente sur la boucle, à l'appui,
  avant de confier le lancement.
- **Risque** : celui du lancement : l'appareil, le relevé.
- **Sondé** : 29/12, `shell`

### `snd_start()` — la garde du premier son vit ce que vit sa mesure
- **Classe** : sonde B
- **Constat** : `ui.art_hold` est levée avec la mesure du départ et ne
  retombe que par `snd_armed()` ou `snd_expired()`, deux questions
  posées à la mesure. La garde est sortie du fichier de la mesure
  (CHANGES.md, « La mesure dans son fichier, la garde du son hors de
  la mesure »), pas de son état : un départ qui ne sonne jamais
  retient les décodages trente secondes, la durée de vie d'un relevé.
  Complété le 31/12 : la garde d'armement — `!snd_armed()` et le
  canal PCM silencieux — est épelée à l'identique dans `queue_new()`
  et dans la reprise de `run()`, et absente au troisième site,
  `launch_run()` : la fusion (la garde dans `snd_start()` même)
  appartient au même mouvement ; au site du lancement elle changerait
  quel armement est mesuré, à trancher avec le relevé.
- **Vérifié** : lu.
- **Remède** : que la garde ait sa propre échéance.
- **Risque** : faible. Filet : l'appareil.
- **Sondé** : 29/12, `shell`

### `load_recent()` — Recent et la file précédente tiennent dans le noyau
- **Classe** : sonde B
- **Constat** : `load_recent()`, `recent_sync()`, `pq_capture()`,
  `pq_read()`, `pq_write()` et `queue_new()` font environ 300 lignes
  de `shell.c`, déclarées pour partie par `input.h` ; l'échange est
  dans `input.c`. Les deux concepteurs, celui du noyau et celui des
  appuis, les ont mis ailleurs sans se connaître : avec la file. Ce
  sont des renommages et des fiches sur le disque, l'espèce que le
  test hôte couvre pour les playlists, et aucun test ne les compile.
  Complété le 31/12 : `queue_new()` n'a qu'un appelant, `launch.c`,
  et les déclarations de la famille sont coupées en deux —
  `recent_sync()`, `pq_read()`, `pq_write()`, `pq_capture()` dans
  `input.h`, `queue_new()` et `rc_prev()` dans `shell_internal.h` ;
  le déménagement résorbe les deux.
- **Vérifié** : lu ; `deps.py why` pour `input` et `launch` envers
  `shell`.
- **Remède** : les réunir, `pq_play()` compris, dans le module de la
  file, qui a un test hôte. Plus d'un commit : BACKLOG.md, « Sondes B
  du 29/12 ».
- **Risque** : une arête nouvelle vers les clés des pochettes, que
  `deps.py check` refusera sans raison donnée. Filet : le test hôte,
  écrit d'abord.
- **Sondé** : 29/12, `shell`

### `run()` — fermer avant de céder l'écran s'écrit trois fois, et il en manque un
- **Classe** : demi-convention
- **Constat** : `plf_stop()` puis `sw_stop()` sont écrits à trois
  endroits (`handle_event()`, `shell_shutdown()`, `shell_screen()`),
  et chaque travail étalé sur plusieurs passes est nommé à la main
  dans `run()` (décision 49). Le parcours de Storage n'est fermé à
  aucun des trois.
- **Vérifié** : lu.
- **Remède** : une fonction pour les trois endroits, qui ferme aussi
  Storage.
- **Risque** : nul pour la fusion.
- **Sondé** : 29/12, `shell`

### `shell_screen()` — une branche morte, et trois petits écarts du contrat
- **Classe** : code mort
- **Constat** : `shell_screen()` n'est appelée qu'une fois et ne rend
  pas la main : sa branche pour l'interface déjà levée ne s'exécute
  jamais. `shell_up` est posé avant la première image, si bien qu'un
  message du cœur à cet instant se dessine sur le logo. `shell.h` dit
  que `shell_splash()` décline tant que l'interface n'est pas levée,
  alors qu'elle écrit sous le logo depuis `shell_boot()`. Et un
  message minuté du cœur pendant l'écran USB part dans
  `toast_show()`, que personne ne dessine avant que tout soit effacé.
- **Vérifié** : lu ; `reach.py why load_recent` donne la seule chaîne
  d'appel, par `shell_screen()`.
- **Remède** : la branche retirée, le commentaire de `shell.h` mis
  d'accord.
- **Risque** : nul.
- **Sondé** : 29/12, `shell`

### `db_blocked()` — quatre gardes NULL sur deux accesseurs qui ne rendent jamais NULL
- **Classe** : garde d'un état impossible
- **Constat** : `tagcache_get_stat()` retourne `&tc_stat`, un
  statique, inconditionnellement ; `get_time()` de même (`&tm`),
  appareil comme simulateur. `shell.c` garde pourtant le pointeur
  quatre fois : `db_blocked()`, `header_base()`, `db_gen_watch()`
  (deux tests), et le `if (tm && …)` de `run()`. Pendant ce temps
  `loaders.c`, `usbscreen.c` et `clock.c` déréférencent nus : si NULL
  était possible, eux casseraient d'abord. Les bras NULL ne décident
  rien et suggèrent un contrat qui n'existe pas (décision 64).
- **Vérifié** : lu (les deux retours du cœur) ; `grep
  tagcache_get_stat` sur `apps/shell` — vingt sites, le bras NULL
  présent dans sept modules, absent dans trois ; `grep` de
  CHANGES.md : aucun crash fondateur, la seule entrée est le coût du
  verrou dircache. Branche interne : rien ne sort du firmware.
- **Remède** : retirer les bras NULL des quatre sites de `shell.c`
  (les conditions sur les champs restent, elles décident). Les sites
  gardés des autres modules sont à leurs sondes.
- **Risque** : nul vu de l'appareil ; si l'amont changeait le
  contrat, les dérefs nus casseraient avant. Filet : le build, les
  scénarios `library`, `home`, `clock`.
- **Sondé** : 31/12, `shell`

### `toast_kind()` — seize rangées de la table des toasts que le cœur ne peut plus émettre
- **Classe** : code mort
- **Constat** : `toast_kinds[]` compte 42 rangées ; 16 référencent
  des `LANG_*` dont tous les émetteurs sont sortis du firmware avec
  les écrans que le fork a retirés : les cinq des plugins, les quatre
  du navigateur de fichiers, `LANG_CREATING` et
  `LANG_SHOWDIR_BUFFER_FULL` (la base par arbre), les deux de
  l'enregistrement, `LANG_COLOR_UNACCEPTABLE`,
  `LANG_FONT_LOAD_ERROR` (le moteur de skins),
  `LANG_SETTINGS_SAVED`.
- **Vérifié** : `reach.py why` sur chaque émetteur (`plugin_load`,
  `ft_enter`, `recording_screen`, `set_color`, `tagtree_export`,
  `skin_data_load`, `settings_save_config` : « not reachable » ;
  `open_plugin.c`, `folder_select` : pas dans les objets) ; `grep`
  de chaque `LANG_*` sur `apps/` et `firmware/` pour les sites
  `splash`, hors plugins. Les 26 autres rangées ont chacune un
  émetteur atteignable, vérifié une à une.
- **Remède** : retirer les 16 rangées : 64 octets de rodata, et 16
  comparaisons de moins par passage, dont la boucle des messages
  composés (un `strcspn` + `strncmp` par rangée).
- **Risque** : une fonction du cœur rebranchée retomberait sur
  l'heuristique finale (`TK_INFO`/`TK_WAIT`) : un style de toast
  moins juste, jamais un message perdu. Filet : le build ; aucun
  scénario ne peut croiser ces messages, c'est le constat même.
- **Sondé** : 31/12, `shell`

### `db_gen_watch()` — un compteur du noyau que seul le journal lit
- **Classe** : écriture seule
- **Constat** : `db_regens` est défini dans `shell.c`, exporté par
  `shell_internal.h`, incrémenté dans `db_gen_watch()` ; son unique
  lecteur est une ligne du journal (`art_log()`), qui imprime juste
  à côté `generation` et `rebuilds`, les comptes que le cœur tient
  déjà. Rien dans le firmware ne décide sur lui.
- **Vérifié** : `grep` — un écrivain, un lecteur ; `reach.py without
  db_regens` : 4 octets de bss.
- **Remède** : suppression sèche (le journal garde les comptes du
  cœur), ou rangement dans `stats.c` à côté de `db_defers` ; dans
  les deux cas l'extern quitte `shell_internal.h`. À trancher avec
  `ram_waits`/`ram_wait_max` d'`input`, même espèce, au balayage
  classes 1-2 de `stats.c`.
- **Risque** : la ligne du journal perd sa nuance propre (les
  régénérations prises en compte interface levée, contre les
  générations du cœur) si l'on supprime. Filet : `check.sh deps
  docs`.
- **Sondé** : 31/12, `shell`

### `ep_spot()` — les restes du découpage : définis dans le noyau, consommés ailleurs
- **Classe** : indirection
- **Constat** : six noms de `shell.c` dont aucun consommateur n'y
  vit plus. `ep_spot()` (deux appelants, `input.c`) et `hdr_all()`
  (quatre, `input.c`) ; `menu_items[]` (cinq sites, `input.c` — le
  précédent est `qm_items`, chez son propriétaire dans `queue.c`) et
  `root_items[]` (quatre sites, `input.c` ; `root_ctx`, lui, reste
  lu par `header_base()`) ; `pod_art_path` (écrit par `input.c`, lu
  par `scene.c`, comme `cap_held` qui vit déjà chez `scene.c`) ;
  `n_playlists` (trois écrivains qui font tous `= pl_count()`,
  lecteurs dans `home.c` et `input.c`). Du même ordre, le
  commentaire de `shell_internal.h` dit « tk_total, in shell.c »
  alors que `tk_total[]` est dans `scene.c`.
- **Vérifié** : `grep` par symbole, comptes exhaustifs ; `deps.py
  why input shell` les liste ; `reach.py without ep_spot hdr_all` :
  200 octets de texte déplacés, rien ne sort du firmware.
- **Remède** : `ep_spot()`, `hdr_all()`, `menu_items[]`,
  `root_items[]` en `static` dans `input.c` ; `pod_art_path` chez
  `scene.c` ; `n_playlists` chez `playlists.c` (le module de
  `pl_count()` : aucune arête nouvelle — la réfutation du 29/12
  visait « chez son seul lecteur », qui fermait deux cycles, pas
  cette destination) ; les externs quittent `shell_internal.h`, le
  commentaire de `tk_total` corrigé. À joindre au ménage du constat
  `ep_press` d'`input`.
- **Risque** : nul en comportement (déplacements purs) ; `deps.py
  check` juge chaque arête. Filet : le build des deux cibles.
- **Sondé** : 31/12, `shell`

### `fmt_size()` — trois déclarations qui doublonnent un en-tête
- **Classe** : demi-convention
- **Constat** : `fmt_size()` est déclarée dans `rows.h` **et**
  `shell_internal.h` ; `scene_capture()` dans `scene.h` **et**
  `shell_internal.h`, alors que les autres exports partagés de
  `scene.c` (`go()`, `seek_cancel()`, `cap_held`) n'y sont pas ; et
  `shell_internal.h` redéclare `cancel_shutdown()`, un symbole du
  cœur que `powermgmt.h` déclare — la redite divergera en silence si
  la signature du cœur bouge, et seul `input.c` compile par elle.
- **Vérifié** : `grep` des trois noms sur les en-têtes ; `input.c`
  n'inclut pas `powermgmt.h`, `usbscreen.c` si.
- **Remède** : un survivant par nom : supprimer `fmt_size()` de
  `rows.h` (ses consommateurs n'incluent que `shell_internal.h`),
  `scene_capture()` de `scene.h`, la redite de `cancel_shutdown()`
  de `shell_internal.h` avec `#include "powermgmt.h"` dans
  `input.c`.
- **Risque** : nul (déclarations seules). Filet : le build.
- **Sondé** : 31/12, `shell`

### `entry_tag()` — la règle « \<Untagged\> compte pour rien » écrite deux fois
- **Classe** : demi-convention
- **Constat** : `entry_tag()` et `idx_tag()` répètent mot pour mot
  la même queue `tagcache_retrieve(…) && buf[0] && buf[0] != '<'` ;
  seule la source de l'index diffère. Les trois autres
  `tagcache_retrieve` de l'arbre lisent `tag_filename`, où la garde
  n'a pas d'objet : pas une troisième copie.
- **Vérifié** : lu ; `grep tagcache_retrieve apps/shell/`.
- **Remède** : fusion d'une ligne : `entry_tag()` appelle
  `idx_tag()` avec `tcs->idx_id`.
- **Risque** : nul (mêmes conditions, même ordre). Filet : le build.
- **Sondé** : 31/12, `shell`
