/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * The audio mode requester of ARI's ahi.device (AHI_AllocAudioRequestA(),
 * AHI_AudioRequestA(), AHI_FreeAudioRequest()), in GadTools so that it runs
 * on OS 3.0 and later: a list of the modes, a rate gadget when the program
 * asks for one, OK and Cancel.
 *
 * Not done: the information window (AHIR_InitialInfoOpened is ignored and
 * ahiam_InfoOpened is FALSE), the locale (English only), and sharing the
 * parent window's IDCMP port (the requester always has its own, so
 * AHIR_IntuiMsgFunc is never called).
 */

#include <string.h>

#include <dos/dos.h>
#include <exec/memory.h>
#include <graphics/text.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/utility.h>

#include "ahi_internal.h"

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Library *GadToolsBase;

/* Opened once, when the device is, so that requesters in two programs at
 * once do not close each other's libraries. */
BOOL ahi_req_init(void)
{
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 39);
    GadToolsBase = OpenLibrary((STRPTR)"gadtools.library", 39);
    return IntuitionBase && GfxBase && GadToolsBase;
}

void ahi_req_exit(void)
{
    if (GadToolsBase)
        CloseLibrary(GadToolsBase);
    if (GfxBase)
        CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase)
        CloseLibrary((struct Library *)IntuitionBase);
    GadToolsBase = NULL;
    GfxBase = NULL;
    IntuitionBase = NULL;
}

enum { G_LIST = 1, G_FREQ, G_OK, G_CANCEL };

#define MAX_ROWS    8
#define MAX_ENTRIES 16      /* the modes, and the default */

/* The requester. The program holds the public part; the tags it gave stay
 * in effect for each use until it gives them again. */
struct req {
    struct AHIAudioModeRequester pub;
    struct Window *window;
    struct Screen *screen;
    const char *pubscreen;
    BOOL sleep;
    struct TextAttr *textattr;
    const char *title, *pos_text, *neg_text;
    LONG left, top;
    BOOL have_pos;
    ULONG init_id, init_freq;
    BOOL do_freq, do_default;
    struct Hook *filter_func;
    struct TagItem *filter_tags;
};

static void req_tags(struct req *r, struct TagItem *tags)
{
    struct TagItem *ti;

    for (ti = tags; (ti = NextTagItem(&tags)) != NULL;) {
        switch (ti->ti_Tag) {
        case AHIR_Window: r->window = (struct Window *)ti->ti_Data; break;
        case AHIR_Screen: r->screen = (struct Screen *)ti->ti_Data; break;
        case AHIR_PubScreenName: r->pubscreen = (const char *)ti->ti_Data; break;
        case AHIR_SleepWindow: r->sleep = ti->ti_Data != 0; break;
        case AHIR_UserData: r->pub.ahiam_UserData = (APTR)ti->ti_Data; break;
        case AHIR_TextAttr: r->textattr = (struct TextAttr *)ti->ti_Data; break;
        case AHIR_TitleText: r->title = (const char *)ti->ti_Data; break;
        case AHIR_PositiveText: r->pos_text = (const char *)ti->ti_Data; break;
        case AHIR_NegativeText: r->neg_text = (const char *)ti->ti_Data; break;
        case AHIR_InitialLeftEdge: r->left = (WORD)ti->ti_Data; r->have_pos = TRUE; break;
        case AHIR_InitialTopEdge: r->top = (WORD)ti->ti_Data; r->have_pos = TRUE; break;
        case AHIR_InitialAudioID: r->init_id = ti->ti_Data; break;
        case AHIR_InitialMixFreq: r->init_freq = ti->ti_Data; break;
        case AHIR_DoMixFreq: r->do_freq = ti->ti_Data != 0; break;
        case AHIR_DoDefaultMode: r->do_default = ti->ti_Data != 0; break;
        case AHIR_FilterFunc: r->filter_func = (struct Hook *)ti->ti_Data; break;
        case AHIR_FilterTags: r->filter_tags = (struct TagItem *)ti->ti_Data; break;
        default: break;     /* the size, the info window, the IDCMP: not used */
        }
    }
}

struct AHIAudioModeRequester *ahi_req_alloc(struct TagItem *tags)
{
    struct req *r = AllocVec(sizeof(*r), MEMF_PUBLIC | MEMF_CLEAR);

    if (!r)
        return NULL;
    r->init_id = AHI_INVALID_ID;
    r->init_freq = 0;
    req_tags(r, tags);
    r->pub.ahiam_AudioID = AHI_INVALID_ID;
    return &r->pub;
}

void ahi_req_free(struct AHIAudioModeRequester *req)
{
    if (req)
        FreeVec(req);
}

/* The entries of the list: the default, then each mode that passes the
 * program's filters. */
struct entry {
    struct Node node;
    ULONG id;
};

static ULONG build_list(struct req *r, struct List *list, struct entry *e)
{
    ULONG n = 0, i;

    list->lh_Head = (struct Node *)&list->lh_Tail;
    list->lh_Tail = NULL;
    list->lh_TailPred = (struct Node *)&list->lh_Head;
    if (r->do_default) {
        e[n].node.ln_Name = (char *)"Default";
        e[n].id = AHI_DEFAULT_ID;
        AddTail(list, &e[n++].node);
    }
    for (i = 0; i < ahi_mode_count() && n < MAX_ENTRIES; i++) {
        struct ahi_mode_info mi;

        ahi_mode_info(i, &mi);
        if (r->filter_tags && !ahi_mode_fits(i, r->filter_tags))
            continue;
        if (r->filter_func && !(call_hook(r->filter_func, &r->pub, (APTR)mi.id) & 0xffff))
            continue;
        e[n].node.ln_Name = (char *)mi.name;
        e[n].id = mi.id;
        AddTail(list, &e[n++].node);
    }
    return n;
}

#define MAX_RATES 16

/* "44100 Hz" for each rate the device offers. */
static void rate_labels(char buf[MAX_RATES][12], const char *labels[MAX_RATES + 1])
{
    ULONG n = ahi_freq_count(), i;

    if (n > MAX_RATES)
        n = MAX_RATES;
    for (i = 0; i < n; i++) {
        ULONG hz = ahi_freq(i), d = 10000;
        char *p = buf[i];
        int started = 0;

        for (; d; d /= 10) {
            if (hz / d || started || d == 1) {
                *p++ = (char)('0' + (hz / d) % 10);
                started = 1;
            }
        }
        strcpy(p, " Hz");
        labels[i] = buf[i];
    }
    labels[n] = NULL;
}

BOOL ahi_req_run(struct AHIAudioModeRequester *req, struct TagItem *tags)
{
    struct req *r = (struct req *)req;
    struct List list;
    struct entry entries[MAX_ENTRIES];
    char rate_buf[MAX_RATES][12];
    const char *rate_lbl[MAX_RATES + 1];
    LONG ox, oy;
    struct Screen *scr = NULL;
    struct Window *win = NULL;
    struct Gadget *glist = NULL, *gad, *lv = NULL;
    struct NewGadget ng;
    struct MsgPort *port;
    struct Requester sleeper;
    struct RastPort rp;
    struct TextFont *font = NULL;
    struct TextAttr ta, *tap;
    APTR vi = NULL;
    ULONG n, sel, freq_sel = 0, i, rows;
    LONG fh, cw, lv_w, lv_h, bw, by, inner_w, inner_h, left, top;
    BOOL locked = FALSE, slept = FALSE, ok = FALSE, done = FALSE;
    ULONG pr_sec = 0, pr_mic = 0;
    LONG err = 0;
    const char *pos = "OK", *neg = "Cancel";

    if (!r) {
        SetIoErr(ERROR_NO_FREE_STORE);
        return FALSE;
    }
    req_tags(r, tags);
    if (r->pos_text)
        pos = r->pos_text;
    if (r->neg_text)
        neg = r->neg_text;

    n = build_list(r, &list, entries);
    if (!n) {
        SetIoErr(ERROR_NO_MORE_ENTRIES);
        return FALSE;
    }
    if (!IntuitionBase || !GfxBase || !GadToolsBase) {
        err = ERROR_NO_FREE_STORE;
        goto out;
    }

    if (r->screen)
        scr = r->screen;
    else if (r->pubscreen && (scr = LockPubScreen((STRPTR)r->pubscreen)) != NULL)
        locked = TRUE;
    else if (r->window)
        scr = r->window->WScreen;
    else if ((scr = LockPubScreen(NULL)) != NULL)
        locked = TRUE;
    if (!scr) {
        err = ERROR_NO_FREE_STORE;
        goto out;
    }

    /* The font, and the size of everything in it. */
    tap = r->textattr ? r->textattr : scr->Font;
    ta = *tap;
    font = OpenFont(&ta);
    InitRastPort(&rp);
    if (font)
        SetFont(&rp, font);
    else
        SetFont(&rp, scr->RastPort.Font);
    fh = rp.Font->tf_YSize;
    cw = TextLength(&rp, (STRPTR)"M", 1);
    lv_w = TextLength(&rp, (STRPTR)"ARI:HiFi 16 bit stereo++", 24) + 8 * cw;
    rows = n < MAX_ROWS ? n : MAX_ROWS;
    if (rows < 4)
        rows = 4;               /* room for the scroll arrows */
    lv_h = (LONG)rows * (fh + 2) + 8;
    {
        LONG pw = TextLength(&rp, (STRPTR)pos, (LONG)strlen(pos)) + 4 * cw;
        LONG nw = TextLength(&rp, (STRPTR)neg, (LONG)strlen(neg)) + 4 * cw;

        bw = pw > nw ? pw : nw;
    }
    by = fh + 6;
    inner_w = lv_w + 2 * cw;
    if (2 * bw + 4 * cw > inner_w)
        inner_w = 2 * bw + 4 * cw;
    inner_h = lv_h + (r->do_freq ? by + 6 : 0) + by + 18;

    vi = GetVisualInfoA(scr, NULL);
    if (!vi || !CreateContext(&glist)) {
        err = ERROR_NO_FREE_STORE;
        goto out;
    }
    gad = glist;
    rate_labels(rate_buf, rate_lbl);
    /* Gadget positions are from the window's corner: past its border and
     * title bar. */
    ox = scr->WBorLeft;
    oy = scr->WBorTop + scr->Font->ta_YSize + 1;
    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr = tap;
    ng.ng_VisualInfo = vi;

    /* Which entry starts selected. */
    sel = ~0UL;
    for (i = 0; i < n; i++)
        if (entries[i].id == r->init_id)
            sel = i;

    ng.ng_LeftEdge = ox + cw;
    ng.ng_TopEdge = oy + 6;
    ng.ng_Width = inner_w - 2 * cw;
    ng.ng_Height = lv_h;
    ng.ng_GadgetID = G_LIST;
    ng.ng_Flags = 0;
    lv = gad = CreateGadget(LISTVIEW_KIND, gad, &ng, GTLV_Labels, (ULONG)&list,
                            GTLV_Selected, sel, GTLV_ShowSelected, 0, GTLV_ScrollWidth, 3 * cw,
                            TAG_DONE);
    top = 6 + lv_h + 6;
    if (r->do_freq) {
        freq_sel = ahi_freq_index(r->init_freq ? r->init_freq : ahi_freq(0));
        ng.ng_TopEdge = oy + top;
        ng.ng_Height = by;
        ng.ng_LeftEdge = ox + cw + TextLength(&rp, (STRPTR)"Rate", 4) + 2 * cw;
        ng.ng_Width = inner_w - (ng.ng_LeftEdge - ox) - cw;
        ng.ng_GadgetText = (UBYTE *)"Rate";
        ng.ng_GadgetID = G_FREQ;
        ng.ng_Flags = PLACETEXT_LEFT;
        gad = CreateGadget(CYCLE_KIND, gad, &ng, GTCY_Labels, (ULONG)rate_lbl,
                                 GTCY_Active, freq_sel, TAG_DONE);
        top += by + 6;
    }
    ng.ng_TopEdge = oy + top;
    ng.ng_Height = by;
    ng.ng_Width = bw;
    ng.ng_GadgetText = (UBYTE *)pos;
    ng.ng_GadgetID = G_OK;
    ng.ng_Flags = PLACETEXT_IN;
    ng.ng_LeftEdge = ox + cw;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);
    ng.ng_GadgetText = (UBYTE *)neg;
    ng.ng_GadgetID = G_CANCEL;
    ng.ng_LeftEdge = ox + inner_w - cw - bw;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);
    if (!gad) {
        err = ERROR_NO_FREE_STORE;
        goto out;
    }

    left = r->have_pos ? r->left : (scr->Width - (inner_w + scr->WBorLeft + scr->WBorRight)) / 2;
    top = r->have_pos ? r->top
                      : (scr->Height - (inner_h + scr->WBorTop + fh + 1 + scr->WBorBottom)) / 2;
    if (r->sleep && r->window) {
        InitRequester(&sleeper);
        if (Request(&sleeper, r->window)) {
            slept = TRUE;
            SetWindowPointer(r->window, WA_BusyPointer, TRUE, TAG_DONE);
        }
    }
    win = OpenWindowTags(NULL, WA_Left, left, WA_Top, top, WA_InnerWidth, inner_w,
                         WA_InnerHeight, inner_h,
                         WA_Title, (ULONG)(r->title ? r->title : "ARI audio mode"),
                         locked ? WA_PubScreen : WA_CustomScreen, (ULONG)scr,
                         WA_PubScreenFallBack, TRUE,
                         WA_Gadgets, (ULONG)glist, WA_DragBar, TRUE, WA_DepthGadget, TRUE,
                         WA_CloseGadget, TRUE, WA_Activate, TRUE, WA_SmartRefresh, TRUE,
                         WA_RMBTrap, TRUE,
                         WA_IDCMP, LISTVIEWIDCMP | BUTTONIDCMP | CYCLEIDCMP |
                                   IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW |
                                   IDCMP_VANILLAKEY | IDCMP_RAWKEY,
                         TAG_DONE);
    if (!win) {
        err = ERROR_NO_FREE_STORE;
        goto out;
    }
    port = win->UserPort;
    if (locked) {
        UnlockPubScreen(NULL, scr);
        locked = FALSE;
    }
    GT_RefreshWindow(win, NULL);

    while (!done) {
        struct IntuiMessage *im;

        WaitPort(port);
        while ((im = GT_GetIMsg(port)) != NULL) {
            ULONG class = im->Class, sec = im->Seconds, mic = im->Micros;
            UWORD code = im->Code;
            struct Gadget *g = im->IAddress;

            GT_ReplyIMsg(im);
            switch (class) {
            case IDCMP_CLOSEWINDOW:
                done = TRUE;
                break;
            case IDCMP_REFRESHWINDOW:
                GT_BeginRefresh(win);
                GT_EndRefresh(win, TRUE);
                break;
            case IDCMP_GADGETUP:
                if (g->GadgetID == G_LIST) {
                    /* A second click on the same entry is OK. */
                    if (sel == code && DoubleClick(pr_sec, pr_mic, sec, mic)) {
                        ok = TRUE;
                        done = TRUE;
                    }
                    sel = code;
                    pr_sec = sec;
                    pr_mic = mic;
                } else if (g->GadgetID == G_FREQ) {
                    freq_sel = code;
                } else if (g->GadgetID == G_OK) {
                    ok = sel != ~0UL;
                    if (ok)
                        done = TRUE;
                    else
                        DisplayBeep(scr);
                } else if (g->GadgetID == G_CANCEL) {
                    done = TRUE;
                }
                break;
            case IDCMP_VANILLAKEY:
                if (code == '\r' && sel != ~0UL) {
                    ok = TRUE;
                    done = TRUE;
                } else if (code == 0x1b) {
                    done = TRUE;
                }
                break;
            case IDCMP_RAWKEY:
                /* Up and down move through the list; with nothing selected,
                 * Down picks the first and Up the last. */
                if (code == 0x4c || code == 0x4d) {
                    ULONG to;

                    if (sel == ~0UL)
                        to = code == 0x4d ? 0 : n - 1;
                    else if (code == 0x4c)
                        to = sel > 0 ? sel - 1 : 0;
                    else
                        to = sel + 1 < n ? sel + 1 : n - 1;
                    sel = to;
                    GT_SetGadgetAttrs(lv, win, NULL, GTLV_Selected, sel, GTLV_MakeVisible, sel,
                                      TAG_DONE);
                }
                break;
            default:
                break;
            }
        }
    }

    r->pub.ahiam_LeftEdge = win->LeftEdge;
    r->pub.ahiam_TopEdge = win->TopEdge;
    r->pub.ahiam_Width = win->Width;
    r->pub.ahiam_Height = win->Height;
    r->pub.ahiam_InfoOpened = FALSE;
    if (ok) {
        r->pub.ahiam_AudioID = entries[sel].id;
        r->pub.ahiam_MixFreq = entries[sel].id == AHI_DEFAULT_ID ? AHI_DEFAULT_FREQ
                             : r->do_freq ? ahi_freq(freq_sel)
                             : r->init_freq;
        r->init_id = r->pub.ahiam_AudioID;      /* the next use starts here */
        if (r->do_freq && entries[sel].id != AHI_DEFAULT_ID)
            r->init_freq = r->pub.ahiam_MixFreq;
    }

out:
    if (win)
        CloseWindow(win);
    if (slept) {
        EndRequest(&sleeper, r->window);
        SetWindowPointer(r->window, TAG_DONE);
    }
    if (glist)
        FreeGadgets(glist);
    if (vi)
        FreeVisualInfo(vi);
    if (font)
        CloseFont(font);
    if (locked)
        UnlockPubScreen(NULL, scr);
    SetIoErr(ok ? 0 : err);
    return ok;
}
