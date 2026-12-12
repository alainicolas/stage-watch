# Matériel : Wi-Fi et montres

Pour préparer le réseau et les montres. Une fois installées, les montres se règlent sans câble depuis la Régie. En cas de problème : [Dépannage](depannage.md).

- [Ce qu'il faut](#ce-quil-faut)
- [Wi-Fi et routeur](#wi-fi-et-routeur)
- [Installer une montre neuve](#installer-une-montre-neuve)
- [La couronne](#la-couronne)
- [Ce qu'affiche la montre](#ce-quaffiche-la-montre)
- [Régler les montres à distance](#régler-les-montres-à-distance)
- [Mettre à jour sans fil](#mettre-à-jour-sans-fil)
- [Batterie](#batterie)
- [Avant le spectacle](#avant-le-spectacle)

## Ce qu'il faut

- Des montres **LilyGO T-Watch S3**, 14 au plus. Garde une ou deux montres de rechange.
- Un câble **micro-USB de données**. Certains câbles ne font que la charge : rien ne se passe au branchement.
- Un **Wi-Fi en 2,4 GHz**. Un petit routeur dédié, avec son propre nom et son mot de passe, est le plus sûr.
- L'ordinateur qui fait tourner Improlex, sur ce même Wi-Fi.

## Wi-Fi et routeur

Les montres trouvent l'ordinateur toutes seules : Improlex s'annonce sur le réseau chaque seconde. Pas d'adresse à saisir, pas besoin d'Internet.

Ce qu'il faut vérifier :
- **2,4 GHz** : les montres ne voient pas les réseaux 5 GHz.
- **Même réseau** pour l'ordinateur et les montres.
- **Isolation des clients** désactivée sur le routeur (« AP isolation », « client isolation »). Sinon les montres ne voient pas l'ordinateur.
- **Pas de VPN** sur l'ordinateur pendant le spectacle, ou un VPN qui autorise l'accès au réseau local.
- **Pare-feu** : Improlex doit être autorisé ([Dépannage](depannage.md#les-montres-ne-trouvent-pas-lordinateur)).

Sans routeur dédié, tout Wi-Fi 2,4 GHz convient : chez toi, celui de la salle, ou le partage de connexion d'un téléphone. Sur iPhone, active **Optimiser la compatibilité**.

Ces réseaux posent souvent problème :
- Wi-Fi invité ou d'hôtel : les appareils y sont isolés les uns des autres.
- Wi-Fi avec une page de connexion.
- Wi-Fi d'entreprise, qui demande un identifiant personnel.
- Réseau saturé.

Chaque montre retient **3 réseaux**. Au démarrage, elle essaie d'abord le dernier réseau où elle a trouvé Improlex, puis les autres (15 s chacun). Connectée à un réseau où Improlex n'est pas, elle passe au suivant au bout d'1 min : elle finit sur le réseau de l'ordinateur. Tant qu'elle cherche, son écran d'accueil affiche le réseau utilisé (firmware 0.5.0).

## Installer une montre neuve

Une fois par montre, par câble, sur Mac ou Windows. L'installation écrit le firmware et les Wi-Fi.

1. Dans la Régie : **Réglages › Mise à jour des montres › Ouvrir l'installation USB**.
2. Section **1. Wi-Fi des montres** : saisis jusqu'à 3 réseaux (mot de passe de 8 caractères au moins), puis **Enregistrer**.
3. Branche la montre avec le câble de données. Allume-la avec la couronne et touche l'écran pour la réveiller.
4. L'installation démarre seule et dure environ 30 s. Attends « Installée (firmware …) : débranche-la et branche la suivante ».
5. Donne-lui son numéro avec la couronne (voir plus bas). Une montre neuve démarre avec le numéro 1.
6. Colle une étiquette avec le numéro au dos.

Laisse la page ouverte et visible : si son onglet est masqué, elle n'installe rien. Une montre branchée pour charger n'est donc pas réinstallée par erreur.

Tu peux brancher plusieurs montres en même temps. Une montre réinstallée garde son numéro, mais ses 3 Wi-Fi sont remplacés par ceux de la page.

Les mots de passe Wi-Fi restent sur l'ordinateur, dans `improlex-config.json`. Ils ne sont ni dans le firmware ni sur GitHub.

## La couronne

La couronne est le bouton sur le côté de la montre.

| Geste | Effet |
|---|---|
| Appui 1 s, montre éteinte | Allume la montre |
| Appui court, écran éteint | Rallume l'écran sur le dernier message |
| Appui court | Écran d'info pendant 5 s. Un 2ᵉ appui court revient tout de suite. |
| Appui long (environ 1,5 s) | Menu « Numero de montre » |
| Dans le menu : appui court | Numéro suivant, de 1 à 14, puis retour à 1 |
| Dans le menu : appui long | Valide le numéro (3 vibrations) |
| Dans le menu : 8 s sans appui | Quitte sans rien changer |
| Appui 6 s | Éteint la montre |

Le numéro reste en mémoire dans la montre.

## Ce qu'affiche la montre

La montre écrit sans accents : la police de l'écran n'en a pas.

- **Au repos** : son numéro en grand, en gris. Sans Improlex (firmware 0.5.0), deux lignes dessous disent où elle en est : « Connexion au Wi-Fi... », « Recherche d'Improlex... », « Test du reseau 2 » ou « Aucun Wi-Fi », puis le réseau, par exemple « Wi-Fi 1 : Salle ».
- **Barre du haut** : numéro, pastille verte si la montre est connectée (rouge sinon), batterie en %. Sous 20 %, la batterie passe en rouge.
- **Message** : 3 vibrations, puis le texte centré sur une grille de 12 colonnes × 8 lignes.
- **Émoticône** : 3 vibrations, puis l'image en plein écran. Si la montre n'a pas l'image, elle ne fait rien.
- **Numero deja pris** : une autre montre utilise déjà ce numéro ([Dépannage](depannage.md#numéro-en-double)).
- **Mise a jour 42%**, puis **OK** ou **ECHEC** : mise à jour sans fil en cours.

L'écran est à pleine luminosité 30 s après un message, puis baisse. Il s'éteint au bout de 2 min sans message ni appui, et se rallume au message suivant.

Un message renvoyé après une coupure ne fait pas revibrer la montre s'il est déjà affiché.

### Écran d'info

| Ligne | Contenu |
|---|---|
| Montre | Numéro |
| Wi-Fi | Adresse de la montre. « ... » : connexion en cours. « aucun » : aucun Wi-Fi enregistré. |
| Serveur | Adresse et port de l'ordinateur. « recherche » : pas encore trouvé. |
| Batterie | Pourcentage et tension. « + » : en charge. « ! » : jauge non calibrée. |
| Banque | Banque d'émoticônes active et images présentes, par exemple « Base 24/24 ». « ... » : téléchargement en cours. |
| Version | Version du firmware |

## Régler les montres à distance

**Réglages › Montres** affiche un tableau des montres. Coche une ou plusieurs montres connectées, puis :

| Réglage | Comment |
|---|---|
| **Wi-Fi** | Choisis **Réseau 1**, **2** ou **3**, saisis le nom et le mot de passe, puis **Envoyer**. **Effacer ce réseau** le retire. |
| **Tester un réseau** | Choisis le réseau, puis **Tester le réseau N**. La montre s'y connecte quelques secondes, puis revient seule. La colonne Wi-Fi utilisé affiche le résultat : « OK, −62 dBm » (avec « Improlex vu » si l'ordinateur y est aussi), « introuvable » ou « refusé (mot de passe ?) ». |
| **Passer sur un réseau** | Choisis le réseau, puis **Passer sur le réseau N**, et mets l'ordinateur sur ce réseau. Si la montre n'y trouve pas Improlex, elle revient seule sur un autre réseau (environ 1 min). |
| **Émoticônes** | **Vider les imports** efface les images importées. Celles de la banque active sont retéléchargées aussitôt, les 36 de base restent. |
| **Luminosité** | De 10 à 100 %, puis **Appliquer**. |

La montre garde ces réglages en mémoire. Elle refuse de modifier le réseau qu'elle utilise en ce moment : la colonne État affiche « réseau en cours d'utilisation : non modifié ». Écris le nouveau réseau dans une autre case, ou passe d'abord la montre sur un autre réseau.

Tester et passer sur un réseau demandent le firmware 0.5.0 ou plus. Pendant un test, la montre est « hors ligne » une vingtaine de secondes. Autres messages : [Dépannage](depannage.md#tester-ou-passer-sur-un-réseau).

**Arriver dans une salle** avec un Wi-Fi provisoire (par exemple le partage de connexion d'un téléphone) :
1. Montres et ordinateur sur le Wi-Fi provisoire. Écris le Wi-Fi de la salle dans un réseau libre des montres.
2. **Tester le réseau** : vérifie « OK » et le signal sur chaque montre.
3. **Passer sur le réseau**, puis mets l'ordinateur sur le Wi-Fi de la salle. Les montres réapparaissent dans la Régie.

Le tableau montre aussi la batterie (avec la tension), la version du firmware, le Wi-Fi utilisé, le signal et le nombre de réseaux mémorisés (« 2/3 ▸ » : clique pour voir leurs noms). La colonne Émoticônes indique, par exemple, « Base 24/24 ✓ · imports 3/50 ».

## Mettre à jour sans fil

1. Télécharge **Improlex-firmware.bin** sur la [page de la dernière version](https://github.com/alainicolas/improlex/releases/latest).
2. **Réglages › Mise à jour des montres › Déposer un firmware.bin…**. La carte affiche « Firmware prêt : version … ».
3. Coche les montres dans **Réglages › Montres**.
4. Clique sur **Mettre à jour** et confirme.

Chaque montre doit être branchée ou avoir au moins 50 % de batterie. Elle télécharge le firmware, redémarre seule (environ 30 s) et garde ses réglages. La colonne État suit la progression.

| Fonction | Firmware minimum de la montre |
|---|---|
| Mise à jour sans fil | 0.2 |
| Mise à jour sans fil vers 0.2.7 ou plus | 0.2.7. Avant, branche-la une fois sur l'installation USB : sinon elle perdrait son Wi-Fi. |
| Émoticônes | 0.4.0 |
| « Numero deja pris » | 0.4.2 |
| Tester ou passer sur un réseau, réseau affiché à l'accueil | 0.5.0 |

## Batterie

- La Régie affiche le pourcentage de chaque montre. **Réglages › Montres** donne aussi la tension.
- La tension est plus fiable que le pourcentage : environ 4,2 V pleine, 3,7 V à mi-charge, 3,3 V presque vide.
- La charge est volontairement lente (125 mA), pour ménager la batterie. Compte plusieurs heures.
- Improlex note la batterie de chaque montre toutes les 5 min dans `logs/`. Lis le journal après une répétition pour connaître l'autonomie réelle.

## Avant le spectacle

1. Charge les montres.
2. Allume le routeur et connecte l'ordinateur à son Wi-Fi. Coupe le VPN.
3. Lance Improlex et charge le setup du spectacle.
4. Allume les montres : elles passent au vert dans la Régie.
5. Vérifie la colonne Émoticônes dans **Réglages › Montres** : ✓ pour chaque montre.
6. Ouvre la page public sur l'écran de la salle, en plein écran.
7. Envoie un message de test à toutes les montres, puis **Effacer l'écran**.
8. Passe en **Show**.
