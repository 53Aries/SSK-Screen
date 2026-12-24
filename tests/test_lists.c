/* File lists against replies from the real Moonraker (tests/fixtures), and the Wi-Fi steps against a stand-in
   for running nmcli. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "files.h"
#include "net.h"
#include "plat.h"

static int bad;
#define CHECK(x) do { if (!(x)) { bad++; printf("%s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

/* -- nmcli stand-in: remembers what was started, and answers when told */
static char ran[2000], typed[200], said[400];
static run_cb waiting;
static enough_cb enough;
bool plat_run(const char *const a[], const char *input, unsigned ms, enough_cb e, run_cb done)
{
    (void)ms;
    CHECK(!waiting);
    ran[0] = 0;
    for (int i = 0; a[i]; i++) { strcat(ran, i ? " " : ""); strcat(ran, a[i]); }
    snprintf(typed, sizeof typed, "%s", input ? input : "");
    waiting = done;
    enough = e;
    return true;
}
void plat_run_stop(void) { waiting = NULL; }
static void answer(int status, const char *text)
{
    char *t = malloc(strlen(text) + 1);
    strcpy(t, text);
    run_cb cb = waiting;
    waiting = NULL;
    if (cb) cb(status, t);
    else { bad++; printf("nothing was running\n"); }
    free(t);
}
static void changed(void) {}
static void say(const char *t) { snprintf(said, sizeof said, "%s", t); }
#define RAN(s) CHECK(strstr(ran, s))

#define DEVICES "GENERAL.DEVICE:eth0\nGENERAL.TYPE:ethernet\nGENERAL.STATE:100 (connected)\nIP4.ADDRESS[1]:10.0.0.9/24\n\n" \
    "GENERAL.DEVICE:wlan0\nGENERAL.TYPE:wifi\nGENERAL.STATE:%s\n%s\nGENERAL.DEVICE:p2p-dev-wlan0\nGENERAL.TYPE:wifi-p2p\nGENERAL.STATE:30 (disconnected)\n"

static void look(const char *state, const char *ip, const char *profiles, const char *details, const char *list)
{
    char t[1000];
    snprintf(t, sizeof t, DEVICES, state, ip);
    RAN("device show");
    answer(0, t);
    RAN("-f UUID,TYPE connection show");
    answer(0, profiles);
    if (*details) { RAN("connection show u"); answer(0, details); }
    if (list) { RAN("--rescan no"); answer(0, list); RAN("ifname wlan0 --rescan yes"); answer(0, list); CHECK(!waiting); }
}

static void test_net(void)
{
    char line[] = "*:80:WPA2:a\\:b\\\\c:d", *f[4];
    CHECK(nm_fields(line, f, 4) == 4 && !strcmp(f[0], "*") && !strcmp(f[3], "a:b\\c:d"));
    char empty[] = "";
    CHECK(nm_fields(empty, f, 4) == 1 && !*f[0]);

    conf_t c = {0};
    strcpy(c.nmcli, "nmcli");
    net_init(&c, changed, say);
    net_open();
    look("100 (connected)", "IP4.ADDRESS[1]:192.168.1.5/24\n", "u1:802-11-wireless\nu9:802-3-ethernet\nu2:802-11-wireless\n",
         "connection.uuid:u1\n802-11-wireless.ssid:Home\\: net\n\nconnection.uuid:u2\n802-11-wireless.ssid:Old\n",
         " :90:WPA2:Loud\n*:40:WPA2:Home\\: net\n :60:WPA2:Home\\: net\n :10::Cafe\n :50:WPA2 802.1X:Work\n :30:WPA2:\n :5:WPA2:Old\n");
    CHECK(net.state == NET_READY && net.n == 5 && !strcmp(net.ip, "192.168.1.5") && !strcmp(net.cable_ip, "10.0.0.9"));
    CHECK(!strcmp(net.list[0].ssid, "Home: net") && net.list[0].active && net.list[0].signal == 60 && !strcmp(net.list[0].uuid, "u1"));
    CHECK(!strcmp(net.list[1].ssid, "Old") && !strcmp(net.list[1].uuid, "u2")); /* saved ones come before louder ones */
    CHECK(!strcmp(net.list[2].ssid, "Loud") && net.list[3].enterprise && net.list[4].open && !net.list[2].open);

    /* Connected, but the address comes later */
    net_open();
    look("100 (connected)", "", "", "", "*:40:WPA2:Home\n");
    CHECK(!strcmp(net.ssid, "Home") && !*net.ip);
    net_address();
    RAN("device show");
    char late[1000];
    snprintf(late, sizeof late, DEVICES, "100 (connected)", "IP4.ADDRESS[1]:192.168.1.6/24\n");
    answer(0, late);
    CHECK(!strcmp(net.ssid, "Home") && !strcmp(net.ip, "192.168.1.6") && !waiting && !net.searching && net.n == 1);
    net_open();
    look("100 (connected)", "", "u1:802-11-wireless\n", "connection.uuid:u1\n802-11-wireless.ssid:Home\n",
         "*:40:WPA2:Home\n :60:WPA2:Old\n :90:WPA2:Loud\n");

    /* The password goes in through stdin, never as an argument */
    CHECK(!strcmp(net.list[1].ssid, "Loud"));
    net_connect(&net.list[1], "secret pass");
    RAN("--ask -w 45 device wifi connect Loud ifname wlan0");
    CHECK(!strstr(ran, "secret") && !strcmp(typed, "secret pass\n") && *net.busy);
    net_close(); /* leaving the page doesn't break off the attempt */
    CHECK(waiting);
    answer(4, "Password: Error: Connection activation failed: (7) Secrets were required, but not provided.\n");
    CHECK(strstr(said, "Loud didn't accept that password"));
    /* ... and the profile that NetworkManager made for it goes, although the page is closed */
    look("30 (disconnected)", "", "u1:802-11-wireless\nu7:802-11-wireless\n",
         "connection.uuid:u1\n802-11-wireless.ssid:Home\\: net\n\nconnection.uuid:u7\n802-11-wireless.ssid:Loud\n", NULL);
    RAN("connection delete uuid u7");
    answer(0, "");
    CHECK(!waiting); /* closed: nothing more to do */

    /* A failed saved network must not be deleted */
    net_open();
    look("30 (disconnected)", "", "u2:802-11-wireless\n", "connection.uuid:u2\n802-11-wireless.ssid:Old\n", " :5:WPA2:Old\n");
    net_connect(&net.list[0], NULL);
    RAN("connection up uuid u2 ifname wlan0");
    answer(10, "Error: No network with SSID 'Old' found.\n");
    CHECK(!strcmp(said, "Old is out of range"));
    look("30 (disconnected)", "", "u2:802-11-wireless\n", "connection.uuid:u2\n802-11-wireless.ssid:Old\n", " :5:WPA2:Old\n");
    net_connect(&net.list[0], NULL);
    answer(PLAT_TIMEOUT, "");
    CHECK(strstr(said, "too long"));
    look("30 (disconnected)", "", "u2:802-11-wireless\n", "connection.uuid:u2\n802-11-wireless.ssid:Old\n", " :5:WPA2:Old\n");

    /* Each of these is what nmcli 1.42 or 1.52 really printed */
#define ASKS "Passwords or encryption keys are required to access the wireless network 'New'.\nPassword (802-11-wireless-security.psk): \xE2\x80\xA2\xE2\x80\xA2\n"
    static const struct { bool saved; int status; const char *out, *says; } fails[] = {
        {false, 4, "Password: \xE2\x80\xA2\nError: Connection activation failed: Secrets were required, but not provided.\n", "New didn't accept that password"},
        {false, PLAT_ENOUGH, ASKS ASKS ASKS, "New didn't accept that password"},
        {false, 4, ASKS "Error: Connection activation failed: The Wi-Fi network could not be found.\n", "New didn't let this printer in. Check the password"},
        {true, 4, "Warning: password for '802-11-wireless-security.psk' not given in 'passwd-file' and nmcli cannot ask without '--ask' option.\n"
                  "Error: Connection activation failed: Secrets were required, but not provided\nHint: use 'journalctl -xe' to get more details.\n",
         "Old didn't accept the saved password. Forget it, then join again"},
        {false, 3, "\b\b\x1b[KError: Timeout 45 sec expired.\n", "New took too long to answer"},
        {false, 4, "Error: Failed to add/activate new connection: Not authorized to control networking.\n",
         "This screen may not change the network. Run install/install.sh again"},
        {false, 1, "\x1b[2K\rError: Something else.\nHint: more\n", "New: Something else."}};
    for (size_t i = 0; i < sizeof fails / sizeof *fails; i++) {
        if (!waiting) net_open();
        look("30 (disconnected)", "", "u2:802-11-wireless\n", "connection.uuid:u2\n802-11-wireless.ssid:Old\n", " :5:WPA2:Old\n :9:WPA2:New\n");
        net_connect(&net.list[!fails[i].saved], fails[i].saved ? NULL : "12345678");
        CHECK(!enough(ASKS) && !enough(ASKS ASKS) && enough(ASKS ASKS ASKS));
        answer(fails[i].status, fails[i].out);
        if (strcmp(said, fails[i].says)) { bad++; printf("case %d says: %s\n", (int)i, said); }
    }
    look("30 (disconnected)", "", "u2:802-11-wireless\n", "connection.uuid:u2\n802-11-wireless.ssid:Old\n", " :5:WPA2:Old\n");

    /* Nothing found: is it allowed to look? */
    static const char *const may[] = {"auth", "yes"};
    for (int i = 0; i < 2; i++) {
        char t[200];
        if (!waiting) net_open();
        look("30 (disconnected)", "", "", "", NULL);
        answer(0, ""); answer(0, "");
        RAN("general permissions");
        snprintf(t, sizeof t, "org.freedesktop.NetworkManager.network-control:yes\norg.freedesktop.NetworkManager.wifi.scan:%s\n", may[i]);
        answer(0, t);
        CHECK(net.denied == !i && !net.searching && !waiting);
    }

    /* What can be wrong with the adapter */
    static const struct { const char *state; net_state_t is; } states[] = {
        {"20 (unavailable)", NET_OFF}, {"10 (unmanaged)", NET_UNMANAGED}};
    for (int i = 0; i < 2; i++) {
        char t[600];
        snprintf(t, sizeof t, DEVICES, states[i].state, "");
        if (!waiting) net_open();
        answer(0, t);
        CHECK(net.state == states[i].is && !waiting);
    }
    /* Turned on, but the radio takes a moment */
    char off[600], on[600];
    snprintf(off, sizeof off, DEVICES, "20 (unavailable)", "");
    snprintf(on, sizeof on, DEVICES, "30 (disconnected)", "");
    net_open(); answer(0, off);
    net_turn_on(); RAN("radio wifi on"); answer(0, "");
    answer(0, off);
    CHECK(net.state == NET_OFF && !waiting);
    net_address(); answer(0, on);
    CHECK(net.state == NET_READY);
    RAN("connection show");
    answer(0, ""); answer(0, " :9:WPA2:New\n"); answer(0, " :9:WPA2:New\n");
    CHECK(net.n == 1 && !waiting);

    net_open(); answer(0, "GENERAL.DEVICE:eth0\nGENERAL.TYPE:ethernet\nGENERAL.STATE:100 (connected)\n"); CHECK(net.state == NET_NO_ADAPTER);
    net_open(); answer(8, "Error: NetworkManager is not running.\n"); CHECK(net.state == NET_NO_MANAGER);
    net_open(); answer(127, ""); CHECK(net.state == NET_NO_MANAGER);
}

static const char *about(const char *json)
{
    static char t[300];
    cJSON *j = cJSON_Parse(json);
    files_about(j, t, sizeof t);
    cJSON_Delete(j);
    return t;
}

int main(int argc, char **argv)
{
    static char b[100000], t[300], p[500];
    snprintf(p, sizeof p, "%s/moonraker_files.json", argc > 1 ? argv[1] : "tests/fixtures");
    FILE *fp = fopen(p, "rb");
    if (!fp) { printf("can't open %s\n", p); return 1; }
    b[fread(b, 1, sizeof b - 1, fp)] = 0;
    fclose(fp);
    cJSON *j = cJSON_Parse(b);
#define REPLY(k) cJSON_GetObjectItem(cJSON_GetObjectItem(j, k), "result")
    files_t f = {0};
    files_read(&f, REPLY("top"));
    CHECK(f.n == 4 && f.e[0].dir && !strcmp(f.e[0].name, "Sub dir")); /* no notes.txt, no .thumbs */
    bool quote = false, accent = false;
    for (int i = 1; i < f.n; i++) {
        CHECK(!f.e[i].dir && f.e[i].modified > 1700000000);
        quote |= !strcmp(f.e[i].name, "say \"hi\".gcode");
        accent |= !strcmp(f.e[i].name, "Schl\xC3\xBCssel gro\xC3\x9F.gcode");
    }
    CHECK(quote && accent);
    files_read(&f, REPLY("sub"));
    CHECK(f.n == 1);
    files_read(&f, NULL);
    CHECK(f.n == 0);
    files_about(REPLY("meta"), t, sizeof t);
    CHECK(!strcmp(t, "1 h 12 min  \xC2\xB7  4.1 m  \xC2\xB7  12 g  \xC2\xB7  PLA, PETG"));
    cJSON_Delete(j);

    CHECK(!strcmp(about("{\"filament_type\":\"PLA;PLA;PETG;PLA\"}"), "PLA, PETG"));
    CHECK(!strcmp(about("{\"filament_type\":\"PLA+;PLA\"}"), "PLA+, PLA"));
    CHECK(!strcmp(about("{\"filament_type\":\";;\",\"estimated_time\":null,\"filament_total\":\"x\"}"), ""));
    CHECK(!strcmp(about("[]"), ""));
    j = cJSON_Parse("{\"dirs\":[{\"dirname\":5},{}],\"files\":[null,{\"filename\":\"a\"},{\"filename\":\"\"},{\"filename\":\"B.gcode\"}]}");
    files_read(&f, j);
    CHECK(f.n == 1 && f.e[0].modified == 0);
    files_free(&f);
    cJSON_Delete(j);

    test_net();
    puts(bad ? "lists: FAILED" : "lists: ok");
    return bad != 0;
}
