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
l'intégration), lue à 471efe7c24 : quatre défauts, dont un vu au
simulateur, deux constats de la veille complétés et neuf retraits. Le
compte rendu et ce qui a été réfuté sont au BACKLOG.md, « Sonde A du
30/12 ».

Sonde du 29/12 sur `playlists` (A en deux moitiés, B) : dix-sept
constats et celui trouvé en passant dans `pq_play()`, tous traités ou
écartés depuis. Ce que la sonde a réfuté, et ce que l'application a
écarté, est au BACKLOG.md, « Sonde du 29/12 ».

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
  affectation qui laisse `ui.seek_hold` ; refermer un menu par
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
  là où sont leurs fonctions.
- **Risque** : nul ; `check.sh` le dit.
- **Sondé** : 29/12, `input`

## `art`

### `art_open()` — au retour d'USB, l'index des pochettes ne repart pas de zéro
- **Classe** : défaut
- **Constat** : `show()` rappelle `art_start()` après chaque écran du
  cœur, donc après chaque branchement. `hx_open()` remet `hx_n` à
  zéro ; `art_open()` ne remet ni `aidx_n` ni `art_slots`. Trois
  suites. Un « pas de pochette » d'album n'est tenu qu'en RAM, sans
  signature : il survit au branchement, et la pochette ajoutée par
  USB à un album qui n'en avait pas n'apparaît qu'au redémarrage,
  alors que celle d'une émission, relue du fichier, est revérifiée.
  Si le cache a été effacé pendant le branchement, la branche qui
  recrée les fichiers sort avant de toucher la RAM : l'index garde
  des entrées qui pointent dans des fichiers vides, chaque lecture
  échoue et `art_store()` aussi, un `lseek()` au-delà de la fin étant
  refusé (`lseek_internal()`). Et `ast.kept` est recompté : « known
  from earlier sessions » double à chaque branchement.
- **Vérifié** : la première suite, vue au simulateur. Un album sans
  image, ni dans son dossier ni dans ses fichiers ; SELECT, un cran,
  SELECT (la liste des albums) : rangée nue ; `u`, une image posée
  dans le dossier, `u`, la même liste : rangée nue ; simulateur
  relancé : la pochette est là. Les deux autres, lues.
- **Remède** : l'index et le compte des cases à zéro en tête
  d'`art_open()`.
- **Risque** : faible. Filet : le scénario `usb` prolongé de ces
  touches ; le jeu d'essai n'a pas d'album sans pochette, le scénario
  apporte le sien.
- **Sondé** : 30/12, `art`

### `art_track()` — la base occupée est prise pour « pas de pochette », jusqu'à l'extinction
- **Classe** : défaut
- **Constat** : une rangée d'album n'a pas de chemin (`load_tags()`
  n'en donne qu'aux pistes) : `art_load()` demande une piste de
  l'album à `art_track()`, dont la recherche est refusée tant qu'un
  commit tient la base (`tagcache_search()` sous `read_lock`, alors
  que `tc_stat.ready` reste vrai). Le refus tombe dans la branche
  « rien trouvé », qui note la clé sans pochette en RAM : l'album
  reste nu jusqu'à l'extinction, `art_get()` ne le redemande plus.
  Seuls les albums absents du cache sont touchés ; une liste
  d'albums laissée ouverte pendant un commit en marque jusqu'à 24 et
  80 autour de la sélection, par les deux boucles d'avance
  d'`art_job()`. Du même refus : `art_check()` consomme la
  vérification de la session, et `hgp_job()` répond « sans
  pochette », la grille vide son sac et reste en aplats jusqu'à la
  fin du commit. La décision 45 l'écrit comme un fait, pas comme un
  choix.
- **Vérifié** : lu. Pas rejoué : le simulateur committe en un
  instant.
- **Remède** : un refus de la base n'est pas une réponse, ce que le
  commentaire d'`art_none` dit déjà d'un fichier illisible.
- **Risque** : sur un cache jeune, après une installation ou une
  synchronisation. Filet : l'appareil ; ou le simulateur avec un
  commit ralenti, comme CHANGES.md en a déjà monté un.
- **Sondé** : 30/12, `art`

### `hero_load()` — la pochette plein écran se décode sans attendre le premier son
- **Classe** : défaut
- **Constat** : `art_job()` sert la pochette de l'accueil par
  `hero_load()`, qui n'attend que l'écran immobile. La garde du
  premier son (`ui.art_hold`) n'est lue que par `art_can()` et par la
  branche de la piste en cours, onze lignes plus bas, dont le
  commentaire dit ce que coûte ce décodage quand il croise un départ
  depuis le silence : le son 1,5 à 2 s en retard, le panneau nu.
  L'accueil affiché sur une piste dont la pochette n'est pas encore
  dans le cache plein format, pendant qu'une lecture démarre : le
  décodage part.
  Le remplissage n'a pas la garde non plus : `hx_fill_job()` n'attend
  que `HX_IDLE` et un parcours au repos, et `hx_fill()` décode sans
  passer par `art_can()`. Un départ qui met plus de cinq secondes à
  sonner le laisse décoder contre son premier tamponnage ; CHANGES.md
  en cite un de 5 890 ms.
- **Vérifié** : lu. Fenêtre étroite (il faut être revenu à l'accueil
  avant le premier son).
- **Remède** : la même garde que la branche voisine, sur les deux
  chemins.
- **Risque** : faible. Filet : l'appareil, la ligne du relevé qui
  nomme le travail du chargeur.
- **Sondé** : 29/12, `art`

### `hx_fill_job()` — un commit de la base fait passer le remplissage pour terminé
- **Classe** : défaut
- **Constat** : la marche des albums a la garde de la base occupée,
  sa boucle non. Pendant un commit `hg_resolve()` rend zéro,
  `hx_fill()` passe, et `hf_i` avance de seize albums par passe sans
  toucher le disque ; au bout, `hx_done` est écrit dans l'en-tête du
  cache. Après le commit la liste est marchée de nouveau : si son
  hachage n'a pas changé, le remplissage se croit fini, cette session
  et les suivantes, jusqu'au prochain changement de la liste des
  albums.
- **Vérifié** : lu. Que le hachage reste le même après un commit qui
  n'ajoute aucun album n'est pas établi. Sur l'appareil le
  remplissage est fini (relevé du 30/12 : « album 503 of 503 », 500
  pochettes dans le cache) : sans effet aujourd'hui.
- **Remède** : la boucle traite un refus de la base comme la marche.
- **Risque** : silencieux. Les albums non remplis retrouvent la
  pochette floue deux à quatre secondes à leur premier lancement.
  Filet : l'appareil, la ligne « full-size covers » du relevé.
- **Sondé** : 30/12, `art`

### `idx_set()` — au plafond de l'index, une rangée sans pochette tient le fil en boucle
- **Classe** : défaut
- **Constat** : `idx_set()` ne fait rien à `IDX_MAX` clés. La branche
  d'`art_load()` qui a décodé le sait et se contente des cases en
  RAM ; celle qui n'a rien trouvé appelle `idx_put()` sans regarder.
  La réponse n'entre pas, `art_missing()` reste vrai, et `art_job()`
  relance la recherche à chaque passe tant que la rangée est à
  l'écran, disque et accélération compris ; pour une émission, chaque
  passe ajoute une entrée au fichier de l'index. La grille a le même
  état quand le cache ne s'écrit pas (index plein, disque plein) : la
  tuile décodée n'est jamais indexée, `hgp_job()` la rend sans
  pochette, la case tire l'album suivant, et c'est un décodage par
  demande. L'index ne rétrécit jamais (décision 59).
- **Vérifié** : lu. Sur l'appareil, 546 clés sur 4 096 (relevé du
  30/12).
- **Remède** : la garde de la branche voisine ; la tuile prise à
  `art_tmp` quand le cache ne s'écrit pas.
- **Risque** : lointain. Filet : un test hôte de l'index, qui serait
  le premier d'`art` ; sinon l'appareil.
- **Sondé** : 30/12, `art`

### `db_gen_watch()` — l'état de la base est défini chez les pochettes, qui ne s'en servent pas
- **Classe** : sonde B
- **Constat** : `db_updating`, `db_checked`, `db_regens`,
  `db_gen_seen`, `lib_asked` et `lib_scans` sont définis dans `art.c`
  et exportés par `art.h`. Seul `db_gen_watch()`, dans `shell.c`, les
  écrit, sur la boucle ; `art.c` n'en lit que deux, pour deux lignes
  du relevé (`art_log()`). L'en-tête d'`art.c` et CHANGES.md (vague
  G2) disent que le fil des pochettes veille sur la base : il ne le
  fait pas.
- **Vérifié** : lu ; `deps.py why` pour `home`, `chrome`, `input` et
  `shell` envers `art`.
- **Remède** : les six mots là où ils sont écrits. Leurs lecteurs
  dépendent déjà de `shell.c` : six exports changent de module,
  aucune arête ne s'ajoute.
- **Risque** : nul ; `deps.py bless` dans le même commit.
- **Sondé** : 29/12, `art`

### `name_key()` — les clés des pochettes tiennent deux des sept paires mutuelles d'`art`
- **Classe** : dépendance pour un ou deux symboles
- **Constat** : `name_key()`, `album_key()` et `track_key()` sont
  trois fonctions pures, 236 octets, sans état ni fil. Elles sont
  tout ce que `loaders.c` et `playlists.c` prennent à `art.c`, et
  avec `pp_mark()` tout ce qu'en prend `shows.c`. Les autres clés
  vivent déjà ailleurs : `pod_key()`, `ep_key()`, `track_cover()`
  dans `loaders.c`, `dir_key()` dans `playlists.c`, que `track_key()`
  appelle : c'est la moitié de ce qu'`art.c` prend à `playlists.c`.
- **Vérifié** : `deps.py why` pour `loaders`, `playlists` et `shows`
  envers `art`, et pour `art` envers `playlists` ; chaque module qui
  emploie une de ces clés (`playlists`, `shows`, `shell`, `queue`,
  `art`) dépend déjà de `loaders`, qui ne prend rien à `playlists`.
  `reach.py without` : rien ne quitte le firmware, 236 octets
  changent d'objet.
- **Remède** : les quatre, `dir_key()` comprise, dans `loaders.c`.
  Deux paires mutuelles de moins (sept, cinq), `art.c` ne prend plus
  à `playlists.c` que `plload_log()`. C'est l'autre sens de l'essai
  refusé le 29/12, qui amenait `dir_key()` chez les pochettes.
- **Risque** : nul pour le comportement. Le graphe est lu, pas
  rejoué : `deps.py check` tranche, puis `deps.py bless` ; `fake.c`
  gagne un bouchon pour `dir_key()`. Filet : les deux builds et les
  tests hôte.
- **Sondé** : 30/12, `art`

### `lead_w()` — ce qui loge chez les pochettes sans être à elles
- **Classe** : dépendance pour un ou deux symboles
- **Constat** : `lead_w()` rend la largeur qui précède le libellé
  d'une rangée et ne lit rien des pochettes ; elle est la seule
  raison pour laquelle `art.c` emploie `thumbs_in()` et `ip_row()`,
  et la seule lectrice de `THUMB_GAP` et de `STACK_DW`. `pod_known`
  et `bk_known` sont définis dans `art.c`, qui ne fait que les poser
  dans `panels_restore()` ; les panneaux dont ils parlent sont dans
  `home.c`. `hg_boot_used` y est défini aussi, et `art.c` n'y touche
  pas : `grid.c` seul le lit et l'écrit. `art.h` porte cinq
  constantes que `rows.c` seul lit (`EP_W`, `EP_DOT`, `EP_RING`,
  `EP_STROKE`, `EP_TRACK`) et une que personne d'autre ne lit
  (`T_ART_FADE`). `hero_prefetch()` appelle `playing_id3()`, seul
  symbole qu'`art.c` prenne à `npdraw.c`, que son unique appelant a
  déjà en main. `HG_CELL` est défini dans `grid.h` et encore dans
  `grid.c`, et `art.c` inclut `storage.h` sans plus rien y prendre.
- **Vérifié** : `deps.py why` pour `chrome`, `rows`, `input` et
  `home` envers `art`, pour `art` envers `npdraw`, pour `chrome` et
  `rows` envers `layout` ; `rg -w` de chaque nom.
- **Remède** : `lead_w()` et ses deux constantes dans `layout.c` ; les
  deux drapeaux à côté de leurs panneaux ; `hg_boot_used` en `static`
  dans `grid.c` ; les cinq constantes dans `rows.c` ; la piste en
  paramètre de `hero_prefetch()`. Avec les six mots de
  `db_gen_watch()`, `chrome.c` ne prend plus rien à `art.c`, et
  `input.c` plus que `art_exit()`.
- **Risque** : nul, ce sont des déplacements. Filet : les scénarios
  à vignettes (`playlists`, `queue`, `longtitle`), `deps.py check`.
- **Sondé** : 30/12, `art`

### `art_get()` — trois exports qui n'ont pas à en être
- **Classe** : demi-convention
- **Constat** : `scene.c` et `rows.c` demandent une pochette par
  `cover_get()` ; `home.c` seul appelle `art_get()`, deux fois, avec
  les arguments que `cover_get()` passe quand il n'y a pas de seconde
  clé. Le repli « l'épisode sans pochette montre celle de son
  émission » est fait par le module pour 140 et 32 px, et par
  l'appelant pour le plein écran : `node_hero()` teste
  `art_known_none()`, exportée pour ce seul test. `art_what` est
  exporté pour deux écritures, dans `drive_wake_job()` et
  `launch_job()` ; les douze autres travaux sont nommés par
  `art_job()` avant leur appel, et le nom n'est lu qu'après un
  travail fait.
- **Vérifié** : `rg` des trois noms hors d'`art.c` ; `deps.py why`
  pour `home`, `scene`, `launch` et `drive` envers `art`.
- **Remède** : `home.c` par `cover_get()` ; `hero_get()` prend la
  seconde clé, comme `cover_get()` ; les deux libellés dans
  `art_job()`. Trois exports deviennent `static`.
- **Risque** : nul à la lecture pour `art_what` et `art_get()`,
  faible pour `hero_get()`. Sans filet : aucun scénario ne montre les
  panneaux de l'accueil ni sa pochette plein écran. Le scénario
  d'abord.
- **Sondé** : 30/12, `art`

### `slot_victim()` — quatre paramètres pour un bit
- **Classe** : généralité qui ne sert pas
- **Constat** : `slot_victim()`, `slot_of()` et `art_missing()`
  prennent un tableau de cases, sa taille, et pour la première les
  demandes à garder et leur nombre. Leurs onze appels n'ont que deux
  jeux de valeurs, celui des pochettes et celui des vignettes, et
  `slot_victim()` retrouve le bit perdu en comparant le tableau à
  `bigs`. `art_load()` et `art_get()`, elles, prennent ce bit et le
  redéploient. `hx_fill()` reçoit un `seek` qui n'est jamais lu : ses
  quatre appels donnent un chemin. `idx_put()` reçoit dans
  `art_check()` une condition qu'elle teste déjà.
- **Vérifié** : `rg` des appels ; lu.
- **Remède** : les trois prennent le bit ; `hx_fill()` perd son
  `seek`.
- **Risque** : nul. Filet : `launch`, `playlists`, `queue` ;
  l'éviction elle-même n'a de filet que l'appareil.
- **Sondé** : 30/12, `art`

### `hg_resolve()` — sept redites à l'intérieur du module
- **Classe** : demi-convention
- **Constat** : `hg_resolve()` récrit en neuf lignes la clé du
  dossier, que `track_key()` prend à `dir_key()` depuis le 29/12.
  L'encadrement d'un décodage (l'accélération, puis `art_decoding`)
  est écrit quatre fois, avec quatre variables `dec_up` pour un fil
  qui ne fait qu'un travail à la fois : `art_load()`, `hero_load()`,
  `art_check()`, `hx_fill()`. `art_get()` pose sa demande trois fois,
  mot pour mot, cinq lignes chacune. `idx_set()` refait une recherche
  dichotomique après celle d'`idx_find()`, quand la seconde donne les
  deux réponses. Le cache de 140 px se lit à deux endroits,
  `art_load()` et `hgp_job()`, le second sans la priorité, le compte
  ni l'échec noté du premier. `hg_boot_job()` est deux travaux
  derrière un drapeau testé une fois dehors et une fois dedans, et sa
  moitié qui écrit refait `pp_job()` dans un autre ordre. Les deux
  retenues de la décision 45 s'écrivent en ligne trois fois chacune,
  avec deux unités (`T_ART_HOLD` en ms, `HX_IDLE` en µs). À part :
  `hero_none` et `hf_failed` gardent le même fait, un décodage plein
  format manqué, sans se lire l'un l'autre.
- **Vérifié** : lu ; `rg` de chaque motif.
- **Remède** : `dir_key()` dans `hg_resolve()` ; une fonction pour
  l'encadrement, les points d'appel où ils sont ; une pour la demande
  posée ; une borne basse sous `idx_find()` ; `hg_boot_job()` en ses
  deux moitiés ; deux prédicats pour les retenues. Les deux mémoires
  d'échec ne fusionnent pas sans changer quand un décodage est
  retenté : à décider avec ce constat sous les yeux.
- **Risque** : faible. La grille et l'accueil n'ont pas de scénario,
  et le jeu d'essai n'a pas d'album sans étiquette. Une borne décalée
  dans l'index fait disparaître toutes les pochettes, ce que `launch`
  et `playlists` voient.
- **Sondé** : 30/12, `art`

### `pp_job()` — gardes et termes qui ne peuvent rien décider
- **Classe** : garde d'un état impossible
- **Constat** : `pp_job()` relit `pp_gen` après un `memcpy` et sort
  s'il a bougé ; les fils sont coopératifs, rien ne tourne pendant
  une copie (décision 46), et `pp_gen` n'a pas d'autre lecteur.
  `art_check()` recherche son entrée d'index une seconde fois après
  l'attente du disque, quand l'index n'est écrit que par le fil qui
  attend. Dans `hgp_job()`, la condition du chargement se réduit à
  « la clé n'est pas dans l'index » : son second terme est le
  contraire de ce que le test d'après exige. Trois termes ne peuvent
  pas être vrais : le pointeur nul de `tagcache_get_stat()` dans
  `hx_fill_job()`, la seconde borne de la boucle de `hg_boot_job()`,
  le tampon absent dans le test final d'`art_decode()`. `art_check()`
  garde `art_path` dans un tampon de 260 octets et le remet avant de
  décoder, alors que repartir du fichier trouvé refait la même
  recherche dans le même dossier.
- **Vérifié** : lu ; `rg -w` de `pp_gen` ; les sites qui écrivent
  l'index ; `tagcache_get_stat()`.
- **Remède** : quatre lignes pour `pp_gen`, deux dans `art_check()`,
  un terme dans chacune des quatre conditions ; le tampon en dernier.
- **Risque** : nul, sauf pour le tampon : il est sur le chemin qui a
  déjà écrit une entrée d'index fautive, gardée sur le disque. Son
  filet d'abord : une émission à deux épisodes d'images différentes.
- **Sondé** : 30/12, `art`

### `art_check()` — deux passerelles du 21/12
- **Classe** : branche qu'aucun état d'aujourd'hui ne choisit
- **Constat** : `art_sig_was` est la signature d'avant le 21/12,
  calculée à chaque `art_decode()` et comparée par `art_check()` pour
  récrire une entrée sans redécoder. Chaque clé affichée depuis, et
  chaque album que le remplissage a traversé, porte la nouvelle.
  `hx_open()` retire encore le fichier d'une pochette que le cache
  plein format a remplacé ce jour-là, à chaque démarrage où ce cache
  est vide.
- **Vérifié** : `git log -S` des deux ; CHANGES.md, « Accueil :
  pochettes nettes dès le retour depuis Now Playing ». L'index de
  l'appareil n'a pas été lu.
- **Remède** : retirer `art_sig_was`, son calcul et le terme du test ;
  retirer la ligne de `hx_open()`.
- **Risque** : une entrée restée à l'ancienne signature serait
  redécodée une fois. Filet : « found changed at their source » au
  premier relevé après le retrait.
- **Sondé** : 30/12, `art`

### `art_decode()` — l'ordre des sources suit un réglage qu'aucun écran ne pose
- **Classe** : mode que rien ne sélectionne
- **Constat** : pour `AH_SETTING`, l'ordre vient de
  `global_settings.album_art` : éteint, intégrée d'abord, fichier
  d'abord. L'interface n'offre pas ce réglage et les menus du cœur
  ne sont plus dans le firmware ; les deux autres valeurs ne viennent
  que d'un fichier de configuration écrit à la main.
- **Vérifié** : `rg` du réglage dans `apps/shell` : `art_decode()`
  seul ; `reach.py dead` pour les menus du cœur.
- **Remède** : à décider. Soit l'ordre devient fixe, intégrée puis
  fichier, et la troisième passe ne sert plus qu'aux émissions ; soit
  le réglage reste et prend sa ligne dans DECISIONS.md, comme la
  copie en RAM de la base (décision 31).
- **Risque** : une configuration de l'appareil qui porterait une
  autre valeur changerait de pochettes. Filet : les scénarios à
  pochettes, le jeu d'essai ayant les deux sources.
- **Sondé** : 30/12, `art`

### `art_job()` — des commentaires qui décrivent un code parti
- **Classe** : texte mort
- **Constat** : `art.c` a deux commentaires de tête. Le second, venu
  de `shell.c`, dit deux tailles (il y en a trois), que la clé est le
  nom de l'album (`album_key()` y mêle l'artiste, décision 17), qu'une
  piste sans étiquette n'en a pas (`track_key()` lui donne son
  dossier), et qu'un décodage ne prend jamais qu'une tranche d'image,
  ce que le commentaire de `T_ART_HOLD` et la décision 10 contredisent.
  Trois commentaires sont restés quand leur constante est passée dans
  `art.h` (`ALBUM_AHEAD`, `ART_SCRATCH`, `HGP_SLOTS`) ; deux portent
  la raison d'une taille, que l'en-tête n'a pas. Celui d'`art_job()`
  nomme trois travaux quand la décision 44 en donne la liste. Celui
  de `hero_pre` dit que la pochette de la piste en cours n'attend pas
  un écran immobile, alors que son décodage attend cinq secondes de
  molette calme. `art.h` dit deux fois que la mémoire vient du tampon
  des plugins : elle vient de `shell_mem`.
- **Vérifié** : lu.
- **Remède** : le second commentaire de tête et les trois orphelins
  partent, les deux raisons rejoignent leur constante ; les trois
  autres s'accordent au code.
- **Risque** : nul.
- **Sondé** : 30/12, `art`

### `art_load()` — six restes du cache
- **Classe** : demi-convention
- **Constat** : une case de la RAM reçoit ses pixels de deux façons :
  la lecture du cache efface d'abord la clé, le décodage copie sur la
  case d'une autre clé et ne la renomme qu'après (décision 46). Une
  lecture qui échoue retire la pochette pour la session mais laisse
  son entrée sur le disque : elle échouera pareil à la suivante.
  `art_exit()` laisse `art_tid`, et le fil arrêté passe encore pour
  celui qui réveillera le disque. `hg_bag_want` a trois écrivains et
  le fil l'efface à la fin d'une marche qui rend la main : une
  demande levée entre-temps se perd. Dans `hgp_job()`, la garde de
  la case lâchée pendant le chargement ne voit pas la case lâchée
  puis reprise (`hg_request()` rend la première libre) : la tuile de
  l'ancien album est posée sous le `seek` du nouveau. Dans
  `art_job()`, la demande de l'accueil est jugée une fois et sert
  encore après une lecture manquée qui a attendu le disque.
- **Vérifié** : lu. Aucun des six n'a d'effet établi.
- **Remède** : chacun une ligne.
- **Risque** : nul.
- **Sondé** : 29/12 et 30/12, `art`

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
