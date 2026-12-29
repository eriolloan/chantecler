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
constats, dont quinze traités depuis et sortis d'ici, avec celui
trouvé en passant dans `pq_play()`. Restent les deux qui n'ont pas de
filet. Ce que la sonde a réfuté, et ce que l'application a écarté, est
au BACKLOG.md, « Sonde du 29/12 ».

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
  `header_for()`. Seul le critère diffère.
- **Vérifié** : lecture de `pl_reload()` et `pl_sync()` ; les deux
  autres d'après la sonde.
- **Remède** : `load_keep()` prend le critère.
- **Risque** : `pl_sync()` éteint `psel` avant de relire, ce qui doit
  rester de son côté. Filet : `t_told()` ; quatre modules touchés.
- **Sondé** : 29/12, `playlists`.
