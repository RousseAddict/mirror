#!/bin/bash
# build-icons.sh — renders the app's icons on this Mac: Phosphor SVGs (app/icons/svg/) → PNG alpha
# masks at 1× and 2× in app/mirror/icons/, per app/icons/icons.txt. Needs rsvg-convert (Homebrew
# librsvg). The PNGs are committed: SERV2 only bundles them. Re-run python3 scripts/gen-xcodeproj.py
# after adding or removing an icon.
#   scripts/build-icons.sh
#   PHOSPHOR=<pkg>/assets scripts/build-icons.sh   first copy the needed SVGs from an unpacked,
#                                                  security-checked @phosphor-icons/core package
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
MAN=$ROOT/app/icons/icons.txt
SVG=$ROOT/app/icons/svg
OUT=$ROOT/app/mirror/icons
command -v rsvg-convert >/dev/null || { echo "rsvg-convert missing (brew install librsvg)"; exit 1; }
mkdir -p "$SVG" "$OUT"
[ -n "${PHOSPHOR:-}" ] && rm -f "$SVG"/*.svg
rm -f "$OUT"/*.png
n=0
while read -r out name weight pt _; do
  case "$out" in ''|\#*) continue ;; esac
  f=$name; [ "$weight" = regular ] || f=$name-$weight
  [ -n "${PHOSPHOR:-}" ] && cp "$PHOSPHOR/$weight/$f.svg" "$SVG/$f.svg"
  [ -f "$SVG/$f.svg" ] || { echo "missing $SVG/$f.svg (set PHOSPHOR=…)"; exit 1; }
  # shipped assets must be plain shapes only: <svg> + <path d=…> (org policy, D-29)
  if grep -qiE '<(script|image|use|style|foreignObject|a)[ >]|href|on[a-z]+=' "$SVG/$f.svg"; then
    echo "refusing $f.svg: not a plain-shape SVG"; exit 1
  fi
  rsvg-convert -w "$pt" -h "$pt" -o "$OUT/$out.png" "$SVG/$f.svg"
  rsvg-convert -w $((pt * 2)) -h $((pt * 2)) -o "$OUT/$out@2x.png" "$SVG/$f.svg"
  n=$((n + 1))
done < "$MAN"
cp "$ROOT/app/icons/LICENSE-phosphor.txt" "$OUT/Phosphor-LICENSE.txt"
echo "$n icons → $OUT ($(du -sh "$OUT" | cut -f1))"
