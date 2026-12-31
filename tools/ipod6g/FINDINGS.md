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
  Relevé du 31/12 sur l'appareil (`frames-1231a.txt`) : « home:
  resume 315.4 ms (playlist 308.5) » — la mesure vit, hors
  simulateur. Relevé du 01/01 (`frames-20270101b.txt`) : 337,9 ms
  (playlist 327,4), et le pire gel de la session (398 ms, « after
  375 » à `np open`, disque réveillé par le chargeur, tampon vide)
  est de la même famille, la reprise au premier écran.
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
- **Vérifié** : lu. Relevé du 01/01 (`frames-20270101b.txt`) : le
  lancement tient le fil des pochettes 683 ms (« the loader's longest
  job in the way: the launch »), et au même instant une pochette
  **du cache** attend 730 ms (budget 500, `cover_late=2`) ; le
  premier lancement sur piste fait 1 680 ms (budget 1 600). Le coût
  du constat est mesuré.
- **Remède** : relever la file précédente sur la boucle, à l'appui,
  avant de confier le lancement.
- **Risque** : celui du lancement : l'appareil, le relevé.
- **Sondé** : 29/12, `shell`

### `draw_kb()` — le clavier dessine l'écran entier à chaque passe
- **Classe** : relevé
- **Constat** : relevé du 01/01 (`frames-20270101b.txt`), session
  d'écoute sur l'appareil. Le clavier (vue `V_KB`) est le plus gros
  poste du verdict : neuf gels de ~343 ms **au repos** (« idle,
  view 5, draw ~335, slowest node view »), l'ouverture et la
  fermeture à 11 images/s (dessin 79–86 ms par image), deux gels de
  ~350 ms à la fermeture (`steps` 258–271 ms), et le `gap_max_ms` de
  la session (91 ms). Vingt et un des vingt-trois gels de la session
  sont à lui.
- **Vérifié** : relevé seul ; le code n'est pas encore lu. Au repos
  rien ne bouge à l'écran : un dessin complet répété suggère une
  marche (`view_moving()`) ou un `VS_DIRTY` qui ne retombe pas, à
  lire dans `keyboard.c`.
- **Remède** : à lire d'abord (`keyboard.c`, `draw_kb()`/`kb_step()`).
- **Risque** : l'écran n'a pas de scénario ; le simulateur dessine
  trop vite pour voir les 335 ms. Filet : le relevé.
- **Sondé** : relevé du 01/01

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
- **Vérifié** : lu. Relevé du 01/01 (`frames-20270101b.txt`) : cinq
  départs, tous sonnés (630 ms du silence, 990–1680 ms sur une
  piste) ; aucun départ muet, la garde n'a jamais eu à expirer.
- **Remède** : que la garde ait sa propre échéance.
- **Risque** : faible. Filet : l'appareil.
- **Sondé** : 29/12, `shell`
