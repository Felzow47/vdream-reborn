# VDream pour la Miyoo Mini

Petite app V.Smile pour la Miyoo Mini, sur le système d'origine, sans RetroArch ni MAME. C'est un essai : elle lance un jeu directement, sans menu. Essayée sur une Miyoo Mini MY283.

*Cars* tourne entre 52 et 54 images par seconde en jeu, à un peu moins de 90 % de la vitesse normale.

> **Aucun jeu ni BIOS n'est fourni.** Il faut utiliser vos propres copies.

## Compiler

Il faut Python et un terminal `sh` (Git Bash sous Windows) :

```sh
pip install ziglang
sh miyoo/build.sh
```

Si la commande `python3` n'existe pas : `PYTHON=python sh miyoo/build.sh`.

## Installer

1. Copier le dossier `build-miyoo/App` à la racine de la carte SD.
2. Mettre les jeux V.Smile (`.bin`) dans `App/VDreamTest/roms`.
3. Mettre le BIOS V.Smile dans `App/VDreamTest/bios`, sous le nom `vsmile.bin` : certains jeux plantent sans lui.
4. Lancer « VDream Test » dans les apps de la console.

## Utiliser

- Au premier lancement, l'app demande d'appuyer sur chaque bouton.
- **Bouton quitter** (ou MENU) : ferme l'app. Maintenu 2 secondes, il relance le réglage des boutons.
- **Quitter maintenu + gauche ou droite** : change le son. *Juste* garde la bonne hauteur quand le jeu ralentit, *Simple* devient plus grave, *Doux* a moins d'aigus.
- `log.txt`, dans le dossier de l'app, note la vitesse toutes les 5 secondes.

## Fonctionnement

- `main.c` contient toute l'app : écran (`/dev/fb0`), son (`/dev/dsp`), boutons (`/dev/input`).
- L'émulation occupe un cœur du processeur, le dessin de l'image et le son occupent l'autre.
- Le cœur V.Smile est celui de la version PC, avec `VSmile_SetSlices` en plus : l'interpréteur avance par petits paquets et saute les boucles d'attente.
