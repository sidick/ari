/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * AriMixer CX_PRIORITY/K/N,CX_POPKEY/K,CX_POPUP/K,RELEASEKEY/K
 *
 * The ARI mixer window, a commodity. One group per output: its state,
 * master gain, mute, Release (frees the hardware for another program) and
 * meters; beneath it a row per stream: gain, pan, mute and meters.
 * Everything it does goes through ari.library, as any client's would.
 *
 * Tool types (or Shell arguments, KEY=value):
 *   CX_PRIORITY=0          the broker's priority
 *   CX_POPKEY=ctrl alt m   shows the window
 *   CX_POPUP=YES           open the window at start (NO, OFF: don't)
 *   RELEASEKEY=...         releases Paula (or the default output), or
 *                          takes it back; none unless given
 *
 * The window follows the server through notifications; meters are read
 * ten times a second while it is open. Closing it hides it; Quit, or
 * Exchange's Remove, ends AriMixer. Needs ReAction: OS 3.2, or 3.5/3.9.
 */

#include <classes/window.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <exec/memory.h>
#include <exec/types.h>
#include <gadgets/button.h>
#include <gadgets/checkbox.h>
#include <gadgets/fuelgauge.h>
#include <gadgets/layout.h>
#include <gadgets/slider.h>
#include <images/bevel.h>
#include <images/label.h>
#include <intuition/gadgetclass.h>
#include <intuition/intuition.h>
#include <libraries/commodities.h>
#include <libraries/gadtools.h>
#include <workbench/startup.h>
#include <clib/alib_protos.h>
#include <proto/ari.h>
#include <proto/button.h>
#include <proto/checkbox.h>
#include <proto/commodities.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/fuelgauge.h>
#include <proto/gadtools.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/slider.h>
#include <proto/window.h>

#include <ari/core/prefs.h>
#include <ari/core/version.h>

#include "keep.h"

static const char version[] __attribute__((used)) =
    "$VER: AriMixer " ARI_VERSION_STRING " (" ARI_BUILD_DATE ")";

#define CLASS_VERSION 44        /* ReAction as in OS 3.5 */
#define MAX_ROWS      48
#define METER_DB      60        /* meters show the top 60 dB */
#define GAIN_MAX_PC   200       /* the sliders' range; AriCtl reaches 800% */

/* Gadget IDs: the row in the high bits, what it is in the low three. */
enum { K_GAIN = 1, K_PAN, K_MUTE, K_RELEASE };
#define GID(row, kind) (((row) << 3) | (kind))
#define GID_START 1000

enum { M_ABOUT = 1, M_HIDE, M_QUIT, M_USE, M_SAVE };
enum { HK_POP = 1, HK_RELEASE };

struct Library *AriBase, *CxBase, *IconBase, *GadToolsBase, *WorkbenchBase;
struct IntuitionBase *IntuitionBase;
extern struct WBStartup *_WBenchMsg;

/* The classes, made through their libraries' GetClass functions. */
struct Library *WindowBase, *LayoutBase, *ButtonBase, *SliderBase, *CheckBoxBase,
    *FuelGaugeBase, *LabelBase;
static struct Library **const classes[7] = {
    &WindowBase, &LayoutBase, &ButtonBase, &SliderBase, &CheckBoxBase, &FuelGaugeBase,
    &LabelBase,
};
static const char *const class_names[7] = {
    "window.class", "gadgets/layout.gadget", "gadgets/button.gadget",
    "gadgets/slider.gadget", "gadgets/checkbox.gadget", "gadgets/fuelgauge.gadget",
    "images/label.image",
};

struct row {
    ULONG id;
    BOOL output;
    Object *text, *gain, *pan, *mute, *release, *meter_l, *meter_r;
    ULONG meter_lv, meter_rv;
    char title[64];             /* "Output n: " and a name, " (default)" */
    char status[128];           /* two names, a state and a count */
};

static struct row rows[MAX_ROWS];
static ULONG n_rows;

static Object *winobj;
static struct Window *win;
static struct Menu *menus;
static APTR visual;
static struct Screen *screen;
static WORD win_left = -1, win_top = -1;
static BOOL dirty;              /* the objects changed: rebuild the window */

static struct MsgPort *notify_port;
static APTR notify;             /* NULL while the server is not running */

static struct MsgPort *timer_port;
static struct timerequest *timer;
static BOOL timer_out;

static struct MsgPort *cx_port;
static CxObj *broker;

static BOOL from_wb;

static const struct NewMenu menu_spec[] = {
    { NM_TITLE, (STRPTR)"Project", NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"About...", (STRPTR)"?", 0, 0, (APTR)M_ABOUT },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"Hide", (STRPTR)"H", 0, 0, (APTR)M_HIDE },
    { NM_ITEM, (STRPTR)"Quit", (STRPTR)"Q", 0, 0, (APTR)M_QUIT },
    { NM_TITLE, (STRPTR)"Settings", NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"Use stream settings", (STRPTR)"U", 0, 0, (APTR)M_USE },
    { NM_ITEM, (STRPTR)"Save stream settings", (STRPTR)"S", 0, 0, (APTR)M_SAVE },
    { NM_END, NULL, NULL, 0, 0, NULL },
};

/* A message for the user: in a requester from Workbench or with the
 * window open, else on the Shell. */
static void tell(const char *text)
{
    if (from_wb || win) {
        struct EasyStruct es = { sizeof(struct EasyStruct), 0, (UBYTE *)"AriMixer",
                                 (UBYTE *)"%s", (UBYTE *)"OK" };

        EasyRequest(win, &es, NULL, (ULONG)text);
    } else {
        Printf((STRPTR)"AriMixer: %s\n", (ULONG)text);
    }
}

static const char *state_name(ULONG state)
{
    switch (state) {
    case ARIS_WAITING:  return "waiting";
    case ARIS_PLAYING:  return "playing";
    case ARIS_UNDERRUN: return "underrun";
    case ARIS_DRAINED:  return "drained";
    case ARIS_DROPPED:  return "dropped";
    case ARIS_SILENCED: return "silenced";
    case ARIS_ACTIVE:   return "active";
    case ARIS_FAILED:   return "failed";
    case ARIS_REFUSED:  return "refused";
    case ARIS_STANDBY:  return "standby";
    case ARIS_RELEASED: return "released";
    case ARIS_TAKEN:    return "taken";
    default:            return "?";
    }
}

/* A peak, 0..32767, as dB above -METER_DB: steps of 1 dB (x 0.891). */
static ULONG meter_level(ULONG peak)
{
    ULONG x = 32767, d = METER_DB;

    while (d && peak < x) {
        x = (x * 29205) >> 15;
        d--;
    }
    return d;
}

/* A pan, ARI_PAN_LEFT..ARI_PAN_RIGHT, as -100..100, rounded. */
static LONG pan_pc(LONG pan)
{
    return pan >= 0 ? (pan * 100 + 2048) / 4096 : -((-pan * 100 + 2048) / 4096);
}

static ULONG gain_pc(ULONG q12)
{
    ULONG pc = (q12 * 100 + 2048) / 4096;

    return pc > GAIN_MAX_PC ? GAIN_MAX_PC : pc;
}

/* ---- the window's contents ---- */

static Object *text_object(const char *s)
{
    return NewObject(BUTTON_GetClass(), NULL, GA_ReadOnly, TRUE, GA_Text, (ULONG)s,
                     BUTTON_BevelStyle, BVS_NONE, BUTTON_Justification, BCJ_LEFT, TAG_DONE);
}

static Object *label(const char *s)
{
    return NewObject(LABEL_GetClass(), NULL, LABEL_Text, (ULONG)s, TAG_DONE);
}

static Object *slider(ULONG id, LONG min, LONG max, LONG level, const char *format)
{
    return NewObject(SLIDER_GetClass(), NULL, GA_ID, id, GA_RelVerify, TRUE,
                     SLIDER_Min, min, SLIDER_Max, max, SLIDER_Level, level,
                     SLIDER_Orientation, SLIDER_HORIZONTAL, SLIDER_LevelFormat, (ULONG)format,
                     SLIDER_LevelPlace, PLACETEXT_RIGHT, SLIDER_LevelMaxLen, 4, TAG_DONE);
}

static Object *checkbox(ULONG id, const char *text, ULONG on)
{
    return NewObject(CHECKBOX_GetClass(), NULL, GA_ID, id, GA_RelVerify, TRUE,
                     GA_Text, (ULONG)text, CHECKBOX_Checked, on, TAG_DONE);
}

/* Two meters, left above right. */
static Object *meters(struct row *r)
{
    r->meter_lv = r->meter_rv = 0;
    r->meter_l = NewObject(FUELGAUGE_GetClass(), NULL,
                           FUELGAUGE_Orientation, FUELGAUGE_HORIZONTAL, FUELGAUGE_Min, 0,
                           FUELGAUGE_Max, METER_DB, FUELGAUGE_Level, 0,
                           FUELGAUGE_Percent, FALSE, FUELGAUGE_Ticks, 0, TAG_DONE);
    r->meter_r = NewObject(FUELGAUGE_GetClass(), NULL,
                           FUELGAUGE_Orientation, FUELGAUGE_HORIZONTAL, FUELGAUGE_Min, 0,
                           FUELGAUGE_Max, METER_DB, FUELGAUGE_Level, 0,
                           FUELGAUGE_Percent, FALSE, FUELGAUGE_Ticks, 0, TAG_DONE);
    return NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_VERTICAL,
                     LAYOUT_AddChild, (ULONG)r->meter_l, LAYOUT_AddChild, (ULONG)r->meter_r,
                     TAG_DONE);
}

static void stream_status(struct row *r)
{
    char name[ARI_NAME_LEN] = "", owner[ARI_NAME_LEN] = "";
    ULONG state = 0, under = 0;

    AriGetAttrs(r->id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                ARIA_Owner, (ULONG)owner, ARIA_State, (ULONG)&state,
                ARIA_Underruns, (ULONG)&under, TAG_DONE);
    if (under)
        keep_fmt(r->status, "%s (%s), %s, %lu underruns", (ULONG)(name[0] ? name : owner),
            (ULONG)owner, (ULONG)state_name(state), under);
    else
        keep_fmt(r->status, "%s (%s), %s", (ULONG)(name[0] ? name : owner), (ULONG)owner,
            (ULONG)state_name(state));
}

/* The output's status line; FALSE if it has no controls (failed). */
static BOOL output_status(struct row *r)
{
    char name[ARI_NAME_LEN] = "", reason[64] = "";
    ULONG state = 0, rate = 0, deg = 0, def = 0;

    AriGetAttrs(r->id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                ARIA_BufferLen, sizeof(reason), ARIA_Reason, (ULONG)reason,
                ARIA_State, (ULONG)&state, ARIA_Rate, (ULONG)&rate,
                ARIA_Degraded, (ULONG)&deg, ARIA_Default, (ULONG)&def, TAG_DONE);
    keep_fmt(r->title, "Output %lu: %s%s", r->id, (ULONG)name, (ULONG)(def ? " (default)" : ""));
    if (state == ARIS_FAILED || state == ARIS_REFUSED) {
        keep_fmt(r->status, "%s: %s", (ULONG)state_name(state),
            (ULONG)(reason[0] ? reason : "no reason given"));
        return FALSE;
    }
    if (deg)
        keep_fmt(r->status, "%s, %lu Hz, degraded %lu", (ULONG)state_name(state), rate, deg);
    else
        keep_fmt(r->status, "%s, %lu Hz", (ULONG)state_name(state), rate);
    return TRUE;
}

static void add(Object *group, Object *child, Object *lab, ULONG weight)
{
    SetAttrs(group, LAYOUT_AddChild, (ULONG)child, lab ? CHILD_Label : TAG_IGNORE, (ULONG)lab,
             CHILD_WeightedWidth, weight, TAG_DONE);
}

static struct row *new_row(ULONG id, BOOL output)
{
    struct row *r = &rows[n_rows];

    r->id = id;
    r->output = output;
    r->text = r->gain = r->pan = r->mute = r->release = r->meter_l = r->meter_r = NULL;
    return r;
}

static Object *stream_row(ULONG id)
{
    struct row *r = new_row(id, FALSE);
    ULONG gain = ARI_GAIN_UNITY, mute = 0, n = n_rows;
    LONG pan = 0;
    Object *line;

    AriGetAttrs(id, ARIA_Gain, (ULONG)&gain, ARIA_Mute, (ULONG)&mute, ARIA_Pan, (ULONG)&pan,
                TAG_DONE);
    stream_status(r);
    line = NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_HORIZONTAL,
                     TAG_DONE);
    if (!line)
        return NULL;
    r->text = text_object(r->status);
    r->gain = slider(GID(n, K_GAIN), 0, GAIN_MAX_PC, gain_pc(gain), "%ld%%");
    r->pan = slider(GID(n, K_PAN), -100, 100, pan_pc(pan), "%ld");
    r->mute = checkbox(GID(n, K_MUTE), "Mute", mute);
    add(line, r->text, NULL, 100);
    add(line, r->gain, label("Gain"), 60);
    add(line, r->pan, label("Pan"), 40);
    add(line, r->mute, NULL, 0);
    add(line, meters(r), NULL, 30);
    n_rows++;
    return line;
}

static Object *output_group(ULONG id, const ULONG *sid, const ULONG *sout, ULONG ns)
{
    struct row *r = new_row(id, TRUE);
    ULONG gain = ARI_GAIN_UNITY, mute = 0, state = 0, n = n_rows, i;
    Object *group, *line;
    BOOL running = output_status(r);

    group = NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_VERTICAL,
                      LAYOUT_BevelStyle, BVS_GROUP, LAYOUT_Label, (ULONG)r->title,
                      LAYOUT_SpaceOuter, TRUE, TAG_DONE);
    if (!group)
        return NULL;
    n_rows++;
    if (!running) {
        /* A label sizes to its text; the reason does not change. */
        SetAttrs(group, LAYOUT_AddImage, (ULONG)label(r->status), TAG_DONE);
        return group;
    }
    r->text = text_object(r->status);
    AriGetAttrs(id, ARIA_Gain, (ULONG)&gain, ARIA_Mute, (ULONG)&mute,
                ARIA_State, (ULONG)&state, TAG_DONE);
    line = NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_HORIZONTAL,
                     TAG_DONE);
    r->gain = slider(GID(n, K_GAIN), 0, GAIN_MAX_PC, gain_pc(gain), "%ld%%");
    r->mute = checkbox(GID(n, K_MUTE), "Mute", mute);
    r->release = NewObject(BUTTON_GetClass(), NULL, GA_ID, GID(n, K_RELEASE),
                           GA_RelVerify, TRUE, GA_Text, (ULONG)"Release",
                           BUTTON_PushButton, TRUE, GA_Selected, state == ARIS_RELEASED,
                           TAG_DONE);
    add(line, r->text, NULL, 100);
    add(line, r->gain, label("Master"), 60);
    add(line, r->mute, NULL, 0);
    add(line, r->release, NULL, 0);
    add(line, meters(r), NULL, 30);
    add(group, line, NULL, 100);
    for (i = 0; i < ns && n_rows < MAX_ROWS; i++)
        if (sout[i] == id && (line = stream_row(sid[i])))
            add(group, line, NULL, 100);
    return group;
}

static Object *build(void)
{
    static ULONG sid[MAX_ROWS], sout[MAX_ROWS];
    ULONG ns = 0, id = 0;
    LONG err = 0;
    Object *top, *group;

    n_rows = 0;
    top = NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_VERTICAL,
                    LAYOUT_SpaceOuter, TRUE, LAYOUT_DeferLayout, TRUE, TAG_DONE);
    if (!top)
        return NULL;
    if (!notify) {
        add(top, text_object("The ARI server is not running."), NULL, 100);
        add(top, NewObject(BUTTON_GetClass(), NULL, GA_ID, GID_START, GA_RelVerify, TRUE,
                           GA_Text, (ULONG)"_Start the server", TAG_DONE), NULL, 0);
        return top;
    }
    while (ns < MAX_ROWS && (id = AriNextObject(ARIOT_STREAM, id, &err))) {
        sid[ns] = id;
        sout[ns] = 0;
        AriGetAttrs(id, ARIA_Output, (ULONG)&sout[ns], TAG_DONE);
        ns++;
    }
    id = 0;
    while (n_rows < MAX_ROWS && (id = AriNextObject(ARIOT_OUTPUT, id, &err)))
        if ((group = output_group(id, sid, sout, ns)))
            add(top, group, NULL, 100);
    if (n_rows == MAX_ROWS)
        add(top, text_object("More streams are playing than this window shows."), NULL, 100);
    return top;
}

/* ---- the window ---- */

static void close_window(void)
{
    if (!winobj)
        return;
    if (win) {
        win_left = win->LeftEdge;
        win_top = win->TopEdge;
    }
    DisposeObject(winobj);      /* closes the window too */
    winobj = NULL;
    win = NULL;
    n_rows = 0;
}

static BOOL open_window(void)
{
    Object *top;

    close_window();
    dirty = FALSE;
    top = build();
    if (!top)
        return FALSE;
    winobj = NewObject(WINDOW_GetClass(), NULL,
                       WA_Title, (ULONG)"AriMixer", WA_ScreenTitle, (ULONG)(version + 6),
                       WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
                       WA_SizeGadget, TRUE, WA_Activate, TRUE, WA_NewLookMenus, TRUE,
                       win_left >= 0 ? WA_Left : TAG_IGNORE, win_left,
                       win_top >= 0 ? WA_Top : TAG_IGNORE, win_top,
                       win_left < 0 ? WINDOW_Position : TAG_IGNORE, WPOS_CENTERSCREEN,
                       WINDOW_MenuStrip, (ULONG)menus, WINDOW_Layout, (ULONG)top, TAG_DONE);
    if (!winobj) {
        DisposeObject(top);
        return FALSE;
    }
    win = (struct Window *)DoMethod(winobj, WM_OPEN, NULL);
    if (!win) {
        close_window();
        return FALSE;
    }
    return TRUE;
}

/* Sets a gadget in the open window and redraws it: inside a layout, the
 * slider and checkbox classes leave their redrawing to the caller even
 * when SetGadgetAttrs returns 0. */
static void set_gadget(Object *o, ULONG tag, ULONG value)
{
    if (o && win) {
        SetGadgetAttrs((struct Gadget *)o, win, NULL, tag, value, TAG_DONE);
        RefreshGList((struct Gadget *)o, win, NULL, 1);
    }
}

static struct row *find_row(ULONG id)
{
    ULONG i;

    for (i = 0; i < n_rows; i++)
        if (rows[i].id == id)
            return &rows[i];
    return NULL;
}

/* An object's controls follow the server's values. */
static void refresh(struct row *r)
{
    ULONG gain = ARI_GAIN_UNITY, mute = 0, state = 0;
    LONG pan = 0;

    AriGetAttrs(r->id, ARIA_Gain, (ULONG)&gain, ARIA_Mute, (ULONG)&mute, ARIA_Pan, (ULONG)&pan,
                ARIA_State, (ULONG)&state, TAG_DONE);
    if (r->output) {
        if (output_status(r) != (r->gain != NULL)) {
            dirty = TRUE;       /* failed, or back: its controls change */
            return;
        }
        set_gadget(r->release, GA_Selected, state == ARIS_RELEASED);
    } else {
        stream_status(r);
        set_gadget(r->pan, SLIDER_Level, (ULONG)pan_pc(pan));
    }
    set_gadget(r->text, GA_Text, (ULONG)r->status);
    set_gadget(r->gain, SLIDER_Level, gain_pc(gain));
    set_gadget(r->mute, GA_Selected, mute);
}

static void read_meters(void)
{
    ULONG i;

    for (i = 0; i < n_rows; i++) {
        struct row *r = &rows[i];
        ULONG pl = 0, pr = 0, l, rt;

        if (!r->meter_l)
            continue;
        AriGetAttrs(r->id, ARIA_PeakLeft, (ULONG)&pl, ARIA_PeakRight, (ULONG)&pr, TAG_DONE);
        l = meter_level(pl);
        rt = meter_level(pr);
        if (l != r->meter_lv)
            set_gadget(r->meter_l, FUELGAUGE_Level, r->meter_lv = l);
        if (rt != r->meter_rv)
            set_gadget(r->meter_r, FUELGAUGE_Level, r->meter_rv = rt);
    }
}

/* ---- the server ---- */

static void disconnect(void)
{
    struct Message *m;

    if (notify)
        AriRemNotify(notify);
    notify = NULL;
    while ((m = GetMsg(notify_port)))
        ReplyMsg(m);
}

/* Watch the server if it is running; TRUE if now connected. */
static BOOL connect(void)
{
    LONG err = 0;

    if (!notify)
        notify = AriAddNotify(ARIN_Port, (ULONG)notify_port, ARIN_Error, (ULONG)&err, TAG_DONE);
    return notify != NULL;
}

static void notified(void)
{
    struct AriNotifyMessage *m;
    BOOL quit = FALSE;

    while ((m = (struct AriNotifyMessage *)GetMsg(notify_port))) {
        ULONG ev = m->anm_Events, id = m->anm_ID;

        ReplyMsg(&m->anm_Message);
        if (ev & ARINF_QUIT)
            quit = TRUE;
        else if (ev & (ARINF_ADDED | ARINF_REMOVED))
            dirty = TRUE;
        else if (win && !dirty) {
            struct row *r = find_row(id);
            ULONG i;

            if (r)
                refresh(r);
            else if (id)
                dirty = TRUE;
            else                /* changes to several objects, merged */
                for (i = 0; i < n_rows && !dirty; i++)
                    refresh(&rows[i]);
        }
    }
    if (quit) {
        disconnect();
        dirty = TRUE;
    }
}

/* The release hotkey: Paula, else the default output, released or back. */
static void toggle_release(void)
{
    ULONG id = 0, pick = 0, def = 0, state = 0;
    LONG err = 0;
    char name[ARI_NAME_LEN];

    while ((id = AriNextObject(ARIOT_OUTPUT, id, &err))) {
        name[0] = 0;
        def = 0;
        AriGetAttrs(id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                    ARIA_Default, (ULONG)&def, TAG_DONE);
        if (ari_prefs_same_name(name, "paula")) {
            pick = id;
            break;
        }
        if (def && !pick)
            pick = id;
    }
    if (!pick)
        return;
    AriGetAttrs(pick, ARIA_State, (ULONG)&state, TAG_DONE);
    AriSetAttrs(pick, ARIA_Release, state != ARIS_RELEASED, TAG_DONE);
}

static void keep(BOOL envarc)
{
    static ULONG ids[MAX_ROWS];
    char msg[KEEP_MSG_LEN];
    ULONG n = 0, id = 0;
    LONG err = 0;

    while (n < MAX_ROWS && (id = AriNextObject(ARIOT_STREAM, id, &err)))
        ids[n++] = id;
    if (err)
        tell((const char *)AriErrorText(err));
    else if (!keep_streams(ids, n, envarc, msg))
        tell(msg);
}

/* ---- input ---- */

static void gadget_up(ULONG gid)
{
    struct row *r;
    ULONG v = 0;
    LONG err;

    if (gid == GID_START) {
        err = AriStartServer();
        if (err)
            tell((const char *)AriErrorText(err));
        else if (connect())
            dirty = TRUE;
        return;
    }
    if ((gid >> 3) >= n_rows)
        return;
    r = &rows[gid >> 3];
    switch (gid & 7) {
    case K_GAIN:
        GetAttr(SLIDER_Level, r->gain, &v);
        err = AriSetAttrs(r->id, ARIA_Gain, (v * 4096 + 50) / 100, TAG_DONE);
        break;
    case K_PAN: {
        LONG pan = 0;

        GetAttr(SLIDER_Level, r->pan, (ULONG *)&pan);
        err = AriSetAttrs(r->id, ARIA_Pan, (ULONG)(pan * 4096 / 100), TAG_DONE);
        break;
    }
    case K_MUTE:
        GetAttr(GA_Selected, r->mute, &v);
        err = AriSetAttrs(r->id, ARIA_Mute, v != 0, TAG_DONE);
        break;
    case K_RELEASE:
        GetAttr(GA_Selected, r->release, &v);
        err = AriSetAttrs(r->id, ARIA_Release, v != 0, TAG_DONE);
        break;
    default:
        return;
    }
    if (err && err != ARIERR_NOOBJECT)
        tell((const char *)AriErrorText(err));
}

/* Handles the window's input; FALSE to quit. Hiding closes the window. */
static BOOL window_input(void)
{
    ULONG result;
    UWORD code;
    BOOL hide = FALSE, quit = FALSE;

    while (winobj && (result = DoMethod(winobj, WM_HANDLEINPUT, (ULONG)&code)) != WMHI_LASTMSG) {
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            hide = TRUE;
            break;
        case WMHI_GADGETUP:
            gadget_up(result & WMHI_GADGETMASK);
            break;
        case WMHI_MENUPICK:
            while (code != MENUNULL) {
                struct MenuItem *item = ItemAddress(menus, code);

                if (!item)
                    break;
                switch ((ULONG)GTMENUITEM_USERDATA(item)) {
                case M_ABOUT:
                    tell("AriMixer " ARI_VERSION_STRING "\n"
                         "The mixer for ARI, the audio server.\nLicensed under MPL-2.0.");
                    break;
                case M_HIDE: hide = TRUE; break;
                case M_QUIT: quit = TRUE; break;
                case M_USE:  keep(FALSE); break;
                case M_SAVE: keep(TRUE); break;
                }
                code = item->NextSelect;
            }
            break;
        }
    }
    if (hide || quit)
        close_window();
    return !quit;
}

/* Commodity messages; FALSE to quit. */
static BOOL cx_input(void)
{
    CxMsg *m;
    BOOL run = TRUE;

    while ((m = (CxMsg *)GetMsg(cx_port))) {
        ULONG id = CxMsgID(m), type = CxMsgType(m);

        ReplyMsg((struct Message *)m);
        if (type == CXM_IEVENT) {
            if (id == HK_POP && !win)
                open_window();
            else if (id == HK_RELEASE && notify)
                toggle_release();
        } else if (type == CXM_COMMAND) {
            switch (id) {
            case CXCMD_DISABLE:   ActivateCxObj(broker, FALSE); break;
            case CXCMD_ENABLE:    ActivateCxObj(broker, TRUE); break;
            case CXCMD_APPEAR:
            case CXCMD_UNIQUE:    if (!win) open_window(); break;
            case CXCMD_DISAPPEAR: close_window(); break;
            case CXCMD_KILL:      run = FALSE; break;
            }
        }
    }
    return run;
}

static void start_timer(ULONG micros)
{
    timer->tr_node.io_Command = TR_ADDREQUEST;
    timer->tr_time.tv_secs = micros / 1000000;
    timer->tr_time.tv_micro = micros % 1000000;
    SendIO(&timer->tr_node);
    timer_out = TRUE;
}

/* ---- setup ---- */

/* OS 3.2's window.class starts a helper process when it is first loaded,
 * and waits for it while ramlib runs its initialisation; the helper opens
 * workbench.library, which needs ramlib too. Before LoadWB that library is
 * not in memory yet, and the three wait for each other: so it is opened
 * here first (it may be missing on 3.5/3.9 setups that do not need it). */
static BOOL open_classes(void)
{
    ULONG i;

    WorkbenchBase = OpenLibrary((STRPTR)"workbench.library", 39);
    for (i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
        *classes[i] = OpenLibrary((STRPTR)class_names[i], CLASS_VERSION);
        if (!*classes[i]) {
            char msg[128];

            keep_fmt(msg, "%s %ld or later is missing.\nAriMixer needs ReAction: OS 3.2, or 3.5/3.9.",
                (ULONG)class_names[i], (LONG)CLASS_VERSION);
            tell(msg);
            return FALSE;
        }
    }
    return TRUE;
}

static CxObj *hotkey(const char *desc, LONG id)
{
    CxObj *filter = HotKey((STRPTR)desc, cx_port, id);

    if (filter && CxObjError(filter)) {
        DeleteCxObjAll(filter);
        filter = NULL;
    }
    if (!filter) {
        char msg[96];

        keep_fmt(msg, "\"%.60s\" is not a hotkey.", (ULONG)desc);
        tell(msg);
    }
    return filter;
}

static BOOL make_broker(char **tt)
{
    struct NewBroker nb = { NB_VERSION, (STRPTR)"AriMixer", (STRPTR)"AriMixer",
                            (STRPTR)"The mixer for the ARI audio server",
                            NBU_UNIQUE | NBU_NOTIFY, COF_SHOW_HIDE, 0, NULL, 0 };
    const char *pop = (const char *)ArgString((CONST_STRPTR *)tt, (STRPTR)"CX_POPKEY",
                                              (STRPTR)"ctrl alt m");
    const char *rel = (const char *)ArgString((CONST_STRPTR *)tt, (STRPTR)"RELEASEKEY", NULL);
    CxObj *k;
    LONG err = 0;

    nb.nb_Pri = (BYTE)ArgInt((CONST_STRPTR *)tt, (STRPTR)"CX_PRIORITY", 0);
    nb.nb_Port = cx_port;
    broker = CxBroker(&nb, &err);
    if (!broker)
        return FALSE;           /* already running: that one is shown */
    if ((k = hotkey(pop, HK_POP)))
        AttachCxObj(broker, k);
    if (rel && rel[0] && (k = hotkey(rel, HK_RELEASE)))
        AttachCxObj(broker, k);
    ActivateCxObj(broker, TRUE);
    return TRUE;
}

/* A tool type's yes or no, as the prefs files read it (YES, ON, 1; NO,
 * OFF, 0), blanks after it ignored; anything else is yes unless it
 * starts with N, as AriMixer read it before (CX_POPUP=N). */
static BOOL yes(const char *v)
{
    char word[8];
    uint32_t b;
    unsigned n = 0;

    while (v[n] && v[n] != ' ' && v[n] != '\t' && n < sizeof(word) - 1) {
        word[n] = v[n];
        n++;
    }
    word[n] = 0;
    if (ari_prefs_parse_bool(word, &b))
        return b;
    return v[0] != 'N' && v[0] != 'n';
}

int main(int argc, char **argv)
{
    char **tt = NULL;
    int rc = RETURN_FAIL;
    BOOL run = TRUE;

    from_wb = argc == 0;
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 39);
    GadToolsBase = OpenLibrary((STRPTR)"gadtools.library", 39);
    CxBase = OpenLibrary((STRPTR)"commodities.library", 37);
    IconBase = OpenLibrary((STRPTR)"icon.library", 37);
    if (!IntuitionBase || !GadToolsBase || !CxBase || !IconBase) {
        if (!from_wb)
            PutStr((STRPTR)"AriMixer: needs OS 3.0 or later\n");
        goto done;
    }
    if (!open_classes())
        goto done;
    AriBase = OpenLibrary((STRPTR)ARINAME, ARI_VERSION);
    if (!AriBase) {
        tell("ari.library 2 or later is missing: install ARI.");
        goto done;
    }
    tt = (char **)ArgArrayInit(argc, (CONST_STRPTR *)(from_wb ? (char **)_WBenchMsg : argv));
    notify_port = CreateMsgPort();
    timer_port = CreateMsgPort();
    cx_port = CreateMsgPort();
    timer = timer_port ? CreateIORequest(timer_port, sizeof(*timer)) : NULL;
    if (!notify_port || !cx_port || !timer ||
        OpenDevice((STRPTR)TIMERNAME, UNIT_VBLANK, &timer->tr_node, 0)) {
        tell("out of memory");
        if (timer)
            timer->tr_node.io_Device = NULL;
        goto done;
    }
    if (!make_broker(tt)) {
        rc = RETURN_OK;
        goto done;
    }
    screen = LockPubScreen(NULL);
    visual = screen ? GetVisualInfo(screen, TAG_DONE) : NULL;
    menus = visual ? CreateMenus((struct NewMenu *)menu_spec, TAG_DONE) : NULL;
    if (!menus || !LayoutMenus(menus, visual, GTMN_NewLookMenus, TRUE, TAG_DONE)) {
        tell("cannot make the menus");
        goto done;
    }
    connect();
    if (yes((const char *)ArgString((CONST_STRPTR *)tt, (STRPTR)"CX_POPUP", (STRPTR)"YES")) &&
        !open_window())
        tell("cannot open the window");
    start_timer(100000);

    while (run) {
        ULONG wsig = 0, sigs;

        if (winobj)
            GetAttr(WINDOW_SigMask, winobj, &wsig);
        sigs = Wait(wsig | (1UL << notify_port->mp_SigBit) | (1UL << timer_port->mp_SigBit) |
                    (1UL << cx_port->mp_SigBit) | SIGBREAKF_CTRL_C);
        if (sigs & SIGBREAKF_CTRL_C)
            run = FALSE;
        if (sigs & (1UL << notify_port->mp_SigBit))
            notified();
        if (sigs & wsig)
            run &= window_input();
        if (sigs & (1UL << cx_port->mp_SigBit))
            run &= cx_input();
        if (timer_out && CheckIO(&timer->tr_node)) {
            WaitIO(&timer->tr_node);
            timer_out = FALSE;
            /* Without the server: look for it once a second. */
            if (!notify && connect())
                dirty = TRUE;
            if (win && notify && !dirty)
                read_meters();
            start_timer(notify ? 100000 : 1000000);
        }
        if (run && dirty && win)
            open_window();
    }
    rc = RETURN_OK;

done:
    close_window();
    if (notify_port) {
        disconnect();
        DeleteMsgPort(notify_port);
    }
    if (broker)
        DeleteCxObjAll(broker);
    if (cx_port) {
        struct Message *m;

        while ((m = GetMsg(cx_port)))
            ReplyMsg(m);
        DeleteMsgPort(cx_port);
    }
    if (timer) {
        if (timer_out) {
            AbortIO(&timer->tr_node);
            WaitIO(&timer->tr_node);
        }
        if (timer->tr_node.io_Device)
            CloseDevice(&timer->tr_node);
        DeleteIORequest(timer);
    }
    if (timer_port)
        DeleteMsgPort(timer_port);
    if (menus)
        FreeMenus(menus);
    if (visual)
        FreeVisualInfo(visual);
    if (screen)
        UnlockPubScreen(NULL, screen);
    if (tt)
        ArgArrayDone();
    if (AriBase)
        CloseLibrary(AriBase);
    {
        ULONG i;

        for (i = sizeof(classes) / sizeof(classes[0]); i-- > 0;)
            if (*classes[i])
                CloseLibrary(*classes[i]);
    }
    if (WorkbenchBase)
        CloseLibrary(WorkbenchBase);
    if (IconBase)
        CloseLibrary(IconBase);
    if (CxBase)
        CloseLibrary(CxBase);
    if (GadToolsBase)
        CloseLibrary(GadToolsBase);
    if (IntuitionBase)
        CloseLibrary((struct Library *)IntuitionBase);
    return rc;
}
