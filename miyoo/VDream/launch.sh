#!/bin/sh
# Lance VDream et note tout dans log.txt.
cd "$(dirname "$0")" || exit 1
GOV=/sys/devices/system/cpu/cpu0/cpufreq
OLD=../VDreamTest

mkdir -p roms bios

# Jeux et BIOS de l'ancienne version d'essai, au premier lancement.
if [ -z "$(ls roms)" ] && [ -d $OLD/roms ]; then
	for f in $OLD/roms/* $OLD/bios/*; do
		to=${f#$OLD/}
		[ -e "$f" ] && [ ! -e "$to" ] && mv "$f" "$to"
	done
fi

export LD_LIBRARY_PATH="/lib:/config/lib:/customer/lib:$LD_LIBRARY_PATH"
PRE=
if ps 2>/dev/null | grep -v grep | grep -q audioserver && [ -f /customer/lib/libpadsp.so ]; then
	PRE=/customer/lib/libpadsp.so
fi

# Processeur a fond pendant le jeu, puis comme avant.
BEFORE=$(cat $GOV/scaling_governor 2>/dev/null)
[ -n "$BEFORE" ] && echo performance > $GOV/scaling_governor 2>/dev/null

{
	uname -a
	free 2>/dev/null
	echo "preload: $PRE"
} > log.txt 2>&1
LD_PRELOAD=$PRE ./vdream-miyoo >> log.txt 2>&1
echo "code $?" >> log.txt

[ -n "$BEFORE" ] && echo "$BEFORE" > $GOV/scaling_governor 2>/dev/null
sync
