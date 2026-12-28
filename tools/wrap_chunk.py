#!/usr/bin/env python3
"""Copy mpc-vst-plugins' wrapper/vst2_wrap.c into the build with what SurgeXXL needs on top of it.

    python3 tools/wrap_chunk.py <mpc-vst-plugins dir> <out file>

The framework's wrapper keeps the plugin's state chunk in a fixed 8192-byte buffer. A Surge sound is far bigger (the
whole patch: parameters, modulation, the wavetables it uses, step sequences, MSEGs: 35-160 KB, as base64 text 50-210 KB),
so SurgeXXL builds the wrapper with that buffer CHUNK_MAX bytes long (vst.json "defines"). The same change, a CHUNK_MAX
define defaulting to 8192, is offered upstream (docs/UPSTREAM.md).

Three more changes are for Akai's MPC plugin SDK: the host's start and stop reach the engine (docs/host-contract.md
there); the "MPC MPE settings" extension, version 1 (docs/mpe.md and framework/mpc_mpe.h there), through which the MPC
reads the plugin's MPE on/off, zone, note channels and bend range, and sets them to match the track's MPE output; and an
option list left open is part of the state, because every parameter has to come back as it was saved (its host_sim test).

And a value the plugin already has is not set again. When the plugin reports a change of its own (a patch it has loaded
changes nearly every control), the MPC sends the same value straight back from inside that call (mpc-vst-plugins'
docs/NOTES.md, 2026-10-08), and a host that plays recorded automation repeats values too. Setting them once more is not
harmless here: a tempo-synced time is rounded to another note value, a patch's own wavetable is exchanged for one of the
library, and the patch counts as edited, so that a project stores all of it (test/echo_test.c).
"""
import os
import sys

OLD = "    char chunk[8192];"
NEW = "    char chunk[CHUNK_MAX];   /* SurgeXXL (tools/wrap_chunk.py): the state chunk's buffer, from vst.json */"
GUARD = ("#ifndef CHUNK_MAX\n#define CHUNK_MAX 8192 /* SurgeXXL (tools/wrap_chunk.py): the state chunk buffer's size */\n"
         "#endif\n")


CANDO_OLD = '!strcmp(p, "receiveVstTimeInfo")) ? 1 : -1;'
CANDO_NEW = ('!strcmp(p, "receiveVstTimeInfo") ||\n'
             '                /* SurgeXXL: MPC asks every plugin; Surge plays MPE, and mpc_mpe() below sets it up */\n'
             '                !strcmp(p, "MPE") || !strcmp(p, "mpcMPESettings")) ? 1 : -1;')


def mpe_cando(text):
    """MPC's host asks each plugin the capability question "MPE" (the MPC plugin SDK's docs/host-contract.md)."""
    if text.count(CANDO_OLD) != 1:
        sys.exit("wrap_chunk: the wrapper's effCanDo changed; update tools/wrap_chunk.py")
    return text.replace(CANDO_OLD, CANDO_NEW)


HOST_OLD = "    case effSetSampleRate: case effSetBlockSize: case effMainsChanged: return 1;"
HOST_NEW = """    case effSetSampleRate: case effSetBlockSize: return 1;
    case effMainsChanged: {   /* SurgeXXL: the engine logs it, and lets go of held notes on a resume (src/engine.cpp) */
        char hv[16];
        snprintf(hv, sizeof hv, "%d", (int)v);
        eng_set(w, "host_mains", hv);
        return 1;
    }
    case 71: eng_set(w, "host_mains", "start"); return 0;   /* effStartProcess */
    case 72: eng_set(w, "host_mains", "stop"); return 0;    /* effStopProcess */
    case 50: return idx == 0x4D504573 ? mpc_mpe(w, (int)v, p) : 0;   /* effVendorSpecific, 'MPEs' */"""


def host_events(text):
    if text.count(HOST_OLD) != 1:
        sys.exit("wrap_chunk: the wrapper's effMainsChanged line changed; update tools/wrap_chunk.py")
    return text.replace(HOST_OLD, HOST_NEW)


# The struct is 16 int32: its size in bytes, version, enabled, channel mode (0 Lower Zone, 1 Upper Zone, 2 Multi Channel:
# played as the Lower Zone), first and last note channel (from 0), bend range, 9 reserved. The MPC calls this from its UI
# thread; a change is reported during the call (audioMasterAutomate), so the screen follows.
DISP_OLD = "static intptr_t dispatcher(AEffect *e, int32_t op, int32_t idx, intptr_t v, void *p, float o) {"
MPE_C = """/* SurgeXXL (tools/wrap_chunk.py): the MPC plugin SDK's "MPC MPE settings" extension, version 1 */
static int mpe_read(wrap_t *w, const char *key) {
    char b[64] = "";
    eng_get(w, key, b, sizeof b);
    return atoi(b);
}

static void mpe_write(wrap_t *w, const char *key, int to) {
    char b[16];
    if (mpe_read(w, key) == to) return;
    snprintf(b, sizeof b, "%d", to);
    eng_set(w, key, b);
    for (int i = 0; i < NPARAMS; i++)
        if (!strcmp(PARAMS[i].key, key)) {
            w->last_pos[i] = -1;
            tell(w, i, get_norm(w, i));
        }
}

static intptr_t mpc_mpe(wrap_t *w, int what, void *p) {
    int32_t *d = p;   /* structSize, version, enabled, channelMode, firstNoteChannel, lastNoteChannel, bendRange, reserved */
    if (!d || d[0] < 64) return 0;
    if (what == 1) {   /* get */
        int n = mpe_read(w, "mpe_channels"), upper = mpe_read(w, "mpe_zone");
        memset(d + 1, 0, 60);
        d[1] = 1;
        d[2] = mpe_read(w, "mpe");
        d[3] = upper;
        d[4] = upper ? 15 - n : 1;
        d[5] = upper ? 14 : n;
        d[6] = mpe_read(w, "mpe_bend");
        return 1;
    }
    if (what == 2) {   /* set; with MPE on, the settings are locked, so that a preset or a restored state keeps them */
        int upper = d[3] == 1, n = upper ? 15 - d[4] : d[5], bend = d[6];
        mpe_write(w, "mpe_zone", upper);
        mpe_write(w, "mpe_channels", n < 1 ? 1 : n > 15 ? 15 : n);
        mpe_write(w, "mpe_bend", bend < 1 ? 1 : bend > 96 ? 96 : bend);
        mpe_write(w, "mpe", d[2] != 0);
        mpe_write(w, "mpe_lock", d[2] != 0);
        return 1;
    }
    return 0;
}

"""


def mpe_settings(text):
    if text.count(DISP_OLD) != 1:
        sys.exit("wrap_chunk: the wrapper's dispatcher changed; update tools/wrap_chunk.py")
    return text.replace(DISP_OLD, MPE_C + DISP_OLD)


GET_OLD = """        if (len <= 0) return 0;
        *(void **)p = w->chunk;"""
GET_NEW = """        if (len <= 0) return 0;
        save_open(w);
        *(void **)p = w->chunk;"""
SET_OLD = """        eng_set(w, "state", w->chunk);
        return 1;"""
SET_NEW = """        load_open(w);
        eng_set(w, "state", w->chunk);
        return 1;"""
OPEN_C = """/* SurgeXXL (tools/wrap_chunk.py): the state ends with " OPEN <key>" when an option list is open (one at most) */
static void save_open(wrap_t *w) {
    size_t n = strlen(w->chunk);
    for (int i = 0; i < NPARAMS; i++)
        if (popup_is(i) && w->open[i] > 0.5f && n + strlen(PARAMS[i].key) + 8 < sizeof w->chunk) {
            sprintf(w->chunk + n, " OPEN %s", PARAMS[i].key);
            return;
        }
}

static void load_open(wrap_t *w) {
    char *k = strrchr(w->chunk, ' ');
    int named = k && k - w->chunk > 5 && !memcmp(k - 5, " OPEN", 5);
    for (int i = 0; i < NPARAMS; i++)
        if (popup_is(i)) w->open[i] = named && !strcmp(k + 1, PARAMS[i].key);
    if (named) k[-5] = 0;
}

"""


def open_lists(text):
    if text.count(GET_OLD) != 1 or text.count(SET_OLD) != 1 or text.count(DISP_OLD) != 1:
        sys.exit("wrap_chunk: the wrapper's effGetChunk or effSetChunk changed; update tools/wrap_chunk.py")
    return text.replace(GET_OLD, GET_NEW).replace(SET_OLD, SET_NEW).replace(DISP_OLD, OPEN_C + DISP_OLD)


# (what is there, what goes in its place)
REPEATS = [
    ("static void set_param_now(AEffect *e, int32_t i, float n) {\n",
     """/* SurgeXXL: a row of the BROWSE page ("br_patch_3"; the page numbers are "br_patch_page") */
static int row_is(const param_t *p) {
    return !strncmp(p->key, "br_", 3) && isdigit((unsigned char)p->key[strlen(p->key) - 1]);
}

/* SurgeXXL: a list of the BROWSE page, turned by the wheel or a Q-Link: one click is one step, which the engine takes */
static int list_is(const param_t *p) {
    return !strcmp(p->key, "br_coll") || !strcmp(p->key, "br_cat") || !strcmp(p->key, "br_patch");
}

static void set_param_now(AEffect *e, int32_t i, float n) {
"""),
    ("            steps = roundf(cur) + (d > 0 ? 1 : -1);\n",
     """            if (list_is(p)) {   /* SurgeXXL (tools/wrap_chunk.py): the next entry on the page in view, not of the chosen one */
                eng_set(w, p->key, d > 0 ? "+" : "-");
                float got = get_norm(w, i) * span;
                if (fabsf(got - cur) < 0.25f) w->rep_n[i] = -1;
                w->rep_got[i] = got;
                return;
            }
            steps = roundf(cur) + (d > 0 ? 1 : -1);
"""),
    ("    float last_pos[NPARAMS]; ",
     "    float rep_n[NPARAMS], rep_got[NPARAMS];   /* SurgeXXL: the last position set, and what it gave */\n"
     "    char down[NPARAMS];                       /* SurgeXXL: buttons the host holds down */\n"
     "    int telling; pthread_t teller;            /* SurgeXXL: the parameter being reported just now (+1), and by whom */\n"
     "    float last_pos[NPARAMS]; "),
    ("static void setParameter(AEffect *e, int32_t i, float n) {\n    wrap_t *w = e->object;\n",
     """/* SurgeXXL (tools/wrap_chunk.py): report a value to the host. MPC sends it back from inside this call. That is dropped
 * whatever the plugin holds by now: a patch that finishes loading in between would get a value of the one before. */
static void tell(wrap_t *w, int i, float v) {
    w->teller = pthread_self();
    w->telling = i + 1;
    w->master(&w->fx, audioMasterAutomate, i, 0, 0, v);
    w->telling = 0;
}

static void setParameter(AEffect *e, int32_t i, float n) {
    wrap_t *w = e->object;
    if (i >= 0 && w->telling == i + 1 && pthread_equal(w->teller, pthread_self())) return;
"""),
    ("if (w->changed[i]) { w->changed[i] = 0; w->master(&w->fx, audioMasterAutomate, i, 0, 0, get_norm(w, i)); }",
     "if (w->changed[i]) { w->changed[i] = 0; tell(w, i, get_norm(w, i)); }"),
    ("{ w->last_norm[i] = v; w->master(&w->fx, audioMasterAutomate, i, 0, 0, v); }", "{ w->last_norm[i] = v; tell(w, i, v); }"),
    ("if (w->cc_changed[i]) { w->cc_changed[i] = 0; w->master(&w->fx, audioMasterAutomate, i, 0, 0, get_norm(w, i)); }",
     "if (w->cc_changed[i]) { w->cc_changed[i] = 0; tell(w, i, get_norm(w, i)); }"),
    ("w->master(&w->fx, audioMasterAutomate, i, 0, 0, (float)on);", "tell(w, i, (float)on);"),
    ("w->last_pos[i] = w->last_norm[i] = -1;", "w->last_pos[i] = w->last_norm[i] = w->rep_n[i] = -1;"),
    ("        if ((p->qlink_ticks > 1 || p->nudge_pct > 0) && (fabsf(pos - roundf(pos)) > 0.001f || edge)",
     """        /* SurgeXXL (tools/wrap_chunk.py): the same position once more, while what it gave is still there, is no
         * other tick: a host that repeats an automation value would step a long list up and down with it (not at the two
         * ends, where MPC cuts each further tick off to the same position) */
        if (p->nudge_pct > 0 && p->qlink_ticks <= 1 && !edge && n == w->rep_n[i] && fabsf(cur - w->rep_got[i]) < 0.25f) return;
        w->rep_n[i] = n;
        if ((p->qlink_ticks > 1 || p->nudge_pct > 0) && (fabsf(pos - roundf(pos)) > 0.001f || edge)"""),
    ("        n = clamp01(steps / span);", "        w->rep_got[i] = cur;\n        n = clamp01(steps / span);"),
    ("""    norm_to_str(p, n, buf, sizeof buf);
    eng_set(w, PARAMS[i].key, buf);
    if (PARAMS[i].momentary && n > 0.5f)""",
     """    /* SurgeXXL (tools/wrap_chunk.py): only a value the plugin does not have already; MPC sends each one the plugin reports
     * straight back, and setting it again is not harmless. For a button that is a release without a press; a text has
     * nothing to set, unless it is a row of the BROWSE page: a tap turns that on, or off where it was lit */
    const int down = p->momentary && n > 0.5f, was_down = w->down[i];
    w->down[i] = down;
    if (p->string_display ? row_is(p) : p->momentary ? down || was_down : fabsf(n - get_norm(w, i)) > 1e-6f) {
        norm_to_str(p, n, buf, sizeof buf);
        eng_set(w, PARAMS[i].key, buf);
        if (p->nudge_pct > 0) {   /* what the engine made of it (MPE Patches Only goes on to the next one); nothing, while it loads */
            float got = get_norm(w, i) * (p->max - p->min);
            if (fabsf(got - w->rep_got[i]) < 0.25f) w->rep_n[i] = -1;
            w->rep_got[i] = got;
        }
    }
    if (PARAMS[i].momentary && n > 0.5f)"""),
]


def no_repeats(text):
    for old, new in REPEATS:
        if text.count(old) != 1:
            sys.exit("wrap_chunk: the wrapper's set_param_now changed; update tools/wrap_chunk.py (%r)" % old[:60])
        text = text.replace(old, new)
    return text


def patched(text):
    return no_repeats(open_lists(mpe_settings(host_events(mpe_cando(text)))))


def main():
    src = os.path.join(sys.argv[1], "wrapper", "vst2_wrap.c")
    out = sys.argv[2]
    text = open(src).read()
    if "CHUNK_MAX" in text:          # upstream has it already
        open(out, "w").write(patched(text))
        return
    if text.count(OLD) != 1 or text.count('#include "params.h"\n') != 1:
        sys.exit("wrap_chunk: mpc-vst-plugins' vst2_wrap.c changed; update tools/wrap_chunk.py")
    text = text.replace(OLD, NEW).replace('#include "params.h"\n', '#include "params.h"\n' + GUARD)
    open(out, "w").write(patched(text))


if __name__ == "__main__":
    main()
