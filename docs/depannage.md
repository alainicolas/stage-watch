# Dépannage

Cherche le symptôme, puis lis la cause et la solution. Les écrans de la montre sont décrits dans [Matériel](materiel.md#ce-quaffiche-la-montre).

- [Lancement](#lancement)
- [Montres](#montres)
- [Émoticônes](#émoticônes)
- [Page public](#page-public)
- [Installation USB](#installation-usb)

## Lancement

### Le Mac ou Windows refuse d'ouvrir Improlex

**Cause** : l'app n'est pas signée, le système la bloque à la première ouverture.

**Solution** : suis l'étape 2 du [démarrage rapide](../README.md#démarrage-rapide).

### Le navigateur ne s'ouvre pas

**Solution** : ouvre toi-même l'adresse affichée dans la fenêtre d'Improlex, ligne « Régie » (par exemple `http://localhost:47800/admin`).

### L'adresse finit par :47801 au lieu de :47800

**Cause** : Improlex tourne déjà, dans une autre fenêtre, ou une autre app utilise le port 47800.

**Risque** : deux Improlex en même temps partagent les mêmes réglages, et les montres restent connectées au premier.

**Solution** : ferme toutes les fenêtres d'Improlex, puis relance-le une seule fois.

### « Impossible d'ouvrir le port… »

**Cause** : les ports 47800 à 47809 sont tous pris, souvent par plusieurs Improlex lancés. Ou le port demandé avec `-port` est pris.

**Solution** : ferme les autres fenêtres d'Improlex, ou redémarre l'ordinateur.

### Mot de passe oublié

**Solution** : ferme Improlex, puis relance-le avec l'option `-reset-password`. Le mot de passe redevient **improlex**.

- **Mac** : dans le Terminal, tape `~/Documents/Improlex/.improlex -reset-password`.
- **Windows** : dans le dossier d'Improlex, ouvre un terminal et tape `.\Improlex.exe -reset-password`.

Improlex démarre normalement dans cette fenêtre. Change le mot de passe dans **Réglages › Accès**.

Ferme bien Improlex avant : sinon l'ancien Improlex peut réécrire l'ancien mot de passe à son prochain enregistrement.

## Montres

### Une montre reste « Hors ligne »

Avec le firmware 0.5.0, l'écran d'accueil le dit déjà : « Connexion au Wi-Fi... » (réseau introuvable ou mauvais mot de passe) ou « Recherche d'Improlex... » (Wi-Fi OK, ordinateur introuvable : voir la section suivante).

Sinon, appuie une fois sur la couronne et lis l'écran d'info.

| L'écran d'info affiche | Cause | Solution |
|---|---|---|
| Écran noir, rien ne répond | Batterie vide, ou montre éteinte | Charge-la, puis appui 1 s sur la couronne |
| Wi-Fi « aucun » | Aucun Wi-Fi enregistré | Passe-la par l'[installation USB](materiel.md#installer-une-montre-neuve) |
| Wi-Fi « ... » | Réseau introuvable ou mauvais mot de passe | Vérifie le nom, le mot de passe et le 2,4 GHz. Réinstalle-la en USB avec le bon Wi-Fi. |
| Serveur « recherche » | La montre a le Wi-Fi mais ne voit pas l'ordinateur | Voir la section suivante |
| Serveur avec une adresse suivie de « ... » | La montre voit l'ordinateur mais ne s'y connecte pas | Pare-feu : voir la section suivante |

### Les montres ne trouvent pas l'ordinateur

**Causes possibles**, de la plus fréquente à la plus rare :
1. L'ordinateur est sur un autre Wi-Fi que les montres. Avec le firmware 0.5.0, une montre qui connaît ce Wi-Fi y passe seule au bout d'environ 1 min.
2. Un VPN est actif sur l'ordinateur.
3. Le pare-feu bloque Improlex.
4. Le routeur isole les appareils (« AP isolation », Wi-Fi invité).

**Pare-feu** :
- Mac : **Réglages Système › Réseau › Coupe-feu** : autorise les connexions entrantes pour Improlex, ou désactive le coupe-feu pendant le spectacle.
- Windows : à la première ouverture, coche **Réseaux privés** et **Autoriser**. Le Wi-Fi doit être réglé en réseau privé.

Voir aussi [Wi-Fi et routeur](materiel.md#wi-fi-et-routeur).

### Tester ou passer sur un réseau

La colonne Wi-Fi utilisé de **Réglages › Montres** affiche le résultat.

| Message | Ce que ça veut dire |
|---|---|
| « OK, −62 dBm » | Le réseau marche. « Improlex vu » : l'ordinateur y est aussi. |
| « introuvable » | La montre ne voit pas ce réseau : nom mal écrit, 5 GHz seulement, ou trop loin |
| « refusé (mot de passe ?) » | Mauvais mot de passe : réécris le réseau, puis reteste |
| « échec » | Connexion ratée pour une autre raison : reteste |
| « échec (Improlex absent ?) » | Passage : la montre n'a pas trouvé l'ordinateur sur ce réseau et elle est revenue sur un autre. Mets l'ordinateur sur le réseau, puis recommence. |
| « sans nouvelles » | La montre n'est pas revenue (60 s pour un test, 4 min pour un passage). Regarde son écran d'accueil. |
| « firmware 0.5.0 requis » | [Mets la montre à jour](materiel.md#mettre-à-jour-sans-fil) |
| « réseau 2 vide » | Rien d'enregistré dans ce réseau : écris-le d'abord |
| « déjà sur le réseau 2 » | Rien à faire |

### Numéro en double

**Symptôme** : la Régie affiche « numéro en double », ou une montre affiche « Numero deja pris ».

**Cause** : deux montres ont le même numéro. La première connectée garde la place, la seconde est refusée.

**Solution** : sur la montre qui affiche « Numero deja pris », fais un appui long sur la couronne et choisis un numéro libre.

Avec un firmware antérieur à 0.4.2, les deux montres se chassent à tour de rôle. Éteins-en une, puis change son numéro.

Une montre du simulateur ne prend jamais la place d'une vraie montre.

### Un message reste sur « … envoi »

**Cause** : la montre n'a pas confirmé la réception. Elle est hors ligne, ou la connexion a été coupée.

**Solution** : rien à faire si elle revient vite. À la reconnexion, Improlex lui renvoie son dernier message, sans la faire revibrer s'il était déjà affiché. Seul le dernier message est renvoyé.

### « Connectée mais non affichée : 9 »

**Cause** : la montre a un numéro plus grand que le nombre de **Montres affichées**. Elle ne reçoit rien.

**Solution** : augmente **Réglages › Montres › Montres affichées**, ou change le numéro de la montre.

### La mise à jour sans fil ne se fait pas

La colonne État de **Réglages › Montres** explique pourquoi.

| État | Solution |
|---|---|
| « refusée : batterie 32% (50% minimum ou câble USB) » | Branche la montre, ou charge-la |
| « branche-la d'abord une fois en USB… » | Passe-la une fois par l'installation USB, puis recommence |
| « firmware … trop ancien : un flash USB est nécessaire » | Passe-la par l'installation USB |
| « pas de réponse de la montre » | Vérifie qu'elle est connectée, puis recommence |
| « échec : … » | Recommence. La montre garde son ancien firmware. |

Le bouton **Mettre à jour** reste grisé tant qu'aucun firmware n'a été déposé.

## Émoticônes

### La Régie affiche « ✗ absente »

**Cause** : la montre n'a pas encore cette image. Elle n'a rien affiché et n'a pas vibré.

**Solution** : regarde la colonne Émoticônes de **Réglages › Montres**.

| La colonne affiche | Solution |
|---|---|
| « Base 20/24 », sans ✓ | Téléchargement en cours : attends. Compte environ 1 min pour les 36 émoticônes de base. |
| « firmware trop ancien » | [Mets la montre à jour](materiel.md#mettre-à-jour-sans-fil) (0.4.0 au moins) |
| « échec : serveur injoignable », « delai depasse »… | Redémarre la montre (appui 6 s, puis 1 s) : elle reprend le téléchargement |

Choisis la banque active à l'avance, pas juste avant le spectacle. Dans la grille, un **!** sur une image signale une montre sélectionnée qui ne l'a pas.

### Le bouton Émoticônes n'apparaît pas

**Solution** : coche **Réglages › Régie › Émoticônes**.

### La grille affiche « Banque vide »

**Cause** : la banque active ne contient aucune image.

**Solution** : choisis une autre banque dans **Réglages › Banque d'émoticônes**, ou ajoute des images à celle-ci.

## Page public

### La page public reste vide sur un autre appareil

**Cause** : l'adresse `localhost` ne marche que sur l'ordinateur d'Improlex.

**Solution** : sur l'autre appareil, ouvre l'adresse affichée en haut des **Réglages** (`http://192.168.….:47800/public`). Il doit être sur le même Wi-Fi.

### « connexion au serveur… » en bas à droite

**Cause** : la page ne joint plus Improlex. Il a été fermé, ou le réseau est coupé.

**Solution** : relance Improlex ou rétablis le réseau. La page se reconnecte seule.

### Les bords de l'écran sont coupés

**Solution** : augmente **Réglages › Page public › Marges**.

### Une montre manque sur la page public

**Solution** : augmente **Réglages › Montres › Montres affichées**. La page public affiche les mêmes montres que la Régie.

### Les messages ne s'animent pas, ou la révélation ne marche pas

**Cause** : **Animation public** est décochée. Les messages arrivent alors directement dans les cases.

**Solution** : coche **Animation public**, puis **Révélation public** si besoin. Sans page public ouverte, la révélation est ignorée et les montres reçoivent tout de suite.

## Installation USB

### Rien ne se passe au branchement

**Causes possibles** :
- La page d'installation est masquée (autre onglet, fenêtre réduite). Elle n'installe que si elle est visible.
- Le câble ne fait que la charge. Essaie un autre câble, puis un autre port USB.
- La montre est éteinte ou en veille. Allume-la et touche l'écran.

### « Échec : la montre ne répond pas… »

**Solution** : touche l'écran de la montre, puis **Réessayer**.

### « Ajoute d'abord au moins un Wi-Fi (en haut), puis Réessayer »

**Solution** : remplis la section **1. Wi-Fi des montres**, **Enregistrer**, puis **Réessayer**.

### « Déjà installée : débranche-la »

**Cause** : cette montre vient d'être installée. Improlex ne la réinstalle pas pendant 2 min.

**Solution** : débranche-la. Pour la réinstaller quand même, attends 2 min avant de la rebrancher.

### L'installation échoue toujours

**Symptôme** : le port USB apparaît et disparaît en boucle, ou chaque essai échoue.

**Solution** : en dernier recours, mets la montre en mode téléchargement ([Développement](developpement.md#mode-téléchargement-en-dernier-recours)).
