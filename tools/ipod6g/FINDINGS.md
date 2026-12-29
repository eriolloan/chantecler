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

Sonde du 29/12 sur `playlists` (A en deux moitiés, B) : dix-sept
constats. Les défauts d'abord, puis les coupes, les plus chères en
tête. Ce que la sonde a réfuté est au BACKLOG.md, « Sonde du 29/12 ».

### `pl_rewrite()` — l'ancien fichier est supprimé avant que le nouveau prenne son nom
- **Classe** : défaut (trouvé par la propriété 5 de la sonde B : après
  une interruption, le fichier est l'ancien ou le nouveau).
- **Constat** : la fin de `pl_rewrite()` fait `remove()` puis
  `rename()`. Entre les deux, la playlist n'existe que sous son nom
  temporaire, que `is_playlist()` ne reconnaît pas : une extinction là
  (SELECT+MENU compris) et elle a disparu du catalogue, sans rien qui
  la retrouve. Si le renommage échoue après la suppression, même
  résultat, et le message dit seulement que le déplacement a échoué.
- **Vérifié** : lecture de `pl_rewrite()` ; `rbfs_rename()` remplace
  une cible existante (`is_overwrite`) en créant la nouvelle entrée
  avant de lâcher l'ancienne : la suppression préalable n'est pas
  demandée par le cœur.
- **Remède** : renommer par-dessus, sans `remove()`.
- **Risque** : le cœur peut tenir ce fichier ouvert (la playlist en
  lecture) ; `rbfs_rename()` sur une cible ouverte n'a pas été lu
  jusqu'au bout. Filet : `tools/ipod6g/tests/run.sh playlists` pour
  le contenu (le faux système de fichiers remplace aussi), puis
  l'appareil, une playlist réordonnée pendant qu'elle joue.
- **Sondé** : 29/12, `playlists`.

### `q_save_done()` — « Playlist saved » sans regarder si le fichier s'est fermé
- **Classe** : défaut (et demi-convention : ses deux voisins testent).
- **Constat** : `q_save_done()` écrit Up next ligne à ligne, ferme
  sans lire le résultat et annonce la réussite. `pl_append()` et
  `pl_rewrite()` rendent l'échec de `close()`. Disque plein ou en
  faute : une playlist tronquée est dite sauvée.
- **Vérifié** : lecture des trois fonctions.
- **Remède** : tester la fermeture, dire l'échec par le toast d'erreur
  de `pl_create()`, supprimer le fichier incomplet.
- **Risque** : aucun de structure. Filet : un cas dans
  `tools/ipod6g/tests/t_playlists.c` dont le faux `close()` échoue, vu
  en échec d'abord ; `q_save_done()` n'a aucun test aujourd'hui.
- **Sondé** : 29/12, `playlists`.

### `plf_step()` — une recherche refusée finit la passe sans rien devoir
- **Classe** : défaut (trouvé en vérifiant le constat sur
  `plf_start()` ; confiance 0,6).
- **Constat** : `load_pltracks()` lance la passe quand `db_blocked()`
  est faux, mais la recherche ne s'ouvre qu'une ou plusieurs images
  plus tard, le hachage fait. Si `tagcache_search()` refuse alors —
  elle refuse dès qu'un commit a commencé ou que la base n'est pas
  prête —, `plf_step()` appelle `plf_stop()` et rien ne marque la
  colonne `stale` : `db_watch()` ne rappellera pas `pl_name_late()`.
  Les lignes hors des vingt-quatre de `pl_name_now()` gardent leur nom
  de fichier jusqu'à ce que la liste soit rouverte.
- **Vérifié** : lecture de `plf_step()`, `load_column()`,
  `db_watch()`, et de la garde en tête de `tagcache_search()`.
  [INFÉRENCE] sur la fréquence : la fenêtre est celle du hachage,
  quelques images ; non observé sur l'appareil.
- **Remède** : au refus, marquer la colonne comme `load_column()` le
  fait (les titres sont dus), au lieu d'abandonner.
- **Risque** : `db_cols_wait` est privé à `shell.c` ; le remède ajoute
  un passage entre les deux modules. Filet : le faux
  `tagcache_search()` de `tools/ipod6g/tests/fake.c` ne sait pas
  refuser ; l'y apprendre, test vu en échec, avant la correction.
- **Sondé** : 29/12, `playlists`.

### `pl_append()` — un doublon se juge au hachage seul, et pas dans le lot ajouté
- **Classe** : défaut (propriété 9 de la sonde B : après un ajout,
  aucun chemin en double) ; deux petits, une seule fonction.
- **Constat** : (a) une piste est dite « déjà là » si son `path_hash()`
  est dans le fichier ; `db_match()` confirme par le chemin, pas
  `pl_append()` : une collision écarte en silence une piste absente.
  (b) Les pistes ajoutées ne sont comparées qu'au fichier, pas entre
  elles : une playlist qui porte deux fois un chemin, versée dans une
  autre, l'y met deux fois. (c) La lecture du dernier octet n'est pas
  testée : si elle échoue, le fichier est pris pour terminé par un
  saut de ligne, et le premier chemin ajouté se colle à la dernière
  ligne.
- **Vérifié** : lecture de `pl_append()` et de `db_match()` ;
  `t_append()` couvre le doublon contre le fichier, pas les trois cas.
- **Remède** : (b) verser chaque chemin écrit dans la table ; (c)
  rendre -1 si la lecture échoue ; (a) reste un choix : garder les
  chemins coûte la mémoire que le hachage évite.
- **Risque** : (a) à 3 000 pistes contre 1 000 ajoutées, de l'ordre
  d'une chance sur mille par ajout [INFÉRENCE, calcul]. Filet :
  `t_append()`, un cas par lettre, vu en échec.
- **Sondé** : 29/12, `playlists`.

### `pl_name_now()` — le seul pilote qui renomme une ligne sans oublier sa coupe
- **Classe** : défaut, passager (classe 6 à l'origine).
- **Constat** : `plf_hit()`, `queue_title()` et `review_fill()`
  remettent `fit_w` et `sfit_w` à zéro quand la base nomme une ligne ;
  `pl_name_now()` non. Appelé par `pl_name_late()` sur des lignes déjà
  dessinées sous leur nom de fichier, il laisse `row_fit()` couper le
  titre à la longueur de l'ancien nom, jusqu'à ce que la passe par
  tranches repasse sur la ligne et la nomme une seconde fois (la
  chaîne est alors deux fois dans l'arène).
- **Vérifié** : `grep -n 'fit_w = ' apps/shell/*.c` ; lecture de
  `row_fit()` et de `pl_name_late()`. Non observé à l'écran.
- **Remède** : un seul pas « chercher, nommer, oublier la coupe » pour
  `pl_name_now()` et `queue_title()` (c'est la redite d'AUDIT2 §5,
  « trois façons de nommer une ligne de piste », avec son écart).
- **Risque** : faible. Filet : `tools/ipod6g/tests/run.sh playlists
  queue`, un cas qui lit `fit_w` après `pl_name_late()`, vu en échec.
- **Sondé** : 29/12, `playlists`.

### `pl_open()` — un champ de `struct plreader` n'est pas initialisé
- **Classe** : défaut latent (garantie tenue par un ordre d'écriture).
- **Constat** : `pl_open()` pose quatre des cinq champs ; `no_nl`
  part avec ce que la pile contenait. Ce qui sauve : `pl_line()`
  commence par remplir son tampon, et cette branche remet le champ à
  faux avant sa première lecture.
- **Vérifié** : lecture des deux fonctions ; les six lecteurs
  déclarent la structure sur la pile.
- **Remède** : un initialiseur désigné dans `pl_open()`.
- **Risque** : aucun ; même comportement. Filet : `t_reads()`.
- **Sondé** : 29/12, `playlists`.

### `plf_start()` — adopte une recherche encore ouverte
- **Classe** : 5 à l'envers (la garde qu'une règle écrite demande
  manque sur un chemin) ; rabaissé de P1 à P3 à la vérification.
- **Constat** : `plf_start()` ne touche ni `plf.searching` ni la
  recherche ; `pl_name_late()` l'appelle sans `plf_stop()`. L'état ne
  s'atteint que si `db_blocked()` change entre son test dans
  `load_pltracks()` et celui qui suit dans `load_column()`, soit
  pendant `pl_name_now()` : non établi. Et la conséquence annoncée par
  la sonde (lignes restées sous leur nom de fichier) ne tient pas :
  les entrées déjà parcourues ont nommé leurs lignes, qui ne sont pas
  relues. Reste une règle d'ARCHITECTURE.md §3 tenue par la discipline
  de chaque appelant.
- **Vérifié** : `grep -n 'plf_start\|plf_stop' apps/shell/*.c` ;
  lecture de `plf_step()` et `plf_hit()`.
- **Remède** : `plf_stop()` en tête de `plf_start()`.
- **Risque** : aucun connu. Filet : `tools/ipod6g/tests/run.sh
  playlists`, puis l'appareil (une playlist ouverte pendant une mise
  à jour de la base).
- **Sondé** : 29/12, `playlists`.

### `pl_rows()` — chaque fichier lu jusqu'au bout pour écrire « N tracks »
- **Classe** : 2, et sonde B (propriété 2 : lister le catalogue
  n'ouvre aucun fichier inchangé).
- **Constat** : la boucle de `pl_rows()` prend les deux premiers
  chemins pour les pochettes, puis lit jusqu'à la fin pour le seul
  sous-titre. C'est le pire appui restant du BACKLOG.md (99,5 ms).
- **Vérifié** : lecture ; `n` n'a pas d'autre lecteur.
- **Remède** : deux, à choisir par l'utilisateur. Couper le compte
  (la lecture s'arrête au deuxième chemin ; la ligne perd sa seconde
  ligne, donc sa géométrie change). Ou le garder et le mettre en
  cache par taille et date du fichier, ce que la sonde B dessine : un
  fichier de plus à tenir.
- **Risque** : aucun des scénarios ne passe par la liste des
  playlists. Filet : en écrire un d'abord, puis l'appareil pour le
  temps.
- **Sondé** : 29/12, `playlists`.

### `plload_log()` — une mesure qui ne voit pas le cas lent, et la seule raison d'une dépendance
- **Classe** : 2 et 3.
- **Constat** : `struct plload` n'est écrit que dans la branche où
  `db_blocked()` est faux : l'ouverture pendant une mise à jour, la
  lente, n'entre jamais dans « slowest ». Sa campagne est close (92,1
  ms). Et `art_log()` l'imprime : c'est tout ce que `art` prend à
  `playlists`.
- **Vérifié** : `tools/ipod6g/deps.py why art playlists` ;
  `tools/ipod6g/reach.py without plload_log` (196 octets de code, 130
  de constantes, d'après la sonde ; non relancé).
- **Remède** : au choix, supprimer la mesure, ou sortir son écriture
  de la garde. Dans les deux cas l'appel monte de `art_log()` à
  `write_log()`, avec `loads_log()` et `sound_log()` qui n'ont rien à
  faire au milieu des pochettes non plus.
- **Risque** : l'ordre des lignes du journal change ; ni `verdict.sh`
  ni un test ne lisent celle-ci. Dépend du constat sur
  `dir_key()` : appliqué, il garde `art` lié à `playlists`.
- **Sondé** : 29/12, `playlists`.

### `pl_count()` — le dossier relu dans l'appui, le compte étant déjà tenu
- **Classe** : 2 et 6.
- **Constat** : `qm_open_for()` appelle `pl_count()` pour savoir s'il
  y a une playlist où ajouter : un parcours du dossier dans l'appui
  qui ouvre le menu d'Up next, alors que `n_playlists` tient ce
  nombre, rafraîchi par `pl_sync()` et `home_scan()`. `addt_close()`
  le recalcule de même deux lignes après avoir rechargé la colonne qui
  le contient.
- **Vérifié** : `grep -n 'pl_count\|n_playlists' apps/shell/*.c`.
- **Remède** : lire `n_playlists` dans `qm_open_for()` ; dans
  `addt_close()`, le prendre à la colonne.
- **Risque** : une playlist apparue sans passer par les trois points
  de rafraîchissement (USB : `home_scan()` y passe). Filet :
  `tools/ipod6g/scenarios/queue`.
- **Sondé** : 29/12, `playlists`.

### `pl_resolve()` — le balayage de `pl_plain()` écrit une seconde fois
- **Classe** : 6, et 4 pour le paramètre.
- **Constat** : `pl_plain()` et le début de `pl_resolve()` posent les
  mêmes questions avec le même emboîtement et deux commentaires qui se
  paraphrasent ; `pl_keep()` appelle l'un puis, s'il dit non, l'autre
  qui recommence. Le paramètre `size` de `pl_resolve()` et de
  `pl_keep()` vaut `MAX_PATH` à chaque appel, test compris. Dans
  `pl_plain()`, le cas `p == line` est exclu par la première ligne.
- **Vérifié** : lecture ; `grep -n 'pl_resolve' apps/shell/*.c
  tools/ipod6g/tests/*.c`.
- **Remède** : `pl_resolve()` demande à `pl_plain()` après avoir ôté
  les blancs de fin ; la conversion des `\` passe sur le chemin rare.
- **Risque** : `pl_resolve()` réécrit sa ligne en place ; aucun
  appelant ne la relit. Filet : `t_resolve()`.
- **Sondé** : 29/12, `playlists`.

### `pl_name_path()` — le chemin d'une playlist se compose à trois endroits
- **Classe** : 6.
- **Constat** : le même format, avec le même test de barre finale,
  dans `pl_rows()`, `pl_name_path()` et `pl_path()`, cette dernière
  restée dans `shell.c`.
- **Vérifié** : `grep -n "strlen(pd) - 1" apps/shell/*.c`.
- **Remède** : `pl_name_path()` survit ; `pl_path()` vient à côté
  d'elle dans `playlists.c` et l'appelle, `pl_rows()` aussi.
- **Risque** : `deps.py check` verra un export changer de module, à
  bénir ; le faux `pl_path()` de `tools/ipod6g/tests/fake.c` sort.
  Filet : `tools/ipod6g/tests/run.sh playlists`, `check.sh deps`.
- **Sondé** : 29/12, `playlists`.

### `dir_key()` — réécrite à la fin de `track_key()`
- **Classe** : 6.
- **Constat** : les six dernières lignes de `track_key()` sont
  `dir_key()` mot pour mot.
- **Vérifié** : lecture des deux.
- **Remède** : `track_key()` appelle `dir_key()`.
- **Risque** : garde `art` dépendant de `playlists`, que le constat
  sur `plload_log()` voulait défaire ; la déplacer dans `art.c` ferme
  un cycle pour `queue` (d'après la sonde, `deps.py why queue art`
  est vide ; non relancé). À décider avec l'autre. Filet : la pochette
  d'une piste sans étiquette sur Now Playing, à l'appareil.
- **Sondé** : 29/12, `playlists`.

### `pl_paths()` — la boucle de `load_pltracks()` sans son chemin court
- **Classe** : 6.
- **Constat** : `pl_paths()` relit un fichier comme `load_pltracks()`
  mais résout chaque ligne dans un tampon puis la copie, là où l'autre
  passe par `pl_keep()`, mesuré pour ce cas. Son seul appelant est
  `pick_open()` : une playlist entière versée dans une autre, dans un
  appui.
- **Vérifié** : lecture des deux.
- **Remède** : `pl_paths()` appelle `pl_keep()`.
- **Risque** : faible. Filet : aucun test ne passe par `pick_open()` ;
  appareil.
- **Sondé** : 29/12, `playlists`.

### `psel` — « les pistes déplacées d'un bloc » s'épelle dans deux modules
- **Classe** : 6 et 3.
- **Constat** : `list_thumb()` et `row_cover_of()` portent la même
  condition sur `lift` et `psel`, l'une pour dessiner la pile,
  l'autre pour ne pas faire voler une pochette. `scene` ne prend rien
  d'autre à `playlists`.
- **Vérifié** : `grep -n 'psel.moving' apps/shell/*.c` ;
  `tools/ipod6g/deps.py why scene playlists` (d'après la sonde).
- **Remède** : un prédicat exporté par `playlists`.
- **Risque** : un export de plus, à bénir. Filet : aucun scénario ne
  déplace un groupe ; en écrire un d'abord.
- **Sondé** : 29/12, `playlists`.

### `pl_reload()` — « relire la colonne, retrouver la ligne », deux fois ici
- **Classe** : 6 (redite d'AUDIT2 §5, ancres précisées).
- **Constat** : `pl_reload()` et la branche des pistes de `pl_sync()`
  font les cinq pas de `load_keep()` et de `recent_sync()` : garder
  l'identité, `load_column()`, chercher, `col_place()`,
  `header_for()`. Seul le critère diffère. `pl_reload()` garde pour
  cela un tampon statique de 260 octets qu'une variable locale
  remplace.
- **Vérifié** : lecture de `pl_reload()` et `pl_sync()` ; les deux
  autres d'après la sonde.
- **Remède** : `load_keep()` prend le critère.
- **Risque** : `pl_sync()` éteint `psel` avant de relire, ce qui doit
  rester de son côté. Filet : `t_told()` ; quatre modules touchés.
- **Sondé** : 29/12, `playlists`.

### `PL_TRACKS` — menus retraits, un seul commit
- **Classe** : 1 et 6.
- **Constat** : `PL_TRACKS`, `PL_NEW` et `PT_ADD` sont définis dans
  l'en-tête et de nouveau dans `playlists.c` (aucune porte ne le
  voit, les deux textes sont identiques) ; `pl_rows()` y est déclarée
  une seconde fois ; `pick` garde un champ `src` de 260 octets lu
  seulement dans `pick_open()` ; la recherche de borne basse de
  `db_match()` est récrite dans `pl_append()` ; `struct plscan` tient
  `run` pour chaque piste et ne le lit que pour la première.
- **Vérifié** : `grep -n 'PL_TRACKS\|PL_NEW\|PT_ADD' apps/shell/*.[ch]` ;
  lecture.
- **Remède** : les retirer.
- **Risque** : aucun. Filet : `tools/ipod6g/tests/run.sh playlists`,
  `check.sh sim device`.
- **Sondé** : 29/12, `playlists`.
