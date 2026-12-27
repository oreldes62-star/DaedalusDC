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
