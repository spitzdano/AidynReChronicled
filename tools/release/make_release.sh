#!/usr/bin/env bash
# make_release.sh: build a release and publish it on GitHub (spitzdano/AidynReChronicled).
#
#   tools/release/make_release.sh <version>             build build/release/AidynReChronicled-<version>-linux-x86_64.tar.gz
#   tools/release/make_release.sh <version> --windows   ... and AidynReChronicled-<version>-windows-x86_64.zip
#   tools/release/make_release.sh <version> [--windows] --publish   ... then tag v<version>, push the tag, create the
#                                                       GitHub release with them
#   tools/release/make_release.sh <version> --test [--windows] --publish
#                                                       the same as a GitHub pre-release: a test build, which the game's
#                                                       Updates offers with Test builds on (--patch's slim builds are
#                                                       retired: the updater fetches only what changed)
#   --no-sound   leave out the restored instrument samples (bundled by default: below)
#   --no-hd      leave out the HD upscale packs (bundled by default: below)
#
# The download holds the portable build (tools/ally/build_portable.sh: glibc 2.38+, its own SDL2), the launcher, the
# installer, the Steam shortcut script and its library art, the icon, the title branding pack, the redrawn portraits and icons
# (rechronicled-art: tools/hdui/art_pack.py from art/) and the HD letters (rechronicled-text: tools/hdui/text_pack.py),
# all made here from fonts and our own art,
# README.md (tools/release/README.md) and LICENSE, and the restored instrument samples (sample-packs/
# rechronicled-samples: AudioSR redrawings of the game's own music samples, kept in the private
# AidynReChronicled-Sound repository, the sound/ submodule; spitzdano's call to ship them), and the HD upscale packs
# (hd-ui and hd-world: Real-ESRGAN upscales of the game's own pictures, kept in the private AidynReChronicled-hu-UI-world
# repository, the hd/ submodule; spitzdano's call too), only the pictures the redrawn art doesn't replace (rtz.py
# --without: about 45 MB of their 1.3 GB). Nothing else from the ROM: the game asks for the player's ROM on its first
# start. --publish needs a clean, pushed main branch, so the tag is the commit the binaries were built from.
# The Windows zip (tools/windows/build_windows.sh, cross-compiled here) holds the exe and its DLLs, the same packs and
# Steam art, README.md and LICENSE, in one folder to unpack and play.
# tools/release/notes/<version>.md goes into the GitHub release's notes (what's new), and every download carries
# RELEASE-NOTES.md: all the notes files, newest first. --publish needs this version's notes file.
# In-game updates (src/main/updater.cpp): --publish also makes update.json (tools/release/update_manifest.py: every
# installed file of each platform with its BLAKE2b and the URL of an asset holding it; files unchanged since the base
# release keep that release's URL, the others are uploaded to the "update-files" release as <hash16>-<name>, so a
# version's own release page shows only its downloads), signed with the release
# key (AIDYN_SIGNING_KEY, default ~/Vault/aidyn-release/signing-key.pem: the vault must be open). A full release's base
# is the last full release with a manifest, a test build's the newest release with one.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")/../.."
die() { echo "make_release.sh: $*" >&2; exit 1; }

version=${1:-}
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+(-[a-z0-9.]+)?$ ]] || die "usage: make_release.sh <version, e.g. 0.1.0> [--publish]"
publish=0 windows=0 sound=1 hd=1 test=0
for a in "${@:2}"; do
    case $a in
        --publish) publish=1 ;;
        --windows) windows=1 ;;
        --test) test=1 ;;
        --patch) die "--patch is retired: --test publishes a test build the in-game updater offers" ;;
        --no-sound) sound=0 ;;
        --no-hd) hd=0 ;;
        *) die "unknown option $a" ;;
    esac
done
tag=v$version
name=AidynReChronicled-$version-linux-x86_64
out=build/release
packs=${XDG_DATA_HOME:-$HOME/.local/share}/AidynReChronicled/texture-packs
pack=$packs/rechronicled

if (( publish )); then
    [[ -z $(git status --porcelain) ]] || die "uncommitted changes: commit and push first"
    git fetch -q origin main
    [[ $(git rev-parse HEAD) == $(git rev-parse origin/main) ]] || die "HEAD isn't origin/main: push first"
    git rev-parse -q --verify "refs/tags/$tag" >/dev/null && die "tag $tag exists already"
    [[ -f tools/release/notes/$version.md ]] || die "no release notes: write tools/release/notes/$version.md first"
    signing_key=${AIDYN_SIGNING_KEY:-$HOME/Vault/aidyn-release/signing-key.pem}
    [[ -f $signing_key ]] || die "no signing key at $signing_key: open the vault (vault) or set AIDYN_SIGNING_KEY"
    built_in=$(sed -n 's/.*kPublicKey = "\([0-9a-f]*\)".*/\1/p' src/main/updater.cpp)
    [[ $(openssl pkey -in "$signing_key" -pubout -outform DER | tail -c 32 | od -An -tx1 | tr -d ' \n') == "$built_in" ]] \
        || die "the signing key isn't the one src/main/updater.cpp checks (kPublicKey)"
fi

echo "== portable build"
AIDYN_VERSION=$version tools/ally/build_portable.sh  # the title screen shows it
# The binary before strip, kept here and never shipped, to read testers' problem reports: the offsets in a report's
# game-crash.txt (AidynReChronicled(+0x2be600)) are its functions: addr2line -f -C -e $out/symbols/AidynReChronicled-<version> 0x2be600
mkdir -p "$out/symbols"
cp build/portable/AidynReChronicled "$out/symbols/AidynReChronicled-$version"

# Every pack is made afresh from the art/ submodule (and the fonts), so a release carries what art/ holds now.
echo "== title branding pack"
python3 tools/branding/make_branding.py
echo "== redrawn art pack"
python3 tools/hdui/art_pack.py
echo "== HD letters pack"
python3 tools/hdui/text_pack.py

# Every release's notes in one file, newest first, for the downloads (each notes file's own headings one level down).
release_notes=$out/RELEASE-NOTES.md
mkdir -p "$out"
python3 -I - tools/release/notes "$release_notes" <<'PY'
import re, sys
from pathlib import Path
notes = sorted(Path(sys.argv[1]).glob("*.md"),
               key=lambda p: [int(x) for x in re.findall(r"\d+", p.stem)], reverse=True)
out = ["# Aidyn ReChronicled: release notes", "",
       "What each release changed, newest first. The full list of releases: "
       "https://github.com/spitzdano/AidynReChronicled/releases", ""]
for p in notes:
    out += [f"## {p.stem}", ""]
    out += [re.sub(r"^(#+) ", r"\1# ", line) for line in p.read_text().rstrip().splitlines()]
    out.append("")
Path(sys.argv[2]).write_text("\n".join(out) + "\n")
PY

echo "== $name"
rm -rf "$out/$name" "$out/$name.tar.gz" "$out/$name.tar.gz.sha256"
mkdir -p "$out/$name/game/texture-packs"
cp -a build/portable/dist/. "$out/$name/game/"
cp tools/ally/aidyn-rechronicled.sh tools/ally/steam_shortcut.py "$out/$name/game/"
python3 tools/ally/steam_art.py --icon "$out/$name/game/icon.png" >/dev/null
# Steam library art (tools/ally/steam_art.py: the box painting from art/steam with the title card): steam_shortcut.py,
# run by install.sh, puts it into Steam.
python3 tools/ally/steam_art.py >/dev/null
cp -a build/ally/steam-art "$out/$name/game/steam-art"
# Each pack as one .rtz (tools/release/rtz.py: RT64's zipped pack): a fraction of the start-up time 40,000 files take.
for p in rechronicled rechronicled-art rechronicled-text; do
    python3 -I tools/release/rtz.py "$packs/$p" "$out/$name/game/texture-packs/$p.rtz"
done
if (( hd )); then  # the HD upscale packs, without what the packs after them replace (settings.json's order)
    for p in hd-ui hd-world; do
        [[ -f hd/texture-packs/$p/rt64.json ]] || die "no hd/texture-packs/$p: git submodule update --init hd"
    done
    python3 -I tools/release/rtz.py hd/texture-packs/hd-ui "$out/$name/game/texture-packs/hd-ui.rtz" \
        --without hd/texture-packs/hd-world "$packs/rechronicled-text" "$packs/rechronicled-art" "$packs/rechronicled"
    python3 -I tools/release/rtz.py hd/texture-packs/hd-world "$out/$name/game/texture-packs/hd-world.rtz" \
        --without "$packs/rechronicled-text" "$packs/rechronicled-art" "$packs/rechronicled"
fi
if (( sound )); then  # the restored instrument samples (src/game/patches.cpp looks beside the executable too)
    [[ -d sound/sample-packs/rechronicled-samples ]] || die "no sound/sample-packs/rechronicled-samples: git submodule update --init sound"
    mkdir -p "$out/$name/game/sample-packs"
    cp -a sound/sample-packs/rechronicled-samples "$out/$name/game/sample-packs/"
fi
cp tools/ally/install.sh tools/release/README.md LICENSE "$release_notes" "$out/$name/"
mkdir -p "$out/$name/ROMs"  # the player's ROMs go here (src/main/main.cpp, store_roms_from_folders)
cp tools/release/ROMs-README.txt "$out/$name/ROMs/README.txt"
chmod +x "$out/$name/install.sh" "$out/$name/game/aidyn-rechronicled.sh" "$out/$name/game/steam_shortcut.py"
# Nothing else ROM-derived may ship: the only pictures are the icon, the branding pack and the redrawn art (the
# restored samples and the HD packs, above, are the exceptions).
stray=$(find "$out/$name" -type f \( -iname '*.z64' -o -iname '*.n64' -o -iname '*.v64' -o -iname '*.mpk' \) | head -1)
[[ -z $stray ]] || die "a ROM or save got into the release: $stray"
tar -C "$out" -czf "$out/$name.tar.gz" "$name"
(cd "$out" && sha256sum "$name.tar.gz" >"$name.tar.gz.sha256")
echo "make_release.sh: $out/$name.tar.gz ($(du -h "$out/$name.tar.gz" | cut -f1))"
assets=("$out/$name.tar.gz" "$out/$name.tar.gz.sha256")

if (( windows )); then
    wname=AidynReChronicled-$version-windows-x86_64
    echo "== Windows build"
    AIDYN_VERSION=$version tools/windows/build_windows.sh
    # The exe and its .pdb, kept here and never shipped, to read a Windows report's game-crash.txt
    # (AidynReChronicled.exe(+0x81e50)): llvm-symbolizer --obj=$out/symbols/windows-<version>/AidynReChronicled.exe 0x140081e50
    # (the offset plus the image base, 0x140000000).
    mkdir -p "$out/symbols/windows-$version"
    cp build/windows/AidynReChronicled.exe build/windows/AidynReChronicled.pdb "$out/symbols/windows-$version/"
    echo "== $wname"
    rm -rf "$out/$wname" "$out/$wname.zip" "$out/$wname.zip.sha256"
    mkdir -p "$out/$wname/texture-packs"
    cp -a build/windows/dist/. "$out/$wname/"
    cp -a build/ally/steam-art "$out/$wname/steam-art"
    cp "$out/$name/game/texture-packs/"*.rtz "$out/$wname/texture-packs/"
    if (( sound )); then
        mkdir -p "$out/$wname/sample-packs"
        cp -a sound/sample-packs/rechronicled-samples "$out/$wname/sample-packs/"
    fi
    cp tools/release/README.md LICENSE "$release_notes" "$out/$wname/"
    # Add to Steam.bat runs add-to-steam.ps1 (the Linux install.sh's Steam step, for Windows), both with CRLF.
    sed 's/$/\r/' tools/windows/add-to-steam.ps1 >"$out/$wname/add-to-steam.ps1"
    cp "tools/windows/Add to Steam.bat" "$out/$wname/"  # kept with CRLF in the repository
    mkdir -p "$out/$wname/ROMs"
    sed 's/$/\r/' tools/release/ROMs-README.txt >"$out/$wname/ROMs/README.txt"
    stray=$(find "$out/$wname" -type f \( -iname '*.z64' -o -iname '*.n64' -o -iname '*.v64' -o -iname '*.mpk' \) | head -1)
    [[ -z $stray ]] || die "a ROM or save got into the Windows release: $stray"
    (cd "$out" && python3 -c 'import os, sys, zipfile
with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for root, dirs, files in os.walk(sys.argv[2]):
        dirs.sort()
        for f in sorted(files):
            z.write(os.path.join(root, f))' "$wname.zip" "$wname" && sha256sum "$wname.zip" >"$wname.zip.sha256")
    echo "make_release.sh: $out/$wname.zip ($(du -h "$out/$wname.zip" | cut -f1))"
    assets+=("$out/$wname.zip" "$out/$wname.zip.sha256")
fi

(( publish )) || exit 0
echo "== update manifest"
# The base: the last full release with a manifest (a test build: the newest release with one).
base_dir=$(mktemp -d)
trap 'rm -rf "$base_dir"' EXIT
base=""
while read -r t pre; do
    (( test )) || [[ $pre == false ]] || continue
    if gh release download "$t" -p update.json -D "$base_dir" 2>/dev/null; then base=$t; break; fi
done < <(gh release list -L 40 --json tagName,isPrerelease -q '.[] | "\(.tagName) \(.isPrerelease)"')
update_assets=$out/update-assets-$version
rm -rf "$update_assets" "$out/update.json" "$out/update.json.sig"
platforms=(--platform "linux-x86_64=$out/$name/game")
(( windows )) && platforms+=(--platform "windows-x86_64=$out/$wname")
python3 -I tools/release/update_manifest.py build --version "$version" --tag "$tag" $( (( test )) && echo --prerelease) \
    "${platforms[@]}" ${base:+--base "$base_dir/update.json"} \
    --url-base https://github.com/spitzdano/AidynReChronicled/releases/download --files-tag update-files --assets "$update_assets" --out "$out/update.json"
echo "make_release.sh: base ${base:-none (every file uploaded)}"
python3 -I tools/release/update_manifest.py sign "$out/update.json" --key "$signing_key"
assets+=("$out/update.json" "$out/update.json.sig")
echo "== update files (release update-files)"
# One pre-release holds every release's update files (the manifests point at it), so the version releases stay clean.
# Its tag sits on the first commit, so it is the oldest in the list and never "Latest".
if ! gh release view update-files >/dev/null 2>&1; then
    gh release create update-files --prerelease --latest=false --target "$(git rev-list --max-parents=0 HEAD | tail -1)" \
        --title "Update files (used by the in-game updater, not a download)" \
        --notes "Files the game downloads when you press Update. Nothing here to download by hand: get the game from the [latest release](https://github.com/spitzdano/AidynReChronicled/releases/latest)."
fi
have=$(gh release view update-files --json assets -q '.assets[].name' | sort)
upload=()
for f in "$update_assets"/*; do
    [[ -e $f ]] || continue
    grep -qxF "$(basename "$f")" <<<"$have" || upload+=("$f")
done
(( ${#upload[@]} == 0 )) || gh release upload update-files "${upload[@]}"
echo "make_release.sh: ${#upload[@]} update files uploaded"
echo "== GitHub release $tag"
git tag -a "$tag" -m "Aidyn ReChronicled $version$( (( test )) && echo " (test build)")"
git push -q origin "$tag"
notes=$(mktemp)
trap 'rm -f "$notes"; rm -rf "$base_dir"' EXIT
{
    if (( test )); then
        echo "**A test build of Aidyn ReChronicled $version.** Not the next release: that comes once this has been tried."
        echo "In the game: Updates on the title menu, Test builds on. Or download it below."
        echo
    fi
    if (( windows )); then
        echo "Aidyn ReChronicled $version for Linux and Windows (x86_64)."
    else
        echo "Aidyn ReChronicled $version for Linux (x86_64)."
    fi
    echo
    echo "**Play on Linux:** download \`$name.tar.gz\`, unpack it, run \`bash install.sh\` (or"
    echo "\`game/aidyn-rechronicled.sh\` in place). Needs glibc 2.38+ (any current distribution), a Vulkan driver and libdbus."
    echo
    if (( windows )); then
        echo "**Play on Windows:** download \`$wname.zip\`, unpack it anywhere, run \`AidynReChronicled.exe\`. Needs"
        echo "Windows 10 or 11 (64-bit) and a Vulkan driver; nothing to install (the Visual C++ runtime is included)."
        echo
    fi
    echo "Put your own NTSC-U 1.0 ROM (\`.z64\`) in the download's \`ROMs\` folder, and the Aidyn Patch / Aidyn Plus / Action Edition ones if"
    echo "you have them, under any names: the game finds them by their contents (without one, the first start asks for it)."
    echo "The README in the download has the rest: controls, Aidyn Patch, settings, adding it to Steam."
    echo
    echo "Contains no ROM: you bring your own. Includes the newly painted art (portraits, item and slot icons, button prompts,"
    echo "HUD pieces, world textures)$( (( hd )) && echo " and the HD menu and world texture packs (upscales of the game's own pictures)")."
    echo
    if [[ -f tools/release/notes/$version.md ]]; then
        cat "tools/release/notes/$version.md"
        echo
    fi
    echo "Built from $(git rev-parse --short HEAD). SHA-256: \`$(cut -d' ' -f1 "$out/$name.tar.gz.sha256")\` (Linux)"
    if (( windows )); then
        echo "\`$(cut -d' ' -f1 "$out/$wname.zip.sha256")\` (Windows)"
    fi
} >"$notes"
gh release create "$tag" "${assets[@]}" --verify-tag $( (( test )) && echo --prerelease) \
    --title "Aidyn ReChronicled $version$( (( test )) && echo " (test build)")" --notes-file "$notes"
echo "make_release.sh: published $tag"
