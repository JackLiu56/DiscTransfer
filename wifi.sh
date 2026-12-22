#!/bin/sh
# DISC firmware Wi-Fi session. Adapted from Wooden Fish at aebf97f.
# Only the parent socket supplies commands. No eval or user-controlled argv.
export LC_ALL=C
umask 077
helper=$(dirname "$0")/disc-sftp

emit() { printf '%s\t%s\n' "$1" "$2"; }
fail() { emit STATUS "$*"; exit 1; }
stop_child() {
    [ -n "$1" ] || return 0
    kill "$1" 2>/dev/null
    wait "$1" 2>/dev/null
}
run() {
    "$@" </dev/null &
    command_pid=$!
    wait "$command_pid"
    rc=$?
    command_pid=
    return "$rc"
}
wifi() { run wpa_cli -p "$work_dir" -i wlan0 "$@"; }
header() { printf 'ctrl_interface=%s\nupdate_config=0\n' "$work_dir"; }
unlease() {
    if [ -n "$dhcp_pid" ]; then
        stop_child "$dhcp_pid"
        dhcp_pid=
        interface=wlan0 /usr/share/udhcpc/default.script deconfig >&2
        ip -4 route flush dev wlan0 >&2
    fi
}
disconnect() {
    header > "$conf"
    wifi disconnect >&2
    unlease
    emit LINK ''
}
cleanup() {
    trap '' HUP INT TERM
    stop_child "$command_pid"
    unlease
    stop_child "$radio_pid"
    [ "$started" != yes ] || ifconfig wlan0 down
    rm -f "$work_dir/wlan0" "$conf" "$result"
    rmdir "$work_dir"
}
start() {
    [ -x /usr/share/udhcpc/default.script ] || fail 'Missing DHCP script'
    if pidof wpa_supplicant udhcpc >/dev/null; then fail 'Wi-Fi already in use'; fi
    run rfkill unblock wifi >&2 || fail 'Cannot unblock Wi-Fi'
    run ifconfig wlan0 up >&2 || fail 'Cannot enable wlan0'
    started=yes
    header > "$conf"
    wpa_supplicant -i wlan0 -c "$conf" </dev/null >&2 &
    radio_pid=$!
    n=0
    while [ "$n" -lt 10 ]; do
        kill -0 "$radio_pid" 2>/dev/null || fail 'Wi-Fi startup failed'
        wifi ping > "$result" 2>/dev/null && grep -qx PONG "$result" && return
        n=$((n+1))
        run sleep 1
    done
    fail 'Wi-Fi control unavailable'
}
scan() {
    wifi scan > "$result" 2>&1
    grep -Eq '^(OK|FAIL-BUSY)$' "$result" || { emit STATUS 'Scan failed'; return; }
    run sleep 5
    wifi scan_results > "$result" 2>&1 || { emit STATUS 'No scan results'; return; }
    awk -F '\t' 'NR > 1 && NF == 5 && length($1) == 17 && length($5) {
        print "ROW\t" $1 "\t" $4 "\t" $5
        if (++count == 32) exit
    }' "$result"
    emit STATUS 'Select a network'
}
connect() {
    case "$ssid" in ''|*[!0-9a-f]*) emit STATUS 'Invalid SSID'; return ;; esac
    case "$address" in ??:??:??:??:??:??) ;; *) return ;; esac
    case "$address" in *[!0-9a-fA-F:]*) return ;; esac
    if [ "$(( ${#ssid} % 2 ))" -ne 0 ] || [ "${#ssid}" -gt 64 ]; then return; fi
    if [ "${#password}" -eq 64 ]; then
        case "$password" in *[!0-9a-fA-F]*) return ;; esac
    elif [ -n "$password" ]; then
        case "$password" in *[![:print:]]*) return ;; esac
        [ "${#password}" -ge 8 ] && [ "${#password}" -lt 64 ] || return
    fi
    key=
    if [ "$operation" = recall ]; then
        key=$("$helper" --recall "$ssid" </dev/null) || { emit STATUS 'Re-enter Wi-Fi password'; return; }
    elif [ -n "$password" ]; then
        key=$(printf '%s' "$password" | "$helper" --derive "$ssid") ||
            { emit STATUS 'Invalid Wi-Fi key'; return; }
    fi
    password=
    unlease
    emit LINK ''
    {
        header
        printf 'network={\nssid=%s\nbssid=%s\n' "$ssid" "$address"
        if [ -z "$key" ]; then
            printf 'key_mgmt=NONE\n'
        else
            printf 'key_mgmt=WPA-PSK\npsk=%s\n' "$key"
        fi
        printf '}\n'
    } > "$conf"
    if wifi reconfigure > "$result" 2>&1 && grep -qx OK "$result"; then
        header > "$conf"
        wifi reconnect >&2
        n=0
        while [ "$n" -lt 20 ]; do
            wifi status > "$result" 2>&1
            if grep -qx 'wpa_state=COMPLETED' "$result" && grep -Fixq "bssid=$address" "$result"; then
                # Keep the foreground DHCP client alive to renew long transfers.
                udhcpc -i wlan0 -f -n -t 4 -T 2 </dev/null >&2 &
                dhcp_pid=$!
                n=0
                while [ "$n" -lt 10 ] && kill -0 "$dhcp_pid" 2>/dev/null; do
                    if ifconfig wlan0 | grep -Eq 'inet (addr:)?[1-9][0-9]*\.'; then
                        message='Connected'
                        if [ "$operation" = connect ] && [ -n "$key" ]; then
                            printf '%s' "$key" | "$helper" --remember "$ssid" || message='Connected, key not saved'
                        fi
                        key=
                        emit LINK "$address"
                        emit STATUS "$message"
                        return
                    fi
                    n=$((n+1))
                    run sleep 1
                done
                disconnect
                emit STATUS 'DHCP failed'
                return
            fi
            n=$((n+1))
            run sleep 1
        done
    fi
    disconnect
    emit STATUS 'Check Wi-Fi password'
}

# Accept both session managers and reject normal playback.
if ps w | awk '/[m]q_player/ && !/[ \t]--app(-power)?([ \t]|$)/ { found = 1 } END { exit !found }'; then
    fail 'Launch from DISC menu'
fi
work_dir=$(mktemp -d /tmp/disctransfer.XXXXXX) || fail 'Cannot create session'
conf=$work_dir/wifi.conf
result=$work_dir/results
trap 'cleanup >&2' EXIT
trap 'exit 1' HUP INT TERM
start
emit READY ''
sep=$(printf '\t')
while IFS="$sep" read -r operation address ssid password; do
    case "$operation" in
        scan) scan ;;
        connect|recall) connect ;;
        forget)
            if "$helper" --forget "$ssid" </dev/null; then
                emit STATUS 'Saved network forgotten'
            else
                emit STATUS 'Cannot forget network'
            fi ;;
        disconnect) disconnect; emit STATUS 'Disconnected' ;;
    esac
    key=
    password=
    emit DONE ''
done

