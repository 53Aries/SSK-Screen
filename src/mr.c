#include <stdbool.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define NOSOCK INVALID_SOCKET
#define closesock closesocket
static bool would_block(void) { int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
static void nonblock(sock_t s) { u_long on = 1; ioctlsocket(s, FIONBIO, &on); }
#else
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define NOSOCK (-1)
#define closesock close
static bool would_block(void) { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR; }
static void nonblock(sock_t s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK); fcntl(s, F_SETFD, FD_CLOEXEC); }
#endif
#include "mr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define RETRY_MS 2000
#define POLL_MS 2000
#define CONNECT_MS 8000
#define PING_MS 15000
#define MAX_MESSAGE (4 * 1024 * 1024)

enum { S_WAIT, S_CONNECT, S_HANDSHAKE, S_OPEN };
/* Request ids say what the reply is for */
enum { ID_IDENT = 1, ID_INFO, ID_PINFO, ID_LIST, ID_SUB, ID_OTHER, ID_SCRIPT = 100, ID_ASK = 1 << 30 };

typedef struct { char *p; size_t len, cap; } buf_t;

static const conf_t *cf;
static model_t *md;
static sock_t sk = NOSOCK;
static int state = S_WAIT, pending, next_script = ID_SCRIPT;
static unsigned t_state, t_poll, t_ping, t_heard, now;
static bool changed, polling, ping_sent, files_changed;
static int ask_id = ID_ASK;
static mr_answer ask_cb;
static buf_t in, out, msg;
static char notice[256], last_notice[256], chamber[64];
static unsigned t_notice;

static void put(buf_t *b, const void *p, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 2048;
        while (cap < b->len + n + 1) cap *= 2;
        char *q = realloc(b->p, cap);
        if (!q) abort();
        b->p = q;
        b->cap = cap;
    }
    memcpy(b->p + b->len, p, n);
    b->len += n;
    b->p[b->len] = 0;
}

static void drop(buf_t *b, size_t n)
{
    memmove(b->p, b->p + n, b->len - n);
    b->len -= n;
    /* The first status reply is large and never comes again: give its memory back */
    if (!b->len && b->cap > 32768) { free(b->p); memset(b, 0, sizeof *b); }
}

static void say(const char *text)
{
    while (*text == '!' || *text == ' ') text++;
    /* Klipper reports a failed command twice: as the reply and as a '!!' line */
    if (!strcmp(text, last_notice) && now - t_notice < 3000) return;
    snprintf(notice, sizeof notice, "%s", text);
    snprintf(last_notice, sizeof last_notice, "%s", text);
    t_notice = now;
}

static void set_link(link_t l)
{
    if (md->link != l) { md->link = l; changed = true; }
}

static void hang_up(void)
{
    if (sk != NOSOCK) closesock(sk);
    sk = NOSOCK;
    state = S_WAIT;
    t_state = now;
    in.len = out.len = msg.len = 0;
    pending = 0;
    polling = false;
    ask_cb = NULL;
}

static void frame(int opcode, const char *p, size_t n)
{
    unsigned char h[14] = {(unsigned char)(0x80 | opcode)};
    size_t k = 2;
    if (n < 126) h[1] = (unsigned char)(0x80 | n);
    else if (n < 65536) { h[1] = 0x80 | 126; h[2] = (unsigned char)(n >> 8); h[3] = (unsigned char)n; k = 4; }
    else { h[1] = 0x80 | 127; for (int i = 0; i < 8; i++) h[2 + i] = (unsigned char)((unsigned long long)n >> (56 - 8 * i)); k = 10; }
    unsigned char mask[4];
    for (int i = 0; i < 4; i++) mask[i] = h[k++] = (unsigned char)rand();
    put(&out, h, k);
    size_t at = out.len;
    put(&out, p, n);
    for (size_t i = 0; i < n; i++) out.p[at + i] ^= (char)mask[i & 3];
}

static void request(int id, const char *method, cJSON *params)
{
    if (state != S_OPEN) { cJSON_Delete(params); return; }
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "jsonrpc", "2.0");
    cJSON_AddStringToObject(r, "method", method);
    if (params) cJSON_AddItemToObject(r, "params", params);
    cJSON_AddNumberToObject(r, "id", id);
    char *s = cJSON_PrintUnformatted(r);
    frame(1, s, strlen(s));
    cJSON_free(s);
    cJSON_Delete(r);
}

void mr_gcode(const char *script)
{
    if (state != S_OPEN) return;
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "script", script);
    if (++next_script >= ID_ASK) next_script = ID_SCRIPT;
    pending++;
    changed = true;
    request(next_script, "printer.gcode.script", p);
}

void mr_call(const char *method, cJSON *params) { request(ID_OTHER, method, params); }

void mr_ask(const char *method, cJSON *params, mr_answer cb)
{
    ask_cb = cb;
    if (++ask_id < ID_ASK) ask_id = ID_ASK;
    request(ask_id, method, params);
}

bool mr_files_changed(void) { bool c = files_changed; files_changed = false; return c; }
int mr_pending(void) { return pending; }

static void ask_info(void)
{
    request(ID_INFO, "server.info", NULL);
    polling = false;
}

static void poll_later(void) { polling = true; t_poll = now; }

static void subscribe(const cJSON *names)
{
    /* Every field listed here costs a message when it changes, so list only what is on the screen */
    static const struct { const char *obj; const char *fields; } want[] = {
        {"webhooks", "state state_message"},
        {"heater_bed", "temperature target"},
        {"toolhead", "homed_axes extruder"},
        {"gcode_move", "gcode_position"},
        {"virtual_sdcard", "progress"},
        {"print_stats", "state filename print_duration"},
        {"mmu", "enabled is_homed num_gates gate tool filament_pos bowden_progress action print_state reason_for_pause "
                "pause_hint gate_status gate_color gate_color_rgb gate_material ttg_map has_bypass sync_mode"},
        {"mmu_machine", ""},
    };
    cJSON *objs = cJSON_CreateObject(), *p = cJSON_CreateObject();
    const cJSON *v;
    const char *found = model_pick_chamber(names, cf->chamber);
    snprintf(chamber, sizeof chamber, "%s", found ? found : "");
    if (!found && *cf->chamber && strcmp(cf->chamber, "auto")) {
        char t[160];
        snprintf(t, sizeof t, "The printer has no heater or sensor called \"%s\" (chamber, in ssk-screen.conf)", cf->chamber);
        say(t);
    }
    cJSON_ArrayForEach(v, names) {
        if (!cJSON_IsString(v)) continue;
        /* All heaters: which ones belong to the MMU is only known from the reply */
        bool heater = is_heater(v->valuestring) || tool_index(v->valuestring) >= 0;
        if (heater || !strcmp(v->valuestring, chamber)) {
            cJSON *list = cJSON_AddArrayToObject(objs, v->valuestring);
            cJSON_AddItemToArray(list, cJSON_CreateString("temperature"));
            if (heater) cJSON_AddItemToArray(list, cJSON_CreateString("target"));
        }
        for (size_t i = 0; i < sizeof want / sizeof *want; i++) {
            if (strcmp(v->valuestring, want[i].obj)) continue;
            if (!*want[i].fields) { cJSON_AddNullToObject(objs, want[i].obj); continue; }
            cJSON *list = cJSON_AddArrayToObject(objs, want[i].obj);
            char tmp[400];
            snprintf(tmp, sizeof tmp, "%s", want[i].fields);
            for (char *w = strtok(tmp, " "); w; w = strtok(NULL, " ")) cJSON_AddItemToArray(list, cJSON_CreateString(w));
        }
    }
    cJSON_AddItemToObject(p, "objects", objs);
    request(ID_SUB, "printer.objects.subscribe", p);
}

static const char *str(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static void on_reply(int id, const cJSON *result, const cJSON *error)
{
    const char *why = error ? str(error, "message") : NULL;
    if (id >= ID_ASK) {
        mr_answer cb = ask_cb;
        if (id != ask_id || !cb) return;
        ask_cb = NULL;
        cb(result, why ? why : "Moonraker didn't answer that");
        return;
    }
    if (id >= ID_SCRIPT) {
        if (pending > 0) pending--;
        changed = true;
    }
    switch (id) {
    case ID_INFO: {
        const char *st = result ? str(result, "klippy_state") : NULL;
        if (!st) { poll_later(); break; }
        if (!strcmp(st, "ready")) request(ID_LIST, "printer.objects.list", NULL);
        else {
            if (strcmp(st, "disconnected")) request(ID_PINFO, "printer.info", NULL);
            else model_klippy(md, st, "Klipper is not running");
            poll_later();
        }
        changed = true;
        break;
    }
    case ID_PINFO:
        if (result && str(result, "state")) model_klippy(md, str(result, "state"), str(result, "state_message"));
        changed = true;
        break;
    case ID_LIST:
        if (result) subscribe(cJSON_GetObjectItemCaseSensitive(result, "objects"));
        else poll_later();
        break;
    case ID_SUB:
        if (!result) { poll_later(); break; }
        {
            link_t l = md->link;
            model_reset(md);
            md->link = l;
            md->klippy = K_READY;
            memcpy(md->chamber, chamber, sizeof chamber);
            model_apply(md, cJSON_GetObjectItemCaseSensitive(result, "status"));
            changed = true;
        }
        break;
    case ID_IDENT:
        if (why && error) {
            say(why);
        }
        break;
    default:
        if (why) say(why);
    }
}

static void on_message(char *text)
{
    /* Moonraker also sends a line every second about the computer's load. Don't parse those. */
    if (strstr(text, "\"notify_proc_stat_update\"")) return;
    cJSON *j = cJSON_Parse(text);
    if (!j) return;
    const char *method = str(j, "method");
    const cJSON *params = cJSON_GetObjectItemCaseSensitive(j, "params"), *id;
    if (method) {
        const cJSON *first = cJSON_GetArrayItem(params, 0);
        if (!strcmp(method, "notify_status_update")) { model_apply(md, first); changed = true; }
        else if (!strcmp(method, "notify_gcode_response")) {
            const char *t = cJSON_IsString(first) ? first->valuestring : "";
            if (!strncmp(t, "!!", 2)) say(t);
            /* Klipper doesn't call this an error, so a misspelled macro would seem to do nothing. During a print
               it may be about the file, so only while something sent from here runs. */
            else if (pending && !strncmp(t, "// Unknown command:", 19)) say(t + 3);
        }
        else if (!strcmp(method, "notify_filelist_changed")) { files_changed = true; changed = true; }
        else if (!strcmp(method, "notify_klippy_ready")) ask_info();
        else if (!strcmp(method, "notify_klippy_shutdown")) { model_klippy(md, "shutdown", NULL); pending = 0; changed = true; ask_info(); }
        else if (!strcmp(method, "notify_klippy_disconnected")) {
            model_klippy(md, "disconnected", "Klipper is not running");
            pending = 0;
            changed = true;
            poll_later();
        }
    }
    else if (cJSON_IsNumber(id = cJSON_GetObjectItemCaseSensitive(j, "id")))
        on_reply(id->valueint, cJSON_GetObjectItemCaseSensitive(j, "result"), cJSON_GetObjectItemCaseSensitive(j, "error"));
    cJSON_Delete(j);
}

/* Returns false when the connection is finished */
static bool on_frames(void)
{
    while (in.len >= 2) {
        const unsigned char *b = (const unsigned char *)in.p;
        int op = b[0] & 15;
        unsigned long long n = b[1] & 127;
        size_t h = 2;
        if (n == 126) { if (in.len < 4) return true; n = (unsigned)(b[2] << 8 | b[3]); h = 4; }
        else if (n == 127) { if (in.len < 10) return true; n = 0; for (int i = 0; i < 8; i++) n = n << 8 | b[2 + i]; h = 10; }
        if ((b[1] & 0x80) || n > MAX_MESSAGE || msg.len + n > MAX_MESSAGE) return false;
        if (in.len < h + n) return true;
        bool fin = b[0] & 0x80;
        if (op == 8) return false;
        if (op == 9) frame(10, in.p + h, (size_t)n);
        else if (op < 3) {
            put(&msg, in.p + h, (size_t)n);
            if (fin) { on_message(msg.p); drop(&msg, msg.len); }
        }
        drop(&in, h + (size_t)n);
    }
    return true;
}

static void start_connect(void)
{
    char port[8];
    struct addrinfo hint = {.ai_socktype = SOCK_STREAM}, *list = NULL;
    snprintf(port, sizeof port, "%d", cf->port);
    t_state = now;
    if (getaddrinfo(cf->host, port, &hint, &list) || !list) return;
    /* localhost may resolve to ::1 first, where Moonraker often isn't listening */
    struct addrinfo *a = list;
    for (struct addrinfo *i = list; i; i = i->ai_next) if (i->ai_family == AF_INET) { a = i; break; }
    sk = socket(a->ai_family, SOCK_STREAM, 0);
    if (sk != NOSOCK) {
        int one = 1;
        nonblock(sk);
        setsockopt(sk, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
        if (connect(sk, a->ai_addr, (int)a->ai_addrlen) && !would_block()) hang_up();
        else state = S_CONNECT;
    }
    freeaddrinfo(list);
}

static void send_handshake(void)
{
    char req[512];
    int n = snprintf(req, sizeof req,
        "GET /websocket HTTP/1.1\r\nHost: %s:%d\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Key: V2FycmVuU2NyZWVuS2V5IQ==\r\nSec-WebSocket-Version: 13\r\n%s%s%s\r\n",
        cf->host, cf->port, *cf->api_key ? "X-Api-Key: " : "", cf->api_key, *cf->api_key ? "\r\n" : "");
    put(&out, req, (size_t)n);
    state = S_HANDSHAKE;
}

static bool on_handshake(void)
{
    char *end = in.len ? strstr(in.p, "\r\n\r\n") : NULL;
    if (!end) return in.len < 8192;
    int code = 0;
    sscanf(in.p, "HTTP/%*s %d", &code);
    if (code != 101) {
        set_link(code == 401 || code == 403 ? LINK_REFUSED : LINK_DOWN);
        return false;
    }
    drop(&in, (size_t)(end + 4 - in.p));
    state = S_OPEN;
    set_link(LINK_UP);
    t_heard = t_ping = now;
    ping_sent = false;
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "client_name", "SSK Screen");
    cJSON_AddStringToObject(p, "version", VERSION);
    cJSON_AddStringToObject(p, "type", "display");
    cJSON_AddStringToObject(p, "url", "https://localhost/ssk-screen");
    if (*cf->api_key) cJSON_AddStringToObject(p, "api_key", cf->api_key);
    request(ID_IDENT, "server.connection.identify", p);
    ask_info();
    return on_frames();
}

static bool transfer(void)
{
    char tmp[16384];
    for (;;) {
        int n = (int)recv(sk, tmp, sizeof tmp, 0);
        if (n == 0) return false;
        if (n < 0) { if (would_block()) break; return false; }
        t_heard = now;
        ping_sent = false;
        put(&in, tmp, (size_t)n);
        if (state == S_HANDSHAKE ? !on_handshake() : !on_frames()) return false;
    }
    size_t sent = 0;
    while (sent < out.len) {
        int n = (int)send(sk, out.p + sent, (int)(out.len - sent), MSG_NOSIGNAL);
        if (n < 0) { if (would_block()) break; return false; }
        sent += (size_t)n;
    }
    if (sent) drop(&out, sent);
    return true;
}

static bool connected(void)
{
    fd_set w, e;
    struct timeval tv = {0, 0};
    FD_ZERO(&w); FD_ZERO(&e);
    FD_SET(sk, &w); FD_SET(sk, &e);
    if (select((int)sk + 1, NULL, &w, &e, &tv) <= 0) return false;
    int err = 0;
    socklen_t n = sizeof err;
    getsockopt(sk, SOL_SOCKET, SO_ERROR, (char *)&err, &n);
    if (err) { set_link(LINK_DOWN); hang_up(); return false; }
    return true;
}

void mr_init(const conf_t *c, model_t *m)
{
    cf = c;
    md = m;
    srand((unsigned)time(NULL));
#ifdef _WIN32
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
#endif
    t_state = (unsigned)-RETRY_MS;
}

int mr_fd(bool *want_write)
{
    *want_write = state == S_CONNECT || out.len > 0;
    return sk == NOSOCK ? -1 : (int)sk;
}

int mr_service(unsigned now_ms)
{
    now = now_ms;
    if (state == S_WAIT) {
        if (now - t_state < RETRY_MS) return (int)(RETRY_MS - (now - t_state));
        start_connect();
        if (state == S_WAIT) { set_link(LINK_DOWN); return RETRY_MS; }
    }
    if (state == S_CONNECT && connected()) send_handshake();
    if (state == S_CONNECT || state == S_HANDSHAKE) {
        if (now - t_state > CONNECT_MS) { set_link(LINK_DOWN); hang_up(); return RETRY_MS; }
        if (state == S_CONNECT) return 250;
    }
    if (state == S_WAIT) return RETRY_MS;
    if (state == S_OPEN) {
        if (polling && now - t_poll >= POLL_MS) ask_info();
        /* Klipper can be silent for a long time, so ask before deciding the line is dead */
        if (now - t_heard >= PING_MS && !ping_sent) { frame(9, "", 0); ping_sent = true; t_ping = now; }
        if (ping_sent && now - t_ping >= PING_MS) { set_link(LINK_DOWN); hang_up(); return RETRY_MS; }
    }
    if (!transfer()) {
        if (md->link == LINK_UP) set_link(LINK_DOWN);
        hang_up();
        return RETRY_MS;
    }
    if (state != S_OPEN) return 500;
    unsigned due = ping_sent ? PING_MS - (now - t_ping) : PING_MS - (now - t_heard);
    if (polling && POLL_MS - (now - t_poll) < due) due = POLL_MS - (now - t_poll);
    return (int)due + 1;
}

bool mr_changed(void) { bool c = changed; changed = false; return c; }

const char *mr_notice(void)
{
    static char shown[256];
    if (!*notice) return NULL;
    memcpy(shown, notice, sizeof shown);
    *notice = 0;
    return shown;
}
