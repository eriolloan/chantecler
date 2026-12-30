# Principes de l'interface (iPod 6G)

Les règles qui valent pour tous les écrans, chacune avec sa raison. Une
décision propre à un seul écran reste sous son point dans `BACKLOG.md`.
Avant de coder une nouvelle vue ou un nouveau menu, vérifier qu'elle suit
ces règles ; pour s'en écarter, changer d'abord la règle ici.

## Peu de réglages

Un comportement bien choisi plutôt qu'une option. Un réglage n'est ajouté
que si deux usages réels s'opposent.

## Fermer une vue ramène à l'écran d'avant, tel qu'il était

Même liste, même ligne sélectionnée, même défilement. Un menu, le clavier,
une question se referment sans rien laisser derrière eux.

## Les touches

Le guide auquel l'interface doit coller (décidé le 29/12). Ce qui n'y
est pas encore est au `BACKLOG.md`, « Le guide des touches ».

- **PREV et NEXT sont à la lecture, sur tous les écrans.** Un appui
  bref change de piste dans la file en cours sans quitter l'écran où
  l'on est : NEXT la suivante ; PREV reprend la piste à son début, et
  passe à la précédente au deuxième appui, ou dans les deux premières
  secondes. Maintenus : retour et avance rapides dans la piste, de plus
  en plus vite. Là où la barre de progression ne se voit pas, Now
  Playing s'affiche le temps de l'appui, et l'écran d'avant revient au
  relâchement.
- **PLAY est à la lecture aussi, selon ce qui est sélectionné.** Une
  lecture en cours, sur n'importe quel écran : pause ou reprise. Rien
  en cours et un élément jouable sélectionné (piste, album, playlist,
  artiste) : il est lancé. Rien en cours, élément non jouable : sans
  effet. Maintenu : Now Playing s'ouvre dès que l'appui est long, c'est
  le signe qu'on peut lâcher (depuis Now Playing : Up next) ; tenu six
  secondes, l'iPod s'éteint.
- **La molette est le seul contrôle qui change de rôle.** Dans les
  menus et les listes elle fait défiler, jamais le volume. Dans Now
  Playing elle règle le volume ; SELECT ouvre la recherche dans la
  piste, où elle déplace, et SELECT maintenu les chips (Shuffle,
  Repeat, Speed), où elle change la valeur. La note se donne dans le
  menu d'Up next.

Quatre écrans gardent PREV et NEXT, parce qu'ils y déplacent le focus
et que rien d'autre ne le ferait : le quick screen et les chips (la
case), la courbe Custom de l'Equalizer (la bande), le clavier (le
curseur). Une rangée soulevée dans une playlist garde tous les
boutons le temps du déplacement. Partout ailleurs ils sont à la
lecture.

## Libellés en anglais, écrits en dur

## Confirmer ce qui ne se défait pas

Une action d'un menu contextuel qui efface des données de l'utilisateur
sur le disque (un fichier, une ligne d'une playlist) est demandée deux
fois : le menu se change en deux lignes, **Cancel**, sélectionnée, puis
l'action en toutes lettres (« Delete Playlist », « Remove from Playlist »).
MENU ou Cancel ramène à la liste sans rien faire. Remove dans Up next se
demande de la même façon depuis le 19/12 : la file d'attente n'est pas un
fichier, mais rien ne la refait.

Pas de confirmation pour ce qui se refait en un geste : Mark Played, Move
(MENU annule pendant le déplacement).

Raison : sur l'iPod, un clic ou un glissement du pouce sur la molette part
facilement, et il n'y a pas d'annulation après coup.
