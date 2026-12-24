#include "files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const cJSON *get(const cJSON *o, const char *k) { return cJSON_GetObjectItemCaseSensitive(o, k); }

void say_duration(char *t, size_t n, float s)
{
    int min = (int)(s / 60);
    if (min < 60) snprintf(t, n, "%d min", min);
    else snprintf(t, n, "%d h %02d min", min / 60, min % 60);
}

/* The extensions Klipper's virtual_sdcard accepts */
static bool printable(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot && (!strcmp(dot, ".gcode") || !strcmp(dot, ".g") || !strcmp(dot, ".gco"));
}

static int order(const void *a, const void *b)
{
    const file_t *x = a, *y = b;
    if (x->dir != y->dir) return x->dir ? -1 : 1;
    if (!x->dir && x->modified != y->modified) return x->modified > y->modified ? -1 : 1;
    return strcmp(x->name, y->name);
}

static void add(files_t *f, const cJSON *list, const char *key, bool dir)
{
    const cJSON *v;
    cJSON_ArrayForEach(v, list) {
        const cJSON *name = get(v, key), *when = get(v, "modified");
        if (!cJSON_IsString(name) || !name->valuestring[0] || name->valuestring[0] == '.') continue;
        if (!dir && !printable(name->valuestring)) continue;
        char *copy = malloc(strlen(name->valuestring) + 1);
        if (!copy) return;
        strcpy(copy, name->valuestring);
        f->e[f->n++] = (file_t){copy, cJSON_IsNumber(when) ? (long long)when->valuedouble : 0, dir};
    }
}

void files_read(files_t *f, const cJSON *result)
{
    files_free(f);
    const cJSON *dirs = get(result, "dirs"), *files = get(result, "files");
    int most = cJSON_GetArraySize(dirs) + cJSON_GetArraySize(files);
    if (!most || !(f->e = malloc((size_t)most * sizeof *f->e))) return;
    add(f, dirs, "dirname", true);
    add(f, files, "filename", false);
    qsort(f->e, (size_t)f->n, sizeof *f->e, order);
}

void files_free(files_t *f)
{
    for (int i = 0; i < f->n; i++) free(f->e[i].name);
    free(f->e);
    f->e = NULL;
    f->n = 0;
}

static void join(char *out, size_t n, const char *part)
{
    size_t k = strlen(out);
    snprintf(out + k, n - k, "%s%s", k ? "  \xC2\xB7  " : "", part);
}

void files_about(const cJSON *meta, char *out, size_t n)
{
    char t[80];
    const cJSON *v;
    *out = 0;
    if (cJSON_IsNumber(v = get(meta, "estimated_time")) && v->valuedouble > 0) {
        say_duration(t, sizeof t, (float)v->valuedouble);
        join(out, n, t);
    }
    if (cJSON_IsNumber(v = get(meta, "filament_total")) && v->valuedouble > 0) {
        snprintf(t, sizeof t, "%.1f m", v->valuedouble / 1000);
        join(out, n, t);
    }
    if (cJSON_IsNumber(v = get(meta, "filament_weight_total")) && v->valuedouble > 0) {
        snprintf(t, sizeof t, "%.0f g", v->valuedouble);
        join(out, n, t);
    }
    /* One entry per tool, as PLA;PLA;PETG or ["PLA","PLA","PETG"]: name each kind once */
    if (cJSON_IsString(v = get(meta, "filament_type"))) {
        char kinds[80] = "";
        for (const char *p = v->valuestring; *p;) {
            size_t len = strcspn(p, ";,");
            const char *q = p;
            while (len && strchr(" \"[", *q)) { q++; len--; }
            size_t l = len;
            while (l && strchr(" \"]", q[l - 1])) l--;
            snprintf(t, sizeof t, "%.*s", (int)(l < 20 ? l : 20), q);
            bool seen = false;
            for (const char *s = kinds; *t && (s = strstr(s, t)); s++)
                if ((s == kinds || s[-1] == ' ') && (!s[strlen(t)] || s[strlen(t)] == ',')) seen = true;
            size_t k = strlen(kinds);
            if (*t && !seen && k + strlen(t) + 3 < sizeof kinds) snprintf(kinds + k, sizeof kinds - k, "%s%s", k ? ", " : "", t);
            p = q + len;
            if (*p) p++;
        }
        if (*kinds) join(out, n, kinds);
    }
}
