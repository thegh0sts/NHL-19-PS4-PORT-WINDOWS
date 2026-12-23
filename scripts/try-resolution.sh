#!/usr/bin/env bash
# NHL 19 above 1080p from the checkout (patches/NHL19-Resolution.xml): checks that the patch fits this copy
# of the game, then starts it through run-msys2.sh, as the launcher's Game resolution does.
#
#   bash scripts/try-resolution.sh [1440p|4k]        check, then play
#   bash scripts/try-resolution.sh 1440p --check     only check
# While it runs, "touch out/capture.now" in a second shell records one frame's passes to out/frame_*.txt.
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
case ${1:-1440p} in
    1440p) size=2560x1440 ;;
    4k|4K) size=3840x2160 ;;
    *) echo "try-resolution: 1440p or 4k" >&2; exit 2 ;;
esac
[[ -f out/eboot.elf ]] || { echo "try-resolution: out/eboot.elf not found: run bash scripts/run-msys2.sh once first" >&2; exit 1; }
python3 - "$size" <<'PY'
import sys
from pathlib import Path
sys.path.insert(0, 'scripts')
import patches
name = f'Resolution {sys.argv[1]} (Kravickas)'
elf = Path('out/eboot.elf').read_bytes()
found = [f for f in patches.external_patches('patches', '01.60', 'CUSA11126') if f[2].get('Name') == name]
if len(found) != 1: sys.exit(f'try-resolution: {name}: not in patches/NHL19-Resolution.xml')
try:
    patches.compile_external(found, patches.eboot_segments(elf), elf, strict=True)
except ValueError as error:
    sys.exit(f'try-resolution: this copy of the game does not fit the patch: {error}')
print('try-resolution: the patch fits')
PY
[[ ${2:-} == --check ]] && exit 0

rm -f out/capture.now
export BB_RENDER=${size#*x}
export BB_DMEM_MB=${BB_DMEM_MB:-9216}   # the game's own 5056 MiB and about 4 GiB more
export BB_WINDOW_SIZE=${BB_WINDOW_SIZE:-$size} BB_FRAME_STATS=${BB_FRAME_STATS:-1} BB_SKIP_PREPARE=${BB_SKIP_PREPARE:-1}
export BB_CAPTURE_ON_FLIP=1 BB_CAPTURE_DIR=out BB_CAPTURE_TRIGGER=out/capture.now
echo "try-resolution: $size, $BB_DMEM_MB MiB of game memory"
exec bash scripts/run-msys2.sh
