# Ce que le fork change, et pourquoi (iPod 6G)

Base : Rockbox `4e9eabb14e`. Branche : `fork-main`.

Chaque entrée donne ce qui a été constaté, la correction, le résultat et le
commit. Les mesures ont été prises sur l'iPod 6G sauf mention contraire.

Le champ **Portée** dit à qui la modification profite :
- **générique** : toutes les cibles, utile à Rockbox tel quel ;
- **6G** : pilote ou réglage propre à l'iPod 6G (S5L8702, CS42L55) ;
- **interface** : n'existe qu'avec l'interface du fork (`HAVE_SHELL`).

## Performances

### Le clavier dessinait son anneau pixel par pixel à chaque image

- **Portée** : interface. `apps/shell/keyboard.c`, `views.c` (+
  `views_init()`), `shell.c` (l'appel au boot).
- **Constat** (appareil, relevé du 01/01, `frames-20270101b.txt`) :
  le clavier portait 21 des 23 gels de la session — neuf dessins
  complets de ~335 ms au repos (vue `V_KB`, non boosté), l'ouverture
  et la fermeture à 11 images/s (79–86 ms par image), et le
  `gap_max_ms` de la session (91 ms).
- **Cause** : `kb_arcs()` sur l'anneau entier, ~46 000 pixels avec
  deux divisions entières par arc et par pixel, un `isqrt` par ligne
  et un arctan par pixel dans les arcs angulaires — pour deux couches
  (l'anneau passif, le segment pâle des touches spéciales) qui ne
  bougent jamais.
- **Correction** : leur couverture est calculée une fois au boot
  (`kb_init()`, appelée par `views_init()`), avec l'arithmétique de
  `kb_arcs()` même ; le dessin rejoue les mêmes `put_px` dans le même
  ordre — au pixel près — depuis les tables (46 Ko + 4 Ko). Seul
  l'arc de la touche allumée est encore calculé — et le relevé du
  quatrième branchement (01/01, `frames-20270101d.txt`, tables
  posées) a montré qu'il marchait encore l'anneau entier :
  `kb_arcs()` balayait toute la couronne pour un arc de 16°, ~186 ms
  au repos restants. Second coup : le balayage est borné à la boîte
  du secteur (les arcs angulaires échantillonnés le long de leurs
  deux bords, marges pour les fins douces). Les deux gels de ~350 ms
  à la **fermeture** sont un autre poste (le rappel `done()` écrit
  sur le disque dans l'appui) et restent.
- **Résultat** : scénario `keyboard` au pixel près (deux passages à
  chaque coup, repli à 0° compris) — le rendu est identique. Premier
  coup mesuré au quatrième branchement : `gap_max_ms` 87 → 55 (sous
  le budget), transitions 11,6 → 20 images/s, dessin 79 → 43 ms
  boosté, mais 14 gels de ~186 ms au repos restaient — l'arc allumé.
  Confirmé sur l'appareil le 01/01, cinquième branchement
  (`frames-20270101e.txt`, session clavier) : **verdict tout vert,
  le premier depuis l'instauration des budgets** — `freezes` 0,
  `gap_max_ms` 54, l'ouverture et la fermeture à 43,6 et
  44,2 images/s, le nœud `view` à 9,5 et 8,7 ms (79 au départ).

### Modifier une grande playlist gelait une seconde

- **Portée** : `apps/shell/playlists.c` (`pl_rewrite()`),
  `tools/ipod6g/tests/t_playlists.c`.
- **Constat** : 1 071 et 981 ms dans l'appui, une piste retirée puis
  une autre déplacée dans une playlist de 3 017 pistes (226 Ko).
- **Cause** : la réécriture copiait piste par piste — un
  positionnement, une lecture et une écriture de quelques dizaines
  d'octets pour chacune.
- **Correction** : les pistes qui se suivent dans le fichier comme
  dans la liste partent en une seule copie. Une piste retirée ou
  déplacée laisse trois ou quatre suites.
- **Résultat** : test hôte, 2 000 pistes, une retirée puis une
  déplacée : une poignée de lectures (les deux cas vus en échec
  avant). Appareil (29/12), même playlist, retraits et déplacements,
  en lecture aussi : contenu juste, et le pire gel de la session est
  de 381 ms. Cinq gels de 333 à 381 ms restent ; le journal ne nomme
  pas leur geste, et il porte aussi 313,8 ms pour la reprise de
  l'accueil lisant la playlist : **la part de la réécriture dans ce
  reste n'est pas chiffrée**.

### La liste des playlists lisait chaque fichier jusqu'au bout
- **Portée** : interface. `apps/shell/playlists.c` ;
  `tools/ipod6g/scenarios/playlists/` (nouveau) ;
  `tools/ipod6g/tests/t_playlists.c`.
- **Constat** (appareil, `frames.txt`, puis sonde du 29/12) : ouvrir
  Playlists, 99,5 ms, le pire appui restant. Cinq fichiers, dont un
  de 226 Ko.
- **Cause** : la liste écrit « N tracks » sous chaque nom, et seul le
  bout d'un fichier dit combien il a de pistes. `pl_rows` prenait les
  deux premiers chemins pour les pochettes, puis lisait tout le reste
  pour ce seul nombre.
- **Correction** : le compte est gardé, avec la taille et la date que
  le fichier avait (`struct plcount`, 64 playlists, 1 Ko) ; un fichier
  qui a toujours les deux n'est lu que jusqu'à sa deuxième piste, un
  autre est recompté. `.rockbox/playlist_counts.dat` porte la table
  d'un démarrage à l'autre ; perdu, tout est recompté une fois. Le
  dossier se lit maintenant en une passe, fichier par fichier.
- **Résultat** (hôte) : relistée, une playlist de 2 000 pistes coûte
  une lecture au lieu de sept ; le compte suit un fichier qui change
  de taille, de date, ou de nom (quatre cas, chacun vu en échec sur la
  faute qu'il garde). Simulateur : la liste, ouverte deux fois, au
  pixel près ce qu'elle était. Appareil (29/12) : comptes justes à
  chaque ouverture, après redémarrage, et après une piste retirée ;
  les cinq comptes sont dans `playlist_counts.dat`. Un démarrage, la
  liste ouverte quatre fois sans rien modifier : **59,4 ms** pour la
  plus lente, au lieu de 99,5 ; aucun gel au relevé. Le journal ne
  garde que la plus lente : c'est un plafond pour les quatre, la
  première lisant en plus le fichier des comptes. Quand un fichier a
  changé, il est recompté et la table écrite dans l'appui : 103,8 ms
  au retour dans la liste après une piste retirée du fichier de
  226 Ko.

### Une tuile qui se retourne divisait à chaque pixel
- **Portée** : interface. `apps/shell/grid.c`.
- **Constat** (appareil, consigné au `BACKLOG.md`) : une image de 78 ms pendant
  une série de retournements de la grille d'accueil, le panneau
  coûtant alors 33 ms au repos.
- **Cause** : `hg_flip_cover` cherchait la rangée de chaque pixel par
  une division, que ce processeur fait par un appel : 9 000 par image
  pour trois faces qui tournent.
- **Correction** : la rangée avance par pas, son reste reporté ;
  quatre divisions par colonne, aucune par pixel. Au pixel près le
  même tracé (373 230 cas comparés au simulateur, 98 796 dessinés).
- **Résultat** (appareil, Music laissé au repos, retournements vus,
  15 lignes `idle` au relevé) : image dessinée en 10,5 ms au pire,
  `home-panel` 7,0 ms ; aucune image en retard.

### Deux pochettes qui se croisent étaient remises à l'échelle à chaque image
- **Portée** : interface. `apps/shell/art.c`.
- **Constat** (appareil, `frames.txt`) : la molette sur le menu
  d'accueil : `art_max` 16 ms, `home-panel` 21 ms au pire, des écarts
  de 30 ms entre deux images.
- **Cause** : une pochette dessinée à une autre taille que la sienne
  est mise à l'échelle une fois, puis recopiée ; ce cache n'avait
  qu'une place. De Podcasts à Audiobooks les deux panneaux se croisent,
  chacun avec sa pochette : chacune chassait l'autre, à chaque image.
- **Correction** : deux places (`SCALED_N`), la moins récemment
  dessinée cède. 39 Ko de plus sur la mémoire de l'interface.
- **Résultat** (appareil) : `art_max` 3 à 4,5 ms (9,3 au pire, une
  fois), `home-panel` 13 ms au lieu de 21, 42–43 im/s.

### L'accueil défilait à 27 images par seconde
- **Portée** : interface. `apps/shell/grid.c`, `apps/shell/widgets.h`.
- **Constat** (appareil, `frames.txt`) : la molette sur le menu
  d'accueil : 27 à 29 im/s, seul écran sous 40 ; `home-panel` 26 ms par
  image, 35 quand une pochette de Podcasts arrive avec.
- **Cause** : la grille de Music passait ses tuiles, 35 000 pixels par
  image, par `scale_cover`, le rééchantillonnage d'une pochette qui
  change de taille. Les tuiles sont à leur taille, sur des rangées
  entières : seule leur dérive tombe entre deux pixels. Et `put_px`,
  sous `-Os`, était un appel de fonction par pixel.
- **Correction** : `hg_tile_cover` mélange chaque pixel avec son voisin
  de rangée, d'un poids unique pour la tuile ; au pixel près ce que
  `scale_cover` dessinait (258 048 cas comparés au simulateur). `put_px`
  forcé en ligne ; `scale_cover` n'a plus d'appelant hors de `art.c`.
- **Résultat** (appareil) : défilement à 40–42 im/s, image dessinée en
  10 à 18 ms au lieu de 32 ; `home-panel` 21 ms au pire (dont 16 de
  pochettes), 7 à 8 ms au repos sur Music.

### Marquer une émission entière gelait l'interface plusieurs secondes
- **Portée** : générique pour `apps/tagcache.c` (`queue_command`,
  `tagcache_commands_room`) ; interface pour `apps/shell/marks.c`.
- **Constat** (appareil, `frames.txt`) : « Mark All Played » puis
  « Mark All Unplayed » sur une émission : deux passes de boucle de
  4 652 et 4 414 ms, tout dans le traitement du bouton.
- **Cause** : un épisode marqué met trois écritures dans la file de
  commandes de la base, qui en tient 31. Pleine, `queue_command()` dort
  jusqu'à ce que le fil de la base la vide, et ce fil ne se réveille
  qu'une fois par seconde : chaque dizaine d'épisodes au-delà de la
  première coûtait jusqu'à une seconde, quel que soit le disque. Le fil
  du son passe par la même file.
- **Correction** : file pleine, `queue_command()` réveille le fil
  (`Q_RUN_COMMANDS`) ; l'attente devient le temps des écritures.
- **Résultat** (simulateur) : scénario `markshow`, une émission de douze
  épisodes ajoutée au disque de test : 780 ms de gel avant, aucun après.
  Sur l'appareil, la même émission marquée puis démarquée : 104 ms deux
  fois dans le traitement du bouton, encore 4 ms au-dessus du seuil de
  gel.
- **Second temps** : le bouton ne fait plus que poser la marque
  (`ep_mark_set`), ses trois écritures sont dues. La boucle les remet à
  chaque passe (`ep_marks_step`), autant que la file en prend sans
  attendre ; file pleine, `tagcache_commands_room()` demande au fil de
  la vider tout de suite. Les marques dues partent d'un coup quand le
  cœur sauvegarde, à l'extinction et au branchement USB (`shell_flush`,
  appelé de `system_flush()`). Là, c'est le fil appelant qui vide la
  file (`tagcache_commands_make_room`) : celui de la base, une fois le
  câble annoncé, attend le débranchement et ne répond plus. Sous un
  commit, ce qui ne tient pas dans la file reste dû jusqu'à sa fin.
  La dernière marque remise, la boucle demande à la base d'écrire sa
  file tout de suite (`tagcache_commands_write`) au lieu d'attendre le
  repos du disque : une réinitialisation à la main (SELECT+MENU), dont
  le firmware n'est pas averti, perdait les dernières marques (6 sur 53
  sur l'appareil, trois fois de suite). Avec l'écriture immédiate, les
  53 y survivent, comme à une extinction par PLAY.
  Les marques ont leur fichier, `marks.c`, et leurs tests hôte
  (`t_marks`, sept cas).
  Sur l'appareil, une émission de 53 épisodes marquée non lue puis
  lue : aucune passe au-dessus de 100 ms, 24,5 ms pour l'image la plus
  tardive des deux transitions qui portent le marquage ; les 159
  écritures sont dans l'index relu sur le disque.
- **Une commande par marque** : compteur de lecture et point de reprise
  partent dans une seule commande et une seule écriture de l'entrée
  (`tagcache_mark_played`). Trois écritures laissaient, sous une
  réinitialisation tombée entre deux, un épisode lu avec son point de
  reprise ; et la file de la base tient 31 marques au lieu de 10.

### Podcasts ouvert dans les secondes du démarrage gelait 367 ms
- **Portée** : interface. `apps/shell/input.c`, `apps/shell/shell.c`,
  `apps/shell/stats.c`.
- **Constat** : relevé du 28/12, à `up=3s`, 375 ms dans le traitement
  du bouton qui ouvre Podcasts (`shows 366.9`). La même liste coûte
  44 ms sur un autre relevé, 3 ms quand le parcours de l'accueil l'a
  précédée.
- **Cause** : la liste parcourt tous les fichiers de la base dans la
  pression qui l'ouvre. Tant que la copie en RAM de la base n'est pas
  chargée, ce parcours lit le disque, en concurrence avec le démarrage.
  Que la copie ait manqué à cet instant n'est pas mesuré : c'est
  l'écart entre 367 et 44 ms qui le fait penser.
- **Correction** : copie en route (`ram_coming()`), la section ouvre
  sur son en-tête seul et sa liste arrive quand la copie est là
  (`section_waits`, le même relais que pour une base en cours de mise
  à jour). Audiobooks suit la même règle. La liste s'ouvre dès que la
  copie est là, sans attendre la fin de la mise à jour du démarrage :
  un premier essai héritait de cette attente-là, 2 s d'en-tête vide
  sur l'appareil. La ligne d'un gel dit maintenant si la base était sur
  le disque, et le relevé compte ces attentes et la plus longue.
- **Résultat** : au simulateur, copie retenue neuf secondes : en-tête
  seul, puis la liste d'elle-même ; les touches pendant l'attente ne
  cassent rien. Sur l'appareil, Podcasts ouvert dès l'accueil : aucun
  gel, une attente de 924 ms dont 403 sous le vol d'entrée, puis la
  liste chargée en 43,5 ms pendant la mise à jour de la base.

### La molette ne perd plus de crans
- **Portée** : interface et pilote. `apps/shell/shell.c`,
  `firmware/target/arm/ipod/button-clickwheel.c`.
- **Constat** : par-dessus Now Playing, le curseur de luminosité du
  quickscreen avançait très lentement (mesure utilisateur : 3,75 tours
  pour parcourir la jauge, 1,3 tour attendu) ; normal ailleurs.
- **Cause**, en deux couches :
  1. `light_by()` ignorait le compte de crans de l'événement
     (`wheel_notches()`), au contraire des autres réglages ;
  2. surtout, le pilote de la molette ne poste un événement que quand la
     file est vide, et sur le chemin `HAVE_SCROLLWHEEL` il postait
     toujours `count = 1` en **jetant** `accumulated_wheel_delta` : tous
     les crans tournés pendant qu'un événement attendait étaient perdus.
     Sur NP, une image dure 23,5 ms et la file est souvent occupée :
     ~2 crans sur 3 disparaissaient. L'accélération ne compense pas sous
     270°/s.
- **Correction** : la luminosité et Sleep prennent `dir * fast` ; le
  pilote poste le compte réel de crans accumulés (reste conservé pour le
  cran suivant, plafond 0x7f). Toute l'interface en profite : listes,
  réglages, seek reçoivent le mouvement réel au lieu d'un cran par
  événement.
- **Résultat** (mesure utilisateur) : jauge complète en 1,25 tour.
  Restait des sauts : les crans groupés d'un événement avançaient la
  cible de 4-6 d'un coup, jauge et rétro-éclairage sautaient avec.
  Complément : la molette ne déplace plus que la **cible** (le réglage
  sauvé) ; chaque image, l'interface marche la valeur appliquée vers la
  cible (±2 par image, `light_step()`), et la jauge comme le
  rétro-éclairage traversent les valeurs intermédiaires. Première
  version trop lente (plusieurs secondes de rattrapage, mesure
  utilisateur) : le pas de lissage ne marquait pas l'image à redessiner,
  et sur Now Playing au repos la jauge n'était redessinée qu'au rythme
  du quart de seconde — 8 unités/s. Deux correctifs : chaque pas marque
  `dirty` (le dessin cadence le lissage à l'écran), et le lissage compte
  comme animation dans la condition recalculée en bas de boucle — c'est
  elle qui décide le sommeil de 250 ms (`HZ/4`) du repos NP, resté actif
  à la deuxième tentative, d'où une traîne identique sur NP seulement.
  Restaient des à-coups et jusqu'à 2 s de traîne (observation
  utilisateur) : le lissage avançait **par image** (±2), donc en retard
  à chaque image calée ; passé au **temps** (une unité par 10 ms).
  Restaient des accélérations-décélérations en retard sur le geste : le
  relevé `frames-light.txt` écarte les calages (aucune image en retard
  pendant les essais, deux 57 ms au décodage d'une pochette à
  l'ouverture) — c'était la **vitesse fixe** elle-même, 100 unités/s,
  distancée dès que l'accélération de la molette pousse la cible plus
  vite, puis en traîne constante. Passé en **poursuite proportionnelle**
  : un quart de l'écart par battement de 10 ms (minimum 1), loin = vite,
  près = lent ; le curseur suit la cadence du geste, se pose en ~150 ms
  du plein écart, et une image calée ne retarde rien (le battement
  suivant rattrape, horloge resynchronisée au départ du geste). Le
  pilote LCD avait été mis hors de cause par `frames-lcdsleep.txt`
  (42-44 i/s soutenues).
  **Cause racine, trouvée par l'expérience témoin** (une jauge Volume
  brute, sans lissage, à la place de Sleep — TEMPTEST) : elle traînait
  **pareil**. Après chaque image, Now Playing au repos dormait dans un
  `rb->sleep(HZ/4)` aveugle aux boutons : toute entrée sur NP — crans,
  touches — attendait jusqu'à 250 ms dans la file, puis arrivait en
  paquet. Le sommeil est remplacé par le plafonnement du timeout de
  l'attente de boutons (`button_get_w_tmo`, HZ/4 sur NP au repos) : même
  cadence de réveil pour l'affichage du temps écoulé, mais un cran ou
  une touche réveille la boucle immédiatement. Toutes les couches
  précédentes restent justes (crans non perdus, lissage temporel
  proportionnel) ; elles masquaient chacune un étage du même symptôme.
- **Résultat** (utilisateur, sur l'appareil) : les deux jauges collent
  au geste. Jauge Volume TEMPTEST retirée, Sleep de retour.

### USB ignoré sur Track Info ouvert depuis Up next ; fondu sous le header
- **Portée** : interface. `apps/shell/shell.c` (`handle`, `handle_event`,
  `draw_info`).
- **Constat** (appareil) : branché en USB sur Track Info, l'iPod ne
  réagissait pas (ni écran USB, ni montage) ; ailleurs, oui.
- **Cause** : sur Now Playing, la vue d'infos gardait tout sauf MENU
  (`b3112f7c35`), donc aussi `SYS_USB_CONNECTED`. Le clavier et le
  déplacement d'une ligne de playlist avaient le même défaut : leurs
  gestionnaires rendent toujours true.
- **Correction** : `handle()` envoie les événements système
  (`SYS_EVENT`) à `handle_event()` avant toute vue ; les vues ne gardent
  plus que les boutons. Le fondu : les lignes remontées traversent
  l'espace de 12 px sous le header en s'estompant jusqu'au fond.
- **Résultat** (simulateur) : USB branché sur Track Info depuis Up next
  et depuis la bibliothèque : écran USB connected. Le fondu n'apparaît
  qu'une fois la liste défilée.

### Track Info : la page qui pousse partout, séparateurs, marge
- **Portée** : interface. `apps/shell/shell.c` (`go`, `fx_for`,
  `node_delta`, `draw_info`, `info_handle`).
- **Demande** : Track Info et Album Info ouverts depuis la bibliothèque
  entrent comme depuis Up next ; des séparateurs entre les lignes ; une
  marge sous la dernière.
- **Correction** :
  - `go()` note si la vue ouverte est celle des infos (`view_push`) ; sa
    fermeture rejoue la même transition. Les autres vues (Storage,
    Time & Date, Equalizer, Legal Notices) gardent la leur hors Now
    Playing.
  - Le titre et les pochettes en pile suivent désormais le décalage
    horizontal d'une transition, comme le header et les colonnes.
  - Un filet `C_SEP` entre deux lignes d'info. Les lignes défilent par
    lignes entières, la dernière étape s'arrêtant 12 px sous la dernière
    ligne ; elles sont coupées sous le header, plus au bord de l'écran.
- **Résultat** (simulateur, ralenti 40×, code temporaire retiré) : depuis
  le menu d'une piste, la page pousse le header, la liste passive et le
  menu à gauche, et les ramène ; en bas, Size suivi de la marge.

### Vues par-dessus Now Playing : une page qui pousse
- **Portée** : interface, transitions. `apps/shell/shell.c` (`fx_for`,
  dessin de la feuille).
- **Constat** (appareil) : Track Info ouvert depuis Up next arrivait par
  dessus l'écran, qui ne bougeait pas puis disparaissait d'une image à
  l'autre à la fin.
- **Cause** : le preset des vues fait glisser la vue de 48 px et fondre
  l'écran dessous ; Up next et la feuille de Now Playing ignorent
  l'opacité, donc restaient pleins jusqu'au bout. Un fondu n'irait pas
  non plus : Up next couvre la pochette, qui transparaîtrait.
- **Correction** : quand Now Playing est ouvert, une vue (Track Info, le
  clavier) est une page de plus : elle entre par la droite en poussant
  Now Playing et Up next vers la gauche, bord à bord, sans fondu, en
  260 ms ; le retour fait l'inverse. Pendant ces transitions la feuille
  ne repeint pas son fond, qui couvrait la vue sur le départ.
- **Résultat** (simulateur, ralenti 40×, code temporaire retiré) : les
  deux pages se suivent bord à bord à l'aller et au retour, menu d'Up
  next compris.

### Up next : Track Info dans le menu des pistes
- **Portée** : interface. `apps/shell/shell.c` (`qm_open_for`, `qm_act`,
  `scene_build`, gestion des boutons).
- **Constat** : le menu d'une piste d'Up next n'avait pas Track Info.
- **Correction** : Track Info après Remove et Move (ou après Rating pour
  la piste en cours), absent pour les chapitres d'un livre. La vue
  d'infos s'ouvre par-dessus Now Playing comme le clavier ; elle garde la
  molette et SELECT, MENU la ferme et rend le menu tel qu'il était ;
  MENU maintenu ouvre toujours le quickscreen.
- **Résultat** (simulateur) : Track Info ouvre les infos de la piste,
  la molette les fait défiler, MENU revient au menu puis à Up next.

### Up next : titre, artiste et pochette
- **Portée** : interface. `apps/shell/shell.c` (`queue_fill`, `thumbs_in`).
- **Constat** : les lignes d'Up next montraient le nom du fichier, sans
  deuxième ligne ni pochette.
- **Cause** : le titre et l'artiste venaient de `tagcache_fill_tags()`,
  qui ne répond que si la base est chargée en RAM ; ce réglage est
  désactivé par défaut.
- **Correction** : les lignes sont nommées par blocs de 32 autour de la
  première qui s'affiche : les chemins viennent de la playlist, puis un
  seul passage sur la base donne titre, artiste et clé de pochette, comme
  pour les pistes d'une playlist. La pochette de l'album (celle du
  dossier hors base) mène chaque ligne. Quand l'espace des textes est
  plein, les noms déjà faits sont oubliés et refaits à l'affichage, sauf
  pendant un Move.
- **Résultat** (simulateur) : titre, artiste et pochette sur chaque ligne
  tagguée, le nom du fichier pour les autres. Le recyclage, forcé par du
  code temporaire (blocs de 4, seuil de 300 octets), garde les lignes dans
  l'ordre en descendant puis en remontant. Code temporaire retiré.
- **Suite** (appareil, 20/12) : pochettes présentes mais noms de fichier.
  Sur l'iPod, `HAVE_MULTIVOLUME` est défini (ATA + LBA48) : les chemins de
  la playlist portent le volume, ceux de la base non (`db_rel`), donc
  aucune piste n'était trouvée ; les pochettes venaient des images de
  dossier. `db_pass` compare et hache désormais les deux côtés sans
  volume (Up next, pistes et têtes des playlists).

### Les attentes du démarrage sous le logo
- **Portée** : interface, démarrage. `apps/shell/shell.c` (`boot_status`),
  `apps/main.c` (`show_logo_boot`).
- **Constat** : au démarrage, la finalisation de la base (« Committing
  database [n/7] ») et le scan disque s'affichaient avec la boîte du
  cœur Rockbox, par-dessus l'écran de démarrage ; à la fin,
  `show_logo_boot()` repeignait l'écran en noir jusqu'à l'interface.
- **Cause** : `shell_splash*()` rendaient la main au cœur tant que
  l'interface n'était pas lancée.
- **Correction** : dès que l'écran de démarrage est peint, ces attentes
  s'écrivent sous le logo : un libellé atténué (sans compteur ni points ;
  la finalisation s'appelle « Updating database », comme dans Music) et
  une barre fine à l'accent quand l'avancement est connu. Les polices de
  l'interface sont chargées à ce moment, `setup()` les retrouve. À la
  fin, l'écran de démarrage est repeint sans le libellé, plus de noir.
- **Résultat** : vérifié au simulateur par une attente simulée (code
  temporaire retiré) : libellé et barre sous le logo, puis l'interface.
  À confirmer sur l'appareil au prochain démarrage avec finalisation.

### Settings réorganisés : section System, vue Battery, Normalize Volume
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : General mélangeait réglages d'usage, système et
  informations ; la capacité batterie, utile seulement après un
  changement de batterie, y occupait une ligne sans explication ; « Sound
  Check » n'évoquait rien.
- **Correction** :
  - General : Idle Poweroff, Wheel Clicks ; section **Collections** (Auto
    Update, ex-« Music ») ; section **System** (Time & Date, Language,
    Battery, Storage) ; About (Version, Legal Notices).
  - **Battery** ouvre une vue : la charge sous le titre, le réglage
    Capacity, et une note courte non sélectionnable (« Bigger battery
    fitted? Set its capacity for truer estimates. »). Nouveau type de
    ligne `P_NOTE`. La ligne de General montre la charge à droite.
  - « Sound Check » devient **Normalize Volume**. Ce n'est pas un doublon
    de Volume Leveling : l'un applique un gain fixe lu dans les tags
    (ReplayGain), l'autre compresse la dynamique en temps réel.
  - Le mode faible latence des effets ne s'active que pour Audio
    Effects, plus pour tout panneau superposé.
- **Résultat** : vérifié au simulateur (Sound, General, vue Battery,
  réglage de la capacité). À confirmer sur l'appareil.

### L'escalier des transitions de niveau est borné et ordonné
- **Portée** : interface. `apps/shell/shell.c` (`fx_for`).
- **Constat** (Settings › General ⇄ Language, le plus visible car les
  deux listes sont pleine largeur) : à l'aller, la ligne sélectionnée
  entrante se dessinait par-dessus le texte sortant encore en place
  (collisions de textes, chevrons orphelins) ; au retour, les lignes de
  langue ne partaient qu'après l'arrivée des lignes de General et
  traînaient à droite jusqu'à la fin de la transition.
- **Cause** : même escalier de 30 ms par ligne dans les deux sens, sans
  délai. À l'entrée, les lignes atterrissaient dès 0 ms sur un terrain
  pas encore dégagé ; à la sortie, la dernière ligne visible ne partait
  qu'à 240 ms et finissait à 400 ms, après que la colonne de retour
  s'est posée (260 ms).
- **Correction** : les sens se séparent. Sortie : escalier de 10 ms —
  tout est parti à 240 ms, avant l'arrivée. Entrée : délai de 60 ms puis
  escalier de 20 ms (fin à 380 ms ≤ 400) — la colonne qui s'efface a
  dégagé le terrain avant que les lignes n'atterrissent.
- **Résultat** : rafales au ralenti 40× au simulateur (TEMPTEST retiré),
  aller et retour — plus de collision à l'aller, plus de traîne au
  retour ; transitions Music vérifiées intactes à vitesse réelle. À
  confirmer sur l'appareil.

### Les pochettes sont clées par album et artiste
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : deux albums du même nom se partageaient une pochette
  (listes et Now Playing montrant celle de l'un, l'accueil celle de
  l'autre, alternance entre sessions) ; deux playlists pouvaient
  partager la même.
- **Cause** : la clé du cache de pochettes était le nom d'album seul
  (`name_key`), une case par clé. Les listes et NP lisaient la case (le
  premier album décodé gagne), le héros de l'accueil décodait depuis le
  chemin de la piste en cours, et `art_check` ré-écrivait la case à
  chaque changement de source.
- **Correction** : `album_key(album, artiste)` — albumartist, repli
  artist — partout : lignes d'albums (y compris filtrées par artiste,
  `album_artists()` prenant désormais les filtres de la colonne), piste
  en cours (`track_key`), têtes de playlists, pistes d'une playlist.
- **Résultat** (simulateur, deux albums « Ethnosphere » d'artistes
  différents, pochettes rouge et bleue) : chaque artiste garde sa clé ;
  aucun changement sur les 48 albums normaux. Limite connue : si les
  deux albums ont exactement les mêmes tags album et artiste, la base
  n'en voit qu'un et l'ambiguïté est irréductible. Le cas réel
  (« Habibi » affichée pour Ethnosphere, même artiste) passe
  probablement par une image de dossier parent : à vérifier avec
  l'arborescence de l'iPod.

### Le processeur dort pendant l'envoi d'une image à l'écran
- **Portée** : 6G (et Nano 4G). `firmware/target/arm/s5l8702/lcd-s5l8702.c`.
- **Constat** : `displaylcd_wait_dma()` attendait la fin du transfert DMA
  vers l'écran en appelant `yield()` en boucle. Le fil de l'interface
  restait prêt pendant les 23,4 ms d'envoi d'une image pleine : le cœur
  ne dormait jamais tant qu'on dessinait. Relevé `frames-lcdcpu.txt` :
  pendant un défilement sans lecture, `main 99 %` pour 4 à 8 ms de dessin
  par image de 23,5 ms — le reste est la boucle d'attente.
- **Correction** : l'interruption de fin de transfert du canal DMA
  (`cb_fn`) relâche un sémaphore ; l'attente dort dessus
  (`semaphore_wait`, délai de garde HZ/10 si une interruption se perdait).
  Le bootloader garde la boucle de `yield()`.
- **Résultat** (relevé `frames-lcdsleep.txt`) : en défilement sans
  lecture, `main` passe de 99 % à 24-25 % avec `idle` à 74 % ; cadence
  intacte (42-44 i/s). Gain secondaire : pendant la lecture, le pire
  écart entre deux images tombe de 40-51 ms à 23,5-30 ms et le grand
  défilement remonte de 34,7 à 40,6 i/s — le codec tourne pendant que
  `main` dort au lieu de lui voler le milieu d'une image.

### Le décodage audio ne bloque plus l'interface
- **Portée** : générique. `lib/rbcodec/dsp/dsp_sample_input.c`, `261eefe4ad`.
- **Constat** : pendant un FLAC 16 bits, les animations perdaient une image
  sur deux (images de 45 à 57 ms) ; sans lecture, elles tenaient 40 im/s.
- **Mesures** :
  - Test Codec : le décodeur seul demande 6,3 MHz, le décodeur et le DSP
    80 MHz ;
  - chronométrage du DSP : le thread du codec gardait le processeur 30 ms
    et plus d'affilée.
- **Cause** : les données 32 bits non entrelacées (FLAC, AAC…) et mono
  allaient aux étapes du DSP sur place, un bloc entier du codec à la fois
  (4096 échantillons pour le FLAC). `dsp_process()` ne rend la main
  qu'entre deux tours, et il n'y avait qu'un tour par bloc.
- **Correction** : ces données sont copiées par tranches de
  `SAMPLE_BUF_COUNT` échantillons, comme les autres formats.
- **Résultat** :
  - ~~le codec prend 2,7 ms par image en retard, au lieu d'environ 28~~ :
    mesure fausse, sa fenêtre commençait après l'envoi à l'écran. Le
    relevé corrigé (`cb69199a70`) montre le codec 24,6 ms pendant cet
    envoi ; le gain réel de ce changement reste à établir ;
  - saccades « pas flagrantes » sur l'iPod ;
  - la somme de contrôle du son traité est identique avant et après
    (`3687e266`, au simulateur).
- **Essai écarté** : demander le tampon PCM par morceaux de 1024 trames
  (`db66a93`, annulé par `fd086e8`) n'a rien changé, puisque le
  découpage se faisait en amont du blocage.

### L'interface ne tourne plus sous la priorité du codec
- **Portée** : générique, bug de Rockbox. `firmware/usbstack/usb_core.c`,
  `f146b362d2`.
- **Constat** (relevé du 19/12) : pendant la lecture, le codec cédait la
  main 1 à 4 fois par bloc et la reprenait aussitôt ; la seule tâche en
  attente était l'interface, en priorité 18 au lieu de 16. Le noyau ne
  la laisse passer qu'après 2² = 4 refus : jusqu'à 25 ms d'attente.
- **Cause** : `usb_init()` appelle `usb_core_exit()` depuis la tâche
  principale, et `usb_core_do_set_config(0)` règle la priorité de la tâche
  appelante sur PRIORITY_SYSTEM. Ce réglage est destiné à la tâche USB.
  Tout appareil à pile USB est concerné.
- **Correction** : la priorité n'est changée que si une configuration USB
  était ou devient active, donc dans la tâche USB.
- **Résultat** (mêmes animations pendant la lecture) : 37,7 → 41,4
  images/s ; pire trou moyen 44,9 → 39,4 ms ; le codec ne garde plus le
  processeur que 10 ms d'un tenant, sans personne en attente. Montage USB
  vérifié sur l'iPod.

### Le traitement audio rend la main toutes les 3 ms
- **Portée** : générique, pour les appareils à compteur en microsecondes.
  `apps/rbcodecconfig.h`, `e443874ff5`.
- **Constat** : quand l'envoi à l'écran se termine, l'interface attend que
  le codec atteigne son prochain point de passage, une fois par tick
  système, soit jusqu'à 10 ms.
- **Correction** : `DSP_PROCESS_LOOP` se base sur le compteur en
  microsecondes et rend la main toutes les 3 ms. Le DSP avance par blocs de
  128 échantillons (environ 0,8 ms avec les effets), donc l'intervalle est
  tenu. Sans ce compteur, rien ne change.
- **Résultat** (relevé du 19/12, mêmes animations pendant la lecture) :
  41,4 → 42,9 images/s, la limite de l'écran étant 42,7 ; pire trou moyen
  39,4 → 29,1 ms, pire trou absolu 47,4 → 32,0 ms. Pas de coupure ni de
  craquement à l'écoute.

### Le mode faible latence ne prive plus l'interface du processeur
- **Portée** : générique. `apps/pcmbuf.c`, `7e19d48`.
- **Cause** : en faible latence, la priorité du codec suivait le remplissage
  du tampon entier alors qu'il n'en garde qu'un quart de seconde. Il restait
  donc prioritaire en permanence, et l'interface attendait.
- **Correction** : la priorité suit le quart de seconde gardé.

### Le processeur reste en vitesse rapide pendant les animations
- **Portée** : interface. `155da91`.
- **Constat** : chaque appel de texte était environ quatre fois plus lent
  quand un fondu de pochette arrivait plus d'une seconde après le dernier
  appui : la liste prenait 20 ms au lieu de 5.
- **Cause** : le S5L8702 tourne à 54 MHz au repos et à 216 MHz en vitesse
  rapide. Or un appui ne demande la vitesse rapide que pendant une seconde
  (`button_queue.c`).
- **Correction** : l'interface demande la vitesse rapide tant que l'écran
  bouge, et la libère à l'arrêt. Le chargeur de pochettes la demande pour
  chaque décodage.
- **Résultat** : les pochettes arrivent quatre fois plus tôt.

### Les pochettes ne se décodent qu'écran immobile
- **Portée** : interface. `8d830ea`.
- **Constat** :
  - 114 décodages JPEG, de 361 ms en moyenne (1,2 s au maximum), contre
    2,7 ms pour une lecture dans le cache ;
  - les images dessinées pendant un décodage prenaient 33 à 36 ms au lieu
    de 9, soit 16 à 20 im/s.
- **Cause** : le décodeur JPEG ne rend la main qu'après une rangée de blocs.
- **Correction** :
  - pendant une transition ou un défilement, les pochettes ne sont que
    relues dans le cache (`.rockbox/covers`) ;
  - le décodage reprend 200 ms après l'arrêt ;
  - une pochette affichée à une autre échelle est mise à l'échelle une
    seule fois, et non plus à chaque image.

### La lecture démarre à la fin de la transition
- **Portée** : interface. `6ed499a`, puis `b7dfdca`.
- **Constat** : le démarrage de la lecture dans le cœur est synchrone. Il
  prend 660 ms : l'ouverture de Now Playing se figeait puis sautait à sa
  fin. Une mise à jour de l'écran de 41 ms a aussi été vue juste après le
  démarrage du disque et du DMA audio.
- **Correction** : `playlist_start` et `playlist_resume_track` s'exécutent
  une fois la transition finie.
- **Résultat** : l'ouverture est fluide, et le son arrive environ 0,3 s
  plus tard (choix validé sur l'iPod).

### L'image suivante se prépare pendant l'envoi de la précédente
- **Portée** : 6G. `firmware/export/config/ipod6g.h`, `8fd4118c2b`.
- **Constat** : un plein écran met 23,4 ms à partir vers l'écran. Sans
  double tampon, le dessin de l'image suivante attendait la fin de cet
  envoi (environ 13 ms par image pendant la lecture).
- **Correction** : `LCD_DMA_OVERLAP`, que le pilote ne prévoyait que pour le
  Nano 4G, est activé sur le 6G (150 Ko de RAM). Au passage, la sortie
  vidéo composite recopiait le premier tampon au lieu de celui qu'on venait
  de remplir.
- **Résultat** (relevé du 18/12, mêmes animations) : 43,0 images/s sans
  lecture, soit la limite de l'écran (1000 / 23,4 = 42,7) ; 33,8 images/s
  pendant la lecture avec effets, au lieu de 28 environ ; pire trou moyen
  49,5 ms au lieu de 55 à 66.

### Lignes à retard de Bass Depth et Surround sans appels de fonction
- **Portée** : générique. `lib/rbcodec/dsp/pbe.c`, `surround.c`,
  `dsp_filter.[ch]`, `bdc81097dd`.
- **Mesure** (iPod, cycles par échantillon stéréo, 216 MHz) : Bass Depth
  705, Surround 438, Volume Leveling 251, Ear Fatigue Reduction 224, le
  reste 57 ; soit 74 MHz pour les effets du réglage de l'utilisateur.
  Ear Fatigue Reduction, quatre filtres, situe un filtre à 28 cycles : les
  cinq filtres de Bass Depth en font ~280, ses lignes à retard ~425.
- **Cause** : chaque lecture ou écriture d'une ligne à retard était un
  appel de fonction qui relisait et réécrivait sa position en mémoire :
  six par échantillon et par canal pour Bass Depth, dix pour Surround.
- **Correction** : fonctions en ligne, positions et échantillon d'entrée
  gardés dans des variables locales.
- **Résultat** :
  - son identique au bit près (somme de contrôle avec effets `239370e6`
    avant et après, au simulateur) ;
  - sur l'iPod : Bass Depth 705 → 437 cycles, Surround 438 → 317 ; les
    effets passent de 74 à 57 MHz ;
  - animations pendant la lecture : 33,8 → 36,1 images/s, pire trou moyen
    49,5 → 45,1 ms.

### Une seule position par ligne à retard
- **Portée** : générique. `lib/rbcodec/dsp/pbe.c`, `surround.c`,
  `dsp_filter.h`, `d6884ced63`.
- **Constat** : chaque ligne à retard avait une position de lecture et une
  d'écriture, qui avançaient et repartaient à zéro ensemble : on lisait
  puis réécrivait toujours la même case, avec deux tests de retour au
  début.
- **Correction** : `delay_tap` lit l'ancien échantillon et écrit le nouveau
  à une seule position, un seul test. Bass Depth passe de 6 positions à 3
  par canal, Surround de 10 à 5.
- **Écarté** : enchaîner les cinq filtres de Bass Depth en une passe.
  L'ARM926 n'a que 14 registres utilisables et chaque filtre en demande 9 :
  il faudrait recharger coefficients et historique à chaque échantillon
  (~15 cycles par filtre) pour économiser ~6 cycles par filtre.
- **Résultat** :
  - son identique au bit près (somme de contrôle avec Bass Depth 75 %,
    Surround 10 ms, 50 % : `441d0e63` avant et après, au simulateur) ;
  - sur l'iPod : Bass Depth 437 → 414 cycles par échantillon stéréo,
    Surround 317 → 272 ; 68 cycles de moins, environ 3 MHz.

### Défilement de lecture à la cadence d'affichage
- **Portée** : interface. `ceb9533`.
- **Cause** : Now Playing dormait un quart de seconde par image pendant une
  avance ou un retour rapide. La tête de lecture sautait, et la molette
  n'était lue que quatre fois par seconde.

### Pas de commit de la base de données s'il n'y a rien à ajouter
- **Portée** : générique. `apps/tagcache.c`, `acf53ce`.
- **Constat** : à chaque démarrage, la lecture s'arrêtait 10 à 20 s après le
  lancement.
- **Cause** : la recherche de mises à jour laisse toujours un fichier
  temporaire, même vide. Le commit qui suit prenait toute la RAM libre,
  réécrivait des fichiers identiques et faisait vieillir « Recently added »
  d'un cran.
- **Correction** : sans nouvelle entrée et avec une base saine, le commit
  supprime seulement le fichier temporaire. Une base laissée « dirty » par
  un commit interrompu passe toujours par le commit complet.

### Le texte des mentions légales ne grossit plus le firmware
- **Portée** : interface. `5d7995a`.
- **Cause** : la structure du lecteur de texte était initialisée avec
  `.gen = -1`, donc rangée en `.data`.
- **Correction** : rangée en `.bss`, ce qui retire 38 932 octets du fichier
  du firmware.

## Corrections de plantages et de défauts du cœur

### PLAY ne passe plus sous une rangée soulevée ni sous le quick screen

- **Portée** : interface. `apps/shell/input.c` (`handle()`, le cas
  PLAY), `shell_internal.h` (le commentaire de la préséance).
- **Défaut** (fiche `np_select()`, sondé le 29/12, bouton par
  bouton) : une rangée d'Up next soulevée laissait passer PLAY, qui
  refermait Up next et abandonnait le déplacement — là où
  `pl_move_handle()` garde tout pour une rangée de liste ; et un
  appui long sur PLAY, le quick screen ouvert, ouvrait Now Playing ou
  Up next sous la bande.
- **Correction** : PLAY est gardé entier par la rangée soulevée
  (appui, répétition, relâche), et l'appui long ne fait rien tant que
  la bande est ouverte (la relâche y garde pause/lecture). Le
  commentaire de la préséance au-dessus de `struct shell_ui` est mis
  d'accord avec le code : le rang de la note et du menu d'Up next, et
  l'écart MENU/molette sur réglage-avant-accueil, dit tel quel (les
  deux états ne coexistent pas).
- **Résultat** : preuve visuelle au simulateur (la rangée soulevée
  identique au pixel avant/après PLAY ; la bande identique avant/
  après PLAY long) ; scénarios `queue`, `queue-disk`, `wind`, `skip`,
  `launch`, `playshow` au pixel près (29 captures). Appareil : à
  confirmer (les deux gestes).

### Marquer une émission ou un livre refuse, et le dit, pendant une mise à jour

- **Portée** : interface. `apps/shell/input.c` (`book_mark()`,
  `show_mark()`).
- **Défaut** (fiche `show_mark()`, sondé le 29/12) : Mark All Played
  et Mark Finished parcourent tous les fichiers de la base dans
  l'appui, sans regarder `db_blocked()`. La copie RAM sortie, c'est
  le parcours sur la carte que la décision 22 interdit à la boucle ;
  pendant le commit même, la recherche est refusée et le geste ne
  faisait rien, sans le dire.
- **Correction** : les deux marquages refusent tant que
  `db_blocked()` (copie RAM sortie et base au travail), avec le toast
  des autres gestes refusés (« Updating library »). La copie RAM
  présente, le parcours reste en RAM (104 ms mesurés) et passe.
- **Résultat** : builds, 128 cas hôte, scénarios `markshow` et
  `bookmark` au pixel près. Le simulateur gèle l'interface pendant
  une mise à jour (BACKLOG, 4e branchement du 01/01) : le refus même
  ne s'observe que sur l'appareil. Appareil : à confirmer (Mark All
  Played pendant Update Library — le toast, puis le geste qui passe
  une fois la base rendue).

### L'image d'un épisode ne passe plus pour celle de son émission

- **Portée** : interface. `apps/shell/art.c` (`art_folder_file()`,
  `art_decode()`), `art.h` ; scénario `showart`.
- **Défaut** (trouvé le 31/12 en écrivant `showart`) : l'image de
  dossier d'une émission ou d'un livre était cherchée par le cœur
  avec le fichier qui demande, donc aussi sous le nom de ce fichier,
  de son album et de son artiste. Un épisode accompagné d'une image
  à son nom la donnait à toute l'émission quand c'était lui qui
  demandait : une pochette selon l'écran, et un décodage à chaque
  changement de demandeur.
- **Correction** : pour une émission, seuls les noms du dossier
  comptent, dans l'ordre du cœur : `cover.jpeg`, `cover.jpg`,
  `cover.bmp`, `folder.jpg`, le `cover` du dossier parent, puis
  `cover.png` et `folder.png`. Un album garde la recherche du cœur,
  et un fichier isolé dans `/Podcasts` ou `/Audiobooks` aussi.
- **Ce qui se perd** : une émission dont la seule image porte le nom
  d'un épisode, de l'album ou de « artiste-album » sous
  `.rockbox/albumart` n'a plus que ses images intégrées.
- **Résultat** : `showart` pose maintenant une image au nom de
  chacun des deux épisodes. Vu en échec sur l'ancien code : le
  panneau Podcasts montre l'image au nom de l'épisode qui demande.
  Après : la première image intégrée, sans nouvelle référence.
  `check.sh` complet. Confirmé sur l'appareil le 31/12.

### Six restes du cache des pochettes

- **Portée** : interface. `apps/shell/art.c` (`slot_victim()`,
  `art_load()`, `hg_fill_bag()`, `hgp_job()`, `art_job()`,
  `art_exit()`), `art.h`, `grid.c`, `shell.c`.
- **Constat** (sondes A sur `art`, 29/12 et 30/12) : six endroits
  lus, aucun avec un effet établi.
- **Une pochette illisible dans le cache** était retirée pour la
  session et son entrée laissée sur le disque : la session suivante
  la relisait au même endroit. L'entrée est maintenant retirée du
  fichier, comme celle d'une source disparue ; la session suivante
  décode la pochette dans une autre case.
- **Une case de la RAM** est rendue vide par `slot_victim()`, que
  ses pixels viennent du cache ou d'un décodage ; avant, seule la
  lecture du cache la vidait.
- **Une tuile de la grille** ne se pose que dans une case qui attend
  encore l'album du chargement (`hgp_waits()`). Une case lâchée puis
  reprise pour un autre album recevait la tuile du premier.
- **La marche des albums** a trois états. Une demande levée pendant
  une marche (la bibliothèque a changé) reste due ; elle se perdait
  quand la marche finissait.
- **La pochette plein écran de l'accueil** est jugée due avant chaque
  usage (`hero_due()`), plus une fois par passe.
- **`art_exit()`** remet `art_tid` à zéro : le fil arrêté ne passe
  plus pour celui qui réveillera le disque.
- **Résultat** : la lecture qui échoue est prouvée au simulateur par
  un code temporaire, retiré, qui rend illisibles les cases du cache
  présentes au démarrage, sur trois sessions. Avant : panneau
  Podcasts sans pochette à la deuxième et à la troisième, une
  lecture manquée à chacune. Après : sans pochette à la deuxième,
  pochette décodée de nouveau à la troisième, aucune lecture
  manquée. Les cinq autres sont des fenêtres entre les deux fils que
  le simulateur n'ouvre pas : lus, non vus. `check.sh` complet.
  Confirmé sur l'appareil le 31/12.

### Un fichier entier du dossier des pochettes s'écrit à un seul endroit

- **Portée** : interface. `apps/shell/art.c` (`art_put_file()`,
  `pp_job()`, `hg_save_job()`) ; scénario `panelsfile`.
- **Constat** (sonde A du 30/12 sur `art`) : `grid.dat` et
  `panels.dat` étaient écrits par deux copies du même geste, dans un
  ordre différent.
- **Retrait** : `art_put_file()` écrit `art_scratch` d'un trait et
  retire le fichier si l'écriture est courte. L'en-tête de la grille
  passe par `art_scratch` devant ses tuiles : une écriture au lieu
  de deux. `panels.dat` est fermé avant d'être retiré, plus après.
- **Filet** : l'écriture des panneaux n'en avait pas. `panelsfile`,
  béni sur l'ancien code : sans fichier au départ, le relevé compte
  une écriture ; le fichier est lu depuis l'hôte (en-tête, taille,
  nom de l'émission) ; la session suivante dit les panneaux
  restaurés et le panneau Podcasts est capturé.
- **Résultat** : `gridfile` et `panelsfile` passent sans nouvelle
  référence. Vus en échec tous deux sur une écriture courte d'un
  octet : aucun fichier, aucune écriture comptée. `art.o` passe de
  23 887 à 23 831 octets de code. `check.sh` complet. Confirmé sur
  l'appareil le 31/12.

### Les deux passerelles du 21/12 sont retirées

- **Portée** : interface. `apps/shell/art.c` (`art_decode()`,
  `art_check()`, `hx_open()`).
- **Constat** (sonde A sur `art`, 30/12) : depuis le 21/12 la
  signature d'une image intégrée est sa taille seule. L'ancienne (le
  chemin de la piste, la position et la taille de l'image) était
  encore calculée à chaque décodage et acceptée par `art_check()`,
  qui récrivait alors l'entrée sans redécoder. `hx_open()` retirait
  encore, cache plein format vide, le fichier à une pochette que ce
  cache a remplacé le même jour.
- **Relevé** (31/12, l'iPod branché, l'index et les fichiers lus
  depuis l'hôte par un script jeté) : 554 entrées, 552 avec pochette.
  546 portent la signature d'aujourd'hui d'une image intégrée.
  Aucune ne porte l'ancienne signature d'une image du disque : les
  4 411 fichiers audio de `Music`, `Podcasts` et `Audiobooks` ont
  été lus (FLAC, MP3, Opus, M4A), 4 021 ont une image dont la
  signature d'aujourd'hui est à l'index, zéro dont l'ancienne y est.
  Restent 6 entrées, 4 signatures, qui ne sont celles d'aucune image
  intégrée ni d'aucun des 14 fichiers image, sous l'une ou l'autre
  forme ; deux sont les clés de « Welcome to Night Vale », par son
  nom et par son dossier. Leur source n'est plus là : elles seront
  trouvées changées à leur prochaine vérification, passerelle ou
  non. Le dossier des pochettes n'a pas de fichier à une pochette,
  et le cache plein format en tient 506.
- **Retrait** : la signature d'avant, son calcul et son terme dans
  le test ; la ligne de `hx_open()`.
- **Résultat** : `check.sh` complet. Avec les deux retraits du même
  jour, `art.o` passe de 24 045 à 23 787 octets de code et de
  39 628 à 39 104 de données à zéro ; aucun symbole entier ne part.
  Confirmé sur l'appareil le 31/12. Attendu au relevé : « found changed at
  their source » à zéro en usage ordinaire, et au plus six le jour
  où ces six entrées restent cinq secondes à l'écran.

### Le cache des pochettes se lit à un seul endroit

- **Portée** : interface, sans changement de comportement.
  `apps/shell/art.c` (`idx_read()`, `art_load()`, `hgp_job()`).
- **Constat** (sonde A sur `art`, 30/12) : la place d'une pochette
  dans le fichier du cache et sa lecture étaient écrites deux fois,
  pour les listes dans `art_load()` et pour une tuile de la grille
  dans `hgp_job()`.
- **Retrait** : `idx_read()`, appelée par les deux. Ce qui les
  distingue reste où c'était : la priorité de l'interface le temps
  de la lecture, le compte au relevé et l'échec noté pour la session
  sont à `art_load()` seul. Les donner à la tuile est une question
  pour l'appareil (BACKLOG.md, « Sonde A du 30/12 », non repris).
- **Résultat** : ni scénario ni relevé ne voient une tuile. Preuve au
  simulateur par un code temporaire, retiré : chaque lecture refaite
  par l'ancien code dans un autre tampon et comparée, sur deux
  sessions du jeu d'essai. 70 tuiles et 7 pochettes des listes,
  toutes identiques. Vu en échec sur une case décalée dans
  `idx_read()` : 72 tuiles et 7 pochettes, toutes différentes.
  Confirmé sur l'appareil le 31/12.

### La pochette d'une émission sans image de dossier a son scénario, et un décodage ne déplace plus le fichier demandé

- **Portée** : interface et outils. `apps/shell/art.c`
  (`art_first_embedded()`, `art_decode()`, `art_check()`) ;
  `tools/ipod6g/scenarios/showart/` (nouveau), `fixture.py`
  (`repicture()`).
- **Scénario** : `showart`. Une émission du jeu d'essai perd l'image
  de son dossier ; ses deux épisodes reçoivent chacun une image
  intégrée d'une autre couleur. Celui que le dossier liste en
  premier donne la pochette ; l'autre est daté du lendemain, et
  c'est par lui que le panneau Podcasts de l'accueil demande. À côté
  du premier, une image à son nom. Trois captures du panneau : la
  première image intégrée ; la même remplacée par USB, vue changée
  puis décodée de nouveau ; la pochette relue du cache après un
  redémarrage. Le relevé doit dire une source trouvée changée dans
  la session du remplacement, aucune dans la suivante, où un fichier
  lu pour son image dit que la vérification a eu lieu.
- **Constat écarté** (sonde A sur `art`, 30/12) : `art_check()`
  gardait `art_path` dans un tampon de 260 octets et le remettait
  avant de décoder ; le constat y voyait la garde d'un état
  impossible, « repartir du fichier trouvé refait la même
  recherche ». Ce n'est pas la même : le cœur cherche l'image par le
  nom et l'album du fichier qui demande. Sous `showart`, la coupe du
  constat échoue : la vérification, repartie du premier fichier,
  décode l'image à son nom (captures 2 et 3 d'une autre couleur) et
  la retrouve changée à la session suivante.
- **Retrait** : le tampon part par l'autre bout. `art_decode()` ne
  déplace plus `art_path` : le fichier dont l'image intégrée vaut
  pour l'émission va dans `art_img`, que ce chemin n'utilisait pas.
  Le tampon d'`art_check()` et ses deux copies partent, et avec eux
  celui, de 260 octets aussi, qu'`art_decode()` tenait pour revenir
  au fichier demandé. La règle est la décision 61.
- **Trouvé en chemin, non corrigé** : l'image au nom d'un épisode
  passe pour celle de son émission quand c'est cet épisode qui
  demande (FINDINGS.md, `art_decode()`).
- **Outils** : `fixture.py` sait remplacer l'image intégrée d'un
  fichier du jeu d'essai sans toucher à ses autres étiquettes ni à
  sa date (`repicture()`).
- **Résultat** : `showart`, béni sur l'ancien code, passe sans
  nouvelle référence après le retrait. Confirmé sur l'appareil le
  31/12.

### Gel de l'interface : où attend chaque fil, gardé pour le démarrage suivant

- **Portée** : cœur et interface. `firmware/kernel/stall.c` et
  `firmware/export/stall.h` (nouveaux), `firmware/panic.c`
  (`panic_record_note()`), `firmware/drivers/button_queue.c`
  (`button_get_w_tmo()`), `firmware/drivers/button.c`
  (`button_tick()`), `apps/misc.c` (`panic_record_save()`),
  `apps/main.c`, `apps/shell/shell.c` (`stall_save()`,
  `shell_screen()`) ; `firmware/target/hosted/sdl/ctrl-sdl.c`
  (`stall`), `tools/ipod6g/stalls.py`, scénario `stall`.
- **Constat** : le gel du 29/12 n'a rien laissé à lire (BACKLOG.md,
  « Gel complet du 29/12 »). Pas de panic, donc rien dans
  `panic.txt` ; et `frames.txt` s'écrit au branchement, que
  l'interface gelée n'a pas vu.
- **Correction** : le fil de l'interface lit la file des touches à
  chaque passe, quelle que soit la boucle où il se trouve. Quinze
  secondes sans y revenir, hors d'une attente de touche, et
  l'interruption d'horloge note où en est chaque fil : son état,
  l'objet sur lequel il attend et qui le détient, et les adresses de
  retour trouvées sur sa pile. La note va dans la zone qui garde
  déjà l'écran d'un panic (4 Ko au lieu de 2), que le démarrage
  suivant verse dans `panic.txt`. Rien ne panique et rien ne
  redémarre : si la boucle revient, c'est elle qui verse la note,
  avec la durée du gel. Un panic qui suit un gel s'ajoute après la
  note. La veille commence quand l'interface est en place : les
  attentes du démarrage n'en sont pas.
- **Lire une note** : `tools/ipod6g/stalls.py` nomme les adresses
  (fonction, fichier, ligne) avec les symboles qu'`install.sh` garde
  de chaque build.
- **Ce que cela ne voit pas** : une boucle qui lit ses touches et
  n'en fait rien ; un gel plus court que quinze secondes ; un gel
  coupé par l'extinction, qui efface la mémoire.
- **Résultat** : scénario `stall` (la commande `stall` de la file de
  contrôle tient la boucle loin de ses touches) : cinq secondes ne
  laissent rien ; dix-sept laissent dans `panic.txt` l'en-tête, le
  fil principal endormi et un fil bloqué sur sa file, puis une touche
  répond. Vu en échec avec le seuil à trente secondes (rien d'écrit)
  et à trois (une note pour cinq secondes). Le simulateur n'a ni les
  piles ni la mémoire gardée : la lecture des piles et la survie à
  MENU+SELECT ne se voient que sur l'appareil. Appareil (30/12), sur
  un build d'essai à deux gels volontaires : un `sleep` de quarante
  secondes et une boucle serrée de vingt-cinq sont notés et versés
  au retour de la boucle ; un gel coupé par MENU+SELECT se retrouve
  au démarrage suivant. `stalls.py` y lit `sleep` appelé par
  `legal_open` pour l'un, le fil principal arrêté dans `stor_enter`
  pour l'autre, et chaque autre fil dans son attente.

### Scénarios : un contrôle en échec au milieu des étapes ne comptait pas

- **Portée** : outils. `tools/ipod6g/scenarios.sh`.
- **Constat** : en écrivant le scénario `stall`, ses quatre contrôles
  affichaient leur échec et les étapes continuaient.
- **Cause** : `( set -e; . steps ) || rc=1`, dans une fonction
  elle-même appelée par `run_one … || bad=1`. À gauche d'un `||`,
  bash ignore `set -e` jusqu'au fond des appels : seul le statut de
  la dernière commande des étapes comptait. Dans `plgroup`, deux des
  trois `expect` n'étaient donc pas tenus.
- **Correction** : les étapes et `run_one` ne sont plus à gauche d'un
  `||` ; leur statut est lu à la ligne suivante.
- **Résultat** : une sonde `false` entre deux captures arrête les
  étapes et fait échouer le scénario, sa référence présente.

### Un décodage plein format manqué n'a plus qu'une mémoire

- **Portée** : interface. `apps/shell/art.c`.
- **Constat** (sonde A sur `art`, 30/12, lu) : deux mémoires gardaient
  le même fait sans se lire. `hero_none`, une clé, pour la pochette
  de l'accueil ; `hf_failed`, huit clés, pour le remplissage du cache
  plein format. Une pochette que l'un n'avait pas pu décoder était
  décodée encore par l'autre, et aucune des deux n'était vidée au
  retour d'USB : une image remplacée par l'hôte serait restée floue
  en plein écran jusqu'à l'extinction.
- **Correction** (choix de l'utilisateur, 31/12, décision 60) :
  `hx_bad`, huit clés, écrite et lue par les deux (`hx_failed()`).
  Elle est vidée quand le cache plein format rouvre (`hx_open()` : au
  démarrage et au retour d'USB) et perd la clé dont la source est vue
  changée (`art_forget()`).
- **Ce qui change** : un décodage manqué par un chemin n'est plus
  retenté par l'autre dans la session ; l'accueil retient huit clés
  au lieu d'une ; tout est retenté une fois après un branchement.
- **Résultat** : pas de scénario permanent, il faudrait une image qui
  se décode à 140 px et pas en plein format. Preuve au simulateur par
  un code temporaire, retiré : le décodage plein format d'un album
  forcé à l'échec et compté au relevé, l'album laissé au remplissage,
  puis une de ses pistes lancée, puis un branchement USB avec
  l'accueil sur sa pochette. Ancien code : deux échecs avant le
  branchement, deux après. Nouveau : un avant, deux après. La clé
  retirée sur une source changée est lue, pas vue. Appareil (31/12) :
  confirmé par l'utilisateur.

### La grille de l'accueil d'une session à l'autre a son scénario

- **Portée** : interface et outils. `apps/shell/art.c`
  (`hg_boot_job()`, `hg_save_job()`) ;
  `tools/ipod6g/scenarios/gridfile/` (nouveau), `scenarios.sh`.
- **Scénario** : `gridfile`, sans capture : la grille est un tirage
  qui dérive. Sans fichier au départ, le relevé doit dire zéro tuile
  lue et une sauvegarde d'au moins douze tuiles, 45 s après le
  premier dessin de la grille. Le fichier, lu depuis l'hôte, doit
  avoir l'en-tête et la taille de ce compte, et des tuiles qui sont
  des pochettes du jeu d'essai : des rangées d'une seule couleur, une
  bande plus sombre. Au démarrage suivant, le relevé doit dire autant
  de tuiles lues. Vu en échec deux fois : une lecture arrêtée à trois
  tuiles, une écriture décalée d'un pixel.
- **Retrait** (sonde A sur `art`, 30/12), sous ce scénario passé sur
  l'ancien code : `hg_boot_job()` était deux travaux derrière un
  drapeau testé une fois dehors et une fois dedans. La lecture garde
  le nom, l'écriture est `hg_save_job()`.
- **Outils** : `scenarios.sh` accepte un scénario sans capture, jugé
  par son seul relevé.
- **Résultat** : `gridfile` passe après le retrait. Appareil (31/12) :
  confirmé par l'utilisateur.

### Un dossier sans étiquette d'album a son scénario, et une seule clé écrite

- **Portée** : interface et outils. `apps/shell/art.c`
  (`hg_resolve()`) ; `tools/ipod6g/scenarios/untagged/` (nouveau),
  `scenarios.sh` (`dbwait`, `journal`).
- **Scénario** : `untagged`. Un album du jeu d'essai est copié dans
  un dossier à lui, l'étiquette d'album et l'image intégrée de ses
  pistes barrées, une pochette d'une autre couleur posée dans le
  dossier ; la bibliothèque est indexée de nouveau, sans cache des
  pochettes. Une piste lancée, Now Playing montre la pochette du
  dossier (une capture). Le relevé doit compter huit pochettes à
  l'index une fois le remplissage passé par les sept albums : le
  dossier n'a qu'une clé, que la demande vienne de la piste
  (`track_key()`) ou de l'album `<Untagged>` de la base
  (`hg_resolve()`, pour la grille et le remplissage). Vu en échec sur
  une constante faussée dans `hg_resolve()` : neuf.
- **Retrait** (sonde A sur `art`, 30/12), sous ce scénario béni sur
  l'ancien code : `hg_resolve()` récrivait la clé du dossier en neuf
  lignes ; elle appelle `dir_key()`, comme `track_key()`.
- **Outils** : `journal` juge plusieurs lignes du relevé en un seul
  branchement ; `dbwait` attend la fin d'une indexation, pour un
  scénario qui change la bibliothèque.
- **Résultat** : `untagged` passe sans nouvelle référence après le
  retrait. Appareil (31/12) : confirmé
  par l'utilisateur.

### L'accueil a son scénario, et les pochettes une seule porte

- **Portée** : interface et outils. `apps/shell/art.c`, `art.h`,
  `home.c`, `scene.c` ; `tools/ipod6g/scenarios/home/`, `deps.base`.
- **Scénario** : `home`, quatre captures : le panneau Podcasts avec
  la pochette d'une émission, le panneau Audiobooks vide, la pochette
  plein écran d'une piste en pause derrière la rangée Now Playing,
  puis le panneau Podcasts revenu. Deux passes donnent les mêmes
  pixels. La grille de Music tire ses tuiles au hasard : elle n'est
  pas capturée.
- **Retraits** (sonde A sur `art`, 30/12), sous ce scénario béni sur
  l'ancien code : `home.c` demande ses pochettes par `cover_get()`
  comme `rows.c` et `scene.c`, et `hero_get()` prend la clé de
  l'émission comme `cover_get()` ; `art_get()` et `art_known_none()`
  deviennent `static`. `slot_of()`, `slot_victim()` et
  `art_missing()` prennent un bit au lieu d'un tableau, sa taille et
  ses demandes ; `hx_fill()` perd un `seek` jamais lu. L'encadrement
  d'un décodage, écrit quatre fois, est `decoding()` ; la demande
  posée, écrite trois fois, `want_ask()` ; les deux retenues de la
  décision 45, `ui_still()` et `ui_calm()` ; `idx_set()` et
  `idx_find()` partagent une recherche (`idx_lo()`).
- **Corrigé en passant** : index plein, `art_get()` lisait l'entrée
  d'indice −1 pour une clé tenue par la mémoire des « sans
  pochette » ; elle teste l'indice. Lu seulement.
- **Résultat** : `home`, `launch`, `playshow` et `usbart` passent
  sans nouvelle référence. Appareil (30/12) : confirmé par
  l'utilisateur.

### Les clés des pochettes logent chez les chargeurs

- **Portée** : interface, sans changement de comportement.
  `apps/shell/loaders.c`, `loaders.h`, `art.c`, `art.h`,
  `playlists.c`, `playlists.h` ; `tools/ipod6g/tests/fake.c`,
  `deps.base`.
- **Constat** (sonde A sur `art`, 30/12) : `name_key()`,
  `album_key()` et `track_key()` étaient tout ce que `loaders.c` et
  `playlists.c` prenaient à `art.c`, et `dir_key()` la moitié de ce
  qu'`art.c` prenait à `playlists.c`. Quatre fonctions pures, à côté
  des autres clés (`pod_key()`, `ep_key()`) déjà dans `loaders.c`.
- **Correction** : les quatre dans `loaders.c`, sans une ligne
  changée ; `fake.c` gagne un bouchon pour `dir_key()`.
- **Résultat** : `deps.py check` l'accepte sans arête nouvelle ;
  `art` passe de sept paires mutuelles à cinq, `loaders.c` et
  `playlists.c` ne prennent plus rien à `art.c`, qui ne prend plus à
  `playlists.c` que `plload_log()`. Tests hôte verts. Appareil
  (30/12) : confirmé par l'utilisateur.

### Les pochettes rendent ce qui n'était pas à elles

- **Portée** : interface, sans changement de comportement.
  `apps/shell/art.c`, `art.h`, `shell.c`, `shell_internal.h`,
  `layout.c`, `layout.h`, `home.c`, `home.h`, `grid.c`, `rows.c`,
  `drive.c`, `launch.c` ; `tools/ipod6g/deps.base`.
- **Constat** (sonde A sur `art`, 30/12, et sondes B du 29/12) : des
  symboles définis chez les pochettes qu'elles n'emploient pas, des
  gardes qui ne peuvent rien décider, des commentaires d'un code
  parti.
- **Déplacés** : les six mots de l'état de la base (`db_updating`,
  `db_checked`, `db_regens`, `db_gen_seen`, `lib_asked`, `lib_scans`)
  dans `shell.c`, où `db_gen_watch()` les écrit ; `lead_w()` et ses
  deux constantes dans `layout.c` ; `pod_known` et `bk_known` dans
  `home.c` ; `hg_boot_used` en `static` dans `grid.c` ; les cinq
  constantes de l'état d'un épisode dans `rows.c` ; `T_ART_FADE` dans
  `art.c`. `art_what` devient `static`, ses deux libellés du dehors
  posés par `art_job()`. `hero_prefetch()` reçoit la piste.
- **Retirés** : `pp_gen`, verrou contre une préemption que le noyau
  ne fait pas ; la seconde recherche d'`art_check()` dans un index
  que son fil seul écrit ; un terme mort dans `hgp_job()`,
  `hx_fill_job()`, `hg_boot_job()` et `art_decode()` ; le second
  commentaire de tête d'`art.c` et trois commentaires restés sans
  leur constante ; `HG_CELL` défini deux fois ; l'inclusion de
  `storage.h`.
- **Résultat** : `chrome.c` ne prend plus rien à `art.c`, ni `art.c`
  à `npdraw.c` ; treize exports quittent `art.c`, neuf arrivent dans
  le module qui les écrit. Les scénarios passent sans nouvelle
  référence. Appareil (30/12) : confirmé par l'utilisateur.

### L'index des pochettes plein, le fil décodait et cherchait sans fin

- **Portée** : interface. `apps/shell/art.c` (`idx_set()`,
  `idx_put()`, `art_known_none()`, `hgp_job()`, `hx_fill()`,
  `full_none`).
- **Constat** (sonde A sur `art`, 30/12) : à `IDX_MAX` clés, rien
  n'entre plus dans l'index. Une réponse « sans pochette » n'avait
  alors nulle part où être notée : la recherche repartait à chaque
  passe tant que la rangée était à l'écran. Vu en plus à l'essai : le
  remplissage plein format redécodait la pochette de 140 px de chaque
  album non indexé à chaque passe, et la grille de l'accueil, qui ne
  lit ses tuiles que par l'index, restait en aplats.
- **Décision** (30/12) : une petite mémoire en RAM, pas d'éviction
  (décision 59).
- **Correction** : l'index plein, les seize dernières clés sans
  pochette sont tenues en RAM et rien n'est ajouté au fichier ; la
  grille prend sa tuile au décodage ; le remplissage ne passe plus
  par la pochette de 140 px.
- **Résultat** (simulateur, un album sans pochette, plafond abaissé
  le temps de l'essai puis remis) : à zéro clé, avant, 42 589
  recherches sans pochette et 6 504 décodages en une minute, les
  autres rangées nues et la grille en aplats ; après, 1 et 34, les
  pochettes et la grille là. À trois clés, 8 394 décodages avant, 24
  après. Appareil (30/12) : confirmé par l'utilisateur, sans effet
  attendu à 548 clés.

### Un commit de la base laissait des albums sans pochette jusqu'à l'extinction

- **Portée** : interface. `apps/shell/art.c` (`art_track()`,
  `hg_resolve()`, `art_load()`, `hero_load()`, `art_check()`,
  `hgp_job()`, `hx_fill_job()`).
- **Constat** (sonde A sur `art`, 30/12) : pendant un commit, la base
  refuse les recherches. Le fil des pochettes prenait ce refus pour
  « rien trouvé ». Un album affiché sans être encore dans le cache
  était noté sans pochette jusqu'à l'extinction ; la vérification de
  la session d'une pochette était consommée sans avoir eu lieu ; la
  grille de l'accueil vidait ses cases ; et le remplissage plein
  format traversait tous ses albums sans rien faire, puis se notait
  terminé.
- **Correction** : un refus n'est pas une réponse (`db_refused`) :
  le travail est laissé pour une passe suivante, rien n'est noté.
- **Résultat** (simulateur, sans cache, avec un refus posé le temps
  de l'essai par un code retiré depuis) : avant, la liste des albums
  ouverte pendant le refus restait nue après lui, « 6 without art »,
  et le remplissage finissait à « album 6 of 6 » avec 1 pochette ;
  après, les six pochettes arrivent dès que la base répond, « 0
  without art », 7 pochettes plein format. Appareil (30/12) :
  confirmé par l'utilisateur, en usage normal.

### Deux décodages plein format n'attendaient pas le premier son

- **Portée** : interface. `apps/shell/art.c` (`art_job()`,
  `hx_fill_job()`).
- **Constat** (sondes B du 29/12, complété le 30/12) : la garde du
  premier son (`ui.art_hold`) manquait au décodage de la pochette
  plein écran de l'accueil et à celui du remplissage : un départ
  depuis le silence pouvait les croiser, le son en retard.
- **Correction** : les deux la lisent.
- **Résultat** : lu seulement, le simulateur n'a pas de premier son
  en retard. Appareil (30/12) : confirmé par l'utilisateur, en usage
  normal.

### L'ordre des sources d'une pochette ne suit plus un réglage sans écran

- **Portée** : interface. `apps/shell/art.c` (`art_decode()`),
  `apps/shell/art.h` (`AH_ALBUM`, qui s'appelait `AH_SETTING`), ses
  appelants.
- **Constat** (sonde A sur `art`, 30/12) : pour un album, l'ordre
  venait du réglage « album art » du cœur, qu'aucun écran de
  l'interface ne pose ; ses deux autres valeurs, éteint et fichier
  d'abord, ne pouvaient venir que d'une configuration écrite à la
  main.
- **Décision** (30/12) : ordre fixe, la pochette intégrée puis le
  fichier du dossier. C'était la valeur par défaut du réglage, et
  celle de l'appareil, dont la configuration n'en porte pas d'autre.
- **Résultat** : aucun changement visible ; les scénarios passent
  sans nouvelle référence. Appareil (30/12) : confirmé par
  l'utilisateur.

### Une pochette ajoutée par USB n'apparaissait qu'au redémarrage

- **Portée** : interface. `apps/shell/art.c` (`art_open()`) ;
  scénario `usbart` ; `tools/ipod6g/sim.sh` (`simq`).
- **Constat** (sonde A sur `art`, 30/12) : le cache des pochettes est
  rouvert à chaque retour d'USB, et son index en RAM n'était pas vidé
  avant d'être relu. Trois suites. Un album sans pochette le restait
  jusqu'à l'extinction, même une fois l'image posée dans son dossier
  par l'hôte : ce « pas de pochette » n'est tenu qu'en RAM. Si
  l'hôte avait effacé le cache, l'index gardait des entrées pointant
  dans des fichiers vides : chaque pochette pas encore en RAM
  manquait pour la session, et aucune ne pouvait plus s'écrire. Et
  le relevé recomptait « known from earlier sessions » à chaque
  branchement.
- **Correction** : l'index, le compte des cases et ce compteur
  repartent de zéro à chaque ouverture.
- **Filet** : scénario `usbart`. Un album du jeu d'essai perd ses
  images, le simulateur repart sans cache ; l'image est rendue
  pendant un premier branchement, le cache effacé pendant un second.
  Vu en échec sur l'ancien code : la rangée restait nue, et l'album
  voisin ouvrait sur l'emblème. `simq` échouait sous `set -e` quand
  aucun simulateur ne tournait, ce qui arrêtait un scénario qui
  relance le sien.
- **Résultat** : les trois captures passent ; relevé du simulateur,
  « 0 known from earlier sessions » au lieu de 1. Appareil (30/12) :
  confirmé par l'utilisateur.

### PREV ou NEXT maintenu sous le menu d'Up next : Now Playing s'affiche aussi

- **Portée** : interface. `apps/shell/input.c` (`peek_open()`,
  `peek_close()`, `handle()`), `apps/shell/scene.c`
  (`scene_build()`), `apps/shell/shell_internal.h` (`PEEK_UNDER`) ;
  scénario `wind`.
- **Constat** : sous le menu d'une rangée d'Up next, sa rangée
  soulevée et le Track Info ouvert de ce menu, l'appui maintenu
  avançait dans la piste sans rien montrer.
- **Demande** (30/12) : le même effet que partout, Now Playing le
  temps de l'appui.
- **Correction** : Up next et ce qu'il porte sortent de la scène le
  temps de l'appui, sans que leur état change, et y reviennent au
  relâchement : le menu sur sa rangée, la rangée soulevée, Track
  Info. Tant qu'ils sont hors de la scène, ils ne reçoivent aucune
  touche.
- **Résultat** : scénario `wind` prolongé (menu, puis Track Info),
  vu en échec sur l'ancien code. Appareil (30/12) : confirmé par
  l'utilisateur, la rangée soulevée comprise.

### PREV et NEXT à la lecture sous Time & Date et sous Up next

- **Portée** : interface. `apps/shell/input.c` (`handle()`,
  `peek_open()`), `apps/shell/trackinfo.c` (`info_handle()`),
  `apps/shell/clock.c` (`clk_handle()`), `apps/shell/usbscreen.c`
  (`shell_ask_restart()`) ; scénario `everywhere`.
- **Constat** : le guide dit « sur tous les écrans » ; Time & Date
  s'en servait pour changer de champ, le menu d'Up next, sa rangée
  soulevée et le Track Info ouvert de ce menu les rendaient sans
  effet, l'écran « Update installed » s'en servait pour choisir.
- **Correction** : ils y changent de piste, et maintenus ils
  avancent dans la piste. Time & Date perd le retour au champ
  précédent (SELECT avance, MENU sort). Sous le menu, la rangée
  soulevée et ce Track Info, Now Playing ne s'affiche pas pendant
  l'appui maintenu : écarter Up next ferait perdre le menu ou la
  rangée. Le quick screen, les chips, l'Equalizer et le clavier les
  gardent (décision 57).
- **La sélection d'Up next suit** (`queue_follow()`,
  `queue_follow_step()` dans `apps/shell/queue.c`) : après PREV ou
  NEXT, elle va sur la piste ou le chapitre qui joue. Sous le menu,
  Track Info ou la rangée soulevée, qui parlent d'une rangée, elle y
  va une fois qu'ils sont refermés ; une rangée posée garde la
  sélection. Constat sur l'appareil (30/12) : elle restait où elle
  était.
- **Résultat** : scénario `everywhere`, vu en échec sur l'ancien
  code. Pas vu : l'appui maintenu sous ces écrans, l'écran « Update
  installed ». Appareil (30/12) : confirmé par l'utilisateur.

### docsync : une fonction d'un fichier pas encore committé n'était pas trouvée

- **Portée** : outils. `tools/ipod6g/docsync.py` (`Sources.search()`).
- **Constat** : `check.sh docs` refusait `stall_keys()` et
  `stall_tick()` dans ARCHITECTURE.md, définies dans un fichier
  nouveau, alors que la porte doit passer avant le commit.
- **Cause** : la recherche des définitions du cœur ne lisait que les
  fichiers suivis par git ; celle des mots lisait déjà les autres.
- **Correction** : `git grep --untracked` pour les deux.
- **Résultat** : `check.sh docs` passe avec `firmware/kernel/stall.c`
  non committé.

### PLAY sans effet sous Track Info ouvert depuis Up next

- **Portée** : interface. `apps/shell/trackinfo.c` (`info_handle()`),
  `apps/shell/input.c` (`info_to_np()`, `handle()`) ;
  `tools/ipod6g/scenarios/queue/steps`.
- **Constat** (appareil, 29/12) : Track Info ouvert depuis le menu
  d'une rangée d'Up next, PLAY maintenu n'ouvrait pas Now Playing, et
  un appui bref ne mettait pas en pause.
- **Cause** : par-dessus Up next, Track Info gardait toutes les
  touches sauf MENU et l'écran rapide.
- **Correction** : il laisse passer PLAY. Bref : pause ou reprise,
  comme partout. Maintenu : Now Playing, comme depuis Up next et son
  menu ; Track Info et Up next s'effacent ensemble, et MENU ne ramène
  donc pas à Track Info. PREV et NEXT y restent sans effet, comme sous
  le menu d'où il vient (décision 51).
- **Résultat** : scénario `queue` prolongé (PLAY maintenu sur Track
  Info d'Up next : Now Playing), vu en échec sur l'ancien code, où la
  capture montre encore Track Info. Appareil (29/12) : confirmé par
  l'utilisateur (PLAY maintenu, PLAY bref, MENU puis SELECT).

### PREV ou NEXT maintenu hors de Now Playing : il s'affiche le temps de l'appui

- **Portée** : interface. `apps/shell/input.c` (`peek_open()`,
  `peek_close()`, `handle()`), `apps/shell/queue.c` (`queue_back()`),
  `apps/shell/scene.c` (`seek_cancel()`) ;
  `tools/ipod6g/scenarios/wind/` (nouveau).
- **Constat** : PREV ou NEXT maintenu avance ou recule dans la piste
  sur tous les écrans, mais la barre de progression n'est que dans Now
  Playing : ailleurs le saut se faisait à l'aveugle.
- **Correction** (décidée le 29/12) : à l'appui long, Now Playing
  s'ouvre par-dessus l'écran où l'on est (liste, accueil, réglages,
  une vue), la barre épaissie et son repère en mouvement ; au
  relâchement le saut est fait et l'écran d'avant revient. Depuis Up
  next, qui cache la barre lui aussi, Up next s'écarte le temps de
  l'appui et revient sur la rangée où il était. Une piste sans durée
  connue : rien ne s'ouvre, l'appui reste un saut de piste.
- **Résultat** : scénario `wind` (PREV tenu depuis une liste : Now
  Playing pendant l'appui, la liste après, la piste revenue à 0:00 ;
  depuis Up next deux rangées plus bas : Now Playing pendant l'appui,
  Up next après, sur sa rangée). Sur l'ancien code les deux captures
  prises pendant l'appui montrent la liste et Up next. Vu au
  simulateur, sans capture gardée : NEXT tenu depuis l'accueil et
  depuis Track Info ouvert d'une liste (Now Playing, repère à 0:34 et
  0:12, puis l'écran d'avant ; la piste à 0:23 après le second).
  Appareil (29/12) : confirmé par l'utilisateur (une liste, l'accueil,
  Up next, l'appui bref). Un gel complet pendant ces essais, une
  fois, non reproduit et non expliqué : BACKLOG.md, « Gel complet du
  29/12 ».
- **Ce que cela ne fait pas** : Now Playing ne reste pas un instant
  après le relâchement. Sous le menu d'Up next, sa rangée soulevée et
  Track Info ouvert depuis Up next, PREV et NEXT restent sans effet
  (décision 51).

### Now Playing ouvert sur Track Info d'une liste restait caché dessous

- **Portée** : interface. `apps/shell/views.c` (`view_over_np()`,
  `view_handle()`), `apps/shell/scene.c` (`scene_build()`),
  `apps/shell/trackinfo.c` (`info_open()`), `apps/shell/input.c`
  (`np_toggle()`) ; `tools/ipod6g/scenarios/trackinfo/steps`.
- **Constat** : Track Info ouvert depuis le menu d'une rangée de
  liste, PLAY maintenu : rien ne changeait à l'écran. MENU quittait
  alors Track Info pour Now Playing, pas pour le menu d'où il venait.
  Vu au simulateur en préparant le changement ci-dessus, qui ouvre Now
  Playing de la même façon.
- **Cause** : « Track Info et Now Playing ouverts » voulait dire
  « Track Info ouvert depuis Up next », un écran par-dessus Now
  Playing qui garde les touches. Ouvert depuis une liste, puis Now
  Playing par-dessus, il était pris pour l'autre.
- **Correction** : Track Info retient s'il a été ouvert par-dessus Now
  Playing (`ui.info_np`). Sinon c'est une vue comme les autres : Now
  Playing s'ouvre par-dessus, prend les touches, et MENU rend Track
  Info tel qu'il était. La pochette ne revole plus vers la liste quand
  Now Playing se referme sur une vue.
- **Résultat** : scénario `trackinfo` (PLAY maintenu : Now Playing ;
  MENU : Track Info, défilé comme avant) ; sur l'ancien code la
  première capture montre Track Info et la seconde Now Playing.
  Scénario `queue` inchangé (Track Info depuis Up next). Appareil
  (29/12) : confirmé par l'utilisateur.

### PLAY sur une émission ou sur In Progress reprend son épisode en cours

- **Portée** : interface. `apps/shell/input.c` (`play_selected()`,
  `ep_pick()`) ; `tools/ipod6g/scenarios/playshow/` (nouveau).
- **Constat** (demande du 29/12) : rien en lecture, PLAY sur une
  émission ou sur In Progress ne faisait rien.
- **Correction** : il lance l'épisode à reprendre de la liste. In
  Progress : celui écouté en dernier, le premier de sa liste. Une
  émission : son épisode en cours écouté en dernier ; aucun en cours,
  son plus récent non écouté ; tous écoutés, rien. Un épisode en cours
  reprend là où il en était, et la liste continue après lui, comme
  SELECT sur sa rangée. Les épisodes sont chargés dans la mémoire du
  niveau suivant, sans l'ouvrir.
- **Résultat** : scénario `playshow` (disque neuf : PLAY sur une
  émission, son épisode non écouté, à 0:00), vu en échec avec le cas
  coupé. Vu au simulateur, sans capture gardée : deux épisodes
  entamés, extinction, redémarrage ; PLAY sur In Progress puis, après
  un autre redémarrage, sur leur émission : le même épisode, à 0:08,
  « 1 of 2 » puis « 1 of 12 ». Appareil (29/12) : confirmé par
  l'utilisateur.
- **Ce que cela ne fait pas** : « écouté en dernier » entre deux
  épisodes en cours d'une même émission n'a pas été vu départager,
  seulement lu.

### PLAY, rien en lecture, lance la rangée sélectionnée

- **Portée** : interface. `apps/shell/input.c` (`play_selected()`,
  `handle()`) ; `tools/ipod6g/scenarios/playsel/` (nouveau).
- **Constat** : rien en lecture, un appui bref sur PLAY reprenait la
  lecture là où elle s'était arrêtée, quelle que soit la rangée
  sélectionnée. Le guide des touches (DESIGN.md) veut qu'il lance
  l'élément sélectionné, et ne fasse rien sur ce qui ne se joue pas.
- **Correction** : hors de Now Playing, PLAY lance la rangée. Une
  piste, un épisode, un chapitre, la file d'avant de Recent : ce que
  fait SELECT. Un livre : là où il en était. Un artiste, un album, un
  genre, une playlist : depuis sa première piste, dans l'ordre de sa
  liste, Now Playing ouvert dessus ; ses pistes sont chargées dans la
  mémoire du niveau suivant, sans l'ouvrir. Ailleurs (l'accueil, la
  liste de Music, une émission, les réglages, un menu, des rangées
  qu'on coche) : rien. La reprise reste sur la rangée Resume de
  l'accueil, par SELECT ou PLAY, et sur PLAY dans Now Playing ouvert
  à vide. Une liste que la base n'a pas pu charger (mise à jour en
  cours) : un toast « Updating library », rien de lancé.
- **Résultat** : scénario `playsel` (PLAY sur la liste de Music : elle
  reste ; sur un album : sa première piste, 1 of 3, à 0:00), vu en
  échec sur l'ancien chemin. Vu au simulateur, sans capture gardée :
  un artiste (1 of 4), une playlist, une piste (2 of 3, sa liste
  depuis elle), l'accueil hors Resume (rien). Appareil (29/12) :
  confirmé par l'utilisateur (l'accueil, Resume, un album, un artiste,
  une playlist, un livre).
- **Ce que cela ne fait pas** : genre et toast de mise à jour n'ont
  pas été vus, seulement lus ; une émission ne se lance pas.

### PLAY maintenu éteint à six secondes, plus à trois

- **Portée** : cœur, iPod 6G seulement.
  `firmware/target/arm/s5l8702/ipod6g/button-target.h`
  (`POWEROFF_COUNT`).
- **Constat** : PLAY maintenu ouvre Now Playing à 0,3 s et éteignait
  à 3 s. Décidé le 29/12 : l'extinction entre 5 et 10 s, l'appui long
  de Now Playing inchangé.
- **Cause** : le cœur éteint à la 41ᵉ répétition du bouton tenu ; les
  répétitions passent de 160 à 50 ms.
- **Correction** : 101ᵉ répétition, soit 6 s (0,31 s avant la
  première, 1,21 s d'accélération, puis 90 × 50 ms). Now Playing
  s'ouvre toujours à l'appui long, bouton encore tenu : c'est ce qui
  dit qu'on peut lâcher (décision 52). La coupure forcée du cœur, si
  la boucle ne répond plus, passe de 20 à 50 s de maintien ; celle du
  fil d'alimentation, 20 s après la demande, est inchangée.
- **Résultat** : simulateur, à la main (un scénario ne juge pas une
  durée) : PLAY tenu 4,5 s, Now Playing ouvert et le simulateur
  toujours là, ce qui l'éteignait avant ; tenu 7,5 s, il s'éteint.
  Appareil (29/12) : confirmé par l'utilisateur.

### PREV et NEXT changent de piste sur tous les écrans

- **Portée** : interface. `apps/shell/input.c` (`handle()`),
  `trackinfo.c`, `diskuse.c`, `legal.c`, `loaders.h` ;
  `tools/ipod6g/scenarios/skip/` (nouveau).
- **Constat** (sonde du 29/12, vu au simulateur) : hors de Now
  Playing, PREV et NEXT ne faisaient rien. La règle du 10/12, « le
  même sens sur tous les écrans », tenait par les actions du cœur ;
  l'interface, en remplaçant ses écrans, n'avait gardé les deux
  boutons que dans Now Playing. Et PREV y passait toujours à la piste
  d'avant, sans jamais reprendre celle en cours.
- **Décision** (29/12, DESIGN.md, « Les touches ») : PREV et NEXT sont
  à la lecture partout. NEXT : la piste suivante. PREV : la piste à
  son début ; la précédente au deuxième appui ou dans les deux
  premières secondes. Maintenus : retour et avance rapides, le saut
  au relâchement.
- **Correction** : la branche de PREV et NEXT ne demande plus Now
  Playing. Elle reste fermée sous le menu d'Up next et sous sa rangée
  soulevée, qui parlent de la piste en cours et de sa place. PREV
  bref reprend la piste au-delà de `SKIP_THRESH`, ramené de trois
  secondes à deux pour les pistes comme pour les chapitres. Storage,
  Legal Notices et Track Info ouvert depuis la bibliothèque laissent
  passer les deux boutons ; le quick screen, les chips, Time & Date,
  l'Equalizer et le clavier, qui leur donnent un sens, les gardent.
- **Résultat** : scénario `skip`, cinq captures (la liste gardée
  après NEXT ; la piste suivante ; PREV après trois secondes, même
  piste à 0:00 ; PREV encore, la précédente), vu en échec sur l'ancien
  code. Maintenu hors de Now Playing : vu au simulateur (NEXT tenu
  1,5 s sur la liste, la piste à 0:14), sans capture, la position
  suivant l'ordinateur. Appareil (29/12) : confirmé par l'utilisateur.
- **Ce que cela ne fait pas** : le reste du guide des touches (PLAY
  selon l'élément sélectionné, l'extinction par PLAY maintenu, les
  sous-modes de la molette dans Now Playing) : BACKLOG.md, « Le guide
  des touches ».

### Une vue ouverte au branchement USB gardait les boutons sous l'accueil

- **Portée** : interface. `apps/shell/shell.c` (`open_home()`) ;
  `tools/ipod6g/scenarios/usb/`.
- **Constat** (sonde du 29/12, vu au simulateur) : Time & Date ouvert,
  USB branché puis débranché : l'accueil s'affichait, la molette ne
  bougeait rien, et il fallait un MENU pour « fermer » une vue qu'on
  ne voyait pas. Avec le clavier de Rename, il revenait par-dessus
  l'accueil, et sa validation lisait le niveau sous le niveau 0
  (« Already exists »).
- **Cause** : au retour de l'hôte ou de l'écran de charge,
  `open_home()` refermait Now Playing, Up next, le quick screen et le
  curseur d'un réglage, pas la vue. `handle()` offre chaque bouton à
  la vue avant l'accueil. Restaient aussi la recherche dans la piste,
  les chips, et les verrous d'un bouton tenu au branchement, dont le
  relâchement part sur l'écran du cœur.
- **Correction** : `open_home()` ferme la vue, les chips et la
  recherche, et défait les quatre verrous (DECISIONS.md, 43).
- **Résultat** : scénario `usb` prolongé (Time & Date ouvert avant le
  branchement ; au retour, deux crans de molette : l'accueil est sur
  Audiobooks), vu en échec sur l'ancien code. Les deux captures
  d'avant sont inchangées. Appareil (29/12) : confirmé par
  l'utilisateur.
- **Ce que cela ne corrige pas** : le parcours de Storage reste ouvert
  quand l'écran passe à l'hôte (FINDINGS.md, `stor_pass()`).

### Après Track Info ouvert depuis Up next, un SELECT se perdait

- **Portée** : interface. `apps/shell/input.c` (`handle()`) ;
  `tools/ipod6g/scenarios/queue/`, `queue-disk/`.
- **Constat** (sonde du 29/12, vu au simulateur) : Up next, le menu
  d'une rangée, Track Info, MENU : le premier SELECT ne faisait rien,
  le deuxième agissait. De même après Save as Playlist, et dans Now
  Playing.
- **Cause** : le menu d'Up next agit à l'appui et arme `sel_long`
  pour que le relâchement ne fasse rien. Quand la rangée ouvre une
  vue, c'est la vue qui reçoit ce relâchement, et le verrou restait
  armé jusqu'à l'appui suivant, qui ne servait qu'à le défaire.
- **Correction** : le verrou n'est armé que si aucune vue ne s'est
  ouverte sur l'appui (DECISIONS.md, 39).
- **Résultat** : scénarios `queue` et `queue-disk` prolongés (le menu,
  Track Info, MENU, SELECT : Track Info s'ouvre), vus en échec sur
  l'ancien code ; la ligne du relevé qu'ils jugent est inchangée.
  Appareil (29/12) : confirmé par l'utilisateur.

### Décocher une rangée à moitié cochée abîmait la liste d'Add Tracks

- **Portée** : interface. `apps/shell/input.c` (`at_group()`) ;
  `tools/ipod6g/scenarios/tristate/`.
- **Constat** (sonde du 29/12, vu au simulateur) : dans Add Tracks,
  Deselect sur un artiste dont un seul album est coché : la première
  rangée de la liste devenait « Chroniques d ».
- **Cause** : `at_group()` retirait chaque piste de la rangée par
  `at_drop()` sur ce que rend `at_find()`, soit -1 pour une piste non
  cochée : une écriture juste sous la sélection, dans la fin de la
  mémoire du niveau 1, où sont les chaînes de sa liste. Quatre octets
  par piste non cochée sur l'appareil.
- **Correction** : seules les pistes trouvées sont retirées, comme le
  fait `at_check()`.
- **Résultat** : scénario `tristate` prolongé (un album coché, retour
  aux artistes, Deselect sur l'artiste, le haut de la liste), vu en
  échec sur l'ancien code ; les cinq captures d'avant sont inchangées.
  Appareil (29/12) : confirmé par l'utilisateur.

### Un scénario pour le groupe déplacé et l'ajout à une playlist

- **Portée** : outillage, et interface sans changement de
  comportement. `tools/ipod6g/scenarios/plgroup/` (nouveau),
  `tools/ipod6g/scenarios.sh`, `apps/shell/playlists.c`
  (`grp_row()`), `rows.c`, `scene.c`, `tools/ipod6g/deps.base`.
- **Constat** : ni le déplacement de plusieurs pistes d'un bloc ni
  l'ajout à une playlist n'avaient de filet : aucun scénario, et le
  test hôte ne passe pas par là. Le dernier constat ouvert de la
  sonde attendait ce filet : la condition « cette rangée tient lieu
  du groupe déplacé » était écrite dans `rows.c` et dans `scene.c`.
- **Correction** : le scénario `plgroup` coche deux pistes d'une
  playlist de six, les déplace de trois rangs, puis ajoute une piste
  à l'autre playlist ; il juge cinq captures et le contenu des deux
  fichiers. Sa playlist vient d'un dossier `disk/`, posé sur le
  disque du scénario avant le démarrage (nouveau dans
  `scenarios.sh`). La condition devient `grp_row()`, exportée par
  `playlists` (export béni).
- **Résultat** : scénario vu en échec sur une faute volontaire (la
  réécriture du fichier sautée : trois captures et les deux fichiers
  refusés), stable sur quatre lancements, identique après
  `grp_row()`. Appareil (29/12) : confirmé par l'utilisateur (groupe
  déplacé, posé, annulé ; piste seule).

### Up next sur une file plus longue que ses rangées

- **Portée** : interface. `apps/shell/queue.c` (`queue_load()`,
  `queue_row_now()`), `apps/shell/input.c`,
  `tools/ipod6g/tests/t_queue.c`.
- **Constat** : la piste 1 801 d'une playlist de 3 015 lancée, Up
  next s'ouvrait sur sa dernière rangée, sous le nom d'une autre
  piste (la 1 501e au simulateur), sans rien après, et la molette n'y
  descendait pas. L'en-tête, lui, disait juste « 1801 of 3015 ».
- **Cause** : Up next a autant de rangées que sa mémoire en tient
  (1 501 au simulateur ; environ 1 958 sur l'appareil, déduit), et
  elles étaient les premières pistes de la file. Au-delà, la
  sélection était ramenée à la dernière.
- **Correction** : les rangées sont une fenêtre sur la file, posée
  autour de la piste en cours à l'ouverture et gardée quand la liste
  est relue pour une de ses rangées (retrait, déplacement). Le menu
  d'une rangée reconnaît la piste en cours par `queue_row_now()`.
- **Résultat** : test hôte, quatre cas, dont trois vus en échec
  avant. Simulateur : piste 1 801 de 3 015, Up next ouvre sur elle,
  des rangées des deux côtés, la molette descend. **Limite** : la
  fenêtre ne suit pas la molette — à plus d'une demi-fenêtre de la
  piste en cours, il faut rouvrir Up next. Appareil (29/12,
  `frames-1229w.txt`) : confirmé par l'utilisateur ; cinq ouvertures
  d'Up next, 39 à 43 im/s sauf une à 20 (un intervalle de 67,7 ms, le
  codec à 61 % du processeur), 171 rangées lues dans le fichier de la
  playlist, 47,0 ms la plus lente.
- **Ce que cela ne corrige pas** : le gel vu sur l'appareil
  (BACKLOG.md, « Laissé le 29/12 », point 7).

### Les redites des playlists que la sonde a trouvées

- **Portée** : interface, sans changement de comportement voulu.
  `apps/shell/playlists.c`, `playlists.h`, `shell.c`,
  `shell_internal.h`, `art.c`, `input.c`, `tools/ipod6g/tests/`,
  `tools/ipod6g/deps.base`.
- **Constat** : la sonde du 29/12 (FINDINGS.md) avait laissé dix
  redites et poids morts dans `playlists`.
- **Correction** : `pl_resolve()` ne refait plus le balayage de
  `pl_plain()`, elle le lui demande, et perd un paramètre qui valait
  toujours `MAX_PATH`. Le chemin d'une playlist ne se compose plus
  qu'à un endroit : `pl_path()` quitte `shell.c` pour `playlists.c`
  (export déplacé, béni dans `deps.base`), `pl_rows()` l'emprunte.
  `pl_paths()` garde ses lignes par `pl_keep()`, comme
  `load_pltracks()`. `track_key()` appelle `dir_key()` au lieu de la
  récrire. La recherche de borne basse n'est écrite qu'une fois. Le
  menu d'Up next lit `n_playlists` au lieu de parcourir le dossier
  des playlists dans l'appui. Trois constantes et une déclaration en
  double sortent. La mesure « playlist opened » compte aussi
  l'ouverture faite la base occupée, qu'elle ne voyait pas.
- **Résultat** : 31 lignes de moins. Tests hôte verts sans retouche
  (`t_resolve()` couvre la résolution, douze cas la réécriture) ;
  scénarios identiques au pixel près, sauf `storage`, instable d'un
  lancement à l'autre sur le même binaire (BACKLOG.md). Appareil
  (29/12) : confirmé par l'utilisateur. Les deux gels du relevé (114
  et 111 ms) sont l'entrée dans la playlist de 3 014 pistes, dont
  90,7 ms de lecture du fichier : mesure d'avant 99,5 ms, donc pas
  une régression.
- **Non fait, et pourquoi** : BACKLOG.md, « Écarté en appliquant ».

### Les files échangées sans moment où l'une manque

- **Portée** : interface. `apps/shell/input.c` (`pq_play()`),
  `apps/shell/shell.c` (`queue_new()`).
- **Constat** : reprendre la file précédente supprimait le fichier de
  contrôle du cœur avant de renommer l'autre à sa place ; faire une
  nouvelle file supprimait la précédente avant de renommer celle que
  le cœur venait d'écarter. Une coupure entre les deux gestes, et le
  fichier supprimé n'avait pas de remplaçant.
- **Cause** : le même geste que `pl_rewrite()`, trouvé en la
  corrigeant.
- **Correction** : renommage par-dessus (décision 35). Le fichier de
  contrôle, que le cœur tient ouvert, garde ses données jusqu'à sa
  dernière poignée, comme quand il était supprimé (`rbfs_rename()`,
  lu).
- **Résultat** : scénarios `queue` et `queue-disk` identiques. Aucun
  test hôte ne passe par là. Appareil (29/12) : confirmé par
  l'utilisateur (file précédente reprise, dans les deux sens, et
  après redémarrage).

### Quatre défauts des playlists trouvés par la sonde

- **Portée** : interface. `apps/shell/playlists.c`,
  `apps/shell/queue.c`, `tools/ipod6g/tests/` (`t_playlists.c`,
  `fake.c`).
- **Constat** : (1) Up next enregistré en playlist était dit
  « Playlist saved » sans que l'écriture ni la fermeture soient
  regardées. (2) Une playlist ouverte pendant un commit de la base,
  la copie en RAM : la recherche est refusée, la passe qui nomme les
  lignes abandonnait, et les titres au-delà des vingt-quatre premiers
  ne venaient plus avant que la liste soit rouverte. (3) Un ajout à
  une playlist dont le dernier octet ne se lit pas la prenait pour
  terminée par un saut de ligne : le premier chemin se collait à la
  dernière ligne. (4) Une ligne renommée après coup par la base
  gardait la coupe de son ancien nom.
- **Cause** : (1) `q_save_done()` ne lisait aucun retour. (2)
  `plf_step()` arrêtait la passe à tout refus, et `db_blocked()`, faux
  tant que la copie est en RAM, ne marquait pas la liste pour plus
  tard. (3) `pl_append()` ne testait pas sa lecture. (4)
  `pl_name_now()` était le seul appelant de `pltrack_hit()` à ne pas
  remettre les largeurs à zéro.
- **Correction** : (1) échec dit, fichier incomplet retiré, le clavier
  reste. (2) la passe attend la fin du commit, et seulement d'un
  commit (décision 38). (3) -1, rien d'écrit. (4) `pltrack_hit()` le
  fait pour tous. Avec eux : `pl_open()` initialise toute sa
  structure, `plf_start()` ferme une recherche restée ouverte.
- **Résultat** : test hôte, un cas par défaut, chacun vu en échec
  avant ; le faux de la base refuse maintenant une recherche pendant
  un commit, comme la vraie. Aucun de ces échecs ne se provoque sur
  l'appareil : il n'y confirme que l'absence de régression.

### Une playlist réécrite pouvait disparaître
- **Portée** : interface. `apps/shell/playlists.c`,
  `tools/ipod6g/tests/t_playlists.c`.
- **Constat** (sonde du 29/12, par lecture ; non observé) : retirer ou
  déplacer une piste réécrit la playlist à côté, sous un nom
  temporaire. `pl_rewrite` supprimait ensuite l'ancien fichier, puis
  renommait le nouveau. Une coupure entre les deux — SELECT+MENU
  compris — et la playlist n'existait plus que sous un nom que le
  catalogue ne lit pas ; un renommage refusé, et il ne restait rien
  sous le sien.
- **Cause** : la suppression n'était pas nécessaire. Le renommage du
  cœur prend une cible qui existe : il donne le nom au nouveau fichier
  avant de le retirer à l'ancien, dont les données tiennent tant qu'il
  est ouvert (la playlist en lecture).
- **Correction** : le renommage seul. S'il échoue, le fichier
  temporaire est retiré et la playlist est intacte.
- **Résultat** (hôte) : un renommage refusé laisse la playlist telle
  qu'elle était et aucun fichier temporaire ; le cas, vu en échec
  avant la correction (fichier absent). Appareil (29/12) : piste
  retirée et piste déplacée, y compris dans la playlist en lecture,
  qui continue ; contenu juste après redémarrage.

### Extinction pendant un parcours de la base : rien n'était sauvegardé
- **Portée** : interface. `apps/shell/shell.c` (`shell_shutdown`),
  `apps/shell/input.c` (`handle_event`).
- **Constat** (appareil) : une émission de 53 épisodes marquée lue, puis
  l'extinction aussitôt : au redémarrage, 6 épisodes non lus, une autre
  fois 1. Dans l'index relu sur le disque, ce sont les derniers marqués ;
  et `.resume.cfg`, que toute extinction propre réécrit, datait de trois
  heures plus tôt.
- **Cause** : avant de rien sauvegarder, le cœur attend la fin de toutes
  les recherches ouvertes dans la base (`tagcache_prepare_shutdown`).
  L'interface en garde une ouverte entre deux passes de sa boucle : le
  parcours des panneaux de l'accueil (`sw_step`), que tout marquage
  redemande, et le nommage d'une playlist (`plf_step`). L'extinction
  s'exécute sur le fil de cette boucle : la recherche ne finissait
  jamais, l'attente durait jusqu'à la coupure forcée, 20 s plus tard,
  écran déjà éteint. Rien n'était écrit : ni la file de la base (les
  dernières marques, les compteurs de lecture), ni l'état de reprise.
- **Correction** : `shell_shutdown()` ferme ces deux recherches avant
  l'attente ; le parcours reste dû si l'extinction est annulée. Même
  chose au branchement USB, où le fil de la base attend lui aussi les
  recherches ouvertes avant de céder le disque.
- **Résultat** (simulateur, parcours tenu ouvert de force, code
  temporaire retiré) : avant, 20,0 s entre la demande et l'arrêt, aucun
  état écrit, 2 épisodes sur 12 perdus ; après, 0,4 s, état écrit, les
  12 marqués. Sur l'appareil : à confirmer.

### Up next ne lit plus le disque depuis le dessin
- **Portée** : interface, et une fonction ajoutée au cœur
  (`playlist_track_cached()`, `apps/playlist.c`). `apps/shell/queue.c`,
  `rows.c`, `shell.c`, `playlists.c`, `stats.c` ; `tools/ipod6g/tests/`,
  `scenarios.sh`.
- **Constat** : Up next ouvert 4 s après une reprise au démarrage
  fige l'écran 666 ms, le pire gel relevé (28/12) : `draw 663.7`,
  nœud `queue 657.5`, lecteur de son servi 255 ms pendant ce temps.
- **Cause** : `queue_fill`, appelé par le dessin à la première ligne
  sans nom, nommait d'un coup un bloc de 32 lignes. Le fichier de
  chaque piste vient de `playlist_get_track_info()`, qui **lit le
  fichier de la playlist** pour toute piste dont le cœur n'a pas
  encore résolu la place dans le dictionnaire des dossiers. Il le
  fait en arrière-plan, quelques secondes après le départ d'une
  file, et seulement une fois ce dictionnaire construit. Au
  démarrage, 32 lectures passaient donc une à une derrière la
  construction du dictionnaire, le balayage de la base et le
  remplissage du tampon audio : 657 ms pour 32 lignes. Le bloc se
  terminait par une passe sur toute la base, lue sur le disque si
  sa copie en RAM n'était pas encore là. *Ce relevé ne sépare pas
  les deux parts ; la correction retire les deux du dessin, et la
  ligne `queue:` les séparera.*
- **Correction** :
  - Les lignes sont nommées par la boucle (`queue_step(5000)`, avec
    les autres pas à budget), plus par le dessin : une ligne pas
    encore lue s'affiche vide.
  - Un pas lit des lignes jusqu'à épuiser son budget, une au moins :
    une lecture lente, c'est une ligne par passe. Ce qui est à
    l'écran d'abord, puis autour de la sélection, là où va la
    molette : au repos, une ligne est nommée avant d'entrer à l'écran.
  - Disque éteint, rien n'est lu au fichier : le chargeur le réveille
    (`disk_up()`), les lignes dont le cœur a le nom en RAM sont
    nommées quand même. `playlist_track_cached()` dit lequel des deux
    cas, avant de lire.
  - Titre, artiste et pochette viennent de la base **par chemin**
    dans sa copie en RAM, ligne par ligne (0 passe sur toute la
    base, là où il y en avait une par bloc). Un chemin que la copie
    n'a pas tel quel (casse différente) est cherché par une passe,
    liste au repos. Copie en route : nom du fichier, puis le titre à
    son arrivée. Pas de copie à attendre (réglage éteint, le défaut
    d'une installation neuve) : la passe, au repos et disque allumé.
  - Une ligne soulevée ne change plus de place avec une ligne pas
    encore lue ; `lift_start()` perd son rappel de lecture.
- **Mesure ajoutée** : ligne `queue:` du relevé — lignes lues, dont
  au fichier de la playlist, lecture la plus lente, pas le plus
  lent, passes sur la base.
- **Tests** :
  - `tests/t_queue.c`, 25 cas sur l'ordinateur : disque lent (une
    lecture par passe, ce qui est à l'écran d'abord), disque éteint,
    copie de la base en route, absente, base tenue par un commit,
    chemin d'une autre casse, arène pleine, ligne soulevée. `fake.c`
    tient pour cela une file, une base, un disque et une horloge que
    le test fixe. Chaque garde a été retirée une fois pour voir son
    cas échouer.
  - Scénarios `queue` (installation neuve) et `queue-ram` (copie de
    la base en RAM, comme sur l'appareil) : mêmes captures, au pixel
    près identiques à celles du code d'avant ; le relevé du
    simulateur doit dire 1 passe pour l'un, 0 pour l'autre.
    `scenarios.sh` gagne pour cela `config.cfg` par scénario et
    l'étape `journal`.
  - Le scénario a attrapé une régression de la première version :
    sans copie en RAM, les lignes restaient sous le nom du fichier.
- **Graphe** : `queue.c` dépend maintenant de `art.c` (`disk_up()`,
  `ram_coming()`) et de `stats.c` (`queue_stat`) ; `queue_step`
  remplace `queue_fill`. Base bénie. Les deux fonctions du disque
  n'ont rien à voir avec les pochettes : candidates à un module à
  elles.
- **Limite** : disque partagé, une lecture reste une attente de la
  boucle, une par passe : l'ouverture peut perdre des images, sans
  figer. Sans copie de la base en RAM, la passe lit toujours le
  disque depuis la boucle, liste au repos.
- **Résultat** : `check.sh` `CHECK OK`, 11 scénarios.
  Confirmé sur l'appareil le 28/12, même trajet (reprise au
  démarrage, Now Playing, Up next ouvert aussitôt, cinq défilements) :
  - `freezes` **0** (666 ms avant), `gap_max_ms` 44 ; les
    défilements dans Up next tiennent 40 im/s, 30 ms au pire.
  - `queue: 6 rows read, 6 of them from the playlist's file (slowest
    read 0.1 ms), slowest step 50.8 ms; 0 passes` : les six noms
    étaient bien au fichier, et les six chemins ont été trouvés dans
    la copie en RAM, sans passe.
  - Le pas le plus lent fait 50,8 ms quand la lecture la plus lente
    en fait 0,1 : le temps est hors de la lecture chronométrée, et
    hors des images de l'ouverture (`input` 0,5 ms). *[INFÉRENCE]
    l'attente du verrou de la playlist, à l'appui, derrière la
    lecture d'un autre fil (commande du disque la plus longue :
    39,1 ms). Sans gel ; à chronométrer.*
  - Les lectures ayant été rapides cette fois, ce relevé ne dit pas
    laquelle des deux parts faisait les 657 ms d'origine.
  - Le relevé sort en FAIL sur les pochettes (`cover_wait_max_ms`
    532 pour 500, `cover_late` 1) : la vignette de l'album, hors
    cache, a mis 5,4 s à se décoder au démarrage, lecteur de son à
    65 % du processeur, et une pochette du cache a attendu derrière.
    C'est le dépassement déjà connu d'une pochette hors cache
    (BACKLOG.md, jalon de G5), en plus long ; rien de ce chemin
    n'est touché ici.

### Les plugins ne sont plus construits
- **Portée** : 6G. `tools/configure`, `tools/ipod6g/install.sh`.
- **Constat** (AUDIT2 §2.4) : 172 fichiers `.rock` dans `rockbox.zip`,
  la moitié de l'installation, et l'essentiel d'un build complet
  (3 min 27 s dès qu'un en-tête du cœur change).
- **Cause** : rien ne peut en lancer un. `shell_screen()` ne rend
  jamais la main à `root_menu()`, et tous les appels de `plugin_load`
  sont derrière lui.
- **Correction** : `plugins="no"` pour le 6G dans `tools/configure`
  (simulateur compris). `install.sh` n'installe plus `rocks/` et
  **efface celui que les installations d'avant ont laissé sur
  l'iPod**, sauvegardes de jeux comprises.
- **Résultat** : `rockbox.zip` passe de 9,5 à 3,5 Mo (20,4 → 7,2 Mo
  décompressé, 437 → 243 fichiers), l'installation à 6,8 Mo. Le
  firmware garde sa taille (`size` : 1 427 160) : aucun code n'en
  sort encore. Les onze scénarios ne bougent pas.
- **Limites** :
  - le zip garde un `rocks/` de 58 scripts et niveaux (363 Ko) que
    `tools/buildzip.pl` copie de l'arbre ; `install.sh` l'écarte ;
  - le chargeur (`plugin.c`) et sa table restent dans le firmware tant
    que l'interface appelle le cœur par `rb->` ;
  - un dossier de build d'avant garde `ENABLEDPLUGINS=yes` et ses
    `.rock` (ARCHITECTURE.md, Building).

### La copie de la base en RAM est allumée par défaut
- **Portée** : générique (`apps/settings_list.c`, `tagcache_ram`).
- **Constat** (AUDIT2 §6) : éteinte par défaut, sans réglage dans
  l'interface. L'appareil mesuré l'avait allumée par un ancien
  fichier de configuration : tout ce qui a été réglé l'a été copie
  chargée, et une installation neuve lisait la base sur le disque. Dix
  scénarios sur onze tournaient copie éteinte.
- **Correction** : défaut à « on ». Le scénario `queue` attend
  maintenant 0 passe sur la base ; `queue-ram` devient `queue-disk`
  (copie éteinte par son `config.cfg`, 1 passe), mêmes captures.
- **Résultat** : les onze scénarios passent sans nouvelle référence,
  dix d'entre eux copie chargée. Rien ne change sur un appareil dont
  le fichier de configuration dit déjà « on ».
- **Non mesuré** : le démarrage d'une installation neuve sur
  l'appareil, copie en cours de chargement.

### L'interface appelle le cœur par son nom
- **Portée** : interface. Les 25 modules d'`apps/shell/`,
  `apps/plugin.h` et `apps/plugin.c` rendus à l'amont,
  `tools/ipod6g/tests/fake.c`, `reach.py`.
- **Constat** (AUDIT2 §3) : née plugin, l'interface appelait le cœur
  par la table des plugins (`rb->`, 1 286 appels, 157 membres), et en
  direct les 28 fonctions que la table n'avait pas. Deux conventions,
  une table que le fork avait dû allonger de 13 membres dans un
  fichier de l'amont, et un éditeur de liens qui ne voyait pas ce dont
  l'interface se sert.
- **Correction** : chaque `rb->nom` devient `nom`, par script.
  `rb` et `plugin_get_api()` disparaissent ; `plugin.h` et `plugin.c`
  sont ceux de la base (`4e9eabb14e`), sans une ligne du fork. Les
  modules incluent les en-têtes que `plugin.h` n'apporte pas
  (`power.h`, `backlight.h`, `option_select.h`, `lang.h`…).
  - Trois écarts, les seuls où le membre n'était pas la fonction du
    même nom : `rb->lcd_setfont` était `screen_helper_setfont` (4
    appels, réécrits ainsi) ; `rb->open` et `rb->close` passaient par
    le suivi de fuites des plugins, que l'appel direct saute ;
    `rb->global_settings->x` devient `global_settings.x`.
  - `fake.c` : la table de 42 membres devient des fonctions définies
    sous leur nom. Une fonction du cœur appelée et non définie échoue
    à l'édition de liens (vu : `playlist_start`, que `queue.c` nomme
    sans qu'un cas y passe), au lieu d'un saut à l'adresse nulle.
- **Preuve** : pour chacun des 25 objets, sur l'iPod et au
  simulateur, les symboles du cœur référencés après sont exactement
  ceux d'avant (`nm -u`) plus les membres utilisés (lus dans la source
  préprocessée), traduits par l'initialiseur de la table : 50 objets,
  3 141 références, aucun écart.
- **Résultat** :
  - code du firmware −12 716 octets (`size` : 1 427 160 → 1 414 444) ;
  - `widgets.c` et `grid.c` ne dépendent plus de `shell.c` (42 paires
    mutuelles, 44 avant) ;
  - la table n'a plus de lecteur : `reach.py` la compte entière
    (12 124 octets de code retenus par elle seule) ;
  - builds iPod et simulateur sans avertissement, 96 cas hôte, onze
    scénarios sans nouvelle référence.
- **Limite** : les modules incluent encore `plugin.h`, pour les
  en-têtes du cœur qu'il rassemble.

### Le firmware ne porte plus les écrans que l'interface remplace
- **Portée** : interface et 6G. `apps/root_menu.c`,
  `apps/settings_list.c`, `apps/open_plugin.c`, `apps/gui/viewport.c`,
  `apps/gui/wps.c`, `apps/misc.c`, `apps/main.c`, `apps/settings.c`,
  `apps/SOURCES`, `apps/shell/shell.[ch]`, `tools/configure`,
  `tools/ipod6g/reach.py`, `install.sh`.
- **Constat** (AUDIT2 §2) : l'interface a remplacé les écrans de
  Rockbox sans les retirer. `shell_screen()` ne rend jamais la main,
  donc tous les bras de la boucle de `root_menu()` étaient morts ; le
  reste tenait par des références que rien n'exécute, et l'éditeur de
  liens gardait tout, faute d'une section par fonction.
- **Établi avant de couper les skins** (simulateur, sondes retirées
  ensuite) : à chaque démarrage le cœur fabriquait le skin de la barre
  d'état et **lisait sur le disque puis analysait `cabbiev2.wps`**, le
  skin d'un écran de lecture jamais montré ; la barre d'état était
  dessinée une fois au démarrage et **une fois à chaque retour d'USB
  ou de l'écran de charge**, dans la même passe que l'interface qui
  reprenait l'écran.
- **Correction**, chaque référence coupée sous `HAVE_SHELL` :
  - `root_menu()` choisit l'accueil ou Now Playing (mêmes conditions
    qu'avant : écran de départ, file à reprendre, casque branché) et
    entre dans `shell_screen()`, déclarée sans retour. La table des
    écrans et ses fonctions ne sont plus compilées ;
  - table des réglages : le rappel de `start_in` ne nomme plus le
    navigateur de plugins ; les deux réglages de touche rapide
    (`context_wps`, `hotkey tree`) sortent de la table — leurs lignes
    dans un `config.cfg` sont ignorées ;
  - `open_plugin_import` ne charge plus un plugin qui n'existe plus ;
  - aucun skin n'est chargé, le thème du cœur n'est jamais actif
    (`viewport.c`) : ce que le cœur dessine encore prend tout l'écran.
    La pile d'activités et la pause ne rafraîchissent plus de skin ;
  - l'iPod se compile avec `-ffunction-sections -fdata-sections` ;
    l'éditeur de liens retire ce que plus rien n'atteint ;
  - sept fichiers sans aucun appelant sortent de `SOURCES` (menus du
    cœur, menu de débogage, choix de dossiers).
- **Outil** : `reach.py` lit le build de l'iPod lui-même
  (`build-reach` disparaît) ; ses coupes intégrées, toutes faites,
  sont retirées ; `reach.py dead` liste les fichiers dont l'éditeur
  de liens ne garde rien.
- **Résultat** :
  - firmware 1 439 896 → 1 269 560 octets (−170 Ko, 12 %) ; code
    853 188 → 718 200 octets ; bss −75 Ko ;
  - installation 6,8 → 6,0 Mo (`install.sh` laisse aussi le fichier
    `rockbox.map` hors de l'appareil : 1,5 Mo avec une section par
    fonction) ;
  - build complet de l'iPod : 76 s ;
  - `check.sh` : onze scénarios sans nouvelle référence.
- **Non mesuré** : le démarrage gagné sur l'appareil (plus de lecture
  ni d'analyse de skin) ; l'effet d'une section par fonction sur la
  vitesse — à lire dans le prochain relevé.
- **Reste** (BACKLOG.md) : l'enregistrement, `playlist_resume()` et sa
  question, trois initialisations du démarrage tiennent encore du code
  des anciens écrans ; 18 fichiers morts restent compilés pour le
  simulateur.

### Trois redites fusionnées
- **Portée** : interface. `apps/shell/` : `loaders`, `shows`,
  `input.c`, `rows.c`, `home.c`, `widgets`, et les cinq vues à titre.
- **Constat** (AUDIT2 §5) : trois blocs recopiés qu'un paramètre
  suffit à réunir.
- **Correction** :
  - **la marque d'un épisode** : les mêmes six lignes dans `ep_set`,
    `book_mark` et `show_mark` deviennent `ep_mark_set(idx, played)`
    (`loaders.c`), qui écrit aussi dans la base. Le tableau des
    marques, son compteur, `ep_mark_find` et `ep_write` ne sont plus
    exportés ;
  - **titre et sous-titre d'une vue** : `heading(x, w, titre,
    sous-titre, alpha)` (`widgets.c`), six appels dans `clock`,
    `diskuse`, `trackinfo`, `legal` et `eq` (deux) ;
  - **durées** : `min_str` formate des minutes, `dur_str` des
    millisecondes par elle ; `fmt_hm` (`rows.c`) disparaît. Les huit
    arrondis à la minute écrits en ligne passent par `ms_min()`.
- **Deux écarts visibles**, voulus :
  - l'autonomie d'About et de Battery dit « 2 h left » là où elle
    disait « 2 h 0 min left » ;
  - un sous-titre trop long pour l'écran (Time & Date, Storage,
    Custom) est coupé par « ... » ; il sortait de l'écran. Aucun
    n'est assez long aujourd'hui.
- **Résultat** (`deps.py`) : 563 exports → 562 ; dépendances et
  paires mutuelles inchangées (220, 51).
- **Filet** : les treize scénarios sans nouvelle référence ; `about`,
  `clock`, `storage`, `eq`, `trackinfo` passent par `heading`.
  Marquer un épisode ou un livre n'a pas de scénario.

### Les vues passent par une table
- **Portée** : interface. `apps/shell/views.[ch]` (nouveau),
  `clock`, `diskuse`, `eq`, `trackinfo`, `legal`, `keyboard`,
  `input.c`, `scene.c`, `shell.c`.
- **Constat** (AUDIT2 §4.2) : les six vues étaient nommées une à une
  par trois fichiers — `input.c` pour leurs boutons, `scene.c` pour
  leur dessin, `shell.c` pour ce qui bouge et leurs pas. Ajouter une
  vue demandait quatre modifications dans trois fichiers.
- **Correction** : chaque vue exporte son entrée et un seul
  `struct view` (`handle`, `draw`, `moving`, `step`, et ce
  par-dessus quoi elle garde les boutons). `views.c` en tient la
  table, indexée par `V_*`, et répond à quatre questions :
  `view_handle`, `view_draw`, `view_moving`, `views_step`. Vingt
  fonctions des vues ne sont plus exportées : dix-huit en `static`,
  deux fondues dans le pas de leur vue.
- **Ce que la boucle sait d'un pas** : il rend des drapeaux (`VS_*`),
  comme `queue_step` le fait déjà — une image due, une image de plus
  (bouton tenu du clavier), du travail en cours (la passe du
  stockage : la passe suivante n'attend pas), le pouce suivi (elle
  attend un tick au plus).
- **Trois écarts avec l'ancien code**, aucun visible `[INFÉRENCE]` :
  - la passe du stockage vient après la lecture des noms d'une
    playlist et d'Up next, elle venait avant ;
  - « la vue bouge-t-elle » se demande à l'instant de l'image
    dessinée ; l'horloge et l'égaliseur lisaient l'heure eux-mêmes,
    une fraction de milliseconde plus tard ;
  - un rang soulevé passe avant le clavier dans l'ordre des boutons.
    Chacun des deux prend tous les boutons : ils ne sont jamais levés
    ensemble, l'ordre entre eux ne se voit pas.
- **Gardé à l'identique** : la passe du stockage continue sous
  l'égaliseur ouvert depuis l'écran rapide ; Track Info garde ses
  touches par-dessus Now Playing, sauf MENU.
- **Résultat** (`deps.py`) :

  | | Avant | Après |
  |---|---|---|
  | exports | 573 | 563 |
  | dépendances | 220 | 220 |
  | paires mutuelles | 60 | 51 |
  | fichiers à toucher pour une vue nouvelle, hors le sien | 3 | 1 |

  Les dépendances ne baissent pas : dix partent (`scene.c` et
  `shell.c` ne nomment plus aucune vue), dix arrivent (la table vers
  les six vues et vers `ui`, les trois demandeurs vers la table).
  L'audit annonçait seize ramenées à six ; il ne comptait pas les
  entrées, qu'`input.c` appelle toujours par leur nom.
- **Filet** : scénarios `about`, `eq`, `keyboard`, `trackinfo` sans
  nouvelle référence. L'horloge et le stockage n'en avaient pas :
  `clock` (six captures) et `storage` (deux) sont nouveaux, **bénis
  sur l'ancien code** puis rejoués sur la table, au pixel près. Vus
  en échec : sans le pas des vues, `storage` ne reçoit plus ses
  tailles ; si aucune vue ne dit qu'elle bouge, quatre captures de
  `clock` et celle de `storage` s'arrêtent en cours de mouvement.
  `storage` ne compare que Music et Podcasts : l'espace libre, la
  barre et Other sont ceux du disque de l'ordinateur.

### Sept ensembles sortent de `shell.c`
- **Portée** : interface. `apps/shell/` : `shell.c`, `stats.c`,
  `queue.c`, `home.c`, `input.c`, `art.c` ; quatre modules nouveaux,
  `drive.c`, `addtracks.c`, `launch.c`, `prefs.c`.
- **Constat** (AUDIT2 §4.1) : `shell.c` exportait 148 symboles dont
  76 pour un seul autre module. Ce n'était pas un socle mais sept
  morceaux restés du mauvais côté du découpage ; `input.c` en tirait
  86 symboles.
- **Correction**, des déplacements à l'identique sauf mention :
  - **compteurs** → `stats.c`, qui les lisait seul. Le chronométrage
    d'un départ de son devient cinq fonctions (`snd_arm`, `snd_heard`,
    `snd_drop`…) ; ce que la logique en fait (retenir les décodages,
    `ui.art_hold`) reste chez elle, dans `snd_start()` ;
  - **menu d'Up next** → `queue.c` ;
  - **le disque** → `drive.c` : `disk_up`, `disk_for_user`,
    `ram_coming` quittent `art.c`, où ils n'avaient rien d'une
    pochette, et le réveil demandé au fil des pochettes devient
    `drive_wake_job()` ;
  - **Add Tracks** → `addtracks.c` ;
  - **lancement et reprise** → `launch.c`, avec `resume_find()` pris à
    `input.c`. La boucle n'ouvre plus la structure du lancement : elle
    demande (`launch_ran`, `launch_asked`, `launch_noticed`) ;
  - **panneaux de réglages** → `prefs.c` ;
  - **état de l'accueil** et les passes qui remplissent ses panneaux
    → `home.c`, qui ne faisait que dessiner.
- **Trouvé en déplaçant** : `home_scan()` comptait les albums et les
  artistes de la base (deux passes sur ses index) dans trois variables
  que rien ne lisait. Retiré ; la ligne `home:` du relevé dit
  « database state » là où elle disait « library counts ».
- **Résultat** (`deps.py`) :

  | | Avant | Après |
  |---|---|---|
  | `shell.c`, lignes | 3 327 | 2 011 |
  | `shell.c`, exports | 148 | 69 |
  | ce qu'`input.c` tire de `shell.c` | 86 | 40 |
  | ce que `stats.c` tire de `shell.c` | 15 | 0 |
  | modules | 25 | 29 |
  | dépendances | 169 | 220 |
  | paires mutuelles | 42 | 60 |

  Les dépendances et les paires **montent** : chaque morceau sorti
  montre des liens qui existaient déjà à l'intérieur d'un seul
  fichier. 53 arêtes entrent dans `deps.base`, 2 en sortent
  (`stats` → `shell`, `queue` → `art`). Le cliquet les a refusées,
  je les ai bénies pour cette raison : aucune ne relie deux morceaux
  de code qui ne se parlaient pas déjà.
- **Tests** : `fake.c` garde un `qm_reset` faible, que `queue.c`
  remplace quand le test le lie. 96 cas, onze scénarios sans nouvelle
  référence.
- **Outil** : `docsync.py` voit aussi les fichiers pas encore
  committés (il refusait les noms d'un module nouveau).
- **Reste** : Music › Recent et la file gardée pour lui, les en-têtes
  des niveaux et les veilleurs sont toujours dans `shell.c`.

### Le ménage de la sonde du 31/12 sur `shell`
- **Portée** : interface. `apps/shell/` : `shell.c`, `rows.h`,
  `scene.h`, `shell_internal.h`, `input.c` (un `#include`).
- **Constat** (sonde A du 31/12 sur `shell`) : quatre fiches sans
  filet à écrire — du code que rien ne peut plus atteindre, des
  gardes d'un état impossible, des redites.
- **Correction** :
  - **seize rangées de `toast_kinds[]`** (42 → 26) : leurs `LANG_*`
    n'ont plus d'émetteur dans le firmware (`reach.py why` sur
    chacun, reconfirmé avant le retrait : plugins, navigateur de
    fichiers, enregistrement, base par arbre, moteur de skins,
    `settings_save_config`, `set_color` — « not reachable » ou
    absents des objets). 64 octets de rodata, et seize comparaisons
    de moins par toast, boucle des messages composés comprise ;
  - **les cinq tests NULL des quatre sites** (`db_blocked()`,
    `header_base()`, `db_gen_watch()` deux fois, le `tm &&` de
    `run()`) : `tagcache_get_stat()` et `get_time()` rendent un
    statique, jamais NULL (décision 64) ; les conditions sur les
    champs restent ;
  - **`entry_tag()` appelle `idx_tag()`** : la queue « `<Untagged>`
    compte pour rien » n'est plus écrite qu'une fois, `idx_tag()`
    remonte au-dessus de son appelante ;
  - **une déclaration par nom** : `fmt_size()` sort de `rows.h`,
    `scene_capture()` de `scene.h` (le survivant est dans
    `shell_internal.h`, que tous leurs consommateurs incluent) ;
    `cancel_shutdown()` sort de `shell_internal.h`, `input.c` inclut
    `powermgmt.h`, la déclaration du cœur.
- **Risque assumé** : une fonction du cœur rebranchée un jour
  retomberait sur l'heuristique finale de `toast_kind()`
  (`TK_INFO`/`TK_WAIT`) — un style moins juste, jamais un message
  perdu ; et si l'amont donnait un jour un NULL aux accesseurs, les
  dérefs nus de `loaders.c` et `clock.c` casseraient de toute façon
  les premiers.
- **Résultat** : `check.sh` sim, device, tests (120 cas), deps
  (793 lignes inchangées), docs, diff. Scénarios `home`, `clock`,
  `everywhere`, `untagged` (la règle `<Untagged>`) au pixel près.
  Aucun écart visible attendu : rien de retiré ne décidait.

### Les restes du découpage rendus à leur module
- **Portée** : interface. `apps/shell/` : `shell.c`, `input.[ch]`,
  `scene.[ch]`, `playlists.[ch]`, `shell_internal.h` ;
  `tools/ipod6g/tests/fake.c`.
- **Constat** (sondes du 29 et du 31/12, fiches `ep_press` et
  `ep_spot`) : neuf noms définis dans `shell.c` dont aucun
  consommateur n'y vivait plus — les restes du découpage de
  `shell.c`, restés du mauvais côté.
- **Correction**, des déplacements à l'identique sauf mention :
  - **chez `input.c`, en `static`** : `ep_spot()`, `hdr_all()`,
    `menu_items[]`, `root_items[]` (et `ROOT_N` avec lui), les trois
    verrous `play_long`, `sel_long`, `ep_press`. Un écart au fiche
    du 29/12 : `shell.c` relâche aussi les verrous quand le cœur
    prend l'écran (`open_home()`) — `input.c` exporte
    `press_reset()`, sous l'arête `shell → input` qu'`handle()`
    fait déjà ;
  - **chez `scene.c`** : `pod_art_path`, son lecteur (l'extern passe
    à `scene.h`, comme `cap_held` y a sa définition) ;
  - **chez `playlists.c`** : `n_playlists`, la réponse de
    `pl_count()` que ses trois écrivains recopient (l'extern passe à
    `playlists.h` ; `fake.c` n'a plus à le définir) ;
  - **les déclarations à leur en-tête** : `recent_sync()`,
    `pq_read()`, `pq_write()`, `pq_capture()` — des fonctions de
    `shell.c` — passent d'`input.h` à `shell_internal.h` sur une
    déclaration avancée de `struct pqinfo` ; la redéclaration de
    `home_refresh()` dans `input.c` est retirée ; le commentaire
    d'`input.h` ne prête plus à `handle()` un retour qu'elle n'a
    pas, celui de `shell_internal.h` ne loge plus `tk_total[]` dans
    `shell.c`.
- **Résultat** : neuf exports quittent `shell.c`, trois naissent à
  leur place (`press_reset`, `n_playlists`, `pod_art_path`) ; le
  cliquet a listé exactement ce périmètre, aucune paire de modules
  nouvelle, béni. `check.sh` sim, device, tests (120 cas), deps,
  docs, diff ; scénarios `usb` (le chemin de `press_reset()`) et
  `home` (le compte des playlists) au pixel près.

### La file précédente rendue au module de la file
- **Portée** : interface et tests. `apps/shell/` : `queue.[ch]`,
  `shell.c`, `input.[ch]`, `shell_internal.h` ;
  `tools/ipod6g/tests/` : `t_queue.c`, `fake.[ch]`.
- **Constat** (fiches `pq_play()` et `load_recent()` du 29/12) :
  Recent et la file précédente faisaient ~300 lignes dans le noyau,
  sans test ; l'échange des files avait trois fenêtres de quelques
  millisecondes — coupé entre ses renommages, la file en cours ne
  survivait que sous `PQ_TMP`, que rien ne relisait — et la fiche
  s'écrivait en place, hors de la décision 35.
- **Le filet d'abord** : huit cas d'échange dans `t_queue.c` (la
  fiche écrite et relue, la version courte d'avant `path2`,
  l'échange entier, le retour sans reprise, le refus du cœur, la
  coupe après le deuxième renommage, la nouvelle file qui garde
  l'ancienne, la fiche sur disque plein). Les deux cas de fenêtre
  **vus en échec** sur le code nu, correctifs débranchés. `fake.c`
  fait atterrir les chemins de l'appareil (`/.rockbox/...`) dans le
  dossier du test (`fake_tr()`).
- **Correction et déménagement** :
  - `pq_read()` reprend `PQ_TMP` quand le fichier de la file manque :
    la coupe ne perd plus la file, seul l'endroit où elle se tenait
    peut être faux ;
  - `pq_write()` écrit à côté et renomme (décision 35), `close()`
    vérifié : une écriture qui échoue laisse la fiche qui était là ;
  - le bloc entier — `pq_second*()`, `pq_capture()` (devenu interne),
    `pq_read/write()`, l'échange (`pq_swap()`), `queue_new()`,
    `recent_add()`, `load_recent()`, `recent_sync()` et le relais de
    la boucle (`recent_settle()`) — vit dans `queue.c` ; `pq_play()`
    d'`input.c` n'est plus que l'habillage (échec dit, Now Playing
    ouvert, listes relues) ; `struct pqinfo` et les noms de fichiers
    sont à `queue.h` ; `rc_prev()` et `pq_gap()` restent au noyau,
    près d'`ip_row()`, pour ne pas créer le cycle `scene ↔ queue`.
- **Résultat** : `check.sh` sim, device, tests (128 cas), deps (le
  périmètre du déménagement béni : sept exports naissent à `queue.c`,
  `idx_tag` à `shell.c`, aucune paire de modules nouvelle — l'arête
  `queue → art` du coût annoncé existait déjà), docs, diff ;
  scénarios `queue`, `queue-disk`, `home`, `playshow`, `skip`,
  `wind` (31 captures) au pixel près, deux passages. `shell.c`
  perd ~300 lignes. Le complément du 31/12 (la lecture arrêtée avant
  le premier renommage vérifié) reste tel quel : c'est l'ordre que
  le remède de la fiche laissait, et l'appareil n'a jamais montré la
  coupe.

### La fenêtre du commit ne perd plus l'appui
- **Portée** : interface. `apps/shell/` : `shell.c` (la condition du
  différé), `input.c` (`menu_enqueue()`, `at_group()`).
- **Constat** (fiches `load_column()` et `menu_enqueue()` du 29/12,
  copie RAM sortie) : pendant que la base tient le disque, les
  niveaux des émissions et des livres n'étaient pas différés
  (décision 48) — leur recherche refusée rendait zéro rangée sans la
  marque `stale`, et l'appui s'arrêtait sans rien ouvrir ni rien
  dire. Par le même vrai-sans-rangées, Play Next ou Queue sur un
  album et la coche d'un groupe dans Add to Tracks ne faisaient
  rien, sans un mot.
- **Correction** : les niveaux des émissions et des livres différés
  comme ceux de la bibliothèque — le niveau s'ouvre vide, marqué
  `stale`, et `db_watch()` le remplit la copie revenue (la nuance de
  la décision 48 reste vraie hors fenêtre : leur marche en RAM est
  libre) ; `menu_enqueue()` et `at_group()` refusent une colonne
  `stale` et le disent, du toast que `pick_open()` avait déjà
  (« Updating library / Try again in a moment »).
- **Résultat** : `check.sh` sim, device, tests (120 cas), deps,
  docs, diff ; la suite entière des 29 scénarios au pixel près.
  Le défaut a été vu en échec au simulateur (l'appui sur une
  émission pendant le commit d'Update Library, perdu), mais la
  fenêtre à interface vivante n'y a pas de forme stable : pendant
  tout le scan le simulateur gèle l'interface (journal :
  `freezes=1 freeze_worst_ms=2570` sur un scan de 3,4 s), les
  appuis ne s'exécutent qu'après — le scénario d'essai est retiré.
- **Appareil** : à confirmer, copie RAM éteinte, pendant Update
  Library — Podcasts/Audiobooks s'ouvrent en attente puis se
  remplissent ; Play Next sur un album dit « Updating library ».
- **En passant, trois limites du simulateur consignées** : à
  ~40 000 fichiers non analysables, le scan déborde une file
  (`queue_post ovf`, le simulateur meurt) ; au-delà d'environ
  5 000 entrées neuves, le commit vivant est différé au prochain
  démarrage ; vers 12 000 entrées, `tempbuf_sort()` du commit
  segfaute (cœur, simulateur seul).

### Fermer avant de céder l'écran, en un mot
- **Portée** : interface. `apps/shell/` : `shell.c`, `input.c`,
  `views.[ch]`, `diskuse.[ch]`, `shell.h`, `shell_internal.h`.
- **Constat** (fiches `run()` et `shell_screen()` du 29/12, risque
  nul) : `plf_stop()` puis `sw_stop()` écrits à trois endroits
  (l'événement USB, `shell_shutdown()`, la boucle de
  `shell_screen()`), et le parcours de Storage fermé à aucun ; la
  branche de `shell_screen()` pour l'interface déjà levée ne
  s'exécute jamais (appelée une fois, elle ne rend pas la main) ;
  le commentaire de `shell_splash()` dans `shell.h` disait
  « décline tant que l'interface n'est pas levée » alors qu'elle
  écrit sous le logo depuis `shell_boot()`.
- **Correction** : `passes_stop()` aux trois endroits, qui ferme
  aussi ce que les vues tiennent entre deux passes — un membre
  `stop` dans la table des vues (`views_stop()`), seule
  `stor_view` le remplit (ses répertoires refermés) : pas d'arête
  `shell → diskuse`, pas de cycle. La branche morte retirée, le
  commentaire de `shell.h` mis d'accord. Le toast perdu pendant
  l'écran USB (troisième écart de la fiche) reste tel quel : un
  remède demanderait de dessiner pendant un écran que le cœur
  possède.
- **Résultat** : `check.sh` sim, device, tests (120 cas), deps
  (`passes_stop` et `views_stop`, bénis ; 788 lignes sinon), docs,
  diff ; scénarios `usb` (la fermeture sur l'événement) et
  `storage` au pixel près. Aucun écart visible attendu — sur
  l'appareil, les répertoires de Storage ne restent plus ouverts
  pendant l'écran USB ou l'extinction.

### Les fusions d'une ligne de `menu_confirm()`
- **Portée** : interface. `apps/shell/input.c` seul.
- **Constat** (fiche `menu_confirm()` du 29/12) : demander deux fois
  s'écrivait par `menu_confirm()` et à la main dans `pq_select()`,
  `qm_act()` (Remove, puis Reshuffle du 31/12) et `panel_select()`
  (Rebuild Library) ; annuler une recherche sur MENU par un
  `ui.seek_on = false;` qui laisse `ui.seek_hold` et `ui.seek_peek`.
- **Correction** : `menu_confirm()` prend le tampon en paramètre
  (c'est ce qui séparait les sites d'Up next, sur `qm_items`) et les
  quatre questions manuelles l'appellent ; le site MENU appelle
  `seek_cancel()`. Les autres redites de la fiche tiennent à ce
  qu'Up next n'est pas un niveau de la bibliothèque et restent, par
  son propre remède ; la fiche est soldée.
- **Résultat** : `check.sh` sim, device, tests (120 cas), deps,
  docs, diff ; `queue`, `queue-disk`, `markshow`, `playlists`,
  `playsel` (18 captures, les questions Remove, Reshuffle, Mark All
  Played/Unplayed, Delete Playlist comprises) au pixel près, rejoués
  deux fois. Aucun écart visible attendu.

### Les quatre gardes du menu d'Up next
- **Portée** : interface. `apps/shell/input.c` seul.
- **Constat** (sonde A du 31/12 sur `input`) : trois `k < qcol.count`
  dans `qm_open_for()` et le `MAX(q_amount, 1)` de `qm_act()`
  gardaient un état impossible — `k` est toujours `qcol.sel`, posé
  et tenu dans `[0, count)`, et le menu ne s'ouvre que si
  `queue_load()` a accepté la file ; les voisins (`q_drop()`,
  `queue_play()`, `qm_file()`) étaient déjà nus.
- **Correction** : les quatre expressions retirées. La coupe de
  `qm_act()` repose sur « quelque chose joue ⇒
  `playlist_amount()` ≥ 1 », qui couvre aussi le mode livre.
- **Résultat** : `check.sh` sim, device, tests (120 cas), deps,
  docs, diff ; `queue` et `queue-disk` rejoués deux fois au pixel
  près, la marche Reshuffle comprise (`queue-disk` adopte la
  capture 05 que la marche du point 1 lui a ajoutée). Aucun écart
  visible attendu.

### Les deux défauts lus de la sonde d'`input`, et un troisième que la repro a montré
- **Portée** : interface. `apps/shell/` : `input.c`,
  `shell_internal.h` (un membre d'enum) ; scénarios `bookmark`
  (nouveau) et `queue` (une ligne).
- **Constat** (sonde A du 31/12 sur `input`, deux fiches défaut) :
  Reshuffle mélange la file sans la question que DESIGN.md exige
  depuis le 19/12 pour ce qui ne se refait pas ; et Mark Finished
  sur le livre dont un chapitre joue peut être défait par le point
  de reprise que le cœur écrit à la fin du chapitre.
- **La repro d'abord** (la règle de la fiche) : un scénario avec son
  livre à lui (`disk/Audiobooks/The Crossing`, trois chapitres de
  30 s, la bibliothèque réindexée). Avant correction : la marque du
  chapitre en lecture tombait (`ep_read()` la lâche pour le fichier
  vivant non signalé), et une fois sur deux l'appui exécutait Mark
  **Un**finished — la liste des livres se recharge sous le menu et
  `menu_act()` relisait une rangée mi-construite, à l'inverse de
  l'étiquette montrée.
- **Correction** :
  - **`book_mark()`** signale le fichier qui joue au cœur, la ligne
    des jumelles (`tagtree_mark_played(done ? idx : -1)`, le miroir
    Mark Unfinished compris) : à la fin du chapitre, `auto_skip`
    efface le point de reprise au lieu de l'écrire ;
  - **`book_menu_done` gardé à l'ouverture du menu**, comme le menu
    d'Up next garde sa rangée : l'appui fait ce que l'étiquette
    disait ;
  - **Reshuffle demande d'abord** : le motif de MA_REMOVE →
    MA_REMOVE_OK, mot pour mot (Cancel/Reshuffle,
    MA_RESHUFFLE_OK) ; l'ordre de la file ne se refait pas
    davantage qu'une rangée retirée.
- **Résultat** : scénario `bookmark` — le livre passe à « Finished »
  sous le menu même pendant la lecture, et après le saut le chapitre
  marqué reste « Played » (le chapitre que le saut démarre redevient
  seul « under way » : entendu à nouveau, la lecture a le dernier
  mot) ; rejoué deux fois au pixel près. Scénario `queue` prolongé :
  Reshuffle ouvre Cancel/Reshuffle, Cancel rend la file intacte ;
  `queue-disk` inchangé au pixel près. `check.sh` sim, device,
  tests (120 cas), deps, docs, diff.
- **Appareil** : confirmé le 31/12, sur la vraie base. Pendant la
  lecture, le chapitre marqué reste « Played » dans la liste des
  chapitres (Up next lui affiche le temps restant : c'est ce qui
  joue qui parle) ; au saut, le chapitre quitté est « Played » des
  deux côtés et seul celui que la lecture démarre affiche son temps
  restant — la marque survit au point de reprise. Reshuffle demande
  bien sa confirmation.

### Les retraits d'une ligne de la sonde d'`input`
- **Portée** : interface. `apps/shell/` : `input.[ch]`,
  `keyboard.[ch]`, `launch.[ch]`, `playlists.c`, `shell.c`.
- **Constat** (sonde A du 31/12 sur `input`, cinq fiches, et un
  complément du 29/12) : des généralités que rien ne fait varier et
  des redites d'une ligne.
- **Correction** :
  - **`home_refresh()`** : le `|| !hcol.count` inatteignable retiré
    (la boucle au-dessus garde toujours cinq rangées au moins) ;
  - **`kb_open()`** perd `presel`, `true` aux trois sites ;
    `kb.presel = kb.len != 0` dans le corps, les commentaires des
    deux en-têtes mis d'accord ;
  - **`section_list()`** perd `c`, toujours `&cols[0]` aux deux
    sites et le corps écrivait déjà le niveau 0 en dur ;
  - **`book_mark()`** aligné sur `show_mark()` : il prend la clé,
    pose `OWE_BOOK` lui-même, et son appelant ne le double plus ;
  - **le prédicat de reprise** : `resume_any()` d'une ligne dans
    `launch.c`, à côté de `resume_find()` qui définit `resume_ok` ;
    les trois écritures d'`input.c` (dont une niée) migrées ;
  - **la troisième orthographe de l'annulation** : PREV/NEXT
    relâchés appellent `seek_cancel()` au lieu du
    `ui.seek_on = false;` nu.
- **Résultat** : `check.sh` sim, device, tests (120 cas), deps
  (`resume_any`, seul export nouveau, béni), docs, diff ; le
  scénario des sections (Podcasts, Audiobooks, Now Playing) au
  pixel près. Aucun écart visible attendu.

### Le balayage de `stats.c` : un compteur rangé, deux gardés
- **Portée** : interface. `apps/shell/` : `shell.c`, `stats.[ch]`,
  `shell_internal.h`. Aucun octet du journal ne change.
- **Constat** (sondes du 31/12, fiches `db_gen_watch` et
  `section_list`) : deux fiches « écriture seule » renvoyées au même
  balayage classes 1-2 de `stats.c`, à trancher ensemble.
- **Le balayage** : aucun compteur mort dans `stats.c` — chaque
  statique et chaque export est imprimé au journal (`write_log`,
  `sound_log`, `loads_log`, `budget_log`, les lignes base
  d'`art_log`) ou lu par la logique des sessions (`dec_prev`,
  `art_prev`, `disk_wakes`, `wd_wakes0`).
- **Correction** : `db_regens` déménage de `shell.c` à `stats.c`, à
  côté de `db_defers` — même espèce, un compteur que la logique
  écrit et que seul le journal relit ; sa déclaration passe de
  `shell_internal.h` à `stats.h`. `db_gen_watch()` l'incrémente
  comme avant, la ligne du journal garde sa nuance (les
  régénérations prises interface levée, contre les générations du
  cœur).
- **Gardés, à dessein** : `ram_waits` et `ram_wait_max`. Le doute de
  leur fiche — « si la question n'a pas encore sa réponse dans un
  `frames.txt` collecté, la coupe la rend muette » — est levé par
  les relevés gardés sur l'hôte : treize journaux, et l'un d'eux dit
  « 1 section lists waited for the RAM copy, 924 ms at most ». La
  télémétrie a tiré sur un gel réel, proche du seuil des freezes ;
  elle reste.
- **Résultat** : `check.sh` sim, device, tests (120 cas) ; deps — le
  cliquet a listé le seul déplacement (`db_regens` de `shell.c` à
  `stats.c`), béni ; docs, diff.

### La doc suit le code : carte des modules générée, noms tenus par la porte
- **Portée** : `tools/ipod6g/docsync.py` (remplace `doccheck.py`),
  `MODULES.md` (nouveau, généré), `deps.py` (colonne Rôle),
  `check.sh` (étape `docs`) ; `ARCHITECTURE.md` §1, §3 (trois noms),
  §4, §5, §6 ; commentaire de tête de 11 en-têtes de `apps/shell/` ;
  `AGENTS.md`, `DECISIONS.md` (30 nouvelle, les défauts passent en 31).
- **Constat** : `ARCHITECTURE.md` décrivait l'avant-découpage — « un
  programme de ~18 000 lignes », une carte par bannières (il en reste
  15), l'écran courant en « 14 drapeaux », le lancement en « une
  énumération et cinq drapeaux ». Rien ne l'avait signalé : la porte
  ne tenait que les liens et les noms de fichiers.
- **Correction** :
  - `MODULES.md` est écrit en entier par `docsync.py`, jamais à la
    main : le tableau des modules (rôle, lignes, exports, utilisé
    par, utilise), qui utilise qui, et le fichier et la ligne de
    chaque fonction que les documents nomment. Une fonction qui
    change de ligne ou de fichier y est reportée au passage suivant
    de `check.sh docs`, qui dit combien de lignes ont changé.
  - Le rôle d'un module est la première phrase du commentaire de
    tête de son en-tête : c'est là qu'il se change. Onze commentaires
    de tête sont réécrits pour que cette phrase dise ce qu'est le
    module ; `art.h` et `widgets.h` disent en plus ce qu'ils ne font
    pas (le fil des pochettes n'écrit ni l'état de l'écran ni une
    colonne ; `widgets.c` n'utilise que `rb`).
  - Ce qui ne peut pas se reporter seul échoue, avec la ligne du
    document. Entre accents graves, dans les documents qui décrivent
    le code d'aujourd'hui : un nom écrit avec ses parenthèses doit
    être une fonction ou une macro définie dans les sources ; un
    `struct`, défini ; un identifiant à tiret bas, un mot des
    sources ; un nom de fichier, un fichier ; et un numéro de ligne
    écrit à la main est refusé.
  - Les définitions sont lues dans les sources par un lecteur écrit
    pour le style de l'arbre (définition en colonne 0), faute de
    `ctags` sur la machine et d'informations de ligne dans les
    objets. Recoupé une fois : les 598 fonctions que `nm` voit dans
    les objets de `apps/shell/` sont toutes trouvées.
  - `ARCHITECTURE.md` : §1 (les modules, la règle de divergence), §4
    (la passe telle que `run()` la fait, le lancement en une
    structure à phases), §5 (carte des modules par usage, ce que dit
    le graphe, ce que coûte une vue aujourd'hui), §6 (`struct
    shell_ui`, les colonnes hors du chemin, ce qui passe d'un fil à
    l'autre). Plus aucune bannière ni numéro de ligne.
- **Trouvé au passage** : §3 nommait `stor_step(8000)` comme l'appel
  de la boucle ; c'est `stor_walk()`, `stor_step` est son aide
  privée. Le reste des noms de `ARCHITECTURE.md` existait encore.
- **Résultat** : `check.sh` `CHECK OK` ; 61 noms placés. Vu en échec
  sur fautes posées exprès : fonction renommée, `struct` inconnu,
  identifiant inconnu, ligne écrite à la main, en-tête sans
  commentaire de tête, `MODULES.md` périmé sous `docsync.py check` ;
  et vu reporté : trois lignes ajoutées en tête de `stats.c`
  déplacent ses cinq fonctions nommées, et sa taille, dans
  `MODULES.md`.
- **Limite** : le report se fait au passage de la porte, pas à la
  frappe ; et un renommage n'est pas deviné — la porte dit où le
  corriger.

### Une porte unique, et un cliquet sur le graphe des modules
- **Portée** : `tools/ipod6g/check.sh`, `deps.py`, `deps.base`,
  `doccheck.py` (nouveaux) ; `scenarios/about/` (cadrage, référence
  rebénie) ; `apps/shell/` (54 symboles passés en `static`, leurs
  déclarations retirées de 10 en-têtes) ; `AGENTS.md`,
  `DECISIONS.md` (3 réécrite, 29 nouvelle).
- **Constat** : le découpage a laissé 25 fichiers mais un seul
  enchevêtrement — 169 dépendances, 44 paires mutuelles, 608 symboles
  exportés dont 54 que personne n'utilise hors de leur fichier. Rien
  n'empêchait le graphe d'empirer, et les vérifications d'avant commit
  (deux builds, tests hôte, scénarios, `git diff --check`, sondes
  `DIAG`) étaient six commandes à se rappeler. La doc périme sans que
  rien ne le dise. Le scénario `about` sortait en `DIFF` sur un dépôt
  intact.
- **Cause** (scénario `about`) : pas un défilement, comme noté le
  27/12. Trois relevés du même binaire sont identiques au pixel ; la
  valeur de la ligne Version (hash, « M », jour) est calée à droite et
  sa largeur change à chaque build, donc son début aussi (x=86 dans la
  référence, x=95 ce jour).
- **Correction** :
  - `check.sh [étape…]` : `sim`, `device` (builds sans erreur ni
    avertissement), `tests`, `deps`, `docs`, `diff`, `scenarios` ; un
    verdict, `CHECK OK` ou les étapes en échec avec leur journal. Une
    étape en échec n'arrête pas les autres, sauf celles qui jugeraient
    ce qu'elle n'a pas construit.
  - `deps.py` lit le graphe dans les objets du build iPod (`nm`) : ce
    que voit l'éditeur de liens, macros et `#ifdef` résolus. `check`
    échoue sur un export sans utilisateur hors de son fichier (non
    bénissable), sur un nouvel export ou une nouvelle dépendance qui
    ferme un cycle (composantes fortement connexes), et sur tout écart
    avec `deps.base`, qu'on bénit comme une référence de scénario.
    `why A B` nomme les symboles.
  - `doccheck.py` : liens et ancres de tous les documents ; dans ceux
    qui décrivent le code d'aujourd'hui, tout nom de fichier entre
    accents graves doit exister dans le dépôt.
  - 54 symboles en `static`. Le compilateur n'en signale aucun
    d'inutilisé : il n'y avait pas de code mort parmi eux.
  - `about/01-about` cadré `80x136+0+104` : le libellé finit à x=71
    et la ligne garde 8 px avant la valeur, donc une valeur qui
    commencerait avant 80 couperait le libellé — un écart qui mérite
    son `DIFF`. L'affirmation « la ligne nomme Chantecler » sort du
    scénario : aucun cadrage ne la tient sans le hash.
- **Résultat** : 608 → 554 exports, 0 sans utilisateur ; `check.sh`
  complet `CHECK OK` (builds simulateur et iPod sans avertissement,
  71 cas hôte, graphe conforme, 8 documents, 9 scénarios au pixel).
  Chaque étape vue en échec une fois sur une faute posée exprès.
  Appareil (relevé du 28/12 après usage) : toutes les clés passent
  sauf `freezes` = 6, pire 666 ms — le niveau du relevé à froid de G5,
  et aucune instruction n'a changé. Trois sont la cause 1 connue,
  trois ne sont pas encore nommés (BACKLOG.md « Relevé du 28/12 »).

### Branché pendant un scan de la base, le disque se présente tout de suite
- **Portée** : générique (`apps/tagcache.c`, `check_event_queue()`) ;
  trace de la passation dans `firmware/usb.c`, écrite dans
  `frames.txt`.
- **Constat** : branché peu après un démarrage, l'iPod s'énumérait mais
  ne présentait pas son disque : 10 s, 35 s, ou jamais en 315 s, contre
  1 s d'ordinaire. L'hôte attend sur sa première commande que les sept
  tâches interrogées aient acquitté le branchement. La trace, sur un
  cas à 10 s : six tâches répondent en moins de 80 ms, la base 10,4 s
  après, son scan de démarrage déroulé en entier (3,8 s de parcours,
  0,8 s de contrôle des suppressions, le chargement en mémoire).
- **Cause** : le scan s'interrompt quand `check_event_queue()` voit le
  branchement, et celle-ci ne regardait que la tête de la file. Un
  câble branché diffuse d'abord `SYS_CHARGER_CONNECTED`, puis le
  `SYS_USB_LUN_LOCKED` du pilote de stockage, et seulement ensuite
  `SYS_USB_CONNECTED` : derrière les deux premiers, il n'était vu qu'à
  la fin du travail en cours. Au repos la base dépile les trois d'un
  coup, d'où la seconde habituelle.
- **Correction** : `check_event_queue()` cherche dans toute la file
  (`queue_peek_ex` filtré), pour le branchement comme pour l'arrêt, le
  redémarrage et l'annulation du scan.
- **Résultat** (appareil) : branché 4 s après le début d'un scan, la
  base acquitte 160 ms après la demande (10,4 s avant), en dernier, et
  le disque est cédé dans la même milliseconde ; 1 s côté hôte. Branché
  au démarrage, 1 s aussi. Le cas à 315 s n'a pas été
  revu avec la trace : un scan long l'explique, sans que ce soit
  établi.
- **Suite, même jour** : la correction avait une régression. Le
  rechargement en mémoire qui suit un scan s'arrêtait désormais au
  branchement, et `load_ramcache()` prenait tout arrêt pour un échec de
  lecture : base « not ready » jusqu'au redémarrage (141 s relevées,
  `ready dropped 1 times, last: RAM load`). Un chargement arrêté pour
  l'événement qui attend n'est plus un échec : la base reste prête, le
  bloc est gardé, le chargement retenté. Et l'attente du dircache
  (`dircache_wait()`, trois endroits) regarde la file :
  `wait_dircache()`, sur un `dircache_building()` ajouté à
  `firmware/common/dircache.c`.
- **Résultat de la suite** (appareil, trois branchements d'une même
  session) : branché 1 s après le début d'un chargement en mémoire, la
  base acquitte en 2,0 s, la base prête avant comme après, aucune
  chute ; au repos, 30 ms et 10 ms. Ces 2 s restent, non mesurées dans
  le détail : la table des index, lue d'une traite sans regarder la
  file, est la candidate. L'interface a mis
  1,8 s à acquitter ce même branchement, contre 80 ms d'ordinaire ; non
  expliqué. L'attente du dircache n'a pas été prise sur le fait.

### Un fichier de la base qui ne s'ouvre pas n'est plus pris pour absent
- **Portée** : générique (`apps/tagcache.c`, `commit()`, `build_index()`).
- **Constat** : le commit confondait trois états d'un fichier de la
  base : absent, illisible (l'en-tête n'est pas le nôtre), et présent
  mais impossible à ouvrir (plus de descripteur, erreur disque). Dans le
  troisième, la base est peut-être entière, et il la traitait comme
  absente :
  1. maître impossible à ouvrir : `build_index()` effaçait les onze
     fichiers (« Just to be sure we are clean ») et écrivait une base
     des seules entrées en attente. Les autres ne reviennent qu'au scan
     suivant, s'il y en a un (Auto Update), et sans ce que le maître
     portait : compteurs d'écoute, notes, positions de reprise ;
  2. un index impossible à ouvrir : les index d'avant étaient réécrits
     avec les nouvelles entrées, le commit échouait sur celui-là, et la
     base restait marquée propre, parce que la marque « sale » n'est
     posée que sur une base prête. L'essai suivant ajoutait les mêmes
     entrées une deuxième fois ;
  3. au même endroit, le maître et l'index étaient recréés par un
     `O_CREAT | O_TRUNC` dès que leur ouverture échouait.
- **Correction** : `db_file_stuck()` distingue « présent et impossible à
  ouvrir » (l'ouverture échoue, `errno` autre que `ENOENT`). `commit()`
  s'arrête avant d'écrire quoi que ce soit si un fichier de la base est
  dans cet état ; `build_index()` fait de même à ses trois endroits, pour
  un fichier qui cesserait de s'ouvrir en cours de commit. Les entrées
  restent en attente dans `database_tmp.tcd` et le commit est retenté.
  Une base absente est toujours créée, une base illisible toujours
  remplacée.
- **Résultat** (simulateur, base de 118 entrées, 49 en attente, un
  fichier rendu impossible à ouvrir par `chmod 000`, un démarrage) :

  | Cas | Avant | Après |
  |---|---|---|
  | maître verrouillé | effacé et recréé, les 49 en tête | 11 fichiers identiques à l'octet, `tmp` gardé |
  | index des titres verrouillé | index 0 à 2 et maître réécrits, base marquée propre | 11 fichiers identiques, `tmp` gardé |
  | déverrouillé, démarrage suivant | — | 167 entrées, mêmes fichiers qu'un commit sans incident |
  | rien de verrouillé | 167 entrées | 167 entrées |
  | maître à l'en-tête écrasé | remplacé | remplacé |
  | maître absent, index restés | recréée | recréée |
  | aucune base | 118 entrées | 118 entrées, fichiers identiques |

  Les deux `O_TRUNC` ne se montrent pas au simulateur : il faut qu'un
  descripteur se libère entre deux ouvertures. Sur l'appareil, en
  non-régression : 20 pistes posées, indexées et fusionnées par Auto
  Update, 4 637 + 20 = 4 657 entrées, maître propre, rien en attente,
  aucune reconstruction, base jamais sortie de l'état prêt.

### Un commit au démarrage ne perd plus la bibliothèque
- **Portée** : générique (`firmware/font.c`) et interface
  (`apps/shell/shell.c`, `shell_boot()`, `boot_status()`).
- **Constat** : avec un commit de la base en attente au démarrage
  (`database_tmp.tcd`), la barre « Updating library » durait 2 à 5 s,
  puis l'interface arrivait sans ses polices (« Fonts missing: UI
  font »), sans pochettes ni compteurs, « Database not ready ». La base
  restait à moitié écrite (index 0 à 6 refaits, maître marqué sale) et
  pouvait finir réduite aux seules pistes en attente.
- **Cause**, en trois maillons :
  1. le commit emprunte toute la mémoire libre jusqu'à sa fin ;
  2. l'écran de démarrage tentait de charger les huit polices du thème
     à chaque rafraîchissement, quatre fois par seconde, et chaque
     chargement échouait faute de mémoire ;
  3. `font_load_ex()` sortait sur cet échec **sans refermer le
     fichier**. Les 31 descripteurs partaient en une seconde, et le
     commit ne pouvait plus ouvrir ses index (`open` : `EMFILE`, le
     « tag file open, rc -1 » du journal). Plus rien ne s'ouvrait
     ensuite : ni polices, ni pochettes, ni base. Quand c'est le maître
     que le commit n'arrive pas à ouvrir, `build_index()` efface toute
     la base avant de continuer.
- **Correction** : `font_load_ex()` referme le fichier sur chacune de
  ses sorties en erreur (cinq) ; `shell_boot()` charge les polices du
  thème avant que la base ne démarre, tant qu'il y a de la place, et
  `boot_status()` ne les charge plus.
- **Résultat** (simulateur, commit ralenti à 1 s par index pour le
  rendre observable) : avant, 25 fichiers de police ouverts après 1 s,
  31 après 4 s, le `tmp` jamais consommé et la base effacée ; après, 1
  à 2 ouverts du début à la fin, le `tmp` consommé, 118 + 49 = 167
  entrées dans le maître, « Updating library » écrit dans la police du
  thème et l'interface complète à l'arrivée. Sur l'appareil, copies de
  la base à chaque étape : avant le démarrage 11 index intacts et 4 438
  entrées ; après, index 0 à 6 réécrits, 7, 8 et 12 non, maître sale,
  `commit failed`. Avec la correction, même base remise en place : barre
  de 8 s jusqu'au bout, les onze index réécrits, 4 438 + 199 = 4 637
  entrées, maître propre, `tmp` consommé, interface complète à
  l'arrivée.

### La vignette de la ligne vole vers Now Playing
- **Portée** : interface. `apps/shell/shell.c` (`row_cover_of()`,
  `np_cover()`, `art_fly_ok()`, `scene_build()`, `draw_column()`,
  `launch_ask()`, `np_toggle()`).
- **Constat** : la pochette de Now Playing ne volait que depuis l'en-tête
  d'un niveau qui en porte une (les pistes d'un album, les épisodes d'une
  émission). Partout ailleurs — une piste de playlist, les pistes d'un
  genre — elle montait en fondu alors que la même pochette était sous les
  yeux, en vignette, dans la ligne qu'on venait de choisir.
- **Correction** : quand le niveau n'a pas de pochette à lui, la vignette
  de la ligne sélectionnée devient l'autre bout du vol
  (`NID(ND_ART, 0)`), à condition de montrer exactement la pochette que
  Now Playing va montrer — clés comparées, celle de la ligne contre celle
  de la piste lancée. La ligne laisse alors sa place vide le temps du vol,
  comme elle le fait déjà pour la pile d'une playlist, et le retour par
  MENU rejoue le vol à l'envers, sans la feuille qui descend.
  Les lignes à pile (playlists, In Progress, Recent) gardent leur propre
  vol ; à clés différentes, le fondu d'avant reste.
- **Résultat** (simulateur) : vol capturé image par image au ralenti
  (×6 et ×30) à l'aller et au retour depuis une piste de playlist — la
  pochette part de la vignette, grandit jusqu'à sa place, et la ligne ne
  montre pas deux fois sa pochette ; le vol de l'en-tête d'un album est
  inchangé. Appareil : à confirmer.

### Interrupteurs, curseurs et segments fondent pour de vrai
- **Portée** : interface. `apps/shell/widgets.c` (`w_slide`,
  `draw_switch`, `w_seg`).
- **Constat** : ces trois widgets mélangeaient leur couleur avec
  `C_BG` avant de peindre (`mix(C_BG, …)`), un fondu juste sur un fond
  uni seulement : sur une image ou sur une ligne sélectionnée, ils
  s'éclaircissaient vers le blanc de la page au lieu de laisser
  transparaître ce qu'il y a dessous. `draw_switch` passait en plus par
  `rb->lcd_drawrect`, qui ne connaît pas l'opacité.
- **Correction** : ils passent leur couleur et leur opacité aux
  primitives qui composent (`fill_a`, `fill_r`, `text_a`) ; le cadre de
  l'interrupteur éteint est tracé en quatre filets. Le pavé mobile reste
  un trou : il prend la couleur de ce qui est derrière, la sélection ou
  la page.
- **Résultat** (simulateur) : interrupteur allumé et éteint, sélectionné
  et non sélectionné, curseur de luminosité, segment « 24h / AM/PM » et
  l'ouverture d'un panneau image par image, tous identiques au rendu
  précédent sur fond uni. Appareil : à confirmer.

### La racine ne saute plus quand elle devient passive
- **Portée** : interface. `apps/shell/shell.c` (`slot()`, `root_top()`,
  `root_focus()`).
- **Constat** : la racine de Music et celle d'Add Tracks sont posées à
  leur haut quand elles sont actives, la sélection descendant le long de
  la liste (`anchor` 0) ; en devenant passives elles passaient à
  `anchor` 256 et `grid_focus()` recentrait la ligne sélectionnée sur la
  ligne de focus. Le libellé choisi glissait donc de neuf pixels en
  ouvrant le niveau à deux listes, et de beaucoup plus pour un libellé
  du bas.
- **Correction** : passive, la racine garde le haut et l'ancrage qu'elle
  avait active (`root_top()`), et c'est la liste de droite qui vient se
  poser sur sa grille : sa ligne de focus est la première ligne de la
  racine (`root_focus()`). Rien ne bouge verticalement et les deux
  colonnes partagent leurs lignes.
- **Résultat** (simulateur) : mesuré au pixel, la boîte de sélection de
  la racine est à 95–126 avant comme après l'ouverture pour Artist,
  Album et Genre, à 80–111 dans Add Tracks, et la première ligne de la
  liste de droite tombe sur la même bande. Reste le cas de Recent, dont
  le sous-titre du niveau deux tient sur deux lignes : l'en-tête
  grandit de quinze pixels et la liste suit. Appareil : à confirmer.

### Les listes de la bibliothèque s'arrêtent toutes à la même marge
- **Portée** : interface. `apps/shell/shell.c` (`slot()`, `LIST_L`,
  `LIST_R`).
- **Constat** : la liste active du niveau à deux colonnes (Artists,
  Albums, Genres, et les mêmes dans Add Tracks) tirait sa largeur de
  `COL_W`, une constante de colonne : elle finissait à 304 px, alors que
  toutes les autres listes finissent à 300, les quatre pixels de marge
  en moins.
- **Correction** : deux bornes, `LIST_L` et `LIST_R`, que toute liste
  respecte ; la liste active prend la place que la racine a libérée
  jusqu'à `LIST_R` au lieu de `ACTIVE_X + COL_W`. `COL_W` ne sert plus
  qu'au garage hors écran des listes passives et au menu de la file.
- **Résultat** (simulateur) : mesuré au pixel, bord droit à 299 pour la
  liste des artistes du niveau deux, pour celle d'Add Tracks, pour les
  listes pleine largeur des niveaux suivants et pour les menus.
  Appareil : à confirmer.

### Podcasts et audiobooks : pastille et anneau au bout de la ligne
- **Portée** : interface. `apps/shell/widgets.c` (`w_dot`, `w_ring`),
  `apps/shell/shell.c` (`list_state`, `EP_W`).
- **Constat** : un épisode neuf était marqué d'un carré de 7 px, ce qui
  ne se lit pas comme un état, et un épisode, un livre ou un chapitre
  entamé d'une barre de 24 px par 4, trop pâle sur la ligne
  sélectionnée. Les deux marqueurs n'avaient rien en commun.
- **Correction** : une famille de deux marqueurs de 10 px, à la fin de
  la ligne. Neuf : une pastille pleine Ø 8, anti-aliasée. Entamé : un
  anneau dont l'arc, dans le sens des aiguilles depuis midi, est la
  part écoutée ; le reste de l'anneau est la même couleur à 96/256, si
  bien qu'il se lit aussi bien sur une ligne sélectionnée que sur une
  ligne ordinaire. Une part commencée montre toujours au moins un
  huitième de tour, et seule une part entière ferme l'anneau. L'arc est
  échantillonné quatre fois par pixel, sans quoi ses marches se voient
  à cette taille. La fin de ligne passe de 28 à 18 px, le titre y gagne,
  et le marqueur garde du bord droit la marge que le libellé garde du
  bord gauche — l'indentation de la sélection comprise, donc les deux
  marges restent égales pendant que la ligne glisse.
- **Résultat** (simulateur) : pastille des épisodes neufs, anneau d'un
  épisode en cours (« 2 min left »), d'un livre presque fini
  (« 5 min left ») et d'un chapitre à peine entamé ; marges mesurées au
  pixel, 12 px des deux côtés sur la ligne sélectionnée, 4 px sur les
  autres. Appareil : à confirmer.

### Le fondu sous la barre d'état part deux pixels plus bas
- **Portée** : interface. `apps/shell/widgets.c` (`fade_band`),
  `apps/shell/shell.c` (`FADE_SOLID`).
- **Constat** : une liste coupée par la barre d'état se fondait dans le
  fond sur 24 px, mais dès la première ligne du fondu une part du
  contenu restait ; les jambages des libellés qui passaient dessous
  (« p », « g », « y ») s'y devinaient.
- **Correction** : les deux premières lignes du fondu sont entièrement
  du fond, la rampe court sur les 22 qui restent.
- **Résultat** (simulateur, liste des albums défilée) : le contenu ne
  reparaît qu'à 22 px du haut, contre 17-18 avant. Appareil : à
  confirmer.

### Music › Artist liste les artistes d'album
- **Portée** : `apps/tagcache.c` (construction de la base) et
  `apps/shell/shell.c` (`load_tags`, `cat_filters`, `home_scan`).
- **Constat** : Artist listait l'artiste de *piste*. Une compilation
  dont chaque piste porte son invité apparaissait sous autant
  d'artistes, et l'artiste d'album, le seul sous lequel l'album se
  range, n'était listé nulle part.
- **Correction** : la liste et ses filtres passent au tag
  `canonicalartist`, et ce tag est désormais construit comme
  « l'artiste sous lequel la piste est rangée » : l'artiste d'album
  quand il est renseigné, l'artiste de piste sinon (le cœur le
  construisait dans l'autre sens). Les lignes de détail, elles, gardent
  l'artiste de la piste : une piste reste nommée par qui la joue.
- **Résultat** (simulateur) : une compilation ajoutée à la base de test
  (album « Compil Album », artiste d'album « Various Hosts », trois
  pistes d'invités différents) donne une seule entrée « Various Hosts »
  dans Artist, un album dessous, ses trois pistes ; les invités ne sont
  plus listés. Dans Add Tracks, cocher l'artiste coche bien ses trois
  pistes. Les 13 autres artistes de la base, qui n'ont pas de tag
  d'artiste d'album, sont inchangés.
- **À faire une fois sur l'appareil** : le tag est écrit à la
  construction de la base. Tant qu'elle n'est pas refaite, Artist liste
  encore les artistes de piste. Settings › General › Rebuild Library
  la refait en gardant les compteurs de lecture.

### Le compte d'une liste s'accorde
- **Portée** : `apps/shell/shell.c` (`header_base`).
- **Constat** : l'en-tête d'une liste écrivait « 1 albums », « 1
  artists », « 1 genres » : le nom était déjà au pluriel et le nombre
  n'était pas regardé.
- **Correction** : le nom est au singulier et passe par `fmt_count()`,
  qui accorde et sépare les milliers comme ailleurs dans l'interface.
- **Résultat** : « 1 album » sous Various Hosts, « 51 albums » sous
  All music.

### La racine de Music ne prend que la largeur de ses mots
- **Portée** : interface. `apps/shell/shell.c` (`root_pair()`,
  `root_lab_w()`, `hdr_nat()`, `root_w()`, `act_x()`, `slot()`,
  `set_header()`, `header_base()`).
- **Constat** : au niveau à deux listes de Music (Artist / Album /
  Genre / Recent à gauche, la liste de la bibliothèque à droite), la
  liste de gauche gardait les 168 px d'une liste active (`COL_W`) et
  partait donc à −48 px, coupée par le bord de l'écran, pendant que la
  liste de droite restait tenue à 168 px elle aussi.
- **Correction** : au niveau à deux listes, la colonne de gauche est
  large du plus long de ses libellés (mesuré en gras, comme la ligne
  sélectionnée les dessine) et du bloc d'en-tête au-dessus d'elle, plus
  les marges ; elle est collée au bord gauche, ses libellés ferrés à
  droite, le plus long aligné sur le titre et sur l'en-tête. L'en-tête
  est replié dans cette largeur : sa ligne de contexte garde sa ligne
  tant qu'elle n'est pas plus large que la boîte des libellés, sinon
  elle est coupée à une espace (« recently played » passe sur deux
  lignes), jamais au milieu d'un mot. Recent n'affiche plus le compte
  de pistes sous ce contexte, qui n'apprenait rien ; « No tracks yet »
  reste quand la liste est vide. La liste de droite commence contre la
  colonne de gauche et garde sa hauteur. Add Tracks, dont les deux
  panneaux sont les mêmes, en profite pareillement.
- **Résultat** (simulateur, base de test) : la colonne de gauche va du
  bord à 80 px (Artist), 86 px (Album), 83 px (Genre), 80 px (Recent) et
  74 px dans Add Tracks ; « Recent » commence à 24 px, comme l'en-tête.
  La liste de droite part de 96, 102, 99, 96 et 90 px au lieu de 136, et
  passe de 168 px de large à 208, 202, 205, 208 et 214 px. Les niveaux
  plus profonds, les podcasts, les livres et les playlists sont
  inchangés. Appareil : à confirmer.

### Music › Recent liste les pistes, 100 au plus
- **Portée** : interface. `apps/shell/shell.c` (`load_recent`,
  `recent_add`, `rc_prev`, `recent_sync`, `queue_build`, `enter`).
- **Constat** : Recent groupait ce qu'on venait d'écouter par album
  (20 au plus) : on ne retrouvait pas la piste elle-même, et un album
  écouté pour une seule piste prenait une ligne entière.
- **Correction** : Recent est une liste de **pistes**, les 100
  dernières entendues (`RECENT_TRACKS`), du `lastplayed` de la base, la
  piste en cours en tête (la base n'enregistre une écoute qu'en fin de
  piste), podcasts et livres exclus. Chaque ligne porte le titre, puis
  « artiste · album » et la pochette de l'album, comme les pistes d'un
  genre ; sans titre en base, le nom du fichier. SELECT lance la liste
  à partir de la ligne, l'appui long donne Play Next, Queue, Add to
  Playlist et Track Info. Previous Queue reste en tête, séparée par le
  même filet, et n'est pas une piste de la liste : la file faite des
  lignes l'ignore (l'index de départ est décalé d'autant), elle n'a pas
  de coche dans Add Tracks et Select All l'ignore. Le second passage
  sur la base, qui cherchait la position du tag d'album de chaque
  ligne, disparaît ; Recent se relit toujours sur sa ligne, retrouvée
  par le chemin de la piste.
- **Résultat** (simulateur) : « 21 tracks », lignes « Track 2 of 01 /
  Artist 2 · Album 01 » avec pochette ; SELECT sur la deuxième piste
  ouvre Now Playing sur « 2 of 21 » (l'index tient compte de Previous
  Queue) ; menu long : Add to Playlist, Track Info ; dans Add Tracks,
  Select All coche 21 pistes, Previous Queue restant sans coche. Le
  plafond vérifié en le ramenant à 5 : « 5 tracks ». Confirmé sur
  l'appareil le 25/12.

### Add Tracks : les coches ne passent plus par-dessus l'en-tête
- **Portée** : `apps/shell/widgets.c` (`capsule`), donc `w_check` :
  coches d'Add Tracks, de la langue et des préréglages d'égaliseur.
- **Constat** : dans la liste à deux colonnes d'Add Tracks, la coche
  blanche des lignes montées au-dessus du haut de la liste restait
  visible, opaque, par-dessus l'en-tête, alors que le disque bleu et le
  libellé étaient coupés.
- **Cause** : `capsule` dessine directement dans le framebuffer, avec
  pour seule limite le bord de l'écran ; elle ignorait le rectangle de
  découpe de la colonne, que respectent les remplissages et le texte.
- **Correction** : `capsule` borne ses boucles au rectangle de découpe
  courant (`bl_x0..bl_x1`, `bl_y0..bl_y1`).
- **Résultat** : au simulateur, artistes cochés puis liste défilée :
  plus aucune coche au-dessus de la liste ; la ligne coupée au bord
  garde sa coche coupée et estompée avec elle. Confirmé sur l'appareil
  le 25/12 : plus de coche au-dessus de l'en-tête.

### Add Tracks : le compte reste en place, le nom se pose sur la liste
- **Portée** : `apps/shell/shell.c` (`struct header.apart`,
  `addt_deep`, `addt_top`, `name_h`, `hdr_top`, `count_y`, `list_top`,
  `draw_count`, `scene_build`, `fx_for`, `addt_close`).
- **Constat** : dans Add Tracks, « Nothing/N selected for X » glissait
  de côté à chaque changement de niveau, de la racine vers Artist,
  Album, Genre ou Recent compris. Aux niveaux profonds, il venait sous
  le nom de l'artiste ou de l'album.
- **Cause** : le compte faisait partie du bloc d'en-tête de chaque
  niveau, qui sort d'un côté pendant que celui du niveau suivant entre
  de l'autre.
- **Correction** : le compte devient un nœud à part
  (`NID(ND_HDR, HDR_COUNT)`), le même à tous les niveaux d'Add Tracks,
  apparié d'une scène à l'autre. De la racine aux listes à deux
  colonnes, il ne bouge pas. Aux niveaux profonds, il se place en haut
  (y 24) ; le nom (deux lignes au plus, et l'artiste sous un album) est
  aligné en bas, 8 px au-dessus de la liste, dans une place réservée
  pour deux lignes et le détail ; la liste commence au même endroit à
  tous ces niveaux. En descendant : le titre « Add Tracks » s'efface
  vers la gauche, le compte monte (départ à 60 ms, 150 ms), puis le
  nom entre (départ à 160 ms). En remontant, l'inverse : le nom sort,
  le compte redescend (départ à 110 ms), puis le titre revient
  (départ à 130 ms) sans passer sur le compte. Les menus gardent
  leur en-tête ; le compte y sort et y revient comme l'en-tête. À côté
  de la pochette, le compte se réduit à « Nothing/N selected », sans
  « for <playlist> ».
- **Résultat** : au simulateur, au ralenti ×36 : racine → Artist sans
  aucun mouvement du compte ; Artist → Artist 1 et retour dans l'ordre
  voulu, sans chevauchement du titre et du compte. Au repos : albums
  d'un artiste, pistes d'un album (nom et artiste), nom sur deux lignes
  (« Worlds Beyond Number - The Wiz… » / Brennan Lee Mulligan), pistes
  d'un genre sans pochette ; le compte passe en accent après Select
  All. Confirmé sur l'appareil le 25/12 : compte immobile jusqu'aux
  colonnes, puis monté au-dessus du nom ; version courte près de la
  pochette.

### Add Tracks : l'en-tête ne traverse plus la liste de droite
- **Portée** : `apps/shell/shell.c` (`at_pane`, `hdr_w`, `header_for`,
  `slot`, `draw_header`) ; maquettes PL15 et PL16 dans Penpot.
- **Constat** : dans Add Tracks, « Nothing/N selected for X » tenait
  sur une seule ligne non coupée : avec un nom de playlist un peu long,
  elle traversait la colonne de droite, et les lignes qui défilent
  passaient dessous. Le titre « Add Tracks » frôlait aussi la colonne.
- **Correction** (piste V3 des maquettes, resserrée après essai) : au
  niveau à deux colonnes du sélecteur, le titre « Add Tracks » reste en
  place, « by artist/album/… » disparaît, et le compte occupe seul une
  ligne pleine largeur sous le titre, coupé à l'ellipse ; les deux
  colonnes commencent sous cette ligne et ne glissent plus sous elle.
  Aux niveaux plus profonds, le compte est coupé à la largeur de
  l'en-tête (avant la pochette). Le navigateur Music est inchangé.
- **Résultat** : au simulateur, avec la playlist « Best of the Road
  2024 » : plus aucun chevauchement à la racine, au niveau deux
  colonnes, en défilant, dans les menus d'une ligne et de sortie ; le
  compte passe en accent dès qu'une piste est cochée ; Music est
  inchangé. Confirmé sur l'appareil le 25/12.
- **Suite** : « All music » disparaît de la racine, qui n'a plus que
  le compte sous le titre. Add Tracks entre et sort par la droite
  (`TK_ADDT_OPEN`/`TK_ADDT_CLOSE` : rien ne s'apparie entre les deux
  pages hors barre d'état, la vue glisse de +96 px avec l'escalier
  habituel des lignes et le décalage de l'en-tête, la page couverte
  s'efface d'un pas vers la gauche). À la fermeture, les nœuds du
  relevé lisent l'état vivant : les colonnes et l'en-tête du
  sélecteur sont garés dans les niveaux hauts (`cols[4]`/`cols[3]`)
  et le titre partant est nommé par `title.d < 0`, sans quoi la vue
  partante affichait le contenu de la playlist. Depuis un menu
  profond (« Add N Tracks » sur un album), les niveaux hauts sont
  occupés : la sortie de niveau standard reste. Au simulateur, au
  ralenti ×12 : entrée par la droite avec escalier, fermeture
  symétrique depuis la racine (Escape) et depuis le menu de sortie
  (« Add 10 Tracks », contenus justes, toast affiché). Confirmé sur
  l'appareil le 25/12 : ouverture et fermeture symétriques, avec les
  escaliers.

### Now Playing : la recherche s'arrête quand le quick screen ou Up next s'ouvre
- **Portée** : `apps/shell/shell.c` (`seek_cancel`, `qs_toggle`,
  `queue_show`).
- **Constat** : sur l'appareil, après un appui court sur SELECT, puis
  l'ouverture du quick screen, la molette faisait bouger à la fois la
  jauge de progression et celle de la luminosité.
- **Cause** : l'appui court lance la recherche dans la piste. Sur
  l'iPod, `seek_wheel` lit la position de la molette à chaque image
  tant que la recherche est ouverte, quoi qu'il y ait par-dessus. Le
  quick screen et Up next ne la fermaient pas : la molette les
  pilotait, et la recherche suivait aussi, puis s'appliquait au bout du
  délai d'inactivité.
- **Correction** : ouvrir le quick screen ou Up next annule la
  recherche, comme MENU : la lecture ne bouge pas.
- **Résultat** : au simulateur, recherche ouverte puis quick screen :
  le repère de recherche disparaît, la molette ne règle que Light, la
  lecture continue d'où elle était ; même chose en ouvrant Up next. Le
  simulateur n'a pas la position absolue de la molette : le double
  mouvement lui-même n'y existe pas. Confirmé sur l'appareil le 24/12 :
  seule la jauge Light bouge.

### Add Tracks : les coches des artistes, albums et genres disent vrai
- **Portée** : `apps/shell/shell.c` (`at_scan`, `at_cnt`, `row_check`,
  `at_add`, `at_drop`, `at_group`, `at_check`).
- **Constat** : un genre sélectionné laissait vides les coches de ses
  artistes et de ses albums ; des albums cochés depuis la liste Album
  ne remplissaient pas la coche de leur artiste.
- **Cause** : une ligne comptait les pistes cochées en passant par
  elle, pas celles qu'elle contient.
- **Correction** : la coche d'une ligne se lit dans la base : ses
  pistes, et combien sont cochées (`at_scan`). Le compte est gardé
  jusqu'au prochain changement de la sélection ; une ligne par image,
  les autres gardent leur coche entre-temps. Les compteurs par chemin
  (`at_path`, `at_totals`) disparaissent.
- **Résultat** : au simulateur, Album 05 coché depuis la liste Album :
  Artist 1 et son genre en partiel, Album 05 plein sous Artist 1 ;
  genre « Gen » sélectionné : ses artistes et ses albums pleins.
  Confirmé sur l'appareil le 24/12 : coches justes partout, fluide.

### Playlists : Add Tracks, sélection multiple, doublons écartés
- **Portée** : `apps/shell/shell.c` (`psel`, `addt`, `row_check`,
  `list_pick`, `pl_append`, `pick_open`, `grp_lift`/`grp_drop`,
  `addt_open`/`addt_close`, `menu_open`, `menu_act`, `qm_act`).
  Maquettes PL1 à PL14.
- **Constat** : une playlist vide ne s'ouvrait pas et ne se remplissait
  que depuis la bibliothèque, un élément à la fois ; Move et Remove
  n'agissaient que sur une piste ; Add to Playlist ajoutait une piste
  déjà présente ; rien dans Up next pour garder la piste écoutée.
- **Correction** :
  - une playlist vide s'ouvre sur une ligne « Add Tracks » ; le menu
    d'une playlist a « Add Tracks », et « Add to Playlist » qui verse
    ses pistes dans une autre ;
  - Add Tracks : la bibliothèque prend la place du navigateur, sous le
    titre « Add Tracks ». SELECT coche une piste ; le menu d'un album,
    d'un artiste ou d'un genre a « Select » (toutes ses pistes) ; celui
    d'une piste, « Select to Here » et « Select All ». Le compte est
    dans l'en-tête. « Add N Tracks » est dans chaque menu ; MENU à la
    racine demande « Add N Tracks » ou « Discard Selection » ;
  - pistes d'une playlist : « Select » ouvre la sélection, SELECT coche,
    MENU la quitte. Son menu : Select to Here, Select All, puis Move,
    Remove from Playlist (une confirmation, « Remove N Tracks »), Add
    to Playlist, puis Play Next et Queue. Move lève les pistes cochées
    en une seule ligne « N tracks », posée comme une piste ;
  - tout ajout à une playlist écarte les pistes qu'elle a déjà et le
    dit : « Added 12 tracks », « 2 were already there » ;
  - Up next : « Add to Playlist » dans le menu d'une piste de musique,
    le menu devient la liste des playlists.
- **Limites** : Up next ne propose pas New Playlist. Au plus 8192
  pistes cochées.
- **Résultat** : au simulateur, chaque parcours fait et les fichiers
  relus : playlist vide remplie, album entier, plage, sortie avec et
  sans ajout, doublons écartés, Remove de 2 pistes et de toutes, Move
  de 4 pistes et de 3199 sur 3200 (fichier intact), playlist versée
  dans une autre, ajout depuis Up next ; Move, Remove et Add to
  Playlist d'une seule piste inchangés. Confirmé sur l'appareil le
  24/12.
- **Suite, coches des artistes, albums et genres** : sur l'appareil, la
  coche d'un artiste restait partielle avec tous ses albums cochés un
  par un, et « Select » sur un artiste laissait vides celles de ses
  albums. Deux corrections par compteurs gardés le long du chemin
  parcouru, confirmées sur l'appareil le 24/12, ont été remplacées par
  la lecture dans la base de l'entrée « Add Tracks : les coches des
  artistes, albums et genres disent vrai ».

### Podcasts : In Progress en pile de pochettes, et dans le titre
- **Portée** : `apps/shell/shell.c` (`load_shows`, `ip_row`, `ip_list`,
  `lead_w`, `subtitled`, `title_of`, `sub_label_at`, `stack_nodes`,
  `draw_stack_back`/`draw_stack_front`).
- **Constat** : la ligne In Progress montrait la pochette d'une seule
  émission, comme une émission ; ouverte, sa page reprenait « In
  Progress » en en-tête et le titre « Podcasts » sortait de l'écran.
- **Correction** :
  - la ligne porte une pile comme une playlist : les pochettes des deux
    épisodes écoutés en dernier (celles des deux premières lignes de sa
    liste, propres à l'épisode sur celle de l'émission) ; à l'entrée et
    au retour, elles volent entre la pile et ces lignes ;
  - la page est titrée comme une catégorie des réglages : « Podcasts »
    recule de 48 px et s'atténue, « In Progress » monte de sa ligne dans
    le titre ; l'en-tête ne garde que le compte. La ligne garde sa pile
    et son compte pendant l'envol de son libellé ;
  - le calcul de Settings est mis en commun (`sub_label_at`, `sub_pre`),
    sans changer son rendu ;
  - sous un menu contextuel, le titre sort de toute sa largeur
    (`title_x`) : à -240 px, la fin de « Podcasts In Progress » restait
    à l'écran et heurtait l'en-tête du menu.
- **Résultat** : au simulateur (transitions ralenties 12× pour les
  vérifier), pile, vol des pochettes, titre et retour sont en place ;
  Settings › Sound inchangé. Confirmé sur l'appareil le 24/12 : pile,
  titre, et titre sorti de l'écran sous le menu contextuel.

### Podcasts : un séparateur sous In Progress
- **Portée** : `apps/shell/shell.c` (`pq_gap`).
- **Constat** : dans Podcasts, la ligne In Progress se collait à la liste
  des émissions, alors que Music › Recent sépare la file précédente des
  albums.
- **Correction** : `pq_gap` donne aussi l'écart de 16 px et sa règle à
  la ligne 0 des émissions quand c'est In Progress (`sort < 0`) ; la
  hauteur de ligne, le placement et le tracé suivent déjà cette fonction.
- **Résultat** : au simulateur, la règle apparaît sous In Progress,
  sélectionnée ou non, et défile avec la liste. Confirmé sur l'appareil
  le 23/12 : identique au séparateur de Recent.

### Les chaînes de genres multiples se séparent en genres distincts
- **Portée** : `apps/shell/shell.c` (`genre_atom`, `genre_same`,
  `genres_merge`, `add_filters`, `cat_filters`),
  `lib/rbcodec/metadata/metadata_common.c` (`parse_tag`),
  `lib/rbcodec/metadata/id3tags.c` (`parsegenre`).
- **Constat** : une piste taguée « Pop, Electro, Ballad » formait un
  genre à part entière dans Music › Genre (145 entrées dont 53
  combinées sur l'appareil), au lieu de se ranger dans Pop, Electro et
  Ballad. Un FLAC à plusieurs champs `GENRE=` ne gardait que le premier.
- **Cause** : la base n'a qu'un `tag_genre` par piste, la liste des
  genres affichait ces chaînes telles quelles, et les lecteurs de tags
  jettent les valeurs au-delà de la première.
- **Correction** :
  - la liste Genre découpe chaque chaîne sur « , », « ; », « / » et
    « - » entouré d'espaces (« Dance-pop » ne bouge pas), fusionne les
    variantes d'orthographe (casse, espaces, traits d'union : Hip Hop /
    Hip-Hop, Synth-pop / Synthpop) et garde l'orthographe la plus
    fréquente ;
  - les pistes d'un genre sont l'union des chaînes brutes qui le
    contiennent : une `clause_oneof` du cœur remplace le filtre par
    seek (gardé quand une seule chaîne porte le genre) ; le même chemin
    sert l'entrée dans le genre, Play Next / Queue et Add to Playlist ;
  - les lecteurs de tags joignent plusieurs genres avec « ; » : champs
    Vorbis répétés (FLAC, Ogg, Opus) et éléments APE via `parse_tag`,
    liste de la frame TCON en ID3v2.4 ; Track Info montre la chaîne
    jointe entière ;
  - limite : les fichiers déjà en base gardent leur premier genre seul
    tant qu'ils ne sont pas re-scannés (fichier modifié ou base
    refaite).
- **Résultat** : au simulateur, « Pop, Electro, Ballad », « Electro/Pop »,
  « Jpop - New Age », un FLAC à deux `GENRE=` et un MP3 ID3v2.4 à trois
  genres donnent une liste de genres simples ; Electro réunit ses trois
  pistes venues de trois chaînes différentes, Dance-pop reste entier,
  Synth-pop et Synthpop ne font qu'un. Confirmé sur l'appareil le
  23/12 : liste des genres propre, l'entrée dans un genre fusionné
  reste rapide.

### Les pochettes PNG s'affichent, les JPEG progressifs sont nets en grand
- **Portée** : nouveau `apps/recorder/png_load.c` (`clip_png_fd`,
  `read_png_file`), `apps/SOURCES`, `apps/shell/shell.c` (`art_decode`,
  `art_embeds`, `art_png_file`, `none_sig`, `ART_SCRATCH`, `HX_MAGIC`).
- **Constat** : un album ou une émission dont la pochette est un PNG
  restait sans pochette, qu'elle soit intégrée ou en fichier (25 albums
  de la collection, Welcome to Night Vale). Les JPEG progressifs
  s'affichaient (le cœur les lit), mais flous sur l'accueil.
- **Cause** : Rockbox ne décode pas le PNG en dehors de la visionneuse
  d'images, qui charge l'image entière en mémoire. Un JPEG progressif
  est lu au 1/4 quand ses coefficients tiennent à côté de l'image de
  sortie, sinon au 1/8 : les 256 Ko de travail du shell ne les tenaient
  plus pour la pochette de 240 px au-delà d'environ 860 px de côté, et
  une image de 1 000 à 1 900 px y était agrandie depuis 125 à 240 px.
- **Correction** :
  - un décodeur PNG en flux : l'inflateur du cœur (`inflate.c`) donne
    les lignes une à une, chacune est défiltrée puis moyennée par zones
    dans l'image de sortie, qui ne garde que quelques lignes. Tous les
    types de couleur et toutes les profondeurs, palette et transparence
    (posée sur la couleur de fond) ; une image entrelacée est lue de sa
    dernière passe seule, une ligne sur deux en pleine largeur. Sources :
    fichier, image intégrée en ID3 (avec désynchronisation), FLAC, MP4,
    et Ogg/Opus en base64 sur plusieurs pages ;
  - le shell prend le PNG intégré, puis `cover.png` / `folder.png` à
    côté de la piste quand la recherche du cœur ne trouve rien (le PNG
    n'est pas ajouté à cette recherche, que le WPS utilise aussi sans
    savoir le décoder). Un fichier se reconnaît à sa signature : un PNG
    nommé `.jpg` passe aussi ;
  - les réponses « pas de pochette » gardées d'une session à l'autre
    (émissions, épisodes) sont refaites une fois (`NONE_SALT`) ;
  - `ART_SCRATCH` passe de 256 à 640 Ko : le 1/4 tient jusqu'à la limite
    du cœur (1 600 px). Le cache des pochettes de 240 px change d'en-tête
    (`HX_MAGIC`) et se remplit à nouveau, au calme, comme au premier
    démarrage.
- **Résultat** : au simulateur, 16 albums de test montrent leur pochette :
  PNG en fichier (800 px, 3 000 px, 100 px agrandi, palette, gris
  16 bits, RGBA 16 bits avec transparence, entrelacé, nommé `.jpg`),
  intégré en MP3, FLAC, M4A et Opus (90 Ko de base64 sur deux pages),
  JPEG progressif en fichier et intégré. Sur l'accueil, un JPEG progressif
  de 1 000 px a des contours deux fois plus nets (écart type du
  laplacien de 0,011 à 0,020). Confirmé sur l'appareil le 23/12 :
  pochettes PNG (albums et Welcome to Night Vale) et JPEG progressifs
  nets ; le journal montre 41 décodages (3,0 s au plus, un gros PNG),
  le cache de 240 px refait à 419 albums sur 501, sans plantage.

### Les pochettes des albums d'un artiste sont chargées d'avance
- **Portée** : `apps/shell/shell.c` (`art_job`, `BIG_SLOTS`,
  `ALBUM_AHEAD`, `SHELL_MEM`).
- **Constat** : dans Music › Artist › [artiste], la grande pochette d'un
  album survolé apparaît après coup : case vide le temps de la lire.
- **Cause** : la RAM ne gardait que 4 pochettes de 140 px (deux à
  l'écran, celle en lecture, une de réserve) ; chaque album survolé
  attendait sa lecture dans le cache disque, ou son décodage.
- **Correction** : 24 places de plus (940 Ko pris sur le tampon audio).
  Dans la liste des albums d'un artiste, le chargeur y met les pochettes
  des 24 albums les plus proches de la sélection, la plus proche
  d'abord, avant les vignettes d'avance ; un album pas encore décodé
  attend, comme ailleurs, que la molette soit calme.
- **Résultat** : au simulateur, la liste d'un artiste s'affiche et se
  parcourt normalement (le simulateur lit son cache trop vite pour
  montrer la différence). Confirmé sur l'appareil le 23/12 : les
  pochettes s'affichent tout de suite.

### Une mise à jour de la base coupée en route ne la bloque plus
- **Portée** : `apps/tagcache.c` (`commit`, `tagcache_commit_postpone`,
  `commit_was_cut`, `rebuild_db`, `tagcache_thread`), `apps/playback.c`
  (`audio_reset_buffer`), `apps/playlist.c` (commentaire),
  `apps/shell/widgets.c` (`load_fonts`), `apps/shell/shell.c` (boucle).
- **Constat** (23/12, après ajout de 24 épisodes de Welcome to Night
  Vale) : « Database not ready » partout, Music, Podcasts et Audiobooks
  vides, et « Fonts missing: UI font », à chaque démarrage. Journal :
  `commit failed, buffer 55712 KB`, base marquée dirty, `database_tmp.tcd`
  toujours là.
- **Cause** : le commit du 23/12 15:24 a été interrompu après avoir
  réécrit cinq des fichiers d'index (titres et noms de fichier y comptent
  déjà 4 462 entrées, contre 4 438 dans la base). Le report d'un commit
  (`tagcache_commit_postpone`, demandé par un départ de lecture, `9f40eed`)
  agissait aussi pendant l'écriture. Au démarrage suivant, le même
  commit repart sur ces fichiers et ajoute une seconde fois les 24
  entrées : débordement de la table du tri (« temp buf error … 4463 /
  4462 », reproduit au simulateur sur une copie de la base de l'iPod),
  échec, et ainsi à chaque démarrage. Ce commit de démarrage prend toute
  la mémoire libre au moment où le shell charge ses polices : d'où la
  police système.
- **Correction** :
  - un commit qui a commencé à écrire les index ne se reporte plus ; un
    départ de lecture attend sa fin au lieu d'abandonner au bout de 5 s ;
  - une base trouvée dirty au démarrage (commit ou construction coupés,
    par exemple par une coupure d'alimentation) n'est plus recommitée :
    elle est reconstruite, après export de ses statistiques (lectures,
    notes, positions) dans le changelog, réimporté ensuite ;
  - le shell retente le chargement de ses polices toutes les 5 s tant
    qu'il en manque.
- **Résultat** : au simulateur, sur la copie de la base de l'iPod : 127
  lignes de statistiques exportées puis réimportées, base reconstruite
  et prête, plus de fichier temporaire. Confirmé sur l'appareil le
  23/12 : base reconstruite, polices revenues.

### Up next : chaque épisode avec sa propre pochette
- **Portée** : `apps/shell/shell.c` (`list_thumb`, `pltrack_hit`,
  remplissage des lignes de `K_QUEUE`).
- **Constat** : dans Up next, tous les épisodes d'une émission montraient
  la même pochette, même ceux qui en ont une à eux (Welcome to Night
  Vale).
- **Cause** : les lignes d'Up next sont clées par album, comme des
  pistes de musique, et cherchées selon le réglage des pochettes : le
  premier épisode décodé remplissait la place de toute l'émission.
- **Correction** : un épisode d'Up next se dessine comme dans « In
  Progress » : sa pochette intégrée sous sa propre clé (`ep_key`,
  `AH_EPISODE`), posée sur celle de l'émission, clée comme la liste des
  émissions la clé (`ep_show`) et cherchée d'abord dans le dossier.
  Limité à Up next : une playlist garde ses clés d'album.
- **Résultat** : au simulateur, « Night Test » : n1 et n2 montrent leurs
  pochettes intégrées (A, B), n3 et nl1, qui n'en ont pas, le
  `cover.jpg` du dossier (S). Confirmé sur l'appareil le 23/12.

### Le quickscreen se ferme sans à-coups après Audio Effects
- **Portée** : `apps/pcmbuf.c` (`pcmbuf_set_low_latency`,
  `pcmbuf_request_buffer`).
- **Constat** : après la page Audio Effects, revenir puis fermer le
  quickscreen : le panneau descend par à-coups. Sans passer par les
  effets, la fermeture est fluide.
- **Cause** (déduite du code, le simulateur ne la montre pas) : la page
  des effets met le tampon PCM en faible latence (un quart de seconde)
  pour qu'un réglage s'entende tout de suite. En la quittant, le tampon
  plein se mesure de nouveau sur toute sa taille : un quart de seconde
  s'y lit comme presque vide, et `boost_codec_thread` place le codec à
  sa priorité maximale, au-dessus de l'interface, le temps de décoder
  plusieurs secondes d'audio. Les images de la fermeture passent après.
- **Correction** : à la sortie de la faible latence, le remplissage se
  mesure encore sur le quart de seconde tant que le tampon n'a pas
  atteint 70 % ; le codec ne monte en priorité que s'il retombe sous ce
  quart de seconde, comme en faible latence.
- **Résultat** : confirmé sur l'appareil le 23/12 : fermeture fluide,
  aucune coupure audio.

### Podcasts : Mark All Played / Unplayed ; vignettes des pistes d'un genre
- **Portée** : `apps/shell/shell.c` (`menu_on`, `menu_open`, `menu_act`,
  `show_mark`, `thumbs_in`, `list_thumb`, `load_tags`).
- **Constat** : une émission n'avait pas de menu, il fallait marquer ses
  épisodes un par un. Les pistes d'un genre étaient les seules lignes de
  piste sans vignette.
- **Cause** : `K_SHOWS` absent de `menu_on` ; `thumbs_in` ignorait
  `K_TRACKS` et `load_tags` ne clé pas la pochette des pistes.
- **Correction** : menu d'une émission (sauf « In Progress ») avec Mark
  All Played et Mark All Unplayed, chacun confirmé ; `show_mark` parcourt
  les épisodes de l'émission comme `book_mark` ceux d'un livre (marques
  de session, écriture en base, épisode en cours compris). `EP_MARKS`
  passe de 64 à 512 pour couvrir une émission entière. Les pistes d'un
  genre clés comme celles d'une playlist (`album_key` album + artiste de
  l'album) et précédées de leur vignette.
- **Résultat** : au simulateur, « Night Test » (4 épisodes) passe à
  « 4 unplayed » puis « 4 episodes », épisodes « Played » ; la piste du
  genre « Audiobook » montre sa pochette. Appareil : à confirmer.

### Une piste jouée depuis une playlist est reconnue par la base
- **Portée** : `apps/tagcache.c` (`tc_path_rel`, `tc_path_hash`,
  `find_entry_ram`).
- **Constat** : au journal du 23/12, chaque piste lancée depuis une
  playlist est comptée « not in it » par la recherche par chemin (4 sur
  7).
- **Cause** : la base nomme ses fichiers avec leur volume
  (`/<HDD0>/Music/…`), une playlist sans (`/Music/…`), et les chemins
  étaient comparés entiers. Lu dans le code : le cœur fait cette
  recherche au début de chaque piste (`tagtree_buffer_event`) et
  abandonne si elle échoue ; ces pistes n'avaient donc ni compteur
  d'écoutes, ni date de dernière écoute, ni position de reprise (défaut
  d'origine de Rockbox sur les cibles à volumes).
- **Correction** : l'empreinte et la comparaison portent sur le chemin
  après son volume, et sur le numéro du volume ; un chemin sans volume
  désigne le premier.
- **Résultat** : simulateur (sans volumes, non-régression seulement) :
  lancement depuis une playlist trouvé dans la copie. Mesuré sur
  l'appareil le 23/12, pistes lancées depuis une playlist : `3 on the
  RAM copy, 0 not in it` (4 absentes sur 7 avant).

### Un fichier absent de la copie RAM n'est plus cherché sur le disque
- **Portée** : `apps/tagcache.c` (`find_index`), `apps/tagcache.h`
  (`find_none`), `apps/shell/shell.c` (journal).
- **Constat** : SELECT sur une piste de playlist, disque éteint : appui
  gelé 509 ms avant l'ouverture de Now Playing (journal du 23/12), et 2
  recherches par chemin « sur disque » dans la session.
- **Cause** : la base nomme les fichiers `/<HDD0>/Music/…`, une playlist
  `/Music/…`. La recherche d'un fichier par son chemin (`find_index`) ne
  le trouvait pas dans la copie RAM et retombait sur la lecture du tag
  des chemins sur le disque, 403 Ko, pour ne rien y trouver non plus :
  la copie tient les mêmes chemins. Le lancement fait cette recherche
  dans l'appui pour afficher la piste (`pend_set`) ; le cœur la fait à
  chaque piste de playlist jouée.
- **Correction** : copie RAM chargée, elle fait foi : un chemin qu'elle
  n'a pas n'est pas cherché sur le disque. Le lancement montre alors ce
  que la ligne affiche. Journal : `files looked up by path` compte les
  chemins absents de la copie.
- **Résultat** : simulateur compilé, lancement d'une piste de playlist
  trouvé dans la copie (les chemins y ont la même forme). Mesuré sur
  l'appareil le 23/12 : `2 on the RAM copy, 2 not in it, 0 by reading
  the filename tag on disk` ; l'appui sur une piste de playlist n'est
  plus au journal des gels, sa passe de lancement (485 ms) tombe Now
  Playing ouvert.

### L'appui qui ouvre une playlist n'est plus un gel
- **Portée** : `apps/shell/playlists.c`, `apps/shell/playlists.h`.
- **92,1 ms** pour 3 017 titres, contre 412 au départ de la séance :
  sous le seuil des 100 ms, donc plus un gel du tout.
- **Les chronomètres fins retirés** : la ligne du journal reprend sa
  forme courte (`file`, puis les rangées visibles nommées). Trois
  `NOW_US()` par piste, c'était 9 000 appels dans la mesure même d'un
  appui qu'on cherchait à alléger ; ils ont fait leur travail, qui
  était de désigner le poste à déplacer — ils ne restent pas.

### Un chemin propre va dans l'arène sans passer par un tampon
- **Portée** : `apps/shell/playlists.c`, `apps/shell/playlists.h`.
- **Où en est l'appui** : 412 → **100,9 ms** (`file 97,9` :
  `lines 44,2, paths 26,4, names 0,0`). La passe d'une seule lecture
  des lignes a rendu la moitié de `paths`.
- **Ce qui restait** : un chemin était écrit dans un tampon, puis
  recopié dans l'arène où il est gardé — deux copies pour une ligne.
  La question « est-ce déjà un chemin depuis la racine ? » sort de
  `pl_resolve` (`pl_plain`) ; quand la réponse est oui, `pl_keep`
  range la ligne dans l'arène directement. Une copie au lieu de deux.
- **Les chemins tordus gardent les deux** : ils doivent être démontés
  quelque part, et ce n'est pas eux qui font le nombre.

### Un chemin déjà propre se copie, il ne se démonte pas
- **Portée** : `apps/shell/playlists.c` (`pl_resolve`).
- **Où en est l'appui** : `file 125,4 ms` (`lines 46,0, paths 52,1,
  names 0,0`). Les noms ont quitté l'appui comme prévu ; la résolution
  des chemins est devenue le poste le plus cher.
- **Ce qu'elle faisait** : quatre passes sur chaque ligne — mesurer,
  élaguer les blancs, retourner les antislashs, recopier dans un
  tampon, puis remonter le chemin pas à pas pour replier « . » et
  « .. ». Or presque toute ligne de presque toute playlist est déjà un
  chemin depuis la racine, sans pas vide ni « .. » : une seule passe
  pose maintenant les deux questions, et dans ce cas tout le travail
  est **une copie**. Les chemins tordus gardent l'ancien trajet.
- **Vérifié** : les 71 cas couvrent les deux routes (antislash, lettre
  de lecteur, `..` au-delà de la racine, blancs en fin, `//`).

### Ouvrir une playlist : ce qui se voit d'abord, le reste par tranches
- **Portée** : `apps/shell/playlists.c`, `apps/shell/playlists.h`,
  `apps/shell/rows.c`.
- **Mesuré sur l'appareil, pas déduit** : le journal découpe désormais
  la part « fichier » en trois — `lines 76,9, paths 52,1, names 71,7`
  pour 3 017 titres. Une extrapolation depuis le banc PC avait prévu
  un gain de 70 ms sur la découpe en lignes : l'appareil n'en a rendu
  que 2. Le PP5022 a 8 Ko de cache pour un tampon de 16 Ko, 3 017
  `struct item` et autant de chaînes ; le coût est l'accès mémoire,
  que le PC ne montre pas. Les proportions du banc ne valent rien ici.
- **Ce que l'appui ne fait plus** : embellir le nom de chaque piste
  (`pl_pretty` : extension ôtée, numéro de piste ôté, tirets bas en
  espaces) et hacher son dossier (`dir_key`, pour la pochette
  partagée). Une rangée reçoit le nom de son fichier — un pointeur
  dans le chemin déjà stocké, sans copie — et la passe par tranches
  l'habille, les rangées à l'écran d'abord.
- **Une rangée atteinte avant sa tranche s'habille en étant dessinée**
  (`rows.c`), ce qui coûte douze appels par image au pire : on ne peut
  pas voir une rangée sans nom propre, même en dévalant la liste.
- **Attendu** : ~70 ms de moins dans l'appui. À confirmer sur
  l'appareil.

### Ce que l'appui ne fait plus : hacher trois mille chemins, lire octet par octet
- **Portée** : `apps/shell/playlists.c`, `apps/shell/playlists.h`,
  `tools/ipod6g/tests/fake.c`.
- **D'où vient ce qui restait** : une fois la base sortie de l'appui,
  le journal donnait `file 191,5 ms` pour 3 017 titres. Profilé sur
  l'ordinateur avec le harnais (les proportions valent, pas les ms) :
  la découpe en lignes, la résolution des chemins, le nom de secours,
  et **le hachage des 3 017 chemins**, qui ne sert qu'à la passe de
  nommage.
- **Le hachage part avec la passe qu'il sert** : `plf` le fait par
  tranches d'une image, comme il balaie par tranches, et se sert des
  rangées elles-mêmes plutôt que d'une table remplie au chargement.
  Les titres à l'écran, eux, sont déjà posés un par un. ~40 ms de
  moins dans l'appui.
- **La découpe en lignes marche par mots** (`memchr`) là où elle
  marchait octet par octet : 830 → 265 µs sur 181 Ko au banc. Un bloc
  sans `\n` n'est cherché qu'une fois et non à chaque ligne, sans quoi
  un fichier écrit avec `\r` seul se lirait en temps carré.

### Ouvrir une playlist : la base quitte l'appui, la liste ne s'efface plus
- **Portée** : `apps/shell/playlists.c`, `apps/shell/playlists.h`,
  `apps/shell/shell.c`, `apps/shell/shell_internal.h`,
  `apps/shell/art.c`, `apps/plugin.c`, `apps/plugin.h`,
  `tools/ipod6g/tests/fake.c`.
- **Mesuré d'abord, découpé dans le journal** (ligne `playlist
  opened`) : sur les 348 ms qu'un appui payait, **190 pour le fichier**
  (3 017 titres, 220 Ko) et **158 pour la base**, elle-même en deux —
  103 ms à parcourir ses 4 308 entrées, 55 à nommer 3 017 rangées.
- **L'écran en montre douze.** Les rangées en vue sont donc nommées
  une par une (`tagcache_find_index`, qui marche sur les hachages de
  la copie RAM) et la passe qui nomme le reste part par tranches d'une
  image — ce mécanisme existait déjà pour la base restée sur le
  disque, il sert maintenant toujours. `tagcache_find_index` est
  ajouté à la table de l'API (version 294 → 295).
- **Résultat sur l'appareil : 348 → 200,5 ms**, dont 2,5 ms de
  nommage. Le reste est le fichier, et seulement 17 ms de disque
  là-dedans.
- **La seconde de liste vide**, vue à l'usage et visible au relevé
  (`deferred=1`) : une liste chargée pendant un commit de base
  attendait, vide, que la copie RAM revienne. Les rangées d'une
  playlist sont les lignes de son fichier — la base n'a son mot à dire
  que sur les titres, et ils arrivent désormais par tranches. Elle
  s'affiche donc tout de suite et réclame ses titres quand la copie
  revient (`pl_name_late`), sans se relire ni bouger sa sélection.

### Une playlist se lit par blocs, plus secteur par secteur
- **Portée** : `apps/shell/playlists.c`, `apps/shell/playlists.h`,
  `apps/shell/shell.c`, `tools/ipod6g/tests/{fake.c,fake.h,t_playlists.c}`.
- **Le gel** : ouvrir une playlist gelait l'appui **412 ms** (relevé du
  28/12, `handle 412.4` = `playlist tracks 412.2`) ; la liste des
  playlists, 135 ms. C'était le dernier gel d'appui du journal.
- **La cause, lue puis chiffrée** : les trois lecteurs de playlists
  (`pl_line`, `pl_scan`, `pl_copy`) lisaient par **512 octets**, soit
  un secteur, soit **une commande disque** — et le journal du même
  relevé dit ce qu'une commande coûte : *drive commands: 12 961, 1.6 ms
  each on average*. La playlist en cause fait 3 017 titres, quelque
  200 Ko : 390 commandes, 410 ms. Les chiffres se recoupent.
- **La correction** : un seul tampon de 16 Ko, partagé par les
  lecteurs, aligné pour le DMA. `readwrite()` du cœur
  (`firmware/common/file.c`) écrit les secteurs entiers directement
  dans le tampon fourni : une commande en porte trente-deux au lieu
  d'une. Attendu, à confirmer sur l'appareil : 412 → une vingtaine de
  ms, 135 → une dizaine.
- **Ce que le tampon partagé suppose** : le thread de l'interface est
  seul à lire, et jamais deux fichiers à la fois. Vérifié site par
  site (`pl_order` finit avant que `pl_rows` n'ouvre le sien,
  `pl_scan` avant que `pl_copy` ne commence) et écrit au-dessus du
  tampon. Les six `struct plreader` redeviennent des variables de
  pile : seul leur tampon les forçait à être statiques.
- **Deux cas de test tiennent le gain** : une playlist de 2 000 titres
  comptée, puis lue ligne à ligne, demande moins d'une lecture par
  8 Ko. Les deux virent au rouge quand le bloc revient à 512 octets
  (essayé). C'est la seule mesure que l'ordinateur peut rendre : le
  nombre de lectures, pas leur prix.

### Les playlists se testent sur l'ordinateur
- **Portée** : outillage et mesure. `tools/ipod6g/tests/run.sh`,
  `tools/ipod6g/tests/fake.c`, `tools/ipod6g/tests/fake.h`,
  `tools/ipod6g/tests/hostfs.c`, `tools/ipod6g/tests/t_playlists.c`
  (nouveaux), `apps/shell/playlists.h`, `apps/shell/playlists.c`,
  `AGENTS.md`, `tools/ipod6g/ARCHITECTURE.md` — §9.8 du BACKLOG, la
  dernière tâche du plan d'audit.
- **Pourquoi les playlists d'abord** : une erreur y perd ou abîme ce
  que l'utilisateur a fait lui-même, et rien n'en rendait compte. Les
  scénarios jugent des pixels, les budgets jugent un relevé
  d'appareil ; le contenu d'un fichier réécrit n'était jugé par
  personne.
- **Le harnais compile le vrai source**, pas une copie : les drapeaux
  sont lus du build simulateur (donc jamais écrits deux fois),
  `fake.c` pose sous le fichier une table `rb` faite des appels de
  l'ordinateur et tient lieu des symboles du shell que le test
  n'exerce pas. Les fichiers sont de vrais fichiers, dans un dossier
  que le test possède : le code cherche, réécrit et renomme, et c'est
  là qu'un défaut perd une playlist.
- **`hostfs.c`** existe pour une raison précise : un build simulateur
  renomme `open`, `read` et les autres en `sim_*`, et un fichier qui
  porte ce renommage ne peut pas y répondre — son corps serait
  renommé avec sa tête. Ce fichier-là n'inclut aucun en-tête Rockbox.
- **69 cas**, sur ce qui peut faire perdre une playlist : une ligne
  lue comme un chemin (relatif, absolu, antislash, lettre de lecteur,
  `.` et `..`, blancs en fin), le comptage et le placement des pistes
  (`#EXTINF` attaché à la sienne, BOM, CRLF, dernière ligne sans
  saut), la copie d'octets, la réécriture (une piste retirée avec son
  `#EXTINF`, l'ordre des rangées suivi, les rangées cochées, le refus
  quand le fichier a changé, ce qui suit la dernière piste gardé,
  aucun fichier temporaire laissé), le nom affiché d'une piste, les
  noms de fichier acceptés, les ajouts et leurs doublons.
- **Les huit mutations essayées sont toutes vues** (le saut manquant
  non ajouté, `..` non remonté, `#EXTINF` détaché, la fin du fichier
  non copiée, l'ordre des rangées ignoré, les doublons non vus, le
  nom en point accepté, les séparateurs acceptés) : de 1 à 9 cas
  rouges chacune. Un test que personne n'a vu échouer ne prouve rien.
- **Un comportement écrit noir sur blanc** plutôt que corrigé : la
  même piste deux fois dans un même lot entre deux fois, parce que la
  passe qui cherche les doublons lit le fichier une seule fois, avant
  d'écrire. Ajouter un album, un artiste ou un genre ne peut pas le
  produire — la base liste une piste une fois — donc le cas est
  consigné pour qu'un changement soit une décision, pas une surprise.
- **`playlists.h` déclare enfin le groupe de la réécriture** :
  `pl_scan`, `pl_copy`, `pl_rewrite`, `DROP_SEL`, `pl_name_ok`,
  `pl_trim`, `pl_exists` étaient publics sans être annoncés. Les
  commentaires qui les décrivent sont passés du `.c` à l'en-tête, là
  où on les cherche.

### Deux départs qui n'ont pas le même prix cessent d'être une clé
- **Portée** : mesure. `apps/shell/shell.c`, `apps/shell/stats.c`,
  `apps/shell/stats.h`, `tools/ipod6g/budgets.conf`,
  `tools/ipod6g/verdict.sh`, `tools/ipod6g/ARCHITECTURE.md`,
  `tools/ipod6g/DECISIONS.md`.
- **Le défaut.** `sound_max_ms` et `launch_max_ms` relevaient sous un
  seul plafond deux choses incomparables : démarrer depuis le
  silence, et démarrer **par-dessus une piste qui joue** — où le cœur
  vide son tampon de 49 Mo avant de recharger. Le jalon de G6 a
  affiché « 650 → 1400 » entre deux relevés, ce qui ressemblait à une
  régression ; c'était un protocole plus complet, quatre départs du
  second genre contre un du premier. Une clé qui ne sait pas dire
  cela ment.
- **Le journal garde les deux maxima séparément.** `snd_max_ms` et
  `launch_max_ms` deviennent des tableaux de deux, indexés par
  `SND_SILENCE` / `SND_OVER`. Le détail de chaque départ portait déjà
  la distinction (« from silence » / « over a track ») : seuls les
  maxima la perdaient.
- **La ligne passe en `budget v2:`**, avec `sound_silence_max_ms`,
  `sound_over_max_ms`, `launch_silence_max_ms` et
  `launch_over_max_ms` à la place des deux anciennes clés. Les
  paragraphes `sound:` et `launch:` disent de même « max N ms from
  silence, N ms over a track ».
- **`verdict.sh` refuse un relevé v1** plutôt que de le juger sur des
  clés absentes : il reconnaît l'ancienne ligne et dit pourquoi elle
  ne vaut plus, au lieu d'un `MISS` obscur.
- **Les plafonds** viennent des relevés de G1, G5 et G6 : silence
  630–900 → **1000**, par-dessus une piste 1060–1400 → **1600** ;
  pour la passe du lancement, 264–500 → **600** et 475–516 → **700**.
  Le total des deux n'est pas plus permissif que l'ancien 1500 : il
  est juste réparti là où chaque cas vit.
- **Vérifié bout en bout au simulateur** : un scénario qui lance une
  piste depuis le silence, puis une seconde par-dessus la première,
  remplit les quatre clés indépendamment (`silence 260 / over 400`,
  `21 / 371`). Les quatre sorties de `verdict.sh` sont exercées :
  dans les budgets (0), deux dépassements (1), relevé v1 (2), aucune
  ligne (2).

### Le noyau dans ses fichiers (vague G6, fin du découpage)
- **Portée** : interface. `apps/shell/scene.c`, `apps/shell/scene.h`,
  `apps/shell/input.c`, `apps/shell/input.h`, `apps/shell/home.c`,
  `apps/shell/home.h`, `apps/shell/shows.c`, `apps/shell/shows.h`,
  `apps/shell/langs.c`, `apps/shell/langs.h` (nouveaux),
  `apps/shell/shell.c`, `apps/shell/shell_internal.h`, `apps/SOURCES`
  — dernier groupe du découpage (BACKLOG §9.7).
- **`scene.c` (1 307 lignes)** : le graphe de scène et l'image. Un
  écran est une liste de nœuds à identité stable ; une transition
  apparie les nœuds de la scène capturée et ceux de la scène présente,
  et chaque image interpole entre les deux. Le modèle (`struct node`,
  `enum nkind`, `NID`/`NKIND`, `SCENE_MAX`) monte dans `scene.h`, d'où
  `shell.c` le lit encore pour le journal et les quelques scènes qu'il
  capture.
- **`input.c` (2 033 lignes)** : ce que fait un bouton. `handle()`
  offre chaque appui à une précédence — clavier, rangée soulevée, vue
  pleine, écran rapide, Now Playing et ses parties, accueil, curseur
  d'un panneau, puis la liste. Avec lui déménagent les menus qu'un
  appui long ouvre, le magasin d'Add Tracks et la file précédente.
- **`home.c` (294 lignes)** : l'accueil tel qu'il se dessine — son
  menu de sections et le panneau à côté.
- **`shows.c` (328 lignes)** : les podcasts et les livres — quel
  épisode est lu, où en est un livre, et les deux panneaux d'accueil
  qui le disent. Ce découpage-là n'était pas au plan : il évitait
  d'exporter une trentaine de symboles vers `input.c`.
- **`langs.c` (127 lignes)** : l'écran des langues, repoussé depuis
  G1 parce qu'il dépendait de la navigation. G4 et G6 ayant déplacé
  celle-ci, il sort sans rien hisser de neuf.
- **L'`enum focus` n'est pas né.** Le plan le prévoyait ici ; la
  relecture de `handle()` confirme le constat de P2 : la cascade est
  une chaîne d'**offres**, chaque palier pouvant décliner et laisser
  tomber l'appui plus bas. Un `focus_top()` statique n'aurait eu
  aucun consommateur exactement équivalent — il aurait fallu
  réécrire la logique, pas la déplacer. Le commentaire de précédence
  de `shell_internal.h` reste la seule description, et elle est
  juste.
- **Un bavard corrigé** : les fichiers créés en G5 portaient, sous
  leur licence, le paragraphe de documentation de `playlists.c`,
  copié avec l'en-tête. Supprimé partout.
- **`run()` et le lancement restent dans `shell.c`**, comme prévu,
  avec les points d'entrée, le démarrage, l'USB et les splashes du
  cœur.
- **Résultat** : `shell.c` passe de 7 247 à 3 299 lignes — **moins de
  18 % des 18 158 du départ**, en 25 modules. Builds simulateur et
  iPod sans `error` ni `warning:`, 23/24 scénarios — seul écart
  `about/01-about`, l'instabilité connue.

### Le dessin dans ses fichiers (vague G5)
- **Portée** : interface. `apps/shell/queue.c`, `apps/shell/queue.h`,
  `apps/shell/rows.c`, `apps/shell/rows.h`, `apps/shell/chrome.c`,
  `apps/shell/chrome.h`, `apps/shell/npdraw.c`, `apps/shell/npdraw.h`
  (nouveaux), `apps/shell/shell.c`, `apps/shell/shell_internal.h`,
  `apps/SOURCES` — groupe G5 du découpage (BACKLOG §9.7).
- **`queue.c` (148 lignes)** : Up next. La playlist que le cœur joue,
  nommée par blocs de 32 au fil du défilement, ou les chapitres d'un
  livre qui en tiennent lieu pendant sa lecture.
- **`rows.c` (918 lignes)** : une rangée et la liste qui les empile.
  Ce que partagent une rangée de panneau, de menu et de liste — leur
  texte, leur vignette, leurs marques de sélection et d'état — et
  `draw_column`, avec le décalage qui fait entrer une liste.
- **`chrome.c` (274 lignes)** : ce qui encadre les listes sans posséder
  d'écran — la barre d'état, le titre et l'en-tête, la barre que le
  travail de la base y pose, et les toasts du bas de l'écran.
- **`npdraw.c` (518 lignes)** : Now Playing — sa pochette, ses mots, sa
  progression, ses pastilles — Up next par-dessus, et l'écran rapide.
  Le fondu du rétroéclairage y descend aussi : le premier bouton de
  l'écran rapide est celui qui le règle.
- **Deux écarts assumés au plan.** Le plan prévoyait un seul
  `drawlist.c` pour la région « drawing: lists … scrolling text » ;
  cette région mêle les rangées et le cadre qui les entoure, et
  nommer `drawlist.c` un fichier qui contient la barre d'état et les
  toasts aurait été un mensonge : d'où `rows.c` et `chrome.c`.
  Symétriquement, `node_path`/`node_art`/`node_hero`/`draw_art` sont
  **restés dans `shell.c`** : ils lisent `struct node`, donc ils
  partiront avec le graphe de scène en G6, pas avec le panneau.
- **Quatre fouilles d'état deviennent des appels** (même exception
  qu'aux vagues précédentes) : `toast_clear()`, `toast_up()` et
  `toast_tmo(tmo, now)` remplacent les lectures de `toast_on` et de
  `toast.env` par la boucle ; `np_setup()` prend l'adresse fixe de
  l'entrée jouée et lie les réglages des pastilles en un seul
  rendez-vous ; `np_chip_at(i)` remplace l'indexation directe de la
  table des pastilles.
- **Le modèle de données monte dans `shell_internal.h`** : `enum
  pkind` et `struct prow`, `struct pstate`, `struct asel`/`struct
  acnt`/`struct addtrk`, l'énumération `MA_*` des actions de menu, et
  les aides de rangée (`row_tall`, `row_slides`, `row_is_header`,
  `panel_slider`, `set_is`, `prow_label`, `pq_gap`, `row_h`).
  `struct qs_btn` — un bouton reproductible, caption, valeur, molette,
  clic — est publié par `npdraw.h`, d'où l'écran rapide et la rangée
  de pastilles le tirent.
- **Résultat** : `shell.c` passe de 8 990 à 7 247 lignes, soit 60 % de
  moins que les 18 158 du départ. Builds simulateur et iPod sans
  `error` ni `warning:`, 23/24 scénarios — seul écart `about/01-about`,
  l'instabilité connue.

### Listes, chargeurs et playlists dans leurs fichiers (vague G4)
- **Portée** : interface. `apps/shell/genres.c`, `apps/shell/loaders.c`,
  `apps/shell/loaders.h`, `apps/shell/playlists.c`,
  `apps/shell/playlists.h` (nouveaux), `apps/shell/shell.c`,
  `apps/shell/shell_internal.h`, `apps/shell/trackinfo.c`,
  `apps/SOURCES` — groupe G4 du découpage (BACKLOG §9.7).
- **`genres.c` (183 lignes)** : les genres, que les tags épellent de
  vingt façons. « Pop, Rock » compte comme Pop et comme Rock ; Hip Hop,
  Hip-Hop et HipHop sont un seul genre, listé sous l'orthographe la
  plus fréquente de la bibliothèque ; un genre fusionné cherche en une
  clause sur ses chaînes brutes.
- **`loaders.c` (1 077 lignes)** : d'où viennent les rangées. Les tags
  de la base, les podcasts et leurs épisodes, les livres et leurs
  chapitres. **Les quatre tampons de travail déménagent avec eux**
  (`tcs_buf`, `fn_buf`, `sub_buf`, `uniqbuf`), leur contrat « le fil
  d'interface les possède » écrit en tête de fichier.
- **`playlists.c` (1 386 lignes)** : le catalogue, les rangées d'une
  playlist, ses pistes, et tout ce qui les fabrique — créer, renommer,
  ajouter, réordonner, supprimer, Save as Playlist.
- **Une API sort de ce découpage, pas seulement des fichiers** : la
  marche sur les fichiers de la base (`fw_begin`/`fw_next`/`fw_end`,
  son cache et `fw_cold`) était une affaire interne aux podcasts ;
  c'est désormais `loaders.h`, et `sw_cold` — qui fouillait
  `fw_cache[]` depuis `shell.c` — devient `fw_cold(kind)`.
  L'invalidation par un scan devient `fw_forget()`.
- **Le passage de la base par lot** (`db_pass`, `plhash`, `path_hash`)
  est publié de même : une playlist est un fichier de chemins, et son
  cache de pochettes vient d'un seul parcours de la base sur les
  chemins hachés, jamais d'une recherche par ligne. C'est ce qui tient
  le coût de la liste des playlists.
- **Ce que le tronc doit encore fournir** : `lift` (la rangée soulevée,
  partagée avec Up next), `arenas`, `n_playlists`, `cap_held`,
  `select_row`, `load_column`, `col_place`, `start_level`,
  `reset_column`, `header_for`, `qm_reset` — tous déclarés dans
  `shell_internal.h`, tous appelés à l'identique.
- **Résultat** : `shell.c` passe de 11 569 à 8 990 lignes, la plus
  forte baisse d'une vague. Builds simulateur et iPod sans `error` ni
  `warning:`, 23/24 scénarios — seul écart `about/01-about`,
  l'instabilité connue.

### La mise en page et la grille dans leurs fichiers (vague G3)
- **Portée** : interface. `apps/shell/layout.c`, `apps/shell/layout.h`,
  `apps/shell/grid.c`, `apps/shell/grid.h` (nouveaux),
  `apps/shell/shell.c`, `apps/shell/shell_internal.h`, `apps/SOURCES` —
  groupe G3 du découpage (BACKLOG §9.7).
- **`layout.c` (431 lignes)** : où tout se pose. Ce que montre chaque
  niveau (`wide_at`, `titled`, `art_at`, `root_pair`, les deux cas
  d'Add Tracks), la mise en page de l'accueil, les blocs d'en-tête
  sous le titre, et la géométrie des colonnes (`slot`, `act_x`,
  `list_top`, `art_rect`). **Rien n'y dessine** : c'est de
  l'arithmétique sur les colonnes et les métriques du thème.
  `layout.h` emporte avec lui les constantes d'écran (`ACTIVE_X`,
  `FOCUS_Y`, `ART2_*`, `HDR_Y2`, `LEAD_CUT`, `TEXT_INSET`…) et
  `struct header`, qui n'avaient rien à faire dans `shell.c`.
- **`grid.c` (489 lignes)** : la grille de pochettes du panneau Music.
  Quels albums les cellules montrent, quand une tuile se retourne, et
  le dessin en perspective. Le remplissage du bassin de tuiles reste
  au chargeur (`art.c`, vague G2) : `grid.h` n'expose que `hg_step`,
  `hg_showing`, `hg_moving` et `draw_hgrid`.
- **Deux accès directs deviennent des fonctions** : la boucle lisait
  `hg_vis` pour caler son délai d'attente à 25 Hz, c'est
  `hg_showing()` ; et `layout.c` lisait `addt.on` dans une structure
  de 80 Ko qu'il aurait fallu publier en entier, c'est `addt_on()`.
- **Résultat** : `shell.c` passe de 12 479 à 11 569 lignes. Builds
  simulateur et iPod sans `error` ni `warning:`, 23/24 scénarios —
  seul écart `about/01-about`, l'instabilité connue. `grid.c` ne
  touche aucun champ de `ui`, `layout.c` un seul.

### Les pochettes et leur fil dans leur fichier (vague G2)
- **Portée** : interface. `apps/shell/art.c`, `apps/shell/art.h`
  (nouveaux), `apps/shell/shell.c`, `apps/shell/shell_internal.h`,
  `apps/SOURCES` — groupe G2 du découpage (BACKLOG §9.7), la plus
  grosse vague du plan.
- **Constat** : 2 281 lignes, soit le cache des pochettes (index,
  trois tailles, décodage JPEG et PNG) **et le fil de fond qui les
  fabrique**. Ce fil ne porte pas que les pochettes : il fait aussi la
  marche d'albums de la grille, l'instantané des panneaux de l'accueil
  et la veille sur la base en construction. C'est la première vague
  qui déplace un thread.
- **Correction** : le bloc déménage **verbatim**. `art.h` déclare
  23 fonctions (clés, lecture d'une pochette, dessin, vie du fil) et
  l'état que l'interface lit — explicitement commenté « le chargeur
  possède tout ceci, le fil d'interface ne fait que regarder ».
  L'index, les emplacements, le décodage et les jobs restent privés.
- **Deux paragraphes du journal reviennent dans `shell.c`** :
  `art_log` imprimait aussi les chargements de listes, le son et le
  lancement, dont les compteurs sont ceux du tronc. Plutôt que
  d'exporter `snd_log`, `loadstats` et leurs voisins, `loads_log()` et
  `sound_log()` sont appelés **à leur place exacte** dans `art_log` :
  le fichier `frames.txt` ne change pas d'une ligne.
- **Ce que le tronc doit au chargeur** : `pod`/`bk` (les panneaux),
  `cols`/`depth`/`cols_busy`, `MAX_LEVELS`, et sept prédicats de
  rangée (`thumbs_in`, `ip_row`, `is_episode`, `is_book_file`,
  `loose_file`, `ep_key`, `track_cover`) passent dans
  `shell_internal.h` ; `launch_job` et `sw_busy` restent dans
  `shell.c`, appelés par la boucle de jobs — ce sont des travaux du
  shell qui ont lieu sur le fil du chargeur.
- **Résultat** : `shell.c` passe de 14 743 à 12 479 lignes, −15 % en
  une vague. Builds simulateur et iPod sans `error` ni `warning:`,
  23/24 scénarios — seul écart `about/01-about`, l'instabilité connue.
  `art.c` ne touche que quatre champs de `ui`, tous en lecture.

### Le jalon appareil du groupe G1 : rien de mesurable n'a bougé
- **Portée** : mesure, aucun code. Relevé pris sur l'iPod après les
  sept vagues du groupe G1 (`clock`, `diskuse`, `trackinfo`, `legal`,
  `eq`, `keyboard`, `usbscreen`), soit 3 400 lignes déplacées depuis
  l'A/B d'avant le découpage.
- **Protocole** : installation, éjection, **MENU+SELECT**, puis album →
  lecture → Now Playing → retour et défilement de listes, rebranchement.
- **Verdict** (`verdict.sh` contre `budgets.conf`) : **les huit clés
  dans les clous, sortie 0**. `freezes 0` (budget 0), `gap_max 54`
  (60), `sound 650` (1500), `launch 235` (700), `cover_wait 230`
  (500), `cover_late 0`, `ready_drops 0`, `drive_resets 0`.
- **À noter** : aucune image en retard au-delà du seuil du journal,
  les deux seules passes au-dessus de 40 ms sont au démarrage, pendant
  le décodage des pochettes (`covers 31,2 ms`), transfert LCD en cours
  — le dessin lui-même tient en 39,5 ms et n'attend rien. L'attente de
  pochette monte à 230 ms contre 21-39 ms aux relevés précédents :
  c'est une session qui a ouvert un album jamais décodé, pas une
  régression de l'ordonnancement, le budget étant à 500.
- **Conclusion** : le découpage reste neutre à la mesure, comme l'A/B
  l'avait établi à l'étape 6. Le groupe G1 est clos côté appareil.

### Les écrans plein écran dans leur fichier (vague G1)
- **Portée** : interface. `apps/shell/usbscreen.c`,
  `apps/shell/usbscreen.h` (nouveaux), `apps/shell/shell.c`,
  `apps/shell/shell_internal.h`, `apps/SOURCES`,
  `tools/ipod6g/scenarios/usb/` (nouveau) — septième vague du
  découpage (BACKLOG §9.7, groupe G1).
- **Constat** : l'écran USB, l'invite de redémarrage après mise à
  jour, l'attente de Rebuild Library et l'écran de charge tenaient
  710 lignes à la fin de `shell.c`. Ce sont les états où l'interface
  dessine sans le navigateur : chacun possède l'écran, dessine droit
  dans le framebuffer et tourne sa propre boucle de boutons.
- **Correction** : le bloc déménage **verbatim**. Les points d'entrée
  du cœur (`shell_usb_*`, `shell_ask_restart`) étaient déjà publics
  dans `shell.h` et le restent ; `usbscreen.h` n'ajoute que ce que les
  fichiers de l'interface s'appellent entre eux : `big_title`,
  `lib_rebuild`, `charge_screen`, `upd_later_taken()` et la place de
  la batterie (`BATT_X`, `BATT_Y`), que l'écran « batterie vide »
  partage. Le pixel du tic (1 600 points précalculés avec leur
  couverture) et les deux boucles d'animation restent `static`.
- **Quatre choses passent en partage** dans `shell_internal.h` :
  `boost()` (le CPU qui sort de son ralenti), `draw_statusbar()`,
  `toast_show()` et le drapeau `shell_up` — l'interface possède
  l'écran ou non. Ce dernier s'appelait `ready` : trop vague pour un
  en-tête partagé, renommé au passage (7 sites).
- **Les splashes du cœur restent dans `shell.c`**, contrairement à ce
  qu'annonçait le plan : ils sont soudés à `empty_screen`,
  `boot_status` et `shell_shutdown`, c'est-à-dire aux points d'entrée
  que la vague G6 déplacera. Les séparer maintenant aurait coûté plus
  d'exports que de lignes gagnées.
- **Vérification** : nouveau scénario `usb`. Le simulateur sait
  simuler le branchement (`key u`) et l'éjection par l'hôte
  (`key x`) : les deux états s'y dessinent pour de vrai, le connecteur
  dock puis le tic tracé dans son anneau. C'est la première couverture
  en pixels de cet écran.
- **Résultat** : `shell.c` passe de 15 453 à 14 743 lignes. Builds
  simulateur et iPod sans `error` ni `warning:`, 23/24 scénarios — le
  seul écart reste `about/01-about`, l'instabilité connue.

### Le clavier dans son fichier (vague G1)
- **Portée** : interface. `apps/shell/keyboard.c`,
  `apps/shell/keyboard.h` (nouveaux), `apps/shell/shell.c`,
  `apps/shell/shell_internal.h`, `apps/SOURCES`,
  `tools/ipod6g/scenarios/keyboard/` (nouveau) — sixième vague du
  découpage (BACKLOG §9.7, groupe G1).
- **Constat** : le clavier tenait 528 lignes dans `shell.c` : l'anneau
  de 29 touches posé comme la molette, le tracé antialiasé des arcs,
  l'angle du pouce par une approximation d'arc tangente, la saisie
  UTF-8 et le suivi des appuis maintenus.
- **Correction** : le bloc déménage **verbatim**. `keyboard.h` expose
  `kb_open`, `kb_handle`, `kb_step`, `kb_wheel`, `draw_kb` et la
  constante `KB_MAX` (48 octets), sur laquelle les écrans qui
  demandent un nom taillent leur tampon. `kb_arcs`, `kb_angle`,
  `kb_type` et l'état restent `static`.
- **Deux fouilles de la boucle deviennent des fonctions**, comme pour
  Storage : `kb_swallow(base, rel, rep)` — la fin de l'appui qui a
  fermé le clavier, que `handle()` doit laisser passer sans la traiter
  — et `kb_following()`, qui dit à la boucle de suivre le pouce de
  près (délai d'attente à un tick). Même logique, même ordre.
- **`SB_H` passe en partage** : le clavier pose son titre juste sous
  la barre d'état.
- **Vérification** : nouveau scénario `keyboard`, l'écran n'en avait
  pas. Playlists → New Playlist : l'anneau avec le nom proposé
  surligné, une touche allumée et ses voisines agrandies, puis deux
  lettres tapées — la bascule automatique en minuscules après la
  capitale s'y voit. Au simulateur il n'y a pas de position de
  molette : la molette parcourt l'anneau cran par cran, ce que le
  scénario exerce. Références adoptées après lecture à l'écran,
  reproduites à l'identique par une deuxième exécution.
- **Résultat** : `shell.c` passe de 15 992 à 15 453 lignes. Builds
  simulateur et iPod sans `error` ni `warning:`, 21/22 scénarios — le
  seul écart reste `about/01-about`, l'instabilité connue.

### L'Equalizer dans son fichier (vague G1)
- **Portée** : interface. `apps/shell/eq.c`, `apps/shell/eq.h`
  (nouveaux), `apps/shell/shell.c`, `apps/shell/shell_internal.h`,
  `apps/SOURCES`, `tools/ipod6g/scenarios/eq/` (nouveau) — cinquième
  vague du découpage (BACKLOG §9.7, groupe G1).
- **Constat** : l'Equalizer tenait 437 lignes dans `shell.c` : les six
  préréglages, les gains de Custom rangés cinq bits par bande, la
  courbe Catmull-Rom, les cinq curseurs, et l'écriture des réglages du
  cœur. C'est le plus gros écran autonome du groupe.
- **Correction** : le bloc déménage **verbatim**. `eq.h` expose
  `eq_name` (la valeur de la rangée Sound), `eq_open`, `eq_enter`,
  `eq_handle`, `eq_moving` et `draw_eq` ; tout le reste — l'état,
  `eq_set`, `eq_current`, `eq_custom_get`/`put`, les deux dessins —
  reste `static`.
- **Le passage par le quick screen, en une fonction** : `qs_eq()`
  écrivait cinq champs de l'écran à la main (`eq.from_qs`, `eq.np`,
  `eq.q`, `eq.home`, `eq.view`) pour que l'Equalizer sache quoi
  remettre en se fermant. C'est devenu
  `eq_enter_from_qs(np, q, home, view)` : l'appelant capture la scène
  et éteint les drapeaux, l'écran garde sa propre mémoire. Même
  séquence, même ordre.
- **Deux choses passent en partage** dans `shell_internal.h` :
  `ROW_H`, `ROW_SEL_H` et `SEL_INDENT`, la géométrie des rangées, dont
  tout écran de liste a besoin (les vagues G4 à G6 la lisent toutes) ;
  et `makeup_to()`, le rattrapage de volume analogique qui suit les
  coups de gain du DSP — l'Equalizer l'appelle à chaque réglage, le
  bloc « audio effects » le garde chez lui.
- **Vérification** : nouveau scénario `eq`, l'écran n'en avait pas.
  Settings → Sound → Equalizer, cinq crans jusqu'à Custom, puis
  SELECT : la courbe plate au-dessus de la liste des préréglages, la
  rangée Custom en focus, et les cinq curseurs avec leur étiquette de
  bande. Références adoptées après lecture à l'écran, reproduites à
  l'identique par une deuxième exécution.
- **Résultat** : `shell.c` passe de 16 435 à 15 992 lignes. Builds
  simulateur et iPod sans `error` ni `warning:`, 18/19 scénarios — le
  seul écart reste `about/01-about`, l'instabilité connue.

### Legal Notices dans son fichier (vague G1)
- **Portée** : interface. `apps/shell/legal.c`, `apps/shell/legal.h`
  (nouveaux), `apps/shell/shell.c`, `apps/shell/shell_internal.h`,
  `apps/SOURCES` — quatrième vague du découpage (BACKLOG §9.7, groupe
  G1).
- **Constat** : l'écran des licences tenait 269 lignes dans `shell.c` :
  la lecture des deux documents de `docs`, le recollage des
  paragraphes que les fichiers coupent dur, l'habillage à la largeur de
  l'écran, la table des lignes et le défilement.
- **Correction** : le bloc déménage **verbatim**. `legal.h` n'expose
  que `legal_open`, `legal_handle` et `draw_legal` ; le tampon de
  32 Ko, la table de 1 536 lignes, `legal_read`, `legal_wrap` et le
  reste restent `static`. Une seule chose devait sortir de `shell.c` :
  `wheel_notches()`, l'accélération de la molette, que l'écran
  consulte à chaque cran — il devient partagé (déclaré dans
  `shell_internal.h`), `handle()` l'appelle toujours. Il était déjà
  rangé juste avant la bannière de Legal Notices, hors du bloc : rien
  n'a bougé de place.
- **Résultat** : `shell.c` passe de 16 704 à 16 435 lignes. Builds
  simulateur et iPod sans `error` ni `warning:`, et **16/16
  scénarios** — y compris `about/02-legal`, qui visite précisément
  l'écran déplacé, et `about/01-about`, dont l'instabilité de
  défilement ne s'est pas manifestée cette fois.

### Track Info dans son fichier, et le modèle de données en partage (vague G1)
- **Portée** : interface. `apps/shell/trackinfo.c`,
  `apps/shell/trackinfo.h` (nouveaux), `apps/shell/shell.c`,
  `apps/shell/shell_internal.h`, `apps/SOURCES`,
  `tools/ipod6g/scenarios/trackinfo/` (nouveau) — troisième vague du
  découpage (BACKLOG §9.7, groupe G1).
- **Constat** : Track Info, Album Info et Chapter Info tenaient
  273 lignes dans `shell.c`. Contrairement à l'horloge et à Storage,
  l'écran lit la base : il a besoin du modèle de données et de la
  poignée de fonctions qui l'interrogent.
- **Correction** : le bloc déménage **verbatim** ; `trackinfo.h`
  n'expose que `info_open`, `info_handle` et `draw_info`. Ce que la
  vague a dû mettre en partage dans `shell_internal.h`, parce que
  l'écran ne peut rien lire sans : le **modèle de données** lui-même
  (`enum colkind`, `struct item`, `struct arena`, `struct column`, et
  les états `EP_NEW`/`EP_PROG`/`EP_DONE`), les interrogations de la
  base (`entry_tag`, `add_filters`, `cat_filters`, `db_rel`,
  `left_str`, `bcol`, et les tampons `tcs_buf`/`sub_buf` avec leur
  contrat « UI thread only » en commentaire) et le clic `tick()`, que
  trois écrans appellent déjà. `wheel_notches()` reste dans `shell.c` :
  il était sous la bannière de Track Info, mais Legal Notices et
  `handle()` s'en servent.
- **Le modèle en en-tête est un acquis, pas une concession** : les
  vagues G4 à G6 lisent toutes `struct column`. Les tampons, eux, ne
  font que passer : G4 les emmène dans `loaders.c`.
- **Vérification** : nouveau scénario `trackinfo`, qui manquait — la
  file d'un album, SELECT maintenu pour le menu contextuel, Track Info,
  puis quatre crans de molette. Deux captures : les tags alignés à
  droite de leurs étiquettes, et les rangées défilées sous un en-tête
  fixe, celles qui montent fondant dans le fond. Références adoptées
  après lecture à l'écran, et reproduites à l'identique par une
  deuxième exécution.
- **Résultat** : `shell.c` passe de 17 034 à 16 704 lignes. Builds
  simulateur et iPod sans `error` ni `warning:`, 15/16 scénarios — le
  seul écart reste `about/01-about`, l'instabilité connue de la ligne
  Version qui défile, aucun bless d'une référence existante.

### Storage dans son fichier (vague G1)
- **Portée** : interface. `apps/shell/diskuse.c`, `apps/shell/diskuse.h`
  (nouveaux), `apps/shell/shell.c`, `apps/shell/shell_internal.h`,
  `apps/SOURCES` — deuxième vague du découpage (BACKLOG §9.7, groupe
  G1).
- **Constat** : l'écran Storage — la marche du disque, les quatre
  familles de fichiers, la barre et sa légende — tenait 243 lignes dans
  `shell.c`, et la boucle principale fouillait son état directement :
  `stor.depth`, `stor.known`, `stor.known_t0`.
- **Correction** : le bloc déménage **verbatim**. Les deux fouilles
  deviennent deux fonctions qui reproduisent exactement ce que la
  boucle faisait : `stor_walk(budget_us)` (marche une tranche, rend
  vrai quand elle vient de finir) et `stor_fading(now)`. `diskuse.h`
  n'expose que ces deux-là plus `stor_enter`, `stor_handle`,
  `draw_storage` et `stor_busy` ; la marche elle-même (`stor_step`,
  `stor_done`, `stor_stop`) et les couleurs des familles restent
  `static`. `fmt_size()` devient partagé (déclaré dans
  `shell_internal.h`) : Track Info et le panneau d'information le
  lisent aussi.
- **Le nom du fichier** : `diskuse`, pas `storage`. Une inclusion entre
  guillemets cherche d'abord le dossier du fichier qui l'écrit : un
  `apps/shell/storage.h` masquerait le `storage.h` du cœur pour
  `shell.c` et `stats.c`, qui l'incluent tous deux. Les symboles
  gardent leur préfixe `stor_` et la bannière reste « Storage ».
- **Résultat** : `shell.c` passe de 17 283 à 17 034 lignes. Builds
  simulateur et iPod sans `error` ni `warning:`, scénarios 14/15 (seul
  `about/01-about`, l'instabilité connue, aucun bless). Aucun scénario
  ne visite l'écran Storage, et il n'en aura pas : au simulateur, la
  taille et l'espace libre viennent du disque de l'hôte, donc l'écran
  n'est pas reproductible au pixel. L'équivalence des deux fonctions
  extraites est établie par lecture.

### Time & Date dans son fichier (vague G1)
- **Portée** : interface. `apps/shell/clock.c`, `apps/shell/clock.h`
  (nouveaux), `apps/shell/shell.c`, `apps/shell/shell_internal.h`,
  `apps/SOURCES` — première vague du découpage (BACKLOG §9.7, groupe
  G1, les écrans autonomes).
- **Constat** : l'écran qui règle l'heure et la date — ses molettes,
  ses champs, son dessin — tenait 364 lignes au milieu de `shell.c`,
  sans rien partager avec ses voisins qu'une poignée de macros de
  mise en page et le drapeau du MENU maintenu.
- **Correction** : le bloc déménage **verbatim** dans `clock.c`.
  `clock.h` n'expose que ce que la boucle appelle : `clk_enter()`,
  `clk_handle()`, `draw_clock()`, `clk_moving()` ; tout le reste reste
  `static`, `imod()` et `clk_days()` compris. Ce qui est vraiment
  partagé monte dans `shell_internal.h` au lieu d'être dupliqué :
  `HOME_X`, `TITLE_Y`, `HDR_Y`, l'`enum tk` avec `go()` et
  `scene_capture()`, le pas `T_CLK_STEP` (l'invite de redémarrage
  anime ses boutons avec), et `menu_long`, que chaque écran lit pour
  décliner son propre MENU. Les trois autres appuis longs
  (`play_long`, `sel_long`, `ep_press`) restent privés à `shell.c`.
- **Résultat** : `shell.c` passe de 17 649 à 17 283 lignes. Builds
  simulateur et iPod sans `error` ni `warning:`, scénarios 14/15 — le
  seul écart est `about/01-about`, l'instabilité connue de la ligne
  Version qui défile, aucun bless. Aucun pixel de l'écran de
  l'horloge ne bouge : la boucle l'appelle exactement comme avant.

### La feuille de route du découpage
- **Portée** : documentation. `tools/ipod6g/BACKLOG.md` — étape 6 du
  plan d'audit (AUDIT.md §9) cochée, et l'orchestration des vagues de
  l'étape 7 (§9.7) écrite avant de commencer.
- **Constat** : le découpage de `shell.c` était décidé mais son ordre
  ne tenait que dans l'audit ; rien ne disait ce qu'une vague a le
  droit de faire, ni où l'on s'arrête pour mesurer sur l'appareil.
- **Correction** : six groupes de vagues au BACKLOG, des écrans
  autonomes (G1) au noyau d'entrées (G6), chacun avec son fichier
  cible et sa bannière d'origine, un jalon appareil à la fin de chaque
  groupe ; et les règles qui valent pour toutes : une vague = un
  fichier = un commit, déménagement verbatim, surface minimale dans
  `shell_internal.h`, les compteurs qui suivent leur logique,
  scénarios 15/15 sans bless, bannières relues avant chaque vague
  (les numéros de ligne périment). L'`enum focus` est daté : il naît
  avec la vague `input`, qui réécrit `handle()`.
- **Résultat** : aucune ligne de code touchée. Le jalon d'appareil de
  l'étape 6 a été joué le 27/12 sur le build des trois commits :
  son, lancement, base et disque dans les clous (premier son 750 ms,
  lancement 437 ms) ; quatre clés hors budget — gels, écart d'images,
  attente de pochette — toutes attribuées à des chargements de liste
  dans l'appui (défaut connu du 23/12) et à la marche de la grille au
  premier démarrage, non au découpage. **Vérifié par A/B sur
  l'appareil** le même jour : le build d'avant le découpage
  (`e63b4a1f21`) réinstallé, même protocole, puis le build actuel ;
  seule différence, deux images de démarrage à 101 et 100 ms. Avec le
  seuil du journal abaissé à 50 ms sur les deux builds et un protocole
  réduit (démarrage, 20 s d'accueil), les deux relevés sont
  identiques — aucune passe au-dessus de 50 ms de part ni d'autre. Le
  coût du dessin ne bouge pas ; ces deux images tenaient à l'état du
  démarrage (grille qui enregistre ses tuiles pendant un scan de base
  deux fois plus long). Les budgets ne bougent pas.

### La mesure dans son fichier, la garde du son hors de la mesure
- **Portée** : interface. `apps/shell/stats.c`, `apps/shell/stats.h`
  (nouveaux), `apps/shell/shell.c`, `apps/shell/shell_internal.h`,
  `apps/SOURCES` — étape 6 du plan d'audit (AUDIT.md §9), quatrième
  bloqueur du découpage (§4.3 : « la mesure est tissée dans la
  logique », §4.4).
- **Constat** : `snd_req`, l'horodatage qui sert à mesurer le délai
  entre l'appui et le premier son, commandait aussi le comportement :
  `art_can()` et `art_job()` refusaient de décoder une pochette tant
  qu'il n'était pas nul. Une mesure gouvernait donc le chargeur — on ne
  pouvait ni la retirer ni la déplacer sans changer ce que fait
  l'appareil. Et les cinq cents lignes de compteurs, de sessions, de
  gels et d'écriture du journal vivaient en tête de `shell.c`, mêlées à
  son état.
- **Correction**, deux temps :
  1. La garde devient un état nommé, `ui.art_hold` (« les décodages
     attendent que la piste demandée sonne »), écrit aux quatre sites
     qui écrivent déjà `snd_req` — armement, expiration au bout de
     30 s, mesure consommée, lancement échoué — et lu par `art_can()`
     et `art_job()`. Invariant inscrit sur le champ : `art_hold` vaut
     exactement `snd_req != 0`. `snd_req` ne gouverne plus rien.
  2. `stats.c` prend le journal et son stockage : les sessions, les
     images en retard, les gels (`wd_*`), les temps CPU et les
     interruptions, `session_frame()`, `wd_note()`, `write_log()` et
     la ligne à clés `budget v1:` de `verdict.sh`. `stats.h` dit ce
     qu'il offre et ce qu'il lit. La règle qui a manqué jusqu'ici y est
     écrite : ce fichier ne lit ni n'écrit jamais l'état de l'interface,
     et les compteurs attachés à une logique restent avec elle dans
     `shell.c` (déclarés `extern` pour le journal seul). Trois accès
     directs à son stockage depuis la boucle sont devenus des appels —
     `wd_pass_begin()`, `lcd_cpu_roll()`, `session_on()`.
- **Résultat** : `shell.c` perd 509 lignes (18 158 → 17 649) ;
  `stats.c` en fait 560, `stats.h` 100. `art_log()` reste dans
  `shell.c` — il lit la grille, les panneaux et le cache des
  pochettes — et le journal l'appelle par son prototype, ce qui garde
  une trentaine de compteurs privés. Builds simulateur et iPod sans
  erreur ni avertissement ; scénarios au pixel sans retouche de
  référence (14 sur 15 identiques, le quinzième — la ligne Version de
  l'écran About — diffère au gré du défilement de son texte, écart
  reproduit sur le dépôt intact avant toute modification de cette
  séance, et deux relevés du même binaire ne donnent pas les mêmes
  pixels : le scénario est à rendre insensible, c'est au BACKLOG).

### L'état de l'interface dans une seule structure
- **Portée** : interface. `apps/shell/shell_internal.h` (nouveau),
  `apps/shell/shell.c` — étape 6 du plan d'audit (AUDIT.md §9),
  deuxième et troisième bloqueurs du découpage (§4.3 : « l'état
  d'écran n'a pas de variable », « une trentaine de variables lues
  partout »).
- **Constat** : quel écran est devant se lisait dans vingt-six
  variables statiques éparpillées sur six mille lignes (`np_open`,
  `qs_open`, `view`, `home_on`, `editing`, `tk_on`…), chacune
  déclarée près du code qui l'ouvre, aucune ne disant l'ordre de
  priorité qui les départage. Un fichier découpé n'aurait rien eu à
  inclure : ces variables sont `static`, donc invisibles hors de
  `shell.c`.
- **Correction** : un en-tête interne, `shell_internal.h` — ce que les
  fichiers de l'interface se disent entre eux, par opposition au
  contrat avec le cœur (`shell.h`) et à la trousse de dessin
  (`widgets.h`). Il porte les énumérations des écrans (`H_*` du
  navigateur et de l'accueil, `V_*` des vues pleines) et une structure
  unique, `struct shell_ui ui`, qui rassemble les vingt-six variables
  avec leurs commentaires d'origine. En tête de la structure, l'ordre
  de priorité des entrées, écrit noir sur blanc pour la première fois
  (clavier > ligne soulevée > vues pleines > écran rapide > Now
  Playing > accueil > curseur de panneau > liste), et la règle de
  concurrence : la boucle principale en est seule propriétaire, la
  tâche des pochettes n'y écrit jamais.
- **Résultat** : 347 usages renommés `ui.X` par un passage qui ignore
  commentaires et chaînes (les quatre champs homonymes — `view` du
  journal des gels, de `struct node`.band et de l'égaliseur, plus le
  paramètre de `wd_note` — remis à la main, le compilateur servant de
  filet). Aucun changement de comportement : builds simulateur et iPod
  sans erreur ni avertissement, scénarios 15/15 au pixel sans aucune
  retouche de référence. L'`enum focus` que l'audit demandait n'est pas
  livré ici : la cascade de `handle()` offre chaque bouton aux écrans
  dans l'ordre et chacun peut décliner, donc aucun consommateur
  d'aujourd'hui n'est exactement « l'écran du dessus » ; il naîtra avec
  la vague `input`, qui réécrit `handle()`.

### Le lancement a une phase, au lieu de trois drapeaux
- **Portée** : interface. `apps/shell/shell.c` — étape 6 du plan
  d'audit (AUDIT.md §9), premier des quatre bloqueurs du découpage
  (§4.3).
- **Constat** : l'état d'un lancement tenait dans trois drapeaux
  croisés — `sent` (la tâche des pochettes l'a), `busy` (elle
  l'exécute), `failed` (la file n'a pas pu être faite) — écrits par
  deux tâches. Répondre à « où en est ce lancement » demandait de les
  combiner avec `kind` et `ran`, et chaque site les combinait à sa
  façon : `!sent || !launch_waiting()`, `busy && thread_self() ==
  art_tid`, `launch_waiting() && !sent`. Pire, `sent` restait vrai
  après l'exécution jusqu'à ce que la boucle le retombe : c'était un
  front (« la tâche vient de finir ») déguisé en drapeau d'état.
- **Correction** : un `phase` unique, `LP_IDLE → LP_ASKED → LP_SENT →
  LP_BUSY → LP_RAN | LP_FAILED`, avec le même contrat de concurrence
  que les drapeaux qu'il remplace (écriture d'un mot, un seul
  propriétaire par transition : la boucle possède ASKED et IDLE, la
  tâche des pochettes SENT → BUSY → RAN ou FAILED, et rend la main en
  ASKED quand un commit de la base est en cours). Le front sort du
  drapeau d'état : un `seen` dédié (« la boucle a vu qu'il était
  fini »), posé à la demande selon qui exécutera, tiré une fois quand
  `ran` paraît. Les dix sites de lecture deviennent des comparaisons
  de phase ; `launch_waiting()` est exactement « ASKED, SENT ou
  BUSY ».
- **Résultat** : à comportement identique, démontré cas par cas
  (lancement par la tâche, lancement par la boucle, tâche absente,
  reprise après échec) et vérifié au simulateur — scénarios rejoués,
  dont `launch` (appui sur un album → Now Playing), sans aucune
  retouche de référence. Builds simulateur et iPod sans erreur ni
  avertissement ; plus une seule occurrence de `launch.sent`,
  `launch.busy` ou `launch.failed`. Le chemin de la remise à la boucle
  (commit de la base en cours au moment de l'appui) ne se joue pas au
  simulateur : il est vérifié par lecture seulement.

### La doc technique et les consignes de contribution
- **Portée** : `tools/ipod6g/ARCHITECTURE.md`, `DECISIONS.md`
  (nouveaux, en anglais) ; `AGENTS.md` (liste des documents, section
  « Contributing (agents) ») — étape 5 du plan d'audit (AUDIT.md §9),
  avant le découpage pour qu'il ait une cible.
- **Constat** : la carte de `shell.c`, le modèle d'exécution, le
  contrat avec le cœur, la recette de build complète (chaîne ARM et
  `tools/configure` compris) et les règles de concurrence n'étaient
  écrits nulle part (AUDIT §7.3) ; les décisions qui contraignent le
  code étaient noyées dans CHANGES.md (AUDIT §7.2).
- **Correction** : `ARCHITECTURE.md` — table des matières, vue
  d'ensemble, contrat `shell.h` + les 13 fichiers du cœur sous
  `HAVE_SHELL`, modèle d'exécution (deux tâches, priorités 16/20,
  les règles apprises : seule la boucle lit la file des boutons, la
  tâche des pochettes ne touche pas l'état, `db_blocked()`,
  `recent_sync()`), déroulé d'une passe de `run()` relu dans le code,
  carte par bannières (les numéros de ligne périment, pas les
  bannières), état, mesure (`frame log v1`, `budget v1:`,
  `verdict.sh`), builds vérifiés contre `tools/configure` et
  `rockboxdev.sh` (`--target=a`), simulateur/scénarios, tronc.
  `DECISIONS.md` — 29 décisions en registre, la règle puis la
  raison. `AGENTS.md` renvoie aux deux et fixe les consignes dures
  (concurrence, fichiers partagés du tronc, mesure, preuve).
- **Résultat** : ancres des tables des matières vérifiées par script
  (28 liens, 0 cassé) ; aucune ligne de code touchée, builds inchangés.

### Des scénarios au simulateur, comparés au pixel
- **Portée** : `tools/ipod6g/scenarios.sh`, `fixture.py`,
  `scenarios/{about,twocol,longtitle,tristate,launch}/` (nouveaux) ;
  `sim.sh` (`SIMROOT`, `shot NOM GÉOMÉTRIE`) ;
  `firmware/target/hosted/sdl/ctrl-sdl.c` (commandes `batt`, `clock`),
  `uisimulator/common/powermgmt-sim.c`, `firmware/target/hosted/rtc.c`
  (épingles, simulateur seulement) ; `AGENTS.md` — étape 4 du plan
  d'audit (AUDIT.md §9).
- **Constat** : aucun verdict automatique sur l'interface (AUDIT §6.2) ;
  les captures dépendaient de la médiathèque du poste, de l'heure et de
  la batterie simulée.
- **Correction** : `scenarios.sh run` rejoue chaque scénario sur un
  disque vierge — bibliothèque inventée et déterministe (`fixture.py` :
  silence ffmpeg, tags ID3v2.3 et pochettes PNG écrits à la main),
  installation fraîche, base gardée du premier boot du gabarit, horloge
  et batterie épinglées par la fifo (`clock 10:08`, `batt 80`) — puis
  compare chaque capture à sa référence bénie, au pixel près
  (`magick compare -metric AE`, zéro écart exigé) ; `bless` adopte un
  changement d'apparence voulu. Cinq scénarios graines, chacun un bug
  corrigé ou une affirmation visible : About/Chantecler + mentions
  légales, niveau deux-colonnes avec artiste long, titre « Podcasts In
  Progress » poussé, tri-état d'Add Tracks (coche partielle, ajout
  dédupliqué), lancement vers Now Playing en pause à 0:00.
- **Résultat** : deux runs complets indépendants, 15 captures sur 15
  identiques au pixel (`EXIT=0`). Écueils neutralisés : la mosaïque de
  l'accueil tourne sans fin (jamais capturée ; `settle()` ne regarde
  que la colonne de gauche), la ligne Storage affiche le disque de
  l'hôte et la ligne Version le hash du commit (capture cadrée
  `142x136+0+104`), le menu contextuel d'une playlist change selon
  qu'une lecture est en cours. Le simulateur ne voyant pas la perf,
  les budgets restent aux relevés de l'appareil. Builds simulateur et
  iPod sans erreur ni avertissement ; rien ne change sur l'appareil
  (épingles sous `SIMULATOR` seulement).

### Le projet s'appelle Chantecler
- **Portée** : `apps/shell/shell.c` (`info_value`), `AGENTS.md` ;
  dépôt poussé sur `github.com/eriolloan/chantecler` (privé).
- **Constat** : le fork n'avait pas de nom ; le dépôt distant est créé
  et le logo (un C en arc de cercle, une feuille) demandait un nom
  en C. Chantecler : variété de pomme française, et « chante-clair ».
- **Correction** : la ligne Version des réglages (section About) dit
  « Chantecler <version> » ; `AGENTS.md` nomme le projet et le
  remote (`origin` = chantecler, `upstream` = Rockbox). L'historique
  a été poussé complet (le clone était shallow, `--unshallow` depuis
  l'amont d'abord) ; la branche `backup-pre-translate` est supprimée.
- **Résultat** : builds simulateur et iPod sans erreur ni
  avertissement ; au simulateur, Settings → General → About affiche
  « Chantecler 447325f05dM-261227 » sans coupure (31 octets, le
  tampon de ligne en fait 40).

### Des budgets de performance sur le relevé
- **Portée** : `apps/shell/shell.c` (`write_log`, `budget_log`),
  `tools/ipod6g/budgets.conf` (nouveau), `tools/ipod6g/verdict.sh`
  (nouveau) — étape 3 du plan d'audit (AUDIT.md §9).
- **Constat** : `frames.txt` est en prose ; juger un relevé demande de
  le lire en entier, et rien ne dit si une mesure a régressé.
- **Correction** : l'en-tête du relevé porte une version (`frame log
  v1`) et une ligne à clés `budget v1: clé=valeur …` résume ce qui se
  juge : gels (nombre et pire passe), pire trou d'animation, départs
  de son (nombre et pire), passe du lancement, attente des pochettes
  en cache (pire et demi-secondes), chutes de « ready », chargements
  différés, resets du disque, dernier scan. `budgets.conf` donne un
  plafond aux clés jugées (les autres sont du contexte) ;
  `verdict.sh <frames.txt>` compare et sort 0 (dans les clous),
  1 (dépassement), 2 (relevé d'un ancien build, sans la ligne).
- **Résultat** : builds simulateur et iPod sans erreur ni
  avertissement. Au simulateur (`u` simule le branchement) : relevé
  sain tout en « ok », sortie 0 ; relevé altéré à la main
  (freezes=3, gap=80) : deux FAIL, sortie 1 ; relevé d'avant la
  version : sortie 2. Les plafonds viennent des mesures appareil
  (son ≤ 1500 ms, passe du lancement ≤ 700 ms, trou ≤ 60 ms,
  gels/chutes/resets = 0) ; un relevé pris après un protocole
  d'indexation peut dépasser « freezes » tant que la reprise au
  démarrage n'est pas différée (voir BACKLOG).

### Naviguer pendant l'indexation ne fige plus la boucle
- **Portée** : `apps/shell/shell.c` (`db_blocked`, `load_column`,
  `db_watch`, `struct column`, journal).
- **Constat** : pendant le protocole du 27/12, un « back » dans la
  bibliothèque a tenu `handle` 15,4 s (up=541 s), sans jauge à l'écran ;
  la jauge est apparue au dégel.
- **Cause** : du début du commit au rechargement de la copie RAM, la
  copie est hors service (`reuse_ramcache`) : une recherche ouverte
  dans cette fenêtre lit les index sur le disque, en concurrence avec
  les lectures et écritures de l'indexeur — 15,4 s pour un seul
  chargement de colonne. Pas de jauge parce que c'est la boucle, figée,
  qui la dessine. (Une recherche ouverte sur la copie avant la fenêtre
  l'épingle : le commit l'attend, elle reste en RAM.)
- **Correction** : `load_column()` ne charge pas une colonne de la
  bibliothèque dans cette fenêtre (`db_blocked` : copie RAM sortie et
  indexeur au travail) : la colonne attend vide, marquée `stale`, et
  `db_watch()` la refait dès que la copie est revenue. Les colonnes à
  fichiers (podcasts, livres, playlists) ne sont pas différées.
  Journal : `database: N column loads deferred while it worked`.
- **Résultat** : builds simulateur et iPod sans erreur ni
  avertissement ; au simulateur la navigation ordinaire est inchangée
  (fenêtre fermée, aucun report). Sur l'appareil le 27/12, indexation
  au démarrage : navigation vivante pendant toute la fenêtre
  (utilisateur), `2 column loads deferred` au journal, listes remplies
  à la fin, plus aucun gel de la famille des 15 s — les deux gels du
  relevé sont d'une autre voie : 1,0 s dans `handle` à up=4 s (des
  chargements à fichiers, non différés, disputant le disque au scan)
  et 4,7 s dans « after » à up=20 s (la reprise au démarrage lisant
  playlist et tags sur le disque pendant le commit, premier son à
  5,2 s), versée au backlog. Limite assumée : l'en-tête d'une liste
  différée affiche « 0 tracks » le temps de la fenêtre.

### Lancer pendant un commit de la base : plus qu'un lecteur de boutons
- **Portée** : `apps/playlist.c` (`wait_for_db_commit`,
  `playlist_init`), `apps/shell/shell.c` (`launch_ask`, `launch_job`,
  `launch_settle`, `art_poke`, `art_thread`),
  `tools/ipod6g/install.sh`.
- **Constat** : trois défauts ouverts par « la file et le départ se
  font pendant l'ouverture », trouvés par l'audit (`AUDIT.md` §3), non
  observés sur l'appareil.
- **Cause** : la file se fabrique désormais sur la tâche des
  pochettes ; si un commit de la base est en cours (ajout de musique,
  retour d'USB, Update Library), `wait_for_db_commit()` y lisait la
  file des boutons en concurrence avec la boucle : appuis perdus,
  branchement USB ou arrêt avalés, et la boucle figée sans borne dans
  `launch_settle()`. Troisième défaut, indépendant : un appui pendant
  que cette tâche travaille pouvait perdre son réveil, le lancement
  attendant jusqu'à 250 ms de plus (`art_poke` ne postait qu'à la
  tâche endormie, le drapeau se perdait).
- **Correction** : `wait_for_db_commit()` ne lit les boutons et ne
  dessine que sur la tâche d'interface (celle de `playlist_init`) ;
  ailleurs elle dort simplement. Un lancement n'est confié à la tâche
  des pochettes que si aucun commit n'est en cours (`launch_ask`), et
  `launch_job()` le rend à la boucle si un commit a commencé entre
  temps : la boucle le fait elle-même, toast du commit et annulation
  par MENU à l'appui, comme avant le déplacement. `art_poke()` retient
  le réveil pendant une passe en cours, la tâche refait une passe au
  lieu de s'endormir. `install.sh` ne vise plus `/dev/sda` : le disque
  est déduit du point de montage (`findmnt`, `lsblk`), `IPOD_DEV` le
  force encore.
- **Résultat** : builds simulateur et iPod sans erreur ni
  avertissement. Au simulateur : lancement depuis le silence, piste
  suivante pressée 150 ms après l'appui (nouvelle file trouvée, la
  lecture avance). Sur l'appareil le 27/12 : usage courant inchangé
  (quatre départs, 430 à 1 500 ms selon le cas, passes de 500 et
  573 ms) ; aucun appui perdu pendant le protocole. La branche
  « commit en cours à l'appui » n'a pas été traversée : les deux
  lancements du protocole ont trouvé le commit fini (passes courtes au
  journal), elle reste vérifiée par lecture seulement. Le protocole a
  par contre révélé deux défauts distincts, versés au backlog : un
  « back » dans la bibliothèque pendant l'indexation a tenu `handle`
  15,4 s (chargement de colonne en concurrence disque avec le scan et
  le commit, `searches wait 0`), et le son a sauté pendant le commit
  (tampon de lecture à 0/49 Mo, le commit empruntant la RAM libre et
  le disque). Ni l'un ni l'autre ne vient du déplacement du lancement :
  aucun lancement n'était en cours au gel (aucune passe longue au
  journal), et le chargement de colonne a toujours tourné dans la
  boucle.

### Lancer un morceau : la file et le départ se font pendant l'ouverture
- **Portée** : `apps/shell/shell.c` (`launch_job`, `launch_do`,
  `launch_settle`, `launch_fail`, `launch_run`, `launch_ask`,
  `art_job`, `queue_new`, `load_column`, boucle principale, journal).
- **Constat** : premier son 1,0 à 1,2 s après l'appui (23/12), dont 430
  à 460 ms d'animation d'ouverture pendant lesquels rien n'était demandé
  au cœur.
- **Cause** : l'arrêt de l'ancien morceau, la file et le départ sont
  synchrones ; dans la boucle de l'interface ils auraient figé
  l'ouverture, ils attendaient donc sa fin.
- **Correction** : ils passent sur la tâche des pochettes
  (`launch_job`), à la priorité de l'interface le temps du lancement,
  dès l'appui. Cette tâche ne décode rien pendant un lancement (la
  grande pochette attend déjà le premier son). La boucle attend la fin
  du lancement avant de relire une liste ou de traiter un bouton autre
  que la molette (`launch_settle`) ; un échec referme Now Playing
  depuis la boucle (`launch_fail`) ; les listes de Recent se relisent
  depuis la boucle, après (`recent_stale`). Sans tâche des pochettes,
  l'ancien chemin. L'ancien morceau s'arrête donc à l'appui et non plus
  à la fin de l'ouverture. Journal : ligne `launch:`, durée de la passe.
- **Résultat** : au simulateur, lancement depuis le silence, par-dessus
  un morceau, d'un livre ; piste suivante pressée 60 ms après l'appui
  (la nouvelle file est trouvée). Sur l'appareil le 27/12 : ouverture
  fluide, confirmée par l'utilisateur et par le journal (trois
  ouvertures à 41-43 images/s, écart le plus long 31,7 ms, aucune image
  en retard), alors que le démarrage du cœur la figeait quand il se
  faisait dans la boucle (« La lecture démarre à la fin de la
  transition ») ; la passe dure 449 ms, fondu compris. Premier son :
  1 410 ms au plus sur trois départs, le dernier par-dessus un morceau,
  d'une playlist et disque éteint (1 710 à 1 990 ms par-dessus un
  morceau le 23/12). Le journal garde depuis chaque départ (`snd_log`,
  les 12 derniers : silence ou morceau, disque, délai, passe). Second
  relevé, neuf départs : depuis le silence disque allumé 630, 670 et
  650 ms (1,0 à 1,2 s le 23/12), disque éteint 730 ms ; par-dessus un
  morceau disque allumé 990, 970 et 760 ms (1 710 à 1 990 ms le 23/12),
  disque éteint 1 260 et 1 590 ms. La passe : 180 à 320 ms depuis le
  silence, 415 à 570 ms par-dessus un morceau (son fondu). Ouvertures à
  41-43 images/s, sauf la première (38,6, un écart de 61,5 ms). La
  pochette disque éteint arrive avec le titre (utilisateur) ; l'attente
  de 955 ms du premier relevé ne s'est pas reproduite (165 ms au plus).

### Lancer un morceau : Now Playing s'ouvre à l'appui, la file se fait après
- **Portée** : `apps/shell/shell.c` (`launch_ask`, `launch_run`,
  `queue_build`, `queue_new`, `pend_set`, `pend_watch`, `shown_id3`,
  `book_start`, `enter`, `draw_np_meta`, `draw_np_prog`, `scene_build`,
  `node_path`, boucle principale, journal).
- **Constat** : SELECT sur une piste ne bougeait rien pendant 0,4 s quand
  un morceau jouait déjà, et 0,50, 0,53 et 1,08 s disque éteint (journal
  du 23/12). Pendant l'ouverture, Now Playing montrait le titre et la
  pochette de l'ancien morceau (capturé au simulateur).
- **Cause** : l'appui arrêtait l'ancien morceau (fondu de sortie du cœur,
  0,4 s, bloquant), relisait sur le disque où en était la file remplacée
  et les tags de sa piste, puis écrivait la nouvelle file, le tout avant
  de lancer l'animation et derrière le réveil du disque. Seul le départ
  de la lecture attendait la fin de l'animation.
- **Correction** : l'appui ouvre Now Playing tout de suite sur la piste
  demandée, ses tags pris dans la copie RAM de la base (`pend_set`), à
  défaut ce que sa ligne affiche. L'arrêt, le fondu, la file et le
  départ se font à la fin de l'animation (`launch_run`), pendant
  laquelle le disque se réveille et l'ancien morceau joue encore. La
  file remplacée est relevée avant l'arrêt, sans disque. Un bouton
  autre que la molette trouve le lancement fait. Now Playing garde la
  piste demandée jusqu'à ce que le cœur ait lu ses tags (3 s au plus) :
  plus de titre vide ni de pochette qui revient. Le fondu est conservé.
  Journal : `sound:` compte désormais de l'appui au premier son, fondu
  de l'ancien morceau compris.
- **Résultat** : au simulateur, lancement depuis le silence, par-dessus
  un morceau, d'une playlist, d'un épisode repris à sa position, d'un
  livre ; un bouton pressé pendant l'ouverture. Sur l'appareil le 23/12 :
  fondus et transitions confirmés par l'utilisateur ; plus aucun appui
  gelé par un lancement depuis la base, la passe du lancement (fondu,
  file, départ) dure 414 à 505 ms une fois Now Playing ouvert ; `sound:`
  1 710 ms au dernier départ, 1 990 au plus, animation et fondu compris.
  Reste une piste de playlist, dont l'appui a gelé 509 ms disque
  éteint : ses tags sont cherchés par un chemin que la copie RAM n'a
  pas, et la recherche retombe sur le disque (déduit ; 2 recherches sur
  disque au journal).

### Les chemins des fichiers dans la copie RAM de la base
- **Portée** : `apps/tagcache.c` (`do_load_ramcache`, `ramcache_size`,
  `find_entry_ram`, `tcrc_str`, `retrieve`, `tagcache_get_next`),
  `apps/shell/shell.c` (`load_column`, `wd_note`, journal).
- **Constat** : SELECT comme premier geste sur une liste, disque éteint :
  0,85 s de gel, dont 842 ms dans le chargement de la liste (`enter
  842ms` au journal du 23/12). La liste voisine, disque allumé : 128 ms.
- **Cause** : la copie RAM de la base tenait tous les tags sauf les
  chemins des fichiers, laissés sur disque pour des références dircache
  que rien ne pose (défaut d'origine de Rockbox). Lu dans le code : une
  liste de pistes lit un chemin par piste sur le disque
  (`tagcache_retrieve(tag_filename)`), une playlist parcourt le tag
  entier pour nommer ses pistes (`db_pass`), le scan du démarrage relit
  le chemin de chaque fichier qu'il retrouve. Disque éteint, la première
  de ces lectures attend le réveil entier. Le journal ne disait pas
  quelle liste avait été ouverte.
- **Correction** : le tag des chemins est chargé en RAM tel qu'il est sur
  disque (403 Ko pour 4 438 fichiers), les empreintes des chemins à sa
  suite. Ses entrées ne sont pas alignées : leurs en-têtes sont lus par
  copie. `find_entry_ram`, `retrieve` et `tagcache_get_next` ne touchent
  plus le disque. Une base dont un chemin dépasse ce que son en-tête
  annonce, ou ne se termine pas, n'est pas chargée. Journal : ligne
  `list loads`, le chargement le plus long de chaque type de liste,
  disque allumé et éteint ; l'étiquette d'un gel est copiée (celle d'un
  `enter` était réécrite par le suivant).
- **Résultat** : au simulateur, pistes d'un album, épisodes, pistes d'une
  playlist et reprise d'un épisode servis par la copie ; un fichier
  ajouté puis retiré, la copie rechargée les deux fois. Mesuré sur
  l'appareil le 23/12 : copie de 1 191 Ko (797 avant) ; artistes, albums,
  pistes, émissions, épisodes et livres chargés en 2,3 à 3,3 ms ; scan du
  démarrage 1 800 ms (2 270 à 2 280 avant). Restent les playlists, qui
  lisent leurs fichiers : leur liste 147 ms, les pistes d'une playlist de
  3 017 titres (226 Ko) 378 ms, disque allumé. Aucun chargement n'a
  commencé disque éteint pendant cet essai.

### Le disque réveillé au premier signe de l'utilisateur
- **Portée** : `apps/shell/shell.c` (`disk_for_user`, `disk_ask`,
  `disk_up`, `art_thread`, boucle principale, journal).
- **Constat** : une fois le tampon audio plein le disque s'éteint, et
  l'appui qui le relit attend son réveil : deux appuis gelés 0,70 et
  0,78 s, des pochettes en cache affichées après 0,65 s.
- **Cause** : le réveil (630-640 ms sur la carte SD) n'était lancé que
  par la lecture elle-même, dans l'appui. Et rien ne retenait le disque
  allumé pendant qu'on se sert des boutons, ce que font le navigateur de
  fichiers et l'écran de lecture du cœur (`storage_spin`).
- **Correction** : toute touche, et le bouton hold relâché, demandent le
  réveil au thread des pochettes (`disk_for_user`) ; disque allumé, ils
  repoussent son extinction (`storage_spin`). Le réveil se fait à la
  priorité de l'interface (`art_urgent`), sans quoi le thread passe 16
  fois son tour pendant qu'un écran s'anime. Journal : la ligne `drive:`
  compte les réveils demandés pour l'utilisateur, et une passe gelée dit
  qui a réveillé le disque.
- **Résultat** : mesuré sur l'appareil le 23/12, 6 réveils sur 6 lancés
  par le premier signe, un seul gel de réveil sur ces 6 reprises. Reste
  l'appui direct sur SELECT qui ouvre une liste, disque éteint : 0,85 s,
  le réveil n'ayant que la durée de l'appui comme avance. Une sonde
  (retirée) a découpé le réveil : 375 ms de délais fixes du pilote, puis
  251 ms avant la première réponse de la carte, 61 ms au démarrage où le
  chargeur l'a déjà alimentée ; raccourcir les délais gagnerait donc
  130 ms au plus (déduit), non fait.

### Premier son en 1 s : le codec Opus et la recherche d'un fichier dans la base
- **Portée** : `lib/rbcodec/codecs/opus.c` (`seek_ogg_page`),
  `apps/tagcache.c` (`find_entry_ram`, `tcrc_pathhash`, `load_tagcache`,
  `retrieve`, `get_next`), `apps/tagcache.h`, `apps/playback.c`
  (`audio_get_track_metadata`), `storage_ata-6g.c` (`ata_poll_wait`,
  `ata_command_stats`), `apps/shell/shell.c` (`art_urgent`, journal).
- **Constat** : premier son 2,6 à 4,6 s après l'appui pour un épisode
  jamais écouté, 1,1 s pour un épisode repris. Une sonde posée dans le cœur
  (retirée depuis) a daté chaque étape de trois départs Opus : animation
  d'ouverture 430-460 ms, tags 60-150 ms, recherche du fichier dans la
  base 0 / 2080 / 300 ms, recherche du début de l'audio par le codec
  50 / 1380 / 1230 ms, décodage de la première seconde 340-350 ms.
- **Cause** : (1) Le codec Opus, pour sauter l'en-tête de commentaires,
  cherchait la page Ogg suivante octet par octet à travers le tampon :
  la pochette embarquée d'un épisode y passait en entier, 630 286 à
  715 795 lectures et 9 275 à 9 293 repositionnements. (2) La base
  retrouvait un fichier par son chemin en lisant le tag des noms sur le
  disque depuis sa première entrée : la recherche en RAM (`find_entry_ram`)
  comparait des références dircache que rien ne remplit, `FLAG_DIRCACHE`
  n'étant posé nulle part (défaut d'origine de Rockbox). Chaque départ
  attendait cette lecture avant de lancer le codec, 0,3 s seul, 2,08 s
  avec un décodage de pochette et le scan en cours. (3) Le pilote du
  disque cédait la main (`yield`) entre deux regards à l'état du disque ;
  un thread de priorité basse qui cède est passé seize fois par
  l'ordonnanceur avant de reprendre quand l'interface travaille.
- **Correction** : (1) `seek_ogg_page` cherche dans le tampon par blocs
  de 16 Ko (`request_buffer`, `memchr`). (2) La copie RAM garde, par
  entrée, le hachage du chemin à la place des références mortes
  (`tcrc_pathhash`, 4 octets au lieu de 12) ; `find_entry_ram` compare
  les hachages et confirme par une lecture du chemin ; les branches
  mortes de `FLAG_DIRCACHE` sont retirées. `tagcache_fill_tags`, qui
  trouverait désormais ses fichiers mais rend une entrée sans chemin,
  n'est plus appelé par `audio_get_track_metadata` avec le shell. (3)
  Le pilote interroge le disque sur place pendant 2 ms avant de céder la
  main ; la lecture d'une pochette en cache se fait à la priorité de
  l'interface (`art_urgent`). Le journal compte les commandes du disque
  et les recherches par chemin, en RAM et sur disque.
- **Résultat** : sur l'appareil, épisode jamais écouté 1200 et 1220 ms
  (2580 et 4630 avant), épisode repris 1040 ms ; recherche dans la base
  10 ms, 3 sur 3 en RAM puis 10 sur 10 ; début de l'audio trouvé en
  80 ms (48 repositionnements, 140 lectures) ; dix départs d'une autre
  session, 1360 ms au plus ; parcours du scan du démarrage, une lecture
  lancée pendant, 8,4 s au lieu de 21 à 24 s (2,7 s sans lecture), sans
  que la part de (2) et de (3) soit établie ; 11 987 commandes du disque
  à 1,2 ms en moyenne. Le fondu de sortie du cœur, un tiers de seconde
  quand un lancement remplace un morceau qui joue (402 et 407 ms de
  l'appui), a été essayé sans (arrêt en 14 et 50 ms) puis gardé : il est
  agréable à l'oreille. Au simulateur, sur deux épisodes copiés de
  l'appareil : même octet de départ (653 776), positions enregistrées et
  reprises sur le bon épisode, gardées par un scan qui ajoute un fichier
  et par un Rebuild Library (48 recherches en RAM, 0 sur disque). Reste :
  une pochette en cache lue en 0,65 s pendant qu'un morceau joue, et deux
  appuis gelés 0,70 et 0,78 s (« drive woken by the pass ») : la durée
  d'un réveil du disque, 640 ms, qui s'éteint une fois le tampon audio
  plein (13 réveils dans la session).

### Pochettes absentes pendant 25 s, ou remplacées par celle d'un autre panneau
- **Portée** : `apps/shell/shell.c` (`art_check`, `hero_load`,
  `art_decode`, `art_first_embedded`, `none_sig`, `art_open`, `art_load`,
  `art_get`, `art_can`, `art_job`, mesure `aw_*`, journal).
- **Constat** : (a) au démarrage, les pochettes des panneaux Podcasts et
  Audiobooks tardent ; puis le panneau Audiobooks montre la pochette du
  podcast. Le journal de la session : `1 found changed at their source`.
  Dans `covers/art.idx` de l'appareil, l'entrée du livre écrite en
  dernier pointe sur l'emplacement 725, celui du podcast, alors que le
  sien (726) est intact. (b) Après un passage par la liste des podcasts
  et un changement d'épisode, aucune pochette nulle part (listes, Now
  Playing, accueil) pendant de longues secondes, puis la floue, puis la
  nette. Le journal : `the loader's longest job in the way: a thumbnail,
  24831.4 ms`, `sound: … 5890 ms`.
- **Cause** : trois défauts. (1) `art_check` et `hero_load` reçoivent un
  pointeur sur les demandes de l'écran (`want_big`, `want_hero`), que
  chaque image dessinée réécrit ; ils relisaient la clé après les
  attentes du décodage. La pochette du podcast était décodée à nouveau,
  la molette passait sur Audiobooks, et l'entrée d'index était écrite
  sous la clé du livre. (2) La pochette d'une émission sans fichier
  image était celle de l'épisode qui la demandait. Or la taille d'une
  image Ogg est son étendue dans le fichier, en-têtes de pages compris :
  elle diffère de quelques octets entre deux épisodes qui portent la
  même image (562544 et 562587 ici, pour une image identique dans les
  53 épisodes). Chaque fois qu'un autre épisode devenait le dernier
  écouté, la vérification trouvait la source « changée » et décodait à
  nouveau une image de 560 Ko, pendant quoi le chargeur ne sert rien
  d'autre : les pochettes suivantes attendaient. (3) Pour (b) : les 23
  épisodes d'une émission embarquent une image PNG, que le shell ne
  décode pas. « Pas de pochette » n'était gardé que pour la session :
  à chacune, la première ligne de cette émission faisait lire les tags
  de ses 23 fichiers, dont l'en-tête pèse 1,24 Mo chacun, soit 24,8 s
  d'un seul travail du chargeur, sur le disque en même temps que le
  premier tamponnage de la piste lancée.
- **Correction** : (1) `art_check` et `hero_load` travaillent sur leur
  copie de la demande. (2) La pochette d'une émission est celle du
  premier fichier de son dossier qui en embarque une, quel que soit
  l'épisode qui demande. (3) La vérification des sources, qui peut
  décoder, attend 5 s sans appui comme les autres décodages. (4) Le
  journal mesure l'attente d'une pochette à l'écran (`covers on
  screen:`) et nomme le travail du chargeur qui la retardait. Sur
  l'appareil, l'entrée d'index fautive a été retirée à la main
  (sauvegarde gardée). (5) « Pas de pochette » est gardé dans l'index
  pour une émission, un livre ou un épisode, avec ce sur quoi la réponse
  a été lue (`none_sig` : noms et tailles du dossier, ou taille du
  fichier) ; à la session suivante une lecture de dossier la confirme,
  et la recherche n'est refaite que si le dossier a changé. Une
  recherche qui n'a pas pu se faire, ou une image trouvée mais non
  décodée, reste réessayée à chaque session. (6) La recherche d'une
  image embarquée s'arrête après trois fichiers dont l'image n'est pas
  décodable. (7) Une pochette à chercher et décoder attend le premier
  son d'un départ depuis le silence (`art_can`), comme le faisait déjà
  la grande.
- **Résultat** : au simulateur, avec un décodage ralenti à 10 s et la
  molette passée sur Audiobooks pendant ce temps : avant, l'entrée du
  livre pointe sur l'emplacement du podcast et le panneau montre sa
  pochette ; après, chaque clé garde son emplacement. Émission à deux
  épisodes d'images différentes, demandée par l'épisode en lecture :
  avant, `1 found changed` et la signature bascule ; après, `0 found
  changed`. Livre sans pochette : 3 fichiers lus à la première session,
  0 aux suivantes (`1 known from earlier sessions, 1 found still so`) ;
  `cover.jpg` ajouté : `1 looked for again`, la pochette s'affiche ;
  retiré : « pas de pochette » regardé puis gardé. Émission de 6 épisodes
  à image PNG : 3 fichiers lus, puis 0. Sur l'appareil : à confirmer.

### Gels de 0,6 à 1,5 s : la boucle attendait derrière le disque des autres
- **Portée** : `apps/playback.c` (`audio_load_albumart`),
  `apps/buffering.c` (`buf_used_peek`), `apps/tagcache.c`
  (`get_progress`), `firmware/common/dircache.c`
  (`dircache_peek_entries`), `apps/shell/shell.c` (`disk_up`,
  `ram_coming`, `sw_step`, `sw_cold`, `fw_next_in`, `home_watch`,
  `db_gen_watch`, `art_job`, `hg_step`, journal), `storage_ata-6g.c`
  (compteurs de réveils et de resets).
- **Constat** : gels d'environ 0,6 s au démarrage (surveillants « scans »
  et « home » du journal), jusqu'à 1,5 s pendant un départ de lecture,
  puis de 0,9 à 1,2 s pendant l'écoute, Now Playing ouvert, sans aucune
  touche. 814 passes de boucle de plus de 100 ms dans une seule session ;
  `walk slowest: entry 722.2 ms`.
- **Cause** : la boucle prenait des verrous que d'autres threads gardent
  pendant tout un travail sur le disque, et réveillait elle-même le
  disque. (1) Le WPS par défaut, chargé au démarrage, réserve un
  emplacement de pochette (`%Cl` de cabbiev2) que le shell n'affiche
  jamais : le cœur décodait donc une pochette pour chaque piste, avant
  d'ouvrir l'audio de la piste et en gardant verrouillée la liste des
  tampons ; `buf_used()`, lu par la boucle à chaque passe du parcours,
  attendait la fin (0,6 et 1,5 s mesurés pendant un départ). (2)
  `tagcache_get_stat()`, appelé sans cesse, prenait par
  `dircache_get_info()` le verrou du système de fichiers, que tout thread
  garde pendant toute sa lecture ou son écriture. (3) Un disque éteint
  met 630 ms à revenir (mesuré ; `ata_power_up` attend 330 ms fixes), aux
  frais du thread dont la lecture le trouve éteint ; or le parcours des
  panneaux attendait que le disque soit éteint pour commencer. (4) La
  grille de Music était réécrite toutes les 90 s, changée ou non, visible
  ou non (396 écritures dans la session). (5) `fw_next` passait les
  fichiers des autres genres sans compter son temps.
- **Correction** : (1) avec le shell, le cœur ne charge plus de pochette ;
  la boucle lit l'occupation du tampon sans verrou (`buf_used_peek`).
  (2) L'avancement lit le nombre d'entrées du dircache sans verrou. (3)
  Un parcours qui lit le disque demande son réveil au thread des
  pochettes (`disk_up`, une lecture de secteur) et attend une passe
  suivante ; il attend aussi la copie RAM de la base (une minute au
  plus) ; un parcours qui ne lit rien commence aussitôt ; les comptes de
  l'accueil suivent la même règle. (4) La grille n'est écrite que si ses
  tuiles ont changé. (5) `fw_next_in` rend la main à la fin de la tranche
  de 8 ms. Le journal dit si une passe a réveillé le disque (« drive
  woken by the pass »), compte les réveils et les resets sur erreur du
  pilote, et donne la durée du dernier réveil.
- **Résultat** : au simulateur, le handle de pochette du cœur passe de 3
  à -1 pour la même piste, Now Playing garde sa pochette ; panneaux
  identiques avec une tranche nulle (un fichier par passe) ; une seule
  écriture de la grille en 160 s ; Update Library inchangé. Sur
  l'appareil, avant le point (1) : réveil mesuré à 630 ms, `walk slowest:
  entry` de 722 à 6,3 ms, plus de gel « home », une écriture de la
  grille, 0 reset du pilote ; restait le gel du point (1). Après : à
  mesurer.

### Update Library et Rebuild Library dans Settings › General
- **Portée** : `apps/tagcache.c` (`rebuild_db`, `build_db`,
  `changelog_take`, `Q_UPDATE`), `apps/shell/shell.c` (lignes `P_ACTION`,
  `lib_rebuild`).
- **Constat** : aucune commande manuelle sur la base. Tout reposait sur
  Auto Update, et une base abîmée ne se réparait qu'en supprimant ses
  fichiers depuis l'ordinateur — après quoi rien ne la reconstruisait :
  c'est le menu d'origine, absent du shell, qui proposait
  l'initialisation (« Database not ready » indéfiniment, vérifié au
  simulateur).
- **Cause** : fonctions du cœur jamais câblées dans le shell. Celles du
  cœur avaient en outre deux défauts : la mise à jour manuelle libérait la
  copie RAM avant de scanner (pendant la lecture, elle ne revenait qu'à
  l'arrêt), et la reconstruction perdait compteurs de lecture, notes et
  positions des podcasts et livres, qui ne vivent que dans la base.
- **Correction** : deux lignes sous Collections. **Update Library** lance
  le scan automatique quel que soit le réglage Auto Update (copie RAM
  conservée), compte les fichiers sur sa ligne et annonce le résultat
  dans un toast. **Rebuild Library** demande confirmation, arrête la
  lecture, puis tient l'écran (« Rebuilding Library », barre : parcours
  puis enregistrement). Le cœur sauve d'abord les données de lecture
  (file d'écritures vidée, puis changelog), supprime et reconstruit la
  base, les réimporte une fois un parcours complet terminé, puis efface
  le changelog ; un parcours interrompu (USB) reprend seul et l'import
  attend le suivant. Le changelog du cœur était défectueux (premier essai
  sur l'appareil : positions de podcasts perdues) : `write_tag` répétait
  le premier saut de ligne d'un tag jusqu'au bout de son tampon, puis
  pouvait fermer la valeur par un octet nul, où l'import cessait de lire
  tout le fichier. `write_tag` est réécrit, la ligne ne porte plus que le
  nom du fichier et les nombres (tout ce que l'import relit), et le
  changelog importé est gardé en `database_changelog.done.txt` au lieu
  d'être effacé. La question dit « Play counts are kept » ou « are
  lost » selon que l'ancienne base est lisible. Enfin une base absente
  est construite d'office au démarrage ; une base présente mais
  illisible n'est jamais effacée sans Rebuild Library.
- **Résultat** : au simulateur, reconstruction 273 entrées (dont 162
  supprimées) → 111, données de lecture identiques sur les 39 fichiers
  qui en portaient, position de la piste en cours comprise, et sur deux
  fichiers au commentaire de plusieurs lignes (perdues avant le
  correctif) ; base corrompue reconstruite ; base absente construite au
  démarrage.

### Copie RAM de la base : marge d'au moins 256 Ko, journal lisible
- **Portée** : `apps/tagcache.c` (`allocate_ramcache`), ligne
  `database: RAM copy` du journal.
- **Constat** : le journal affichait `833 KB wanted, 0 KB free`, lu comme
  une marge épuisée.
- **Cause** : affichage trompeur. « free » n'était renseigné qu'en cas
  d'échec, et « wanted » valait la taille avec marge au premier
  chargement, sans marge aux suivants. La marge réelle était d'environ
  107 Ko : un huitième d'une base passée de 3,2 Mo à 0,85 Mo depuis sa
  reconstruction, soit ~580 fichiers au lieu de ~1 500.
- **Correction** : marge d'un huitième, jamais moins de 256 Ko (~1 400
  fichiers ajoutés d'un coup) ; le journal donne la taille de la base en
  RAM, celle du bloc et la marge, ou la mémoire libre lors d'un refus.
- **Résultat** : au simulateur, `it takes 50 KB, in a 306 KB block
  (256 KB to grow)`.

### Le son part en ~1 s depuis le silence, épisodes compris
- **Portée** : `apps/shell/shell.c` (`ep_spot`, `np_play`, chargeur de
  pochettes).
- **Constat** : la ligne `sound:` du journal montrait des départs du
  silence jusqu'à 3,5 s, surtout pour les épisodes de podcast ; un
  lancement pouvait aussi laisser le panneau de l'accueil sans pochette
  quelques secondes.
- **Cause** : deux concurrents du premier tamponnage, décomposés par une
  sonde temporaire. 1) Un épisode était lancé sans position : l'autoresume
  du cœur ne la restaure qu'après le tamponnage depuis l'octet 0, et le
  codec cherchait la reprise dans un gros Opus contre un tampon en cours
  de remplissage (2,2 s). 2) Le décodage de la pochette plein format au
  lancement (image embarquée de l'épisode, jamais en cache) tenait le
  disque 2 à 2,6 s ; relâché au premier son, il pouvait encore courir au
  lancement suivant et retarder aussi la lecture du cache (panneau vide).
- **Correction** : au lancement d'un épisode en cours, le shell lit
  `lastelapsed`/`lastoffset` frais dans la base en RAM et les passe à
  `playlist_start` : le tamponnage démarre à l'octet de reprise, comme
  Resume Playback. Et un décodage de pochette n'a plus le droit de partir
  que 5 s après le dernier appui, comme le remplissage ; les lectures de
  cache restent immédiates.
- **Résultat** : `sound: 7 starts from silence, last 600 ms, max 2680 ms`
  au journal ; départs ressentis rapides, panneau plus jamais vide.
  Confirmé sur l'appareil le 22/12.

### Accueil : pochettes nettes dès le retour depuis Now Playing
- **Portée** : `apps/shell/shell.c` (`hero_prefetch`, cache `covers/art240.dat`,
  remplissage en fond, signature des pochettes embarquées).
- **Constat** : après le lancement d'une piste, le panneau de l'accueil
  montrait la pochette floue un bon moment, parfois un carré vide d'abord.
- **Cause** : décoder une pochette 240 px au lancement prend 2 à 2,6 s,
  en concurrence avec la lecture qui démarre, alors que le retour à l'accueil
  se fait en 1,9 à 2,3 s. L'écriture de `hero.dat` bloquait ensuite le
  chargeur jusqu'à 8,7 s. La signature d'une pochette embarquée contenait le
  chemin de la piste : une autre piste du même album la redécodait.
- **Correction** : pochettes 240 px conservées dans `covers/art240.dat`
  (remplace `hero.dat`) et relues au lancement ; remplissage en fond de tous
  les albums, de l'épisode et du livre des panneaux après 5 s sans touche,
  repris là où il s'est arrêté ; pochette de la piste en cours gardée en
  mémoire, l'accueil montre au pire la version floue ; signature d'une
  pochette embarquée réduite à la taille de l'image.
- **Résultat** : après le remplissage (environ 30 min), les pochettes sont
  nettes dès l'arrivée sur l'accueil. Confirmé sur l'appareil le 21/12.

### Accueil : le panneau Audiobooks suit le livre joué sans attendre
- **Portée** : `apps/shell/shell.c` (`bk_from_id3`, `book_watch`).
- **Constat** : comme pour les podcasts, un livre lancé n'apparaissait
  dans le panneau qu'après le parcours des livres, jusqu'à une minute.
- **Cause** : même attente du parcours derrière le remplissage du tampon.
- **Correction** : le fichier qui démarre remplit le panneau (titre,
  pochette) à partir de ses tags ; dans le même livre, son temps est
  retiré du reste ; un autre livre montre son fichier seul jusqu'au
  parcours. Arrêté ou quitté, il garde son temps ; une pause l'écrit
  dans `panels.dat`.
- **Résultat** : confirmé sur l'appareil le 21/12 ; affichage immédiat,
  y compris après un Restart.

### Accueil : le panneau Podcasts suit l'épisode joué sans attendre
- **Portée** : `apps/shell/shell.c` (`pod_from_id3`, `pod_watch`).
- **Constat** : un épisode lancé ou mis en pause n'apparaissait dans le
  panneau (nom, « N min left ») qu'au bout d'une minute environ.
- **Cause** : le panneau n'était rempli que par le parcours des
  podcasts, qui attend la fin du remplissage du tampon et un disque au
  repos (un seul parcours, à 41 s du démarrage, dans le journal).
- **Correction** : l'épisode qui démarre remplit le panneau à partir
  de ses tags ; arrêté ou quitté, il reste avec le temps qu'il lui
  restait ; une pause écrit ce temps dans `panels.dat`. Le parcours
  passe toujours ensuite, pour le reste (non lus).
- **Résultat** : confirmé sur l'appareil le 21/12 ; affichage immédiat,
  y compris après un Restart.

### Accueil : texte centré dans les panneaux Podcasts, Audiobooks, Playlists
- **Portée** : `apps/shell/shell.c` (`hp_line`, `hp_title`, `draw_pod`,
  `draw_book`, `draw_hcontent`, `struct bookpanel`).
- **Constat** : sous la pochette, le texte était calé à gauche et le
  titre coupé sur une ligne ; le temps restant collait à la ligne du
  dessus.
- **Cause** : choix de mise en page initial.
- **Correction** : texte centré sur la largeur de la pochette ; titre
  sur 2 lignes pour un podcast (l'épisode en cours et son temps restant
  suivent), 3 pour un livre, dont l'auteur n'est plus affiché ni lu
  par le parcours ; temps restant 4 px plus bas ; compteur de
  Playlists centré. `panels.dat` change de taille : l'ancien est ignoré,
  les panneaux attendent le parcours une fois.
- **Résultat** : confirmé sur l'appareil le 21/12 ; panneaux immédiats
  dès le redémarrage suivant.

### Battery : en-tête mis à jour pendant qu'on règle la capacité
- **Portée** : `apps/shell/shell.c` (`batt_hdr_watch`).
- **Constat** : le temps restant de l'en-tête ne changeait pas quand on
  réglait la capacité ; il fallait quitter la vue et y revenir.
- **Cause** : l'en-tête n'était écrit qu'à l'ouverture de la vue.
- **Correction** : vue ouverte, le pourcentage et le temps restant sont
  relus à chaque tour de boucle sans animation ; l'en-tête n'est
  réécrit que si le texte change.
- **Résultat** : confirmé sur l'appareil le 21/12 ; le temps restant
  suit la nouvelle capacité en quelques secondes.

### Battery : interrupteur « Bigger Battery Installed »
- **Portée** : `apps/shell/shell.c` (vue Battery, lignes sur deux
  lignes dans les panneaux, cadre de sélection).
- **Constat** : la capacité restait toujours affichée, suivie d'une
  note isolée sous les lignes, sans retour simple à la batterie
  d'origine.
- **Cause** : la vue n'avait qu'une ligne de réglage et une note
  `P_NOTE`.
- **Correction** :
  - interrupteur « Bigger Battery Installed », sous-titre « Set its
    capacity for truer estimates » en 14 px grisé ; la note et le type
    `P_NOTE` disparaissent ;
  - Capacity n'apparaît que si l'interrupteur est actif ; il l'est à
    l'ouverture dès que la capacité diffère de 550 mAh, sans nouveau
    réglage ; le désactiver remet 550 mAh et l'applique ;
  - le cadre de sélection prend la hauteur des lignes sur deux lignes
    dans les panneaux aussi.
- **Résultat** : confirmé sur l'appareil le 21/12 ; capacité conservée
  après Restart.

### Base : copie RAM qui revient après un scan, scan de mise à jour cinq fois plus court
- **Portée** : `apps/tagcache.c`, `apps/tagcache.h` (copie RAM,
  enregistrement, scan, journal), `apps/shell/shell.c` (journal).
- **Constat** : après un scan, la copie RAM de la base ne revenait pas
  (« RAM copy not loaded ») et les listes restaient lues sur le disque
  jusqu'au redémarrage. Le scan de mise à jour durait 149 à 155 s
  pendant la lecture, contre 14 s sans lecture. Une base retrouvée à
  35 835 entrées pour 4 438 fichiers (chaque morceau 8 fois).
- **Cause** : la copie RAM libérait son bloc avant l'enregistrement et
  n'en retrouvait pas de nouveau pendant la lecture (le tampon audio
  occupe le reste). Le scan vérifiait d'abord, fichier par fichier, que
  chacune des 4 451 entrées existait encore : 137 s pendant la lecture,
  environ 30 ms par recherche, alors que le parcours qui suit retrouve
  déjà chaque fichier. La pause derrière le tampon audio réagissait à
  toute variation de `buf_used()`, qui bouge sans cesse pendant la
  lecture. Les doublons ne se sont pas reproduits sur une base
  reconstruite, y compris avec des scans pendant la lecture.
- **Correction** :
  - la copie RAM garde son bloc pendant le scan, avec une marge d'un
    huitième, et s'y recharge tant que la base y tient ; sinon elle
    attend l'arrêt de la lecture ;
  - l'enregistrement vérifie que chaque index tient dans le tampon avant
    d'en écrire un seul, pour ne pas laisser une base à moitié réécrite ;
  - le parcours passe en premier et marque chaque entrée retrouvée
    (tableau statique de 8 Ko, 65 536 entrées) ; la vérification des
    fichiers supprimés ne recherche que les entrées non marquées. Retour
    à la vérification complète si le parcours est interrompu, si une
    recherche a échoué ou si la base est plus grande ;
  - la pause du scan ne vaut que pendant que le tampon audio grossit,
    plafonnée à 10 s ;
  - journal : durée de chaque étape du dernier scan complet (dont pause
    audio et attente du dircache), fichiers identiques, changés,
    nouveaux, non recherchés, vérifiés pour suppression, causes de perte
    de la marque « prête », état de la copie RAM.
- **Résultat** : sur l'appareil, pendant la lecture, scan de 30 s au
  lieu de 155 s (parcours 14,8 s, vérification 6,7 s sans aucune
  recherche, pause audio 8,8 s) ; 4 438 fichiers identiques, 0 nouveau ;
  copie RAM rechargée ; aucun saut de son.

### Base : nouveaux fichiers pris en compte sans redémarrage, mise à jour signalée
- **Portée** : `apps/tagcache.c`, `apps/tagcache.h` (enregistrement,
  scan, journal), `apps/shell/shell.c` (en-têtes, panneaux, listes en
  attente, relecture après un scan, plantage de Now Playing).
- **Constat** : des fichiers copiés dans /Podcasts ou /Audiobooks
  n'apparaissaient qu'après un second redémarrage, avec un long délai,
  sans rien à l'écran ; SELECT pendant la mise à jour menait à « No
  podcasts » / « No audiobooks ».
- **Cause** : le scan trouvait les fichiers, mais `commit()` ne trouvait
  pas de mémoire de travail une fois le système lancé (le tampon audio
  la tient) et laissait `database_tmp.tcd` au démarrage suivant. Le scan
  attendait l'arrêt de la lecture, et une pause compte comme lecture.
  Pendant l'enregistrement, la base refuse toute lecture : le shell
  prenait la liste vide pour une absence de fichiers. Enfin, après un
  scan, le shell attendait le retour de la copie RAM, qui sur l'appareil
  ne revient pas : la relecture n'avait jamais lieu.
- **Correction** :
  - l'enregistrement emprunte le tampon audio quand la lecture est
    arrêtée, sinon la seule mémoire libre ; s'il en manque, il se
    retente dès que la lecture s'arrête ;
  - le scan tourne pendant la lecture et la pause ;
  - « Updating library » et sa barre dans les en-têtes de Music, des
    émissions et des livres, en bas des panneaux de l'accueil, et sur
    l'écran de démarrage ;
  - une liste Podcasts ou Audiobooks ouverte pendant la mise à jour
    attend, puis se remplit seule ;
  - le shell relit la base dès que la génération change, sans attendre
    la copie RAM (le cœur ne la change qu'après sa tentative de
    rechargement) ;
  - un re-parcours des panneaux refusé par la base reste dû au lieu
    d'être perdu ;
  - Now Playing ne plante plus sur une piste dont le chemin est encore
    vide (`leaf_name()`) ;
  - journal : `database: … scans, last X ms; commit written / nothing
    new / no buffer…, buffer K KB [beside playback]`, et l'état de la
    copie RAM.
- **Résultat** : confirmé sur l'appareil le 21/12 : fichiers ajoutés
  visibles sans redémarrage, « Updating library » pendant le scan,
  liste remplie seule à la fin (journal : 1 redone, RAM copy not
  loaded, ce dernier point reporté au BACKLOG).

### Podcasts et Audiobooks : fichiers posés à plat, sans sous-dossier
- **Portée** : `apps/shell/shell.c` (regroupement en émissions et en
  livres, pochettes).
- **Constat** : à la racine de /Podcasts, un épisode sans tag Album
  tombait dans une émission « Podcasts » ; à la racine de /Audiobooks,
  chaque fichier sans Album formait son propre livre, même quand les
  chapitres partageaient un titre. Une émission ou un livre sans image
  prenait la pochette du premier fichier voisin, à la racine celle
  d'une autre émission ou d'un autre livre.
- **Correction** : `ep_untagged` (listes et Now Playing) : épisode à la
  racine sans Album → émission de son Artist, sinon « Other episodes ».
  `entry_book` / `id3_book_tag` : livre à la racine sans Album (hors
  `.m4b`) → nommé et regroupé par son Title ; des chapitres aux titres
  distincts restent des livres d'un fichier. `loose_file` coupe
  l'emprunt de pochette intégrée pour les fichiers de la racine.
- **Résultat** : au sim, « Loose Artist », « Other episodes », « Flat
  Book », un livre de 3 fichiers de même titre (« Chapter 1 of 3 »)
  et un chapitre isolé distinct, sans pochette empruntée. Confirmé sur
  l'appareil le 21/12 (podcasts à plat, chapitres de Conan à la
  racine).

### Panneaux Podcasts et Audiobooks vides : illustrations, mise en page centrée, SELECT inactif
- **Portée** : accueil (`apps/shell/shell.c`), masques
  (`apps/shell/widgets.c`, `apps/shell/toast_art.h`,
  `tools/ipod6g/toast_art.py`, `tools/ipod6g/art/`).
- **Constat** : l'aide des panneaux vides reprenait le carré gris et la
  note des pochettes absentes, alignée à gauche, avec une consigne
  « one folder per show » sur trois lignes. SELECT ouvrait une vue
  dédiée qui ne disait rien de plus.
- **Correction** : illustrations dessinées dans Inkscape
  (`podcasts.svg`, `audiobooks.svg`, `folder.svg`), converties par
  `toast_art.py` en masques de 108×108 et 12×12. Panneau centré
  d'après la maquette : illustration à 25 % de la couleur du texte,
  « No Podcasts » / « No Audiobooks », « Copy shows/books to » puis
  l'icône de dossier et son nom, en `C_MUTED` comme « N playlists ».
  `paint_mask` coupe ce qui sort de l'écran à gauche ou à droite (le
  panneau glisse depuis le bord). `home_select` ne fait rien quand
  l'aide est affichée ; les vues « No podcasts » restent pour un SELECT
  avant que le vide soit établi.
- **Résultat** : conforme à la maquette au sim et sur l'appareil ;
  SELECT inactif sur les panneaux vides, les autres entrées s'ouvrent.
  Confirmé sur l'appareil le 21/12.

### Panneaux Podcasts et Audiobooks vides : écran d'aide, et la base relue après un scan
- **Portée** : accueil (`apps/shell/shell.c`), base de données
  (`apps/tagcache.c`, `apps/tagcache.h`).
- **Constat** : aucun écran quand l'appareil n'a ni podcast ni livre.
  Après avoir renommé les dossiers, panneaux et Collections gardaient
  les anciennes entrées (sans pochette, illisibles), même après
  redémarrage.
- **Cause** : les panneaux n'étaient parcourus qu'une fois, quand la
  base devient disponible, donc avant la fin du scan de mise à jour,
  et le résultat périmé partait dans `panels.dat`. Les listes de
  fichiers gardées en mémoire se fiaient au nombre d'entrées, que les
  suppressions ne changent pas.
- **Correction** : `tagcache_stat.generation`, incrémenté par le
  thread tagcache quand un scan a ajouté ou supprimé des entrées et que
  la copie RAM est rechargée. Le shell (`db_gen_watch`) invalide alors
  les listes gardées, recompte la bibliothèque, relance les parcours
  des panneaux et retire le sac de la grille. Écran d'aide « No
  podcasts » / « No audiobooks » (où copier les fichiers), affiché
  seulement une fois le vide établi par un parcours ou `panels.dat`.
  Journal : ligne `database: auto update …, N scans changed it,
  M redone`.
- **Résultat** : au sim, `/Audiobooks` renommé → écran d'aide après le
  scan, `1 scans changed it, 1 redone`. Confirmé sur l'appareil le
  21/12.

### Plus de rémanence entre les panneaux de l'accueil
- **Portée** : panneaux de l'accueil (`apps/shell/shell.c`).
- **Constat** : pendant le passage d'une entrée à l'autre, les textes
  et la pochette 140 px du panneau sortant restaient incrustés sur le
  suivant ; de Resume à Music, le carré de fond sous la pochette
  masquait le haut de la grille.
- **Cause** : le contenu des panneaux était dessiné en couleurs
  opaques éclaircies vers la surface, non en transparence : le second
  contenu dessiné estampait le premier (carré gris d'attente du livre
  sur la pochette du podcast, par exemple). La pochette de Resume
  passe par `draw_art`, qui posait un fond opaque dessous pendant le
  fondu.
- **Correction** : textes, fond d'attente, note et cases de couleur
  de la grille en vraie transparence (`text_a`, `fill_a`) ; la note
  en morceaux disjoints (pas de double fondu). Dans `draw_art`, sur
  le panneau de l'accueil seulement, carré de fond et note en
  transparence ; Now Playing garde son fond opaque. À opacité pleine,
  dessin opaque ordinaire : aucun coût hors transition.
- **Résultat** : au sim, au ralenti, les contenus se mélangent dans
  les deux sens et la grille apparaît à travers la pochette de
  Resume. Confirmé sur l'appareil le 21/12.

### Les panneaux Podcasts et Audiobooks démarrent pleins
- **Portée** : panneaux de l'accueil (`apps/shell/shell.c`).
- **Constat** : au démarrage, les panneaux Podcasts et Audiobooks
  restaient vides et ne se remplissaient que longtemps après.
- **Cause** : leur état (`pod`, `bk`) n'existe qu'après les parcours
  de la base, qui lisent chaque fichier (0,5-1,5 s pièce sur
  l'appareil) et n'osent partir qu'une fois la base en RAM, jusqu'à
  une minute après le démarrage.
- **Correction** : instantané `covers/panels.dat` (les deux panneaux
  tels que commités, clés des pochettes comprises), relu d'une seule
  lecture au démarrage de l'UI ; les pochettes viennent du cache
  140 px par ces clés. Les parcours tournent toujours et le corrigent
  (synchro USB, écoute ailleurs). À chaque commit de parcours, le
  panneau est comparé à l'instantané en mémoire et, s'il diffère,
  réécrit par le thread pochettes derrière tout ce que l'écran
  demande, d'un seul tenant. Journal : ligne `panels: restored at
  boot, N saves`.
- **Résultat** : au sim, panneaux identiques 0,4 s après l'arrivée
  sur la ligne en seconde session, sans réécriture inutile
  (`0 saves`). Confirmé sur l'appareil le 20/12 : panneaux pleins dès
  le second démarrage (le premier écrit le fichier).

### *PANIC* buflib au branchement USB (handle 0 épinglé)
- **Portée** : base de données (`apps/tagcache.c`).
- **Constat** : au rebranchement USB, panic buflib « invalid handle
  pin: 0 » (ou « unpin: 0 » selon le build), deux occurrences sur
  l'appareil.
- **Cause** : au branchement, le thread tagcache libère la copie RAM
  de la base. Une recherche déjà ouverte sur un autre thread — le
  chargeur de pochettes qui marche la base pour le sac de la grille,
  ou l'UI qui bâtit une liste — garde des pointeurs dans ce tampon et
  épingle/dés-épingle son handle au fil de la marche : après la
  libération, le handle vaut 0 → panic. Le correctif du 18/12 (seul
  le thread tagcache libère) couvrait le chargement ; restait le
  lecteur engagé avant la libération. Les marches du sac de la grille
  (toutes les ≤ 5 s) ont élargi la fenêtre, mais la course existait
  avant la grille.
- **Correction** : compteur de lecteurs. Toute recherche qui part sur
  la copie RAM s'enregistre (`tcrc_readers`, apparié dans
  `tagcache_search_finish`) ; `free_ramcache` coupe d'abord l'accès
  aux nouvelles recherches (`tc_stat.ramcache = false`) puis attend
  la fin de celles ouvertes avant de libérer. Les marches durent des
  millisecondes : l'attente est invisible côté USB, et aucune attente
  croisée n'est possible (les lecteurs n'attendent jamais le thread
  tagcache).
- **Résultat** : plus aucun panic sur plusieurs branchements, dont
  tôt après un démarrage (la fenêtre la plus large). Confirmé sur
  l'appareil le 20/12.

### La pochette 240 px suit le changement de piste
- **Portée** : interface (`apps/shell/shell.c`).
- **Constat** : au changement de piste, l'accueil et Now Playing
  montraient d'abord la miniature 140 px étirée (floue), le temps que
  le héros 240 px soit décodé à la première demande de l'écran ; son
  fichier à clé `covers/hero.dat` ne gardait que la piste précédente.
  La première tentative (demande à chaque image depuis le dessin)
  avait ralenti toutes les listes et avait été retirée (backlog du
  19/12).
- **Correction** : une demande unique, déclenchée par le changement
  de piste — l'UI compare le chemin de la piste à chaque passe,
  calcule la clé comme Now Playing la calcule (morceau, épisode,
  livre) et dépose la demande ; le chargeur la sert derrière tout ce
  que l'écran demande (pochettes visibles, grille, revérifications),
  avec les gardes de `hero_load` (report tant que l'écran bouge,
  abandon si la clé est en place ou connue sans pochette), et jamais
  par-dessus un héros affiché d'une autre clé. Le décodage réécrit
  `hero.dat` : le prochain démarrage sur cette piste part net aussi.
- **Résultat** : pochette nette immédiatement à l'ouverture de
  l'accueil ou de Now Playing après un changement d'album ; listes
  inchangées. Confirmé sur l'appareil le 20/12.

### La grille du panneau Music montre de vraies pochettes
- **Portée** : interface (`apps/shell/shell.c`).
- **Constat** : la grille du panneau Music restait en aplats colorés,
  faute de miniatures ; le premier branchement sur la base laissait en
  plus la grille vide plusieurs secondes au démarrage.
- **Correction** :
  - le thread pochettes tire un « sac » de 64 albums équiprobables
    (échantillonnage réservoir sur toute la base) et sert la grille en
    dernière priorité, derrière tout ce que l'écran demande ; les
    vignettes 56 px sont réduites depuis le cache commun
    (`covers/art140.dat`) — une pochette décodée sert aux listes comme
    à la grille, et réciproquement ;
  - un album sans pochette est relâché et remplacé par le suivant du
    sac : aucune case couleur en régime établi, et les faces entrantes
    des retournements sont toujours de vraies pochettes, préchargées
    pendant la pause (aucun retournement n'attend le disque) ;
  - fichier d'amorçage `covers/grid.dat` (~157 Ko) : les vignettes de
    la grille, réécrites en séance (toutes les 90 s dès 12 vignettes,
    jamais en forte régression sur le fichier en place) et relues au
    boot avant tout le reste du chargeur — la grille démarre pleine
    sans attendre la base, avec le mélange de la session précédente,
    remplacé au fil des retournements et des colonnes recyclées ;
  - sac en double tampon : l'un sert pendant que l'autre se re-tire
    (déclenché dès qu'il reste ≤ 8 entrées ; une marche vide — base
    occupée — garde l'ancien sac en service) ; au service, premier
    album absent du tableau — plus de doublons simultanés ; si tout le
    sac est en doublon (petite bibliothèque), un doublon vaut mieux
    qu'une case vide.
- **Trois défauts débusqués sur l'appareil** (le simulateur, décodeur
  toujours à jour et UI première levée, n'en montrait aucun) :
  1. course au boot : `hg_seed()` remettait le pool de vignettes à
     zéro alors que le chargeur avait déjà lu `grid.dat` (sur
     l'appareil l'UI se réveille après lui) — tuiles effacées, puis
     slots repartagés entre deux cases : salves de doublons et grille
     qui se vide. La réinitialisation est supprimée, les états
     naissent à zéro ;
  2. la sauvegarde exigeait 25 cases pleines au même instant, fenêtre
     quasi inexistante en marche réelle : elle est devenue périodique
     et tolérante ;
  3. fuite de slots : une colonne sortie de l'écran pendant que sa
     vignette se chargeait voyait le chargeur re-tamponner « chargé »
     le slot pourtant libéré — orphelin à vie, pool de 28 slots à sec
     en quelques minutes, colonnes entrantes en carrés couleur. Le
     chargeur ne tamponne plus un slot lâché en route, et une
     balayeuse (1 Hz) rend au pool tout slot chargé que ni une case,
     ni une série, ni un retournement ne tient.
- **Résultat** : grille pleine dès l'allumage (0,6 s au sim),
  remplacement progressif par les tirages de la base, plus de doublons
  simultanés ni de vagues de carrés colorés (appareil, 10 min de
  défilement). `frames.txt` journalise `grid:` (tuiles du fichier
  d'amorçage, sauvegardes, marches du sac, slots balayés). Confirmé
  sur l'appareil le 20/12.

### Panneau Music : grille d'artworks animée (prototype)
- **Portée** : interface (`apps/shell/shell.c`), panneau de l'entrée
  Music sur l'écran d'accueil.
- **Constat** : le panneau Music n'affichait que des compteurs
  (albums, artistes, pistes). La maquette « HS - Music panel content »
  prévoit une grille de pochettes vivante.
- **Correction** : grille 5×5 de tuiles de 56 px qui déborde du
  panneau en haut, à droite et en bas, coupée net à son bord gauche.
  Prototype en aplats colorés (palette de 10, jamais deux voisines
  identiques), la vraie source étant venue juste après (entrée
  ci-dessus). Trois mouvements :
  - des tuiles se retournent comme des cartes (largeur en cosinus,
    bord proche renflé, face neuve à mi-course, 420 ms) par séries de
    une à trois, départs décalés de 190-310 ms, jamais simultanés,
    avec 2 à 5 s de pause entre les séries ;
  - la grille entière dérive vers la gauche à 7 px/s : la colonne
    sortie à gauche est recyclée à droite avec des couleurs neuves à
    chaque pas complet ;
  - la dérive est lissée en sous-pixel : les arêtes verticales des
    tuiles portent la fraction de couverture (`fill_a`), redessin à
    25 Hz — sans quoi le saut d'un pixel toutes les 143 ms se voyait.
- **Économie** : rien ne tourne si l'accueil n'est pas affiché, si la
  sélection n'est pas Music ou si le rétroéclairage est éteint ; un
  retournement en cours finit hors écran sur son propre temps, sans
  demander d'images. Le deuxième calcul de `anim` dans la boucle
  principale (après `update()`) ignorait les retournements : les
  images intermédiaires n'étaient jamais dessinées — `hg_moving()`
  l'y ajoute.
- **Résultat** : confirmé sur l'appareil le 20/12 : mouvement fluide,
  trapèze et tempo validés.

### Quickscreens et chips de Now Playing : un seul modèle de bouton
- **Portée** : interface (`apps/shell/shell.c`).
- **Constat** : trois incohérences entre surfaces à boutons. Sur le
  premier quickscreen, SELECT déplaçait le focus (Light ⇄ Sleep) alors
  que la page des effets le déplaçait avec PREV/NEXT ; dans Now
  Playing, c'était la molette qui déplaçait le focus des chips et
  SELECT qui changeait la valeur ; Shuffle et Repeat bouclaient à la
  molette quand Speed s'arrêtait aux bornes.
- **Cause** : trois implémentations indépendantes (dessin et touches),
  écrites au fil de l'eau.
- **Correction** : un élément reproductible, `struct qs_btn` (libellé,
  valeur ou jauge, molette, clic), posé sur une grille qui place les
  boutons en ordre de lecture. Trois tables : page principale du
  quickscreen (Light, Sleep, Audio Effects), page des effets
  (Equalizer + trois réglages) et chips de Now Playing (Shuffle,
  Repeat, Speed). Interaction unique : PREV/NEXT déplacent le focus en
  bouclant ; la molette règle la valeur et s'arrête aux extrémités ;
  le clic agit — il ouvre (Audio Effects, Equalizer) ou passe à la
  valeur suivante en bouclant (Sleep, Repeat, Speed, réglages des
  effets) ; sur Light, seul réglage continu, il ne fait rien. L'ordre
  de Repeat devient Off → One → All.
- **Résultat** : confirmé sur l'appareil le 20/12 ; ajouter un bouton
  se résume à une ligne de table.

### « Replace Up next » renommé « Switch Queues »
- **Portée** : interface (`apps/shell/shell.c`).
- **Constat** : sur la Previous Queue de Recent, le libellé « Replace
  Up next » laissait croire à un remplacement destructif, sans dire
  s'il couvrait la piste en cours.
- **Cause** : l'action est en réalité un échange : la file en cours
  s'arrête, piste comprise, et devient la Previous Queue ; l'ancienne
  reprend où elle en était.
- **Correction** : le libellé devient « Switch Queues ».
- **Résultat** : confirmé sur l'appareil le 20/12.

### L'appui sur PLAY gelait l'écran avant de reprendre la lecture
- **Portée** : interface (`apps/shell/shell.c`).
- **Constat** : lancer une reprise par PLAY (appui court ou long, rien
  en cours de lecture) gelait l'interface 0,6 à 1 s pendant l'appui,
  avant toute réaction visible.
- **Cause** : `resume_find()` tournait dans le gestionnaire de
  boutons : chargement de la playlist sauvée depuis la carte
  (`playlist_resume`), puis lecture des tags du fichier de reprise
  (`get_metadata`). Relevé appareil : 308 ms au total, dont 276 ms pour
  la playlist.
- **Correction** : l'appui ne pose plus qu'un drapeau ; la lecture de
  la playlist et des tags se fait après la sortie de l'image, une fois
  la transition finie, comme le démarrage de lecture existant
  (`play_pending`). Une playlist illisible déclenche le toast « Can't
  start playback » à ce moment-là. La ligne `home:` du journal détaille
  désormais `resume … (playlist …, tags … worst)`.
- **Résultat** : confirmé sur l'appareil le 20/12 : plus aucun gel au
  moment de l'appui ; le travail disque restant s'exécute sur un écran
  déjà à jour (Now Playing ouvert, pochette et position affichées).

### « Mark Played » dans Up next ; listes podcasts et livres sans disque
- **Portée** : interface (`apps/shell/shell.c`).
- **Constat** : le menu d'une ligne d'Up next ne permettait pas de
  marquer un épisode lu. Une fois l'action ajoutée, elle gelait ~3,8 s ;
  le journal montrait aussi 14 à 24 gels « scans » de 0,5 à 1,7 s par
  session, ressentis dans les transitions entre vues.
- **Cause** : chaque liste de podcasts ou de livres, « Mark Finished »
  et les phases du marcheur de l'accueil parcouraient les 4 400 fichiers
  de la base pour en garder 107 épisodes ou 38 fichiers de livres. La
  base est en RAM sauf les noms de fichiers : une lecture sur la carte
  par entrée, bloquée jusqu'à 0,68 s derrière le tamponnage audio. En
  fin de parcours, les chapitres d'un livre en un seul fichier (m4b)
  relisaient aussi métadonnées et cuesheet sur la carte (0,73 s).
- **Correction** : entrée « Mark Played » / « Mark Unplayed » sur les
  lignes d'épisodes (`ep_lookup`, `ep_set` partagé avec la liste de
  l'émission), sans rechargement immédiat. Un premier parcours complet
  retient identifiants et chemins des épisodes et des livres
  (`fw_cache`, 32 Ko par catégorie) ; les parcours suivants ne lisent
  plus la carte, tant que la base garde sa taille. Le cuesheet d'un
  livre est lu une fois par fichier. Deux lignes permanentes dans
  frames.txt : `walks` (parcours complets / servis depuis la mémoire)
  et `walk slowest` (pire entrée, fin, début).
- **Résultat** : confirmé sur l'appareil le 20/12 : l'action marche,
  y compris sur l'épisode en cours, et les gels de transition ont
  disparu ; seul le premier parcours après le boot lit la carte.

### Les quickscreens manquaient sur Track Info ; poussée unifiée vers l'égaliseur
- **Portée** : interface (`apps/shell/shell.c`).
- **Constat** : MENU tenu sur Track Info ouvert au-dessus de Now
  Playing ne montrait pas le quickscreen (il s'ouvrait, invisible, et
  avalait les touches) ; et l'égaliseur appelé depuis ce quickscreen
  arrivait sans la poussée bord à bord, l'écran basculant d'un coup.
- **Cause** : la sortie anticipée de `scene_build` pour Track Info
  au-dessus de Now Playing n'émettait que la vue et la barre d'état ;
  et les nœuds de vue des deux scènes partageaient le même id, donc
  s'appariaient : le rendu passait de l'une à l'autre sans transition.
- **Correction** : la sortie anticipée émet aussi le quickscreen ; le
  nœud de vue est clé par la vue (`NID(ND_VIEW, view)`), et la poussée
  choisit sa direction selon le rôle — la vue au premier plan passe par
  le bord droit, le reste pousse à gauche. La même transition vaut
  partout où le quickscreen appelle l'égaliseur, aller et retour.
- **Résultat** : confirmé sur l'appareil le 20/12, transitions propres
  partout.

### L'égaliseur ne s'ouvrait pas depuis Up next
- **Portée** : interface (`apps/shell/shell.c`).
- **Constat** : depuis Up next, SELECT sur Equalizer dans le
  quickscreen des effets semblait ne rien ouvrir.
- **Cause** : la vue s'ouvrait bien, mais sous Up next, qui se dessine
  par-dessus toutes les vues et restait affiché : `qs_eq` masquait Now
  Playing mais pas la file.
- **Correction** : `qs_eq` masque aussi Up next (`q_open`), rétabli par
  `eq_close` au retour. La transition emprunte la poussée bord à bord
  de Track Info (`view_push`) — Up next, opaque, ne sait pas
  s'estomper — et le quickscreen, qui ne connaît que sa hauteur, garde
  sa sortie habituelle en glissant vers le bas.
- **Résultat** : confirmé sur l'appareil le 20/12, transitions
  comprises.

### Appui long sur PLAY : Now Playing sans lancer la reprise
- **Portée** : interface (`apps/shell/shell.c`).
- **Constat** : rien ne jouant, un appui long sur PLAY ouvrait Now
  Playing et lançait la reprise, alors que partout ailleurs il mène à
  Now Playing sans changer l'état de lecture.
- **Cause** : l'appui long demandait la reprise (`resume_pending`)
  comme l'appui court et l'entrée Resume de l'accueil.
- **Correction** : l'appui long cherche la reprise (pour l'afficher)
  sans la demander ; un appui court la lance. La barre de progression
  de cet état d'attente, devenu durable, se place au point de reprise.
  SELECT sur Resume (une action) lance toujours la lecture.
- **Résultat** : confirmé sur l'appareil le 20/12.

### Recent n'affichait l'album écouté que plusieurs minutes plus tard
- **Portée** : cœur (`apps/tagcache.c`), générique.
- **Constat** : sur l'appareil, un album qu'on venait d'écouter
  n'apparaissait pas dans Music › Recent ; au sim, tous les scénarios
  étaient corrects. La base lue directement sur l'iPod était pourtant
  saine et à jour (lastplayed contigus au serial).
- **Cause** : les mises à jour numériques de fin de piste (lastplayed,
  playcount…) sont mises en file d'attente et appliquées au rappel
  « stockage au repos » — bridé à un par 30 s et conditionné à
  `ata_sleep_timeout` sans activité disque. Pochettes et tamponnage
  repoussant ce repos, la base lisible restait en retard de plusieurs
  pistes. Au sim, le stockage est toujours au repos : flush immédiat,
  bug invisible.
- **Correction** : `tagcache_update_numeric` retouche immédiatement la
  copie RAM de la base (celle que lisent les recherches), l'écriture
  disque restant différée comme avant. Les états lus/en cours des
  podcasts se rafraîchissent aussi sans délai.
- **Résultat** : confirmé sur l'appareil le 20/12 : l'album lancé
  remonte tout de suite dans Recent.

### L'écran « Database is not ready » du cœur par-dessus l'écran de boot
- **Portée** : cœur (`apps/tagcache.c`), interface.
- **Constat** : au démarrage, à la place de l'écran de boot du thème,
  « Database is not ready / Update Now / SELECT = Yes (04) » en blanc sur
  noir, puis plus bas un rectangle aux couleurs du thème portant la jauge
  du commit.
- **Cause** : quand un commit de la base est resté en attente
  (`database_tmp.tcd`), le thread tagcache demande confirmation avec
  `gui_syncyesno_run_w_tmo()` (5 s, Yes par défaut) avant de le rejouer.
  Ce dialogue est dessiné par le cœur, en police système sur fond noir,
  et efface l'écran de boot ; `boot_status()` ne repeint ensuite que sa
  bande (libellé + barre), d'où le rectangle au thème sur fond noir.
  Reproduit au simulateur en posant un `database_tmp.tcd` avant le
  démarrage.
- **Correction** : sous `HAVE_SHELL`, le commit en attente est rejoué
  sans question, comme une base absente est construite sans question. La
  seule réponse utile était « oui », et l'attente est déjà nommée sous le
  logo (« Updating library » + barre, `shell_splash_progress`).
- **Résultat** : au simulateur, le démarrage avec un commit en attente va
  du logo à l'accueil sans écran noir ni dialogue. Reste à confirmer sur
  l'appareil, avec un vrai commit à plusieurs étapes (la barre).

### Au boot, le son tardait ~2 s ; corrigé, puis la coupure qu'il cachait
- **Portée** : cœur (`apps/tagcache.c`) et mesure (`apps/shell/shell.c`).
- **Constat** : une lecture lancée ou reprise juste après le démarrage
  mettait ~2 s à sonner (noté lors des mesures playlists). Une mesure
  permanente a été ajoutée à `frames.txt` : temps entre le départ
  demandé (construction de file, `playlist_start`,
  `playlist_resume_track`) et le son réellement audible (canal PCM
  actif), armée depuis le silence — `sound: N starts from silence…`.
- **Cause, en deux couches** : le scan de mise à jour de la base démarre
  1 s après le boot ; (1) ses lectures (revérification de chaque
  fichier puis parcours de l'arbre) affamaient le premier tamponnage ;
  (2) une fois le son libéré, son vol de mémoire est devenu audible :
  le scan emprunte tout l'espace libre (`core_alloc_maximum`) et
  l'allocation de la copie RAM arrive à ~1-2 s — en pleine lecture, le
  tampon audio est rétréci de force et la lecture redémarre (brève
  coupure, entendue dès que le son est parti vite).
- **Correction** : trois pièces dans `tagcache.c`. Le parcours du scan
  marque une pause à chaque entrée tant que le tampon audio grossit
  (garde « tampon qui bouge », bornée à 2 min) ; l'auto-scan attend le
  silence avant de prendre la mémoire (les fichiers ne changent que par
  USB, qui arrête la lecture : il tourne à la première pause) ; et
  l'espace de la copie RAM est réservé au démarrage du thread, avant
  que la moindre lecture existe — le chargement disque n'a pas bougé.
- **Résultat** : sur l'appareil, son en 560-570 ms au boot (contre
  ~2 s), appui immédiat compris, plus aucune coupure, position de
  reprise correcte ; une session type ne montre plus qu'un micro-gel
  au boot (~640 ms).

### Lancer une lecture pendant une autre gelait l'appui
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : lancer un album, un épisode ou un livre pendant qu'autre
  chose joue gelait l'appui 0,6 à 3 s (journal « freezes » : `handle`
  sur SELECT, le pire à tampon 24 Mo). Le journal accusait d'abord les
  pochettes ; fausse piste, elles tournent déjà sur leur thread.
- **Cause** : la nouvelle file se construit dans l'appui (`queue_new`,
  insertions, sync) pendant que la file remplacée — condamnée —
  remplit encore le tampon : chaque écriture attend le disque derrière
  ses rafales. Même maladie que les playlists-fichiers corrigées la
  veille.
- **Correction** : `audio_stop()` avant la construction, dans les deux
  chemins restants : pistes/épisodes (`enter`) et livres (`book_start`).
  Le son s'arrête une fraction de seconde plus tôt — il allait
  s'arrêter de toute façon.
- **Résultat** : vérifié au simulateur (album et épisode lancés
  par-dessus une lecture) puis sur l'appareil : plus aucun gel ressenti
  au lancement ; au journal, la classe passe de 0,65-3,05 s à
  ≤ 0,82 s, bornée désormais par une lecture du cache des pochettes qui
  tient le disque à ce moment-là.

### Les panneaux Podcasts/Audiobooks parcourent la base par tranches
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : après les corrections de verrou, il restait des gels de
  0,5 à 4,7 s : au changement de piste, au marquage lu/non-lu et à
  l'ouverture de l'accueil, les panneaux Podcasts et Audiobooks
  reparcouraient chaque fichier de la base (une lecture disque par
  entrée, même base en RAM : les noms de fichiers restent sur disque) —
  0,5-1,5 s seul, des secondes derrière un remplissage du tampon.
- **Correction** : en trois temps, mesurés au journal « freezes ».
  (1) Les parcours ne se font plus dans l'appui : ils sont « dus » et
  exécutés hors interaction ; MENU ouvre l'accueil avec ses compteurs
  (en RAM, rapides), les panneaux suivent. (2) Au démarrage, l'accueil
  attend la copie RAM de la base (au plus 60 s) au lieu de compter sur
  le disque en pleine charge. (3) Les parcours sont incrémentaux
  (`sw_step`, même modèle que le remplissage des playlists) : 8 ms par
  passage, pause quand le tampon audio grossit, copie de travail
  committée à la fin — jamais de panneau à moitié rempli.
- **Résultat** : sur l'appareil, plus aucun gel ressenti sur une session
  complète ; au journal, plus de passage au-dessus de 0,7 s dans cette
  classe (une lecture d'entrée peut encore se coincer derrière une
  rafale de remplissage, ~0,6 s, imperceptible). Reste une classe à
  part : les lectures de pochettes dans l'appui (0,3-0,7 s, 3 s si un
  remplissage passe devant), chantier suivant.

### Gels de plusieurs secondes pendant la lecture
- **Portée** : cœur et interface. `apps/playback.c`, `apps/shell/shell.c`.
- **Constat** : gels de 1 à 12 s, surtout sur Now Playing pendant une
  lecture, boutons mis en attente (un MENU pressé pendant un gel semble
  geler lui-même). Relevés par le nouveau journal « freezes » de
  `frames.txt` : les 10 pires passages de boucle depuis le démarrage,
  ventilés (handle, watchers, dessin…).
- **Cause** : la boucle demande à chaque passage « quelle piste joue ? »
  (`audio_current_track`), qui prend `id3_mutex`. Le thread audio tenait
  ce mutex pendant des E/S disque : lecture des tags de la première
  piste non tamponnée à chaque « buffer plein » d'un remplissage, et
  rafraîchissement des métadonnées en transition (relecture du m3u8,
  requête base, tampon pas prêt) — derrière la file d'E/S du streaming,
  1 à 7 s à chaque fois.
- **Correction** : (1) `playback.c` : les tags se lisent hors verrou,
  dans une entrée de travail, la copie seule se fait sous mutex.
  (2) `shell.c` : l'entrée de la piste en cours vit à une adresse fixe ;
  le shell la capture une fois au démarrage (audio inactif) et la lit
  ensuite sans verrou — plus aucun chemin de la boucle ne peut attendre
  le thread audio. Pire cas : un champ lu pendant sa réécriture, visible
  une image.
- **Résultat** : sur l'appareil, de 21-45 gels par session (jusqu'à
  12,5 s) à 3, tous dans la fenêtre de démarrage à froid ; plus aucun
  gel sur Now Playing en lecture.

### Les listes restent lentes pendant le scan de mise à jour au démarrage
- **Portée** : cœur. `apps/tagcache.c`.
- **Constat** : pendant les ~2 premières minutes (scan de la MAJ auto),
  ouvrir un album prend plusieurs secondes : la base est sur disque et
  le disque est occupé par le scan (mesuré 4,5 s, relevé « enter »).
- **Cause** : au démarrage, l'ordre était scan d'abord, chargement de la
  base en RAM ensuite.
- **Correction** : la base se charge en RAM avant le scan et le sert
  pendant ; le scan patche la copie RAM (`write_index`) et la base est
  rechargée après le commit. Garde-fou dans `commit()` : le tampon de la
  copie RAM vivante n'est plus volé comme tampon de travail (le commit
  est remis au prochain démarrage dans ce cas limite, jamais vu sur
  cette cible). Même ordre après un branchement USB.
- **Résultat** : à vérifier sur l'appareil — listes rapides dès ~10 s
  après le démarrage, y compris pendant le scan.

### Now Playing gelé quelques secondes au lancement d'une playlist
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : lancer une piste d'une playlist-fichier pendant une
  lecture gelait Now Playing 2,6 à 3,8 s (mesuré sur l'appareil,
  3017 pistes). Les lancements depuis un album restaient à ~60 ms.
- **Cause** : le chargement du m3u (`playlist_create(dir, file)`)
  emprunte un tampon au tampon audio ; le rétrécissement de celui-ci en
  cours de lecture déclenche un redémarrage interne qui re-tamponne
  ~30 Mo de l'ancienne file, pourtant remplacée. Le `playlist_start`
  différé après la transition attendait ensuite derrière ce travail sur
  le thread audio (`play=2651 ms` mesuré dans `audio_play`, le
  traitement du démarrage lui-même ne prenant que ~20 ms).
- **Correction** : si une lecture est en cours, elle est arrêtée avant
  de charger la playlist-fichier. Plus de re-tamponnage inutile ; le son
  s'arrête à l'appui au lieu de continuer pendant la transition (~1 s de
  silence avant la nouvelle piste).
- **Résultat** : sur l'appareil, `start` passe de 2700-3765 ms à 27 ms
  pour la même manœuvre ; son 1,0 s après. Au passage, la mesure a
  montré qu'avec une carte SD le réveil du disque ne pèse rien, et que
  juste après le démarrage le son peut tarder de ~2 s (activité de fond
  du boot), sans gel de l'interface.

### Noms de fichiers bruts en attendant la base
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : à la première ouverture d'une longue playlist, les
  pistes s'affichent sous leur nom de fichier (`03 - Titre.mp3`) le
  temps que la base les nomme ; dérangeant.
- **Correction** : le nom d'attente est nettoyé : extension retirée,
  numéro de piste en tête retiré (« 03 », « 1-01 »), tirets bas en
  espaces. Le titre de la base le remplace ensuite. Même nettoyage pour
  une piste que la base ne connaît pas, dans les playlists et dans
  Up next. Un nombre de quatre chiffres ou plus est gardé (« 2001 A
  Space Odyssey ») ; un titre qui commence par un nombre court suivi
  d'un séparateur le perd, jusqu'à ce que la base le nomme.
- **Résultat** : au sim, `03 - Shadows_of_Doubt.mp3` s'affiche
  « Shadows of Doubt », `1-01 Opening.flac` « Opening », `2001 A Space
  Odyssey.mp3` et `Plain Title.mp3` gardent leur nom.

### Base en mémoire perdue après un branchement USB
- **Portée** : cœur. `apps/tagcache.c`.
- **Constat** : une playlist de 3017 pistes s'ouvre en 0,3 s quand la
  base est en mémoire, en 4,5 s sinon ; l'ouverture rapide n'était
  presque jamais observée.
- **Cause** : au branchement USB, le cœur libère la base en mémoire
  (les fichiers peuvent changer) ; au débranchement, rien ne la recharge
  avant le redémarrage suivant : la vérification qui la charge ne se
  fait qu'une fois après le démarrage.
- **Correction** : après le débranchement, la vérification est refaite
  comme au démarrage : mise à jour de la base si elle est demandée, puis
  chargement en mémoire.
- **Résultat** : la base revient en mémoire après chaque branchement,
  une fois la mise à jour faite ; ouverture mesurée en 0,4 s un peu
  plus de 5 minutes après le démarrage, après un branchement.

### Playlist longue : la liste d'abord, les noms ensuite
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : sans la base en mémoire (après le démarrage, pendant la
  mise à jour de la base), une playlist de 3017 pistes mettait 6 s à
  s'ouvrir, écran figé.
- **Cause** : la lecture du fichier prend 0,2 s ; le reste est le
  passage sur toute la base, sur le disque, pour nommer les pistes.
- **Correction** : sans la base en mémoire, la liste s'affiche dès le
  fichier lu, chaque piste sous le nom de son fichier ; le passage sur
  la base se fait ensuite par tranches de 8 ms entre deux images, et
  les titres, artistes et pochettes remplacent les noms à mesure. Ses
  pistes sont retrouvées par leur place dans le fichier : déplacer une
  ligne pendant ce temps ne mélange pas les noms. Avec la base en
  mémoire, rien ne change (0,2 s).
- **Résultat** : sur l'appareil, juste après le démarrage, la liste
  s'affiche aussitôt ; le passage dure 17 s en fond, les pistes à
  l'écran sont nommées vite. Au sim, ralenti à 2,9 s pour l'essai,
  toutes les pistes sont nommées à la fin.

### Playlists de plus de 2048 pistes coupées
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : une playlist de 3017 pistes n'en listait que 2048, sans
  le dire.
- **Cause** : une limite de 2048 lignes, et la mémoire de la liste
  (359 Ko, environ 160 octets par piste) n'en aurait pas tenu beaucoup
  plus.
- **Correction** : la limite passe à 8192 pistes ; le niveau qui liste
  les pistes d'une playlist reçoit 1 Mo de plus (1,4 Mo), pris sur le
  tampon audio. La lecture prend toujours le fichier entier.
- **Résultat** : les 3017 pistes sont listées ; au sim, une playlist de
  3200 pistes occupe 390 Ko sur 1,4 Mo.

### Music › Recent : file précédente et albums écoutés
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : aucun moyen de retrouver ce qu'on écoutait avant de
  lancer autre chose : lancer un album effaçait la file en cours.
- **Correction** : une quatrième entrée **Recent** dans Music.
  - **Previous Queue**, en tête : la dernière file de musique remplacée,
    avec le nombre de pistes et la piste où elle s'était arrêtée. Le
    cœur renomme déjà la file remplacée en `.playlist_control.old` ; le
    shell la garde sous `/.rockbox/prev_queue`, avec sa position
    (index, nom de piste, temps écoulé). Une file de podcast ou de livre
    n'est pas gardée, leurs positions sont déjà en base. La sélectionner
    échange les deux files : la file en cours devient la précédente,
    rien n'est perdu. Si quelque chose joue, une question est posée
    d'abord (Cancel / Replace Up next).
  - **Les albums écoutés**, du plus récent au plus ancien (20 au plus),
    hors podcasts et livres. Ils sont tirés du `lastplayed` de la base ;
    l'album en cours de lecture vient en premier, parce que la base
    n'enregistre une écoute qu'en fin de piste. Ce sont des lignes
    d'album comme celles d'Albums : on y entre, et l'appui long donne
    Play Next, Queue, Add to Playlist, Album Info.
  - Sans rien à montrer : « Nothing played yet ».
  - Previous Queue est séparée des albums par une marge de 16 px, avec
    un filet au milieu. Sa vignette est la pile des playlists : la
    pochette de la piste où la file s'est arrêtée, sur celle du premier
    autre album qui suit (32 pistes regardées), à défaut de la piste
    suivante. Une file gardée sans cette seconde pochette la retrouve
    dans son fichier de contrôle.
  - Recent se relit quand une file est remplacée ou reprise, sur la
    ligne où il était : en revenant d'un album lancé depuis Recent,
    Previous Queue est à jour.
- **Résultat** : vérifié au simulateur. Album A lancé à la piste 2,
  puis album B : Recent montre « Previous Queue · 10 tracks · 02 Track
  2 », puis Album 02 (en cours) et Album 05. La sélection pendant la
  lecture pose la question, Cancel ne change rien, Replace reprend A à
  la piste 2 à l'endroit quitté ; Previous Queue devient B. Entrée et
  menu d'un album OK.

### Chapter Info pour les chapitres de livre
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : aucune fiche pour un chapitre d'audiobook : la liste des
  chapitres n'avait pas de menu, et dans Up next en mode livre l'appui
  long n'ouvrait rien.
- **Correction** : une vue **Chapter Info**, ouverte par l'appui long sur
  un chapitre, dans la bibliothèque comme dans Up next : livre, auteur,
  rang (« 2 of 13 »), début dans le fichier pour un chapitre interne,
  durée, état (Not started, temps restant suivi en direct, Played), puis
  le fichier qui le porte : nom, format, débit, fréquence, taille. Les
  lignes techniques sont partagées avec Track Info. Le menu d'Up next en
  mode livre perd Remove, Move et Reshuffle, qui portaient sur des index
  de playlist et non sur des chapitres (pour un livre d'un seul fichier,
  Remove aurait retiré le livre entier) ; Rating reste sur le chapitre
  en cours.
- **Résultat** : vérifié au simulateur sur les deux types de livres :
  M4B à chapitres internes (« 2 of 13 », Starts At 4:22, AAC) et livre
  MP3 à un fichier par chapitre (« 1 of 3 », MP3 64 kbps) ; depuis Up
  next, le chapitre en cours affiche son temps restant, les autres
  n'offrent que Chapter Info, Save as Playlist et Pause After.

### Up next : Move aussi sur la piste en cours
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : Move manquait au menu des pistes d'Up next.
- **Cause** : il n'était offert qu'aux pistes autres que celle en cours
  — or Up next s'ouvre sélectionné sur elle, son menu ne proposait que
  Rating et Track Info.
- **Correction** : Move sur toute ligne dès que la liste en compte deux ;
  `playlist_move` du cœur sait déplacer la piste en cours sans couper la
  lecture. Remove reste réservé aux autres pistes.
- **Résultat** : au simulateur, la piste en cours descendue d'un cran
  continue de jouer, l'en-tête passe à « 2 of 2 ».

### Accueil : le panneau droit restait vide après le démarrage
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : les panneaux de droite (compteurs Music, podcast en
  cours, livre en cours) étaient souvent vides, surtout pour Podcasts
  et Audiobooks ; entrer dans une section et revenir les remplissait.
- **Cause** : l'accueil lit ses chiffres une seule fois à l'ouverture ;
  au démarrage (et au retour d'USB), la base de données n'est pas
  encore prête à ce moment-là, et rien ne relançait la lecture ensuite.
  Second trou : un livre jamais commencé n'affichait que « N books »,
  alors que les podcasts montrent déjà l'épisode le plus récent à
  défaut d'un épisode entendu.
- **Correction** : l'accueil surveille la base (toutes les demi-
  secondes, tant qu'elle n'était pas prête) et relit ses chiffres dès
  qu'elle l'est ; et à défaut d'un livre entendu, le dernier ajouté
  tient la place — pochette, titre, auteur et durée totale (sans
  « left », rien n'est entamé), au-dessus du compte de livres.
- **Résultat** : au simulateur, base supprimée puis restaurée et champs
  d'écoute remis à zéro : au boot le panneau est vide, il se remplit
  seul quatre secondes plus tard sans quitter l'accueil ; Podcasts
  montre l'émission la plus récente et « 13 unplayed », Audiobooks le
  dernier livre ajouté puis, états d'écoute restaurés, le livre en
  cours avec son temps restant comme avant. Confirmé sur l'appareil.
- **Suite** (signalée sur l'appareil) : livres marqués « Finished », le
  panneau gardait « 2 min left ». Mark Finished / Unfinished ne relisait
  pas le panneau (le marquage d'un épisode, lui, le faisait), et un
  livre fini y affichait « 0 min left ». Le marquage relit maintenant le
  panneau, et un livre sans rien à écouter y lit « Finished ». Vérifié
  au simulateur dans les deux sens : Unfinished sur le dernier livre
  entendu → le dernier ajouté prend la place ; Finished → « Finished ».

### Pochettes mélangées : des clés partageaient la même case du cache
- **Portée** : interface. `apps/shell/shell.c` ; `fsync` ajouté à l'API
  plugin (`apps/plugin.h`, `apps/plugin.c`).
- **Constat** : malgré la correction des clés puis celle des chemins
  recyclés, deux livres « Alice » aux pochettes volontairement
  différentes affichaient la même ; les albums touchés changeaient d'un
  redémarrage à l'autre.
- **Cause**, lue directement dans le cache de l'iPod : **10 cases
  partagées par 23 clés** dans `art.idx` (l'index est sain par
  construction : une case neuve par pochette ; il ne peut pas en
  produire). Après un arrêt non propre, les données non vidées sur le
  disque raccourcissent `art140/art32.dat` ; au boot suivant, les
  entrées au-delà sont écartées et leurs cases **réattribuées** à de
  nouvelles clés ; au boot d'après, les fichiers ayant regrossi, les
  vieilles entrées toujours dans `art.idx` **ressuscitent** en pointant
  sur les pixels d'autrui. `art_check` réécrivait ensuite la case
  partagée avec la source de la dernière clé vérifiée : d'où la
  rotation aléatoire entre sessions.
- **Correction**, deux couches :
  1. **Ordre d'écriture garanti** : `fsync` des deux fichiers de données
     avant l'entrée d'index, puis `fsync` de l'index — une entrée sur le
     disque pointe toujours sur des pixels déjà écrits ;
  2. **Réparation au boot** : le dernier écrivain d'une case la possède ;
     les prétendants antérieurs sont écartés, les tombstones purgés, et
     l'index est récrit compacté pour que rien d'écarté ne ressuscite.
- **Résultat** : au simulateur, un index aliasé à la main (entrée
  ancienne pointée sur la case d'une clé récente, plus 3 cases déjà
  partagées par les arrêts brutaux du sim) ressort du boot avec zéro
  case partagée (98 entrées → 91) ; les clés écartées se redécodent à
  l'affichage. Les deux « Alice » montrent enfin leurs pochettes
  distinctes : le M4B la sienne, embarquée (atome `covr` que ffprobe ne
  signale pas), la version MP3 son cover.jpg sur l'appareil.

### Pochettes mélangées : le chargeur lisait des chemins recyclés
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : pochettes échangées entre albums sans rapport (« Familiar »
  d'Agnes Obel affichée pour « Adiemus »), au hasard d'un redémarrage à
  l'autre, partout en 32/140 px (listes, NP, Up next) ; seule la version
  240 px de l'accueil finissait juste. Déjà vu sur les playlists.
- **Cause** : les demandes du chargeur (`struct artwant`) gardaient un
  pointeur `path` vers les chaînes des arenas de colonnes. `queue_fill`
  recycle son arena puis fait des E/S disque (yields) : le chargeur
  consommait alors des demandes de l'image précédente dont la chaîne
  venait d'être écrasée par le chemin d'une autre piste. Il décodait la
  pochette de cette piste et l'écrivait **au cache disque sous la clé de
  la ligne d'origine** — d'où la persistance et l'aléa (ça dépend de la
  chaîne réécrite au même offset). Le héros 240 px part du chemin stable
  de la piste en cours, donc correct. Les clés (album ⊕ artiste, corrigées
  le 20/12) n'étaient pas en cause.
- **Correction** : chaque demande possède son chemin (`char path[MAX_PATH]`
  copié par `want_set()` au moment où l'écran demande la pochette, tant
  que la chaîne de la ligne dessinée est valide). `want_hero` pareil ;
  ~4 Ko de statique en plus.
- **Résultat** : vignettes correctes au simulateur (liste des albums,
  Up next, défilement). Les entrées déjà empoisonnées du cache de
  l'appareil se soignent seules : `art_check` revérifie la signature de
  la source une fois par session et redécode en cas d'écart.

### Panic « invalid handle unpin: 0 » au branchement USB
- **Portée** : générique. `apps/tagcache.c`, `apps/tree.c`, `5d7995a`.
- **Cause** : au branchement USB, `tree_flush()` libérait le cache RAM de la
  base depuis le thread principal. Pendant ce temps, le thread de la base
  pouvait être en train de le charger, avec le handle épinglé pendant les
  lectures disque. Le chargeur désépinglait alors le handle 0.
- **Correction** : le thread de la base libère lui-même son cache sur
  `SYS_USB_CONNECTED`, avant d'en accuser réception.
- **Résultat** : plus de panic sur trois branchements juste après un
  redémarrage, sur l'iPod.

### Panic de mémoire quand la lecture démarre pendant un commit de la base
- **Portée** : générique. `9f40eed`.
- **Cause** : le commit emprunte toute la RAM libre. Le tampon audio ne
  trouvait plus de place, d'où un panic, et le commit, jamais terminé,
  recommençait à chaque démarrage.
- **Correction** :
  - lancer ou reprendre une playlist attend la fin du commit derrière une
    barre de progression ;
  - MENU le reporte au démarrage suivant ;
  - si l'allocation échoue malgré tout, la lecture écarte le commit et
    réessaie pendant 5 s.

### Écran de panic lisible et conservé
- **Portée** : 6G. `1df8149`.
- **Corrections** :
  - interruptions coupées, `lcd_update` ne prend plus de verrou et attend
    son transfert sur le matériel : aucun autre thread ne redessine
    par-dessus ;
  - un panic dans un gestionnaire d'interruption ne touche plus à
    l'horloge ni au disque : leurs verrous provoquaient un nouveau panic,
    en boucle jusqu'à épuiser la pile ;
  - l'écran est gardé dans une zone que le démarrage n'efface pas, puis
    écrit dans `/.rockbox/panic.txt` au démarrage suivant
    (`HAVE_PANIC_RECORD`).

### Diagnostic de « abandon ship! »
- **Portée** : générique. `firmware/kernel/thread.c`, `c8c6b36`.
- Le message nomme désormais les threads bloqués sur un objet que détient
  le thread qui se termine. `install.sh` garde le `rockbox.elf` de chaque
  build installé pour décoder les adresses. Cause du panic « dircache »
  pas encore trouvée (voir BACKLOG).

### Touches de l'écran rapide transmises à la lecture
- **Portée** : générique. `apps/action.c`, `e922dfb`.
- **Cause** : lecture/pause, précédent et suivant agissent au relâchement.
  Un écran qui donnait un autre sens à la touche voyait donc les deux
  actions : activer la lecture aléatoire dans l'écran rapide changeait
  aussi de piste.
- **Correction** : l'écran qui reçoit l'appui garde la touche ; son
  relâchement ne déclenche plus l'action de lecture.

### Confirmation avant de retirer une piste de Up next
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : Remove sortait la piste de la file d'attente tout de
  suite, sans retour en arrière possible, alors que toutes les autres
  actions destructives demandent confirmation.
- **Correction** : le menu se change en question, Cancel d'abord et
  sélectionné, Remove dessous, comme Delete Playlist et Remove from
  Playlist.
- **Résultat** (simulateur) : Cancel ramène à la file, qui garde ses 3
  pistes ; Remove la ramène à 2.

### Pochette de la piste en cours chargée dès le changement de piste — retiré
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** : le panneau de l'accueil montre la pochette en 240 px.
  Elle n'était demandée qu'au moment où l'accueil la dessinait : en
  attendant, c'est la version 140 px agrandie qui s'affichait, donc
  floue.
- **Tentative** : `hero_prefetch()`, à la fin de chaque image, demandait
  la pochette de la piste en cours. Trois versions, trois régressions sur
  l'appareil : pochettes de podcasts jamais nettes, puis tout le
  chargement des pochettes ralenti à 4-5 s, puis plus de 10 s avant
  l'affichage de la liste Music › by album — alors même que le chargeur
  prenait cette demande en dernier. Rien de tout cela n'est reproductible
  au simulateur, dont le disque est un dossier de l'ordinateur.
- **Décision** : retiré. L'accueil garde la version 140 px agrandie le
  temps que la 240 px se décode. L'item retourne au backlog avec ce qui a
  été appris : la demande au changement de piste doit venir du cœur de la
  lecture, pas d'une demande répétée à chaque image, et toute reprise de
  ce chantier se mesurera sur l'appareil, pas au simulateur.

### SELECT sur la piste en cours, et retour à Now Playing après un redémarrage
- **Portée** : interface. `apps/shell/shell.c`.
- **Constat** (sur l'iPod) :
  - dans une liste de Music, Podcasts ou Audiobooks, SELECT sur la piste
    déjà en cours créait une file neuve et relançait la piste depuis le
    début ;
  - depuis l'accueil, MENU ramenait à Now Playing quand une file
    tournait, mais ne faisait rien après un redémarrage, alors que
    l'entrée « Resume » était là.
- **Cause** : `enter()` créait la file sans regarder ce qui jouait ; le
  retour à Now Playing ne testait que `playing_id3()`, pas l'état de
  reprise.
- **Correction** : dans les listes de pistes, d'épisodes et de pistes de
  playlist, le chemin de la ligne est comparé à celui de la piste en
  lecture ; s'ils sont les mêmes, Now Playing s'ouvre et la file n'est pas
  touchée (ce que faisaient déjà les livres). `np_resume_open()` ouvre
  Now Playing dès qu'une reprise est possible et l'arme ; l'entrée de
  l'accueil et le retour par MENU passent tous deux par elle.
- **Résultat** (simulateur) : SELECT sur la piste en cours ouvre Now
  Playing à 0:17 d'une lecture commencée à 0:05, sans coupure ; SELECT sur
  une autre piste la lance comme avant ; MENU depuis l'accueil après un
  redémarrage ouvre Now Playing et reprend la lecture.

### Fondus sur une pochette ou une sélection
- **Portée** : interface. `apps/shell/shell.c`, `5472880038`, `893368bbd3`.
- **Constat** (simulateur, animations ralenties 40 fois) : en fermant Now
  Playing, les libellés de l'accueil revenaient en lettres pâles par-dessus
  la pochette qui s'effaçait. Leur encre était mélangée vers la couleur de
  fond au lieu d'être transparente.
- **Recherche** : transitions passées en revue image par image (accueil et
  Now Playing dans les deux sens, albums, file d'attente, menu de piste,
  écran rapide, égaliseur). Deux fondus seulement passent sur une image :
  - les libellés de l'accueil ;
  - les lignes de l'égaliseur, ouvert depuis l'écran rapide par-dessus Now
    Playing. Le texte de la ligne sélectionnée y tendait en plus vers le
    fond au lieu de la sélection.
- **Correction** : ces textes passent par `text_a`, qui mélange chaque
  pixel de lettre à ce qui est dessous. Les autres fondus opaques restent :
  sur un fond uni, ils donnent la même image pour moins de calcul.
- **Signalé ensuite** (sur l'iPod) : en revenant de Custom, les fréquences
  sous les curseurs restaient opaques sur la dernière ligne de la liste,
  sélectionnée. Même cause ; corrigé de la même façon. L'axe des deux vues
  est aussi devenu la couleur du texte à 1/8 sur ce qui est dessous, au
  lieu d'une teinte fixe.
- **Résultat** : plus de lettres pâles sur la pochette ni sur la sélection
  (vérifié image par image au simulateur) ; texte au repos inchangé
  (`text_a` à pleine opacité appelle `text`).

### Barres de progression qui clignotaient
- **Portée** : générique. `acf53ce`, `d82454e`.
- **Causes** :
  - `splashf` marque l'écran à redessiner : le menu passait par-dessus à
    chaque interrogation ;
  - le compte des étapes du commit (9) était plus petit que le nombre réel
    (10 index de chaînes, plus les index numériques).
- **Correction** : les barres utilisent `splash_progress` et le vrai nombre
  d'étapes.

### Niveau de batterie qui chutait au branchement du chargeur
- **Portée** : générique. `firmware/powermgmt.c`, `a7e67b2`.
- **Corrections** :
  - la hausse de tension en charge est mise à l'échelle de la capacité
    réglée, puisqu'une plus grosse batterie monte moins ;
  - en charge, le niveau ne descend plus : il n'y a plus de chute de 90 %
    à 62 % au branchement.

## Audio

### Volume jusqu'à −80 dB et vrai silence à 0 %
- **Portée** : 6G. `firmware/drivers/audio/cs42l55.c`, `b091f3f`,
  `9bdfb94613`.
- **Constat** : à 0 %, un murmure restait audible ; 1 % était déjà trop fort
  pour s'endormir.
- **Correction** :
  - sous −40 dB, le volume numérique (pas de 0,5 dB) prend le relais de
    l'ampli casque, dont les derniers crans sont irréguliers ;
  - l'échelle descend à −80 dB ;
  - à 0 %, l'ampli est coupé et le volume numérique mis à −102 dB, avec la
    coupure à l'atténuation maximale comme le demande la fiche technique.
- **Résultat** : validé à l'oreille sur l'iPod.

### Volume Leveling ne monte plus le volume global
- **Portée** : générique. `lib/rbcodec/dsp/compressor.c`, `9bdfb94613`.
- **Cause** : le gain de rattrapage automatique compensait la réduction
  calculée à 0 dB, si bien que le réglage Strong montait l'ensemble
  d'environ 11 dB.
- **Correction** : il compense la réduction à −13 dB, le niveau que le
  détecteur voit le plus souvent sur une musique ou une voix normalisées
  par ReplayGain.
- **Résultat** : le volume perçu ne varie plus avec l'intensité (iPod).

### L'égaliseur ne baisse plus le volume
- **Portée** : générique. `firmware/sound.c`, `25d3ac2`.
- **Cause** : la pré-atténuation du DSP, qui protège les bandes relevées de
  la saturation, faisait baisser le volume.
- **Correction** : le volume analogique du codec remonte d'autant, dans la
  limite du maximum et de la limite de volume réglée.

### ReplayGain
- **Portée** : interface, plus `tools/ipod6g/replaygain.sh`. `c15bd89084`.
- Un seul interrupteur, Sound Check : gain par album, et gain par piste en
  lecture aléatoire. La protection contre la saturation est activée par
  défaut.
- Le script marque la bibliothèque avec rsgain. Presque aucun fichier
  n'avait ces informations.

### Télécommande à un bouton
- **Portée** : 6G. `1d225ce`.
- Un clic : lecture/pause ; deux clics : volume moins ; trois : volume plus.

## Interface

### L'interface remplace le menu principal et l'écran de lecture
- **Portée** : interface. `e8622bd`, puis tous les commits de `apps/shell`.
- **Fonctionnement** :
  - l'interface est dans le cœur (`apps/shell`, `HAVE_SHELL`, iPod 6G
    seulement) ;
  - elle prend l'écran au démarrage et chaque fois que le cœur afficherait
    son menu principal, ses réglages ou l'écran de lecture ;
  - elle garde 2 Mo à elle, ce qui permet de lancer des plugins à côté et
    de la retrouver dans l'état où on l'a laissée.
- **Retiré du cœur** : Shortcuts (`shortcuts.c`), les éléments
  configurables de l'écran rapide, les réglages avancés, le navigateur de
  fichiers et les plugins dans les réglages. Les autres cibles gardent
  leurs écrans.
- **Ajouts du cœur au service de l'interface** :
  - `SYS_USB_STORAGE_STOPPED` / `STARTED` : l'hôte a éjecté le disque
    (`usb_storage.c`, `27aae21`) ;
  - `rolo_progress` : progression du redémarrage après une mise à jour
    (`b212248`) ;
  - les messages du cœur s'affichent en toasts (`splash.c`, `d2d4808`) ;
  - `tagtree_mark_played` (`8a60163`), `piezo_button_beep` (`831f376`).

### Comportements changés à la demande
- Débrancher le casque met toujours en pause ; le seul choix restant est de
  reprendre au rebranchement (`69449cb`).
- Pause After, à usage unique, remplace le mode « single » (`ec1d775`).
- La reprise automatique est activée par défaut pour les livres audio et
  les podcasts (`46e8a4c`).
- Touches à la manière d'Apple, avec le même sens sur tous les écrans
  (`02da97f`).

## Outils de mesure
- **Journal des images** `/.rockbox/frames.txt`, écrit au branchement USB :
  - durée de chaque image ;
  - threads qui ont tourné pendant une image en retard (temps processeur
    par thread, `HAVE_THREAD_CPU_TIME`, `b1ffab4`) ;
  - temps passé dans les interruptions, par source (`3c1be6c`) ;
  - détail de `lcd_update` : verrou, copie, attente, transfert
    (`ba8f61e`).
- **render_bench** : coût du dessin et de l'écran (`4e6126a`).
- **reach.py** (28/12) : ce que le firmware perdrait si une référence
  était coupée. Il refait le ramassage de l'éditeur de liens sur un
  build iPod à une section par fonction (`build-reach`) ; son graphe
  doit retrouver exactement les sections que l'éditeur de liens a
  gardées (7 007 sur 7 803), et il le dit à chaque passage.
  `reach.py without SYM...` chiffre une coupe par fichier avant qu'on
  la fasse, `reach.py why SYM` donne la chaîne qui retient un symbole.
  Premier usage : AUDIT2.md — `shell_screen()` ne rend jamais la
  main, et cinq coupes retirent au moins 101 932 octets de code sur
  853 188 sans toucher à ce qui s'exécute.
- **Retiré** : Settings › General › Development › Test Codec (`53e3a65`)
  et les plugins de test compilés pour l'iPod 6G (`HAVE_TEST_PLUGINS`),
  une fois les mesures finies. Le simulateur compile toujours test_codec ;
  pour une somme de contrôle du DSP, rétablir la section le temps du test
  (`git revert` de ce retrait, non commité).
