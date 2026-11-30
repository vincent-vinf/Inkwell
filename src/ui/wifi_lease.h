#ifndef WIFI_LEASE_H
#define WIFI_LEASE_H

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef WIFI_DHCP_NETWORK
#define WIFI_DHCP_NETWORK "/run/wifi-dhcp.network"
#endif
#ifndef WIFI_OFF_FLAG
#define WIFI_OFF_FLAG "/mnt/us/linux/wifi.off"
#endif
#ifndef WIFI_CARRIER
#define WIFI_CARRIER "/sys/class/net/wlan0/carrier"
#endif

/* Published by wifi-dhcp after the interface has been cleared. */
static int wifi_lease_network(const char *id) {
    if (access(WIFI_OFF_FLAG, F_OK) == 0) return 0;
    char network[24];
    FILE *f = fopen(WIFI_DHCP_NETWORK, "r");
    if (!f) return 0;
    int ok = fgets(network, sizeof network, f) != NULL;
    fclose(f);
    if (!ok) return 0;
    size_t len = strcspn(network, "\n");
    if (network[len] != '\n' || len == 0) return 0;
    network[len] = 0;
    return !id || strcmp(network, id) == 0;
}

static int wifi_lease_active(void) {
    if (!wifi_lease_network(NULL)) return 0;
    FILE *f = fopen(WIFI_CARRIER, "r");
    if (!f) return 0;
    int up = fgetc(f) == '1';
    fclose(f);
    return up;
}

#endif
