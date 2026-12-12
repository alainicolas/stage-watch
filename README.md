# Improlex

Régie de spectacle d'impro : tu envoies des messages courts sur les montres des improvisateurs, et la salle les voit arriver sur grand écran.

![La Régie sur ordinateur](docs/img/regie.png)

Un seul programme pour Mac ou Windows. Rien à installer, pas besoin d'Internet. Jusqu'à 14 montres LilyGO T-Watch S3.

## Démarrage rapide

1. **Télécharge** le zip de ton ordinateur sur la [page de la dernière version](https://github.com/alainicolas/improlex/releases/latest).
2. **Lance Improlex.**
   - Mac : double-clic sur le zip, puis sur **Improlex**. La première fois, macOS le bloque : clique sur **Terminé**, ouvre **Réglages Système › Confidentialité et sécurité** et clique sur **Ouvrir quand même**.
   - Windows : clic droit sur le zip › **Extraire tout**, puis double-clic sur **Improlex.exe**. La première fois : **Informations complémentaires › Exécuter quand même**.
   - Autorise l'accès au réseau si on te le demande, sinon les montres ne verront pas l'ordinateur.
   - Une fenêtre de texte s'ouvre : c'est le serveur. Laisse-la ouverte ; la fermer arrête Improlex.
3. **Connecte-toi.** Le navigateur s'ouvre sur la Régie. Mot de passe : **improlex**. Change-le dans **Réglages › Accès**.
4. **Installe les montres**, une fois pour toutes : **Réglages › Mise à jour des montres › Ouvrir l'installation USB**. Saisis le Wi-Fi, puis branche les montres une par une ([détails](docs/materiel.md#installer-une-montre-neuve)).
5. **Envoie un message** : clique sur une ou plusieurs montres, tape le texte, appuie sur **Entrée**. Pour la salle, ouvre **Page public** sur l'écran ou le projecteur, puis double-clic pour le plein écran.

Pas encore de montres ? **Réglages › Simulateur** ouvre des montres virtuelles dans le navigateur.

## Documentation

| Tu veux… | Lis |
|---|---|
| Préparer et jouer un spectacle avec la Régie | [Guide de la Régie](docs/guide.md) |
| Préparer le Wi-Fi et les montres | [Matériel](docs/materiel.md) |
| Résoudre un problème | [Dépannage](docs/depannage.md) |
| Comprendre le code, compiler, publier | [Développement](docs/developpement.md) |

## Ce qu'il faut

- Un Mac (puce Apple ou Intel) ou un PC Windows 10 ou 11.
- Un Wi-Fi en 2,4 GHz partagé par l'ordinateur et les montres. Un petit routeur dédié est l'idéal.
- Des montres LilyGO T-Watch S3 et un câble micro-USB de données pour les installer.
- Pour la salle : un écran ou un projecteur branché à l'ordinateur, ou un autre appareil sur le même Wi-Fi.

## Crédits

Les 36 émoticônes de base viennent de [Noto Emoji](https://github.com/googlefonts/noto-emoji) (Google). Licence : [`emoticones-base/LICENSE-noto-emoji.txt`](emoticones-base/LICENSE-noto-emoji.txt).
