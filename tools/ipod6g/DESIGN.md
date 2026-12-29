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
