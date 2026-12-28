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

