#!/usr/bin/env bash
# Builds the Menu Studio FOMOD installer zip, the release artifact.
#
# One universal DLL, so no SE/AE choice. The installer asks two questions, the
# scene and the background, and the pair picks one small settings.ini that
# installs into FLICK's folder for the plugin, where FLICK reads it as the
# shipped defaults. The player's changes go to settings_user.ini beside it.
#
# Zip root: fomod/, Images/, core/ (installed to Data), settings/<scene>-<bg>/,
# tools/ (the sky harvester), LICENSE and README.txt (not installed).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VER="$(sed -n 's/^project(MenuStudio VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
DLL="$ROOT/build/release/MenuStudio.dll"
STAGE="$ROOT/release/fomod-stage"
ZIP="$ROOT/release/MenuStudio-$VER.zip"
# Named as a test so it can't be uploaded as the release by mistake
if [ "${MS_ALLOW_MISSING_SHOTS:-0}" = "1" ]; then
    ZIP="$ROOT/release/MenuStudio-$VER-TEST-no-shots.zip"
fi

[ -f "$DLL" ] || { echo "no DLL at $DLL - build first"; exit 1; }

# The installer pictures, read from the XML so a new option can't forget its
# file. Checked before the old zip goes, so a refused run leaves it in place.
STAND_IN=()
missing=0
while IFS= read -r img; do
    if [ -f "$ROOT/fomod/images/$img" ]; then continue; fi
    if [ "${MS_ALLOW_MISSING_SHOTS:-0}" = "1" ]; then
        echo "WARNING: fomod/images/$img is missing, shipping the banner in its place (test zip only)"
        STAND_IN+=("$img")
    else
        echo "missing installer picture: fomod/images/$img (named by fomod/ModuleConfig.xml)"
        missing=1
    fi
done < <(grep -o 'Images\\\\[^"]*' "$ROOT/fomod/ModuleConfig.xml" |
         sed 's|Images\\\\||' | grep -v '^menustudio.png$' | sort -u)
[ "$missing" = 0 ] || {
    echo "Drop the pictures in fomod/images/ and package again, or set"
    echo "MS_ALLOW_MISSING_SHOTS=1 for a test zip with the banner standing in."
    exit 1
}

# The installer copy is unisex, as the player's character can be anyone
if grep -qiE '\b(her|hers|she|herself)\b' "$ROOT/fomod/ModuleConfig.xml"; then
    echo "fomod/ModuleConfig.xml calls the player's character 'her'. Use 'your character', or they/them:"
    grep -niE '\b(her|hers|she|herself)\b' "$ROOT/fomod/ModuleConfig.xml"
    exit 1
fi

rm -rf "$STAGE" "$ZIP"

# Metadata, banner and the per-option pictures
mkdir -p "$STAGE/fomod" "$STAGE/Images"
cp "$ROOT/fomod/info.xml" "$ROOT/fomod/ModuleConfig.xml" "$STAGE/fomod/"
cp "$ROOT/fomod/banner.png" "$STAGE/Images/menustudio.png"
if ls "$ROOT/fomod/images/"*.png >/dev/null 2>&1; then
    cp "$ROOT/fomod/images/"*.png "$STAGE/Images/"
fi
for img in ${STAND_IN[@]+"${STAND_IN[@]}"}; do
    cp "$ROOT/fomod/banner.png" "$STAGE/Images/$img"
done

# core: the game files. A .png beside a .dds of the same name is the dev source
# it was baked from and stays out; any other .png is shipped art (the cards).
mkdir -p "$STAGE/core/SKSE/Plugins"
cp "$DLL" "$STAGE/core/SKSE/Plugins/"
cp -r "$ROOT/dist/meshes"    "$STAGE/core/meshes"
cp -r "$ROOT/dist/textures"  "$STAGE/core/textures"
cp -r "$ROOT/dist/Interface" "$STAGE/core/Interface"
while IFS= read -r png; do
    if [ -f "${png%.png}.dds" ]; then rm -f "$png"; fi
done < <(find "$STAGE/core/textures" -iname "*.png")
[ "$(find "$STAGE/core/textures/mtb/backdrops" -iname "*.png" 2>/dev/null | wc -l)" -ge 1 ] ||
    { echo "no background card pictures reached the package - the picker would draw blank"; exit 1; }
[ "$(find "$STAGE/core/Interface/Translations" -name "Menu Studio_*.txt" | wc -l)" -ge 1 ] ||
    { echo "no translation files reached the package"; exit 1; }

# The starting settings, one per pair of answers. The names match the scene
# flags and the backgrounds' names in src/BackdropPacks.cpp and the XML.
SCENES="off solo void stage"
BACKGROUNDS="blank constellation vampire aurora custom"
for scene in $SCENES; do
    case "$scene" in
        off)   mode=0 ;;
        solo)  mode=1 ;;
        void)  mode=2 ;;
        stage) mode=3 ;;
    esac
    for bg in $BACKGROUNDS; do
        dir="$STAGE/settings/$scene-$bg"
        mkdir -p "$dir"
        printf '[Space]\r\niMode=%s\r\n\r\n[Presets]\r\nsBackground=%s\r\n' "$mode" "$bg" > "$dir/settings.ini"
        grep -q "settings\\\\$scene-$bg\\\\settings.ini" "$ROOT/fomod/ModuleConfig.xml" ||
            { echo "fomod/ModuleConfig.xml has no pattern installing settings/$scene-$bg"; exit 1; }
    done
done

# The sky harvester at the archive root, as a script under Data would do
# nothing and could collide with another mod's. It mustn't name a path on
# this machine.
mkdir -p "$STAGE/tools"
cp "$ROOT/tools/harvest_backdrops.py" "$ROOT/tools/bsa_extract.py" "$ROOT/tools/bsa_list.py" "$STAGE/tools/"
if grep -rlE "C:.(Games.Nolvus|Studios.Mod Studio)" "$STAGE/tools/" >/dev/null 2>&1; then
    grep -rnE "C:.(Games.Nolvus|Studios.Mod Studio)" "$STAGE/tools/"
    echo "a shipped tool still names a path on this machine"
    exit 1
fi

cp "$ROOT/LICENSE" "$STAGE/"
cat > "$STAGE/README.txt" <<'EOF'
Menu Studio
A clean studio of your choosing around your character in menus, with
Show Player In Inventory. One download for Skyrim SE and AE.

Your load order's own skies, in the background picker
  tools/harvest_backdrops.py finds every sky dome your mods install,
  vanilla and modded, loose and inside BSAs, and writes them into Menu
  Studio as a pack of backgrounds. Needs Python 3. Run it once, and
  again whenever your load order changes:

    python tools/harvest_backdrops.py

  It reads ModOrganizer.ini for the rest. Instructions and what to do
  when it can't find MO2 are on the mod page.

Mod page, documentation, changelog and support:
  https://www.nexusmods.com/skyrimspecialedition/mods/185362

Source code:
  https://github.com/maartenharms/menu-studio

Licensed under GPL-3.0 (see LICENSE).
EOF

(cd "$STAGE" && powershell -NoProfile -Command \
    "Compress-Archive -Path * -DestinationPath '$(cygpath -w "$ZIP")' -Force")

echo "packaged FOMOD: $ZIP"
