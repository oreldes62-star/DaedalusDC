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
- La memoire du code recompile est reservee au demarrage, avant que la memoire soit morcelee.

