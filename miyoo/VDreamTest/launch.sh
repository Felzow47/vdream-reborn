#!/bin/sh
# Lance VDream Test et note tout dans log.txt.
cd "$(dirname "$0")" || exit 1
LOG=log.txt
GOV=/sys/devices/system/cpu/cpu0/cpufreq

{
	echo "=== VDream Test ==="
	uname -a
	echo "ecran: $(cat /sys/class/graphics/fb0/modes 2>/dev/null)"
	echo "frequences: $(cat $GOV/cpuinfo_min_freq $GOV/cpuinfo_max_freq 2>/dev/null | tr '\n' ' ')"
	echo "preload: $LD_PRELOAD"
	ls -d /customer/lib/libpadsp.so /customer/lib/libmi_ao.so /config/lib/libmi_ao.so /dev/dsp /dev/mi_ao 2>/dev/null
	ps 2>/dev/null | grep -i "audioserver" | grep -v grep
	free 2>/dev/null
} > $LOG 2>&1

export LD_LIBRARY_PATH="/lib:/config/lib:/customer/lib:$LD_LIBRARY_PATH"
if ps 2>/dev/null | grep -v grep | grep -q audioserver && [ -f /customer/lib/libpadsp.so ]; then
	PRE=/customer/lib/libpadsp.so
else
	PRE=
fi

# Processeur a fond pendant le jeu, puis comme avant.
OLD=$(cat $GOV/scaling_governor 2>/dev/null)
[ -n "$OLD" ] && echo performance > $GOV/scaling_governor 2>/dev/null

CODE=10
while [ $CODE -eq 10 ]; do # 10 : autre jeu, ou touches a regler
	LD_PRELOAD=$PRE ./vdream-miyoo >> $LOG 2>&1
	CODE=$?
	echo "fin: code $CODE, processeur a $(cat $GOV/scaling_cur_freq 2>/dev/null) kHz" >> $LOG
done

[ -n "$OLD" ] && echo "$OLD" > $GOV/scaling_governor 2>/dev/null
sync
