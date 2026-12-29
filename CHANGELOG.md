# Journal des versions

## Version de diagnostic (v33 diag 1)
- Premier essai sur une vraie Dreamcast (200 MHz, GDEMU) : Zelda 4 a 5 images/s, Mario Kart 64
  5 a 6, vitesse du jeu 71 a 93 %. Les mesures faites dans Flycast etaient trop optimistes.
- Option de compilation DC_DIAG (`make -f Makefile.kos XDEFS=-DDC_DIAG FRONT_OPT=-Os`) : tableau
  par-dessus le jeu avec le temps passe dans le processeur N64, la traduction, la 3D, les textures,
  l'attente du PowerVR, le son et le disque, et la part perdue en attente de la memoire.
  Sans cette option, rien ne change.

## Nouveautes de la version 33 (Zelda, Arbre Mojo)
- Gestes et bruitages de l'Arbre Mojo ajoutes aux donnees chargees au lancement (d'apres une
  vraie partie). Disque ralenti expres dans Flycast : plus aucune attente du disque dans la
  premiere salle.
- Flycast : les blocages reguliers viennent de sa reserve de code (10 Mo), trop petite pour un
  emulateur dans l'emulateur. Il la vide et retraduit environ 24 000 blocs toutes les 2 secondes
  dans Zelda. Une vraie Dreamcast n'est pas concernee.

## Nouveautes de la version 32 (moins de blocages en jeu)
- La premiere roulade ou le premier coup d'epee de Zelda bloquait le jeu : le geste et ses
  bruitages etaient lus sur le disque a cet instant. Les petits morceaux de cartouche
  demandes en pleine action sont maintenant charges au lancement du jeu et gardes en memoire
  (liste d'adresses par jeu dans ROMHot.inl : Zelda, Mario Kart 64, Super Mario 64, Smash).
- Mesures avec un disque ralenti expres dans Flycast (acces 60 ms, 1 Mo/s), blocages de
  100 ms et plus : Zelda, suite de gestes 9 -> 1 ; Mario Kart, course 28 -> 2 ;
  Super Mario 64 9 -> 0 ; Smash 1 -> 0. Il en reste aux changements de decor.
- Le cache de la cartouche reprend sa memoire apres un etat ou un menu (il restait reduit
  jusqu'a la fin de la partie).
- Saut d'images : un peu plus de retard admis avant de sauter une image.
- Mario Kart 64 : traits entre les morceaux des portraits, restes de l'ecran precedent au
  changement d'ecran, bandes noires du depart cachees derriere le ciel.

## Nouveautes de la version 31 (lecture du disque, overclock)
- Le jeu ne s'arrete plus a chaque lecture du disque. Un fil lit la cartouche en
  arriere-plan et le jeu continue, comme sur la Nintendo 64, pendant 4 retours d'image au
  plus (au-dela, Zelda perd des messages et se croit plante). Le bloc demande arrive en
  premier, la suite est lue sans attendre.
- Mesures avec un disque ralenti expres dans Flycast (acces 60 ms, 1 Mo/s), Zelda, du
  menu a l'arrivee dans la foret : blocages de 100 ms et plus 49 -> 29, de 120 ms et plus
  40 -> 23. Ceux qui restent sont surtout aux changements de decor.
- Console acceleree : les compteurs du SH4 suivent son horloge, le jeu allait donc trop
  vite dans les passages legers. Le temps est maintenant etalonne sur le retour d'image,
  automatiquement (Flycast modifie : 241 MHz mesures, 50 VI/s tenus).
- Console a 32 Mo reconnue : jusqu'a 20 Mo de cartouche gardes en memoire au lieu de 4,5.
  KallistiOS doit etre compile avec -D__KOS_GCC_32MB__ (ou une chaine d'outils a jour).

## Nouveautes de la version 30 (nouveau menu)
- Menu refait sur le modele de DreamPSX, en francais : liste des jeux avec jaquette, titre
  et region, favoris et recents (L et R), reglages avec une ligne d'aide, menu de pause
  par-dessus le jeu, ecran "Ouverture du jeu". Reglages enregistres automatiquement.
- Ecran "A propos" : version, auteurs, licence, etat de la console (frequence mesuree du
  processeur, memoire libre, cable, VMU, carte SD), rappel des commandes.
- Les themes sont supprimes : tout le menu tient dans une texture de 64 Ko.
- Corrige : apres le chargement d'un etat, le jeu pouvait se figer (liste des evenements
  du processeur mal reconstruite).
- Corrige : sans carte SD, sauver un etat echouait par manque de memoire. Le cache de la
  ROM rend maintenant la place necessaire.
- Corrige : musique du menu qui gresille. Quand le disque repondait lentement, la puce
  sonore rejouait ses 104 dernieres millisecondes environ une fois par seconde. Une tache
  a part lit maintenant toute la musique en memoire et garde 370 ms d'avance.
  Disque ralenti expres dans Flycast : 111 ruptures en 30 s avant, 0 apres.
- La memoire du code recompile est reservee au demarrage, avant que la memoire soit morcelee.

## Nouveautes de la version 29 (son sur la puce sonore)
- Zelda : dans les moments lourds, les notes et bruitages ne sont plus melanges par
  le processeur principal mais joues par la puce sonore de la Dreamcast (AICA), deux
  voies materielles par note, 23 notes a la fois. Un programme pour son processeur
  ARM7 (dossier aica/, a partir de celui de KallistiOS) les regle a l'heure juste.
  Les aigus sont complets, contrairement au son allege des versions 26 a 28.
  La reverberation est coupee pendant ces moments, comme avant.
- La reverberation a vide n'est plus calculee.
- Mesures Flycast, images par seconde, v28 -> v29 (10 % les plus lents entre
  parentheses) : intro de Zelda 10,7 -> 12,7 (6,4 -> 8,9) ; foret Kokiri
  13,5 -> 14,8 (9,4 -> 12,8) ; course dans le village 14,5 -> 14,7 (11,1 -> 12,3).
  Le son ne prend plus que 129 ms par seconde au lieu de 203 dans l'intro.
  Charge estimee de l'ARM7 : 45 % au plus.

## Nouveautes de la version 28 (regularite)
- Le son allege des moments lourds s'arretait au premier repit et le jeu rechutait
  aussitot. Il reste maintenant actif tant que des images sautent souvent, et ne se
  declenche plus pour un retard isole (Mario 64 garde le son complet).
- Zelda : l'effacement de la memoire des personnages, fait octet par octet par le jeu,
  est remplace par une copie rapide (1922 appels compares, aucun ecart).
- Dessin : les constantes de couleur ne sont plus recopiees a chaque changement.
- Mesures Flycast, course dans le village Kokiri : 13,8 -> 14,5 images par seconde en
  moyenne, 9,5 -> 11,1 dans les 10 % les plus lents.

## Nouveautes de la version 27 (corrections)
- Zelda : panneau de choix des fichiers, bouton A, Navi et fleches de la carte
  disparus ou ecrases en un trait depuis la version 25. La conversion de matrice
  refaite pour le SH4 ne renvoyait pas l'adresse de son resultat. Le controle
  DC_NATCHK compare maintenant aussi les valeurs renvoyees et toute la memoire :
  aucune autre routine n'est touchee.
- Zelda : le coeur qui bat (le dernier) etait coupe par le plan proche. Les
  microcodes "NoN" ne coupent plus l'affichage a plat.
- Menu : les jaquettes sont lues en arriere-plan, celles des jeux voisins d'avance.
  La liste ne s'arrete plus pendant la lecture du disque.

## Nouveautes de la version 26 (fluidite)
- Dessin : 31,5 -> 23,7 ms par image dans l'intro de Zelda. Sommets et lumieres
  calcules par l'unite vectorielle du SH4, triangles hors ecran ou de dos rejetes
  avant tout calcul, decoupe reduite aux bords utiles, commandes sans effet sautees.
- Son : quand le jeu est en retard depuis plus d'une seconde, un echantillon sur deux
  est calcule et l'autre est interpole (aigus un peu attenues). Retour automatique
  au son complet des qu'il y a de la marge.
- Mesures Flycast, images par seconde, v25 -> v26 : intro de Zelda 6,7 -> 10,0 ;
  foret Kokiri 8,4 -> 10,8 ; Smash a Hyrule 22 -> 29 ; Mario Kart 19,4 -> 20,2 ;
  Mario 64 et Pokemon Stadium presque inchanges.

## Nouveautes de la version 25 (routines natives)
- 19 fonctions de calcul de Zelda Ocarina of Time refaites pour le SH4 : sinus,
  cosinus, arc tangente, matrices, personnages animes, collisions au sol, voix et
  echantillons du moteur audio. Le traducteur les reconnait a l'empreinte de leur
  code. Aucun code de jeu n'est inclus.
- Controle : 2,8 millions d'appels compares a l'original execute pas a pas, resultats
  tous identiques (option de compilation DC_NATCHK).
- Sinus et cosinus de la bibliotheque Nintendo : aussi reconnus dans Smash et Mario 64.
- Mesures Flycast, scenes lourdes de l'intro de Zelda (VI/s sur 50) : 43 -> 50 et
  39 -> 47 ; images affichees 5,0 -> 7,8 et 4,6 -> 6,3 par seconde ; blocages de 60 a
  100 ms : 194 -> 120.
- Sauvegardes : quand la memoire etait pleine, la sauvegarde pouvait echouer (message
  "Game NOT saved: VMU full?" alors que la carte avait de la place). Le cache de la
  cartouche rend maintenant la memoire necessaire.

## Nouveautes de la version 24 (images)
- Smash Bros. : les personnages ont leurs yeux, bouches, cheveux et logos. Le
  decalage de la fenetre de texture (SetTileSize) etait ignore pour les blocs
  charges, ou quand la texture ne changeait pas.
- Palettes : la 15e couleur de chaque palette de 16 n'etait pas chargee (points
  blancs des toits d'Hyrule, bois tache, ciel). Concerne tous les jeux.
- Texture en miroir puis bornee : le motif n'est plus repete (casquette de Mario).
- Surface opaque ordinaire : la transparence de la texture ne la perce plus.
- Son : boucle d'enveloppe un peu plus rapide, resultat identique.

## Nouveautes de la version 23 (blocages et vitesse)
- Changements de scene de Zelda : l'arret le plus long passe de 0,89 s a 0,10 s
  (0,42 et 0,43 s pour deux autres, ramenes a 0,12 et 0,16 s). Deux causes :
  - le code remplace etait cherche dans toutes les tables, jusqu'a 578 fois de
    suite ; il est maintenant range par page de memoire ;
  - le code execute une ou deux fois n'est plus traduit, seul le code repete l'est.
- Traducteur MIPS -> SH4 : code produit plus court (controle d'adresse, entree et
  liaison des blocs, sauts indirects, registres flottants ecrits plus tard).
  Verifie par empreinte de la memoire N64 : identique a l'ancien sur 5400 trames.
- Traduits au lieu d'etre interpretes : acces non alignes (LWL, LWR, SWL, SWR),
  masque d'interruptions, branchements BAL.
- Mario Kart 64 : chargements environ deux fois plus rapides.
- Mesures Flycast (VI/s sur 50) : scenes lentes de l'intro de Zelda 37 -> 40 et
  30 -> 43, intro de Smash 21 -> 49, Mario Kart (chargements) 20 -> 39-47.
- Aucune option ajoutee au menu.

## Nouveautes de la version 22 (vitesse)
- Calculs en double precision (addition, multiplication, division, conversions,
  comparaisons...) faits directement par le SH4 au lieu de l'interpreteur.
  Verifie sur plus de 15 millions d'operations dans les 5 jeux : resultats
  identiques a l'interpreteur.
- Super Mario 64 : +7 % de vitesse d'emulation, 10 images/s au lieu de 8 (intro).
- Son allege automatiquement quand l'emulation prend du retard : reverberation et
  filtre coupes pendant le retard, remis tout seuls ensuite.
- Le son peut s'etirer un peu plus (jusqu'a -15 %) avant de faire des trous.

## Nouveautes de la version 21 (changements de scene, suite)
- Memoire du recompilateur (JIT) portee de 1,5 Mo a 2,5 Mo, geree en anneau de
  4 segments : quand elle est pleine, seul le segment le plus ancien est libere,
  le code de la scene en cours reste traduit.
- Mesure sur Zelda (Flycast) au pire moment d'un changement de scene :
  20 VI/s au lieu de 11-13, et 11 au lieu de 6-8 ; le jeu revient plus vite a
  pleine vitesse.
- En contrepartie le cache de ROM passe d'environ 4,5 Mo a 3,5 Mo.
- L'option Scene Change de la v20 est retiree du menu.

## Nouveautes de la version 20 (changements de scene)

- Quand un jeu charge une nouvelle scene, il vide le cache d'instructions de la N64. Avant, cela effacait tout le code deja traduit par le JIT, qui devait tout retraduire (saccade). Maintenant, seuls les blocs dont le code a vraiment change sont retires (verification par empreinte) ; le code charge depuis la cartouche est deja retire au moment de la copie.
- Mesure sur Zelda : au changement de scene, 1 vidage complet au lieu de 3.

## Nouveautes de la version 19
- Decalage de tuile N64 (shift) : la taille des textures sur les triangles
  suit maintenant le reglage du jeu (il etait ignore). Change les cercles de
  l'arene de Stadium, plus proches de l'original mais pas encore exacts.
- Texture de detail (deux echelles du meme sable) : approchee avec une seule
  texture, le grain du sol de l'arene reapparait (etire au ras du sol).
- Controle : Mario 64, Mario Kart, Smash, ecran titre de Zelda inchanges.

## Nouveautes de la version 18 (Pokemon Stadium)
- Image N64 conservee : plusieurs ecrans de Stadium ne redessinent que ce qui
  change (equipe choisie, fond assombri). Chaque image est rendue dans une
  texture et sert de fond a la suivante du meme tampon. Actif seulement pour
  Pokemon Stadium (detecte par le nom de la ROM) ; le saut d'images y est coupe.
- Le tampon d'affichage lu comme texture par le jeu (fond assombri) utilise
  cette image.
- Rendu 3D hors ecran : les Pokemon dessines dans une petite image (portrait du
  choix, cadres en combat) sont rendus par le PowerVR dans une texture, jusqu'a
  4 par image, utilisee directement (sans recopie, marche aussi dans Flycast).
- Interface 2D placee devant les effets 3D translucides proches de la camera.
- Reste a faire : sol de l'arene sans sa texture de sable (plus clair), cadre de
  l'adversaire parfois vide, effets des attaques non verifies.

## Nouveautes de la version 17 (Options)
- Sound : On / Eco (no reverb) / Off (no emulation). Eco ne calcule plus les
  envois vers la reverberation ni le filtre de Zelda. Off n'emule plus le son du
  tout. Reglage immediat, garde dans Save Settings.
- Sound Buffer : Normal (50 ms) / Large (125 ms) : moins de coupures pendant les
  ralentissements, son un peu en retard.
- Frameskip : Steady. Une image sur deux est sautee de facon reguliere tant que le
  jeu est en retard, sans enchainer deux sauts ; retour a toutes les images apres
  un moment sans retard.
- Mesures Flycast (90 s, images affichees par seconde) :
  Zelda  : On 13,5 / Eco 15,0 / Off 16,4 ; Steady 9,1
  Smash  : On 21,4 / Eco 20,9 / Off 34,4 ; Steady 18,2

## Nouveautes de la version 16
- Pokemon Stadium : apres Start, environ 3 s de blocage (2,7 images N64/s, son
  hache) avant l'ecran des manettes. La premiere image en 640 de large etait prise
  pour une image cachee et dessinee entierement par le SH4. Les images de 320 ou
  640 de large ne sont plus jamais dessinees hors ecran. Reste un court arret
  (environ 0,3 s) pour composer les cartes de l'ecran.
- Dessin hors ecran plus rapide (combinaisons frequentes precalculees).
- Lecture anticipee de la ROM : 256 Ko seulement quand les lectures se suivent
  (chargement de decor), 64 Ko pour un acces isole (attente plus courte).
- Mesure Flycast (90 s) : Smash 39,1 VI/s, Zelda 38,8 VI/s, comme en version 12.

## Nouveautes de la version 15
- Rendu hors ecran : quand le jeu dessine dans une image qui n'est pas affichee
  (pour s'en servir ensuite comme texture), le SH4 fait ce dessin en memoire N64
  (rectangles, remplissages, combineur et melangeur). Pokemon Stadium : ecran
  Game Pak Check correct (avant : images brouillees), menus ; les dessins hors
  ecran n'apparaissent plus par erreur a l'ecran (ombres jaunes des magnetons).
  Une image qui dessine hors ecran n'est jamais sautee par le saut d'images.
- Images de 640 de large (Pokemon Stadium) : les rectangles 2D etaient dessines
  deux fois trop grands (fond de l'intro flou et coupe, cadres decales).
- Triangles sans Z dessines apres la 3D en liste PT/TR : ils gardent leur vraie
  profondeur au lieu de passer devant tout (Smash, Chateau d'Hyrule, non verifie).
- Limite : les dessins 3D hors ecran (portraits des cadres en combat de Pokemon
  Stadium) ne sont pas encore faits.

## Nouveautes de la version 14
- Zelda : decors pre-calcules affiches (maison de Link vue du dessus dans l'intro,
  maisons de Cocorico, place du marche...). Le jeu passe un instant au microcode S2DEX
  pour copier une image de fond ; elle etait ignoree, d'ou les murs verts unis.
  Le fond est dessine par le PowerVR, reconverti seulement quand l'image change.
- Lecture anticipee de la ROM doublee (256 Ko par requete) : moins d'acces au
  disque pendant les changements de decor de Zelda.
- Sauvegarde : essaie toutes les VMU branchees (la premiere pleine n'empeche plus
  la sauvegarde) ; message d'echec affiche une seule fois par partie.

## Nouveautes de la version 13 (PowerVR)
- Brouillard N64 rendu par le PowerVR (brouillard par sommet) : il n'etait pas
  affiche du tout avant (brume de Zelda, horizon). Aucun cout pour le SH4.
- Option "Fog" (On/Off) dans le menu Options, enregistree avec les reglages.
- Mesure, puis abandon : envoi des triangles par DMA (la copie prend moins de 1 ms
  par seconde) et textures a palette PowerVR (4 a 6 conversions par seconde grace
  au cache) : aucun gain possible, seulement du risque.

## Nouveautes de la version 12
- Pokemon Stadium demarre : les zones du 64DD (0x05000000-0x07FFFFFF) renvoient le
  "bus ouvert" comme une vraie N64 ; avant, le jeu croyait a un 64DD branche.
- Zelda : feuillages corrects (arbre de l'ecran titre). Le format IA4 est 3 bits
  d'intensite + 1 bit d'alpha (et non 2 + 2).
- PowerVR : liste "punch-through" pour la decoupe alpha materielle (feuillages,
  grilles) avec ecriture du Z, sans tri.
- JIT : invalidation fine. Une copie DMA ne vide plus tout le cache de code ; seuls les
  blocs vraiment touches sont recompiles (Zelda : plus aucun vidage complet).

## Nouveautes de la version 11 (JIT)
- Blocs etendus : une branche conditionnelle ne coupe plus le bloc. Le cas "pris"
  devient une sortie laterale (registres vides hors du chemin principal), le cas
  "non pris" continue avec les registres MIPS gardes dans le SH4.
- Mesure Flycast : temps JIT -5 % sur Mario 64 a nombre d'instructions egal.
- Essaye puis retire : 5e registre de cache via GBR (aucun gain mesurable,
  risque avec le TLS de KOS) ; blocs de 64 instructions (neutre).

## Nouveautes de la version 10 (vitesse)
- Saut d'images automatique : jusqu'a 2 images d'affilee quand le retard depasse 4 VI.
- JIT : apres un changement du registre SR (interruptions), le code compile continue
  directement s'il n'y a rien a traiter (environ 15 000 sorties par seconde en moins).
- Son : quand le jeu ralentit, lecture jusqu'a 12 % plus lente au lieu de trous de silence.
- Mesures Flycast (90 s, VI/s sur 50) : Smash 37,3 -> 39,2 ; Zelda 43,2 -> 44,0 ;
  Mario 64 35,7 -> 37,9.

## Nouveautes de la version 9 (Smash Bros.)
- Eclairage F3DEX2 corrige (nombre de lumieres) : les personnages de Smash sont
  ombres et colores (plus d'aplats blancs ou unis).
- Matrice combinee forcee (G_MV_MATRIX / G_MW_MATRIX) prise en charge.
- Textures repetees limitees a leur motif : la PowerVR fait la repetition / le miroir
  (avant : textures geantes recalculees, jusqu'a 50 ms chacune).
- Messages de debogage sur le port serie coupes (chacun bloquait environ 1 ms).
- Intro de Smash : de 3 a 20-50 images N64/s selon les scenes ; titre et
  demo « How to Play » corrects.
- JIT : registres ecrits en memoire seulement quand c'est necessaire.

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
