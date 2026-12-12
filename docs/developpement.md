# Développement

Pour lire ou modifier le code. Le mode d'emploi est dans le [guide de la Régie](guide.md) et dans [Matériel](materiel.md).

- [Architecture](#architecture)
- [Structure du dépôt](#structure-du-dépôt)
- [Lancer et compiler le serveur](#lancer-et-compiler-le-serveur)
- [Fichiers de données](#fichiers-de-données)
- [Protocole](#protocole)
- [Animation de la page public](#animation-de-la-page-public)
- [Émoticônes](#émoticônes)
- [Firmware](#firmware)
- [Publier une version](#publier-une-version)

## Architecture

- **Serveur** : un seul exécutable Go. Il sert les pages, parle aux montres en WebSocket et embarque tout : `web/`, les émoticônes de base et le firmware d'installation.
- **Pages** : HTML et JavaScript simples, sans framework ni étape de build.
- **Montres** : firmware Arduino compilé avec PlatformIO (`firmware/`).
- **Découverte** : le serveur s'annonce en UDP broadcast ; la montre s'y connecte en WebSocket.
- Le serveur est la référence : il tient l'état des montres, planifie les animations et garantit la livraison.

Le simulateur (`/sim`) suit exactement le même protocole que le firmware.

## Structure du dépôt

| Chemin | Contenu |
|---|---|
| `main.go` | Hub, WebSocket, routes HTTP, annonce UDP, journal, file d'animation, mises à jour sans fil |
| `auth.go` | Mot de passe, session, protection des routes |
| `setups.go` | Setups : enregistrer, charger, exporter, importer |
| `emoticones.go` | Bibliothèque, banques, synchronisation des montres |
| `install.go` | Installation USB : surveillance des ports, bloc Wi-Fi |
| `flasher.go` | Chargeur ROM de l'ESP32-S3, porté d'esptool 4.5, sans outil externe |
| `ports_darwin.go`, `ports_other.go` | Détection des ports USB des montres |
| `title_*.go` | Titre de la fenêtre console |
| `web/` | Pages `admin`, `public`, `sim`, `install`, `login` ; `common.js` (connexion, grille 12 × 8, disposition) ; `theme.css` |
| `emoticones-base/` | 36 PNG de base, `base.json`, `make.py`, licence |
| `firmware/` | Firmware PlatformIO ; `install/` contient les images flashées par l'installation USB |
| `build.sh` | Exécutables Mac et Windows dans `dist/` |
| `release/` | `make-release.sh` et `NOTES.md` |
| `NEXTSTEPS.md` | État du projet et ce qui reste à tester |

## Lancer et compiler le serveur

Il faut Go 1.27.3 ou plus (voir `go.mod`).

```sh
go run .            # serveur de développement
./build.sh          # dist/Improlex-mac-arm64, dist/Improlex-mac-intel, dist/Improlex.exe
```

| Option | Effet |
|---|---|
| `-port 9000` | Port HTTP et WebSocket. Par défaut : 47800, ou le premier libre jusqu'à 47809. |
| `-no-browser` | N'ouvre pas le navigateur au lancement |
| `-reset-password` | Remet le mot de passe « improlex », l'active, puis démarre normalement |

Le serveur teste aussi `127.0.0.1` avant de prendre un port : une autre app qui n'écoute qu'en local masquerait Improlex dans le navigateur.

**Dossier de données** : celui de l'exécutable. Avec `go run .`, c'est le dossier courant ; les fichiers créés à la racine du dépôt sont ignorés par git. L'app Mac copie l'exécutable dans `~/Documents/Improlex/.improlex` et le lance dans le Terminal.

## Fichiers de données

| Fichier | Contenu |
|---|---|
| `improlex-config.json` | Noms, versions des photos, musiciens, nombre de montres, options, titre et marges du public, Wi-Fi de l'installation USB (avec mots de passe), mot de passe (sel et empreinte), secret de session |
| `photos/<n>.img` | Photo de la montre n (la Régie envoie un JPEG carré de 512 px) |
| `setups/*.json` | Setups (format ci-dessous) |
| `emoticones/emoticones.json` | Images importées, banques, banque active |
| `emoticones/<clé>.png` | Images importées |
| `logs/show-AAAA-MM-JJ.log` | Journal : envois, accusés, connexions, batterie toutes les 5 min |
| `firmware.bin` | Firmware déposé pour la mise à jour sans fil |

Un `improlex-config.json` ou `emoticones.json` illisible n'est pas écrasé : une copie `….illisible-AAAAMMJJ-HHMMSS.json` est gardée, et le serveur repart des valeurs par défaut.

**Format d'un setup** : `{app:"improlex", version:1, name, saved, count, title, watches:[{id, name, musician, photo}], emoBank, emoBankName}`. La photo est une URI `data:`. Les marges et les options d'animation n'en font pas partie.

## Protocole

### Découverte

Chaque seconde, le serveur envoie `STAGEWATCH <port>` en UDP vers l'adresse de broadcast de chaque interface, port **47808**. Les interfaces sans broadcast (VPN) sont ignorées.

La montre se connecte à `ws://<adresse>:<port>/ws?role=watch`. Elle ne change de serveur que si le sien ne s'est pas annoncé depuis 5 s. `SERVER_FALLBACK_HOST` (`config.h`) donne une adresse de secours si la découverte échoue.

### Rôles WebSocket

Tous les messages sont du JSON avec un champ `type`. Le rôle est donné par `/ws?role=…`.

| Rôle | Client | Mot de passe |
|---|---|---|
| `watch` | Montre ou simulateur | non |
| `public` | Page public | non |
| `admin` | Régie | oui, et même origine |
| `install` | Page d'installation USB | oui, et même origine |

### Montre → serveur

| Type | Champs | Quand |
|---|---|---|
| `hello` | `id, battery, mv, chg, usb, fw, mac, wifi, slot, rssi, lum, emoCap, netCap` | À la connexion. Renvoyé sur la même connexion si la luminosité, un Wi-Fi ou le numéro change. Le simulateur envoie `{id, battery, sim:true}`. |
| `hb` | `battery, mv, chg, usb, rssi` | Toutes les 10 s |
| `ack` | `msgId` | Message ou émoticône affiché |
| `nack` | `msgId` | Émoticône absente : rien affiché |
| `emo-state` | `base, imp, done, total, err` | Clés présentes dans les emplacements, avancement du téléchargement |
| `ota` | `state` (`start`, `progress`, `ok`, `refused`, `error`), `pct, err` | Mise à jour sans fil |
| `wifi-refused` | | Réseau en cours d'utilisation : non modifié |
| `wifi-result` | `slot, ok, why` (`absent`, `refused`, `fail`), `rssi, srv` | Résultat d'un `wifi-test`, envoyé à la reconnexion. `srv` : annonce d'Improlex entendue sur ce réseau. |

### Serveur → montre

| Type | Champs | Effet |
|---|---|---|
| `msg` | `msgId, text` | Affiche le texte (3 vibrations) |
| `img` | `msgId, key` | Affiche l'émoticône de cette clé |
| `clear` | | Efface l'écran |
| `emo-sync` | `bank, base, keys` | Clés des 36 images de base (dans l'ordre des emplacements) et de la banque active |
| `emo-wipe` | | Vide les emplacements des imports |
| `wifi` | `slot, ssid, pass` | Écrit le réseau 0 à 2. `ssid` vide : efface. |
| `wifi-test` | `slot` | Essaie le réseau (15 s, puis 3 s d'écoute de l'annonce) et revient sur le sien |
| `wifi-use` | `slot` | Passe sur ce réseau |
| `lum` | `value` | Luminosité de 10 à 100 % |
| `ota` | | Télécharge `GET /firmware.bin` et l'installe |
| `taken` | `id` | Numéro déjà pris par une autre montre (ou, pour le simulateur, par une vraie montre) |

### Régie → serveur

| Type | Champs |
|---|---|
| `send` | `targets` (`[1,3]` ou `"all"`), puis `text` ou `emo` (id de l'image) |
| `clear` | `targets` |
| `rename` | `id, name, musician` |
| `settings` | `animate, reveal` |
| `display` | `count, title, margin, shortcuts, emoOn` (chacun facultatif) |
| `emo-wipe` | `targets` |
| `wifi` | `targets, slot, ssid, pass` |
| `wifi-test`, `wifi-use` | `targets, slot` |
| `lum` | `targets, value` |
| `ota` | `targets` |

### Serveur → Régie et page public

| Type | Contenu |
|---|---|
| `state` | `watches` (état complet de chaque montre), `history` (50 derniers), `settings {animate, reveal, count, title, margin, shortcuts, emo}`, `emo {bank, items}` |
| `send` | `batch {id, to, text, emo, delay, dur, show, reveal}` : envoi à animer |
| `ack` | `msgId, id` |
| `cleared` | `ids` |

### Installation USB

| Sens | Type | Champs |
|---|---|---|
| page → serveur | `install-wifi` | `nets [{ssid, pass, keep}]` (3 au plus ; `keep` garde le mot de passe enregistré) |
| page → serveur | `install-retry` | `port` |
| serveur → page | `install` | `fw, error, wifi [{ssid, hasPass}], jobs` |
| serveur → page | `install-error` | `error` |

La page se met en pause quand son onglet est masqué. Le serveur ne surveille les ports USB que si une page d'installation est connectée.

### Routes HTTP

| Route | Accès | Rôle |
|---|---|---|
| `/` | | Redirige vers `/admin` |
| `/admin`, `/sim`, `/install` | mot de passe | Pages |
| `/public` | libre | Page public |
| `/login`, `/logout` | libre | Connexion (cookie `improlex_session`, 90 jours), déconnexion |
| `/photo/<n>` | libre | Photo d'une montre |
| `/emo/<clé>.png`, `/emo/<clé>.bin` | libre | Émoticône en PNG (pages) ou en RGB565 brut (montres, 115 200 octets) |
| `/firmware.bin` | libre | Firmware déposé, envoyé d'un bloc (le client OTA de l'ESP32 parle HTTP/1.0) |
| `/api/photo?id=n` | mot de passe | `POST` (JPEG, PNG ou WebP, 5 Mo au plus) ou `DELETE` |
| `/api/emo` | mot de passe | `GET` ; `POST ?import&name=…` ; `POST {op: rename, delete, bank-save, bank-delete, activate}` |
| `/api/setups` | mot de passe | Liste ; `POST {action: save, load, delete, reset}` ; `?export=<nom>` ; `?import` (409 si le setup existe, `&replace` pour le remplacer) |
| `/api/firmware` | mot de passe | `GET` : infos ; `POST` : dépose un firmware (3 Mo au plus, commence par `0xE9`, contient `SWFW:<version>`) |
| `/api/password` | mot de passe | `GET` ; `POST {enabled, password}` |
| `/api/info` | mot de passe | Adresses IP, port et version d'Improlex |

Les fichiers `.html` ne sont pas servis directement. Une requête qui modifie quelque chose depuis une autre origine reçoit 403. Un mauvais mot de passe attend 700 ms avant de répondre.

### Règles de livraison

- **Message non confirmé** : renvoyé à la reconnexion de la montre, sauf s'il attend une révélation ou si l'émoticône manque. Même `msgId` : la montre accuse réception sans revibrer.
- **Révélation** : seulement si l'animation est active, la révélation cochée et une page public ouverte. Sinon le journal note « RÉVÉLATION ignorée ».
- **Effacer** annule les révélations en attente des montres visées.
- **Numéro en double** : avec une adresse MAC (firmware 0.4.2), la seconde montre reçoit `taken`. Sans adresse, deux remplacements en moins de 30 s marquent un conflit pendant 60 s. Le simulateur ne prend jamais la place d'une vraie montre.
- **Mise à jour sans fil** : il faut le firmware 0.2 au moins. Vers 0.2.7 ou plus, une montre en dessous de 0.2.7 est refusée (son Wi-Fi venait du firmware). Sans réponse au bout de 30 s : « pas de réponse de la montre ».
- **Wi-Fi depuis la Régie** (`wifi-test`, `wifi-use`) : seulement pour les montres qui envoient `netCap` (firmware 0.5.0). La montre quitte Improlex le temps de l'opération ; le champ `net` de la montre suit l'opération et garde le résultat jusqu'à la reconnexion suivante. Passage réussi : la montre revient avec `slot` égal au réseau demandé. Sans nouvelles au bout de 60 s (test) ou 4 min (passage) : « sans nouvelles ».
- **Texte** : la limite réelle est la grille 12 × 8, vérifiée par la Régie (`wrapGrid` dans `common.js`, même découpe que le firmware). Le serveur tronque au-delà de 120 caractères.

## Animation de la page public

Le serveur planifie chaque envoi dans une file ; la page public suit ce planning (`batch.delay`, `dur`, `show`).

| Durée | Valeur |
|---|---|
| Message au centre | 2,5 s + 0,45 s par mot, entre 3,5 et 12 s. × 0,6 si la file a du retard (jamais sous 3,5 s). |
| Émoticône au centre | 3,5 s |
| Vol et atterrissage | 1,8 s |
| Pause entre deux envois | 0,3 s |
| Case allumée, puis contour | 20 s, puis jusqu'à 1 min |
| Battement de la case du musicien | Pendant la révélation, puis 10 s |

La disposition (`showLayout` dans `common.js`) est partagée par la Régie et la page public.

## Émoticônes

- **Format** : 240 × 240, RGB565 octet de poids fort en premier (115 200 octets). La clé est faite des 8 premiers octets du SHA-256 de ces données, soit 16 caractères hexadécimaux.
- **Base** : 36 images embarquées (`emoticones-base/`, id `base:<nom>`). **Ne change jamais l'ordre de `base.json`** : il donne les emplacements 0 à 35 de la montre, qui retéléchargerait les images déplacées.
- **Régénérer les PNG de base** : `python3 emoticones-base/make.py` (Python 3, Pillow, accès Internet ; source Noto Emoji 2D/png/512).
- **Banques** : 36 cases au plus, cases vides permises. « Base » (24 images) est figée. Une seule banque active.
- **Bibliothèque** : 300 images importées au plus. Le navigateur recadre l'image en 240 × 240, le serveur la convertit en RGB565. Nom : 30 caractères au plus.
- **Montre** : 36 emplacements de base et 50 d'imports. Quand il faut de la place, l'import le plus ancien hors de la banque active est remplacé.

## Firmware

### Outils

```sh
python3 -m venv ~/.pio-venv && ~/.pio-venv/bin/pip install platformio
```

Les versions sont figées pour la stabilité : `espressif32@6.3.0` (Arduino core 2.0.9, recommandé par LilyGO) et les bibliothèques de `firmware/platformio.ini`. Ne les mets pas à jour sans tester sur une vraie montre.

### Compiler et flasher à la main

```sh
cd firmware
~/.pio-venv/bin/pio run -e twatch              # compiler
~/.pio-venv/bin/pio run -e twatch -t upload    # compiler et flasher
```

La montre doit être allumée et réveillée (toucher l'écran), sinon le flash échoue avec « No serial data received ». Pas besoin d'ouvrir la montre. Elle garde ses Wi-Fi et son numéro.

Une montre jamais passée par l'installation USB n'a aucun Wi-Fi : son écran d'info affiche « aucun ».

### Logs

```sh
~/.pio-venv/bin/pio run -e twatch-debug -t upload && ~/.pio-venv/bin/pio device monitor
```

Ne laisse pas le firmware `twatch-debug` sur une montre : il peut l'empêcher de démarrer sur batterie.

### Mode téléchargement (en dernier recours)

Si le port USB apparaît et disparaît en boucle, ou si le flash échoue toujours, suis la [procédure LilyGO](https://github.com/Xinyuan-LilyGO/LilyGoLib/blob/master/docs/lilygo-t-watch-s3.md#entering-download-mode-on-the-t-watch-s3) :

1. Ouvre le capot et soulève la batterie sans tirer sur ses fils.
2. Maintiens le bouton BOOT ([photo](https://github.com/Xinyuan-LilyGO/LilyGoLib/blob/master/docs/images/twatchs3-bootbutton.jpg)), appuie 1 s sur la couronne, relâche BOOT.
3. Flashe, puis éteins et rallume la montre : il n'y a pas de bouton reset.

Firmware d'usine LilyGO, pour tester le matériel : `twatchs3-sx1262-factory-*.bin` dans [LilyGoLib/firmware](https://github.com/Xinyuan-LilyGO/LilyGoLib/tree/master/firmware), à écrire à l'adresse 0x0.

### Réglages (`firmware/src/config.h`)

| Constante | Valeur | Rôle |
|---|---|---|
| `FW_VERSION` | `"0.5.0"` | Version du firmware, propre au firmware (Improlex a la sienne, `appVersion` dans `main.go`). Lue par le serveur dans la chaîne `SWFW:` du binaire. |
| `SERVER_FALLBACK_HOST` | `""` | Adresse de secours si la découverte UDP échoue (avec `SERVER_PORT`) |
| `DISCOVERY_PORT` | 47808 | Port de l'annonce UDP |
| `BRIGHT_FULL`, `BRIGHT_DIM`, `BRIGHT_IDLE` | 255, 60, 25 | Luminosité : message, après 30 s, au repos |
| `FULL_MS`, `SCREEN_OFF_MS` | 30 s, 2 min | Pleine luminosité, extinction de l'écran |
| `HEARTBEAT_MS` | 10 s | Battement vers le serveur |
| `BUZZ_COUNT`, `BUZZ_ON_MS`, `BUZZ_OFF_MS`, `BUZZ_POWER` | 3, 400, 180, 50 % | Vibration. À pleine puissance, le boîtier résonne et s'entend. |
| `MAX_WATCHES` | 14 | Identique à `maxWatches` dans `main.go` |

Autres points :
- Ne mets jamais de mot de passe Wi-Fi dans le firmware : il est public. Les réseaux sont écrits par l'installation USB, puis par la Régie.
- Courant de charge : 125 mA. Ne l'augmente pas, ça abîme la batterie (recommandation LilyGO).
- La jauge de batterie est calibrée une fois, au premier démarrage, avec le profil LilyGO 470 mAh (`battery_cal.h`).
- `WiFi.setSleep(false)` minimise la latence au prix de la batterie.
- Wi-Fi (`main.cpp`) : au démarrage, le dernier réseau où Improlex a été trouvé (préférence `net`), puis les suivants, 15 s chacun (`WIFI_TRY_MS`). Connectée sans Improlex pendant `SRV_WAIT_MS` (60 s) : réseau suivant, s'il y en a un autre. Pendant un test (`netTick`), `ws.loop()` est suspendu et une annonce d'Improlex ne fait pas changer de serveur.
- Écran et broches repris du dépôt `Xinyuan-LilyGO/TTGO_TWatch_Library`, branche `t-watch-s3`.

### Mémoire de la montre

La partition `ffat` (9,9 Mo) ne sert pas au système de fichiers :
- **64 premiers Ko** : bloc Wi-Fi écrit par l'installation USB (`SWCF`, version 1, 3 réseaux, CRC32). Le firmware le lit une fois au démarrage, l'enregistre dans ses préférences, puis l'efface.
- **86 emplacements de 116 Ko** pour les émoticônes : 36 de base, 50 d'imports. L'en-tête `SWEM` est écrit en dernier, après vérification de l'empreinte : une coupure laisse un emplacement vide, jamais une image abîmée.

Le téléchargement avance par blocs de 4 Ko dans `loop()`, après les messages. Une image est essayée 3 fois, puis abandonnée jusqu'au prochain `emo-sync`.

### Firmware de l'installation USB

L'installation USB flashe `firmware/install/` (bootloader, partitions, `boot_app0`, firmware), embarqué dans l'app. Pour le remplacer :

```sh
./firmware/make-install.sh && ./build.sh
```

Pas besoin de le faire à chaque version : les montres se mettent ensuite à jour sans fil.

## Publier une version

Improlex et le firmware ont chacun leur version : `appVersion` dans `main.go` (affichée en haut des Réglages) et `FW_VERSION` dans `config.h`. Le firmware ne change de version que s'il change.

1. Mets à jour `appVersion`, `release/NOTES.md` (nouveautés, version du firmware livré) et, si le firmware change, `FW_VERSION` puis `./firmware/make-install.sh`.
2. Fusionne dans `main`, puis lance `./release/make-release.sh 1.0.1` depuis `main` à jour. Le script refuse une version différente de `appVersion`.

Le script compile le serveur, fait les zips (`Improlex-Mac-Apple-Silicon.zip`, `Improlex-Mac-Intel.zip`, `Improlex-Windows.zip`), compile `Improlex-firmware.bin`, crée et pousse le tag `v1.0.1`, puis publie la release avec `release/NOTES.md`. Il faut `gh` connecté et PlatformIO.

`release/NOTES.md` est affiché sur la page de la release : ses liens doivent être absolus (`https://github.com/alainicolas/improlex/blob/main/…`).
