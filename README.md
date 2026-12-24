# DaedalusDC

Émulateur **Nintendo 64 pour Dreamcast**, repris et amélioré en 2026.

Base : DaedalusDC R8 de Simpson474 (2008), tiré de Daedalus PSP de StrmnNrmn.
Son HLE d'Azimer / StrmnNrmn (DaedalusX64). Interface reprise de DreamAdvance / snes-dc.
Licence **GPL v2** (voir `daedalus/copying.txt`).

> **Aucune ROM n'est fournie, ni dans ce dépôt, ni dans les Releases.**
> Utilise uniquement des copies de cartouches que tu possèdes.

## Ce qui a été fait depuis la version de 2008

- Recompilateur MIPS → SH4 (JIT) à blocs étendus, invalidation fine, mémoire de 2,5 Mo en anneau
- Son HLE optimisé, modes Normal / Éco (sans réverbération) / Coupé, réserve de son réglable
- Rendu par le PowerVR : brouillard, découpe alpha (punch-through), fonds précalculés de Zelda,
  rendu hors écran (render-to-texture), tampon d'image conservé (Pokémon Stadium)
- Saut d'images automatique ou régulier (Steady)
- Cache de ROM qui prend toute la mémoire libre, lecture anticipée
- Sauvegardes EEPROM / SRAM / FlashRAM sur VMU ou carte SD, états (save states)
- Menu complet : liste des jeux, jaquettes, 8 thèmes avec musique, réglages par jeu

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

Dans le dossier [`releases/`](releases/), une version par sous-dossier (la plus récente : `releases/v21/`) :

- `DaedalusDC_vXX.zip` : le dossier `disque` prêt à remplir, les sources et l'exécutable
- `DaedalusDC_vXX_sans_roms.cdi` : image disque avec le menu et les thèmes, **sans aucun jeu**
  (pour essayer le menu ; pour jouer, il faut fabriquer son propre disque, voir ci-dessous)

## Fabriquer son disque avec ses jeux

Il faut un PC sous Linux (ou Windows avec WSL), Python 3, `genisoimage` et `cdi4dc`
(projet [img4dc](https://github.com/sizious/img4dc)).

```sh
sudo apt install python3 python3-pil genisoimage
```

1. Décompresse `DaedalusDC_vXX.zip`.
2. Mets tes ROMs (`.z64`, `.v64` ou `.n64`) dans `disque/roms/`.
   Tu peux faire des sous-dossiers : le menu les affiche comme des dossiers.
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

Dans la liste des jeux, **X** passe de la jaquette à l'écran titre et **Y** ajoute un jeu aux favoris.

## Thèmes

Chaque thème est un dossier `disque/themes/<Nom>/` qui contient :

| Fichier | Rôle |
|---|---|
| `Main.bmp` | fond du menu principal |
| `Options.bmp` | fond des options, manettes et thèmes |
| `RomSelect.bmp` | fond de la liste des jeux |
| `Loading.bmp` | écran de chargement |
| `splash.bmp` | écran au démarrage |
| `folder.bmp`, `rom.bmp` | petites icônes de la liste |
| `theme.xml` | position et couleur des textes, des menus et de la jaquette |
| `music.ogg` | musique des menus (facultatif) |

Les fonds sont des BMP 24 bits de 320x240 (agrandis à l'écran).

**Créer un thème à partir de tes images** (captures d'écran, dessins…) :

```sh
python3 sources/tools/make_theme_from_images.py MonTheme image1.png image2.png --music musique.mp3 --cd disque
```

Avec une seule image, tous les écrans l'utilisent ; avec plusieurs, elles servent dans l'ordre
au menu principal, aux options, à la liste des jeux, au démarrage et au chargement.

**Changer seulement la musique** : dépose un `music.mp3` (ou `.wav`, `.flac`…) dans le dossier
du thème ; `make_cdi.py` le convertit en `music.ogg` (il faut `ffmpeg`).

Pour régler finement les textes, copie `theme.xml` d'un thème existant et modifie
les coordonnées (écran de 640x480) et les couleurs (RRGGBB).

Le thème se choisit dans le menu, écran Themes.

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

Tout se change dans le menu Controller.

## Sauvegardes

- **Sauvegarde du jeu** (EEPROM, SRAM, FlashRAM) : écrite toute seule environ 1,5 s après
  que le jeu a sauvegardé, sur la VMU (n'importe quel port) ou sur carte SD
  (`/sd/daedalusdc/saves`).
- **États** : 9 par jeu sur carte SD. Sans carte SD, un seul, gardé en mémoire
  et perdu à l'extinction.

## Compiler

KallistiOS 2.x (gcc 14) avec les kos-ports libparallax, libkmg, libvorbis, libogg et zlib :

```sh
make -f Makefile.kos
```

Puis brouiller (`scramble`) l'exécutable en `1ST_READ.BIN` comme pour tout programme sur CD-R.

## Remerciements

StrmnNrmn et l'équipe Daedalus, Simpson474 (DaedalusDC 2008), Azimer (son HLE),
l'équipe KallistiOS, SiZiOUS (img4dc), libretro-thumbnails (jaquettes).
