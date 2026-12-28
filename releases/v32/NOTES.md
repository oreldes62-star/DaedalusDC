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

