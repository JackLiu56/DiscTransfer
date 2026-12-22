#!/bin/sh
# Simulate firmware tools on Linux without touching local network settings.
set -eu
base=$(mktemp -d /tmp/disctransfer-test.XXXXXX)
trap 'rm -rf "$base"' EXIT
export base
sed -e "s|/usr/share/udhcpc/default.script|$base/deconfig|g" \
    -e "s|\\<ifconfig\\>|$base/ifconfig|g" -e "s|\\<rfkill\\>|$base/rfkill|g" \
    -e "s|\\<ip\\>|$base/ip|g" -e "s|\\<ps\\>|$base/ps|g" \
    -e "s|\\<pidof\\>|$base/pidof|g" -e "s|\\<sleep\\>|$base/sleep|g" \
    -e "s|\\<udhcpc\\>|$base/udhcpc|g" -e "s|\\<wpa_supplicant\\>|$base/wpa_supplicant|g" \
    -e "s|/tmp/disctransfer\\.XXXXXX|$base/session.XXXXXX|g" wifi.sh > "$base/wifi.sh"
cat > "$base/mock" <<'SH'
#!/bin/sh
tool=$(basename "$0")
case "$tool" in
  disc-sftp)
    case "$1" in
      --derive) [ "$(cat)" = 'Test !9$x' ] || exit 1; printf '%064d' 1 ;;
      --remember) cat > "$base/remembered" ;;
      --recall) cat "$base/remembered" ;;
      --forget) rm "$base/remembered" ;;
    esac ;;
  ps) printf '  100 root  mq_player %s\n' "$mode" ;;
  pidof) exit 1 ;;
  rfkill|ip) : ;;
  deconfig) echo deconfig >> "$base/log" ;;
  ifconfig)
    if [ "$#" = 1 ]; then echo 'inet addr:192.168.1.21'; else echo "$*" >> "$base/log"; fi ;;
  sleep) : ;;
  wpa_supplicant|udhcpc) exec /bin/sleep 40 ;;
  wpa_cli)
    case "$5" in
      ping) echo PONG ;;
      scan_results) printf 'bssid / frequency / signal level / flags / ssid\n02:00:00:00:00:01\t2412\t-45\t[WPA2-PSK-CCMP][ESS]\tStudio\n' ;;
      reconfigure) cat "$2/wifi.conf" >> "$base/log"; echo OK ;;
      status) printf 'wpa_state=COMPLETED\nbssid=02:00:00:00:00:01\n' ;;
      *) echo OK ;;
    esac ;;
  *) exit 1 ;;
esac
SH
chmod +x "$base/mock"
for name in disc-sftp ps pidof rfkill ip deconfig ifconfig sleep wpa_supplicant udhcpc wpa_cli; do
    ln -s mock "$base/$name"
done
export PATH="$base:$PATH"
export mode
for mode in --app --app-power '--app --foo' '--app-power --foo'; do
    : > "$base/log"
    printf 'scan\nconnect\t02:00:00:00:00:01\t53747564696f\tTest !9$x\ndisconnect\nrecall\t02:00:00:00:00:01\t53747564696f\t\ndisconnect\nforget\t02:00:00:00:00:01\t53747564696f\t\nconnect\t02:00:00:00:00:01\t53747564696f\t\n' |
        sh "$base/wifi.sh" > "$base/result" 2> "$base/errors"
    grep -q '^READY' "$base/result"
    grep -q '^ROW.*Studio' "$base/result"
    [ "$(grep -c '^LINK.*02:00:00:00:00:01' "$base/result")" = 3 ]
    grep -q '^STATUS.*Disconnected' "$base/result"
    grep -q '^wlan0 down' "$base/log"
    [ "$(grep -c '^psk=0*1$' "$base/log")" = 2 ]
    grep -q 'Saved network forgotten' "$base/result"
    [ ! -e "$base/remembered" ]
    grep -Fqx 'key_mgmt=NONE' "$base/log"
    [ "$(grep -c '^deconfig' "$base/log")" = 3 ]
    [ -z "$(find "$base" -name 'session.*' -print)" ]
done
for mode in '' --normal --appx --app-powered; do
    if sh "$base/wifi.sh" </dev/null > "$base/result" 2>/dev/null; then exit 1; fi
    grep -q 'Launch from DISC menu' "$base/result"
done
echo "PASS: manager modes, scan, WPA2, open network, disconnect and cleanup"

