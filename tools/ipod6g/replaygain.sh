#!/usr/bin/env bash
# Writes ReplayGain tags (track and album) into the music library, for the
# iPod's Sound Check. Each folder is an album. Files already tagged are
# skipped, so running it again before each sync only measures what is new.
# The sound itself is not touched: only tags are written.
#
#   tools/ipod6g/replaygain.sh [DIR]     (default: ~/Musique/Collection)
#
# Needs rsgain (brew install rsgain).
set -euo pipefail

dir=${1:-$HOME/Musique/Collection}
command -v rsgain >/dev/null || { echo "rsgain missing: brew install rsgain" >&2; exit 1; }
[ -d "$dir" ] || { echo "no such folder: $dir" >&2; exit 1; }

# -S: skip files that already have ReplayGain; -m: one thread a core
rsgain easy -S -m "$(nproc)" "$dir"
echo REPLAYGAIN_OK
