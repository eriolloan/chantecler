# Backlog du fork (iPod 6G)

Ce qui reste à faire, par thème. Les décisions prises sont notées sous
chaque point ; les questions ouvertes aussi. Les règles communes à tous les
écrans sont dans `DESIGN.md`.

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
  - Fait, en texte (U1, U2 dans Penpot). L'illustration est abandonnée le
    26/12 : l'écran convient tel quel.
- ~~**Écran « Initialize database » : toujours pas au style du shell**
  (relevé le 25/12).~~ Diagnostiqué et corrigé le 25/12 : le blanc sur
  noir était le dialogue du cœur « Database is not ready / Update Now »
  (`gui_syncyesno_run_w_tmo`, thread tagcache), posé par-dessus l'écran
  de boot quand un commit restait en attente ; la bande au thème qui
  suivait était `boot_status()` repeignant sa seule bande sur ce fond
  noir. Sous `HAVE_SHELL`, le commit est rejoué sans question (détail
  dans CHANGES.md). Vérifié au simulateur avec un `database_tmp.tcd`
  posé avant le démarrage. Confirmé sur l'appareil le 26/12 :
  « Updating library » et sa barre sous le logo, au thème, sans dialogue
  du cœur.
  - Pour le provoquer : il faut un commit en attente au démarrage, donc
    un `database_tmp.tcd` garni et rien pour le commiter avant. Auto
    Update éteint (sinon le scan du retrait de l'USB l'avale), des
    fichiers aux noms jamais indexés, `database_commit.ignore` posé dans
    `.rockbox`, Update Library à la main, puis le drapeau retiré par USB
    et MENU+SELECT. Une base absente ne suffit pas : elle est
    reconstruite en tâche de fond, sans écran.
- ~~**Après un commit au démarrage, la base est inutilisable**~~ Compris
  et corrigé le 26/12 (détail dans CHANGES.md) : `font_load_ex()`
  laissait un fichier ouvert à chaque chargement raté, l'écran de
  démarrage en ratait huit quatre fois par seconde pendant que le commit
  tenait la mémoire, et le commit n'avait plus de descripteur pour ses
  index. `build_index()`, qui effaçait toute la base dès que l'ouverture
  du maître échouait, ne le fait plus que pour une base absente ou
  illisible (« Un fichier de la base qui ne s'ouvre pas n'est plus pris
  pour absent », CHANGES.md). Les notes d'enquête d'origine suivent.
  Relevé le 26/12 sur l'appareil, en provoquant l'écran ci-dessus : deux secondes
  de barre, puis le shell sans polices du thème (« Fonts missing: UI
  font »), « Database not ready », ni compteurs ni pochettes. Au
  branchement suivant la base ne tenait plus que les 199 entrées en
  attente (`database_idx.tcd` de 426 Ko à 19 128 octets, `commit
  written`, copie RAM de 70 Ko) : les index avaient été écrits à partir
  de rien et non fusionnés, ce que signe le « tag file open (tag 12) »
  du log. Remise d'aplomb en supprimant la base, que le shell
  reconstruit.
  - Non reproduit au simulateur : un commit en attente y fusionne bien
    (118 + 99, puis + 100 entrées), après un arrêt propre comme après un
    `kill -9`. Vu une fois au premier essai : base entièrement effacée
    et un `tmp` portant tous les fichiers, ce que donnerait un rebuild
    dont le commit bute sur le drapeau ; cause non établie.
  - Pistes : `build_index()` appelle `remove_files()` quand
    `open_master_fd()` échoue, et rien d'autre qu'un rebuild n'efface la
    base ; un commit lancé au retrait de l'USB puis coupé par le
    MENU+SELECT ; `boot_status()` qui charge les polices pendant que le
    commit tient toute la mémoire.
  - La prochaine fois, copier `database_*.tcd` à chaque branchement : il
    a manqué l'état du disque entre les deux démarrages. Le `frames.txt`
    rapatrié juste après portait les chiffres de la session d'avant, et
    une copie perd sa date : la relever sur l'appareil.

## Interface

- **Widgets réutilisables** : fait (`92543ef` à `a9c8df1`). Primitives et
  widgets dans `apps/shell/widgets.c` ; un seul sélecteur (`w_seg`), un
  seul curseur (`w_slide`, sauf les curseurs verticaux de l'égaliseur),
  une rangée composable (`w_row`), une barre (`w_bar`), un Move (`lift_*`),
  une confirmation (`menu_confirm`), un moteur d'animation (`struct
  tween`, `struct envelope`). Language et Legal Notices sont des écrans
  du shell ; plus aucun écran du cœur derrière l'interface.
- **Ordre d'affichage pendant les transitions** : corrigé. Les calques
  suivent `enum nkind` ; ce qui part passe sous ce qui arrive. Quickscreen,
  toast, anneau de volume et titres fondent en vraie transparence
  (`group_begin`/`group_end`, `text_a`).
- **Restes du chantier des widgets** :
  - fondus sur une image ou une sélection : faits (`5472880038`,
    `893368bbd3` ; libellés de l'accueil, lignes, fréquences et axe de
    l'égaliseur). Les interrupteurs, les curseurs et les segments ont
    suivi le 26/12 (`w_slide`, `draw_switch`, `w_seg`). Restent les
    `mix(C_BG, …)` de `shell.c`, opaques, justes sur un fond uni ; à
    convertir si une nouvelle transition les fait passer sur une image ;
  - texte dessiné une fois puis déplacé (`w_text_cached`) : écarté le
    19/12, relevés à l'appui. Une image se dessine en 4 à 11 ms pour une
    période d'écran de 23,8 ms ; le texte en coûte 0,3 à 0,8. Les
    animations sont bornées par l'écran, le gain serait invisible, et le
    cache ajouterait mémoire et invalidations (thème, police, fondus) ;
  - saccades : relevés du 18/12 (`frames.txt`, écrit au branchement USB).
    - La lecture démarre à la fin de la transition (le démarrage du cœur
      est synchrone et gelait Now Playing 660 ms).
    - Le DSP traitait un bloc FLAC entier (4096 échantillons) sans rendre
      la main : 30 ms et plus, effets activés. Corrigé : tranches de 128
      échantillons ; le codec prend 2,7 ms par image au lieu de ~28.
      Sur l'iPod, saccades « pas flagrantes ».
    - Double tampon d'écran activé (`8fd4118c2b`) : 43 images/s sans
      lecture, la limite de l'écran (23,4 ms par plein écran) ; 33,8
      pendant la lecture avec effets.
    - Reste : pendant la lecture, une image sur deux manque l'envoi
      suivant. Relevé corrigé (`cb69199a70`, l'ancien attribuait le
      détail de `lcd_update` à l'image suivante) : l'attente de l'écran
      dure 25 à 41 ms, et le codec y tourne 24,6 ms à chaque fois, soit
      le coût d'un bloc FLAC de 4096 échantillons avec les effets
      (4096 × 1290 cycles à 216 MHz). Le découpage du DSP (`261eefe4ad`)
      n'a donc pas rendu la main à l'interface comme son relevé le
      laissait croire : ce relevé avait la même erreur de fenêtre.
    - Cause trouvée : l'interface tournait en priorité 18 au lieu de 16
      (relevé du 19/12 : le codec cède la main 1 à 4 fois par bloc,
      l'interface attend, priorité 18, et ne passe qu'après 4 refus, la
      règle de vieillissement 2² du noyau). `usb_init()` appelle, depuis
      le thread principal, `usb_core_do_set_config(0)`, qui règle la
      priorité du thread appelant sur PRIORITY_SYSTEM. Corrigé
      (`f146b362d2`) : 41,4 images/s pendant la lecture, pire trou moyen
      39,4 ms.
    - Point d'arrêt du codec toutes les 3 ms au lieu de 10 (`e443874ff5`) :
      42,9 images/s pendant la lecture, la limite de l'écran ; pire trou
      moyen 29,1 ms (contre 23,5 sans lecture). Saccades considérées
      comme réglées.
    - Coût des effets, mesuré par étape (l'ancien tableau attribuait
      chaque temps à l'étape voisine) : Bass Depth 705 cycles par
      échantillon, Surround 438, Volume Leveling 251, Ear Fatigue
      Reduction 224. Lignes à retard optimisées (`bdc81097dd`) : Bass
      Depth 437, Surround 317, soit 57 MHz au lieu de 74 ; 36,1 images/s
      pendant la lecture. Une seule position par ligne à retard
      (`d6884ced63`) : Bass Depth 414, Surround 272. Chaîne complète
      (avec Volume Leveling 252 et Ear Fatigue Reduction 225) : 1 219
      cycles par échantillon, environ 54 MHz.
- **Bug : panic « abandon ship! dircache »** au branchement USB, vu
  plusieurs fois (build du 15/12). Le dircache se termine alors qu'une
  tâche attend encore une ressource qu'il tient. Cause non trouvée à la
  lecture du code. Le message nomme désormais les tâches en attente et
  l'adresse de la ressource ; le firmware de chaque build installé est
  gardé dans `~/.cache/rockbox-ipod6g-elf/` pour décoder l'adresse.
- ~~**Bug : branché peu après un démarrage, le disque ne se présente pas**~~
  Compris et corrigé le 26/12 (« Branché pendant un scan de la base »,
  CHANGES.md) : la base ne voyait le branchement qu'en tête de sa file.
  `frames.txt` porte désormais la trace de chaque passation (lignes
  `usb:`), tâche par tâche. Si un branchement tarde encore : rebrancher
  et lire qui a acquitté en dernier. Notes d'origine :
  (relevé le 26/12 dans le journal du noyau de l'hôte, 48 branchements
  de la journée). L'iPod s'énumère tout de suite (« USB Mass Storage
  device detected ») mais ne répond pas aux commandes SCSI : 1 s
  d'ordinaire, et quatre fois 35 s (17:10), puis jamais en 135 s
  (17:15), 62 s (18:45) et 315 s (19:07), débranché à chaque fois.
  Rebranché dans la foulée : 6 s, 18 s, 31 s, puis 1 s au branchement
  suivant. Les deux derniers suivaient un redémarrage par MENU+SELECT ;
  les deux premiers ne sont pas rattachés à un geste. Trois builds
  installés entre-temps, donc pas une régression du dernier.
  - Le disque n'est cédé à l'hôte qu'une fois que chaque tâche a
    acquitté `SYS_USB_CONNECTED` : l'une d'elles est occupée après le
    démarrage. Laquelle, non établi. Le scan de la base s'interrompt
    (`check_event_queue`) mais pas un commit en cours d'écriture ; le
    chargeur de pochettes rend la main entre deux travaux (2,7 s au
    plus) ; restent le dircache, qui se construit à ce moment-là, et le
    panic ci-dessus, peut-être le même défaut.
  - Pour l'attraper : `frames.txt` ne dit pas quelle tâche a tardé à
    acquitter. Le noter au branchement (durée entre l'événement et le
    dernier acquittement, nom de la tâche) le dirait au premier essai.
- **Menu contextuel** : fait (maquettes MC1-MC7). SELECT maintenu l'ouvre
  comme un niveau de plus. Bibliothèque : Play Next, Queue (le « Add » de
  Rockbox), Album Info / Track Info ; épisodes : Mark Played, Play Next,
  Queue ; livres : Chapters, Mark Finished ; Up next : Remove, Move,
  Rating (piste en cours), Reshuffle, Save as Playlist, Pause After ;
  playlists : Rename, Move, Delete (confirmé) ; pistes d'une playlist :
  Move, Remove from Playlist (confirmé ; le fichier est réécrit, lignes #EXTINF et fins
  de ligne gardées), Add to Playlist (vers une autre). Add to Playlist sur artistes,
  albums, genres et pistes. Now Playing n'a pas de menu.
- **Replay gain** : fait. Un interrupteur **Sound Check** dans Sound, activé
  par défaut : par album, par piste en lecture aléatoire, sans saturation
  (« replaygain noclip » activé par défaut). Les tags sont écrits sur
  l'ordinateur par `tools/ipod6g/replaygain.sh` (rsgain, EBU R128, un
  dossier = un album, fichiers déjà marqués sautés) avant chaque copie vers
  l'iPod. Sound Check d'iTunes (`iTunNORM`) n'est pas lu : inutile une fois
  la bibliothèque marquée.
- **Défilement du texte** : fait. Interrupteur Scrolling Text dans Display,
  activé par défaut. Seuls défilent le libellé coupé de la ligne
  sélectionnée (listes, menus, Up next) et la ligne coupée du titre de Now
  Playing : 1 s avant le premier passage, 2,5 s entre deux, 30 px/s ; le début revient après un blanc
  de 40 px ; bords en fondu au lieu de « ... ». Entre deux images, seul le
  rectangle du texte est redessiné.
- **Création de playlists** : fait. New Playlist en tête des playlists
  (« Playlist N » proposé) ; Add to Playlist remplace le menu par la liste
  des playlists, New Playlist y propose le nom de l'album, de l'artiste ou
  du genre ; Save as Playlist enregistre Up next. L'ordre choisi par Move
  est gardé dans `.rockbox/playlist_order.txt` ; sans lui, ordre
  alphabétique ; les playlists absentes du fichier viennent à la fin.
- **Clavier à l'écran** : fait (maquettes KB1-KB5). Anneau de 29 touches
  calqué sur la molette ; un clic sur l'anneau ou SELECT tape la touche
  allumée ; MENU / PLAY / PREV / NEXT maintenus : annuler, valider,
  curseur. Plus tard, les caractères proposés devront suivre la langue
  choisie par l'utilisateur.
- **Largeur des listes** : ~~les colonnes Artists, Albums, Genres et
  Recent de Music et d'Add Tracks ont une largeur fixe (`COL_W` 168 px).~~
  Fait le 26/12 pour le niveau à deux listes : la racine de Music y est
  large de ce que demandent son libellé le plus long et le bloc
  d'en-tête au-dessus (`root_w()`, `apps/shell/shell.c`), collée au bord
  gauche, ses libellés ferrés à droite ; la liste de droite prend la
  place rendue (`act_x()`). Et le 26/12, cette liste de droite s'arrête
  à `LIST_R`, la marge que toutes les autres listes respectent, au lieu
  de `ACTIVE_X + COL_W`. Le même jour, la racine passive garde le haut
  et l'ancrage qu'elle avait active (`root_top()`), et la liste de
  droite prend sa première ligne pour ligne de focus (`root_focus()`) :
  plus de saut vertical à l'ouverture du niveau.
- ~~**Indicateurs de lecture des podcasts et des audiobooks** : le carré
  de 7 px d'un épisode neuf est ambigu ; une pastille ronde est plus
  attendue. Revoir les deux marqueurs ensemble, le neuf et la barre de
  progression des épisodes, des livres et des chapitres.~~ Fait le
  26/12 : une famille de deux marqueurs de 10 px au bout de la ligne,
  pastille pleine pour un épisode neuf, anneau dont l'arc est la part
  écoutée pour un épisode, un livre ou un chapitre entamé (`w_dot`,
  `w_ring`, `apps/shell/widgets.c`).
- **Polices CJK** : les polices du thème sont converties pour le latin-1
  seulement (`tools/ipod6g/theme_fonts.py`, `convttf`). À décider avant
  de promettre les titres chinois, japonais ou coréens : jeu de glyphes
  retenu, place sur le disque, mémoire au chargement, et ce qui
  s'affiche aujourd'hui à leur place (à constater).
- **i18n** : les chaînes de l'interface sont en anglais, en dur dans
  `apps/shell/` ; seules celles du cœur passent par `lang_*`. À décider :
  garder l'anglais seul, ou les extraire et suivre la langue choisie
  (Settings › General › Language existe déjà). Lié : les touches du
  clavier à l'écran, et les polices CJK ci-dessus.

## Design system et thème

- **a. Inventaire et convergence** : parcourir le code pour relever
  toutes les définitions d'éléments et de transitions, et tout ce qui
  tient du token (couleurs, espacements, rayons, durées, courbes, tailles
  et rôles de police). Les tokens sont aujourd'hui des `#define` posés à
  côté de la logique, nommés seulement en commentaire
  (`layout.column.width`, `space.list.text-inset`…), ou des champs de
  `met->`. Faire converger ce qui se ressemble, puis refactoriser en
  composants réutilisables — suite du chantier des widgets
  (`apps/shell/widgets.c` : `w_seg`, `w_slide`, `w_row`, `w_bar`,
  `tween`/`envelope`).
- **b. Penpot repris de la base** : tokens d'abord, composants ensuite,
  vues enfin. Les maquettes actuelles (U1-U2, MC1-MC7, KB1-KB5,
  PL1-PL16) ont été faites vue par vue, sans bibliothèque dessous.
- **c. Séparer contenu, élément et style**, à la manière du front web :
  une vue dit ce qu'elle montre, un élément comment il est bâti, un token
  de quoi il a l'air. Aujourd'hui `shell.c` mêle les trois. Décide aussi
  où vit le thème (clair/sombre, accent, colorway) et comment un
  changement de token se propage.

## Architecture

- **Supprimer les extensions ?** Les entrées Files et Plugins de Settings
  sont retirées : l'interface se suffit, les fichiers se gèrent sur
  l'ordinateur. Les plugins ne sont plus construits (28/12) ; le code
  des navigateurs et le chargeur de plugins restent compilés pour
  l'instant. La section temporaire « Development » (Test Codec) est
  retirée, mesures finies ; `53e3a65` la montre si un plugin doit être
  essayé sur l'iPod (il faut alors `ENABLEDPLUGINS=yes`).
- **Garder un mécanisme d'apps (jeux, etc.) ?**
- **mpegplayer**, fonctions vidéo comprises. Il coupe l'égaliseur sans
  passer par `eq_precut_apply()` : la compensation du precut resterait
  active pendant la lecture.
- **Interface vocale**.
- **iAP Auth Bypass**.
- ~~**Base de données : aucune commande manuelle**, et une base absente
  n'est jamais reconstruite par le shell.~~ Corrigé le 22/12 : Update
  Library et Rebuild Library dans Settings › General (la reconstruction
  garde compteurs, notes et positions), base absente construite d'office
  au démarrage ; marge de la copie RAM portée à 256 Ko au moins.
  Confirmé sur l'appareil le 22/12 (Update Library, et Rebuild Library
  qui garde « In Progress »).
- **Optimisations possibles plus tard** (gels secondaires mesurés le
  22/12, jugés acceptables) : ajout à la file d'attente ~0,65 s, reprise
  de playlist 276 ms, premier dessin d'Up next ~0,73 s.
- **Départ de la lecture, ce qui reste** (mesuré le 23/12, premier son
  à 1,0-1,2 s) : ~~la lecture n'est demandée qu'à la fin de l'animation
  d'ouverture (430-460 ms)~~ demandée à l'appui depuis le 26/12, sur la
  tâche des pochettes (confirmé sur l'appareil le 27/12 : premier son à
  630-730 ms depuis le silence, 760-990 ms par-dessus un morceau disque
  allumé) ; le cœur décode une
  seconde d'audio avant le premier son (340-400 ms). L'utilisateur
  arrête là ce chantier le 27/12 ; la seconde tranche reste ouverte.
- ~~**Le réveil du disque payé à l'appui** (23/12) : une fois le tampon
  audio plein le disque s'éteint, et son réveil prend 640 ms. Mesuré :
  deux appuis gelés 0,70 et 0,78 s (ouvrir une liste, lancer un morceau),
  et des pochettes en cache qui arrivent en 0,65 s. Piste : demander le
  réveil au thread des pochettes (`disk_up`) dès la première touche.~~
  Corrigé le 23/12 (`disk_for_user` : réveil à la première touche ou au
  hold relâché). Confirmé sur l'appareil le 23/12.
- **L'appui direct qui lit le disque éteint** (23/12) : SELECT comme tout
  premier geste, sur une liste dont le chargement lit le disque, attend
  encore le réveil entier (0,85 s mesuré). Les chemins des fichiers sont
  passés dans la copie RAM de la base le 23/12 : les listes de la base
  se chargent en 2 à 3 ms. Lisent encore le disque : la liste des
  playlists (147 à 277 ms, elle lit chaque fichier en entier pour compter
  ses pistes), le fichier d'une playlist ouverte (3 017 titres : 378 ms
  disque allumé, 790 ms disque éteint), les chapitres d'un livre d'un
  seul fichier à sa première ouverture (non mesuré). La ligne `list
  loads` du journal les suit.
  *28/12, mesuré sur l'appareil à chaque pas : 412 → 364 (lectures par
  blocs de 16 Ko au lieu de 512 octets) → 348 (la passe base quitte
  l'appui) → 200 (les rangées visibles nommées une par une, le reste
  par tranches) → 128 (noms embellis et clés de dossier par tranches)
  → 101 (une seule passe sur la ligne pour savoir si le chemin est
  propre) → **92,1 ms** (le chemin propre rangé dans l'arène sans
  tampon). Sous le seuil de 100 ms : ce n'est plus un gel. Restent
  ~45 ms de lecture-découpe et ~30 de chemins, planchers de ce trajet
  tant que l'ouverture lit la playlist entière.*
  *Reste ouvert, devenu le pire : la liste des playlists, 99,5 ms —
  elle lit chaque fichier en entier pour compter ses pistes. Les
  chapitres d'un livre ne sont toujours pas mesurés.*
  *29/12 : le compte gardé d'une ouverture à l'autre, **59,4 ms** au
  pire sur quatre ouvertures après un démarrage ; 103,8 ms quand un
  fichier de 226 Ko a changé et doit être recompté. Ces 59,4 ms ne
  sont pas décomposés. Le pire appui mesuré de ce trajet redevient
  l'ouverture d'une grande playlist (92,1 ms).*
- ~~**Lancer un morceau disque éteint** (23/12) : SELECT sur une piste
  comme premier geste gèle 0,50, 0,53 et 1,08 s. Déduit du code : l'arrêt
  avec son fondu, puis la création de la file, qui écrit sur le disque
  dans l'appui, derrière son réveil. Même piste que le fondu ci-dessous :
  ouvrir Now Playing tout de suite, arrêter et créer la file à la fin de
  l'animation.~~ Corrigé le 23/12 (`launch_ask`, `launch_run`). Confirmé
  sur l'appareil le 23/12.
- ~~**Le fondu de sortie gèle l'appui** (23/12) : lancer un morceau
  par-dessus un autre attend le fondu du cœur, 0,4 s, avant que rien ne
  bouge. Le fondu est voulu ; piste : le laisser jouer pendant
  l'animation d'ouverture, l'arrêt et la file d'attente à sa fin.~~
  Corrigé le 23/12, même changement. Confirmé sur l'appareil le 23/12.
- ~~**Une piste de playlist gèle encore son appui** (23/12) : 509 ms disque
  éteint. Ses tags sont cherchés dans la base par un chemin sans volume,
  que la copie RAM n'a pas ; la recherche relit alors le tag des chemins
  sur le disque.~~ Corrigé le 23/12 (`find_index` : la copie RAM fait
  foi). Confirmé sur l'appareil le 23/12.
- ~~**Lancer depuis une playlist : la vignette vole vers Now Playing**
  (idée du 23/12) : la vignette de la ligne partirait vers la pochette
  de Now Playing, comme le fait la pochette d'en-tête d'un album.
  Aujourd'hui la pochette monte en fondu.~~ Fait le 26/12 (`art_fly_ok`,
  détail dans CHANGES.md), partout où la ligne montre la même pochette
  que Now Playing.
- ~~**Les pistes jouées depuis une playlist ne sont pas reconnues par la
  base** (23/12, lu dans le code) : leur chemin n'a pas de volume
  (`/Music/…` contre `/<HDD0>/Music/…`), la recherche par chemin échoue.
  Conséquence probable, non vérifiée : ni compteur d'écoutes ni « Recent »
  pour elles. Piste : comparer les chemins sans leur volume.~~ Corrigé le
  23/12 (`tc_path_rel`). Confirmé sur l'appareil le 23/12 (cinq pistes
  d'une playlist avec compteur et date d'écoute dans la base).

- ~~**Naviguer dans la bibliothèque pendant l'indexation gèle la
  boucle**~~ (27/12) : un « back » a tenu `handle` 15,4 s, une
  recherche lisant les index sur le disque pendant que la copie RAM
  était sortie pour le commit. Corrigé le 27/12 : les colonnes de la
  bibliothèque attendent vides dans cette fenêtre et se refont dès que
  la copie revient (CHANGES.md « Naviguer pendant l'indexation »).
  Confirmé sur l'appareil le 27/12 (2 différés au journal, navigation
  vivante, listes remplies à la fin).
- **La reprise au démarrage pendant l'indexation fige la boucle**
  (27/12) : `resume_find()` tourne dans « after » et lit playlist et
  tags sur le disque ; pendant le commit du démarrage : 4,7 s figées
  (up=20 s), premier son à 5,2 s. Même famille, autre voie — la
  différer ou la passer en tâche de fond comme les colonnes. Les
  chargements à fichiers (playlists, podcasts) disputent aussi le
  disque au scan (~1 s dans `handle` à up=4 s), jugé tolérable.
- **Le son saute pendant un commit** (27/12, même protocole) : tampon
  de lecture à 0/49 Mo pendant le commit, coupure entendue peu après
  l'apparition de la jauge. Le commit emprunte toute la RAM libre et
  le disque : le re-remplissage ne suit plus. Pistes : laisser au
  commit moins que toute la RAM libre quand l'audio joue, ou remplir
  le tampon avant de céder le disque au commit. Cœur, pas interface.

## Audit (27/12)

- `AUDIT.md` : audit en lecture seule du fork, carte de `shell.c`,
  concurrence, modifications du tronc, outillage, documentation. La
  suite de travail proposée est son §9 ; décisions déjà prises :
  - Sujets et corps de commit en anglais (règle d'`AGENTS.md`
    confirmée le 27/12) ; les 16 commits en français ont été réécrits.
  - Les autres cibles sont abandonnées pour l'instant (pas de garde
    `HAVE_SHELL` à poser avant publication ; le code du tronc reste
    consultable pour en supporter d'autres plus tard).
  - Les trois défauts du §3 (lancement pendant un commit de la base,
    réveil perdu) et `install.sh` sont corrigés le 27/12 (CHANGES.md
    « Lancer pendant un commit de la base »).
  - Budgets de performance (§9.3) posés le 27/12 : `frames.txt` v1
    avec une ligne `budget v1:` à clés, seuils dans `budgets.conf`,
    verdict par `verdict.sh` (CHANGES.md « Des budgets de
    performance »).
  - Scénarios au simulateur (§9.4) posés le 27/12 : `scenarios.sh`
    run/bless, bibliothèque inventée (`fixture.py`), horloge et
    batterie épinglées par la fifo, cinq scénarios graines issus de
    bugs passés, 15 captures de référence identiques au pixel sur
    deux runs complets (CHANGES.md « Des scénarios au simulateur »).
    La croissance est à la demande : un bug échappé ou un nouveau
    comportement gagne son scénario, rien d'autre.
    - ~~**À corriger** : la capture `about/01-about` n'est pas
      déterministe — la valeur de la ligne Version défile, et deux
      relevés du même binaire donnent des pixels différents (constaté
      le 27/12 sur le dépôt intact, écart confiné à la ligne de la
      valeur, 59x10 px). Rendre la capture insensible (cadrage, ou
      texte arrêté pendant la pose) puis bénir une fois.~~
      Corrigé le 28/12, et le diagnostic était faux : rien ne défile.
      Trois relevés du même binaire sont identiques au pixel ; ce qui
      change, c'est le binaire — la valeur (hash du commit, « M » d'un
      arbre modifié, jour) est calée à droite, donc sa largeur déplace
      son début (x=86 dans la référence, x=95 le 28/12). La capture
      s'arrête maintenant à x=80, avant la valeur.
  - Doc technique et consignes (§9.5) posées le 27/12 :
    `ARCHITECTURE.md` (modèle d'exécution, carte de `shell.c` par
    bannières, contrat du cœur, builds, mesure), `DECISIONS.md`
    (29 décisions en registre), consignes dures dans `AGENTS.md`
    (CHANGES.md « La doc technique et les consignes de
    contribution »).
  - Préparation du découpage (§9.6) posée le 27/12, les quatre
    bloqueurs du §4.3 levés en trois commits : une phase explicite
    pour le lancement (`LP_*` + `seen`, les trois drapeaux croisés
    supprimés), l'état de l'interface dans `struct shell_ui ui` avec
    l'ordre de priorité des entrées écrit et un en-tête interne
    (`shell_internal.h`), la mesure dans `stats.c`/`stats.h` avec la
    garde du son (`ui.art_hold`) sortie de `snd_req`. `shell.c` :
    18 158 → 17 649 lignes.
    - **Relevé d'appareil du 27/12** (build de ces trois commits,
      384 s de session) : `sound_max_ms` 750, `launch_max_ms` 437,
      `ready_drops` 0, `drive_resets` 0 — dans les clous ;
      `verdict.sh` sort 1 sur quatre clés : `freezes` 5 (budget 0),
      `gap_max_ms` 64 (60), `cover_wait_max_ms` 596 (500),
      `cover_late` 1 (0). Les cinq gels sont tous du temps `handle`
      (345 ms une fois, puis 110 à 213 ms) et tombent sur des
      chargements de liste que cette session a été la première à
      jouer : `playlists 121,7 ms`, `genres 57,8 ms`, `playlist
      tracks 56,8 ms` — c'est le défaut connu « L'appui direct qui lit
      le disque éteint » (23/12), pas une régression du découpage :
      les trois commits ne touchent ni `handle()`, ni les chargeurs,
      ni l'ordonnancement des pochettes (les seules lignes ajoutées
      sont des déclarations, la phase du lancement et le câblage de la
      mesure). L'attente de pochette de 596 ms tombe au même moment
      que la marche de la grille sur 503 albums (son plus long travail
      en travers : 187 ms), premier démarrage après installation.
      Les budgets ne bougent pas.
    - **A/B appareil du 27/12, fait** (le build d'avant le découpage,
      `e63b4a1f21`, compilé dans un arbre à part et installé, puis le
      build actuel, même protocole : démarrage, lancement d'un album,
      30 s sur Now Playing, 10 s de défilement, rebranchement) :
      avant `freezes 0, gap 58, son 630, lancement 223, attente de
      pochette 39` ; après `freezes 2, gap 60, son 660, lancement 203,
      attente 21`. Les deux gels du build actuel sont au **démarrage**
      (`up=6s`, `up=7s`), rien ne jouait : du dessin pur, 92,9 et
      92,6 ms, passes de 101,0 et 100,0 ms — juste au-dessus du seuil
      du journal.
    - **Contre-épreuve, seuil abaissé à 50 ms** (les deux builds
      recompilés pour l'occasion, protocole réduit : démarrage puis
      20 s d'accueil sans rien toucher) : **aucune passe au-dessus de
      50 ms, ni avant ni après**, chiffres identiques des deux côtés
      (`gap_max 42`, attente de pochette 21 et 22, image la plus
      chère 40,9 ms, grille `0 saves`). Conclusion : le découpage ne
      change pas le coût du dessin ; les deux images à ~93 ms du
      relevé précédent tiennent à l'état du démarrage — la grille y
      enregistrait des tuiles neuves (`1 saves`) pendant un scan de
      base deux fois plus long (4 070 ms contre 2 030). Les trois
      commits ne touchent d'ailleurs aucune ligne du dessin hors
      renommages.
    - **Reste ouvert** : les premières images de l'accueil peuvent
      coûter ~93 ms quand la grille compose ses tuiles pendant que la
      base travaille. À reprendre avec la vague `grid.c` (G3), le
      journal des gels sous la main.

### Le découpage, vague par vague (§9.7)

Règles de toutes les vagues, sans exception :

- une vague = un fichier nouveau = un commit ;
- les fonctions déménagent **verbatim** : `static` conservé quand le
  nouveau fichier est leur seul lecteur, sinon prototype dans
  `shell_internal.h` — surface minimale, et déplacer un helper vaut
  mieux que l'exporter ;
- les compteurs suivent leur logique (règle d'`AGENTS.md`) : ils
  partent avec le code qu'ils mesurent, `stats.h` les déclare pour le
  journal ;
- scénarios 15/15 **sans bless** : un pixel qui bouge est un bug du
  refactor, pas un changement d'apparence ;
- installation sur l'iPod et `verdict.sh` à la fin de chaque groupe ;
- chaque vague commence par **relire ses bannières** dans `shell.c` :
  les numéros de ligne de cette feuille de route périment, les
  bannières non.

**G1, les écrans autonomes** (8 vagues, le plus facile d'abord) :
`clock.c` (bannière Time & Date), `diskuse.c` (Storage ; nommé ainsi
parce qu'un `shell/storage.h` masquerait le `storage.h` du cœur pour
tous les fichiers du dossier), `trackinfo.c`
(Track Info), `legal.c` (Legal Notices), `keyboard.c` (keyboard),
`langs.c` (languages), `eq.c` (Equalizer + audio effects),
`usbscreen.c` (USB screen + restart + charging screen ; **les splashes
du cœur y restent exclus** : ils sont soudés à `empty_screen`,
`boot_status` et `shell_shutdown`, donc ils partiront avec les points
d'entrée, en G6). → jalon.

`langs.c` (languages) est **repoussé après G4** : l'écran ne fait que
95 lignes mais il s'appuie sur `cols`/`depth`/`arenas`,
`reset_column`, `col_place`, `start_level`, `header_for` et les
arènes — une douzaine de symboles du tronc que G4 et G6 déplacent de
toute façon. L'extraire avant eux reviendrait à hisser la navigation
entière dans `shell_internal.h` pour un seul petit écran.

**G2, les pochettes** : `art.c` (bannières album art … full-size
covers, ~2 300 lignes, la tâche des pochettes avec). → jalon.

**G3, mise en page et grille** : `layout.c` (home layout … layout per
level, arithmétique pure), `grid.c` (la grille de pochettes du panneau
Music et la part `hg_*` de drawing: home). → jalon.

**G4, listes, chargeurs, playlists** : `genres.c` (`genre_*`),
`loaders.c` (les sept chargeurs + `load_column` + `load_tags` ; les
tampons `tcs_buf`, `fn_buf`, `sub_buf`, `uniqbuf` déménagent avec eux,
leur contrat « UI thread only » en commentaire), `playlists.c`
(bannière playlists … Music › Recent + making playlists). Puis les
**tests PC des playlists** (§9.8) : harnais `tools/ipod6g/tests/`, à
concevoir dans sa propre séance. → jalon. *Fait le 28/12 : 69 cas,
huit mutations vues échouer. Le plan d'audit est épuisé.*

**G5, le dessin** : `drawlist.c` (drawing: lists … scrolling text),
`npdraw.c` (drawing: Now Playing panel + quick screens), `queue.c`
(the queue, avec Now Playing). → jalon.

*Livrée le 28/12, en quatre fichiers et non trois* : `drawlist.c`
aurait porté la barre d'état, l'en-tête et les toasts sous un nom qui
ment, parce que la région « drawing: lists … scrolling text » mêle les
rangées et le cadre qui les entoure. Donc `rows.c` (la rangée et la
colonne) et `chrome.c` (barre d'état, titre, en-tête, barre de la
base, toasts). De même, `node_path`/`node_art`/`node_hero`/`draw_art`
sont restés dans `shell.c` : ils lisent `struct node`, donc ils
partiront avec le graphe de scène en G6.

**G6, le noyau, en dernier** : `scene.c` (scene graph + full frame +
navigation), `input.c` (`handle()` + context menus: building + Add
Tracks: checking + Up next's menu + home) — c'est là que naît
l'`enum focus` avec `focus_top()`, la cascade de `handle()` étant
réécrite ; `run()` et le lancement restent dans `shell.c`. → jalon
final, avec relevé complet.

*Livrée le 28/12, en six fichiers et sans l'`enum focus`.* Deux
fichiers hors plan : `shows.c` (podcasts et livres — sans lui,
`input.c` tirait une trentaine de symboles à travers l'en-tête
partagé) et `langs.c` (repoussé depuis G1, sorti une fois sa
navigation déplacée). **L'`enum focus` n'est pas né** : la cascade de
`handle()` est une chaîne d'offres, chaque palier pouvant décliner et
laisser l'appui tomber plus bas, et `focus_top()` n'aurait eu aucun
consommateur exactement équivalent. L'introduire aurait voulu dire
réécrire la logique dans la vague faite pour ne rien réécrire. Le
commentaire de précédence de `shell_internal.h` reste la description,
et elle est juste. *Si quelqu'un veut l'`enum focus` un jour, c'est
un changement de comportement à défendre pour lui-même, pas un
sous-produit d'un déménagement.*

### Le découpage est clos : 18 158 → 3 299 lignes, 25 modules (28/12)

Le relevé final est un **FAIL sur trois clés**, et aucune des trois
n'est imputable au découpage.

| clé | G1 | G5 froid | G6 | budget |
|---|---|---|---|---|
| freezes | 0 | 6 | 10 | 0 |
| cover_wait_max_ms | 230 | 448 | 504 | 500 |
| cover_late | 0 | 0 | 1 | 0 |
| gap_max_ms | 54 | 51 | **41** | 60 |
| sound_max_ms | 650 | 640 | 1400 | 1500 |
| launch_max_ms | 235 | 183 | 516 | 700 |

**`sound` et `launch` n'ont pas régressé : le protocole a changé.**
G1 n'avait qu'un démarrage, depuis le silence. Le seul comparable ici
est celui d'`up=22s`, à 900 ms ; les trois autres coupent une piste en
cours, ce qui coûte structurellement plus cher (le cœur vide son
tampon de 49 Mo avant de recharger). **Relever ces deux clés sans
distinguer les deux cas n'a pas de sens** — une version du budget qui
les sépare serait plus honnête que celle qui les confond.

Les dix gels : **quatre `home-panel`** (78,6 et 79,1 ms, la troisième
et la quatrième mesure de la même constante), **quatre sur l'appui**
dont le pire bat tous les précédents (`enter 412ms`, et
`playlist tracks 412.2` dans le même relevé — une grosse playlist,
chargement linéaire et bloquant), et **deux événements que les
relevés précédents n'avaient pas montrés** :

- `up=217s` : `lcd 105.5` — ni dessin ni appui, le transfert vers
  l'écran pendant un lancement. Le détail dit `transfer 720.1 old,
  not seen ending` : le bus DMA de l'écran est partagé avec le
  disque, qui chargeait le codec. *Pas instrumenté comme tel.*
- `up=57s` et `59s` : 159 et 113 ms, **tous les postes à zéro**. La
  passe n'a rien fait. Du temps pris hors de la boucle pendant le
  remplissage du tampon audio ; le journal ne sait pas le nommer.
  *Un poste « hors boucle » manque à la ligne d'un gel.*

`cover_wait 504` dépasse de 0,8 % à cause d'une pochette hors cache
(`1 decoded, max 822.0 ms`) ; `cover_late=1` est la conséquence du
même décodage. Le même build tenait 226 ms la veille, caches chauds.

**Ce qui prouve que le découpage est neutre** : `gap_max_ms` à 41, son
meilleur relevé de toutes les séances, `ready_drops` et
`drive_resets` à zéro, `deferred=0`. Ce sont les clés qui mesurent la
structure de la boucle, et c'est elle qu'on a démontée.

#### Le jalon de G5 : FAIL sur `freezes`, deux causes nommées (28/12)

Trois relevés sur l'iPod après G5 (builds identiques sauf le
troisième, qui ajoute le nœud le plus lent à la ligne d'un gel).
Toutes les autres clés passent, et s'améliorent : `sound 640`,
`launch 183`, `gap_max 42`, `cover_wait 226` une fois le cache chaud.

| | froid | chaud | isolé |
|---|---|---|---|
| freezes | 6 | 4 | 1 |
| gels `handle` | 4 | 3 | 0 (aucun appui) |
| gels `draw` | 2 | 1 | 1 |

**Aucune des deux causes n'est imputable au découpage** : le code des
deux chemins a été déplacé verbatim, et les deux existaient au relevé
de G1 — le protocole d'alors ne les avait pas déclenchés.

1. **L'appui qui lit le disque** (130 à 228 ms, 3 à 4 par session) —
   le défaut §9.8, plus large que documenté. `handle 129.6` est
   exactement `playlists 129.5` du relevé des chargements : la boucle
   ne rend la main qu'après le chargement de la liste. Les deux pires
   ne sont pas des chargements mais des écritures : 194 ms après
   « add tracks done », 228 ms au retour. **Correction : la
   transition part sur l'appui, la colonne se remplit pendant qu'elle
   joue.** Touche `playlists.c` et `loaders.c`, que G4 a isolés.
   *Reporté après G6.*

2. **Les retournements de la grille d'accueil** (78 ms, 1 par
   session). `grid.c:62` autorise trois retournements simultanés, et
   une face qui tourne passe par `hg_flip_cover`, qui mélange
   **pixel par pixel** (`blend_at`) le trapèze de la perspective :
   environ 10 000 appels scalaires par tuile, contre une passe de
   `scale_cover` par rectangle pour une tuile au repos. À `up=11s` la
   série de démarrage remplace d'un coup les tuiles du fichier de
   boot. Deux corrections possibles, non exclusives : échelonner les
   retournements (un à la fois — une ligne dans `hg_step`, pic vers
   45 ms, série trois fois plus lente), ou réécrire `hg_flip_cover`
   en tracé par colonnes dans le style de `scale_cover` (garde
   l'animation, gain plus large). **Fait le 29/12** : `hg_flip_cover`
   ne divise plus par pixel, une série coûte ce que coûte le repos
   (10,5 ms l'image au pire).

3. **Le fond, à ne pas perdre de vue** : le panneau d'accueil coûte
   déjà **33 ms par image au repos**, pour un budget d'image de
   23 ms — 22 tuiles passées à `scale_cover` à chaque image. La
   grille ne tient ses 42 im/s que parce que l'écran n'est pas
   redessiné en entier à chaque passe. Un cache de la grille composée
   (une seule surface, décalée au défilement) est la piste évidente ;
   elle n'a pas été chiffrée. **Fait le 29/12, autrement** : les
   tuiles ne passent plus par `scale_cover` (`hg_tile_cover`), le
   panneau coûte 7 à 8 ms au repos. Le cache n'a plus d'objet.

Le budget `freezes=0` **n'est pas élargi** : un appui qui fige l'écran
deux dixièmes de seconde se voit, et ces deux chantiers sont la
raison d'être du budget.

#### Relevé du 28/12 (après le passage en `static`) : trois gels pas encore nommés

Toutes les clés passent sauf `freezes` = 6, pire 666 ms — le niveau du
relevé à froid de G5. Trois des six sont la cause 1 ci-dessus, au
chiffre près : `handle 112.1` = `chapters 111.7`, `handle 110.6` =
`playlists 110.5`, `handle 97.0` = `playlist tracks 96.8`. Les trois
autres n'entrent dans aucune des deux causes nommées :

1. **Up next ouvert juste après le démarrage : 666 ms** (`up=6s`,
   après « queue open »). Tout est dans le dessin : `draw 663.7`,
   nœud le plus lent `queue 657.5`. `queue_fill` nommait 32 lignes
   d'un coup depuis le dessin, par `playlist_get_track_info`, qui lit
   le fichier de la playlist tant que le cœur n'a pas résolu ses
   références (quelques secondes après un départ, et dictionnaire des
   dossiers construit). *Corrigé et confirmé sur l'appareil le 28/12
   (CHANGES.md « Up next ne lit plus le disque depuis le dessin ») :
   `freezes` 0 sur le même trajet.* Deux lectures du même genre
   restent dans le dessin ou dans l'appui, sans garde sur la copie en
   RAM : `review_fill` (Add Tracks, sélection passée en revue) et la
   passe des têtes de playlists (`load_playlists`).
2. **Un réglage changé : 412 ms** (`up=110s`, après « setting »,
   `handle 402.6`). L'appui fait tout sur place : le rappel du
   réglage, `settings_save()`, `pal_apply()`, `load_fonts()`. Lequel
   des réglages, le relevé ne le dit pas. *À instruire : nommer le
   réglage dans la marque de session.*
3. **Fermeture de Now Playing : 112 ms** (`up=11s`, après « np
   close »), ni dans l'appui ni dans le dessin : `lcd 61.2`,
   `after 41.0`. *À instruire.*

Rien de cela n'est imputable au passage en `static` (aucune
instruction n'a changé) ; le protocole des relevés de G5 n'ouvrait
pas Up next au démarrage et ne touchait pas aux réglages.

Le relevé d'après la correction d'Up next (28/12, démarrage avec
reprise puis Up next) laisse deux choses à instruire :

- **Une vignette hors cache met 5,4 s à se décoder au démarrage**
  (`1 decoded, max 5419.1 ms`), contre 0,7 à 0,8 s aux relevés
  précédents : le lecteur de son tient 65 % du processeur (tampon à
  3 Mo, priorité 12 à 13) pendant que la base balaie le disque. Le
  travail du chargeur ne s'interrompt pas : une pochette du cache a
  attendu 532 ms derrière (budget 500 ; `cover_late` 1 pour 0).
  *À instruire : un décodage qui cède la main à une lecture du cache,
  ou qui attend la fin du rattrapage du lecteur de son.*
- **Le pas d'Up next le plus lent : 50,8 ms**, lecture la plus lente
  0,1 ms. Le temps est hors de la lecture chronométrée :
  *[INFÉRENCE]* l'attente du verrou de la playlist dans
  `playlist_track_cached()`, derrière la lecture d'un autre fil.
  *À chronométrer : étendre la mesure de la lecture à cet appel.*

#### Laissé le 29/12, après les gels des marques et la grille d'accueil

1. **L'état différé se perd à SELECT+MENU** (réinitialisation
   matérielle, le firmware n'est pas averti) : point de reprise,
   réglages, compteurs de lecture. Les marques d'épisode ne le sont
   plus (CHANGES.md « Marquer une émission entière… »). *À auditer :
   ce qui n'est écrit qu'à l'extinction, et ce qu'un geste explicite
   devrait écrire tout de suite.*
2. **Les deux gels ci-dessus pas remesurés** : un réglage changé
   (412 ms), la fermeture de Now Playing (112 ms). Aucun relevé du
   29/12 ne passe par eux.
3. **L'ouverture** : à chaque démarrage la ligne `open` montre une
   image dessinée en 32 ms, dont 26 de pochette (nœud `cover` 28,9),
   pour un budget de 23. *À instruire.*
4. **Modifier une grande playlist gèle une seconde** : 1 071 et 981 ms
   dans l'appui, relevé du 29/12, pendant qu'une piste était retirée
   puis une autre déplacée dans une playlist de 3 017 pistes (226 Ko ;
   le fichier a bien perdu une piste dans cette session). Attribué par
   recoupement, aucune ligne du journal ne nomme `pl_rewrite()`.
   Déduit du code : la réécriture copie piste par piste, un
   positionnement, une lecture et une écriture de quelques dizaines
   d'octets pour chacune (`pl_copy()`), là où l'ouverture lit par
   blocs de 16 Ko. Pas de mesure d'avant le renommage par-dessus.
   *29/12, fait : copie par suites contiguës. Relevé suivant, même
   playlist : pire gel 381 ms, cinq entre 333 et 381 ms (trois dans
   la liste au repos, deux à un retour). Reste à instruire : ces
   gels ne sont pas attribués. Deux candidats — ce que l'appui fait
   encore autour de la réécriture (le fichier parcouru pour ses
   étendues, copié, puis relu pour la liste, 88 ms à lui seul), et
   la reprise de l'accueil, qui a mis 313,8 ms à lire la playlist
   (ligne `home:` du journal). Chiffrer la réécriture au journal
   d'abord.*

5. **« Couldn't create it » en enregistrant Up next** (vu le 29/12 sur
   l'appareil) : Save as Playlist, quand Up next est lui-même une
   playlist, échoue avec ce seul message. Il vient de `pl_create()`,
   dont l'ouverture du fichier a été refusée ; ni le nom tapé ni la
   raison ne sont connus. *À instruire : reproduire, lire pourquoi
   l'ouverture échoue dans ce cas et pas depuis un album, puis dire
   la raison à l'écran. Ce peut être un défaut et pas seulement un
   message.* **Non reproduit le jour même** : toutes les créations
   refaites de la même façon ont réussi. Laissé là ; à rouvrir si
   ça revient.

6. **Le scénario `storage` est instable** (vu le 29/12) : sur le même
   binaire, `01-kinds` passe trois fois et diffère trois fois, de 19
   pixels à 9 niveaux sur 255 au plus, répartis sur les deux lignes.
   Déduit : un fondu pas tout à fait fini quand la capture tombe, le
   parcours du disque dépendant de la charge de l'hôte. Depuis quand,
   non établi : la porte complète n'avait pas tourné depuis le matin.
   *À instruire : attendre la fin du parcours plutôt que trois
   secondes.*

7. **Up next gèle sur une piste d'une très longue playlist** (vu le
   29/12 sur l'appareil, une fois, build des redites d'avant leur
   commit) :
   une piste lancée « au milieu » d'une playlist de 3 015 pistes, Up
   next demandé — l'écran figé plusieurs secondes, le son continuant ;
   puis la ligne sélectionnée seule, nommée, sans pochette, rien
   autour ; les titres des autres bien plus tard ; aucune pochette en
   deux minutes ; la molette sans effet sur la liste, mais le
   rétro-éclairage répond ; le câble USB sans effet. Réinitialisation
   matérielle : le journal de la session est perdu.
   - **Reproduit au simulateur, en partie** : une file de plus de
     pistes qu'Up next n'a de rangées ouvrait sur sa dernière rangée,
     sous le nom d'une autre piste, rien après, la molette butant là.
     Corrigé (CHANGES.md, « Up next sur une file plus longue que ses
     rangées »). Ne joue que si la piste était au-delà de la 1 958e
     environ (capacité déduite de celle du simulateur, 1 501 rangées),
     et n'explique ni le gel, ni l'absence de pochettes, ni l'USB.
   - **Non reproduit** : le gel. Cinq lancements au simulateur (file
     gardée ou non, copie RAM ou non, piste avant et après la limite) :
     aucun gel, lignes nommées, pochettes là. Le simulateur n'a ni
     priorités ni attente du disque.
   - **Lu, sans conclure** : des pistes sans pochette sous leur nom
     veulent dire que la base ne répondait pas (`queue_step()` n'a pas
     demandé leurs titres) ; son fil est aussi de ceux qui doivent
     répondre au câble. Un redémarrage précédait de peu (étape 4 de la
     vérification) : copie RAM pas encore chargée, cache des dossiers
     en construction, premier remplissage du tampon audio. Aucun des
     changements du jour n'est sur ce chemin d'après la lecture, sauf
     `queue_new()` (renommage par-dessus) ; rien ne le désigne.
   - *À instruire : le refaire deux fois, juste après un démarrage
     puis deux minutes après ; noter le numéro de la piste (« N of
     3015 ») ; au gel, brancher le câble et attendre deux minutes
     avant toute réinitialisation, le journal ne s'écrivant qu'au
     branchement. S'il faut encore réinitialiser : écrire la ligne
     d'un gel au moment où il finit, pas au branchement.*
   - **Refait le 29/12, sans gel** (`frames-1229w.txt`, build de la
     fenêtre d'Up next) : cinq ouvertures d'Up next, aucune au-dessus
     de 100 ms. Sur quelles pistes, le relevé ne le dit pas, et le
     délai depuis le démarrage n'a pas été noté. Cause du gel
     toujours inconnue ; laissé là, à rouvrir s'il revient.
   - **Vu dans ce relevé** : entrer dans la playlist de 3 014 pistes
     gèle 114 et 111 ms, dont 90,7 à lire le fichier dans l'appui.

#### Sonde du 29/12 : `playlists`

Première sonde de simplification (protocole :
`.agents/skills/chantecler-simplify/SKILL.md`). Trois agents — la
revue de suppression en deux moitiés, un concepteur qui n'a pas vu le
code — puis l'intégration, qui a relu chaque constat contre
`playlists.c` et ses appelants. Aucun code changé. Dix-sept constats
sont dans [FINDINGS.md](FINDINGS.md) ; trois règles découvertes dans
DECISIONS.md (32 à 34).

À faire, chaque point un commit, son filet d'abord :

1. **Les défauts, dans cet ordre** : ~~`pl_rewrite()`~~ (corrigé le
   29/12 : renommage par-dessus, décision 35 ; le même geste dans
   `pq_play()` et `queue_new()`, corrigé de même), ~~`q_save_done()`,
   `plf_step()`, `pl_append()`, `pl_name_now()`~~ (corrigés le 29/12,
   chacun derrière un cas de `t_playlists.c` vu en échec ; les
   doublons de `pl_append()` restent un choix, décision 37).
2. ~~**Le compte de pistes de la liste des playlists** (`pl_rows()`,
   99,5 ms)~~ : gardé, en cache par taille et date du fichier
   (décision de l'utilisateur, 29/12 ; décision 36), derrière le
   scénario `playlists`.
3. ~~**Les menus retraits**~~ : faits le 29/12 (constantes définies
   deux fois, déclaration en double, borne basse écrite deux fois,
   `run` de `pl_scan()`), avec `pl_open()` et `plf_start()`.
4. ~~**Les redites**~~ : faites le 29/12. `pl_resolve()` demande à
   `pl_plain()` et perd son paramètre ; `pl_path()` rejoint
   `pl_name_path()` dans `playlists.c`, `pl_rows()` l'appelle ;
   `pl_paths()` passe par `pl_keep()` ; `qm_open_for()` lit
   `n_playlists`.
5. ~~**`plload_log()` et `dir_key()` ensemble**~~ : `track_key()`
   appelle `dir_key()`, et la mesure voit maintenant l'ouverture faite
   la base occupée. La dépendance d'`art` envers `playlists` reste :
   voir plus bas.
6. ~~**Sans filet**~~ : l'ajout à une playlist (`pick_open()`) et le
   déplacement d'un groupe (`grp_lift()`) ont leur scénario depuis le
   29/12, `plgroup` (pixels, et le contenu des deux fichiers). Derrière
   lui, « la rangée qui tient lieu du groupe déplacé » ne s'écrit plus
   qu'une fois : `grp_row()`.

La sonde de `playlists` est close : plus aucun constat ouvert.

Écarté en appliquant, pour ne pas le refaire :

- `load_keep()` prenant le critère de `pl_reload()`, de `pl_sync()` et
  de `recent_sync()` : lu le 29/12, non fait. Les quatre partagent
  trois lignes (`load_column()`, la recherche, `col_place()`) ; ce qui
  diffère est l'identité gardée avant la relecture — un nom, un
  fichier et une position, une clé, un rang de Recent — et son test.
  Un prédicat et son contexte par appelant pèsent plus que les trois
  lignes rendues.
- Défaire la dépendance d'`art` envers `playlists` : essayé le 29/12.
  `dir_key()` dans `art.c` et l'appel de `plload_log()` dans
  `loads_log()` retirent une paire mutuelle et ajoutent deux arêtes
  sur un cycle (`queue` vers `art`, `stats` vers `playlists`) :
  `deps.py check` le refuse, à raison. Défait. L'autre sens a passé
  le 30/12 : `dir_key()` et les trois autres clés dans `loaders.c`.
- Sortir `loads_log()` et `sound_log()` d'`art_log()` : leur place
  dans le journal est voulue (CHANGES.md, vague G2), et `art` garde
  `stats` pour six autres symboles.
- `addt_close()` recompte encore par `pl_count()` : le prendre à la
  colonne suppose la ligne New Playlist, que `load_playlists()` omet
  quand la mémoire manque.
- Les deux tampons statiques de 260 octets (`pick`, `pl_reload()`) :
  en variable locale ils pèsent sur la pile au-dessus de
  `load_column()`, pour 520 octets de RAM rendus.

Écarté à la vérification, pour ne pas le rechercher :

- La conséquence annoncée pour `plf_start()` (lignes restées sous
  leur nom de fichier) : les entrées déjà parcourues ont nommé leurs
  lignes. Le constat reste, en P3.
- Les contrôles de `lseek()` dans `pl_scan()` et `pl_copy()` : une
  faute du disque est un état ordinaire.
- Les bornes de `psel_has()` et `psel_set()` : inatteignables, mais
  elles gardent un tableau d'un kilo-octet pour une comparaison.
- `pl_hs` et la table de `plf_step()` ne font pas doublon (décision
  33). `lift_start()`, `pl_copy()`, `pl_rewrite()`, `db_pass()` : leurs
  paramètres varient tous.
- `plf_step()` et son budget passé par un seul appelant : la forme est
  celle de `queue_step()`, que son test fait varier. Une possibilité
  non testée, pas une généralité de trop.
- Six exports sans autre appelant que le test hôte : c'est sa couture
  (décision 34).
- `q_save_done()` laissée dans `playlists` malgré `qm_reset()` : la
  déplacer exporte `pl_create()`, un symbole de plus pour une arête de
  moins.
- `n_playlists` reste dans `shell.c` : chez son seul lecteur, il
  fermerait deux cycles.
- Le prologue d'arène répété par quatre chargeurs : AUDIT2 §5 l'a déjà
  jugé faible.
- `plf_row()` et son repli : ni prouvé mort ni prouvé vivant quand
  `lift_step()` permute les lignes pendant la passe. Question ouverte.

Les quinze propriétés du concepteur, contre le code : violées — 2
(le catalogue relit tout), 5 (`pl_rewrite()`), 9 (`pl_append()`) ;
violées par choix, et connues — 6 et 7 (le catalogue, une playlist
ouverte, une réécriture se font dans l'appui, disque éteint compris :
ce sont les gels mesurés plus haut) ; 3 en partie (décision 32) ;
tenues — 1, 4, 8, 10 à 15, dont 8 par la discipline des appelants
(ARCHITECTURE.md §3) et 12 par `menu_confirm()`. Son dessin (un
fichier d'accompagnement pour les comptes et les clés de pochettes,
une table d'offsets, un seul travail en cours) n'est pas repris : il
suppose des lectures par tranches que le reste de l'interface ne
fait pas pour ses listes.

#### Sondes B du 29/12 : `input`, `art`, `shell`

Trois re-dérivations à l'aveugle, dans cet ordre, lues à
`96a7ba8d72`. Pour chaque module : un dossier d'exigences tiré des
seuls documents, un concepteur qui n'a eu que lui, puis un relecteur
qui a confronté son dessin au code, propriété par propriété ;
l'intégration a relu contre le code ce qui comptait et rejoué au
simulateur ce qui pouvait l'être. Aucun code changé. Vingt constats
dans [FINDINGS.md](FINDINGS.md), douze règles découvertes dans
DECISIONS.md (39 à 50), et quatre phrases fausses corrigées dans les
documents qui décrivent le code.

Reproduit au simulateur, sans toucher au code :

- Deselect sur une rangée à moitié cochée d'Add Tracks abîme la liste
  (`at_group()`).
- Time & Date ouvert au branchement USB : au retour l'accueil
  s'affiche et la vue garde la molette. Le clavier ouvert au
  branchement revient par-dessus l'accueil, et sa validation lit un
  niveau qui n'existe plus (`open_home()`).
- Après Track Info ouvert depuis le menu d'Up next, le premier SELECT
  est perdu (`qm_act()`).
- NEXT hors de Now Playing ne change pas de piste (`handle()`).

À faire, chaque point un commit, son filet d'abord :

1. ~~**Les quatre défauts vus** : `at_group()` derrière `tristate`
   prolongé ; `open_home()` derrière `usb` prolongé ; `qm_act()`
   derrière `queue` prolongé ; PREV et NEXT après ta décision.~~
   Corrigé le 29/12, chacun derrière son scénario vu en échec sur
   l'ancien code ; PREV et NEXT changent de piste partout (décision
   51, scénario `skip`). Appareil (29/12) : confirmé par
   l'utilisateur.
2. **Les défauts lus, à prouver sur l'appareil** : `load_column()` et
   `show_mark()` pendant un commit, `menu_enqueue()` sur une liste
   différée, `stor_pass()`. La garde du premier son (`hero_load()`)
   est posée depuis le 30/12.
3. ~~**La file précédente** : `pq_play()` et ses fenêtres, puis
   `load_recent()` et les siens hors du noyau, vers le module de la
   file. D'abord le test hôte de l'échange : `t_queue.c` compile déjà
   `queue.c`, et les renommages coupés en route sont son espèce.
   Coût connu : une arête de `queue` vers `art` pour les clés des
   pochettes, à justifier dans le commit ou à éviter en passant la clé
   en paramètre.~~ Fait le 31/12 (CHANGES.md, « La file précédente
   rendue au module de la file ») ; l'arête `queue → art` existait
   déjà, le coût était nul. Deux fenêtres fermées sous leurs cas de
   test, vus en échec d'abord ; `rc_prev()` et `pq_gap()` restent au
   noyau, chez `ip_row()` et la géométrie des rangées, pour ne pas
   créer le cycle `scene ↔ queue`.
4. **Le fil des pochettes hors de l'état de l'interface**
   (`queue_new()`), avec la garde du premier son rendue indépendante
   de la mesure (`snd_start()`).
5. ~~**Les retraits sans risque** : trois verrous en `static`, la
   branche morte de `shell_screen()`, les trois fermetures en une
   (`run()`), les fusions d'une ligne de `menu_confirm()`. Les six
   mots de la base sont dans `shell.c` depuis le 30/12.~~ Clos le
   31/12 : les verrous le 31/12 (restes du découpage),
   `menu_confirm()` le 31/12, et `passes_stop()` + la branche morte
   en dernier (CHANGES.md, « Fermer avant de céder l'écran, en un
   mot »). La fermeture de Storage passe par la table des vues
   (`stop`), sans arête `shell → diskuse`.
6. **`home_refresh()`** : la reprise après l'image.

Les propriétés des trois concepteurs, contre le code :

- `input`, vingt-deux. Tenues : 4, 8, 9, 12, 17 à 21. Tenues par
  accident : 10 (personne ne restaure la liste sous un menu, elle
  n'est simplement pas écrite), 14 (hors des fenêtres de
  `pq_play()`). Violées : 1 et 3 (la préséance, le déplacement dans
  Up next), 2 (le verrou), 5 (ce qu'un appui lit, en grande partie
  connu et mesuré), 7 (les colonnes d'appoint), 11 (latent), 13, 16
  (l'échange relit Recent dans l'appui), 22 en partie. Par choix : 15
  (une file de podcast n'est pas gardée). Sans objet : 6.
- `art`, vingt. Tenues : 12, 20. Par accident : 1, 3, 17 (décision
  46). Violées : 2 (plusieurs mots ont deux écrivains), 4 et 6
  (`hero_load()`), 19 (c'est le fil qui règle sa priorité, pas la
  boucle ; sans effet). Par choix et connues : 5 (un travail ne
  s'interrompt pas), 14, 18. En partie : 7, 8, 9, 11, 13, 15, 16.
  Sans objet : 10 (il n'y a ni fichier par pochette ni somme de
  contrôle : décision 47).
- `shell`, vingt et une. Tenues : 7, 12, 16, 19, 21. Par accident :
  8, 11, 14, 17. Par choix : 1 (les écrans dessinés pour le cœur ont
  leur boucle), 2 (les attentes sous le logo), 5. Violées : 3
  (`queue_new()`), 9 et 15 (`stor_pass()`), 10 (quatre budgets
  s'additionnent : 8 + 5 + 8 + 8 ms), 13 (Add Tracks, par choix
  commenté), 18 (connu : des passes sans poste), 20 (`snd_start()`).
  En partie : 4, 6.

Ce que les trois dessins disent, et qui n'est pas repris :

- **Un propriétaire par bouton, de l'appui au relâchement** (`input`)
  remplacerait les quatre verrous. C'est le remède de fond du verrou
  qui fuit ; il touche toutes les branches de `handle()`, sans filet
  tant que l'accueil et Now Playing n'ont pas de scénario.
- **Une table des parties** avec ses crochets (pas, échéance, ce qui
  bouge, fermer avant de céder) à la place des noms dans `run()`
  (`shell`). Les vues l'ont déjà ; l'étendre déplace des appels sans
  en retirer (décision 49), sauf pour la fermeture, qui est le
  constat.
- **Une seule arène en pile** pour le chemin (`shell`) : les emprunts
  entre niveaux la rendent plus chère que les parts fixes (décision
  50).
- **Un fichier par pochette, avec sa somme** (`art`) : le cache se
  répare au démarrage par un autre moyen (décision 47).
- **Le fil qui abandonne un décodage** pour une lecture du cache
  (`art`) : déjà au BACKLOG (« un décodage qui cède la main »).

Écarté à la vérification, pour ne pas le rechercher :

- Deux cases de la grille pour une même tuile au démarrage : tant que
  le fichier de la grille se lit, le sac est vide et rien d'autre ne
  demande de case.
- `addt_close()` qui garerait une colonne dont la mémoire est
  réécrite : MENU au niveau 1 remonte d'un niveau, il ne ferme pas
  Add Tracks ; au niveau du menu de sortie, les rangées sont un
  tableau fixe.
- Une recherche laissée en marche au branchement qui tiendrait le
  processeur accéléré : rien ne joue après l'USB, et elle s'arrête
  d'elle-même à la première passe.
- Un bouton en file derrière l'événement USB : l'écran USB vide la
  file avant de rendre la main.
- Up next relu sous son menu quand la piste change : rien ne le
  relit, la rangée gardée à l'ouverture reste la bonne.
- Les réductions de pochettes faites sans accélérer le processeur
  (`box_scale()` pour la vignette et la tuile) : une piste de mesure,
  pas un constat.
- `art.c` qui connaît les panneaux de l'accueil pour les sauver : la
  dépendance resterait pour `sw_busy()`.
- Les titres des niveaux (`header_base()`, 170 lignes) et la
  géométrie des rangées hors du noyau : chacun ajouterait des arêtes
  vers trois ou quatre modules d'un coup.

Ce que les dossiers n'ont pas pu dire, faute de document — l'index
de ce qui reste à écrire : ce que font PLAY, PREV et NEXT hors de Now
Playing ; quel bouton pose une rangée soulevée ; les entrées de
l'accueil et quand Resume s'affiche ; ce qui revient à l'écran après
l'USB ; la taille de la pochette de Now Playing (112 px, pas 240) ;
le plafond et l'éviction du cache des pochettes (écrit depuis :
décision 59) ; l'ordre de service
du fil (écrit depuis : décision 44) ; ce que « levée » veut dire pour
le contrat du cœur ; les veilles de la batterie et du chargeur.

Corrigé dans les documents : ARCHITECTURE.md §3 (ce que le fil des
pochettes fait tourner ; le gel de 15 s n'était pas un second lecteur
de boutons) et §6 (la préséance n'est pas écrite une fois ; tout
n'est pas un mot à un seul écrivain entre les deux fils), AGENTS.md
(même phrase sur le fil), DESIGN.md (Remove dans Up next se demande
depuis le 19/12, la règle disait encore le contraire).

#### Sonde A du 30/12 : `art`

La revue de suppression, lue à 471efe7c24 : deux agents, l'un sur les
données mortes, l'état en écriture seule et les gardes d'états
impossibles, l'autre sur les indirections, la généralité et les
demi-conventions ; puis l'intégration, qui a relu `art.c` en entier
et chaque constat contre le code. Aucun code changé. Quatre défauts
et neuf retraits dans [FINDINGS.md](FINDINGS.md), deux constats de la
veille complétés, deux règles découvertes dans DECISIONS.md (58, 59)
et une précisée (46).

À faire, chaque point un commit, son filet d'abord :

1. **Le défaut vu**, une pochette ajoutée par USB qui n'apparaissait
   qu'au redémarrage : corrigé le 30/12 derrière le scénario
   `usbart`.
2. **Les défauts lus** : la base occupée prise pour une réponse, le
   remplissage qui se croyait fini et la garde du premier son (le
   point 2 des sondes B, pour sa part `art`) : corrigés le 30/12.
   `idx_set()` au plafond : corrigé le 30/12, une petite mémoire en
   RAM tient les réponses « sans pochette » (choix de l'utilisateur).
3. **Les retraits sans filet à écrire** : faits le 30/12, avec les
   six mots de la base du point 5 des sondes B. Le tampon
   d'`art_check()` : parti le 31/12 sous son filet, le scénario
   `showart`, mais pas par la coupe du constat, que ce filet refuse
   (« Écarté », plus bas) : c'est `art_decode()` qui ne déplace plus
   `art_path`.
4. **Les clés dans `loaders.c`** (`name_key()`) : fait le 30/12,
   `deps.py check` l'accepte, `art` passe de sept paires mutuelles à
   cinq.
5. **Un scénario de l'accueil d'abord** : `home`, fait le 30/12 (les
   panneaux et la pochette plein écran ; la grille tire ses tuiles au
   hasard, aucune capture ne la tient). Passés dessous : `art_get()`
   et `art_known_none()` en `static`, les paramètres, quatre redites.
   La clé du dossier dans `hg_resolve()` et les deux moitiés de
   `hg_boot_job()` : faites le 31/12, sous les scénarios `untagged`
   et `gridfile`, jugés par le relevé. Les deux mémoires d'un
   décodage plein format manqué : fusionnées le 31/12 (choix de
   l'utilisateur, décision 60), prouvées par un code temporaire.
   La lecture du cache de 140 px écrite deux fois : une seule le
   31/12 (`idx_read()`), prouvée de même. Reste une redite,
   l'écriture d'un fichier entier (`hg_save_job()`, `pp_job()`).
6. **L'ordre des sources d'une pochette** (`art_decode()`) : fixe,
   intégrée puis fichier, décidé et fait le 30/12.
7. ~~**À décider** : les deux passerelles du 21/12 (`art_check()`),
   après un relevé qui dise combien d'entrées portent encore
   l'ancienne signature.~~ Relevé le 31/12 sur l'index de
   l'appareil, lu depuis l'hôte : aucune. Retirées le 31/12
   (CHANGES.md, « Les deux passerelles du 21/12 sont retirées »).
8. **Trouvé en écrivant le filet du point 3** : l'image d'un épisode
   passe pour celle de son émission quand c'est lui qui demande
   (`art_decode()`). Filet : `showart`. Corrigé le 31/12 (CHANGES.md,
   « L'image d'un épisode ne passe plus pour celle de son
   émission »).
9. **Les six restes du cache** : réglés le 31/12 (CHANGES.md, « Six
   restes du cache des pochettes »). Un seul se provoque, la lecture
   qui échoue, prouvée par un code temporaire ; les cinq autres sont
   des fenêtres entre les deux fils, lues et non vues.
10. **L'écriture d'un fichier entier**, la redite laissée : faite le
    31/12 (CHANGES.md, « Un fichier entier du dossier des pochettes
    s'écrit à un seul endroit »). Filets : `gridfile` et
    `panelsfile`.

Aucun retrait ne fait partir un symbole entier : `reach.py without`
n'a de chiffre que pour ce qui change d'objet (236 octets pour les
trois clés, 80 pour `lead_w()`). Tout le relevé d'`art_log()` pèse
2 828 octets de code et 2 211 de texte, et reste.

Écarté à la vérification, pour ne pas le rechercher :

- **Repartir du fichier trouvé dans `art_check()`**, le remède du
  constat du tampon (« la même recherche dans le même dossier ») :
  ce n'est pas la même recherche. Celle du cœur
  (`search_albumart_files()`) va par le nom et l'album du fichier
  qui demande. Vu en échec sous `showart` le 31/12 : repartie du
  premier fichier du dossier, la vérification décode l'image qui
  porte son nom, l'écrit sous la clé de l'émission, et la trouve
  changée à la session suivante. L'état n'était pas impossible ; le
  tampon tenait une règle, écrite depuis (décision 61).
- **Le dessin qui lirait une police sur le disque** (rapporté à
  0,85) : la police de titre d'Affiche pèse 67 636 octets, plus que
  les 60 000 du plafond des polices, et passerait donc en cache de
  glyphes. Le plafond ne s'applique que sous 4 Mo de RAM
  (`FONT_HARD_LIMIT`) ; `font_load()` demande la place de 256
  glyphes, les vingt-six fichiers en ont 224 et se chargent en
  entier. La décision 46 dit maintenant à quoi tient « le dessin ne
  rend pas la main ».
- Les compteurs du relevé (`ast`, `hst`, `aw_max`, `aw_late`, ceux de
  la grille et des panneaux) : deux sont au budget, les autres sont
  les lignes que CHANGES.md cite pour ses diagnostics, ou le seul
  témoin d'un cache qui ne s'écrit pas.
- Les trois façons de chercher (`AH_ALBUM`, `AH_SHOW`,
  `AH_EPISODE`), les quatre états d'une case de la grille, les
  quatorze travaux nommés : tous posés et lus.
- Les gardes de démarrage et d'arrêt du fil (`art_start()`,
  `art_exit()`, `art_poke()`) : `show()` est rappelé sans `hide()`,
  et `art_exit()` passe deux fois au branchement.
- Tous les tests d'ouverture, de lecture courte et d'écriture des
  cinq fichiers du cache : le disque. La réparation d'`art_open()`
  est la décision 47.
- Les `strrchr()` nuls : aucun chemin n'arrive sans « / », mais les
  retirer change quatre sorties propres en quatre fautes.
- La branche vide d'`art_urgent()`, qu'aucun des deux builds ne
  compile : la retirer casse un simulateur construit sans
  `sigaltstack`, pour zéro octet sur l'appareil.
- `launch_job()` et `drive_wake_job()`, un symbole chacun vers un
  autre module : la décision 11 et l'ordre de la décision 44.
- `ui_move_us` et `ui_input_us` définis chez les pochettes, écrits
  par le noyau : ils sont chez leur lecteur, à la différence des six
  mots de la base.
- Sortir les lignes de la base d'`art_log()` : aucune arête ne part,
  et une s'ajouterait de `stats` vers `shell` une fois les six mots
  déplacés.
- Les fonctions statiques à un seul appelant : chacune nomme un pas
  d'`art_decode()` ou d'`art_job()`, déjà longs de cent lignes.
- Les paramètres d'`art_get()`, `cover_get()`, `hero_get()`,
  `blit_cover()`, `art_decode()`, `hero_load()`, `scale_cover()` :
  tous variés. Aucun test hôte ne lie `art.c` : pas de paramètre
  varié par un test seul.
- Les deux mises à l'échelle (`box_scale()`, `scale_cover()`), les
  trois hachages écrits en ligne, `hgp_gen` à côté d'`art_arrival`,
  `want_hero` à côté de `hero_pre` : des métiers différents, ou un
  choix écrit dans son commentaire.

Non repris, et pourquoi :

- **Une seule copie de la demande par travail** (`struct artwant`
  est copiée par l'appelé, par l'appelant, ou deux fois) : c'est la
  règle de la décision 46 et le défaut des pochettes échangées ; le
  simulateur n'a pas d'attente du disque, le filet serait l'appareil
  seul.
- **Les deux politiques de fichiers** : le cache de 140 et 32 px
  garde trois fichiers ouverts toute la session, le cache plein
  format ouvre et ferme à chaque accès, et son commentaire en donne
  une raison (les fichiers ouverts du cœur sont comptés) qui vaudrait
  aussi contre le voisin. Aucune coupe prouvable ; ce qui manque est
  la mesure d'une ouverture contre le budget d'attente d'une
  pochette.
- Mettre la lecture d'une tuile de la grille à la priorité de
  l'interface, comme les autres lectures du cache : une question
  pour l'appareil, pas un retrait. Depuis le 31/12 les deux passent
  par `idx_read()` ; la priorité, le compte au relevé et l'échec
  noté restent à `art_load()` seul.

Ce que la sonde a appris au protocole : la moitié « gardes » a
encore rapporté surtout des défauts (huit sur dix-huit), la plupart
par la classe 5 lue à l'envers, une garde écrite sur un chemin et
absente du voisin. Le défaut le mieux noté par son auteur était faux,
et sa vérification a tenu en une lecture : les en-têtes des polices
contre la formule de `font_load_ex()`. Les relevés de l'appareil
gardés sur l'hôte ont dit à quelle distance sont les deux plafonds.

#### Sonde A du 31/12 : `input`

La revue de suppression, lue à b4e750d052 : deux agents, l'un sur
les données mortes, l'état en écriture seule et les gardes d'états
impossibles, l'autre sur les indirections, la généralité et les
demi-conventions ; l'intégration a relu `input.c` en entier pendant
qu'ils tournaient, puis chaque constat contre le code. Aucun code
changé. Deux défauts, sept retraits et trois compléments dans
[FINDINGS.md](FINDINGS.md) ; aucun retrait ne fait sortir un symbole
entier du firmware (`reach.py without` n'a de chiffre que pour
`ram_waits`/`ram_wait_max` : 8 octets de bss).

À faire, chaque point un commit, son filet d'abord :

1. ~~**Les défauts lus** : Reshuffle sans confirmation (`qm_act()`,
   le motif existe deux rangées plus haut) ; le fichier qui joue
   jamais signalé au cœur par `book_mark()` (à reproduire au
   simulateur d'abord : marquer fini un livre dont un chapitre
   joue, sauter, rouvrir).~~ Fait le 31/12 (CHANGES.md, « Les deux
   défauts lus de la sonde d'`input` ») ; la repro a montré un
   troisième défaut, corrigé avec : la rangée du menu relue au
   moment d'agir s'inverse quand la liste des livres se recharge
   sous le menu (`book_menu_done` gardé à l'ouverture). Filets :
   le scénario `bookmark` (nouveau, avec son livre à lui) et la
   ligne Reshuffle du scénario `queue`.
2. ~~**Les retraits d'une ligne** : la condition morte de
   `home_refresh()`, le paramètre `presel` de `kb_open()`, le
   paramètre `c` de `section_list()`, l'alignement de `book_mark()`
   sur `show_mark()`, le prédicat de reprise écrit une fois dans
   `launch.c`. Avec eux, les compléments d'une ligne des constats
   du 29/12 (la troisième orthographe de l'annulation, la
   déclaration en double).~~ Fait le 31/12 (CHANGES.md, « Les
   retraits d'une ligne de la sonde d'`input` ») ; la déclaration en
   double était déjà tombée avec les restes du découpage. Les cinq
   fiches sont sorties de FINDINGS.md, la fiche `menu_confirm()` ne
   compte plus la troisième orthographe.
3. ~~**Les quatre gardes du menu d'Up next** (`qm_open_for()`,
   `qm_act()`) : sous les scénarios `queue` et `queue-disk`.~~ Fait
   le 31/12 (CHANGES.md, « Les quatre gardes du menu d'Up next ») ;
   les deux scénarios rejoués deux fois au pixel près, la marche
   Reshuffle du point 1 comprise.
4. ~~**`ram_waits`/`ram_wait_max`** : au balayage classes 1-2 de
   `stats.c`, pas seuls.~~ Tranché le 31/12 avec le point 3 de
   `shell` : gardés — un `frames.txt` collecté répond à la question
   de la fiche (« 1 section lists waited for the RAM copy, 924 ms at
   most »), la télémétrie a tiré sur un gel réel.
5. **Le complément de `pq_play()`** (la fiche du cœur clobbérée
   avant le premier renommage) : absorbé par le point 3 des sondes
   B du 29/12, qui sort l'échange de l'appui.

Écarté à la vérification, pour ne pas le rechercher :

- `at_add()` dédoublonne (`at_find()` en tête) : Select All et
  Select to Here ne dupliquent pas.
- Rating vivant : `runtimedb` est vrai par défaut dans cet arbre —
  la constante du cœur vérifiée contre la config du build, leçon de
  la sonde `art`.
- `pq_select()` sans garde de profondeur est correct : Recent
  n'existe qu'au niveau 1, le menu va en `cols[2]`, MAX_LEVELS = 5.
- Tout l'état partagé écrit par `input.c` a ses lecteurs (`qm_from`,
  `qm_t0`, `resume_scan`, `lib_asked`, `lib_scans`, `big_batt`,
  `cap_held`, `vol_shown`, `soon_db`, `soon_ram`, les champs
  d'`addt`) : aucune donnée morte ; `struct pqinfo` non plus
  (`path2` est la rangée de Recent, `PQ_V1` le versionnage vivant).
- `opendir("/Audiobooks")` dans l'appui : les deux fenêtres
  atteignables ont le disque tournant (après boot, après mise à
  jour) ; pas de gel plausible vu de l'appareil.
- Les paramètres variés quelque part : `launch_ask(one)`,
  `fw_begin(l)`, `book_start(anim)`, `scene_find()`, `qs_page_go()`.
  Ceux de `menu_confirm()` (`m`, `ar`) sont invariés aujourd'hui
  mais la fusion déjà consignée les fera varier : pas spéculatifs.
- Les neuf dépendances à un symbole (`clk_enter`, `stor_enter`,
  `legal_open`, `info_open`, `ram_coming`, `ep_mark_set`,
  `row_check`, `art_exit`, `lib_rebuild`) : chacune est le point
  d'entrée naturel du module appelé depuis le répartiteur ;
  `lib_rebuild` vit dans `usbscreen.c` parce que son mobilier
  (`upd_screen()`, `w_bar()`) y vit.
- Les ~13 statiques à appelant unique du répartiteur : la
  convention du fichier, chaque nom porte son contrat ; les
  en-ligner grossirait `handle()` sans rien faire sortir.
- `default: handle_event(b)` en queue de `handle()` : vivant
  (POWER) ; le double test USB est un ordonnancement voulu
  (`write_log()` « while the disk is still ours »).
- MENU_MAX = 12 : le plus long menu construit fait 10 rangées.
- `hdr_all()` contre `header_for()` après cocher : deux besoins
  (le compte d'Add Tracks s'affiche à plusieurs niveaux), pas deux
  conventions.

Ce que la sonde a appris au protocole : rien de neuf — la moitié
« gardes » a encore rendu ses meilleurs constats en défauts (classe
5 à l'envers, `book_mark()` contre ses jumelles ; une règle de
DESIGN.md contre une branche, Reshuffle), et la vérification de
l'intégrateur a déplacé une fiche : les gardes du menu d'Up next
tiennent aussi à « quelque chose joue ⇒ la playlist compte au moins
une entrée », que le rapport ne disait pas.

#### Sonde A du 31/12 : `shell`

La revue de suppression, lue à b4e750d052, dans la foulée de celle
d'`input` : les deux mêmes moitiés, l'intégration qui a relu
`shell.c` en entier pendant qu'elles tournaient. Aucun code changé.
Six retraits ou fusions et deux compléments dans
[FINDINGS.md](FINDINGS.md), aucun défaut nouveau, une règle
découverte (décision 64 : les deux accesseurs du cœur ne rendent
jamais NULL). Les chiffres : 64 octets de rodata pour la table des
toasts, 4 de bss pour `db_regens`, 200 de texte déplacés pour
`ep_spot()`/`hdr_all()` ; rien d'autre ne fait sortir un symbole.

À faire, chaque point un commit, son filet d'abord :

1. ~~**Les retraits sans filet à écrire** : les seize rangées mortes
   de `toast_kinds[]`, les quatre bras NULL (décision 64), la fusion
   `entry_tag()`/`idx_tag()`, les trois déclarations en double
   (`fmt_size()`, `scene_capture()`, `cancel_shutdown()`).~~ Fait le
   31/12 (CHANGES.md, « Le ménage de la sonde du 31/12 sur
   `shell` ») ; les quatre fiches sont sorties de FINDINGS.md.
2. ~~**Les restes du découpage rendus à leur module** : `ep_spot()`,
   `hdr_all()`, `menu_items[]`, `root_items[]` vers `input.c` ;
   `pod_art_path` vers `scene.c` ; `n_playlists` vers
   `playlists.c` ; le commentaire de `tk_total` corrigé. Avec le
   ménage du constat `ep_press` (les trois verrous, les
   déclarations).~~ Fait le 31/12 (CHANGES.md, « Les restes du
   découpage rendus à leur module ») ; `shell.c` écrivait aussi les
   trois verrous (`open_home()`), d'où `press_reset()` exporté par
   `input.c` sous l'arête existante. Les fiches `ep_spot` et
   `ep_press` sont sorties de FINDINGS.md.
3. ~~**`db_regens`** : au balayage classes 1-2 de `stats.c`, avec
   `ram_waits`/`ram_wait_max` d'`input`.~~ Fait le 31/12 (CHANGES.md,
   « Le balayage de `stats.c` : un compteur rangé, deux gardés ») :
   le balayage n'a trouvé aucun compteur mort dans `stats.c` — tout
   y est imprimé au journal ou lu par les sessions ; `db_regens`
   déménage à côté de `db_defers`, son espèce ; `ram_waits` et
   `ram_wait_max` restent — la question de leur fiche avait sa
   réponse dans un relevé gardé (924 ms d'attente, une fois).
4. **La garde d'armement de `snd_start()`** : avec les constats
   `queue_new()` et `snd_start()` déjà ouverts (point 4 des sondes
   B), pas avant.

Écarté à la vérification, pour ne pas le rechercher :

- Le bras V1 de `pq_read()` : un fichier d'avant le 19/12 peut
  subsister sur l'appareil — un état du disque, pas un état
  impossible. Un relevé (la date de `PQ_INFO`) le retirerait.
- Le `strrchr() + 1` de `recent_add()` sans la garde de
  `leaf_name()` : ses entrées sont des chemins de la base ou
  `cur->path` testé non vide ; aucun état atteignable sans « / ».
- `db_checked`, `db_updating`, `db_gen_seen`, `lib_asked`,
  `lib_scans` : tous lus pour décider (les panneaux, l'en-tête, le
  toast de fin de scan).
- Les énumérations valeur par valeur (17 `TK_`, 24 `MA_`, les `K_`,
  `V_`, `PEEK_`, `EP_`) : aucun mode orphelin — `K_ARTISTS` et
  `K_GENRES` sont posés par la table `next[]` d'`enter()`.
- Les 29 champs de `struct shell_ui` : tous lus pour décider ; les
  monoclients (`seek_wind_t0`, `cur_py`, `np_chip`…) sont matière
  pour une sonde de la structure, pas des suppressions.
- Les statiques de `shell.c` tous vivants ; `boot_up` jamais rabattu
  mais lu seulement sous `!shell_up`, sans effet une fois
  l'interface levée.
- `battery_level() < 0` : l'état d'avant le premier relevé, courant.
- Les 26 rangées vivantes de `toast_kinds[]`, un émetteur
  atteignable chacune, vérifiées une à une.
- Les paramètres tous variés (`arena_items()`, `left_str()`,
  `queue_new()`, `reset_column()`, `boost()`, `makeup_step()`,
  `boot_status()`, `start_level()`, `pq_gap()`) ; les `#ifdef` au
  service du simulateur, et `BATTERY_CAPACITY_INC` vaut 10 sur
  ipod6g : classe 4 vide.
- L'arête `shell → rows` (`info_value`) : l'en-tête de Battery doit
  dire mot pour mot ce que dit la rangée de General — la dépendance
  est le mécanisme.
- L'arête `shell ↔ addtracks` : sortir le bloc Add Tracks de
  `header_for()` ne romprait pas le cycle (`run()` lit
  `addt.stale`), et la sortie des en-têtes est déjà écartée.
- `wheel_notches()` : deux consommateurs (`input.c`, `legal.c`),
  pas un.
- `rate_v` chez son écrivain : lu par `rows.c`, le déplacer créerait
  l'arête `rows → input` qui n'existe pas. Reste l'état partagé que
  `shell_internal.h` dit héberger.
- `lift` n'est pas de l'espèce de `menu_items` : `shell.c` le touche
  (`open_home()`) et quatre modules le nomment.
- `start_level()` contre les `depth =` manuels : les sites manuels
  posent les transitions de l'accueil, que son `kind` dérivé ne sait
  pas nommer. Deux besoins.
- `recent_sync()` contre `load_keep()` : la redite connue d'AUDIT2
  §5 (quatre sites, fusion jugée plus chère que les trois lignes).
- `header_base()` à appelant unique : `static`, adjacente ;
  l'inliner ferait 230 lignes sans tuer ni symbole ni arête.
- Les exports déclarés par `shell_internal.h` : sa phrase de rôle en
  fait l'en-tête partagé (29 des 31 `.c` l'incluent) ; les écarts
  réels sont les trois déclarations fichées.

Ce que la sonde a appris au protocole : la règle découverte est
venue d'une asymétrie entre modules (sept gardent le pointeur, trois
déréférencent nus), pas d'une lecture du cœur — chercher « qui
d'autre appelle ceci sans la garde » reste le geste le plus
rentable de la classe 5. Et une réfutation d'une sonde passée se
relit avant d'écarter une fiche : celle de `n_playlists` (29/12)
visait une autre destination que celle proposée aujourd'hui.

#### Le guide des touches (29/12) : ce qui n'y est pas encore

Le guide est dans DESIGN.md, « Les touches ». PREV et NEXT le suivent
depuis le 29/12. Le reste, dans l'ordre où il faut le décider :

1. ~~**PLAY maintenu éteint.**~~ Décidé et fait le 29/12 : PLAY
   maintenu ouvre toujours Now Playing (Up next depuis Now Playing)
   dès que l'appui est long, et éteint à six secondes au lieu de
   trois (décision 52). Appareil (29/12) : confirmé par l'utilisateur.
2. ~~**PLAY bref, rien en lecture, lance l'élément sélectionné**~~
   (piste, album, playlist, artiste), et ne fait rien sur un élément
   qui ne se joue pas. Fait le 29/12 (décision 53, scénario
   `playsel`). Appareil (29/12) : confirmé par l'utilisateur.
3. ~~**Dans Now Playing, SELECT fait tourner les sous-modes de la
   molette**~~ (progression, note, lecture aléatoire). Écarté
   définitivement le 29/12 : la recherche, les chips et la note du
   menu d'Up next conviennent tels quels (décision 54).
4. ~~**PREV et NEXT sous un écran qui leur donne un sens**~~. Décidé
   et fait le 30/12 (décision 57, scénario `everywhere`) : ils
   reviennent à la lecture sous Time & Date, le menu d'Up next, sa
   rangée soulevée et son Track Info ; le quick screen, les chips,
   l'Equalizer et le clavier les gardent, faute d'autre geste pour
   le focus. Appareil : à confirmer.
5. ~~**Maintenus hors de Now Playing, rien ne montre où l'on est dans
   la piste**~~ : le saut se faisait au relâchement, à l'aveugle. Fait
   le 29/12 : Now Playing s'affiche le temps de l'appui (décision 55,
   scénario `wind`). Appareil (29/12) : confirmé par l'utilisateur.

#### Gel complet du 29/12 : une fois, non reproduit, non expliqué

Pendant les essais du build qui affiche Now Playing sur PREV ou NEXT
maintenu, avant son commit. Un podcast en lecture, Track Info ouvert
depuis le menu d'une rangée d'Up next ; le geste : PLAY sur cet
écran. Ce build est celui d'avant « PLAY sans effet sous Track Info
ouvert depuis Up next » : Track Info y gardait PLAY pour lui, appui,
répétitions et relâchement.

- **Vu** : l'écran ne répond plus, la lecture s'arrête, le
  branchement USB est sans effet ; l'éclairage reste allumé jusqu'à
  la fin de son délai et se rallume au contact de la molette. Une
  minute d'attente : l'iPod ne s'éteint pas seul. Sorti par
  MENU+SELECT.
- **Ce que cela dit** : le fil de l'éclairage tournait, donc aucun fil
  ne bouclait sans rendre la main. La boucle de l'interface attendait
  quelque chose qui ne venait pas, et le son aussi. Pas de panic :
  `panic.txt` n'a pas de nouvelle entrée. Pas une extinction restée
  en route non plus : elle éteint l'écran tout de suite, et le cœur
  coupe le courant vingt secondes après.
- **Ce qui manque** : le relevé de la session, perdu avec la
  réinitialisation. `frames.txt` ne couvre que la session d'après.
- **Cherché, sans résultat** : la session d'après refait les mêmes
  gestes trois fois sans gel (Track Info d'une liste, PLAY maintenu,
  PREV ou NEXT maintenu, MENU). Au simulateur, le même enchaînement
  avec un podcast, Track Info d'Up next compris, et PLAY tenu
  jusqu'à l'extinction depuis les deux Track Info : rien.
  L'épisode Opus de l'appareil, avancé jusqu'à sa fin, ramené au
  début, sauts rapprochés, pause juste après un saut : rien.
- **Relu** : sur ce build, PLAY sous ce Track Info n'atteignait rien
  dans l'interface. Hors d'elle, une seule chose l'écoute : le cœur
  demande l'extinction quand PLAY reste tenu six secondes. Ce que
  l'utilisateur a vu ne ressemble pas à une extinction en route, et
  rien dans le code lu ne dit ce qui aurait pu la retenir avant
  qu'elle éteigne l'écran.
- **Pas exclu** : que le changement en soit la cause.
- **S'il revient** : l'interface restée quinze secondes sans lire ses
  touches, où attend chaque fil est noté et se retrouve dans
  `panic.txt` au démarrage suivant, MENU+SELECT compris (CHANGES.md,
  « Gel de l'interface : où attend chaque fil »). Attendre quinze
  secondes avant de réinitialiser, puis `tools/ipod6g/stalls.py`.
  Fait le 29/12. Appareil (30/12) : vu sur des gels volontaires.

### Après le découpage : tenir la structure (28/12)

Le découpage a séparé les fichiers, pas les dépendances. Mesuré sur
les objets du build iPod (`deps.py`) : 25 modules, 169 dépendances,
44 paires mutuelles, **un seul enchevêtrement de 25 modules** ;
`shell.c` reste noyau et socle à la fois (149 exports dont 76 données,
utilisé par les 24 autres) ; `input.c` et `scene.c` connaissent 21 et
17 modules. Seul `widgets.c` est une vraie API (19 utilisateurs, une
dépendance — `rb`, pris dans `shell.c`).

Décidé le 28/12 :
- **On s'éloigne de Rockbox là où est l'interface, pas ailleurs** :
  `apps/` se remodèle librement, `firmware/` et les codecs restent
  fusionnables avec l'amont (DECISIONS.md, 3).
- **Le code du cœur devenu inatteignable sort du build (`SOURCES`),
  il n'est pas effacé** : un fichier supprimé est un conflit à chaque
  reprise de l'amont.
- **`rb->` ou appels directs** : appels directs, fait le 28/12
  (CHANGES.md « L'interface appelle le cœur par son nom »).

Ordre de travail :
1. ~~Une porte unique~~ Fait le 28/12 : `check.sh` (CHANGES.md « Une
   porte unique, et un cliquet sur le graphe des modules »).
2. ~~Un script de dépendances et son cliquet~~ Fait le 28/12 :
   `deps.py`, `deps.base` ; les 54 exports sans utilisateur sont
   `static`, et le compilateur n'en a trouvé aucun de mort.
3. ~~La doc~~ Fait le 28/12 : `ARCHITECTURE.md` §1, §4, §5, §6
   réécrits ; `MODULES.md` généré ; `docsync.py` tient les noms
   (CHANGES.md « La doc suit le code »). Reste, pour l'audit ciblé :
   les en-têtes disent ce qu'est chaque module, pas encore tout ce
   qu'il possède — on ne l'écrit qu'une fois vérifié.
4. ~~Audit ciblé~~ Fait le 28/12 : [AUDIT2.md](AUDIT2.md), et
   `reach.py` pour chiffrer une coupe avant de la faire.
5. **Refactorisations par vagues**, dans l'ordre d'AUDIT2 §7, chacune
   avec son filet posé avant, mesurée (`reach.py`, `deps.py`) et
   fermée par `check.sh` :
   1. ~~sortir du build ce qui ne s'exécute plus~~ (fait le 28/12 :
      plugins, bras de `root_menu()`, ancres de la table des
      réglages, skins, une section par fonction ; l'installation
      passe de 20,4 à 6,0 Mo, le firmware de 1 440 à 1 270 Ko) ;
   2. ~~`rb->` → appels directs~~ (fait le 28/12 : 1 286 appels,
      −12,7 Ko de code, `widgets.c` et `grid.c` ne dépendent plus de
      `shell.c`) ;
   3. ~~les sept ensembles restés dans `shell.c` chez leur
      propriétaire~~ (fait le 28/12 : `shell.c` passe de 3 327 à
      2 011 lignes et de 148 à 69 exports ; CHANGES.md « Sept
      ensembles sortent de `shell.c` ») ;
   4. ~~une table des vues~~ (fait le 28/12 : `views.c`, une ligne
      par vue ; CHANGES.md « Les vues passent par une table ») ;
   5. ~~les trois redites qui se fusionnent par un paramètre~~ (fait
      le 28/12 ; CHANGES.md « Trois redites fusionnées »). Les six
      autres redites d'AUDIT2 §5 restent : leur fusion demande plus
      qu'un paramètre.
   Sans scénario aujourd'hui : accueil, Now Playing, fabrication de
   playlists, podcasts et livres, panneaux de
   réglages (hors About et Equalizer), menus contextuels.

Décidé le 28/12, hors vagues (AUDIT2 §6) : la copie de la base en RAM
est allumée par défaut (DECISIONS.md, 31), les plugins ne sont plus
construits (DECISIONS.md, 3). Reste de ce côté :
- **Le zip porte encore un `rocks/`** de 58 scripts et niveaux
  (363 Ko) que `tools/buildzip.pl` copie depuis l'arbre même sans
  plugin ; `install.sh` l'écarte. Le retirer du zip demande de
  toucher ce script, resté celui de l'amont.
- **Ce que le firmware garde encore des anciens écrans**
  (`reach.py why`) :
  - l'enregistrement : `HAVE_RECORDING` est défini pour le 6G, et
    `settings_apply()` applique les réglages de l'encodeur, qui
    nomment leurs menus (`option_screen`, les listes) ; le fil audio
    tient `audio_recording_handler` ;
  - `playlist_resume()`, appelé par la touche lecture d'une
    télécommande : sa question oui/non et les signets ;
  - `tagtree_init`, `filetype_init`, `tree_mem_init` au démarrage
    (`tagtree.c` 5,6 Ko, `filetypes.c` 1,1 Ko) ; la voix par
    `talk_init` au changement de langue.
- **18 fichiers dont le firmware ne garde rien restent compilés**
  (`reach.py dead` : `menu.c`, `onplay.c`, `plugin.c`, `screens.c`,
  `playlist_viewer.c`…) : le simulateur, qui ne retire rien à
  l'édition de liens, en a besoin tant que d'autres fonctions mortes
  les nomment. Les sortir de `SOURCES` demande de garder ces
  fonctions-là sous `HAVE_SHELL`.
- **Non mesuré sur l'appareil** : le temps de démarrage gagné à ne
  plus lire ni analyser le skin de l'écran de lecture.
- **Les modules incluent encore `plugin.h`** pour les en-têtes du
  cœur qu'il rassemble. Le remplacer par les en-têtes dont chaque
  module se sert demande de régler trois homonymes (`queue.h`, `eq.h`,
  `keyboard.h` existent dans l'interface et dans le cœur).

## Ultra-optimisation
Tolérable en l'état ; à ne reprendre que s'il ne reste rien de plus
utile.
- **Branché pendant le chargement en mémoire de la base, le disque met
  2 s à se présenter** au lieu de 1 (relevé le 26/12, lignes `usb:` de
  `frames.txt`).
  - La base acquitte en 2,0 s. Candidate, non mesurée : la table des
    index, lue d'une traite dans `do_load_ramcache()` sans regarder la
    file.
  - L'interface a acquitté en 1,8 s ce même branchement, contre 80 ms
    d'ordinaire. Elle arrête le chargeur de pochettes et écrit le
    journal avant de rendre la main, le disque étant pris par la base ;
    non mesuré.
  - L'attente du dircache regarde désormais la file (`wait_dircache()`),
    sans qu'un branchement soit tombé pendant une construction pour le
    montrer.
- **Le disque absent 315 s** (26/12, 19:07) n'a pas été revu avec la
  trace. Un scan long derrière la tête de file l'expliquerait, corrigé
  depuis ; à relire dans `frames.txt` s'il revient.

## Relevé du 19/12 (sur l'iPod)

### Bugs
- ~~SELECT sur la piste en cours de lecture, depuis une liste de Music,
  Podcasts ou Audiobooks, crée une nouvelle file et relance la piste du
  début au lieu d'ouvrir Now Playing.~~ Corrigé le 19/12.
- ~~Sur l'accueil, SELECT bascule vers Now Playing quand une file existe,
  mais pas après un redémarrage quand « Resume » est possible.~~ Corrigé
  le 19/12 (`np_resume_open()`).
- Le curseur de luminosité du quickscreen est très lent quand le
  quickscreen est ouvert par-dessus Now Playing ; normal ailleurs.
  **Diagnostiqué le 20/12** : `light_by()` ignore le nombre de crans de
  l'événement (`wheel_notches()`, qui porte les crans accumulés et
  l'accélération), contrairement aux autres réglages
  (`setting_step(…, fast)`) et aux listes (`step * fast`). Dès que les
  crans arrivent groupés — images plus lourdes sous le panneau sur NP —
  ils s'écrasent en un seul pas de 2. **Corrigé le 20/12, validé sur
  l'appareil**, en quatre couches (détail dans CHANGES.md) : crans jetés
  par le pilote, multiplicateur ignoré par `light_by`, lissage
  proportionnel au temps, et la cause racine — le sommeil de repos de NP
  aveugle aux boutons, remplacé par le timeout de l'attente de boutons.
  Clos.
- Mélange des pochettes : les deux albums « Ethnosphere » (Agricantus)
  montrent la bonne pochette en liste mais celle de « Habibi » en haut à
  droite de l'accueil ; deux playlists partagent parfois la même
  pochette, pas toujours la même. **Diagnostiqué le 20/12, reproduit au
  simulateur** (deux albums homonymes aux pochettes rouge et bleue) : la
  clé de cache est le nom d'album seul (`name_key(album)`), une seule
  case de cache par clé. Deux chemins divergent dès qu'une clé est
  partagée : les listes et Now Playing lisent la case (la pochette du
  premier album décodé), le héros de l'accueil décode depuis le chemin
  de la piste en cours — rouge d'un côté, bleue de l'autre, reproduit à
  l'écran. `art_check` ré-écrit en plus la case avec la source de la
  dernière ligne dessinée (signature différente), d'où les pochettes qui
  alternent entre sessions ; les playlists sont clées par l'album de
  leurs deux premières pistes, mêmes collisions. Correctif : clé
  album ⊕ albumartist (repli dossier), et les playlists par leur propre
  fichier ; « Habibi » précisément vient sans doute d'une image de
  dossier parent trouvée par `search_albumart_files` — à confirmer avec
  l'arborescence réelle. **Clés corrigées le 20/12** (`album_key`
  album ⊕ artiste partout). **Seconde cause trouvée et corrigée le
  20/12** après un nouvel échange (« Familiar » d'Agnes Obel sur
  « Adiemus », aléatoire entre redémarrages, persistant en 32/140 px,
  héros 240 px correct) : les demandes du chargeur gardaient des
  pointeurs vers les chaînes des arenas, recyclées par `queue_fill`
  pendant ses E/S ; la mauvaise pochette était écrite au cache disque
  sous la clé d'une autre ligne. Les demandes copient maintenant leur
  chemin (`want_set`), le cache empoisonné se soigne via `art_check`.
  **Troisième couche, la principale, trouvée et corrigée le 20/12** en
  lisant le cache de l'iPod : 10 cases de `art.idx` partagées par 23
  clés — après un arrêt non propre, index et fichiers de données se
  désynchronisent, des cases sont réattribuées puis les vieilles
  entrées ressuscitent (détail dans CHANGES.md). Correctif : `fsync`
  données avant index, et réparation/compactage de l'index au boot
  (le dernier écrivain d'une case la garde). Vérifié au simulateur sur
  un index aliasé. Reste l'arborescence
  Agricantus pour « Habibi » : visitée le 20/12, les deux « Alice »
  n'avaient pas d'art embarqué du tout (seul cover.jpg du dossier MP3
  existe) — cohérent une fois les cases réparées. **Confirmé sur
  l'appareil le 20/12.** Clos.
- Transition Settings › General → Language : défauts visuels ; au
  retour, les lignes de langue ne partent qu'après l'arrivée des lignes
  de la vue qui revient. **Diagnostiqué le 20/12, rafales au ralenti
  40× au simulateur** : à l'aller, la ligne sélectionnée entrante est
  dessinée translucide par-dessus le texte sortant encore opaque
  (collisions de texte, chevrons orphelins) ; au retour, l'escalier de
  sortie (`fx_for`, `stagger` 30 ms × ligne, « out on the way back up »)
  fait partir les lignes du haut à ~240 ms d'une transition de 260 ms,
  après l'arrivée de la vue qui revient, et les lignes sans partenaire
  traînent à droite. Correctif : au retour, la colonne qui part doit
  précéder ou accompagner celle qui arrive (escalier borné), et une
  ligne entrante ne doit pas se mélanger au texte sortant (fondu du
  sortant avant, ou fond opaque). **Corrigé le 20/12** (sens séparés :
  sortie en escalier de 10 ms finie à 240 ms, entrée retardée de 60 ms,
  escalier 20 ms) ; vérifié en rafales au ralenti au simulateur.
  **Confirmé sur l'appareil le 20/12.** Clos.
- ~~Au simulateur seulement : SELECT sur une piste de « <Untagged> » ne
  lance rien.~~ Repris le 25/12 : plus reproductible. Les quatre chemins
  menant à « <Untagged> » ont été essayés au simulateur (artiste
  « <Untagged> » puis ses albums « <Untagged> », « Folder Show » et
  « Night Test » ; album « <Untagged> » ; genre « <Untagged> ») ; chaque
  fois la file est construite et la piste démarre (tracé temporaire sur
  `queue_build` et `playlist_start`, retiré depuis). Soit un correctif
  depuis le 19/12 l'a emporté, soit le relevé tenait à l'essai lui-même :
  l'écran peut rester immobile quand les touches n'arrivent pas au
  simulateur vivant — c'est arrivé ici, une fenêtre d'une instance morte
  portant le même nom prenant le focus. À rouvrir avec une capture si le
  cas revient.
- ~~Gels occasionnels de plusieurs secondes, surtout sur Now Playing en
  lecture (boutons mis en attente).~~ Corrigé le 20/12, en deux couches
  mesurées par le nouveau journal « freezes » de `frames.txt` :
  `id3_mutex` tenu par le thread audio pendant des E/S disque, que la
  boucle prenait à chaque passage (lecture des tags hors verrou côté
  cœur, lecture sans verrou de l'entrée fixe côté shell) ; puis base
  chargée en RAM avant le scan de MAJ au démarrage au lieu d'après
  (ouvrir un album pendant le scan : 4,5 s mesurées) ; enfin panneaux
  Podcasts/Audiobooks hors des appuis et parcourus par tranches de 8 ms
  (`sw_step`). Validé le 20/12 sur une session complète : plus aucun gel
  ressenti. Dernière couche le 20/12 : lancer une lecture pendant une
  autre construisait la nouvelle file derrière le remplissage de
  l'ancienne (0,65-3,05 s) → `audio_stop()` avant la construction,
  validé sur l'appareil (≤ 0,82 s au journal, rien de ressenti).
  Observations restantes, aucune ressentie : une lecture ou un décodage
  du thread pochettes tient le disque jusqu'à ~2 s et retarde le
  marcheur `sw` ou un lancement ; ouverture de la section Podcasts
  pendant une mise à jour de la base (~0,76 s) ; premier dessin d'Up
  next (~0,73 s).
- ~~Juste après le démarrage, le son d'une lecture lancée ou reprise
  tarde ~2 s (noté le 20/12 lors des mesures playlists).~~ Corrigé le
  20/12 : le scan de mise à jour de la base affamait le premier
  tamponnage, puis — le son devenu rapide — son vol de mémoire coupait
  brièvement la lecture ; scan en pause pendant un tamponnage,
  auto-scan différé au silence, copie RAM réservée au démarrage du
  thread. Mesuré sur l'appareil : son en ~570 ms au boot, appui
  immédiat compris, plus de coupure ; mesure permanente `sound:` dans
  frames.txt.
- ~~Au lancement d'une nouvelle piste, il faut parfois quelques secondes
  avant de pouvoir accéder à Now Playing (constaté le 20/12). Piste : le
  démarrage de la lecture est synchrone et attendu hors transition
  (`play_pending`), ou la mise en tampon avec le disque en rotation.~~
  Corrigé le 20/12 : c'était le re-tamponnage de l'ancienne file quand on
  charge une playlist-fichier en cours de lecture ; la lecture est
  arrêtée avant. Mesuré : 2,7-3,8 s → 27 ms.
- ~~Music › Recent ne remonte pas tout de suite l'album qu'on vient
  d'écouter (constaté sur l'appareil, jamais au sim).~~ Corrigé le
  20/12 : les mises à jour de lecture (`lastplayed`) restaient en file
  d'attente jusqu'au repos du disque, plusieurs minutes sur l'appareil ;
  la copie RAM de la base est maintenant retouchée immédiatement,
  l'écriture disque garde son rythme. Confirmé sur l'appareil le 20/12.

### Interface
- ~~Écran « Initialize database » au démarrage : pas au style du shell.~~
  Fait le 20/12 : libellé et barre sous le logo de démarrage. Rouvert le
  25/12 : l'écran est toujours en blanc sur noir, voir « Démarrage ».
- ~~Up next : ajouter la ligne de métadonnées et la pochette à gauche.~~
  Fait le 20/12. ~~Demander confirmation avant Remove.~~ Fait le 19/12.
- ~~Up next : il manque Track Info dans le menu contextuel des pistes.~~
  Fait le 20/12.
- ~~Up next : pochettes mais pas l'artiste sur l'appareil.~~ Corrigé et
  validé le 20/12 (chemins avec volume).
- ~~Le panneau droit de l'accueil est souvent vide pour Podcasts et
  Audiobooks : montrer le dernier élément lu ou en cours même sans
  lecture lancée depuis la section, sinon un contenu de remplacement
  (statistiques ou icône).~~ Fait le 20/12 : l'accueil s'ouvrait avant
  que la base soit prête (boot, retour d'USB) et ne relisait jamais ses
  chiffres ; il se met à jour dès qu'elle l'est. Et un livre jamais
  commencé laisse place au dernier ajouté (comme l'épisode le plus
  récent côté podcasts). Confirmé sur l'appareil ; suivi le 20/12 :
  Mark Finished met le panneau à jour (« Finished »).
- ~~Settings : revoir l'ordre, batterie dans une vue dédiée, place de
  Sound Check, Scrolling Text et Haas.~~ Fait le 20/12 : section System
  dans General (Time & Date, Language, Battery, Storage), vue Battery
  avec note, Sound Check renommé Normalize Volume ; Scrolling Text reste
  dans Display, Surround (Haas) dans Audio Effects.
- ~~Up next : il manque Move dans le menu contextuel des pistes (signalé
  le 20/12).~~ Fait le 20/12 : Move existait sur les autres pistes
  depuis le 16/12, mais pas sur celle en cours, où s'ouvre Up next ; il
  y est maintenant (Remove reste exclu : il couperait la lecture).
- ~~Pas de Track Info pour les chapitres d'audiobook (menus d'Up next et
  de la bibliothèque) ; à décider : équivalent « Chapter Info » ou info
  du fichier porteur (signalé le 20/12).~~ Fait le 20/12 : Chapter Info
  réunit les deux (place dans le livre puis fichier porteur) ; Up next
  en mode livre n'offre plus Remove/Move/Reshuffle.
- ~~Music : entrée « Recent » : dernière file de lecture (confirmation si
  une file est en cours) et éléments écoutés récemment, hors podcasts et
  livres.~~ Fait le 20/12 : Previous Queue (la dernière file de musique
  remplacée, échangée avec la file en cours, question si quelque chose
  joue), puis les 20 derniers albums écoutés.

### Performance et batterie
- ~~Panneaux Podcasts et Audiobooks : vides au démarrage, remplis
  longtemps après (leur état attend les parcours de la base) ; les
  amorcer comme la grille et le héros, depuis un instantané disque
  (relevé le 20/12).~~ Corrigé le 20/12 : instantané
  `covers/panels.dat` relu au démarrage, réécrit quand un parcours
  change le panneau. Confirmé sur l'appareil le 20/12 (panneaux
  pleins dès le second démarrage).
- ~~*PANIC* buflib « invalid handle pin/unpin: 0 » au rebranchement
  USB, deux occurrences sur des builds différents : course entre une
  recherche de la base en RAM (thread pochettes ou UI) et sa
  libération par le thread tagcache au branchement.~~ Corrigé le
  20/12 : compteur de lecteurs — la libération coupe d'abord l'accès
  RAM aux nouvelles recherches puis attend la fin de celles ouvertes.
  Confirmé sur l'appareil le 20/12 (plusieurs branchements, dont tôt
  après un démarrage, sans panic).
- ~~Le processeur ne dort jamais : en attendant l'image suivante,
  l'interface rend la main en boucle au lieu de le mettre en veille. Pas
  de saccade, mais de la batterie perdue.~~ Corrigé le 19/12 : la boucle
  était l'attente du transfert DMA vers l'écran dans le pilote LCD ; elle
  dort maintenant jusqu'à l'interruption de fin. Confirmé par relevé :
  `main` 99 % → 24 % en défilement (`idle` 74 %), et le pire écart entre
  images en lecture tombe de 50 à 30 ms.
- ~~La pochette 240×240 de la piste lue devrait entrer au cache dès le
  changement de piste, sans attendre que l'accueil la demande (image
  floue en attendant). Tenté puis retiré le 19/12 : demandée à chaque
  image depuis le dessin, la pochette pleine taille passait devant tout
  le reste du chargeur et a ralenti toutes les listes sur l'appareil,
  même reléguée en dernière priorité (10 s pour Music › by album, non
  reproduit au simulateur). À reprendre autrement : une demande unique,
  déclenchée par le changement de piste côté lecture, et mesurée sur
  l'appareil.~~ Fait le 20/12 exactement ainsi : l'UI détecte le
  changement de chemin, calcule la clé comme Now Playing, et le
  chargeur sert cette unique demande derrière tout le reste ; le
  décodage réécrit `covers/hero.dat`, donc le boot suivant part net
  aussi. Confirmé sur l'appareil le 20/12 (pochette nette immédiate,
  listes inchangées).
- ~~Playlist de 3000+ pistes : ouverture de la liste très longue ;
  afficher les premiers éléments tout de suite et charger la suite en
  fond.~~ Fait le 20/12 : liste affichée aussitôt, noms complétés en
  fond quand la base n'est pas en mémoire ; limite de 2048 pistes portée
  à 8192 ; la base revient en mémoire après un branchement USB.

### Relevé du 20/12 (suivi perso de l'utilisateur, versé au backlog)
- ~~Appui long sur PLAY quand « Resume » existe : bascule vers Now
  Playing **et** lance la lecture (d'abord noté comme SELECT sur
  l'accueil, qui lui doit lancer).~~ Corrigé le 20/12 : l'appui long
  ouvre Now Playing sans toucher à la lecture, comme partout ailleurs ;
  la reprise attend en pause, barre au point de reprise, un appui court
  la lance. Confirmé sur l'appareil le 20/12.
- ~~Panneau de contenu plus intéressant pour Music (idée claire côté
  utilisateur, faire des mockups).~~ Fait le 20/12 d'après la board
  « HS - Music panel content » : grille d'artworks qui dérive vers la
  gauche (colonnes recyclées), tuiles qui se retournent comme des
  cartes par séries espacées de pauses. Puis vraies pochettes le même
  jour : albums tirés au hasard dans la base (sac équiprobable,
  anti-doublons), vignettes 56 px via le cache commun des listes,
  fichier d'amorçage `covers/grid.dat` pour démarrer plein sans
  attendre la base. Confirmé sur l'appareil le 20/12 (10 min de
  défilement sans doublon ni case vide).
- ~~Panneaux Podcasts et Audiobooks quand les dossiers sont vides :
  ouvrir un écran expliquant comment en ajouter (où placer les
  fichiers).~~ Corrigé le 21/12 : écran d'aide dans le panneau, une
  fois le vide établi ; la base signale désormais ses changements au
  shell, qui relit les panneaux après un scan. Confirmé sur l'appareil
  le 21/12 (dossiers renommés).
- ~~Podcasts et Audiobooks : ne plus imposer un sous-dossier par émission
  ou par livre ; accepter aussi des fichiers posés à plat dans
  /Podcasts et /Audiobooks, au choix de l'utilisateur (regroupement à
  revoir dans le shell).~~ Corrigé le 21/12 : à la racine, épisodes sans
  album regroupés par artiste (sinon « Other episodes »), livres sans
  album par titre ; pas de pochette empruntée aux voisins. Confirmé sur
  l'appareil le 21/12.
- ~~Mise à jour de la base lente et muette après un ajout de fichiers :
  /Podcasts et /Audiobooks remis en place, les panneaux restent sur
  « No Podcasts » / « No Audiobooks » à travers un redémarrage ; les
  fichiers n'apparaissent qu'après un second redémarrage (une piste
  lancée entre les deux), avec un long délai. De quoi inquiéter.
  Constaté au sim le 21/12 : le scan trouve les nouveaux fichiers, mais
  `commit()` laisse `database_tmp.tcd` et l'ajout n'entre dans la base
  qu'au démarrage suivant. Probablement faute de mémoire de travail une
  fois le système lancé (la copie RAM de la base ne peut être empruntée
  pendant qu'elle sert, le tampon audio occupe le reste), à confirmer
  par une ligne de journal. Les suppressions, marquées sur place,
  passent tout de suite. Autres pistes : le scan attend que la lecture
  soit arrêtée, et une pause
  suffit à le bloquer (`AUDIO_STATUS_PLAY` reste levé en pause, test
  dans `tagcache_thread`) alors que le shell n'offre que la pause ; un
  redémarrage interrompt le scan en cours, qui repart de zéro ; rien à
  l'écran ne dit qu'une mise à jour est en cours. À faire : journaliser
  début, fin, durée et interruptions du scan ; le laisser tourner en
  pause ; afficher « Updating library… » dans les panneaux pendant le
  scan au lieu de l'écran d'aide.~~
  Corrigé le 21/12 : l'enregistrement prend le tampon audio lecture
  arrêtée, sinon la seule mémoire libre, et se retente à l'arrêt de la
  lecture ; le scan tourne en lecture comme en pause ; « Updating
  library » partout, les listes ouvertes pendant le scan se remplissent
  seules. Confirmé sur l'appareil le 21/12 (journal : 1 redone).
- ~~La copie RAM de la base ne revient pas après un scan sur l'appareil
  (journal du 21/12 : « RAM copy not loaded ») : les listes sont lues
  sur le disque jusqu'au redémarrage suivant, plus lentes. Probablement
  faute de mémoire libre une fois le système lancé ; à mesurer (taille
  voulue, place libre) avant de choisir où la reprendre.~~ Corrigé le
  21/12 : la copie garde son bloc pendant le scan et s'y recharge ; le
  scan pendant la lecture passe de 155 s à 30 s (vérification des
  fichiers supprimés limitée à ceux que le parcours n'a pas retrouvés).
  Confirmé sur l'appareil le 21/12.
- ~~Vue Battery : style du texte à revoir ; et exposer la capacité
  déclarée — soit une ligne booléenne « Bigger battery installed » qui
  montre/masque le réglage, soit un bouton « reset to stock » (UX :
  le premier dit « précision », le second « échec/retour en arrière »).~~
  Corrigé le 21/12 : interrupteur « Bigger Battery Installed » avec un
  sous-titre à la place de la note, Capacity affichée seulement s'il
  est actif, retour à 550 mAh en le désactivant. Confirmé sur
  l'appareil le 21/12.
- ~~Depuis Up next, impossible d'accéder aux courbes de l'égaliseur : le
  quickscreen s'ouvre, mais SELECT sur le bouton Equalizer n'ouvre
  rien ; le quickscreen se ferme normalement, on reste sur Up next.~~
  Corrigé le 20/12 : la vue s'ouvrait sous Up next resté affiché ;
  Up next est masqué à l'ouverture et rétabli au retour, et la
  transition pousse l'écran bord à bord (le quickscreen glisse vers le
  bas). Confirmé sur l'appareil le 20/12.
- ~~Les quickscreens ne s'affichaient pas par-dessus Track Info (relevé
  le 20/12 en testant l'égaliseur).~~ Corrigé le 20/12 : ils
  s'ouvraient mais n'étaient pas dessinés sur Track Info au-dessus de
  Now Playing ; dessinés désormais, et la poussée bord à bord vers
  l'égaliseur s'applique partout (nœud de vue clé par la vue, direction
  selon le rôle). Confirmé sur l'appareil le 20/12.
- ~~« Mark as read » manquant dans le menu Up next des podcasts.~~
  Corrigé le 20/12 : « Mark Played » / « Mark Unplayed » sur les lignes
  d'épisodes d'Up next, comme dans la liste d'une émission. Les gels
  apparus au passage (listes podcasts/livres relues sur toute la base)
  sont corrigés aussi. Confirmé sur l'appareil le 20/12.
- ~~Libellé « Replace Up next » ambigu : remplace-t-il la suite de la
  file ou la file entière, piste en cours comprise ?~~ Corrigé le
  20/12 : « Switch Queues », l'action étant un échange complet et sans
  perte entre la file en cours et la Previous Queue. Confirmé sur
  l'appareil le 20/12.
- ~~Petits défauts d'affichage : Legal Notice + quickscreen après un
  passage dans Effects › Equalizer.~~ Plus reproductible le 20/12, ni
  au simulateur ni sur l'appareil, probablement réglé par la refonte
  de la poussée vers l'égaliseur du même jour. À rouvrir avec un
  constat précis si ça revient.
- ~~Incohérence entre l'effet du clic et celui de la molette sur les
  boutons du premier quickscreen et du quickscreen des effets audio.~~
  Corrigé le 20/12 : partout (quickscreens et chips de Now Playing),
  PREV/NEXT déplacent le focus en bouclant, la molette règle la valeur
  en butée aux extrémités, le clic agit — ouvre (Audio Effects,
  Equalizer) ou passe à la valeur suivante en bouclant. Les boutons
  sont un élément reproductible (`struct qs_btn`) posé sur une grille.
  Confirmé sur l'appareil le 20/12.
- ~~Aucun moyen d'ajouter des pistes à une playlist nouvellement créée
  depuis le menu contextuel.~~ Corrigé le 24/12 : Add Tracks, dans le
  menu d'une playlist et sur la page d'une playlist vide. Confirmé sur
  l'appareil le 24/12.

### Gros chantiers et questions
- ~~Sélections multiples pour supprimer ou déplacer dans les
  playlists.~~ Corrigé le 24/12 (maquettes PL1-PL14) : Select dans le
  menu d'une piste, puis Move, Remove, Add to Playlist, Play Next et
  Queue sur les pistes cochées ; doublons écartés à l'ajout ; Add to
  Playlist dans Up next. Confirmé sur l'appareil le 24/12.
- Continuer la lecture pendant le branchement ? L'OS d'origine continue
  sur un simple chargeur et ne s'arrête que pour une connexion de
  données (écran de synchronisation). Proposition : pareil ; en données,
  arrêt propre (le disque passe à l'ordinateur) et reprise au
  débranchement ; « maintenir MENU au branchement » force la charge
  seule sur un ordinateur.

## Relevé du 23/12

- ~~Après avoir consulté les effets audio puis fermé le quickscreen pour
  revenir à Now Playing, le premier panneau du quickscreen disparaît
  vers le bas mais sa transition n'est pas fluide.~~ Corrigé le 23/12
  (remplissage du tampon après la faible latence). Confirmé sur
  l'appareil le 23/12.
- ~~Menu contextuel des émissions de podcasts : Mark All Played /
  Mark All Unplayed, avec demande de confirmation.~~ Corrigé le 23/12.
- ~~Up next des podcasts : tous les épisodes affichent la même pochette.
  Se baser sur la pochette des tags de chaque épisode, puis retomber
  sur la pochette `.jpg` du dossier, au lieu de présumer que tous les
  épisodes d'une émission partagent la même (visible avec « Welcome to
  Night Vale », dont les épisodes récents ont des pochettes uniques).~~
  Corrigé le 23/12. Confirmé sur l'appareil le 23/12.
- ~~Après ajout de Welcome to Night Vale : « Database not ready » et
  « Fonts missing » à chaque démarrage.~~ Corrigé le 23/12 (commit
  interrompu non rejouable ; voir CHANGES). Confirmé sur l'appareil le
  23/12.
- ~~Précharger les pochettes en taille moyenne de tout un artiste en
  entrant dans Music › Artists › [artiste], pour ne pas survoler
  d'album à pochette vide.~~ Corrigé le 23/12. Confirmé sur l'appareil
  le 23/12.
- ~~Décoder les pochettes en PNG et en JPEG progressif.~~ Corrigé le
  23/12. Confirmé sur l'appareil le 23/12.
- ~~Séparer les chaînes de genres en genres distincts dans la
  bibliothèque : une piste taguée « pop, electro, ballad » doit se
  ranger dans « pop », « electro » et « ballad », et la bibliothèque ne
  doit pas montrer de genre « pop, electro, ballad ». Reconnaître les
  séparateurs courants. (Touche la construction de la base : une piste
  n'a qu'un `tag_genre` aujourd'hui.)~~ Corrigé le 23/12 (découpage à
  l'affichage sans changer le format de la base ; les tags à plusieurs
  genres sont joints par « ; » au scan). Confirmé sur l'appareil le
  23/12.
- ~~Harmoniser les lignes de liste qui représentent une piste : les
  pistes d'un genre n'ont pas de vignette.~~ Corrigé le 23/12.
- ~~Podcasts : un séparateur entre In Progress et les émissions, comme
  celui de Music › Recent.~~ Corrigé le 23/12. Confirmé sur l'appareil
  le 23/12.
- ~~Podcasts : In Progress en pile de pochettes comme une playlist, et
  son nom dans le titre après « Podcasts », qui ne sort pas entièrement
  de l'écran (comme Settings).~~ Corrigé le 23/12. Confirmé sur
  l'appareil le 24/12.

## Relevé du 01/01

Journal d'un boot sans lecture (`sound_starts=0`, 0 scans) : l'appareil
a redémarré entre la session d'écoute et le branchement, le journal de
la session est perdu — il est réécrit à chaque boot. Verdict du boot
courant tout vert (`gap_max=34 ms`, `cover_wait=21 ms`, zéro gel,
zéro reset). Archivé dans `readings/frames-20270101.txt`. Les fiches à
relevé d'écoute (`queue_new()`, `snd_start()`, `np_select`…) restent en
attente : il faut brancher **sans redémarrer** après l'écoute.
Build du jour (`d2af8654bc`) installé et confirmé octet à octet.

## Relevé du 01/01, second branchement (la session d'écoute)

`readings/frames-20270101b.txt`, 9,5 min, 5 lancements, verdict :
cinq budgets en échec.

| Clé | Relevé | Budget |
|---|---|---|
| freezes | 23 (pire 398 ms) | 0 |
| gap_max_ms | 91 | 60 |
| sound_over_max_ms | 1 680 | 1 600 |
| cover_wait_max_ms | 730 | 500 |
| cover_late | 2 | 0 |

Ce que le relevé attribue :

- **Le clavier (vue `V_KB`) porte 21 des 23 gels** : neuf dessins
  complets de ~335 ms au repos, l'ouverture et la fermeture à
  11 images/s, deux gels de ~350 ms à la fermeture, et le `gap_max`
  de 91 ms. Corrigé le 01/01 (CHANGES.md, « Le clavier dessinait son
  anneau… ») : l'anneau en tables au boot, rendu au pixel près
  (scénario `keyboard` — il existait, la fiche se trompait). Les deux
  gels de la fermeture sont le rappel `done()` (disque dans l'appui)
  et restent à part.
- **Le lancement sur le fil des pochettes coûte ce que la fiche
  `queue_new()` annonçait** : sa passe tient le fil 683 ms, une
  pochette du cache attend 730 ms au même instant (`cover_late=2`),
  premier lancement 1 680 ms. Consigné dans la fiche.
- **La reprise à l'accueil** : 337,9 ms (playlist 327,4), et le pire
  gel (398 ms à `np open`, tampon vide) est de la même famille.
  Consigné dans `home_refresh()`.
- **`snd_start()`** : cinq départs tous sonnés, la garde n'a jamais
  expiré — rien de neuf à trancher, consigné.
- Le reste au vert : `ready_drops=0`, `deferred=0` (le scan de 2 s au
  boot n'a croisé aucune navigation), `drive_resets=0`,
  `launch_silence=0` ; `playlists` se charge en 190 ms disque levé
  (les rangées visibles d'abord, le relevé du 23/12 tient).

## Relevé du 01/01, troisième branchement (avant le correctif du clavier)

`readings/frames-20270101c.txt` : session sans lecture, un passage au
clavier — relevé de **l'ancien build** (le correctif `b17f6fa3b0`
était committé mais pas encore installé). Il isole le constat de tout
le reste : les deux seuls gels sont au clavier (333 ms au repos en
vue 5, 159 ms à la fermeture), l'ouverture et la fermeture à
11,6 images/s (`view` 78,9 ms par image, main à 99 %), `gap_max_ms`
87. Tout le reste au vert. Le correctif est installé à ce
branchement ; sa confirmation attend le prochain relevé avec clavier.

## Relevé du 01/01, quatrième branchement (les tables du clavier)

`readings/frames-20270101d.txt` : session clavier sur le build des
tables (`b17f6fa3b0`). Mi-chemin : `gap_max_ms` 87 → 55 (vert),
transitions 11,6 → 20 images/s, dessin 79 → 43 ms boosté — mais
14 gels de ~186 ms au repos, tous `view 5` : l'arc de la touche
allumée marchait encore l'anneau entier (`kb_arcs()` balaye toute la
couronne, deux divisions logicielles par pixel, pour un arc de 16°).
Second coup posé le jour même : le balayage borné à la boîte du
secteur (CHANGES.md, même entrée). Reste à confirmer sur l'appareil.

## Relevé du 01/01, cinquième branchement (verdict du clavier)

`readings/frames-20270101e.txt` : session clavier sur le build du
secteur borné (`b3614ee22a`). **Verdict tout vert, le premier depuis
l'instauration des budgets** : `freezes` 0 (23 au matin),
`gap_max_ms` 54, ouverture et fermeture du clavier à 43,6 et
44,2 images/s (11,5 au matin), le nœud `view` à 9,5 ms (79 au
départ). L'entrée CHANGES du clavier est confirmée. Les postes
encore ouverts ne vivent que sous la lecture : le lancement sur le
fil des pochettes (`queue_new()`, 1 680 ms mesurés au second
branchement) et la reprise de l'accueil (`home_refresh()`).

## Relevé du 01/01, sixième branchement (session d'écoute)

`readings/frames-20270101f.txt`, 3 lancements. Trois budgets rouges,
tous sur les fiches ouvertes ou des postes neufs :

- **`sound_silence_max` 4 400 ms** (budget 1 000) : le lancement
  depuis le silence d'up=467s a attendu derrière un **décodage de
  pochette de 4 822 ms** sur le fil qu'ils partagent (sa propre
  passe : 364 ms). Le sens inverse du constat `queue_new()` du
  second branchement ; consigné dans la fiche. C'est la pochette
  neuve de la session (`1 decoded, 1 written`, 507 au cache).
- **`freezes` 4** : 186 ms à la fermeture d'Up next — `handle`
  170 ms, le travail de l'appui sur la boucle (fiche `queue_new()`,
  la part boucle) ; 120 ms d'`after` à l'accueil de Now Playing ;
  deux passes où c'est le **transfert LCD** qui attend (73,6 et
  107,4 ms dans `lcd`), sous `cover in` et `play` — vraisemblablement
  la contention du bus pendant que la pochette se lit, poste neuf,
  pas de fiche encore : à revoir si un relevé le montre sans
  pochette en vol.
- **`gap_max` 126 ms** : la passe au transfert LCD de 107 ms
  ci-dessus, pas un dessin.
- Le clavier reste muet dans ce relevé (pas de visite) ; le dessin
  n'apparaît nulle part — la correction tient sous la lecture.
- Au vert : `cover_late` 0 et `cover_wait` 129 ms (730 au second
  branchement — les lectures du cache ne traînent plus derrière un
  lancement dans ce relevé), `launch_*` sous budget, `ready_drops`,
  `deferred`, `drive_resets` 0.

## Publication (décidé le 23/12)

Une seule version, complète, à prix libre (minimum zéro) ; dépôt public
sans binaires, releases taguées, téléchargement via une page dédiée
(itch.io ou équivalent, à vérifier). Contreparties éventuelles hors
fonctionnalités (builds en avance, vote sur le prochain modèle,
crédits). L'aide de l'IA est dite dans l'annonce. Ordre : nom du
projet, licences (Red Hat Display manquante, en-tête de `shell.c` sans
nom, origine des SVG), README anglais ; zip autonome testé sur un
Rockbox neuf ; testeur extérieur ; page puis annonce (r/ipodclassic).

### Correctifs à proposer en amont (Rockbox passe par Gerrit, à vérifier)

Constat du 23/12 : 18 951 lignes sur 27 488 sont dans `apps/shell/`,
le cœur ne référence le shell que par 14 lignes (compteurs du journal,
deux gardes `HAVE_SHELL`) : la séparation est envisageable, en
réécrivant sur leur `master`, pas en cherry-pickant.

| Groupe | Exemples | Effort |
|---|---|---|
| Déjà atomiques | `51b3b0e` lecture servie par le secteur en cache rendue pour un EOF (voir plus bas), `f146b36` usb_core (priorité du thread principal), `5196edd` crans de molette perdus, `9f40eed` panic lecture pendant commit de base, `acf53ce` commits de base vides, `a7e67b2` niveau de charge, `1d225ce` télécommandes un bouton, `261eefe`/`bdc8109`/`d6884ce` DSP | Faible : rebase et relecture |
| Séparables après réécriture | la série `tagcache.c` (≈ 20 commits chaînés, à soumettre en série ordonnée, instrumentation du journal à retirer), `4bf86dc` (9 fichiers mêlés), LCD `8fd4118`/`f0ad4e8`, CS42L55 `b091f3f` | Moyen à fort |
| Pas pour l'amont | menu racine, WPS, quickscreen remplacés ; panneaux de réglages ; keymap ; pause au débranchement ; `podcasts.c` | — |

**À faire en priorité : `51b3b0e` (`firmware/common/file.c`).** Bug amont
intact, pas du fork : dans `readwrite()`, un transfert servi entièrement
par le secteur déjà en cache du fichier laisse `rc` à 0, donc `read()` et
`write()` renvoient 0 alors que les octets sont passés — un lecteur y voit
un EOF. Déclencheur simple : une lecture courte, un `lseek` en arrière,
puis la lecture d'un secteur entier déjà en cache (c'est la sonde de BOM
de `pl_scan()`, d'où « Couldn't remove it » sur une piste de playlist).
Invisible au simulateur, qui passe par le système de fichiers de l'hôte.
Correctif d'une ligne, sans dépendance au shell : à proposer tel quel.

Points de friction pour l'amont : chemins en RAM = 1 191 Ko (condition
de mémoire à prévoir), « absent de la copie RAM = pas de recherche
disque » change un comportement, plage de volume CS42L55 = choix
d'écoute ; tout n'a tourné que sur un iPod 6G.

Le bootloader à nous et l'écran « Low battery » sont dans `NOTES.md`.
