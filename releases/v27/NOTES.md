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

