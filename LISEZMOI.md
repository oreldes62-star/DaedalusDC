# DaedalusDC, version de travail 8

Emulateur Nintendo 64 pour Dreamcast. Base : DaedalusDC R8 de Simpson474 (2008),
d'apres Daedalus PSP de StrmnNrmn. Son HLE d'Azimer / StrmnNrmn (DaedalusX64).
Interface de DreamAdvance / snes-dc. Licence GPL v2. Aucune ROM n'est incluse.

## Commandes en jeu (modifiables : menu Controller)
Stick : stick / A : A / B : B / X : Z / gachettes : L et R / Start : Start
Croix : boutons C ; Y maintenu + croix : croix N64
**L + R + Start : menu**

## Menu
- Liste des jeux (`/cd/roms`), recents, favoris (Y), jaquettes, 8 themes avec musique
- Options : saut d'images, textures lissees ou non, scanlines, son, images/s,
  sauvegarde automatique, Controller Pak, recompilateur ou interpreteur
- En jeu : etats (save states), capture (carte SD), reglages par jeu, reset, retour au menu

## Sauvegardes
- Sauvegarde du jeu (EEPROM, SRAM, FlashRAM) : ecrite toute seule environ 1,5 s apres le jeu,
  sur la premiere VMU (2 blocs pour Mario 64) ou sur carte SD (`/sd/daedalusdc/saves`).
- Etats : 9 par jeu sur carte SD. Sans carte SD, un seul, garde en memoire : il est
  perdu a l'extinction (trop gros pour une VMU, environ 1,5 Mo).

## Faire son disque
Mettre ses ROMs (.z64 .v64 .n64) dans `disque/roms`, puis :
`python3 sources/tools/make_cdi.py disque disque/IP.BIN disque/1ST_READ.BIN daedalus.cdi`
(il faut genisoimage et cdi4dc ; `--boxart` telecharge les jaquettes)

## Limites connues
- Teste seulement dans Flycast (Super Mario 64, Zelda Ocarina of Time, Super Smash Bros.,
  Mario Kart 64 et Pokemon Stadium, versions europeennes). Pas encore sur une vraie console.
- Pokemon Stadium ne demarre pas encore : ecran noir, il attend une reponse d'un
  peripherique au tout debut (non identifie).
- Smash Bros. : plateau de la table de l'intro sans son damier.
- Zelda tourne a environ 75-90 % de la vitesse dans l'intro ; le son (environ 30 %
  du temps de calcul) hache quand le jeu ralentit.
- La tete de Mario de l'ecran titre tourne a environ 70 % de la vitesse : le son y hache.
  En jeu (chateau, eau) : environ 100 %.
- La carte SD et le Controller Pak n'ont pas pu etre testes.
- FlashRAM verifiee avec une ROM de test seulement (aucun vrai jeu essaye).
  Une sauvegarde FlashRAM prend quelques blocs de VMU (128 Ko compresses).

## Compiler
KallistiOS (gcc 14) avec libparallax, libkmg, libvorbis, libogg et zlib (kos-ports) :
`make -f Makefile.kos`

## Nouveautes de la version 4
- FlashRAM (Paper Mario, Majora's Mask, Pokemon Stadium... selon daedalus.ini)
- Limiteur de vitesse corrige : quand la console est en retard, elle ne
  s'arrete plus sur les images legeres (ecran titre : 65 % -> environ 70 %)

## Nouveautes de la version 5
- Jeux a puce CIC-6103 / 6106 (Super Smash Bros., Banjo-Kazooie, Paper Mario...) :
  le recompilateur restait eteint, tout passait par l'interpreteur (3 a 5 fois plus lent)
- Lecture de la ROM sur le disque : sans tampon stdio (DMA direct), lecture anticipee
  de 4 blocs, et cache qui prend toute la memoire libre (environ 4,5 Mo au lieu de 2).
  Zelda arrive au titre en quelques secondes au lieu d'environ 50.
- Son : melangeur ENVMIXER3 rapide quand le volume ne change pas (resultat identique)

## Nouveautes de la version 8 (optimisations)
- Son : le flux AICA est rempli par le fil principal. Sous KOS 2.x, le PowerVR
  garde le verrou des store queues pendant toute une liste de rendu : le fil son
  a part restait bloque pendant le dessin de chaque image. Tampon AICA de 100 ms.
- Son : ENVMIXER2 (Zelda) specialise par variantes, environ 20 % plus rapide ;
  voix muettes sautees ; filtre FILTER2 avec l'instruction mac.w du SH4
  (resultats identiques bit a bit a l'ancienne version, verifies)
- Rendu : combineur mis en cache, en-tete PowerVR recompile seulement s'il change,
  faces cachees eliminees des le CPU (moins de triangles envoyes) : environ
  15 % de temps de rendu en moins dans Zelda
- Limite : dans Zelda, le recompilateur CPU (environ un tiers du temps) et le
  son (environ un quart) restent les plus gros postes.

## Nouveautes de la version 7
- Textures : repetition et miroir selon le masque N64 (visage de Pikachu, fourrure
  de Donkey Kong...) ; une tuile qui commence au milieu d'un bloc charge en TMEM
  retrouve la bonne adresse en memoire
- Surfaces opaques anticrenelees (sans force_bl) traitees comme opaques : les
  personnages de Smash Bros. ne passent plus dans la liste translucide (Fox, Samus)
- Son : mixeurs compiles en -O3 (ADPCM et reechantillonnage un peu plus rapides)

## Nouveautes de la version 6
- Zelda : l'image ne se retourne plus. Les calculs en double precision du jeu
  (sinus, cosinus de la libultra) etaient faits en simple precision : certains
  angles de camera basculaient de 180 degres. Le SH4 fait maintenant de vrais doubles.
- Zelda : logo de l'ecran titre ; viewport N64 gere ; matrice de projection sans pile
  (comme le vrai RSP) ; POPMTX depile le bon nombre de matrices
- Smash Bros. : ecran titre, decors de fond (ils etaient elimines comme faces cachees),
  raccords des bandes de decor, bordure noire (scissor N64 gere)
- Rendu : les primitives sans Z-buffer gardent l'ordre de dessin de la N64 ;
  test alpha au seuil gere pour les primitives translucides
- Mario Kart 64 : fonctionne (menus, courses)
- RSP : decodeur JPEG (Pokemon Stadium, decors precalcules de Zelda) porte de
  mupen64plus-rsp-hle ; une tache RSP inconnue est terminee au lieu de bloquer le jeu
- Boucles d'attente qui relisent la memoire : sautees jusqu'au prochain evenement
- FPU : modes d'arrondi du R4300 respectes dans les conversions
- Disque : jaquettes et ecrans titres pour chaque jeu (`--boxart`)

## Limites des gros jeux (32 Mo)
La ROM ne tient pas en memoire : quand le jeu charge beaucoup de donnees (changement
de decor), la lecture du disque le ralentit quelques instants. Sur une vraie console,
un CD-R est plus lent que dans Flycast ; le GDEMU ou une carte SD devraient faire mieux.
