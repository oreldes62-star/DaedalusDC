**Aucune ROM n'est incluse.** Voir le README pour fabriquer ton disque avec tes propres jeux, ajouter les jaquettes et les thèmes.

Nouveautés de la v21 :
- Changements de scène plus fluides : mémoire du recompilateur portée à 2,5 Mo, gérée en anneau (seul le code le plus ancien est libéré quand elle est pleine).
- Le vidage du cache d'instructions par le jeu ne vide plus tout le code traduit (vérification par empreinte).
- Mesure sur Zelda (Flycast), pire moment d'un changement de scène : 20 VI/s au lieu de 11-13.

Fichiers :
- `DaedalusDC_v21.zip` : dossier `disque` prêt à remplir, sources, exécutable, README.
- `DaedalusDC_v21_sans_roms.cdi` : menu et thèmes seulement, sans aucun jeu.

Historique complet : CHANGELOG.md.
