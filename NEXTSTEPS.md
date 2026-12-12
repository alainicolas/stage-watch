# Improlex : prochaines étapes

## État (12/12/2026, Improlex 1.0.0, firmware 0.5.0)

- **Terminés** : serveur, Régie (ordinateur et téléphone), page public, simulateur, installation USB. Revue de code complète faite.
- **Firmware 0.4.2** : testé sur la 1re montre pour le flash, la connexion, les messages et la vibration (3 × 0,4 s à 50 %, validée).
- **Firmware 0.5.0** : premier essai concluant sur une montre (12/12/2026) ; le détail ci-dessous reste à cocher.
- **Jamais testés sur une vraie montre** : les émoticônes (0.4.0) et les nouveautés de la 0.4.2.

## À tester sur une vraie montre

Réglages de base (`firmware/src/main.cpp`, `config.h`) :
- [ ] Orientation du texte : `tft.setRotation(2)`, essayer 0 à 3 si besoin.
- [ ] Couleurs : si elles sont inversées, retirer `-DTFT_INVERSION_ON=1` dans `platformio.ini`.
- [ ] Couronne : appui court = écran d'info, appui long = menu du numéro.
- [ ] Batterie : le pourcentage s'affiche dans la Régie.
- [ ] Lisibilité à bout de bras sous un éclairage fort (`BRIGHT_*`).
- [ ] Grille 12 × 8 : les accents ne débordent pas.
- [ ] Coupure : routeur éteint 30 s puis rallumé, la montre se reconnecte seule.

Émoticônes (0.4.0) :
- [ ] Après la mise à jour, « Base 24/24 ✓ » dans Réglages › Montres au bout d'environ 1 min.
- [ ] Couleurs justes (sinon : ordre des octets dans `emoRGB565`, `emoticones.go`), plein écran, vibrations.
- [ ] Un texte envoyé pendant le premier téléchargement arrive sans retard visible.
- [ ] Image importée, ajoutée à une banque active : téléchargée. « Vider les imports », puis retéléchargement.
- [ ] La note de « Chanté » (gris foncé sur noir) se voit à bout de bras ; sinon la remplacer dans `emoticones-base/base.json`.

Firmware 0.4.2 :
- [ ] Deux montres sur le même numéro : la seconde affiche « Numero deja pris », la Régie « numéro en double ». Appui long pour changer.
- [ ] Ordinateur éteint ou en veille : la couronne reste réactive pendant que la montre cherche le serveur.

Firmware 0.5.0 (Wi-Fi) :
- [ ] Tester un réseau qui marche : « OK, … dBm », la montre revient sur son réseau en moins de 25 s.
- [ ] Tester un réseau avec un mauvais mot de passe (« refusé ») puis un réseau éteint (« introuvable »). Sinon, noter la raison reçue (`lastDiscReason`).
- [ ] Passer sur un réseau, puis y mettre l'ordinateur : la montre réapparaît, « passée sur le réseau N ».
- [ ] Passer sur un réseau sans y mettre l'ordinateur : retour seul en 1 à 2 min, « échec (Improlex absent ?) ».
- [ ] Deux Wi-Fi à portée, ordinateur sur le second : la montre finit sur le second en environ 1 min, et y retourne directement après un redémarrage.
- [ ] Écran d'accueil sans Improlex : « Recherche d'Improlex... » et le nom du réseau. Couronne réactive pendant un test.

## Toutes les montres

- [ ] Installer les autres montres (installation USB), leur donner un numéro, coller une étiquette au dos.
- [ ] Rebrancher une fois en USB les montres installées avant la 0.2.7.
- [ ] Signaler vite au vendeur une montre défectueuse.

## Répétition générale

- [ ] Toutes les montres pendant 2 à 3 h, avec des messages réguliers.
- [ ] Autonomie : lire la batterie notée toutes les 5 min dans `logs/`. Si c'est trop juste : `WiFi.setSleep(true)` (un peu plus de latence) et baisser `BRIGHT_*`.
- [ ] Animation et révélation sur le vrai écran ou projecteur de la salle : lisibilité de loin, durée.
- [ ] Portée du Wi-Fi dans une vraie salle.
- [ ] Windows, s'il sert un jour : pare-feu au premier lancement.

## Idées (non commencées)

- Configurer le Wi-Fi depuis la montre elle-même.
- Messages préenregistrés, boutons rapides.
- Messages programmés.
- Habillage de la page public (logo, couleurs du spectacle).
- Export de l'historique du spectacle.
- Afficher l'adresse de la Régie pour le téléphone (aujourd'hui, seule l'adresse `/public` est affichée).
- Signer l'app Mac pour éviter l'avertissement au premier lancement.
