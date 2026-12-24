/* Wi-Fi through NetworkManager's own tool, nmcli. Nothing runs unless net_open() was called. */
#pragma once
#include <stdbool.h>
#include "conf.h"

#define MAX_WIFI 40

typedef struct {
    char ssid[100], uuid[40]; /* uuid: the saved profile, or empty */
    int signal;               /* percent */
    bool active, open, enterprise;
} wifi_t;

typedef enum {
    NET_LOADING, NET_READY,
    NET_NOT_HERE,    /* not running on the printer */
    NET_NO_MANAGER,  /* no nmcli, or NetworkManager isn't running */
    NET_NO_ADAPTER, NET_UNMANAGED, NET_OFF,
} net_state_t;

typedef struct {
    net_state_t state;
    bool denied;               /* this user may not search */
    bool searching;            /* a slow scan is running; the list may still grow */
    char busy[140];            /* "Connecting to X", while that runs */
    char ssid[100], ip[48];    /* the current Wi-Fi connection */
    char cable_ip[48];
    wifi_t list[MAX_WIFI];
    int n;
} net_t;

extern net_t net;

/* changed: net is different now. say: a result to show once. */
void net_init(const conf_t *c, void (*changed)(void), void (*say)(const char *));
void net_open(void);           /* look at everything (again) */
void net_address(void);        /* only see whether there is an address, or a working adapter, by now */
void net_close(void);
void net_connect(const wifi_t *w, const char *password); /* password: NULL for open and saved networks */
void net_forget(const wifi_t *w);
void net_turn_on(void);

/* Splits one line of 'nmcli -t' output in place; ':' and '\' inside a field are escaped with '\' */
int nm_fields(char *line, char **f, int max);
