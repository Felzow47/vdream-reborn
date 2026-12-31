# VDream pour la Miyoo Mini

Une app V.Smile et V.Smile Baby pour la Miyoo Mini, sur le système d'origine, sans RetroArch ni MAME. Essayée sur une Miyoo Mini MY283.

> **Aucun jeu ni BIOS n'est fourni.** Il faut utiliser vos propres copies.

## Installer

1. Copier le dossier `App` à la racine de la carte SD. Il est dans le fichier `miyoo-mini.zip` des [Releases](https://github.com/Felzow47/vdream-reborn/releases), ou dans `miyoo/build-miyoo` après une compilation.
2. Mettre les jeux (`.bin`) dans `App/VDream/roms`, directement ou rangés dans des sous-dossiers.
3. Mettre les BIOS V.Smile et V.Smile Baby dans `App/VDream/bios`. Leur nom n'a pas d'importance, ils sont reconnus à leur taille, et s'il y en a plusieurs, on choisit dans les réglages. Certains jeux plantent sans eux.
4. Lancer « VDream Reborn » dans les apps de la console.

Pour mettre à jour l'app, copier le nouveau dossier par-dessus l'ancien : les jeux, les parties et les réglages restent.

## Utiliser

- **Liste des jeux** : haut et bas pour choisir, gauche et droite pour changer de page, A pour jouer. Un point jaune signale une partie en cours.
- **Lancer un jeu** : *Reprendre la partie* si une partie est en cours, *Démarrer normalement* avec les intros, ou *Démarrage rapide* pour arriver directement au menu du jeu.
- **L et R** : tous les jeux, ceux de la V.Smile ou ceux de la V.Smile Baby.
- **X** : la liste seule, avec le logo de la console, ou la liste avec un aperçu du jeu choisi.
- **MENU pendant un jeu** : reprendre, sauvegarder et charger (4 emplacements par jeu), réglages, redémarrer la console, quitter le jeu.
- **Quitter un jeu** : *Reprendre plus tard* pour retrouver le jeu exactement au même endroit, ou *Éteindre la console* pour un démarrage normal au prochain lancement. *Se souvenir de ce choix* évite la question, et se change dans les réglages.
- **Redémarrer la console** l'éteint et la rallume. Comme sur la vraie V.Smile, un jeu qui garde la progression la retrouve : « Continuer la partie » dans *Cars*, par exemple.
- **MENU dans la liste** : réglages, ou quitter VDream.
- **Réglages, Sauvegardes** : effacer, jeu par jeu, les sauvegardes faites par les jeux V.Smile eux-mêmes ou celles de l'émulateur (L et R pour changer d'onglet).

| V.Smile | Miyoo Mini | V.Smile Baby | Miyoo Mini |
|---|---|---|---|
| Stick | Croix | Rouge, jaune, bleu, vert | A, B, X, Y |
| Rouge, jaune, bleu, vert | Start, B, X, Y | Orange | R1 |
| OK | A | Nuage | L1 |
| Aide | L1 | Balle | Start |
| ABC | R1 | Quitter | Select |
| Quitter | Select | Modes 1, 2, 3 | Gauche, haut, droite |

Les boutons de chaque console se changent dans les réglages, avec l'image de la vraie manette. On y règle aussi le volume, le son, le BIOS, la langue de la V.Smile (celle du BIOS), l'intro VTech, le compteur FPS et la langue de l'app (français ou anglais).

Quand un jeu ralentit, le son *Juste* garde la bonne hauteur, *Simple* devient plus grave, et *Doux* a moins d'aigus que *Juste*.

## Compiler soi-même

Il faut Python et un terminal `sh` (Git Bash sous Windows) :

```sh
pip install ziglang
sh miyoo/build.sh
```

Si la commande `python3` n'existe pas : `PYTHON=python sh miyoo/build.sh`.

## Fichiers de l'app

- `parties` : les sauvegardes des jeux V.Smile (`-5`), les parties en cours (`-0`) et les emplacements (`-1` à `-4`).
- `demarrage.txt` et les fichiers `-6` de `parties` : ce qui permet le démarrage rapide, refait tout seul au besoin. `reglages.txt` : les réglages. `log.txt` : la vitesse du dernier jeu, toutes les 10 secondes.

## Fonctionnement

- `src/play.c` : le jeu. L'émulation occupe un cœur du processeur, le dessin de l'image et le son occupent l'autre.
- `src/sound.c`, `src/screen.c`, `src/input.c` : `/dev/dsp`, `/dev/fb0`, `/dev/input`.
- `src/menu.c`, `src/draw.c` : l'interface. Ses lettres et ses images sont dans `interface.bin`, fait par `tools/make_assets.py`.
- Le cœur V.Smile est celui de la version PC, avec `VSmile_SetSlices` en plus : l'interpréteur avance par petits paquets, saute les boucles d'attente et exécute le reste dans une boucle rapide (`core/vsmile/cpu_run.h`).
