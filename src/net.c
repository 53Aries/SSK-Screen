#include "net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"

net_t net;

static const conf_t *cf;
static void (*on_change)(void), (*tell)(const char *);

/* One nmcli at a time. Looking goes DEVICES, PROFILES, DETAILS, LIST, SCAN (MAY_SCAN if that
   finds nothing); the rest are the user's. */
typedef enum { DEVICES, PROFILES, DETAILS, LIST, SCAN, MAY_SCAN, ADDRESS, CONNECT, FORGET, TURN_ON, NOTHING } step_t;
static step_t step = NOTHING;
static bool open_;
static char adapter[32], target[100], known[MAX_WIFI][40];
static bool target_new;
static struct { char uuid[40], ssid[100]; } saved[MAX_WIFI];
static int n_known, n_saved;

static void begin(step_t s);

int nm_fields(char *line, char **f, int max)
{
    int n = 0;
    char *w = line, *r = line;
    f[n++] = w;
    for (; *r; r++) {
        if (*r == '\\' && r[1]) *w++ = *++r;
        else if (*r == ':' && n < max) { *w++ = 0; f[n++] = w; }
        else *w++ = *r;
    }
    *w = 0;
    return n;
}

static char *next_line(char **p)
{
    if (!**p) return NULL;
    char *l = *p, *e = strchr(l, '\n');
    if (e) { *e = 0; *p = e + 1; }
    else *p = l + strlen(l);
    return l;
}

/* -- reading what nmcli said ------------------------------------------------- */

static void read_devices(char *out)
{
    char type[24] = "", dev[32] = "", *l, *f[2];
    int state = 0, best = -1;
    net.ip[0] = net.cable_ip[0] = adapter[0] = 0;
    while ((l = next_line(&out))) {
        if (nm_fields(l, f, 2) < 2) continue;
        if (!strcmp(f[0], "GENERAL.DEVICE")) snprintf(dev, sizeof dev, "%s", f[1]);
        else if (!strcmp(f[0], "GENERAL.TYPE")) { snprintf(type, sizeof type, "%s", f[1]); state = 0; }
        else if (!strcmp(f[0], "GENERAL.STATE")) {
            state = atoi(f[1]);
            /* With two adapters, take the one that works */
            if (!strcmp(type, "wifi") && state > best) { best = state; snprintf(adapter, sizeof adapter, "%s", dev); net.ip[0] = 0; }
        }
        else if (!strncmp(f[0], "IP4.ADDRESS", 11) && state >= 100) {
            f[1][strcspn(f[1], "/")] = 0;
            if (!strcmp(type, "ethernet") && !*net.cable_ip) snprintf(net.cable_ip, sizeof net.cable_ip, "%s", f[1]);
            if (!strcmp(type, "wifi") && !strcmp(dev, adapter) && !*net.ip) snprintf(net.ip, sizeof net.ip, "%s", f[1]);
        }
    }
    if (best < 100) net.ssid[0] = 0;
    /* NetworkManager's states: 10 unmanaged, 20 unavailable, 30 and up usable */
    net.state = best < 0 ? NET_NO_ADAPTER : best < 20 ? NET_UNMANAGED : best < 30 ? NET_OFF : NET_READY;
}

static void read_profiles(char *out)
{
    char *l, *f[2];
    n_known = 0;
    while ((l = next_line(&out)))
        if (nm_fields(l, f, 2) == 2 && !strcmp(f[1], "802-11-wireless") && n_known < MAX_WIFI)
            snprintf(known[n_known++], sizeof known[0], "%s", f[0]);
}

static void read_details(char *out)
{
    char *l, *f[2], uuid[40] = "";
    n_saved = 0;
    while ((l = next_line(&out))) {
        if (nm_fields(l, f, 2) < 2) continue;
        if (!strcmp(f[0], "connection.uuid")) snprintf(uuid, sizeof uuid, "%s", f[1]);
        else if (!strcmp(f[0], "802-11-wireless.ssid") && *uuid && n_saved < MAX_WIFI) {
            snprintf(saved[n_saved].uuid, sizeof saved[0].uuid, "%s", uuid);
            snprintf(saved[n_saved++].ssid, sizeof saved[0].ssid, "%s", f[1]);
        }
    }
}

static int order(const void *a, const void *b)
{
    const wifi_t *x = a, *y = b;
    int s = (y->active * 4 + !!*y->uuid * 2) - (x->active * 4 + !!*x->uuid * 2);
    return s ? s : y->signal != x->signal ? y->signal - x->signal : strcmp(x->ssid, y->ssid);
}

static void read_list(char *out)
{
    char *l, *f[4];
    net.n = 0;
    net.ssid[0] = 0;
    while ((l = next_line(&out))) {
        if (nm_fields(l, f, 4) < 4 || !*f[3]) continue; /* no name: a hidden network */
        int i = 0, signal = atoi(f[1]);
        while (i < net.n && strcmp(net.list[i].ssid, f[3])) i++;
        if (i == MAX_WIFI) continue;
        wifi_t *w = &net.list[i];
        if (i == net.n) {
            memset(w, 0, sizeof *w);
            net.n++;
            snprintf(w->ssid, sizeof w->ssid, "%s", f[3]);
            for (int k = 0; k < n_saved; k++)
                if (!strcmp(saved[k].ssid, w->ssid)) snprintf(w->uuid, sizeof w->uuid, "%s", saved[k].uuid);
        }
        if (signal >= w->signal) {
            w->signal = signal;
            w->open = !*f[2] || !strcmp(f[2], "OWE") || !strcmp(f[2], "--");
            w->enterprise = strstr(f[2], "802.1X") != NULL;
        }
        if (f[0][0] == '*') { w->active = true; snprintf(net.ssid, sizeof net.ssid, "%s", w->ssid); }
    }
    qsort(net.list, (size_t)net.n, sizeof *net.list, order);
}

/* With --ask, nmcli 1.52 asks again each time the password is refused, until it runs out of time (1.42 stops at the
   first refusal). The first question is ours to answer, and one refusal can be a bad moment on the air. */
static bool refused(const char *out)
{
    int n = 0;
    for (const char *p = out; (p = strstr(p, "are required to access the wireless network")); p++) n++;
    return n >= 3;
}

static void explain(int status, char *out, const char *what)
{
    char t[300];
    if (status == PLAT_ENOUGH || strstr(out, "ecrets were required") || strstr(out, "property is invalid") || strstr(out, "o secrets")) {
        snprintf(t, sizeof t, target_new ? "%s didn't accept that password" : "%s didn't accept the saved password. Forget it, then join again", what);
        tell(t);
        return;
    }
    if (strstr(out, "nsufficient privileges") || strstr(out, "ot authorized")) {
        tell("This screen may not change the network. Run install/install.sh again");
        return;
    }
    if (status == PLAT_TIMEOUT || status == 3) { snprintf(t, sizeof t, "%s took too long to answer", what); tell(t); return; }
    if (strstr(out, "o network with SSID")) { snprintf(t, sizeof t, "%s is out of range", what); tell(t); return; }
    /* What WPA3 says about a wrong password */
    if (strstr(out, "network could not be found")) {
        snprintf(t, sizeof t, target_new ? "%s didn't let this printer in. Check the password" : "%s didn't answer. If its password changed, forget it and join again", what);
        tell(t);
        return;
    }
    /* Its own words: the last error, up to the end of the line */
    char *last = NULL;
    for (char *p = out; (p = strstr(p, "Error: ")); ) last = p += 7;
    if (last) last[strcspn(last, "\r\n\x1b")] = 0;
    snprintf(t, sizeof t, "%s: %s", what, last && *last ? last : "that didn't work");
    tell(t);
}

/* -- running it --------------------------------------------------------------- */

static void finished(int status, char *out)
{
    step_t was = step;
    step = NOTHING;
    switch (was) {
    case DEVICES:
        /* nmcli: 8 = NetworkManager isn't running. The shell's 127 = no such program */
        if (status) net.state = NET_NO_MANAGER;
        else read_devices(out);
        if (net.state == NET_READY) begin(PROFILES);
        else { net.n = 0; net.searching = false; }
        break;
    case PROFILES:
        n_saved = 0;
        if (!status) read_profiles(out);
        if (!n_known) target[0] = 0;
        begin(n_known ? DETAILS : LIST);
        break;
    case DETAILS:
        if (!status) read_details(out);
        /* A network that refused the password was saved all the same. Left there, it would be tried forever. */
        if (*target && target_new)
            for (int i = 0; i < n_saved; i++)
                if (!strcmp(saved[i].ssid, target)) {
                    wifi_t w = {0};
                    snprintf(w.uuid, sizeof w.uuid, "%s", saved[i].uuid);
                    target[0] = 0;
                    net_forget(&w);
                    return;
                }
        target[0] = 0;
        begin(LIST);
        break;
    case LIST:
        if (!status) read_list(out);
        begin(SCAN);
        break;
    case SCAN:
        if (!status) read_list(out);
        net.denied = false;
        /* Without permission nmcli searches nothing and still reports success */
        if (!net.n) begin(MAY_SCAN);
        else net.searching = false;
        break;
    case ADDRESS:
        if (!status) {
            net_state_t before = net.state;
            read_devices(out);
            if (before != NET_READY && net.state == NET_READY) begin(PROFILES);
        }
        break;
    case MAY_SCAN:
        net.denied = !status && strstr(out, "NetworkManager.wifi.scan:") && !strstr(out, "NetworkManager.wifi.scan:yes");
        net.searching = false;
        break;
    case CONNECT:
        net.busy[0] = 0;
        if (status) explain(status, out, target);
        else {
            char t[140];
            snprintf(t, sizeof t, "Connected to %s", target);
            tell(t);
            target[0] = 0;
        }
        begin(DEVICES);
        break;
    case FORGET:
        net.busy[0] = 0;
        if (status) { target_new = false; explain(status, out, "Forgetting it"); }
        begin(DEVICES);
        break;
    case TURN_ON:
        net.busy[0] = 0;
        if (status) explain(status, out, "Wi-Fi");
        begin(DEVICES);
        break;
    default: break;
    }
    on_change();
}

static void begin(step_t s)
{
    const char *a[MAX_WIFI + 12];
    int n = 0;
    /* Clean up after a failed attempt even if the page was closed meanwhile */
    if (!open_ && !*target && s < CONNECT) { net.searching = false; return; }
    if (s < ADDRESS) net.searching = true;
    char prog[sizeof cf->nmcli], *script;
    snprintf(prog, sizeof prog, "%s", cf->nmcli);
    a[n++] = prog;
    if ((script = strchr(prog, '|'))) { *script++ = 0; a[n++] = script; }
    a[n++] = "-t";
#define ADD(...) do { const char *more[] = {__VA_ARGS__}; for (size_t i_ = 0; i_ < sizeof more / sizeof *more; i_++) a[n++] = more[i_]; } while (0)
    const char *list = "IN-USE,SIGNAL,SECURITY,SSID";
    switch (s) {
    case DEVICES: case ADDRESS: ADD("-f", "GENERAL.DEVICE,GENERAL.TYPE,GENERAL.STATE,IP4.ADDRESS", "device", "show"); break;
    case PROFILES: ADD("-f", "UUID,TYPE", "connection", "show"); break;
    case DETAILS:
        ADD("-f", "connection.uuid,802-11-wireless.ssid", "connection", "show");
        for (int i = 0; i < n_known; i++) a[n++] = known[i];
        break;
    case LIST: ADD("-f", list, "device", "wifi", "list", "ifname", adapter, "--rescan", "no"); break;
    case SCAN: ADD("-f", list, "device", "wifi", "list", "ifname", adapter, "--rescan", "yes"); break;
    case MAY_SCAN: ADD("-f", "PERMISSION,VALUE", "general", "permissions"); break;
    default: return;
    }
#undef ADD
    a[n] = NULL;
    step = s;
    if (!plat_run(a, NULL, 30000, NULL, finished)) { step = NOTHING; net.searching = false; net.state = NET_NO_MANAGER; }
}

/* For what the user asked: whatever was only looking makes way */
static bool act(step_t s, const char **tail, const char *input)
{
    if (step >= CONNECT && step != NOTHING) return false;
    plat_run_stop();
    const char *a[20];
    int n = 0;
    char prog[sizeof cf->nmcli], *script;
    snprintf(prog, sizeof prog, "%s", cf->nmcli);
    a[n++] = prog;
    if ((script = strchr(prog, '|'))) { *script++ = 0; a[n++] = script; }
    while (*tail) a[n++] = *tail++;
    a[n] = NULL;
    step = s;
    net.searching = false;
    if (!plat_run(a, input, 60000, refused, finished)) { step = NOTHING; net.busy[0] = 0; return false; }
    return true;
}

void net_init(const conf_t *c, void (*changed)(void), void (*say)(const char *))
{
    cf = c;
    on_change = changed;
    tell = say;
}

void net_open(void)
{
    open_ = true;
    if (!*cf->nmcli) { net.state = NET_NOT_HERE; return; }
    if (step == NOTHING) begin(DEVICES);
}

void net_address(void) { if (open_ && step == NOTHING) begin(ADDRESS); }

void net_close(void)
{
    open_ = false;
    if (step < CONNECT) { plat_run_stop(); step = NOTHING; net.searching = false; }
}

void net_connect(const wifi_t *w, const char *password)
{
    wifi_t to = *w; /* the list may be rebuilt */
    char line[140] = "";
    snprintf(target, sizeof target, "%s", to.ssid);
    target_new = !*to.uuid;
    snprintf(net.busy, sizeof net.busy, "Connecting to %s\xE2\x80\xA6", to.ssid);
    if (*to.uuid) act(CONNECT, (const char *[]){"-w", "45", "connection", "up", "uuid", to.uuid, "ifname", adapter, NULL}, NULL);
    else {
        /* --ask reads the password from stdin. As an argument, every program could see it. */
        if (password) snprintf(line, sizeof line, "%s\n", password);
        const char *open[] = {"-w", "45", "device", "wifi", "connect", to.ssid, "ifname", adapter, NULL};
        const char *ask[] = {"--ask", "-w", "45", "device", "wifi", "connect", to.ssid, "ifname", adapter, NULL};
        act(CONNECT, password ? ask : open, password ? line : NULL);
        plat_wipe(line, sizeof line);
    }
    on_change();
}

void net_forget(const wifi_t *w)
{
    char uuid[40];
    snprintf(uuid, sizeof uuid, "%s", w->uuid);
    if (!*net.busy && *w->ssid) snprintf(net.busy, sizeof net.busy, "Forgetting %s\xE2\x80\xA6", w->ssid);
    act(FORGET, (const char *[]){"connection", "delete", "uuid", uuid, NULL}, NULL);
    on_change();
}

void net_turn_on(void)
{
    snprintf(net.busy, sizeof net.busy, "Turning Wi-Fi on\xE2\x80\xA6");
    act(TURN_ON, (const char *[]){"radio", "wifi", "on", NULL}, NULL);
    on_change();
}
