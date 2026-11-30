#!/bin/sh
# Host regression for roaming DHCP and the Wi-Fi page's status reader.
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
export WIFI_RUN_DIR="$work/run" WIFI_OFF_FLAG="$work/off" WIFI_TEST="$work"
mkdir "$WIFI_RUN_DIR"
pidfile=$WIFI_RUN_DIR/udhcpc.wlan0.pid
marker=$WIFI_RUN_DIR/wifi-dhcp.network
cleanup() {
    if [ -s "$pidfile" ]; then kill "$(head -n 1 "$pidfile")" 2>/dev/null || :; fi
    rm -rf "$work"
}
trap cleanup EXIT
cat > "$work/ip" <<'MOCK'
#!/bin/sh
set -eu
printf '%s\n' "$*" >> "$WIFI_TEST/actions"
case "$*" in
    '-4 addr flush dev wlan0') rm -f "$WIFI_TEST/address" ;;
    '-4 route flush dev wlan0') : ;;
    *) exit 1 ;;
esac
MOCK
cat > "$work/udhcpc" <<'MOCK'
#!/bin/sh
set -eu
while [ "$1" != -p ]; do shift; done
trap 'printf "%s\n" "stop $$" >> "$WIFI_TEST/actions"; exit 0' TERM
printf '%s\n' "start $$" >> "$WIFI_TEST/actions"
printf '%s\n' "$$" > "$2"
while :; do sleep 0.05; done
MOCK
cat > "$work/wpa_cli" <<'MOCK'
#!/bin/sh
cat "$WIFI_TEST/status"
MOCK
chmod +x "$work/ip" "$work/udhcpc" "$work/wpa_cli"
export PATH="$work:$PATH"
helper=src/rootfs/usr/local/bin/wifi-dhcp
printf '192.0.2.5\n' > "$work/address"
WPA_ID=1 sh "$helper" wlan0 CONNECTED
[ ! -e "$work/address" ]
[ "$(head -n 1 "$marker")" = 1 ]
old=$(head -n 1 "$pidfile")
printf '192.0.2.5\n' > "$work/address"
WPA_ID=2 sh "$helper" wlan0 CONNECTED
new=$(head -n 1 "$pidfile")
[ "$old" != "$new" ]
[ ! -e "$work/address" ]
[ "$(head -n 1 "$marker")" = 2 ]
printf '%s\n' '-4 addr flush dev wlan0' '-4 route flush dev wlan0' "start $old" "stop $old" \
    '-4 addr flush dev wlan0' '-4 route flush dev wlan0' "start $new" > "$work/expected"
cmp "$work/expected" "$work/actions"
sh "$helper" wlan0 DISCONNECTED
[ ! -e "$pidfile" ]
[ ! -e "$marker" ]
touch "$WIFI_OFF_FLAG"
WPA_ID=3 sh "$helper" wlan0 CONNECTED
[ ! -e "$pidfile" ]
[ ! -e "$marker" ]
rm "$WIFI_OFF_FLAG"

${CC:-cc} ${CFLAGS:--O2} -Ithird_party/stb -Isrc/ui \
    "-DWIFI_DHCP_NETWORK=\"$marker\"" "-DWIFI_OFF_FLAG=\"$WIFI_OFF_FLAG\"" "-DWIFI_CARRIER=\"$work/carrier\"" \
    -x c - -lm -o "$work/status-test" <<'TEST'
#define main wifi_main
#include "wifi.c"
#undef main
#include <assert.h>

static void status(const char *text) {
    char path[1024];
    snprintf(path, sizeof path, "%s/status", getenv("WIFI_TEST"));
    FILE *f = fopen(path, "w");
    assert(f);
    fputs(text, f);
    fclose(f);
    read_status();
}

int main(void) {
    FILE *f = fopen(WIFI_DHCP_NETWORK, "w");
    assert(f);
    fputs("1\n", f);
    fclose(f);
    status("wpa_state=COMPLETED\nid=1\nssid=old\nip_address=192.0.2.5\n");
    assert(connected_to("1") && !connected_to("2") && !strcmp(cur_ip, "192.0.2.5"));
    status("wpa_state=DISCONNECTED\nid=1\nip_address=192.0.2.5\n");
    assert(!connected_to("1") && !cur_ip[0]);
    status("wpa_state=COMPLETED\nid=2\nssid=new\nip_address=192.0.2.5\n");
    assert(connected_to("2") && !cur_ip[0]);
    f = fopen(WIFI_DHCP_NETWORK, "w");
    assert(f);
    fputs("2\n", f);
    fclose(f);
    status("wpa_state=COMPLETED\nid=2\nssid=new\n");
    assert(connected_to("2") && !cur_ip[0]);
    status("wpa_state=COMPLETED\nid=2\nssid=new\nip_address=198.51.100.8\n");
    assert(!strcmp(cur_ip, "198.51.100.8"));

    /* The SSH page must not show a lingering interface address if the
     * carrier dropped before the disconnect callback cleared the marker. */
    f = fopen(WIFI_CARRIER, "w");
    assert(f);
    fputs("0\n", f);
    fclose(f);
    assert(!wifi_lease_active());
    f = fopen(WIFI_CARRIER, "w");
    assert(f);
    fputs("1\n", f);
    fclose(f);
    assert(wifi_lease_active());
    assert(unlink(WIFI_DHCP_NETWORK) == 0);
    assert(!wifi_lease_active());
}
TEST
"$work/status-test"
echo 'Wi-Fi switch regression passed'
