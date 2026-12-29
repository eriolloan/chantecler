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
constats, dont huit corrigés depuis et sortis d'ici. Les défauts
d'abord, puis les coupes, les plus chères en tête. Ce que la sonde a
réfuté est au BACKLOG.md, « Sonde du 29/12 ».

### `pq_play()` — la file en place est supprimée avant que l'autre prenne son nom
- **Classe** : défaut (trouvé en corrigeant `pl_rewrite()`, qui avait
  le même geste ; hors du module sondé).
- **Constat** : `pq_play()`, quand la file en place n'est pas gardée,
  supprime le fichier de contrôle du cœur puis renomme la file
  précédente à sa place ; `queue_new()` supprime la file précédente
  puis renomme celle que le cœur vient d'écarter. Une coupure entre
  les deux gestes, et le fichier supprimé n'a pas de remplaçant.
  L'enjeu est moindre que pour une playlist : c'est une file, et
  l'autre moitié de l'échange reste sur le disque.
- **Vérifié** : `grep -n -B4 'rename(' apps/shell/*.c` ; `rbfs_rename()`
  remplace une cible existante sans qu'on la supprime.
- **Remède** : renommer par-dessus, comme `pl_rewrite()` (décision 35).
- **Risque** : le fichier de contrôle est celui que le cœur tient ;
  `pq_play()` arrête la lecture avant, à relire avant de couper. Filet :
  aucun test hôte ne passe par là ; appareil (Up next, reprendre la
  file précédente, les deux cas de `pq_capture()`).
- **Sondé** : 29/12, `input`, `shell` (en passant).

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
