/* The MPC's echo, offline. When a plugin reports a value (audioMasterAutomate), the MPC sends it straight back with
 * setParameter, from inside that call (seen on a device: mpc-vst-plugins' docs/NOTES.md, 2026-10-08). A patch that loads
 * reports nearly every control, so the echo has to change nothing. Two instances load the same entries of the PRESET
 * menu, one with a host that sends nothing back and one with the MPC's echo, and their saved states have to be the same:
 * the file name of an untouched library patch.
 * Linked with the wrapper and the engine and run from the plugin's folder (beside data/), like the framework's host_test:
 *   echo_test [stride]      every stride-th entry of the menu (default 1: all) */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "params.h"
typedef struct AEffect AEffect;
typedef intptr_t (*cb)(AEffect *, int32_t, int32_t, intptr_t, void *, float);
struct AEffect {
    int32_t magic;
    intptr_t (*d)(AEffect *, int32_t, int32_t, intptr_t, void *, float);
    void *process;
    void (*setP)(AEffect *, int32_t, float);
    float (*getP)(AEffect *, int32_t);
    int32_t numPrograms, numParams, numInputs, numOutputs, flags;
    intptr_t r1, r2;
    int32_t a, b, c;
    float io;
    void *object, *user;
    int32_t uid, version;
    void (*pr)(AEffect *, float **, float **, int32_t);
    void *pdr;
    char future[56];
};
extern AEffect *VSTPluginMain(cb);
enum { SILENT, ECHO, HOSTS };
static AEffect *fx[HOSTS];
static int fails, echoes;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static intptr_t host(AEffect *e, int32_t op, int32_t i, intptr_t v, void *p, float o) {
    static double ti[16];
    (void)v, (void)p;
    if (op == 0 && e == fx[ECHO]) echoes++, e->setP(e, i, o);
    if (op == 7) return ti[4] = 120.0, ((int32_t *)&ti[8])[5] = 1 << 10, (intptr_t)ti;   /* the tempo */
    return 0;
}

static void run(int blocks) {
    float l[128], r[128], *out[2] = {l, r};
    for (int k = 0; k < blocks; k++)
        for (int h = 0; h < HOSTS; h++) fx[h]->pr(fx[h], 0, out, 128);
}

static int find(const char *key) {
    for (int i = 0; i < NPARAMS; i++)
        if (!strcmp(PARAMS[i].key, key)) return i;
    return -1;
}

static void settled(void) {   /* the loads run in threads of their own */
    int name = find("patch_name");
    for (int t = 0; t < 20000; t++) {
        int busy = 0;
        run(1);
        for (int h = 0; h < HOSTS; h++) {
            char b[256] = "";
            fx[h]->d(fx[h], 7, name, 0, b, 0);
            busy += !strcmp(b, "Loading...");
        }
        if (!busy && t > 2) break;
        usleep(500);
    }
    run(80);   /* every report the wrapper makes of its own is out after 100 ms */
}

int main(int argc, char **argv) {
    int stride = argc > 1 ? atoi(argv[1]) : 1, loads = 0, files = 0, differ = 0;
    for (int h = 0; h < HOSTS; h++) {
        fx[h] = VSTPluginMain(host);
        if (!fx[h]) return printf("FAIL no instance\n"), 1;
        fx[h]->d(fx[h], 0, 0, 0, 0, 0);
        fx[h]->d(fx[h], 10, 0, 0, 0, 44100.0f);
        fx[h]->d(fx[h], 11, 0, 128, 0, 0);
        fx[h]->d(fx[h], 12, 0, 1, 0, 0);
    }
    settled();
    for (int p = 1; p < fx[0]->numPrograms; p += stride) {
        const char *st[HOSTS];
        char name[64] = "";
        for (int h = 0; h < HOSTS; h++) fx[h]->d(fx[h], 2, 0, p, 0, 0);
        settled();
        for (int h = 0; h < HOSTS; h++) st[h] = 0, fx[h]->d(fx[h], 23, 0, 0, (void *)&st[h], 0);
        fx[0]->d(fx[0], 29, p, 0, name, 0);
        loads++, files += strstr(st[0], " @") != 0;
        if (strcmp(st[SILENT], st[ECHO]) && differ++ < 8)
            CHECK(0, "the echo changes the patch: %s (state of %d characters, %d without)", name, (int)strlen(st[ECHO]),
                  (int)strlen(st[SILENT]));
    }
    CHECK(!differ, "%d of %d loads changed by the echo", differ, loads);
    CHECK(echoes > 10 * loads, "the plugin reports what a load changed (%d reports)", echoes);
    CHECK(files > loads / 2, "%d of %d are saved as a file name", files, loads);

    /* a position between two entries of a long list, sent again and again, is one move, not one each time */
    static const char *const kLong[] = {"wt", "patch", "patch", "br_patch"};   /* br_patch: all patches are in the list, as the page starts */
    for (int k = 0; k < 4; k++) {
        if (k == 3) fx[SILENT]->setP(fx[SILENT], find("br_coll"), 0);
        AEffect *e = fx[SILENT];
        int i = find(kLong[k]), moved = 0;
        if (k == 2) e->setP(e, find("mpe_only"), 1);   /* the patches between two MPE ones are passed over */
        e->setP(e, i, 1);   /* from the far end: a move of up to a tenth of the range is a single step, by design */
        for (float at = 0.0137f; at < 1; at += 0.1531f) {
            e->setP(e, i, at);
            float got = e->getP(e, i);
            CHECK(k == 2 || fabsf(got - at) < 1.01f / (PARAMS[i].max - PARAMS[i].min), "%s goes where it is sent (%.5f: %.5f)", kLong[k], at, got);
            for (int n = 0; n < 4; n++) e->setP(e, i, at), moved += e->getP(e, i) != got;
        }
        CHECK(!moved, "%s moves when the same position is sent again (%d times)", kLong[k], moved);
    }
    fx[SILENT]->setP(fx[SILENT], find("mpe_only"), 0);

    /* the BROWSE page through the wrapper, with the echo: the MPC turns the row's switch on a tap, and one row is lit after */
    {
        AEffect *e = fx[ECHO];
        const char *const tapped[] = {"br_coll_4", "br_cat_2", "br_patch_2", "br_patch_1", "br_patch_1", "br_cat_1", "br_coll_6"};
        static const struct { const char *stem; int rows; } kList[] = {{"br_coll", 8}, {"br_cat", 8}, {"br_patch", 16}};
        settled();
        for (unsigned k = 0; k < sizeof tapped / sizeof *tapped; k++) {
            int i = find(tapped[k]);
            char want[256] = "", got[256] = "";
            e->d(e, 7, i, 0, want, 0);
            float to = e->getP(e, i) > 0.5f ? 0 : 1;
            e->setP(e, i, to);
            settled();
            CHECK(e->getP(e, i) > 0.5f, "%s (%s) is lit after a tap", tapped[k], want);
            for (int l = 0; l < 3; l++) {
                int lit = 0;
                for (int r = 1; r <= kList[l].rows; r++) {
                    char key[32];
                    snprintf(key, sizeof key, "%s_%d", kList[l].stem, r);
                    lit += e->getP(e, find(key)) > 0.5f;
                }
                CHECK(lit <= 1 && (l == 2 || lit == 1), "%s: %d rows lit after a tap on %s", kList[l].stem, lit, tapped[k]);
            }
            if (strstr(tapped[k], "patch")) {
                e->d(e, 7, find("patch_name"), 0, got, 0);
                CHECK(!strcmp(want, got), "a tap on %s loads it (%s)", want, got);
            }
        }
        /* the MPC's wheel on the focused list: the value it reads back, and 0.01 of the range more or less a click */
        for (int l = 0; l < 3; l++) {
            char key[32], b[64];
            int i = find(kList[l].stem), at = 0;
            if (l < 2) e->setP(e, find("br_coll"), 0), e->setP(e, i, 0);
            else if (e->getP(e, find("br_patch_1")) < 0.5f) e->setP(e, find("br_patch_1"), 1);
            settled();
            for (int k = 0; k < 14; k++) {
                float to = e->getP(e, i) + (k < 10 ? 0.01f : -0.01f);
                e->setP(e, i, to < 0 ? 0 : to);
                run(80);
                at += k < 10 ? 1 : -1;
                snprintf(key, sizeof key, "%s_%d", kList[l].stem, at % kList[l].rows + 1);
                e->d(e, 7, i, 0, b, 0);
                CHECK(fabsf(e->getP(e, i) * (PARAMS[i].max - PARAMS[i].min) - at) < 0.01f && e->getP(e, find(key)) > 0.5f,
                      "wheel click %d on %s: entry %d is lit (it has %g, %s)", k + 1, kList[l].stem, at,
                      e->getP(e, i) * (PARAMS[i].max - PARAMS[i].min), b);
            }
        }
        if (!fails) printf("ok   BROWSE rows: %d taps, each lights its row and no other, a patch loads\n", (int)(sizeof tapped / sizeof *tapped));
    }
    for (int h = 0; h < HOSTS; h++) fx[h]->d(fx[h], 12, 0, 0, 0, 0), fx[h]->d(fx[h], 1, 0, 0, 0, 0);
    if (!fails) printf("ok   the MPC's echo changes nothing: %d entries of the PRESET menu, %d reports sent back, %d kept as a file name\n",
                       loads, echoes, files);
    return fails != 0;
}
