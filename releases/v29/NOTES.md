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

