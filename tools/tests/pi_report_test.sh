#!/bin/sh
# The radio lines of the card report (nix/image/pi-report.sh), with fake kernel logs and fake wifiutil and btutil:
# QEMU has no radio, so this is the automatic test of what the board is going to write.
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
(cd "$tmp" && git init -q . && git apply --include=nix/image/pi-report.sh "$root/patches/puredarwin-bcm2837-nix-image.patch") || exit 1
# the functions only: what follows this line of the report runs at once
sed '/^# what the kernel log saver kept/,$d; /^work=/,/^number=/d; /^case .*bootargs/d; /^export PATH/d' \
    "$tmp/nix/image/pi-report.sh" > "$tmp/functions.sh"

work=$tmp number=1
timeout() { shift; "$@"; }
sysctl() { echo "$bootargs"; }
ifconfig() { :; }
uptime() { echo up; }
wifiutil() { [ "$1" != scan ] || { echo x >> "$tmp/scans"; cat "$tmp/wifi"; }; }
btutil() { cat "$tmp/bt"; }
. "$tmp/functions.sh"

fail() { echo "FAIL: $1"; cat "$tmp/out"; exit 1; }
# what, log lines, expected Wi-Fi line, expected Bluetooth line
check() {
	printf '%b' "$2" > "$work/KERNEL.TXT"
	scan
	summary > "$tmp/out"
	grep -Eq "^Wi-Fi +$3" "$tmp/out" || fail "$1: Wi-Fi"
	grep -Eq "^Bluetooth +$4" "$tmp/out" || fail "$1: Bluetooth"
	echo "ok   $1"
}

up='BCM43430Wifi: firmware 7.45\nBCM43430Wifi: network interface attached\nBCM43430Bluetooth: up at 921600\n'
header='SSID                             BSSID             RSSI   CH  SECURITY'
echo '| "compatible" = <"raspberrypi,3-model-b-plus">' > "$work/IOREG.TXT"
: > "$work/PROCESSO.TXT"
echo "$header" > "$tmp/wifi"
echo "scan done, 0 devices" > "$tmp/bt"
check "drivers that failed" 'BCM43430Wifi: no firmware\nBCM43430Bluetooth: no answer\n' FALHOU FALHOU
check "radios up, nothing around" "$up" PRONTO PRONTO
{ echo "$header"; echo "Casa   aa:bb:cc:dd:ee:01  -40    6  WPA2"; echo "Vizinho aa:bb:cc:dd:ee:02  -70   11  open"; } > "$tmp/wifi"
{ echo "11:22:33:44:55:66  -50 dBm HID Alfa"; echo "scan done, 1 devices"; } > "$tmp/bt"
check "networks and devices found" "$up" 'OK +2 rede' 'OK +1 aparelho'
if grep -Eq 'Casa|Alfa' "$tmp/out"; then fail "names in the report"; fi
before=$(wc -l < "$tmp/scans")
check "no scan after it worked" "$up" 'OK +2 rede' 'OK +1 aparelho'
[ "$(wc -l < "$tmp/scans")" = "$before" ] || fail "scanned again"
networks= devices=
check "joined" "${up}BCM43430Wifi: joined\n" 'OK +conectado' 'OK +1 aparelho'
grep -Eq '^Partida +OK' "$tmp/out" || fail "complete start"
bootargs="pdretry=1 wifi=0 bt=0 audio=0 vchiq=0 -v"
check "start without radios and sound" '' DESLIGADO DESLIGADO
grep -Eq '^Partida +REDUZIDA' "$tmp/out" || fail "reduced start"
[ "$(grep -Ec '^Som .*DESLIGADO' "$tmp/out")" = 2 ] || fail "sound of the reduced start"
bootargs=
echo '| "compatible" = <"raspberrypi,2-model-b-rev2">' > "$work/IOREG.TXT"
check "board without radio" '' 'NÃO SE APLICA' 'NÃO SE APLICA'
