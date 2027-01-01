# Chantier : le lancement et le fil des pochettes

Prompt autoporteur pour ouvrir le chantier. Tout est mesuré sur
l'appareil (iPod 6G) ; les relevés cités sont dans `readings/`.

## Le problème, chiffré

Le corps d'un lancement (faire la file, démarrer la piste) tourne sur
le fil des pochettes (`art_tid`) : `launch_job()` est servi par la
passe de ce fil (`art.c`, « the launch »), et la boucle ne le rattrape
que par `launch_run()`. La file d'attente partagée coûte dans les deux
sens :

- **Relevé `frames-20270101b.txt`** (second branchement du 01/01) : la
  passe du lancement tient le fil 683 ms ; au même instant une
  pochette **du cache** attend 730 ms (budget 500, `cover_late=2`) ;
  premier lancement sur piste 1 680 ms (budget 1 600).
- **Relevé `frames-20270101f.txt`** (sixième branchement) : l'inverse —
  un décodage de pochette de **4 822 ms** (la pochette neuve de la
  session) devant le lancement depuis le silence : **4 400 ms avant le
  premier son** (budget 1 000), alors que la passe du lancement même
  fait 364 ms. Même relevé : 170 ms de `handle` dans l'appui qui ferme
  Up next (gel de 186 ms) — la part de la boucle.

## Les trois fiches du même mouvement (FINDINGS.md)

- **`queue_new()`** (défaut, sondé 29/12) : depuis le fil des
  pochettes, `snd_start()` écrit `ui.art_hold` contre le commentaire
  de `struct shell_ui` ; `pq_capture()`, quand rien ne joue, appelle
  `resume_find()` (lectures disque pendant que la boucle dessine) ; le
  même chemin peut dessiner un toast du cœur depuis ce fil
  (`toast_still()`). Remède proposé : relever la file précédente sur
  la boucle, à l'appui, avant de confier le lancement.
- **`snd_start()`** (sonde B) : `ui.art_hold` levée avec la mesure du
  départ, ne retombe que par `snd_armed()`/`snd_expired()` — un départ
  qui ne sonne jamais retient les décodages trente secondes. La garde
  d'armement est épelée deux fois (`queue_new()`, la reprise de
  `run()`) et absente au troisième site, `launch_run()` : la fusion
  dans `snd_start()` même appartient au chantier ; au site du
  lancement elle changerait quel armement est mesuré. Remède : que la
  garde ait sa propre échéance.
- **`home_refresh()`** (défaut) : `resume_find()` dans l'appui qui
  ramène à l'accueil — 337,9 puis 399,9 ms mesurés (playlist ~328) ;
  le pire gel du second branchement (398 ms à l'ouverture de Now
  Playing au boot, tampon vide) est de la même famille. Remède : la
  voie de `np_resume_open()` — après l'image, la transition finie.

## L'architecture, les symboles

- `apps/shell/launch.c` : les phases `LP_IDLE → LP_ASKED → LP_SENT →
  LP_BUSY → LP_RAN/LP_FAILED` ; la boucle possède `LP_ASKED`,
  `launch_job()` (le fil des pochettes) prend `LP_SENT`,
  `launch_run()` (la boucle) rattrape et montre l'échec
  (`play_failed()`). `snd_start()` y vit aussi.
- `apps/shell/queue.c` : `queue_new()` (fait la file), `pq_capture()`
  (relève la précédente), `pq_swap()` (l'échange), `resume_find()` en
  aval. Tests hôte `tools/ipod6g/tests/t_queue.c` (cas d'échange et de
  fenêtres, vus en échec correctifs débranchés).
- `apps/shell/art.c` : la passe du fil (`launch_job()` servi entre les
  décodages) ; `ui.art_hold` consulté à plusieurs portes.
- `apps/shell/shell.c` : les appels `launch_run()` de la boucle, la
  retombée d'`ui.art_hold`, `snd_start('r')` à la reprise.

## Les pistes, sans trancher d'avance

1. La part boucle (sûre) : `pq_capture()`/la relève de la file à
   l'appui, avant de confier le lancement (le remède de la fiche) ;
   la garde de `snd_start()` avec sa propre échéance ; la fusion des
   trois gardes d'armement.
2. L'ordonnancement du fil : un décodage de plusieurs secondes ne se
   préempte pas — soit le découper (céder entre les étapes), soit
   sortir le corps du lancement de ce fil. Mesurer d'abord pourquoi ce
   décodage fait 4,8 s (contention du disque avec le remplissage du
   tampon audio, vraisemblable).
3. `home_refresh()` suit la voie déjà écrite de `np_resume_open()`.

## Les règles de la maison qui s'appliquent

- Décision 22 : pas de parcours de la carte sur la boucle.
- Décision 35 : écrire à côté puis renommer.
- Décision 40 : pas de dessin d'ensemble de la préséance — des
  correctifs un par un.
- Le graphe des modules est au cliquet (`tools/ipod6g/deps.py check`,
  `bless` après lecture du périmètre) ; pas de paire nouvelle sans
  nécessité.

## Les filets

- Portes : `tools/ipod6g/check.sh` (sim, device, tests hôte, deps,
  docs, diff) ; scénarios pixel `queue`, `queue-disk`, `launch`,
  `skip`, `wind`, `home` — deux passages.
- Tests hôte : `t_queue.c` (l'échange, les fenêtres), à étendre aux
  nouveaux cas vus en échec d'abord.
- L'appareil tranche : les clés `sound_silence_max_ms`,
  `sound_over_max_ms`, `launch_*`, `cover_wait_max_ms`, `cover_late`,
  `freezes` du prochain relevé d'écoute **avec une pochette neuve**
  (c'est elle qui déclenche le décodage long). Brancher sans
  redémarrer après l'écoute : le journal est réécrit à chaque boot.

## L'acceptation

- Un lancement depuis le silence sonne sous le budget (1 000 ms) même
  avec un décodage de pochette en vol.
- L'appui qui ferme Up next rend la main sous 100 ms.
- Aucun scénario pixel ne bouge ; les cas nouveaux de `t_queue.c` vus
  en échec avant correctif.
- Les entrées CHANGES.md correspondantes, les fiches sorties de
  FINDINGS.md, le compte rendu au BACKLOG ; « Appareil : à
  confirmer » jusqu'au relevé.
