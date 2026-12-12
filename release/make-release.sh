#!/bin/sh
# Crée une release GitHub : ./release/make-release.sh 0.3.0
# Produit 3 zips faciles à utiliser (app Mac Apple Silicon / Intel, exe Windows) et les publie avec release/NOTES.md.
set -e
V="$1"; [ -n "$V" ] || { echo "usage: $0 <version>  (ex: 1.0.1)"; exit 1; }
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
# Version d'Improlex : celle de main.go (affichée dans la Régie). Le firmware a la sienne (FW_VERSION).
APPV="$(sed -n 's/^const appVersion = "\(.*\)"/\1/p' main.go)"
[ "$V" = "$APPV" ] || { echo "version $V différente de appVersion ($APPV) dans main.go"; exit 1; }
./build.sh >/dev/null
OUT="$(mktemp -d)"
mk_app() { # $1 binaire dans dist/, $2 nom du zip
  A="$OUT/Improlex.app"; rm -rf "$A"; mkdir -p "$A/Contents/MacOS" "$A/Contents/Resources"
  cp "dist/$1" "$A/Contents/MacOS/improlex-bin"
  cat > "$A/Contents/MacOS/Improlex" <<'SH'
#!/bin/sh
# Ouvre Improlex dans une fenêtre Terminal (adresse visible, fermer = arrêter).
# Noms, photos, setups et journaux : ~/Documents/Improlex (repris de ~/Documents/StageWatch, l'ancien nom)
DIR="$(cd "$(dirname "$0")" && pwd)"
D="$HOME/Documents/Improlex"
[ -d "$HOME/Documents/StageWatch" ] && [ ! -d "$D" ] && mv "$HOME/Documents/StageWatch" "$D"
mkdir -p "$D"
rm -f "$D/.stagewatch"
cp -f "$DIR/improlex-bin" "$D/.improlex" && chmod +x "$D/.improlex"
open -a Terminal "$D/.improlex"
SH
  chmod +x "$A/Contents/MacOS/Improlex" "$A/Contents/MacOS/improlex-bin"
  # Icône : la couronne du logo
  if sips -s format icns web/crown.png --out "$A/Contents/Resources/Improlex.icns" >/dev/null 2>&1; then ICON="<key>CFBundleIconFile</key><string>Improlex</string>"; else ICON=""; fi
  cat > "$A/Contents/Info.plist" <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>Improlex</string>
<key>CFBundleExecutable</key><string>Improlex</string>
<key>CFBundleIdentifier</key><string>com.alainicolas.improlex</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>$V</string>
$ICON
</dict></plist>
PL
  (cd "$OUT" && ditto -c -k --keepParent Improlex.app "$2" && rm -rf Improlex.app)
}
mk_app Improlex-mac-arm64 Improlex-Mac-Apple-Silicon.zip
mk_app Improlex-mac-intel Improlex-Mac-Intel.zip
(cd dist && zip -q "$OUT/Improlex-Windows.zip" Improlex.exe)
# Firmware des montres (mise à jour sans fil depuis la Régie) : ne contient aucun mot de passe
(cd firmware && ~/.pio-venv/bin/pio run -e twatch -s) && cp firmware/.pio/build/twatch/firmware.bin "$OUT/Improlex-firmware.bin"
git tag -a "v$V" -m "Improlex v$V"
git push origin "v$V"
gh release create "v$V" "$OUT"/*.zip "$OUT"/Improlex-firmware.bin --title "Improlex v$V" --notes-file release/NOTES.md
