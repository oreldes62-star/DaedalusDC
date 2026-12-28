# DaedalusDC

Émulateur **Nintendo 64 pour Dreamcast**, repris et amélioré en 2026.

Base : DaedalusDC R8 de Simpson474 (2008), tiré de Daedalus PSP de StrmnNrmn.
Son HLE d'Azimer / StrmnNrmn (DaedalusX64). Menu repris de DreamPSX.
Police Inter (SIL OFL 1.1).
Licence **GPL v2** (voir `daedalus/copying.txt`).

> **Aucune ROM n'est fournie, ni dans ce dépôt, ni dans les Releases.**
> Utilise uniquement des copies de cartouches que tu possèdes.

## Ce qui a été fait depuis la version de 2008

- Recompilateur MIPS → SH4 (JIT) à blocs étendus, invalidation fine, mémoire de 2,5 Mo en anneau
- Son HLE optimisé, modes Normal / Éco (sans réverbération) / Coupé, réserve de son réglable
- Rendu par le PowerVR : brouillard, découpe alpha (punch-through), fonds précalculés de Zelda,
  rendu hors écran (render-to-texture), tampon d'image conservé (Pokémon Stadium)
- Saut d'images automatique ou régulier (Steady)
- Cache de ROM qui prend toute la mémoire libre, lecture du disque en arrière-plan
- Consoles accélérées (vitesse étalonnée automatiquement) et consoles à 32 Mo reconnues
- Sauvegardes EEPROM / SRAM / FlashRAM sur VMU ou carte SD, états (save states)
- Menu en français : liste des jeux avec jaquettes, favoris, récents, réglages par jeu, pause, À propos

Le détail version par version est dans [CHANGELOG.md](CHANGELOG.md).

## Jeux testés (versions européennes, dans Flycast)

| Jeu | État |
|---|---|
| Super Mario 64 | Jouable, proche de la pleine vitesse en jeu |
| Zelda Ocarina of Time | Jouable, ralentissements (surtout aux changements de scène) |
| Super Smash Bros. | Jouable, quelques défauts graphiques |
| Mario Kart 64 | Démarre et tourne |
| Pokémon Stadium | Jouable ; cercle de l'arène encore déformé, quelques défauts en combat |

Pas encore essayé sur une vraie console.

## Télécharger

Dans le dossier [`releases/`](releases/), une version par sous-dossier (la plus récente : `releases/v31/`) :

- `DaedalusDC_vXX.zip` : le dossier `disque` prêt à remplir, les sources et l'exécutable
- `DaedalusDC_vXX_sans_roms.cdi` : image disque avec le menu, **sans aucun jeu**
  (pour essayer le menu ; pour jouer, il faut fabriquer son propre disque, voir ci-dessous)

## Fabriquer son disque avec ses jeux

Il faut un PC sous Linux (ou Windows avec WSL), Python 3, `genisoimage` et `cdi4dc`
(projet [img4dc](https://github.com/sizious/img4dc)).

```sh
sudo apt install python3 python3-pil genisoimage
```

1. Décompresse `DaedalusDC_vXX.zip`.
2. Mets tes ROMs (`.z64`, `.v64` ou `.n64`) dans `disque/roms/`.
   Tu peux faire des sous-dossiers : le menu réunit tous les jeux dans une seule liste.
3. Fabrique l'image :

```sh
python3 sources/tools/make_cdi.py disque disque/IP.BIN disque/1ST_READ.BIN DaedalusDC.cdi
```

Ajoute `--boxart` pour télécharger les jaquettes en même temps (voir plus bas).

Ensuite :

- **Flycast (PC ou Android)** : ouvre `DaedalusDC.cdi`.
- **GDEMU / carte SD** : copie le `.cdi` dans un dossier numéroté de la carte, comme un jeu Dreamcast.
- **CD-R** : grave le `.cdi` (DiscJuggler, ImgBurn…).

Le nom des ROMs compte pour les jaquettes : garde les noms No-Intro,
par exemple `Super Mario 64 (Europe) (En,Fr,De).z64`.

## Jaquettes et écrans titres

Le menu affiche à côté de la liste :

- `disque/boxart/<nom de la ROM sans extension>.bmp` (jaquette)
- `disque/titles/<nom de la ROM sans extension>.bmp` (écran titre)

Ce sont des BMP 24 bits de 256x256 au plus. Deux façons de les avoir :

- **Automatique** : `python3 sources/tools/fetch_boxart.py disque` les télécharge depuis
  la collection libretro-thumbnails, d'après le nom de la ROM (ou ajoute `--boxart` à `make_cdi.py`).
- **Tes propres images** : mets un PNG ou JPG nommé comme la ROM dans `disque/boxart/`,
  puis lance `fetch_boxart.py` : il le convertit au lieu de télécharger.

Le choix entre jaquettes et écrans titres se fait dans Réglages, « Images des jeux ».

## Menu

- **Liste des jeux** : A joue, Y ajoute aux favoris, L et R passent de tous les jeux aux favoris
  puis aux récents, X ouvre les réglages, B reprend la partie en pause.
- **Pendant le jeu**, L + R + Start : états, capture d'écran (carte SD), réglages, sauvegarde,
  recommencer, retour à la liste. Saut d'images, textures et manette réglés ici ne valent que pour ce jeu.
- Les réglages sont enregistrés sur la VMU dès qu'on quitte l'écran.
- **Réglages, À propos** : version, auteurs, état de la console, rappel des commandes.

La musique est `disque/menu/music.ogg`. Pour la changer, dépose un `music.mp3` (ou `.wav`, `.flac`…)
dans ce dossier ; `make_cdi.py` le convertit (il faut `ffmpeg`). Les thèmes des versions 1 à 29 n'existent plus.

## Commandes

| Manette Dreamcast | N64 |
|---|---|
| Stick | Stick |
| A / B | A / B |
| X | Z |
| Gâchettes | L / R |
| Croix | Boutons C |
| Y maintenu + croix | Croix N64 |
| Start | Start |
| **L + R + Start** | **Menu de l'émulateur** |

Tout se change dans Réglages, Manette.

## Sauvegardes

- **Sauvegarde du jeu** (EEPROM, SRAM, FlashRAM) : écrite toute seule environ 1,5 s après
  que le jeu a sauvegardé, sur la VMU (n'importe quel port) ou sur carte SD
  (`/sd/daedalusdc/saves`).
- **États** : 9 par jeu sur carte SD. Sans carte SD, un seul, gardé en mémoire
  et perdu à l'extinction.

## Compiler

KallistiOS 2.x (gcc 14) avec les kos-ports libvorbis, libogg et zlib :

```sh
make -f Makefile.kos
```

Puis brouiller (`scramble`) l'exécutable en `1ST_READ.BIN` comme pour tout programme sur CD-R.

## Remerciements

StrmnNrmn et l'équipe Daedalus, Simpson474 (DaedalusDC 2008), Azimer (son HLE),
l'équipe KallistiOS, SiZiOUS (img4dc), libretro-thumbnails (jaquettes).
