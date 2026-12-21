#!/bin/bash
# Copyright (C) 2026 s25coop contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Puts the fan campaigns that are not part of this repository into data/RTTR/campaigns before a build:
#   roman2 - "Roman Campaign II" by Berciq (maps, scripts, story), as collected in Spikeone/RttR_Campaigns
#            (Campaign_Berciq), at a pinned commit, plus tools/coop/roman2.patch (the chapter unlocks).
# campaign.lua of each campaign is in the repository; the maps and mission scripts are fetched (cached in .state/dl).
#   tools/coop/fan-campaigns.sh
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
SHA=27647351de7a4f19f2e40bb64d92eea310a5d75a
DEST=data/RTTR/campaigns/roman2
# Done already: the last map is there and the last script carries the patch.
[ -f "$DEST/MISS219.WLD" ] && grep -q SetCampaignCompleted "$DEST/MISS219.lua" 2>/dev/null && exit 0
DL="$ROOT/.state/dl"
TGZ="$DL/RttR_Campaigns-$SHA.tar.gz"
mkdir -p "$DL"
if [ ! -s "$TGZ" ]; then
    curl -fsSL "https://codeload.github.com/Spikeone/RttR_Campaigns/tar.gz/$SHA" -o "$TGZ.part"
    mv "$TGZ.part" "$TGZ"
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tar -xzf "$TGZ" -C "$tmp" "RttR_Campaigns-$SHA/Campaign_Berciq"
src="$tmp/RttR_Campaigns-$SHA/Campaign_Berciq"
for i in $(seq 210 219); do
    cp "$src/MISS$i.wld" "$DEST/MISS$i.WLD"
    cp "$src/MISS$i.lua" "$DEST/MISS$i.lua"
done
patch -p1 --quiet --no-backup-if-mismatch < tools/coop/roman2.patch
echo "Fan campaign roman2 ready in $DEST"
