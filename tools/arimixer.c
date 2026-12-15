/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * AriMixer CX_PRIORITY/K/N,CX_POPKEY/K,CX_POPUP/K,RELEASEKEY/K
 *
 * The ARI mixer window, a commodity (docs/arimixer-design.md, with its
 * "As built" section). An output selector across the top, the selected
 * output's master gain, mute and Release under it, a channel strip for
 * each of that output's streams (name, owner, state, gain beside two
 * meters, pan, mute), a scroller for the strips that do not fit, and a
 * status line. Without a server, a Start button. Everything it does goes
 * through ari.library, as any client's would.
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
#include <gadgets/chooser.h>
#include <gadgets/fuelgauge.h>
#include <gadgets/layout.h>
#include <gadgets/scroller.h>
#include <gadgets/slider.h>
#include <gadgets/space.h>
#include <graphics/text.h>
#include <images/bevel.h>
#include <images/label.h>
#include <intuition/classes.h>
#include <intuition/classusr.h>
#include <intuition/gadgetclass.h>
#include <intuition/icclass.h>
#include <intuition/intuition.h>
#include <libraries/amigaguide.h>
#include <libraries/commodities.h>
#include <libraries/gadtools.h>
#include <libraries/keymap.h>
#include <workbench/startup.h>
#include <clib/alib_protos.h>
#include <proto/amigaguide.h>
#include <proto/ari.h>
#include <proto/button.h>
#include <proto/checkbox.h>
#include <proto/chooser.h>
#include <proto/commodities.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/fuelgauge.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <proto/keymap.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/scroller.h>
#include <proto/slider.h>
#include <proto/space.h>
#include <proto/window.h>

#include <ari/core/prefs.h>
#include <ari/core/version.h>

#include "keep.h"
#include "meter.h"

static const char version[] __attribute__((used)) =
    "$VER: AriMixer " ARI_VERSION_STRING " (" ARI_BUILD_DATE ")";

#define CLASS_VERSION 44        /* ReAction as in OS 3.5 */
#define MAX_OUTPUTS   16
#define MAX_STREAMS   64        /* on the selected output */
#define MAX_STRIPS    20        /* strip objects: as many as fit the window */
#define GAIN_MAX_PC   200       /* the sliders' range; AriCtl reaches 800% */
#define NAME_CHARS    12        /* a strip's width in characters */
#define STRIP_SPACE   2         /* a strip's spacing inside its bevel */
#define GROUP_EDGES   12        /* what a group's bevel adds to its inside's width (3.2) */
#define STRIP_GAP     8         /* what LAYOUT_InnerSpacing 4 puts between strips (3.2) */
#define ROOT_SPACE    4         /* the window layout's spacing inside the borders */
#define NOTE_TICKS    30        /* a status message is held this long (100 ms ticks) */
#define HOLD_TICKS    3         /* a dragged slider ignores the server this long (100 ms ticks) */
#define STACK_SIZE    32768     /* the tool's own stack: ReAction's layout needs more than 4 KB */
#define METER_WIDTH   8         /* a meter's width (its height on 3.5/3.9): a 6 px fill in its bevel */

/* Gadget IDs: the window's own, then the strips' (the strip index and
 * what it is). */
enum { G_CHOOSER = 1, G_DISPLAY, G_RELEASE, G_MASTER, G_MASTER_VAL, G_MASTER_MUTE, G_SCROLLER,
       G_START, G_STATUS, G_AREA_TEXT };
enum { K_NAME, K_GAIN, K_GAINVAL, K_PAN, K_PANVAL, K_MUTE, K_METER_L, K_METER_R, K_OWNER,
       K_STATE };
#define STRIP_KINDS 10
#define SGID(s, k)    (64 + ((s) << 4) + (k))
#define SGID_STRIP(g) (((g) - 64) >> 4)
#define SGID_KIND(g)  (((g) - 64) & 15)

enum { M_ABOUT = 1, M_HIDE, M_QUIT, M_USE, M_SAVE, M_MUTE, M_RESET, M_MOVE };
#define MENU_STREAM 2
enum { HK_POP = 1, HK_RELEASE };

/* Raw key codes. */
#define RK_UP 0x4c
#define RK_DOWN 0x4d
#define RK_RIGHT 0x4e
#define RK_LEFT 0x4f
#define RK_SPACE 0x40
#define RK_BACKSPACE 0x41
#define RK_HELP 0x5f
#define RK_WHEEL_UP 0x7a
#define RK_WHEEL_DOWN 0x7b
#define RK_WHEEL_LEFT 0x7c
#define RK_WHEEL_RIGHT 0x7d

struct Library *AriBase, *CxBase, *IconBase, *GadToolsBase, *WorkbenchBase, *AmigaGuideBase,
    *KeymapBase;
struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
extern struct WBStartup *_WBenchMsg;

/* The classes, made through their libraries' GetClass functions. */
struct Library *WindowBase, *LayoutBase, *ButtonBase, *SliderBase, *CheckBoxBase,
    *FuelGaugeBase, *LabelBase, *ChooserBase, *ScrollerBase, *SpaceBase;
static struct Library **const classes[10] = {
    &WindowBase, &LayoutBase, &ButtonBase, &SliderBase, &CheckBoxBase, &FuelGaugeBase,
    &LabelBase, &ChooserBase, &ScrollerBase, &SpaceBase,
};
static const char *const class_names[10] = {
    "window.class", "gadgets/layout.gadget", "gadgets/button.gadget",
    "gadgets/slider.gadget", "gadgets/checkbox.gadget", "gadgets/fuelgauge.gadget",
    "images/label.image", "gadgets/chooser.gadget", "gadgets/scroller.gadget",
    "gadgets/space.gadget",
};

struct output {
    ULONG id, state;
    struct Node *node;          /* its chooser label */
    char label[48];             /* "1: paula (default)", "(failed)" */
    char shown[48];             /* what the chooser's node shows */
};

/* A strip object and the stream it shows. */
struct strip {
    ULONG id;                   /* 0: none */
    Object *group, *name, *owner, *state_text, *gain, *gain_val, *pan, *pan_val, *mute,
        *meter_l, *meter_r;
    ULONG meter_lv, meter_rv;
    LONG gain_pc, pan_pc;       /* as shown */
    ULONG muted, state;
    UBYTE hold_gain, hold_pan;  /* ticks the server's value is ignored after a drag */
    BOOL blank;                 /* no stream: empty and ghosted */
    BOOL current;               /* shown as the current strip */
    BOOL send_gain, send_pan;   /* a dragged level waits for the next tick */
    char name_text[NAME_CHARS + 1], owner_text[NAME_CHARS + 1], state_name[12];
    char gain_text[8], pan_text[8];
    char hint[ARI_NAME_LEN * 2 + 64], gain_hint[32], pan_hint[32];
};

static struct output outputs[MAX_OUTPUTS];
static ULONG n_outputs, sel;    /* the selected output's index */
static ULONG n_labels;          /* outputs the open window's chooser and menu name */
static ULONG streams[MAX_STREAMS];
static ULONG n_streams, first;  /* the selected output's streams; the first shown */
static struct strip strips[MAX_STRIPS];
static ULONG n_strips;          /* strip objects in the window */
static LONG cur = -1;           /* the current strip, an index into streams */

static Object *winobj, *root, *chooser, *display, *release, *master, *master_val, *master_mute,
    *area, *strips_slot, *area_child, *strips_space, *text_box, *area_label, *scroller, *status,
    *start;
static struct Window *win;
static struct Menu *menus;
static APTR visual;
static struct Screen *screen;
static struct DrawInfo *dri;
static struct TextFont *font;   /* the screen's, or Topaz 8 if that is too big */
static struct TextFont *topaz;
static struct TextAttr topaz_attr = { (STRPTR)"topaz.font", 8, 0, 0 };
static struct TextAttr *text_attr;      /* NULL: the screen font */
static WORD win_left = -1, win_top = -1, win_width, win_height;
static WORD zoom[4];
static BOOL dirty;              /* rebuild the window */
static BOOL server_gone;        /* a call found no server: back to the Start state */
static BOOL gauge_vertical;     /* fuelgauge.gadget 47: vertical meters */
static enum { A_STRIPS, A_TEXT } area_kind;
static ULONG area_count;        /* strips in the area, or 0 with a text */
static ULONG area_fit;          /* how many the window held when they were made */
static BOOL trimmed;            /* the window was built again with the measured pitch */
static ULONG master_pc;
static UBYTE hold_master;
static BOOL send_master;

static struct List labels;      /* the chooser's */
static char display_text[ARI_NAME_LEN + 48], master_text[8], status_text[128];
static char area_text[256], out_hint[ARI_NAME_LEN + 48];
static char status_note[128];   /* a message for the status line, held for note_ticks */
static UBYTE note_ticks;
static char about_text[200];

static struct MsgPort *notify_port;
static APTR notify;             /* NULL while the server is not running */

static struct MsgPort *timer_port;
static struct timerequest *timer;
static BOOL timer_out;

static struct MsgPort *cx_port;
static CxObj *broker;
static const char *popkey;

static APTR guide;              /* amigaguide, while open */

static BOOL from_wb;

/* Bubble help: one entry per gadget ID; a strip's point at its buffers. */
static struct HintInfo hints[12 + MAX_STRIPS * STRIP_KINDS];

static struct NewMenu menu_spec[16 + MAX_OUTPUTS];

/* ---- messages ---- */

/* A message for the user: in a requester from Workbench or with the
 * window open, else on the Shell. */
static void tell(const char *text)
{
    if (from_wb || win) {
        struct EasyStruct es = { sizeof(struct EasyStruct), 0, (UBYTE *)"AriMixer",
                                 (UBYTE *)"%s", (UBYTE *)"Continue" };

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

/* A pan, ARI_PAN_LEFT..ARI_PAN_RIGHT, as -100..100, rounded. */
static LONG pan_pc(LONG pan)
{
    return pan >= 0 ? (pan * 100 + 2048) / 4096 : -((-pan * 100 + 2048) / 4096);
}

static ULONG gain_pc(ULONG q12)
{
    return (q12 * 100 + 2048) / 4096;
}

static ULONG pc_gain(ULONG pc)
{
    return (pc * 4096 + 50) / 100;
}

static void pan_name(LONG pc, char *out)
{
    if (pc == 0)
        keep_fmt(out, "C");
    else
        keep_fmt(out, "%s%ld", (ULONG)(pc < 0 ? "L" : "R"), pc < 0 ? -pc : pc);
}

static void pan_words(LONG pc, char *out)
{
    if (pc == 0)
        keep_fmt(out, "centre");
    else
        keep_fmt(out, "%ld%% %s", pc < 0 ? -pc : pc, (ULONG)(pc < 0 ? "left" : "right"));
}

/* Copies s into out, cut at the last whole character that fits width. */
static void fit_text(const char *s, char *out, ULONG max_chars, ULONG width)
{
    struct TextExtent te;
    ULONG n = 0, len = 0;

    while (s[len])
        len++;
    if (font && screen) {
        struct RastPort rp;

        InitRastPort(&rp);
        SetFont(&rp, font);
        n = TextFit(&rp, (STRPTR)s, len, &te, NULL, 1, width, 32767);
    } else {
        n = len;
    }
    if (n > max_chars)
        n = max_chars;
    if (n > len)
        n = len;
    CopyMem((APTR)s, out, n);
    out[n] = 0;
}

/* ---- the objects ---- */

static Object *label(const char *s)
{
    return NewObject(LABEL_GetClass(), NULL, LABEL_Text, (ULONG)s,
                     text_attr ? IA_Font : TAG_IGNORE, (ULONG)text_attr, TAG_DONE);
}

/* Text that is not a gadget to the user: a read-only button without a bevel. */
static Object *text_object(ULONG id, const char *s, ULONG justify)
{
    return NewObject(BUTTON_GetClass(), NULL, GA_ID, id, GA_ReadOnly, TRUE, GA_Text, (ULONG)s,
                     BUTTON_BevelStyle, BVS_NONE, BUTTON_Justification, justify,
                     text_attr ? GA_TextAttr : TAG_IGNORE, (ULONG)text_attr, TAG_DONE);
}

static Object *button(ULONG id, const char *s)
{
    return NewObject(BUTTON_GetClass(), NULL, GA_ID, id, GA_RelVerify, TRUE, GA_Text, (ULONG)s,
                     text_attr ? GA_TextAttr : TAG_IGNORE, (ULONG)text_attr, TAG_DONE);
}

static Object *slider(ULONG id, LONG min, LONG max, LONG level, ULONG orient, ULONG ticks)
{
    return NewObject(SLIDER_GetClass(), NULL, GA_ID, id, GA_RelVerify, TRUE,
                     ICA_TARGET, ICTARGET_IDCMP,
                     SLIDER_Min, min, SLIDER_Max, max, SLIDER_Level, level,
                     SLIDER_Orientation, orient, SLIDER_Invert, orient == SLIDER_VERTICAL,
                     SLIDER_Ticks, ticks, SLIDER_ShortTicks, TRUE, TAG_DONE);
}

static Object *checkbox(ULONG id, const char *text, ULONG on)
{
    return NewObject(CHECKBOX_GetClass(), NULL, GA_ID, id, GA_RelVerify, TRUE,
                     text ? GA_Text : TAG_IGNORE, (ULONG)text, CHECKBOX_Checked, on,
                     text_attr ? GA_TextAttr : TAG_IGNORE, (ULONG)text_attr, TAG_DONE);
}

/* The meter class: fuelgauge.gadget, whose minimum width is 48 (six
 * characters, for its percentage figure) in either orientation, narrowed
 * to METER_WIDTH; only GM_DOMAIN is overridden (docs/arimixer-design.md,
 * "As built"). */
static Class *meter_class;

static ULONG meter_dispatch(register Class *cl __asm("a0"),
                                     register Object *o __asm("a2"),
                                     register Msg msg __asm("a1"))
{
    ULONG r = DoSuperMethodA(cl, o, msg);

    if (msg->MethodID == GM_DOMAIN) {
        struct gpDomain *gpd = (struct gpDomain *)msg;

        if (gpd->gpd_Which != GDOMAIN_MAXIMUM) {
            if (gauge_vertical) {
                if (gpd->gpd_Domain.Width > METER_WIDTH)
                    gpd->gpd_Domain.Width = METER_WIDTH;
            } else if (gpd->gpd_Domain.Height > METER_WIDTH) {
                gpd->gpd_Domain.Height = METER_WIDTH;
            }
        }
    }
    return r;
}

static Object *gauge(ULONG id)
{
    return NewObject(meter_class, NULL, GA_ID, id, FUELGAUGE_Orientation,
                     gauge_vertical ? FUELGAUGE_VERTICAL : FUELGAUGE_HORIZONTAL,
                     FUELGAUGE_Min, 0, FUELGAUGE_Max, METER_STEPS, FUELGAUGE_Level, 0,
                     FUELGAUGE_Percent, FALSE, FUELGAUGE_Ticks, 0, TAG_DONE);
}

static Object *vbox(ULONG spacing)
{
    return NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_VERTICAL,
                     LAYOUT_InnerSpacing, spacing, LAYOUT_BevelStyle, BVS_NONE, TAG_DONE);
}

static Object *hbox(ULONG spacing)
{
    return NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_HORIZONTAL,
                     LAYOUT_InnerSpacing, spacing, LAYOUT_BevelStyle, BVS_NONE, TAG_DONE);
}

/* Adds child to group, fixed in the group's direction if weight is 0. */
static void add(Object *group, Object *child, ULONG weight)
{
    ULONG orient = LAYOUT_HORIZONTAL;

    GetAttr(LAYOUT_Orientation, group, &orient);
    SetAttrs(group, LAYOUT_AddChild, (ULONG)child,
             orient == LAYOUT_HORIZONTAL ? CHILD_WeightedWidth : CHILD_WeightedHeight, weight,
             TAG_DONE);
}

static void add_fixed_width(Object *group, Object *child, ULONG width)
{
    SetAttrs(group, LAYOUT_AddChild, (ULONG)child, CHILD_WeightedWidth, 0,
             CHILD_MinWidth, width, TAG_DONE);
}

/* Exactly this wide: the gauges, whose own minimum is for their text. */
static void add_exact_width(Object *group, Object *child, ULONG width)
{
    SetAttrs(group, LAYOUT_AddChild, (ULONG)child, CHILD_WeightedWidth, 0,
             CHILD_MinWidth, width, CHILD_MaxWidth, width, TAG_DONE);
}

/* Sets a gadget in the open window and redraws it: inside a layout, the
 * slider and checkbox classes leave their redrawing to the caller even
 * when SetGadgetAttrs returns 0. */
static void set_gadget(Object *o, ULONG tag, ULONG value)
{
    if (!o)
        return;
    if (win) {
        SetGadgetAttrs((struct Gadget *)o, win, NULL, tag, value, TAG_DONE);
        RefreshGList((struct Gadget *)o, win, NULL, 1);
    } else {
        SetAttrs(o, tag, value, TAG_DONE);
    }
}

static void set_gadget2(Object *o, ULONG tag, ULONG value, ULONG tag2, ULONG value2)
{
    if (!o)
        return;
    if (win) {
        SetGadgetAttrs((struct Gadget *)o, win, NULL, tag, value, tag2, value2, TAG_DONE);
        RefreshGList((struct Gadget *)o, win, NULL, 1);
    } else {
        SetAttrs(o, tag, value, tag2, value2, TAG_DONE);
    }
}

/* ---- the server's objects ---- */

static void scan_outputs(void)
{
    ULONG id = 0;
    LONG err = 0;

    n_outputs = 0;
    while (n_outputs < MAX_OUTPUTS && (id = AriNextObject(ARIOT_OUTPUT, id, &err))) {
        struct output *o = &outputs[n_outputs];
        char name[ARI_NAME_LEN] = "";
        ULONG def = 0;

        o->id = id;
        o->state = 0;
        AriGetAttrs(id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                    ARIA_State, (ULONG)&o->state, ARIA_Default, (ULONG)&def, TAG_DONE);
        keep_fmt(o->label, "%lu: %.31s%s%s", id, (ULONG)name, (ULONG)(def ? " (default)" : ""),
            (ULONG)(o->state == ARIS_FAILED ? " (failed)" :
                    o->state == ARIS_REFUSED ? " (refused)" : ""));
        if (def && sel >= n_outputs && n_outputs < MAX_OUTPUTS)
            sel = n_outputs;
        n_outputs++;
    }
    if (sel >= n_outputs)
        sel = 0;
    if (err == ARIERR_NOSERVER)
        server_gone = TRUE;     /* it went without ARINF_QUIT (design, 3.7) */
}

/* The selected output's streams, in the server's order. */
static void scan_streams(void)
{
    ULONG id = 0, out = n_outputs ? outputs[sel].id : 0;
    LONG err = 0;

    n_streams = 0;
    while (n_streams < MAX_STREAMS && (id = AriNextObject(ARIOT_STREAM, id, &err))) {
        ULONG sout = 0;

        AriGetAttrs(id, ARIA_Output, (ULONG)&sout, TAG_DONE);
        if (sout == out)
            streams[n_streams++] = id;
    }
}

static LONG stream_index(ULONG id)
{
    ULONG i;

    for (i = 0; i < n_streams; i++)
        if (streams[i] == id)
            return (LONG)i;
    return -1;
}

static LONG output_index(ULONG id)
{
    ULONG i;

    for (i = 0; i < n_outputs; i++)
        if (outputs[i].id == id)
            return (LONG)i;
    return -1;
}

/* ---- the strips ---- */

static ULONG strip_pitch(void)
{
    return NAME_CHARS * font->tf_XSize + STRIP_GAP;
}

/* A strip group's CHILD_MinWidth, its whole width: 12 characters at
 * Topaz 8. Its contents need less (the pan row, 73 px, plus the bevel). */
static ULONG strip_min_width(void)
{
    return NAME_CHARS * font->tf_XSize;
}

/* The width inside a strip for text: the group less its bevel
 * (GROUP_EDGES, measured on 3.2) and the text button's own edges. */
static ULONG strip_text_width(void)
{
    return strip_min_width() - GROUP_EDGES - 4;
}

/* How many strips the window holds: the strips box's width, a pitch each.
 * Until a strip has been laid out the pitch and the box are estimated
 * (the window less its borders and the layout's outer spacing); after,
 * they are measured, since the classes' own minimum sizes have a say. */
static ULONG pitch_seen;        /* a laid-out strip's width and the spacing, or 0 */

static ULONG strips_fit(void)
{
    ULONG pitch = pitch_seen ? pitch_seen : strip_pitch(), n;
    ULONG width = (win ? win->Width - win->BorderLeft - win->BorderRight : win_width - 8) -
                  2 * ROOT_SPACE;

    n = (width + STRIP_GAP) / pitch;
    return n < 1 ? 1 : n > MAX_STRIPS ? MAX_STRIPS : n;
}

/* After a layout: the real pitch; TRUE if fewer strips fit than there are. */
static BOOL measure_strips(void)
{
    if (!win || !n_strips || !strips[0].group)
        return FALSE;
    if (n_strips > 1 && strips[1].group)
        pitch_seen = ((struct Gadget *)strips[1].group)->LeftEdge -
                     ((struct Gadget *)strips[0].group)->LeftEdge;
    else
        pitch_seen = ((struct Gadget *)strips[0].group)->Width + STRIP_GAP;
    return strips_fit() < n_strips;
}

static void strip_hints(struct strip *s)
{
    keep_fmt(s->gain_hint, "Gain %ld%%. Select to reset.", s->gain_pc);
    keep_fmt(s->pan_hint, "Pan %s. Select to reset.", (ULONG)(s->pan_text[0] == 'C' ? "centre" :
             s->pan_text));
}

/* The strip shows stream id, or nothing (0). With force, every gadget is
 * set; else only those whose value changed. A gadget being dragged keeps
 * the user's value. */
static void bind_strip(struct strip *s, ULONG id, BOOL force)
{
    char name[ARI_NAME_LEN] = "", owner[ARI_NAME_LEN] = "", words[24];
    ULONG gain = ARI_GAIN_UNITY, mute = 0, state = 0, under = 0, out_state = 0;
    LONG pan = 0, gpc, ppc;

    if (id != s->id) {
        force = TRUE;
        s->hold_gain = s->hold_pan = 0;
        s->send_gain = s->send_pan = FALSE;
    }
    s->id = id;
    if (!id) {
        if (!s->blank) {
            s->blank = TRUE;
            s->name_text[0] = s->owner_text[0] = s->state_name[0] = 0;
            s->gain_pc = 100;
            s->pan_pc = 0;
            s->muted = 0;
            s->state = ~0UL;
            keep_fmt(s->gain_text, "%s", (ULONG)"");
            keep_fmt(s->pan_text, "%s", (ULONG)"");
            keep_fmt(s->hint, "No stream");
            set_gadget(s->name, GA_Text, (ULONG)s->name_text);
            set_gadget(s->owner, GA_Text, (ULONG)s->owner_text);
            set_gadget(s->state_text, GA_Text, (ULONG)s->state_name);
            set_gadget2(s->gain, SLIDER_Level, 100, GA_Disabled, TRUE);
            set_gadget2(s->gain_val, GA_Text, (ULONG)s->gain_text, GA_Disabled, TRUE);
            set_gadget2(s->pan, SLIDER_Level, 0, GA_Disabled, TRUE);
            set_gadget2(s->pan_val, GA_Text, (ULONG)s->pan_text, GA_Disabled, TRUE);
            set_gadget2(s->mute, GA_Selected, FALSE, GA_Disabled, TRUE);
            if (s->meter_lv)
                set_gadget(s->meter_l, FUELGAUGE_Level, s->meter_lv = 0);
            if (s->meter_rv)
                set_gadget(s->meter_r, FUELGAUGE_Level, s->meter_rv = 0);
        }
        return;
    }
    if (s->blank) {
        s->blank = FALSE;
        set_gadget(s->gain, GA_Disabled, FALSE);
        set_gadget(s->gain_val, GA_Disabled, FALSE);
        set_gadget(s->pan, GA_Disabled, FALSE);
        set_gadget(s->pan_val, GA_Disabled, FALSE);
        set_gadget(s->mute, GA_Disabled, FALSE);
        force = TRUE;
    }
    AriGetAttrs(id, ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                ARIA_Owner, (ULONG)owner, ARIA_State, (ULONG)&state,
                ARIA_Underruns, (ULONG)&under, ARIA_Gain, (ULONG)&gain,
                ARIA_Mute, (ULONG)&mute, ARIA_Pan, (ULONG)&pan, TAG_DONE);
    if (n_outputs)
        out_state = outputs[sel].state;
    if (!name[0])
        keep_fmt(name, "%s", (ULONG)owner);
    if (state == ARIS_PLAYING && (out_state == ARIS_RELEASED || out_state == ARIS_TAKEN))
        state = ARIS_SILENCED;
    gpc = (LONG)gain_pc(gain);
    ppc = pan_pc(pan);
    if (force) {
        char shown[ARI_NAME_LEN];

        fit_text(name, shown, NAME_CHARS, strip_text_width());
        keep_fmt(s->name_text, "%s", (ULONG)shown);
        set_gadget(s->name, GA_Text, (ULONG)s->name_text);
        fit_text(owner, shown, NAME_CHARS, strip_text_width());
        keep_fmt(s->owner_text, "%s", (ULONG)shown);
        set_gadget(s->owner, GA_Text, (ULONG)s->owner_text);
    }
    if (force || state != s->state) {
        s->state = state;
        keep_fmt(s->state_name, "%s", (ULONG)state_name(state));
        set_gadget(s->state_text, GA_Text, (ULONG)s->state_name);
    }
    if ((force || gpc != s->gain_pc) && !s->hold_gain) {
        s->gain_pc = gpc;
        keep_fmt(s->gain_text, "%ld%%", gpc);
        set_gadget(s->gain, SLIDER_Level, gpc > GAIN_MAX_PC ? GAIN_MAX_PC : gpc);
        set_gadget(s->gain_val, GA_Text, (ULONG)s->gain_text);
    }
    if ((force || ppc != s->pan_pc) && !s->hold_pan) {
        s->pan_pc = ppc;
        pan_name(ppc, s->pan_text);
        set_gadget(s->pan, SLIDER_Level, (ULONG)ppc);
        set_gadget(s->pan_val, GA_Text, (ULONG)s->pan_text);
    }
    if (force || (mute != 0) != s->muted) {
        s->muted = mute != 0;
        set_gadget(s->mute, GA_Selected, s->muted);
    }
    pan_words(s->pan_pc, words);
    if (under)
        keep_fmt(s->hint, "%s (%s), %s, %lu underruns, gain %ld%%, pan %s", (ULONG)name,
            (ULONG)owner, (ULONG)state_name(state), under, s->gain_pc, (ULONG)words);
    else
        keep_fmt(s->hint, "%s (%s), %s, gain %ld%%, pan %s", (ULONG)name, (ULONG)owner,
            (ULONG)state_name(state), s->gain_pc, (ULONG)words);
    strip_hints(s);
}

/* The current strip is shown by its name on a fill-pen bar. */
static void show_current(struct strip *s, BOOL on)
{
    s->current = on;
    set_gadget2(s->name, BUTTON_BackgroundPen, on ? dri->dri_Pens[FILLPEN] : -1,
                BUTTON_TextPen, on ? dri->dri_Pens[FILLTEXTPEN] : -1);
}

static Object *make_strip(ULONG i)
{
    struct strip *s = &strips[i];
    Object *row;

    s->id = 0;
    s->meter_lv = s->meter_rv = 0;
    s->hold_gain = s->hold_pan = 0;
    s->blank = FALSE;
    s->current = FALSE;
    s->send_gain = s->send_pan = FALSE;
    s->name_text[0] = s->owner_text[0] = s->state_name[0] = 0;
    keep_fmt(s->gain_text, "100%%");
    keep_fmt(s->pan_text, "C");
    s->group = NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_VERTICAL,
                         LAYOUT_BevelStyle, BVS_GROUP, LAYOUT_InnerSpacing, 2,
                         LAYOUT_LeftSpacing, 0, LAYOUT_RightSpacing, 0,
                         LAYOUT_TopSpacing, STRIP_SPACE, LAYOUT_BottomSpacing, STRIP_SPACE,
                         TAG_DONE);
    if (!s->group)
        return NULL;
    s->name = text_object(SGID(i, K_NAME), s->name_text, BCJ_CENTER);
    /* Two text buttons, not a two-line label: a button clears itself
     * when its text changes (on scrolling, or a state change). */
    s->owner = text_object(SGID(i, K_OWNER), s->owner_text, BCJ_LEFT);
    s->state_text = text_object(SGID(i, K_STATE), s->state_name, BCJ_LEFT);
    s->gain = slider(SGID(i, K_GAIN), 0, GAIN_MAX_PC, 100, SLIDER_VERTICAL, 5);
    s->meter_l = gauge(SGID(i, K_METER_L));
    s->meter_r = gauge(SGID(i, K_METER_R));
    s->gain_val = button(SGID(i, K_GAINVAL), s->gain_text);
    s->pan = slider(SGID(i, K_PAN), -100, 100, 0, SLIDER_HORIZONTAL, 3);
    s->pan_val = button(SGID(i, K_PANVAL), s->pan_text);
    /* The check box has no text: with "Mute" the pan row is wider than
     * the strip at Topaz 8 (the design's risk 0); the hint has the word. */
    s->mute = checkbox(SGID(i, K_MUTE), NULL, FALSE);
    add(s->group, s->name, 0);
    add(s->group, s->owner, 0);
    add(s->group, s->state_text, 0);
    if (gauge_vertical) {
        /* A vertical slider has a maximum width: a trailing space takes
         * the rest, or the layout would widen the gauges. */
        row = hbox(2);
        add(row, s->gain, 0);
        add_exact_width(row, s->meter_l, METER_WIDTH);
        add_exact_width(row, s->meter_r, METER_WIDTH);
        add(row, NewObject(SPACE_GetClass(), NULL, TAG_DONE), 100);
        SetAttrs(s->group, LAYOUT_AddChild, (ULONG)row, CHILD_WeightedHeight, 100,
                 CHILD_MinHeight, 42, TAG_DONE);
        add(s->group, s->gain_val, 0);
    } else {
        /* fuelgauge.gadget before 47 draws horizontally: under the value. */
        SetAttrs(s->group, LAYOUT_AddChild, (ULONG)s->gain, CHILD_WeightedHeight, 100,
                 CHILD_MinHeight, 42, TAG_DONE);
        add(s->group, s->gain_val, 0);
        row = vbox(1);
        SetAttrs(row, LAYOUT_AddChild, (ULONG)s->meter_l, CHILD_MinHeight, METER_WIDTH,
                 CHILD_MaxHeight, METER_WIDTH, TAG_DONE);
        SetAttrs(row, LAYOUT_AddChild, (ULONG)s->meter_r, CHILD_MinHeight, METER_WIDTH,
                 CHILD_MaxHeight, METER_WIDTH, TAG_DONE);
        add(s->group, row, 0);
    }
    add(s->group, s->pan, 0);
    row = hbox(2);
    add_fixed_width(row, s->pan_val, 4 * font->tf_XSize + 8);    /* "R100" */
    add(row, s->mute, 0);
    add(s->group, row, 0);
    return s->group;
}

/* The strips area's text page: a centred text on area_text. A text
 * button, not a label: it clears itself when the text changes, and the
 * layout would keep a label's first size. One line (no wrapping). */
static Object *make_text_box(void)
{
    Object *box = NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_VERTICAL,
                            LAYOUT_BevelStyle, BVS_NONE, TAG_DONE);

    if (box) {
        area_label = text_object(G_AREA_TEXT, area_text, BCJ_CENTER);
        add(box, NewObject(SPACE_GetClass(), NULL, TAG_DONE), 100);
        add(box, area_label, 0);
        add(box, NewObject(SPACE_GetClass(), NULL, TAG_DONE), 100);
    }
    return box;
}

/* The strips page's contents: n strips and a trailing space. */
static Object *make_strips_box(ULONG n)
{
    Object *box = hbox(4);
    ULONG i;

    if (!box)
        return NULL;
    for (i = 0; i < n; i++) {
        Object *g = make_strip(i);

        if (!g) {
            DisposeObject(box);
            return NULL;
        }
        SetAttrs(box, LAYOUT_AddChild, (ULONG)g, CHILD_WeightedWidth, 0,
                 CHILD_MinWidth, strip_min_width(), TAG_DONE);
    }
    strips_space = NewObject(SPACE_GetClass(), NULL, TAG_DONE);    /* for adding after */
    add(box, strips_space, 100);
    return box;
}

/* The status line, from the selected output. */
static void set_status(void)
{
    ULONG deg = 0, n = 0, id = 0;
    LONG err = 0;

    if (note_ticks) {
        /* A message, held for a while against the refreshes that follow. */
        keep_fmt(status_text, "%s", (ULONG)status_note);
        set_gadget(status, GA_Text, (ULONG)status_text);
        return;
    }
    if (!notify) {
        keep_fmt(status_text, "Server not running");
    } else {
        while ((id = AriNextObject(ARIOT_STREAM, id, &err)))
            n++;
        if (n_outputs)
            AriGetAttrs(outputs[sel].id, ARIA_Degraded, (ULONG)&deg, TAG_DONE);
        if (deg >= 2)
            keep_fmt(status_text, "Overloaded: resampling reduced, %lu stream%s dropped",
                deg - 1, (ULONG)(deg == 2 ? "" : "s"));
        else if (deg == 1)
            keep_fmt(status_text, "Overloaded: resampling reduced");
        else if (n)
            keep_fmt(status_text, "Server running: %lu stream%s, %lu output%s", n,
                (ULONG)(n == 1 ? "" : "s"), n_outputs, (ULONG)(n_outputs == 1 ? "" : "s"));
        else
            keep_fmt(status_text, "Server running: no streams, %lu output%s", n_outputs,
                (ULONG)(n_outputs == 1 ? "" : "s"));
    }
    set_gadget(status, GA_Text, (ULONG)status_text);
}

/* Rows 1 and 2 follow the selected output. */
static void bind_output(BOOL force)
{
    struct output *o = &outputs[sel];

    if (!n_outputs)
        return;
    char reason[96] = "", name[ARI_NAME_LEN] = "";
    ULONG state = 0, rate = 0, gain = ARI_GAIN_UNITY, mute = 0, pc;
    BOOL dead;

    AriGetAttrs(o->id, ARIA_BufferLen, sizeof(reason), ARIA_Reason, (ULONG)reason,
                ARIA_BufferLen, sizeof(name), ARIA_Name, (ULONG)name,
                ARIA_State, (ULONG)&state, ARIA_Rate, (ULONG)&rate, ARIA_Gain, (ULONG)&gain,
                ARIA_Mute, (ULONG)&mute, TAG_DONE);
    o->state = state;
    dead = state == ARIS_FAILED || state == ARIS_REFUSED;
    keep_fmt(out_hint, "The output's rate and state: %s", (ULONG)name);
    if (dead)
        keep_fmt(display_text, "%s", (ULONG)state_name(state));
    else if (state == ARIS_TAKEN)
        keep_fmt(display_text, "%lu Hz, taken: %s", rate, (ULONG)reason);
    else
        keep_fmt(display_text, "%lu Hz, %s", rate, (ULONG)state_name(state));
    set_gadget(display, GA_Text, (ULONG)display_text);
    set_gadget2(release, GA_Text, (ULONG)(state == ARIS_RELEASED ? "Resu_me" : "Re_lease"),
                GA_Disabled, dead);
    pc = gain_pc(gain);
    if ((force || pc != master_pc) && !hold_master) {
        master_pc = pc;
        keep_fmt(master_text, "%lu%%", pc);
        set_gadget2(master, SLIDER_Level, pc > GAIN_MAX_PC ? GAIN_MAX_PC : pc, GA_Disabled, dead);
        set_gadget2(master_val, GA_Text, (ULONG)master_text, GA_Disabled, dead);
    } else if (force || dead) {
        set_gadget(master, GA_Disabled, dead);
        set_gadget(master_val, GA_Disabled, dead);
    }
    set_gadget2(master_mute, GA_Selected, mute != 0, GA_Disabled, dead);
}

/* The scroller is always there (the row keeps its height), ghosted
 * when every strip is shown. */
static void set_scroller(void)
{
    ULONG total = area_kind == A_TEXT ? 0 : n_streams, visible = n_strips, top = first;

    /* A proportional gadget's contract, or its arithmetic can loop in
     * input.device: 1 <= visible <= total, top <= total - visible. */
    if (total < 1)
        total = 1;
    if (visible > total)
        visible = total;
    if (visible < 1)
        visible = 1;
    if (top > total - visible)
        top = total - visible;
    if (scroller) {
        set_gadget2(scroller, SCROLLER_Total, total, SCROLLER_Visible, visible);
        set_gadget2(scroller, SCROLLER_Top, top, GA_Disabled, n_streams <= n_strips ||
                    area_kind == A_TEXT);
    }
}

/* The strips show streams first.. ; the current one is marked. */
static void bind_strips(BOOL force)
{
    ULONG i;

    if (area_kind != A_STRIPS)
        return;                 /* behind the text: left alone */
    if (first + n_strips > n_streams)
        first = n_streams > n_strips ? n_streams - n_strips : 0;
    for (i = 0; i < n_strips; i++) {
        struct strip *s = &strips[i];
        BOOL now = (LONG)(first + i) == cur && first + i < n_streams;

        bind_strip(s, first + i < n_streams ? streams[first + i] : 0, force);
        if (force || now != s->current)
            show_current(s, now);
    }
}

/* The Stream menu follows the current strip and the selected output. */
static void set_menus(void)
{
    ULONG i;

    if (!win || !menus)
        return;
    ClearMenuStrip(win);
    for (i = 0; i < n_outputs; i++) {
        struct MenuItem *item = ItemAddress(menus, FULLMENUNUM(MENU_STREAM, 2, i));

        if (item) {
            if (i == sel)
                item->Flags |= CHECKED;
            else
                item->Flags &= ~CHECKED;
        }
    }
    ResetMenuStrip(win, menus);
    if (notify)
        OnMenu(win, FULLMENUNUM(1, NOITEM, NOSUB));
    else
        OffMenu(win, FULLMENUNUM(1, NOITEM, NOSUB));
    if (notify && cur >= 0 && (ULONG)cur < n_streams)
        OnMenu(win, FULLMENUNUM(MENU_STREAM, NOITEM, NOSUB));
    else
        OffMenu(win, FULLMENUNUM(MENU_STREAM, NOITEM, NOSUB));
}

/* Rebuilds the window's hint table for the strips in it. */
static void set_hints(void)
{
    ULONG i, n = 0;
    static const struct { UWORD id; const char *text; } fixed[] = {
        { G_CHOOSER, "Which output the strips below belong to" },
        { G_RELEASE, "Frees the hardware for another program, or takes it back" },
        { G_MASTER, "Gain of everything on this output" },
        { G_MASTER_VAL, "Master gain. Select to reset." },
        { G_MASTER_MUTE, "Mutes this output" },
        { G_SCROLLER, "Which strips are shown" },
        { G_START, "Starts the ARI server" },
    };

    for (i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++) {
        hints[n].hi_GadgetID = fixed[i].id;
        hints[n].hi_Code = -1;
        hints[n].hi_Text = (STRPTR)fixed[i].text;
        hints[n].hi_Flags = 0;
        n++;
    }
    hints[n].hi_GadgetID = G_DISPLAY;
    hints[n].hi_Code = -1;
    hints[n].hi_Text = (STRPTR)out_hint;
    hints[n].hi_Flags = 0;
    n++;
    for (i = 0; i < n_strips; i++) {
        struct strip *s = &strips[i];
        const struct { UWORD kind; const char *text; } per[] = {
            { K_NAME, s->hint }, { K_OWNER, s->hint }, { K_STATE, s->hint }, { K_METER_L, s->hint },
            { K_METER_R, s->hint }, { K_GAIN, s->hint }, { K_PAN, s->hint },
            { K_GAINVAL, s->gain_hint }, { K_PANVAL, s->pan_hint },
            { K_MUTE, "Mutes this stream" },
        };
        ULONG k;

        for (k = 0; k < STRIP_KINDS; k++) {
            hints[n].hi_GadgetID = SGID(i, per[k].kind);
            hints[n].hi_Code = -1;
            hints[n].hi_Text = (STRPTR)per[k].text;
            hints[n].hi_Flags = 0;
            n++;
        }
    }
    hints[n].hi_GadgetID = -1;
    hints[n].hi_Code = -1;
    hints[n].hi_Text = NULL;
    hints[n].hi_Flags = 0;
    if (winobj)
        SetAttrs(winobj, WINDOW_HintInfo, (ULONG)hints, TAG_DONE);
}

/* The strips area shows what the selected output has; TRUE if its
 * layout changed. Nothing is disposed while the window is open: window
 * class keeps pointers to the gadgets for its keyboard handling, and a
 * key after a LAYOUT_RemoveChild or CHILD_ReplaceObject crashed it. So
 * strips are only added (layout.gadget 47 adds on OM_SET; before 47 the
 * window is built again), a stream that has gone leaves a blank strip,
 * and fewer strips than there are means a rebuild. */
static BOOL fill_area(BOOL force)
{
    struct output *o = &outputs[sel];
    ULONG want, fit = strips_fit();
    BOOL text, built = FALSE, rebind = force;

    if (!n_outputs)
        return FALSE;
    text = o->state == ARIS_FAILED || o->state == ARIS_REFUSED || n_streams == 0;
    if (text) {
        if (o->state == ARIS_FAILED || o->state == ARIS_REFUSED) {
            char reason[160] = "";

            AriGetAttrs(o->id, ARIA_BufferLen, sizeof(reason), ARIA_Reason, (ULONG)reason,
                        TAG_DONE);
            keep_fmt(area_text, "%s: %s", (ULONG)(o->state == ARIS_FAILED ? "Failed" : "Refused"),
                (ULONG)(reason[0] ? reason : "no reason given"));
        } else {
            keep_fmt(area_text, "No streams on this output.");
        }
    }
    area_fit = fit;
    want = n_streams < fit ? n_streams : fit;
    if (want < area_count)
        want = area_count;      /* the extra strips go blank */
    /* The area is a page gadget: page 0 the strips, page 1 a text. The
     * strips stay while a text is shown, so switching back is cheap. */
    if (text) {
        if (area_kind != A_TEXT) {
            if (win)
                SetGadgetAttrs((struct Gadget *)area, win, NULL, PAGE_Current, 1, TAG_DONE);
            else
                SetAttrs(area, PAGE_Current, 1, TAG_DONE);
            area_kind = A_TEXT;
            built = TRUE;
        }
        set_gadget(area_label, GA_Text, (ULONG)area_text);
    } else if (area_kind != A_STRIPS) {
        if (win)
            SetGadgetAttrs((struct Gadget *)area, win, NULL, PAGE_Current, 0, TAG_DONE);
        else
            SetAttrs(area, PAGE_Current, 0, TAG_DONE);
        area_kind = A_STRIPS;
        built = TRUE;
    }
    if (!area_child) {
        Object *o2 = make_strips_box(want);

        if (!o2)
            return FALSE;
        SetAttrs(strips_slot, LAYOUT_AddChild, (ULONG)o2, CHILD_WeightedHeight, 100, TAG_DONE);
        area_child = o2;
        area_count = n_strips = want;
        rebind = TRUE;
    } else if (want > area_count) {
        if (!win || LayoutBase->lib_Version < 47) {
            dirty = TRUE;       /* built again with the strips it needs */
            return FALSE;
        }
        /* A stream came: a strip is added before the trailing space. */
        {
            ULONG i;

            SetGadgetAttrs((struct Gadget *)area_child, win, NULL, LAYOUT_RemoveChild,
                           (ULONG)strips_space, TAG_DONE);
            for (i = area_count; i < want; i++) {
                Object *g = make_strip(i);

                if (!g)
                    break;
                SetGadgetAttrs((struct Gadget *)area_child, win, NULL, LAYOUT_AddChild, (ULONG)g,
                               CHILD_WeightedWidth, 0, CHILD_MinWidth, strip_min_width(),
                               TAG_DONE);
            }
            area_count = n_strips = i;
            strips_space = NewObject(SPACE_GetClass(), NULL, TAG_DONE);
            SetGadgetAttrs((struct Gadget *)area_child, win, NULL, LAYOUT_AddChild,
                           (ULONG)strips_space, CHILD_WeightedWidth, 100, TAG_DONE);
            set_hints();
            if (!built)
                RethinkLayout((struct Gadget *)area_child, win, NULL, TRUE);
            rebind = TRUE;
            built = TRUE;
        }
    }
    if (win && built)
        RethinkLayout((struct Gadget *)area, win, NULL, TRUE);
    if (text) {
        ULONG i;

        for (i = 0; i < n_strips; i++)  /* the strips behind the text show nothing */
            strips[i].id = 0;
    } else {
        bind_strips(rebind);
    }
    set_scroller();
    return built;
}

/* ---- the window ---- */

static void make_menus(void)
{
    struct NewMenu *m = menu_spec;
    ULONG i;

    if (menus) {
        FreeMenus(menus);
        menus = NULL;
    }
#define ITEM(type, text, key, flags, data) \
    do { m->nm_Type = type; m->nm_Label = (STRPTR)(text); m->nm_CommKey = (STRPTR)(key); \
         m->nm_Flags = flags; m->nm_MutualExclude = 0; m->nm_UserData = (APTR)(data); m++; } \
    while (0)
    ITEM(NM_TITLE, "Project", NULL, 0, NULL);
    ITEM(NM_ITEM, "About...", "?", 0, M_ABOUT);
    ITEM(NM_ITEM, NM_BARLABEL, NULL, 0, NULL);
    ITEM(NM_ITEM, "Hide", "H", 0, M_HIDE);
    ITEM(NM_ITEM, "Quit", "Q", 0, M_QUIT);
    ITEM(NM_TITLE, "Settings", NULL, 0, NULL);
    ITEM(NM_ITEM, "Use stream gains", "U", 0, M_USE);
    ITEM(NM_ITEM, "Save stream gains", "S", 0, M_SAVE);
    ITEM(NM_TITLE, "Stream", NULL, 0, NULL);
    ITEM(NM_ITEM, "Mute", "M", 0, M_MUTE);
    ITEM(NM_ITEM, "Reset", "R", 0, M_RESET);
    ITEM(NM_ITEM, "Move to output", NULL, 0, NULL);
    for (i = 0; i < n_outputs; i++) {
        struct output *o = &outputs[i];
        BOOL dead = o->state == ARIS_FAILED || o->state == ARIS_REFUSED;

        ITEM(NM_SUB, o->label, NULL, CHECKIT | (dead ? NM_ITEMDISABLED : 0), M_MOVE + i);
    }
    if (!n_outputs)
        ITEM(NM_SUB, "(none)", NULL, NM_ITEMDISABLED, NULL);
    ITEM(NM_END, NULL, NULL, 0, NULL);
#undef ITEM
    menus = CreateMenus(menu_spec, TAG_DONE);
    if (menus && !LayoutMenus(menus, visual, GTMN_NewLookMenus, TRUE, TAG_DONE)) {
        FreeMenus(menus);
        menus = NULL;
    }
}

static void free_labels(void)
{
    struct Node *n;
    ULONG i;

    while ((n = RemHead(&labels)))
        FreeChooserNode(n);
    for (i = 0; i < MAX_OUTPUTS; i++)
        outputs[i].node = NULL;
    n_labels = 0;
}

/* The window's contents: a layout to give window.class. */
static Object *build(void)
{
    Object *row;
    ULONG i;

    area = area_child = scroller = chooser = display = release = master = NULL;
    strips_slot = strips_space = text_box = area_label = NULL;
    master_val = master_mute = status = start = NULL;
    n_strips = 0;
    area_count = 0;
    area_kind = A_STRIPS;
    /* Not LAYOUT_DeferLayout: with it, a child replaced from the input
     * loop showed one relayout late (the deferral is for input.device's
     * own layouts; this window changes its tree from its own process). */
    root = NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_VERTICAL,
                     LAYOUT_SpaceOuter, TRUE, LAYOUT_InnerSpacing, 4,
                     LAYOUT_BevelStyle, BVS_NONE,
                     text_attr ? GA_TextAttr : TAG_IGNORE, (ULONG)text_attr, TAG_DONE);
    if (!root)
        return NULL;
    if (!notify) {
        /* The message and the button together in the middle: space
         * above and below them takes the rest. */
        Object *box = NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_VERTICAL,
                                LAYOUT_BevelStyle, BVS_NONE, LAYOUT_InnerSpacing, 8,
                                LAYOUT_HorizAlignment, LALIGN_CENTER, TAG_DONE);

        add(box, NewObject(SPACE_GetClass(), NULL, TAG_DONE), 100);
        SetAttrs(box, LAYOUT_AddImage, (ULONG)label("The ARI server is not running."),
                 CHILD_WeightedHeight, 0, CHILD_WeightedWidth, 0, TAG_DONE);
        start = button(G_START, "_Start");
        SetAttrs(box, LAYOUT_AddChild, (ULONG)start, CHILD_WeightedHeight, 0,
                 CHILD_WeightedWidth, 0, CHILD_MinWidth, 10 * font->tf_XSize, TAG_DONE);
        add(box, NewObject(SPACE_GetClass(), NULL, TAG_DONE), 100);
        add(root, box, 100);
        status = text_object(G_STATUS, status_text, BCJ_LEFT);
        add(root, status, 0);
        set_status();
        return root;
    }
    scan_outputs();
    scan_streams();
    cur = n_streams ? 0 : -1;
    first = 0;
    /* Row 1: the output. */
    free_labels();
    for (i = 0; i < n_outputs; i++) {
        outputs[i].node = AllocChooserNode(CNA_Text, (ULONG)outputs[i].label, TAG_DONE);
        keep_fmt(outputs[i].shown, "%s", (ULONG)outputs[i].label);
        if (outputs[i].node)
            AddTail(&labels, outputs[i].node);
    }
    n_labels = n_outputs;
    row = hbox(4);
    /* A pop-up chooser shows the choice (a drop-down shows a title). The
     * O key is handled by the window (raw_key), not by the class, which
     * would open the list: so the label has no underscore. */
    chooser = NewObject(CHOOSER_GetClass(), NULL, GA_ID, G_CHOOSER, GA_RelVerify, TRUE,
                        CHOOSER_PopUp, TRUE, CHOOSER_Labels, (ULONG)&labels,
                        CHOOSER_Active, sel, CHOOSER_AutoFit, TRUE,
                        text_attr ? GA_TextAttr : TAG_IGNORE, (ULONG)text_attr, TAG_DONE);
    SetAttrs(row, LAYOUT_AddChild, (ULONG)chooser, CHILD_Label, (ULONG)label("Output"),
             CHILD_WeightedWidth, 0, CHILD_MinWidth, 30 * font->tf_XSize, TAG_DONE);
    display = text_object(G_DISPLAY, display_text, BCJ_LEFT);
    add(row, display, 100);
    release = button(G_RELEASE, "Re_lease");
    add_fixed_width(row, release, 7 * font->tf_XSize + 12);
    add(root, row, 0);
    /* Row 2: the master. */
    row = hbox(4);
    master = slider(G_MASTER, 0, GAIN_MAX_PC, 100, SLIDER_HORIZONTAL, 0);
    SetAttrs(row, LAYOUT_AddChild, (ULONG)master, CHILD_Label, (ULONG)label("_Master"),
             CHILD_WeightedWidth, 100, TAG_DONE);
    master_val = button(G_MASTER_VAL, master_text);
    add_fixed_width(row, master_val, 6 * font->tf_XSize + 8);
    master_mute = checkbox(G_MASTER_MUTE, "Mu_te", FALSE);
    add(row, master_mute, 0);
    add(root, row, 0);
    /* Rows 3 and 4: the strips (page 0) or a text (page 1), the scroller. */
    strips_slot = vbox(0);
    text_box = make_text_box();
    area = NewObject(PAGE_GetClass(), NULL, PAGE_Add, (ULONG)strips_slot,
                     PAGE_Add, (ULONG)text_box, PAGE_Current, 0, TAG_DONE);
    area_kind = A_STRIPS;
    add(root, area, 100);
    master_pc = ~0UL;
    bind_output(TRUE);
    fill_area(TRUE);
    scroller = NewObject(SCROLLER_GetClass(), NULL, GA_ID, G_SCROLLER, GA_RelVerify, TRUE,
                         ICA_TARGET, ICTARGET_IDCMP, SCROLLER_Orientation, SCROLLER_HORIZONTAL,
                         SCROLLER_Arrows, TRUE, SCROLLER_Total, 1, SCROLLER_Visible, 1,
                         SCROLLER_Top, 0, GA_Disabled, TRUE, TAG_DONE);
    add(root, scroller, 0);
    set_scroller();
    /* Row 5: the status. */
    status = text_object(G_STATUS, status_text, BCJ_LEFT);
    add(root, status, 0);
    set_status();
    return root;
}

static void close_window(void)
{
    if (!winobj)
        return;
    if (win) {
        win_left = win->LeftEdge;
        win_top = win->TopEdge;
        win_width = win->Width;
        win_height = win->Height;
        ClearMenuStrip(win);
    }
    DisposeObject(winobj);      /* closes the window too */
    winobj = NULL;
    win = NULL;
    root = NULL;
    n_strips = 0;
    area_child = scroller = NULL;
    free_labels();
}

static BOOL open_window(void)
{
    Object *top;

    close_window();
    dirty = FALSE;
    if (win_width <= 0) {
        win_width = screen->Width < 640 ? screen->Width : 640;
        win_height = screen->Height - screen->BarHeight - 1;
        if (win_height > 245)
            win_height = 245;
        win_left = 0;
        win_top = screen->BarHeight + 1;
    }
    if (notify) {
        scan_outputs();         /* the menus name the outputs */
        make_menus();
    } else {
        n_outputs = 0;
        make_menus();
    }
    top = build();
    if (!top)
        return FALSE;
    zoom[0] = win_left;
    zoom[1] = win_top;
    zoom[2] = win_width;
    zoom[3] = screen->WBorTop + font->tf_YSize + 1;
    set_hints();
    winobj = NewObject(WINDOW_GetClass(), NULL,
                       WA_Title, (ULONG)"AriMixer", WA_ScreenTitle, (ULONG)(version + 6),
                       WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
                       WA_SizeGadget, TRUE, WA_SizeBBottom, TRUE, WA_Activate, TRUE,
                       WA_NewLookMenus, TRUE, WA_Zoom, (ULONG)zoom,
                       WA_IDCMP, IDCMP_RAWKEY | IDCMP_INTUITICKS | IDCMP_NEWSIZE,
                       WA_Left, win_left, WA_Top, win_top,
                       WA_Width, win_width, WA_Height, win_height,
                       WINDOW_MenuStrip, (ULONG)menus, WINDOW_GadgetHelp, TRUE,
                       WINDOW_HintInfo, (ULONG)hints, WINDOW_Layout, (ULONG)top, TAG_DONE);
    if (!winobj) {
        DisposeObject(top);
        return FALSE;
    }
    win = (struct Window *)DoMethod(winobj, WM_OPEN, NULL);
    if (!win) {
        close_window();
        return FALSE;
    }
    set_menus();
    if (notify && measure_strips() && !trimmed) {
        trimmed = TRUE;         /* the estimate held too many: once more, measured */
        dirty = TRUE;
    }
    return TRUE;
}

/* The window's width changed: the number of strips may have. */
static void resized(void)
{
    if (!notify || !win)
        return;
    /* A different number of strips: the window is built again at its new
     * size (the layout is Intuition's during a resize; no tree surgery
     * then). Height alone is the layout's own business. */
    if (strips_fit() != area_fit) {
        trimmed = FALSE;        /* a new width: it may be measured again, once */
        dirty = TRUE;
    }
}

static void read_meters(void)
{
    ULONG i;

    if (area_kind != A_STRIPS)
        return;
    for (i = 0; i < n_strips; i++) {
        struct strip *s = &strips[i];
        ULONG pl = 0, pr = 0, l, rt;

        if (!s->id)
            continue;
        AriGetAttrs(s->id, ARIA_PeakLeft, (ULONG)&pl, ARIA_PeakRight, (ULONG)&pr, TAG_DONE);
        l = meter_level(pl);
        rt = meter_level(pr);
        if (l != s->meter_lv)
            set_gadget(s->meter_l, FUELGAUGE_Level, s->meter_lv = l);
        if (rt != s->meter_rv)
            set_gadget(s->meter_r, FUELGAUGE_Level, s->meter_rv = rt);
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
        notify = AriAddNotify(ARIN_Port, (ULONG)notify_port,
                              ARIN_Events, ARINF_ADDED | ARINF_REMOVED | ARINF_CHANGED |
                              ARINF_STATE | ARINF_QUIT, ARIN_Error, (ULONG)&err, TAG_DONE);
    return notify != NULL;
}

static void send_error(LONG err)
{
    if (err == ARIERR_NOSERVER) {       /* it went: back to the Start state */
        disconnect();
        dirty = TRUE;
    } else if (err && err != ARIERR_NOOBJECT) {
        tell((const char *)AriErrorText(err));
    }
}

/* Something on the selected output changed: the whole window follows. */
static void refresh_all(void)
{
    ULONG i;

    if (!win || !notify)
        return;
    scan_outputs();
    if (server_gone) {
        server_gone = FALSE;
        disconnect();
        dirty = TRUE;
        return;
    }
    if (n_outputs != n_labels) {
        dirty = TRUE;           /* the chooser and the Stream menu name them: rebuilt */
        return;
    }
    for (i = 0; i < n_outputs; i++)
        if (outputs[i].node && !ari_prefs_same_name(outputs[i].label, outputs[i].shown)) {
            /* A label changed (failed, say): the list is detached while
             * its node is edited, as the class requires. */
            keep_fmt(outputs[i].shown, "%s", (ULONG)outputs[i].label);
            SetGadgetAttrs((struct Gadget *)chooser, win, NULL, CHOOSER_Labels, ~0UL, TAG_DONE);
            SetChooserNodeAttrs(outputs[i].node, CNA_Text, (ULONG)outputs[i].label, TAG_DONE);
            SetGadgetAttrs((struct Gadget *)chooser, win, NULL, CHOOSER_Labels, (ULONG)&labels,
                           CHOOSER_Active, sel, TAG_DONE);
            RefreshGList((struct Gadget *)chooser, win, NULL, 1);
        }
    scan_streams();
    if (cur >= (LONG)n_streams)
        cur = n_streams ? (LONG)n_streams - 1 : -1;
    bind_output(FALSE);
    fill_area(FALSE);
    set_status();
    set_menus();
}

static void notified(void)
{
    struct AriNotifyMessage *m;
    BOOL quit = FALSE, all = FALSE;

    while ((m = (struct AriNotifyMessage *)GetMsg(notify_port))) {
        ULONG ev = m->anm_Events, id = m->anm_ID;

        ReplyMsg(&m->anm_Message);
        if (ev & ARINF_QUIT) {
            quit = TRUE;
        } else if (ev & (ARINF_ADDED | ARINF_REMOVED)) {
            all = TRUE;
        } else if (win && !quit && !all) {
            LONG i;

            if (!id) {
                all = TRUE;
            } else if (n_outputs && id == outputs[sel].id) {
                bind_output(FALSE);
                if (ev & ARINF_STATE)
                    all = TRUE;     /* released: the strips say silenced */
                else
                    set_status();
            } else if ((i = stream_index(id)) >= 0) {
                ULONG out = 0;

                AriGetAttrs(id, ARIA_Output, (ULONG)&out, TAG_DONE);
                if (out != outputs[sel].id)
                    all = TRUE;     /* moved to another output */
                else if (area_kind == A_STRIPS && i >= (LONG)first &&
                         i < (LONG)(first + n_strips))
                    bind_strip(&strips[i - first], id, FALSE);
            } else if (output_index(id) < 0) {
                all = TRUE;         /* a stream of another output: it may have moved here */
            }
        }
    }
    if (quit) {
        disconnect();
        dirty = TRUE;
    } else if (all) {
        refresh_all();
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
    static ULONG ids[MAX_STREAMS];
    char msg[KEEP_MSG_LEN];
    ULONG n = 0, id = 0;
    LONG err = 0;

    while (n < MAX_STREAMS && (id = AriNextObject(ARIOT_STREAM, id, &err)))
        ids[n++] = id;
    if (err)
        tell((const char *)AriErrorText(err));
    else if (!keep_streams(ids, n, envarc, msg))
        tell(msg);
}

static void start_server(void)
{
    LONG err;

    set_gadget(start, GA_Disabled, TRUE);
    SetWindowPointer(win, WA_BusyPointer, TRUE, TAG_DONE);
    err = AriStartServer();
    SetWindowPointer(win, TAG_DONE);
    if (err) {
        char msg[160];

        keep_fmt(msg, "AriMixer could not start the ARI server.\n\n%s",
            (ULONG)AriErrorText(err));
        tell(msg);
        set_gadget(start, GA_Disabled, FALSE);
    } else if (connect()) {
        sel = ~0UL;             /* the default output */
        trimmed = FALSE;
        dirty = TRUE;
    }
}

static void about(void)
{
    if (notify)
        keep_fmt(about_text, "AriMixer %s (%s)\nThe mixer for ARI %s.\n"
                 "Server: running, %lu output%s. Hotkey: %s.",
            (ULONG)ARI_VERSION_STRING, (ULONG)ARI_BUILD_DATE, (ULONG)ARI_VERSION_STRING,
            n_outputs, (ULONG)(n_outputs == 1 ? "" : "s"), (ULONG)popkey);
    else
        keep_fmt(about_text, "AriMixer %s (%s)\nThe mixer for ARI %s.\n"
                 "Server: not running. Hotkey: %s.",
            (ULONG)ARI_VERSION_STRING, (ULONG)ARI_BUILD_DATE, (ULONG)ARI_VERSION_STRING,
            (ULONG)popkey);
    tell(about_text);
}

static void help(void)
{
    struct NewAmigaGuide nag;
    ULONG i;

    if (!AmigaGuideBase)
        AmigaGuideBase = OpenLibrary((STRPTR)"amigaguide.library", 34);
    if (!AmigaGuideBase) {
        tell("The user guide is ARI.guide, beside AriMixer; amigaguide.library is "
             "not installed to show it.");
        return;
    }
    if (guide) {
        CloseAmigaGuide(guide);
        guide = NULL;
    }
    for (i = 0; i < sizeof(nag) / sizeof(ULONG); i++)
        ((ULONG *)&nag)[i] = 0;
    nag.nag_Name = (STRPTR)"PROGDIR:ARI.guide";
    nag.nag_Node = (STRPTR)"AriMixer";
    nag.nag_Screen = screen;
    nag.nag_BaseName = (STRPTR)"AriMixer";
    guide = OpenAmigaGuideAsync(&nag, TAG_DONE);
    if (!guide)
        tell("The user guide, ARI.guide beside AriMixer, could not be opened.");
}

/* ---- input ---- */

/* A stream's gain or pan from a slider, at most once a tick while dragged. */
static void send_gain(struct strip *s, BOOL now)
{
    ULONG v = 0;

    if (s->hold_gain && !now) {
        s->send_gain = TRUE;
        return;
    }
    GetAttr(SLIDER_Level, s->gain, &v);
    s->gain_pc = (LONG)v;
    keep_fmt(s->gain_text, "%lu%%", v);
    set_gadget(s->gain_val, GA_Text, (ULONG)s->gain_text);
    strip_hints(s);
    s->send_gain = FALSE;
    s->hold_gain = HOLD_TICKS;
    send_error(AriSetAttrs(s->id, ARIA_Gain, pc_gain(v), TAG_DONE));
}

static void send_pan(struct strip *s, BOOL now)
{
    LONG v = 0;

    if (s->hold_pan && !now) {
        s->send_pan = TRUE;
        return;
    }
    GetAttr(SLIDER_Level, s->pan, (ULONG *)&v);
    v = (WORD)v;
    s->pan_pc = v;
    pan_name(v, s->pan_text);
    set_gadget(s->pan_val, GA_Text, (ULONG)s->pan_text);
    strip_hints(s);
    s->send_pan = FALSE;
    s->hold_pan = HOLD_TICKS;
    send_error(AriSetAttrs(s->id, ARIA_Pan, (ULONG)(v * 4096 / 100), TAG_DONE));
}

static void send_master_gain(BOOL now)
{
    ULONG v = 0;

    if (!n_outputs)
        return;
    if (hold_master && !now) {
        send_master = TRUE;
        return;
    }
    GetAttr(SLIDER_Level, master, &v);
    master_pc = v;
    keep_fmt(master_text, "%lu%%", v);
    set_gadget(master_val, GA_Text, (ULONG)master_text);
    send_master = FALSE;
    hold_master = HOLD_TICKS;
    send_error(AriSetAttrs(outputs[sel].id, ARIA_Gain, pc_gain(v), TAG_DONE));
}

/* Every tick: held sliders count down and send what they owe. */
static void tick(void)
{
    ULONG i;

    if (note_ticks && !--note_ticks)
        set_status();
    if (hold_master && !--hold_master && send_master)
        send_master_gain(TRUE);
    for (i = 0; i < n_strips; i++) {
        struct strip *s = &strips[i];

        if (s->hold_gain && !--s->hold_gain && s->send_gain)
            send_gain(s, TRUE);
        if (s->hold_pan && !--s->hold_pan && s->send_pan)
            send_pan(s, TRUE);
    }
}

static void select_output(ULONG i)
{
    if (i >= n_outputs || i == sel)
        return;
    sel = i;
    set_gadget(chooser, CHOOSER_Active, sel);
    scan_streams();
    first = 0;
    cur = n_streams ? 0 : -1;
    master_pc = ~0UL;
    hold_master = 0;
    send_master = FALSE;
    bind_output(TRUE);
    fill_area(FALSE);
    set_status();
    set_menus();
}

/* The current strip, scrolled into view. */
static void set_current(LONG i)
{
    LONG old = cur;

    if (!n_streams) {
        cur = -1;
        return;
    }
    if (i < 0)
        i = 0;
    if (i >= (LONG)n_streams)
        i = n_streams - 1;
    cur = i;
    if (i < (LONG)first || i >= (LONG)(first + n_strips)) {
        first = (ULONG)(i < (LONG)first ? i : i - (LONG)n_strips + 1);
        bind_strips(TRUE);
        set_scroller();
    } else if (old != cur) {
        if (old >= (LONG)first && old < (LONG)(first + n_strips))
            show_current(&strips[old - first], FALSE);
        show_current(&strips[cur - first], TRUE);
    }
    if ((old < 0) != (cur < 0))
        set_menus();
}

static void scroll_to(LONG top)
{
    if (top < 0)
        top = 0;
    if (top > (LONG)n_streams - (LONG)n_strips)
        top = (LONG)n_streams - (LONG)n_strips;
    if (top < 0 || (ULONG)top == first)
        return;
    first = top;
    bind_strips(TRUE);
    set_scroller();
}

static struct strip *current_strip(void)
{
    if (cur < 0 || cur < (LONG)first || cur >= (LONG)(first + n_strips))
        return NULL;
    return &strips[cur - first];
}

static void nudge_gain(struct strip *s, LONG by)
{
    LONG v = s->gain_pc + by;

    if (v < 0)
        v = 0;
    if (v > GAIN_MAX_PC)
        v = GAIN_MAX_PC;
    set_gadget(s->gain, SLIDER_Level, v);
    send_gain(s, TRUE);
}

static void nudge_pan(struct strip *s, LONG by)
{
    LONG v = s->pan_pc + by;

    if (v < -100)
        v = -100;
    if (v > 100)
        v = 100;
    set_gadget(s->pan, SLIDER_Level, (ULONG)v);
    send_pan(s, TRUE);
}

static void toggle_mute(struct strip *s)
{
    s->muted = !s->muted;
    set_gadget(s->mute, GA_Selected, s->muted);
    send_error(AriSetAttrs(s->id, ARIA_Mute, s->muted, TAG_DONE));
}

static void reset_strip(struct strip *s)
{
    set_gadget(s->gain, SLIDER_Level, 100);
    set_gadget(s->pan, SLIDER_Level, 0);
    send_gain(s, TRUE);
    send_pan(s, TRUE);
}

static void move_stream(struct strip *s, ULONG i)
{
    char name[ARI_NAME_LEN] = "";
    LONG err;

    if (i >= n_outputs || i == sel)
        return;
    keep_stream_name(s->id, name);
    err = AriSetAttrs(s->id, ARIA_Output, outputs[i].id, TAG_DONE);
    if (err) {
        tell((const char *)AriErrorText(err));
        return;
    }
    keep_fmt(status_note, "Moved %s to %s", (ULONG)name, (ULONG)outputs[i].label);
    note_ticks = NOTE_TICKS;
    set_status();
}

static void gadget_up(ULONG gid, UWORD code)
{
    struct strip *s;
    ULONG v = 0;

    switch (gid) {
    case G_START:
        start_server();
        return;
    case G_CHOOSER:
        select_output(code);
        return;
    case G_RELEASE:
        if (n_outputs)
            send_error(AriSetAttrs(outputs[sel].id, ARIA_Release,
                                   outputs[sel].state != ARIS_RELEASED, TAG_DONE));
        return;
    case G_MASTER:
        send_master_gain(FALSE);
        return;
    case G_MASTER_VAL:
        set_gadget(master, SLIDER_Level, 100);
        send_master_gain(TRUE);
        return;
    case G_MASTER_MUTE:
        GetAttr(GA_Selected, master_mute, &v);
        if (n_outputs)
            send_error(AriSetAttrs(outputs[sel].id, ARIA_Mute, v != 0, TAG_DONE));
        return;
    case G_SCROLLER:
        GetAttr(SCROLLER_Top, scroller, &v);
        scroll_to((LONG)v);
        return;
    }
    if (gid < 64 || SGID_STRIP(gid) >= n_strips)
        return;
    s = &strips[SGID_STRIP(gid)];
    if (!s->id)
        return;
    switch (SGID_KIND(gid)) {
    case K_GAIN:    send_gain(s, FALSE); break;
    case K_PAN:     send_pan(s, FALSE); break;
    case K_GAINVAL: set_gadget(s->gain, SLIDER_Level, 100); send_gain(s, TRUE); break;
    case K_PANVAL:  set_gadget(s->pan, SLIDER_Level, 0); send_pan(s, TRUE); break;
    case K_MUTE:
        GetAttr(GA_Selected, s->mute, &v);
        s->muted = v != 0;
        send_error(AriSetAttrs(s->id, ARIA_Mute, s->muted, TAG_DONE));
        break;
    default:
        return;
    }
    if (SGID_KIND(gid) != K_MUTE || cur != (LONG)(first + SGID_STRIP(gid)))
        set_current(first + SGID_STRIP(gid));
}

/* A key in the window: the strips' keyboard (design, 4.1). */
static void raw_key(UBYTE code)
{
    struct InputEvent *ie = NULL;
    UWORD qual = 0;
    BOOL shift, alt;
    struct strip *s;

    GetAttr(WINDOW_InputEvent, winobj, (ULONG *)&ie);
    if (ie)
        qual = ie->ie_Qualifier;
    shift = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
    alt = (qual & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) != 0;
    switch (code) {
    case RK_WHEEL_UP:
    case RK_WHEEL_LEFT:
        scroll_to((LONG)first - 1);
        return;
    case RK_WHEEL_DOWN:
    case RK_WHEEL_RIGHT:
        scroll_to((LONG)first + 1);
        return;
    case RK_HELP:
        help();
        return;
    }
    if (!notify)
        return;
    if (ie && !alt && !(qual & (IEQUALIFIER_CONTROL | IEQUALIFIER_LCOMMAND |
                                 IEQUALIFIER_RCOMMAND))) {
        struct InputEvent copy = *ie;
        UBYTE ch = 0;

        copy.ie_NextEvent = NULL;
        if (MapRawKey(&copy, (STRPTR)&ch, 1, NULL) == 1 && (ch == 'o' || ch == 'O')) {
            /* The output: the next, or with Shift the previous. */
            if (n_outputs)
                select_output(shift ? (sel + n_outputs - 1) % n_outputs
                                    : (sel + 1) % n_outputs);
            return;
        }
    }
    if (!n_streams)
        return;
    switch (code) {
    case RK_LEFT:
        if (alt && (s = current_strip()))
            nudge_pan(s, shift ? -25 : -5);
        else
            set_current(cur - 1);
        break;
    case RK_RIGHT:
        if (alt && (s = current_strip()))
            nudge_pan(s, shift ? 25 : 5);
        else
            set_current(cur + 1);
        break;
    case RK_UP:
        if ((s = current_strip()))
            nudge_gain(s, shift ? 10 : 1);
        break;
    case RK_DOWN:
        if ((s = current_strip()))
            nudge_gain(s, shift ? -10 : -1);
        break;
    case RK_SPACE:
        if ((s = current_strip()))
            toggle_mute(s);
        break;
    case RK_BACKSPACE:
        if ((s = current_strip()))
            reset_strip(s);
        break;
    }
}

/* Handles the window's input; FALSE to quit. Hiding closes the window. */
static BOOL window_input(void)
{
    ULONG result;
    UWORD code;
    BOOL hide = FALSE, quit = FALSE;

    while (winobj && !dirty &&
           (result = DoMethod(winobj, WM_HANDLEINPUT, (ULONG)&code)) != WMHI_LASTMSG) {
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            hide = TRUE;
            break;
        case WMHI_GADGETUP:
            gadget_up(result & WMHI_GADGETMASK, code);
            break;
        case WMHI_NEWSIZE:
            resized();
            break;
        case WMHI_RAWKEY:
            if (!(result & 0x80))
                raw_key(result & WMHI_KEYMASK);
            break;
        case WMHI_MENUPICK:
            while (code != MENUNULL) {
                struct MenuItem *item = ItemAddress(menus, code);
                ULONG data;
                struct strip *s;

                if (!item)
                    break;
                data = (ULONG)GTMENUITEM_USERDATA(item);
                switch (data) {
                case M_ABOUT: about(); break;
                case M_HIDE:  hide = TRUE; break;
                case M_QUIT:  quit = TRUE; break;
                case M_USE:   keep(FALSE); break;
                case M_SAVE:  keep(TRUE); break;
                case M_MUTE:  if ((s = current_strip())) toggle_mute(s); break;
                case M_RESET: if ((s = current_strip())) reset_strip(s); break;
                default:
                    if (data >= M_MOVE && (s = current_strip()))
                        move_stream(s, data - M_MOVE);
                    break;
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
            if (id == HK_POP) {
                if (!win)
                    open_window();
                else
                    WindowToFront(win);
            } else if (id == HK_RELEASE && notify) {
                toggle_release();
            }
        } else if (type == CXM_COMMAND) {
            switch (id) {
            case CXCMD_DISABLE:   ActivateCxObj(broker, FALSE); break;
            case CXCMD_ENABLE:    ActivateCxObj(broker, TRUE); break;
            case CXCMD_APPEAR:
            case CXCMD_UNIQUE:    if (!win) open_window(); else WindowToFront(win); break;
            case CXCMD_DISAPPEAR: close_window(); break;
            case CXCMD_KILL:      run = FALSE; break;
            }
        }
    }
    return run;
}

static void guide_input(void)
{
    struct AmigaGuideMsg *m;

    while (guide && (m = GetAmigaGuideMsg(guide)))
        ReplyAmigaGuideMsg(m);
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
            char msg[160];

            keep_fmt(msg, "%s %ld or later is missing.\nAriMixer needs ReAction: AmigaOS 3.2, "
                     "or 3.5/3.9 with its classes.\nARI itself runs on 3.0; AriCtl works there.",
                (ULONG)class_names[i], (LONG)CLASS_VERSION);
            tell(msg);
            return FALSE;
        }
    }
    gauge_vertical = FuelGaugeBase->lib_Version >= 47;
    meter_class = MakeClass(NULL, NULL, FUELGAUGE_GetClass(), 0, 0);
    if (!meter_class) {
        tell("out of memory");
        return FALSE;
    }
    meter_class->cl_Dispatcher.h_Entry = (HOOKFUNC)meter_dispatch;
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
    const char *rel = (const char *)ArgString((CONST_STRPTR *)tt, (STRPTR)"RELEASEKEY", NULL);
    CxObj *k;
    LONG err = 0;

    popkey = (const char *)ArgString((CONST_STRPTR *)tt, (STRPTR)"CX_POPKEY",
                                     (STRPTR)"ctrl alt m");
    nb.nb_Pri = (BYTE)ArgInt((CONST_STRPTR *)tt, (STRPTR)"CX_PRIORITY", 0);
    nb.nb_Port = cx_port;
    broker = CxBroker(&nb, &err);
    if (!broker)
        return FALSE;           /* already running: that one is shown */
    if ((k = hotkey(popkey, HK_POP)))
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

/* The screen font, or Topaz 8 when the screen font would not fit the
 * window on the screen (the style guide's fallback). */
static void pick_font(void)
{
    font = screen->RastPort.Font;
    if (font->tf_XSize * 80 > screen->Width ||
        font->tf_YSize * 26 > screen->Height - screen->BarHeight) {
        topaz = OpenFont(&topaz_attr);
        if (topaz) {
            font = topaz;
            text_attr = &topaz_attr;
        }
    }
}

/* ReAction lays a window out recursively on the caller's stack, which from
 * a Shell is 4 KB: libnix's startup swaps to one this big when the given
 * stack is smaller. The variable alone links nothing: tools/CMakeLists.txt
 * pulls libnix's swap code in (docs/stack.md). */
unsigned long __stack = STACK_SIZE;

int main(int argc, char **argv)
{
    char **tt = NULL;
    int rc = RETURN_FAIL;
    BOOL run = TRUE;

    from_wb = argc == 0;
    NewList(&labels);
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 39);
    GadToolsBase = OpenLibrary((STRPTR)"gadtools.library", 39);
    CxBase = OpenLibrary((STRPTR)"commodities.library", 37);
    IconBase = OpenLibrary((STRPTR)"icon.library", 37);
    KeymapBase = OpenLibrary((STRPTR)"keymap.library", 37);
    if (!IntuitionBase || !GfxBase || !GadToolsBase || !CxBase || !IconBase || !KeymapBase) {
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
    dri = screen ? GetScreenDrawInfo(screen) : NULL;
    if (!visual || !dri) {
        tell("cannot use the screen");
        goto done;
    }
    pick_font();
    connect();
    if (yes((const char *)ArgString((CONST_STRPTR *)tt, (STRPTR)"CX_POPUP", (STRPTR)"YES")) &&
        !open_window())
        tell("cannot open the window");
    start_timer(100000);

    while (run) {
        ULONG wsig = 0, gsig = 0, sigs;

        if (winobj)
            GetAttr(WINDOW_SigMask, winobj, &wsig);
        if (guide)
            gsig = AmigaGuideSignal(guide);
        sigs = Wait(wsig | gsig | (1UL << notify_port->mp_SigBit) |
                    (1UL << timer_port->mp_SigBit) | (1UL << cx_port->mp_SigBit) |
                    SIGBREAKF_CTRL_C);
        if (sigs & SIGBREAKF_CTRL_C)
            run = FALSE;
        if (sigs & gsig)
            guide_input();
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
            if (!notify && connect()) {
                sel = ~0UL;
                trimmed = FALSE;
                dirty = TRUE;
            }
            if (win && notify && !dirty) {
                tick();
                read_meters();
            }
            start_timer(notify ? 100000 : 1000000);
        }
        if (run && dirty && win)
            open_window();
    }
    rc = RETURN_OK;

done:
    close_window();
    if (guide)
        CloseAmigaGuide(guide);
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
    if (topaz)
        CloseFont(topaz);
    if (dri)
        FreeScreenDrawInfo(screen, dri);
    if (visual)
        FreeVisualInfo(visual);
    if (screen)
        UnlockPubScreen(NULL, screen);
    if (tt)
        ArgArrayDone();
    if (AmigaGuideBase)
        CloseLibrary(AmigaGuideBase);
    if (AriBase)
        CloseLibrary(AriBase);
    if (meter_class)
        FreeClass(meter_class);
    {
        ULONG i;

        for (i = sizeof(classes) / sizeof(classes[0]); i-- > 0;)
            if (*classes[i])
                CloseLibrary(*classes[i]);
    }
    if (WorkbenchBase)
        CloseLibrary(WorkbenchBase);
    if (KeymapBase)
        CloseLibrary(KeymapBase);
    if (IconBase)
        CloseLibrary(IconBase);
    if (CxBase)
        CloseLibrary(CxBase);
    if (GadToolsBase)
        CloseLibrary(GadToolsBase);
    if (GfxBase)
        CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase)
        CloseLibrary((struct Library *)IntuitionBase);
    return rc;
}
