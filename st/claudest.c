/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * ClaudeST - a Claude.ai client for the Atari ST, STE, TT and Falcon.
 *
 * A single GEM window: the sidebar on the left (New chat, Search, Chats,
 * Projects, Artifacts and the current list), the active conversation on
 * the right with an input line underneath. The machine talks a small
 * line protocol over TCP (STinG) to claude_bridge.py running
 * on any modern computer, which does the TLS/HTTP work against claude.ai.
 * See ../PROTOCOL.md.
 */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "tos.h"
#include "gem.h"
#include "sting.h"
#include "bidi.h"
#include "crash.h"
#include "help.h"
#include "av.h"
#include "alert.h"
#include "mbar.h"
#include "grect.h"
#include "popup.h"
#include "aboutbox.h"
#include "aboutline.h"
#include "iconify.h"
#include "clip.h"
#include "dd.h"
#include "bigbuf.h"
#include "fontsel.h"
#include "dialog.h"
#include "panebar.h"
#include "plat.h"
#include "text.h"
#include "offdraw.h"
#include "click.h"
#include "hebkey.h"
#include "arrowed.h"
#include "theme.h"
#include "filepick.h"
#include "tooltip.h"
#include "dlgbuild.h"
#include "settings.h"
#include "notify.h"
/* fontsel.h brings st/ui.h's names for the shared blocks' drawing calls;
   claudest.c's own fill(), frame() and so on take other arguments */
#undef fill
#undef frame
#undef hline
#undef line_col
#undef text_at
#undef clip_on
#undef clip_off
#undef st_ram
#undef font_sys_push
#undef font_sys_pop
#undef vdi_h
#undef gl_wchar
#undef gl_hchar
#include "icon.h"
#include "icon16.h"
#include "icon256.h"

/* copy at most n-1 characters and always end the string (ClaudeST's own;
   the shared C library has none) */
static void strlcpy_(char *d, const char *s, int n)
{
	while (n > 1 && *s) {
		*d++ = *s++;
		n--;
	}
	*d = 0;
}

/* the last release (tools/bump.py raises it); every build shows it */
#define VERSION "2.28"
#define APP_VERSION VERSION

/* ------------------------------------------------------------------ */
/* state                                                               */
/* ------------------------------------------------------------------ */

static short apid, phys;
short vh;				/* the VDI workstation (and the shared blocks', st/ui.h) */
short cw, ch;				/* character cell of the text font */
short sys_cw, sys_ch;			/* the system font's, as the AES uses it */
short cst_gl_wchar, cst_gl_hchar;	/* the same, for the shared blocks (st/ui.h) */
/* eye.c (common) names it itself, without st/ui.h */
extern short gl_hchar __attribute__((alias("cst_gl_hchar")));

/* the text font (Options > Font), as in EMail and ECal: font_id 1 is the
 * system font (font_pt 8 or 16: its 8x8 or 8x16 size; 0 the screen's
 * own), else a GDOS font at font_pt points */
static short font_id = 1, font_pt;
/* the text font's name, as CLAUDEST.INF keeps it (FONT=name,points, D43):
   "" the system font; the GDOS id is looked up from it at the start */
static char font_name[33];
static short cur_font_id = 1, cur_font_pt;	/* the font set now (set_font) */
static short set_font(short id, short pt);
static short gdos_fonts = -1;		/* GDOS fonts loaded; -1 not yet */
/* Hebrew in the system and bitmap fonts is the Atari character set's:
   the "Hebrew in fonts" setting went in 2.11 (17 Nov 2026; HEBFONT=
   read once and dropped) */
/* Write a log (Options and Settings, LOG= in CLAUDEST.INF): CLAUDEST.LOG
   at the quit, only when on; off until the user ticks it (the guidelines,
   6.5: no log without its switch; 14 Nov 2026) */
static short log_on;
static short sysfsel;	/* Settings > General: "Use the system file selector" (5.12) */
/* how the current font gets Hebrew: */
#define HM_MAP     0			/* the Atari character set's (system and bitmap fonts) */
#define HM_UNICODE 1			/* a vector font's own, found by Unicode (NVDI 5) */
#define HM_SYSTEM  2			/* a vector font without them: the system font's */
static short heb_mode;
#define HW_NONE     0
#define HW_NOHEB    1			/* the font has no Hebrew letters */
#define HW_NOLOOKUP 2			/* the VDI can't look letters up (no NVDI 5) */
static short heb_why;
static unsigned short heb_idx[27];	/* HM_UNICODE: the font's index of each letter */
static void font_reselect(void);
static short ncolors;
short scr_w, scr_h;
short desk_x, desk_y, desk_w, desk_h, planes;	/* for the shared popup and About box */
static short win = -1;
static short wx, wy, ww, wh;		/* window work area */
static short quit;

/* layout */
static short sb_w;			/* sidebar width; -1 hidden */
static short sb_hidden;			/* the chat list hidden (Shift+^S, D45) */
static short sb_user;			/* width set by dragging the divider, 0 = auto */
static short over_divider;		/* mouse is over the divider (MU_M1) */
static short px, pw;			/* chat pane x / width */
static short title_h, input_h, row_h;
static short tx, ty, tw, th;		/* text area */
static short sx;			/* the sidebar's text */

/* x moved to a byte, left if it stays right of floor, else right: TOS
   1.04 draws text that starts on a byte 7 times as fast (5.4 ms against
   36.5 for 39 letters on an ST; the guidelines' Speed) */
static short on_byte(short x, short floor)
{
	short b = x & ~7;
	return b > floor ? b : b + 8;
}
static short rows, cols;
static short nav_y;			/* first nav row */
#define NNAV 6				/* New chat, Search, Chats, Code, Projects, Artifacts */
static short list_y, list_rows;		/* sidebar list */
static short status_y;

/* conversation text: paragraphs separated by '\n'.
 * "\x10R" starts a message header line (R = role), "\x11" a bold line. */
#define MK_HEADER 0x10
#define MK_BOLD   0x11
#define MK_GREY   0x12		/* a tool step, in grey as on claude.ai */
#define GREY_FX   0x40	/* not the VDI's: text() thins it to a dark grey (grey_fx) */
#define MK_CODE   0x13		/* a line of a code block, in blue */
#define MK_INL    0x14		/* starts or ends inline code, in red */

static char *tb;
static long tlen, tcap;

/* the open chat's files (f lines, Gateway 1.85 on): each a grey paragraph
   whose mark is at OFF in tb, saved by its ID with SAVE FILE and FETCH
   FILE (decided 9 Dec 2026: the files you attached and those Claude made) */
#define MAXFILES 24
static struct {
	long off;
	char id[16];
} cfile[MAXFILES];
static short ncfile;

typedef struct {
	long off;
	short len;
	u8 kind;
	u8 role;
} LINE;

#define L_TEXT   0
#define L_HEADER 1
#define L_BOLD   2
#define L_GREY   3
#define L_CODE   4
#define L_TYPE   0x0f
#define L_INL    0x20		/* the line starts inside inline code */
#define L_RTL    0x40		/* line of a right-to-left (Hebrew) paragraph */

static LINE *lines;
static short nlines, maxlines;
static short top_line;
static long reply_off = -1;	/* the streaming reply's "Claude" line in tb, else -1;
				   later the start of its newest burst (append) */
static long reply_at;		/* tos_ms() of its last text */
static long hdr_off;		/* begin_message's last header in tb */
static short last_slider_pos = -1, last_slider_size = -1;
static short slider_due;	/* the slider is set in a pass that draws nothing else */

/* sidebar list */
typedef struct {
	char id[40];
	char label[72];
	char pinned;
	char unread;		/* updated since last read: a dot in the margin */
	char state;		/* Code sessions: 'W' Claude works, 'A' it waits for you */
	char heading;		/* a date heading ("Today"), not an item */
} ITEM;

#define MAXITEMS 300
static short dot_pulse = 1;	/* the working dot's on or off half */
static ITEM items[MAXITEMS];
static short nitems, list_top;
static short lcur = -1;			/* keyboard cursor in the list */
static short menu_target = -1;		/* item the open popup menu acts on */
static short nav_pressed = -1;		/* top menu entry under a held mouse button */
static short list_loading;		/* a list was asked for and hasn't arrived */
static char notice[64];			/* a passing message from the bridge (N) */
static long notice_until;
static short title_cut;			/* the chat title didn't fit */
static short title_xr;			/* where the title area ends */
static short nav_pending = -1;		/* area chosen, its list not arrived yet */
static char list_kind[12] = "CHATS";
static char list_title[48] = "Recents";
static char cur_id[40];
static short fresh = 1;			/* just started: nothing opened yet */
static char chat_title[80] = "New chat";
static char status[64] = "Waiting for the Gateway...";
static short busy;
static short online;
static short win_icon;			/* shown as ClaudeST's icon (WM_ICONIFY) */
static short norm_x, norm_y, norm_w, norm_h;	/* where it was before */
static short usage_pct = -1;		/* session usage from the bridge's u line; -1: none */
static char usage_rst[12];		/* and the time until it resets, "2h 10m" */
static char usage_lbl[10] = "Session";	/* which limit it is: "Session", "Week" */

/* input line */
#define INMAX 1000
static char input[INMAX + 1];
static short inlen;
static short in_cur, in_start;		/* cursor and scroll position in input */
static short search_mode;
static short drop_list;		/* a late list that would refill the search pane */
/* typing in Hebrew (SI-1452): common's hebkey.c, the family's one
   keyboard (hebrew_kbd, key_char, set_hebrew_kbd; guideline 1.2) */

/* "move to project" picker, filled by the bridge (Q/J/W) */
#define PICKMAX 20
static char pick_id[PICKMAX][40];
static char pick_label[PICKMAX][44];
static short npick;
static char pick_chat[40];
static short pick_x;

/* saving an artifact: SAVE -> F <name> -> file selector -> FETCH -> D.. G */
static char save_id[40];
static const char *save_kind = "ARTIFACT";	/* or FILE, a file of the chat */
static short save_fd = -1;
static long save_bytes;

/* disk work in big pieces (the guidelines, 6.5): Save to disk gathers the
   file in memory and writes it in one go, Attach reads 16 KB (68000) or
   32 KB (68030 and up) at a time. The memory is big_alloc's, TT RAM when
   the machine has it; with too little free, this buffer, 4 KB: at 16 KB it
   held back memory the AES needs (1.68 on a 4 MB Falcon with NVDI and four
   accessories left too little to drop the Desk menu; the hub, 27 Oct 2026) */
#define DISK_BUF (4L * 1024)
static char disk_buf[DISK_BUF];
static char *save_buf;			/* what is gathered, save_len of save_cap */
static long save_cap, save_len;
static char save_path[160];

/* dirty regions */
#define D_SIDEBAR 1
#define D_TITLE   2
#define D_TEXT    4
#define D_INPUT   8
#define D_STATUS  16
#define D_LIST    32		/* the list only, not the menu above it */
#define D_WORDS   64		/* the status line's words only (a phase) */
#define D_DOT     256		/* a working row's dot only, as it pulses (dot_row) */
#define D_LOAD    512		/* the progress bar of a chat being opened only (draw_loadbar) */
/* the whole window, its frame, header and status too: uncovered, resized
   or new. D_ALL alone is its four parts, each in its own area: a new chat
   or another area of the sidebar (F2: an ST's 320 ms whole, the status
   and header unchanged; the guidelines' Speed, 300 ms) */
#define D_WHOLE   128
#define D_ALL     15
static short dirty;
static short text_dirty_row = 0x7fff;	/* first text row needing redraw */
/* what each row of the text pane shows (draw_text keeps it, blit_scroll
   moves it): flush_dirty then draws only rows whose line changed, and a
   line that grew (a reply arriving) only from where it changed */
#define SHOWN_MAX 128
static struct {
	long off;		/* -1: not known (as good as changed) */
	short len;
	u8 kind, role;
	u8 stale;		/* the buffer's text was replaced since: the same
				   offset may hold other text, so sum decides */
	u16 sum;		/* while stale: row_sum of the text it showed */
} shown[SHOWN_MAX];
static short text_diff;			/* draw_text: rows as shown are left alone */
static short pending_scroll;		/* lines auto-scrolled since last redraw */
/* a chat or session opened: its text taken in undrawn (open_wait until its
   R, then opening) and shown at its end in one pass once it is all in (the
   bridge's S, or Y when a reply goes on): 2 Dec 2026, a session's history
   had been drawn and scrolled piece by piece for 20 seconds */
static short open_wait, opening;
/* a chat or session being opened: how far it has come, from the bridge's
   l lines (Gateway 2.2 on): reading it from claude.ai, then its coming
   over the network. 0 total: no bar (decided 16 Dec 2026) */
static long load_done, load_total;
static char load_cap[40];

/* the link to the bridge: TCP through STinG (the serial cable went in
   2.3, 9 Nov 2026: networking only) */
static u32 tcp_ip;
static u16 tcp_port = 2323;
static short tcp_cn = -1;
static long next_connect;
static short tcp_opening = -1;		/* a connection being opened */
static long opening_until;
static char txbuf[1200];
static short txlen;

/* files attached to the next message (the bridge holds their data);
   as many as claude.ai takes in a chat */
#define MAXATT 20
static char att_name[MAXATT][14];

/* New chat, Search chats, Attach file... and Account... while Claude
   replies too (decided 6 Dec 2026; they were greyed, D19, from before the
   bridge took a line from the Atari during a reply). New chat and Account
   empty the pane: what the bridge still sends of the reply before goes by
   unshown, its lines until the reply's end (Y 0), then its title and id
   until that command's end (S) */
static short drop_old;

/* a file chosen while a chat's reply comes in waits for its end: the
   bridge reads nothing from the Atari until then (a Code session's reply
   it leaves at once), and a big file's lines would fill the connection
   both ways. Return waits for them too, so the message takes them */
static char held[MAXATT][128];
static short held_n, held_send, open_code;

static short natt;

static char rxline[1200];
static short rxlen;
static long ticks, last_hello;
/* the heartbeat: with the gateway quiet for a while, PING; no answer
   in time and it is taken as gone. Only with a bridge that answers
   (it says so with a p line after HELLO) */
#define PING_QUIET 30000L		/* ms without a line either way */
#define PING_WAIT  20000L		/* ms for the answer */
static char can_ping;
static u32 last_rx, last_tx, ping_at;

/* Claude model and effort, offered by the bridge (O/V/U/K lines) */
#define NMODEL 12
#define NEFFORT 6
static char mod_id[NMODEL][28], mod_lab[NMODEL][20];
static char eff_id[NEFFORT][8], eff_lab[NEFFORT][14];
static short nmodel, neffort;
static char cur_model[28], cur_effort[8];
static char pref_model[28], pref_effort[8];	/* the user's choice, kept in CLAUDEST.INF */
static short pref_sent;				/* sent to the bridge since HELLO */
static short chip_x0, chip_x1, chip_y;		/* the model chip in the title bar */

static void tx_cmd(const char *a, const char *b, const char *c);
static void show_picker(void);
static void choose_save_file(const char *name);
static void save_chunk(const char *hex, long size);
static void finish_save(void);
static void save_config(void);
static char home_dir[128];		/* CLAUDEST.PRG's own folder (app_dir) */

/* each step of the quit in CLAUDEST.LOG beside the program, written and
   closed at once, so a quit that bombs leaves the last step it reached
   (the hub, 10 Nov 2026: EFTP and EMail bombed at quit, a program that
   hooked a vector over the crash catcher; EFTP's quit_step). 0 starts the
   file afresh; ClaudeST keeps no other log of its own (the bridge's is
   on the Gateway) */
static void quit_step(const char *what)
{
	char path[160];
	long fh;
	/* the emulator's console too, only with NATFEATS=1 (a rig's INF): row
	   5's ARAnyM rig takes "QUITSTEP out of the AES" as the clean quit
	   (--expect, common 915b6cd7; a bus error under MiNT shows only as an
	   XaAES alert) */
	strlcpy_(path, "QUITSTEP ", sizeof(path));
	strlcpy_(path + 9, what ? what : "ClaudeST " APP_VERSION " quits", sizeof(path) - 10);
	strcat(path, "\n");
	nf_debug(path);
	if (!log_on)
		return;
	strlcpy_(path, home_dir, sizeof(path));
	strlcpy_(path + strlen(path), "CLAUDEST.LOG", sizeof(path) - strlen(path));
	fh = what ? Fopen(path, 1) : -1;
	if (fh < 0)
		fh = Fcreate(path, 0);
	if (fh < 0)
		return;
	if (!what)
		what = "ClaudeST " APP_VERSION " quits";
	Fseek(0, (short)fh, 2);
	Fwrite((short)fh, strlen(what), what);
	Fwrite((short)fh, 2, "\r\n");
	Fclose((short)fh);
}
static void say_notice(const char *s);
static char *put_num(char *p, u16 v);

/* ------------------------------------------------------------------ */
/* menu bar (built in code, so no .RSC file is needed)                 */
/* ------------------------------------------------------------------ */

/* the commands of the menu bar */
enum {
	C_NONE, C_ABOUT, C_NEW, C_FIND, C_REF, C_QUIT, C_CUT, C_COPY, C_PASTE, C_ANSWER,
	C_ACCT, C_FONT, C_HELP, C_KEYS, C_SET, C_ATTACH, C_SIDEBAR, C_LOG
};

/* the menu bar, built by the AERA programs' shared builder
   (common/ui/mbar.c), so no .RSC file is needed */
static const MBAR_ITEM m_desk[] = {
	{ "About ClaudeST...", 0, C_ABOUT },
	{ 0, 0, 0 }
};
/* File keeps the program's commands; the chats' own are under Chat, New
   among them (the guidelines, 3.1; a tester, 27 Oct 2026). A
   one-window program lists Quit alone; ^U still quits (handle_key; D3) */
static const MBAR_ITEM m_file[] = {
	{ "Reconnect", "^R", C_REF },
	{ "-", 0, 0 },
	{ "Quit", "^Q", C_QUIT },
	{ 0, 0, 0 }
};
static const MBAR_ITEM m_edit[] = {
	{ "Cut", "^X", C_CUT },
	{ "Copy", "^C", C_COPY },
	{ "Paste", "^V", C_PASTE },
	{ "-", 0, 0 },
	{ "Copy Claude's answer", 0, C_ANSWER },
	{ 0, 0, 0 }
};
static const MBAR_ITEM m_chat[] = {
	{ "New chat", "^N", C_NEW },
	{ "Search chats", "^F", C_FIND },
	{ "Attach file...", "^O", C_ATTACH },
	{ "-", 0, 0 },
	/* "Show chat list" while it is hidden (set_sidebar): the same length,
	   so the item's text is changed in place (D45, 10 Nov 2026) */
	{ "Hide chat list", "\x01^S", C_SIDEBAR },
	{ 0, 0, 0 }
};
/* the account item, Settings, Font, a line, then the ticks (D6, D13;
   10 Nov 2026; the guidelines, 3.1: Write a log last) */
static const MBAR_ITEM m_opts[] = {
	{ "Account...", "F8", C_ACCT },
	{ "Settings...", "^,", C_SET },
	{ "Font...", 0, C_FONT },
	{ "-", 0, 0 },
	{ "Write a log", 0, C_LOG },
	{ 0, 0, 0 }
};
static const MBAR_ITEM m_help[] = {
	{ "ClaudeST help", "Help", C_HELP },
	{ "Keys...", 0, C_KEYS },
	{ 0, 0, 0 }
};
static const MBAR_TITLE bar[] = {
	{ " ClaudeST ", m_desk }, { " File ", m_file }, { " Edit ", m_edit }, { " Chat ", m_chat },
	{ " Options ", m_opts }, { " Help ", m_help }, { 0, 0 }
};
static MBAR mb;

/* Write a log's tick in Options, as log_on has it */
static void log_menu(void)
{
	short o = mbar_object(&mb, C_LOG);
	if (o >= 0)
		menu_icheck(mb.tree, o, log_on);
}

static void set_status(const char *s)
{
	crash_note(s);			/* for CRASH.LOG, should ClaudeST crash */
	strlcpy_(status, s, sizeof(status));
	dirty |= D_STATUS;
}

/* Work handed to the Gateway, in three phases on the status line (the
 * guidelines, 7.3; 7 Nov 2026): Sending (a file attached, a message
 * sent), Working (Claude thinking: the bridge's Y 1), Receiving (the reply
 * arriving: the bytes so far); then the status line's own words again.
 * The KB figure is drawn again only when it changed and 100 ms after the
 * last draw, so the line doesn't flicker or cost the reply its time. */
#define PH_NONE 0
#define PH_SEND 1
#define PH_WORK 2
#define PH_RECV 3
static short phase;
static long ph_bytes;			/* sent (PH_SEND) or received (PH_RECV) */
static short ph_kb = -1;		/* the KB last drawn */
static long ph_drawn;			/* tos_ms() of that draw */
static char ph_role;			/* the message being received: 'A' Claude's */
static long ph_since;			/* tos_ms() when the phase began */
static short ph_shown;			/* a phase is on the status line */

/* a phase changes only the words, never the ring or the dot: the words
   alone are drawn again (an ST's whole status area is 40 ms, too much for
   a reply's pieces). A phase is drawn once it has lasted 300 ms (the
   guidelines, 7.3: a shorter one need not be), from phase_due(): a short
   message sent, or a reply that starts at once, costs no drawing */
static void set_phase(short p)
{
	if (p != phase) {
		phase = p;
		ph_bytes = 0;
		ph_kb = -1;
		ph_since = tos_ms();
		if (p == PH_NONE && ph_shown)
			dirty |= D_WORDS;	/* the connection's words again */
		ph_shown = 0;
	}
}

static void phase_due(void)
{
	if (phase != PH_NONE && !ph_shown && tos_ms() - ph_since >= 300)
		dirty |= D_WORDS;
}

/* the KB figure again when it changed, once a second at most */
static void phase_bytes(long n)
{
	short kb;
	ph_bytes += n;
	kb = (short)((ph_bytes + 1023) >> 10 > 32000 ? 32000 : (ph_bytes + 1023) >> 10);
	if (ph_shown && kb != ph_kb && tos_ms() - ph_drawn >= 1000)
		dirty |= D_WORDS;
}

/* what the status line shows in `room` characters: a phase, else the
   connection's words. A phase in its full words where they fit, else in
   short ones (the ST's sidebar holds 14): "Sending 12 KB", "Thinking...",
   "Receiving 3 KB" */
static const char *status_text(char *t, short room)
{
	short kb, full;
	if (phase == PH_NONE || (!ph_shown && tos_ms() - ph_since < 300))
		return status;
	ph_shown = 1;
	if (phase == PH_WORK)
		return room >= 21 ? "Claude is thinking..." : "Thinking...";
	kb = (short)((ph_bytes + 1023) >> 10 > 32000 ? 32000 : (ph_bytes + 1023) >> 10);
	ph_kb = kb;
	ph_drawn = tos_ms();
	full = room >= (phase == PH_SEND ? 31 : 35);
	strcpy(t, phase == PH_SEND ? (full ? "Sending to the Gateway..." : "Sending") :
				     (full ? "Receiving from the Gateway..." : "Receiving"));
	if (ph_bytes) {
		strcat(t, " ");
		strcpy(put_num(t + strlen(t), (u16)kb), " KB");
	} else if (!full)
		strcat(t, "...");
	return t;
}

static void tcp_lost(short code)
{
	char msg[64];
	if (tcp_cn >= 0)
		sting_close(tcp_cn);
	tcp_cn = -1;
	online = 0;
	phase = PH_NONE;
	if (busy) {			/* no reply comes now */
		busy = 0;
		dirty |= D_TITLE | D_INPUT;
	}
	drop_old = 0;
	held_n = held_send = 0;
	strcpy(msg, "Offline: ");
	strlcpy_(msg + 9, sting_error(code), sizeof(msg) - 9);
	set_status(msg);
	next_connect = ticks + 125;	/* retry in ~5 s */
}

static void link_flush(void)
{
	short tries = 0;

	if (tcp_cn >= 0) {
		for (;;) {
			short r = sting_send(tcp_cn, txbuf, txlen);
			if (r == E_NORMAL)
				break;
			if (r != E_OBUFFULL || ++tries > 250) {
				tcp_lost(r);
				break;
			}
			{
				short m[8];
				AEVENT e;
				evnt_multi_(MU_TIMER, 0, 0, 0, 20, m, &e);
			}
		}
	}
	txlen = 0;
}

static void tx_byte(u8 c)
{
	if (txlen < (short)sizeof(txbuf))
		txbuf[txlen++] = c;
}

static void tx_str(const char *s)
{
	while (*s)
		tx_byte((u8)*s++);
}

/* send "A\tB\tC\n" (b and c may be NULL) */
static void tx_cmd(const char *a, const char *b, const char *c)
{
	tx_str(a);
	if (b) {
		tx_byte('\t');
		tx_str(b);
	}
	if (c) {
		tx_byte('\t');
		tx_str(c);
	}
	tx_byte('\n');
	link_flush();
	last_tx = tos_ms();
}

/* send "A\tB\tC\tD\n" */
static void tx_cmd4(const char *a, const char *b, const char *c, const char *d)
{
	tx_str(a);
	tx_byte('\t');
	tx_str(b);
	tx_byte('\t');
	tx_str(c);
	tx_byte('\t');
	tx_str(d);
	tx_byte('\n');
	link_flush();
	last_tx = tos_ms();
}

static void send_hello(void)
{
	pref_sent = 0;
	can_ping = 0;			/* until this bridge says it answers */
	ping_at = 0;
	if (natt) {		/* a new start: the bridge has no files now */
		natt = 0;
		dirty |= D_INPUT;
	}
	tx_cmd("HELLO", "1", APP_VERSION);
	last_hello = ticks;
}

/* ------------------------------------------------------------------ */
/* text buffer and word wrap                                           */
/* ------------------------------------------------------------------ */

#include "textwrap.h"	/* add_line ... rewrap_all */

static short at_bottom(void)
{
	return top_line + rows >= nlines;
}

static void clamp_top(void)
{
	if (top_line > nlines - rows)
		top_line = nlines - rows;
	if (top_line < 0)
		top_line = 0;
}

static void mark_text_from_line(short li)
{
	short r = li - top_line;
	if (r < 0)
		r = 0;
	if (r < text_dirty_row)
		text_dirty_row = r;
	dirty |= D_TEXT;
}

/* only the line's new characters need drawing: it is left to right, with
   no inline code (whose marks take no column), and not bold (whose
   letters reach a pixel into the next one's cell), and not yours (right-
   aligned: it moves left as it grows) */
static short grows_plainly(short li)
{
	LINE *l = &lines[li];
	const char *t = tb + l->off;
	short type = l->kind & L_TYPE;
	return l->role != 'U' && type != L_HEADER && type != L_BOLD && !(l->kind & (L_RTL | L_INL)) &&
	       !memchr(t, MK_INL, l->len) && !bidi_has_rtl(t, l->len);
}

/* the text at the buffer's offsets may be another now: a row whose line
   has the same offset is left as it is only if its text is the same
   (draw_text compared offsets alone, so a cleared chat's "Loading...",
   where the old text's line had been, left that line on the screen:
   10 Nov 2026) */
static u16 row_sum(long off, short len)
{
	const u8 *t = (const u8 *)tb + off;
	u16 h = 0;
	short i;
	for (i = 0; i < len; i++)
		h = (u16)((h << 3 | h >> 13) ^ t[i]);
	return h;
}

/* before the text changes: what each row shows, summed while it is still
   in the buffer (only here, not at each draw: the ST's page scroll) */
static void forget_shown(void)
{
	short r;
	for (r = 0; r < SHOWN_MAX; r++) {
		if (shown[r].off >= 0 && !shown[r].stale && shown[r].off + shown[r].len <= tlen)
			shown[r].sum = row_sum(shown[r].off, shown[r].len);
		else if (shown[r].off >= 0 && !shown[r].stale)
			shown[r].off = -1;	/* not in the buffer: as good as changed */
		shown[r].stale = 1;
	}
}

/* drop the oldest half of the conversation when the buffer fills up */
static void trim_buffer(void)
{
	long cut = tlen / 2;
	while (cut < tlen && tb[cut] != '\n')
		cut++;
	if (cut >= tlen)
		cut = tlen;
	else
		cut++;
	forget_shown();
	memmove(tb, tb + cut, tlen - cut);
	tlen -= cut;
	{
		short i, k = 0;
		for (i = 0; i < ncfile; i++)
			if (cfile[i].off >= cut) {
				cfile[k] = cfile[i];
				cfile[k++].off -= cut;
			}
		ncfile = k;
	}
	reply_off = reply_off >= cut ? reply_off - cut : -1;
	rewrap_all();
	top_line = nlines;
	clamp_top();
	text_dirty_row = 0;
	dirty |= D_TEXT;
}

/* the line the streaming reply starts on, else -1 */
static short reply_line(void)
{
	short li = nlines;
	if (reply_off < 0)
		return -1;
	while (li > 0)
		if (lines[--li].off <= reply_off)
			return li;
	return -1;
}

static void append(const char *s, short n)
{
	short follow = at_bottom(), li;

	if (tlen + n + 4 >= tcap || nlines >= maxlines - 50)
		trim_buffer();
	/* text after a pause of 1.5 s (a Claude Code session's next step) is
	   a burst of its own: shown as it comes, the scroll stopping only at
	   its own first line, not the reply's (2 Dec 2026: a session working
	   for minutes stopped scrolling once its reply filled a page). A
	   reply streamed without pauses keeps its start */
	if (reply_off >= 0) {
		long now = tos_ms();
		if (follow && now - reply_at >= 1500)
			reply_off = tlen;
		reply_at = now;
	}
	memcpy(tb + tlen, s, n);
	tlen += n;
	li = wrap_tail();
	if (follow) {
		short old = top_line, rl = reply_line();
		top_line = nlines - rows;
		/* a streaming reply scrolls only until its first line is at the
		   top: the rest fills in below, read from its start (1 Dec 2026),
		   never scrolled back from where you are */
		if (rl >= 0 && top_line > rl)
			top_line = rl > old ? rl : old;
		clamp_top();
		if (top_line > old) {
			/* rows already marked dirty moved up with the scroll */
			short d = top_line - old;
			pending_scroll += d;
			if (text_dirty_row != 0x7fff)
				text_dirty_row = text_dirty_row > d ? text_dirty_row - d : 0;
		}
	}
	mark_text_from_line(li);
}

static void clear_text(void)
{
	forget_shown();
	tlen = 0;
	ncfile = 0;
	nlines = 0;
	top_line = 0;
	reply_off = -1;
	text_dirty_row = 0;
	dirty |= D_TEXT;
}

static void begin_message(char role)
{
	char hdr[4];
	if (tlen > 0) {
		if (tb[tlen - 1] != '\n')
			append("\n", 1);
		append("\n", 1);
	}
	if (role == 'X')	/* a page (Account): its own headings, no label */
		return;
	hdr_off = tlen;
	hdr[0] = MK_HEADER;
	hdr[1] = role;
	hdr[2] = '\n';
	append(hdr, 3);
}

/* ------------------------------------------------------------------ */
/* drawing                                                             */
/* ------------------------------------------------------------------ */

static short clip[4];			/* current clip rect x1,y1,x2,y2 */

static short row_visible(short y1, short y2)
{
	return y2 >= clip[1] && y1 <= clip[3];
}

/* a solid box: common's scr_fill (the guidelines' Speed) where the CPU
   wins (scr_cpu_wins: TOS's own screen and a 68000), pens 0 and 1, cut to
   text_clip's clip as the VDI's is; other pens, a 68030 (whose TOS fills
   as fast) and NVDI, vr_recfl as before. A solid fill is the same in
   replace and transparent mode, the two used here */
static void fill(short x1, short y1, short x2, short y2, short color)
{
	short p[4];
	p[0] = x1;
	p[1] = y1;
	p[2] = x2;
	p[3] = y2;
	if ((color == 0 || color == 1) && scr_cpu_wins()) {
		scr_fill(vh, p, color);
		return;
	}
	vsf_interior(vh, 1);
	vsf_color(vh, color);
	vr_recfl(vh, p);
}

/* a line one pixel wide: across or down where the CPU wins, a box of it
   (scr_fill, the same pixels as v_pline's solid line); else, and
   slanted, v_pline as before. Never in XOR mode (drag_divider's own) */
static void line(short x1, short y1, short x2, short y2, short color)
{
	short p[4];
	if ((x1 == x2 || y1 == y2) && (color == 0 || color == 1) && scr_cpu_wins()) {
		p[0] = x1 < x2 ? x1 : x2;
		p[1] = y1 < y2 ? y1 : y2;
		p[2] = x1 < x2 ? x2 : x1;
		p[3] = y1 < y2 ? y2 : y1;
		scr_fill(vh, p, color);
		return;
	}
	p[0] = x1;
	p[1] = y1;
	p[2] = x2;
	p[3] = y2;
	vsl_color(vh, color);
	v_pline(vh, 2, p);
}

/* the Atari character set's Hebrew letters: 0xC2-0xDC */
static short is_heb(unsigned char c)
{
	return c >= 0xC2 && c <= 0xDC;
}

static short has_heb(const char *s, short n)
{
	short i;
	for (i = 0; i < n; i++)
		if (is_heb((unsigned char)s[i]))
			return 1;
	return 0;
}

/* Hebrew in a vector font: its own letters by index (NVDI's map mode 0),
 * or the system font's, one centred in each cell; the rest as usual */
static void heb_runs(short x, short y, const char *s, short n)
{
	short i = 0;
	while (i < n) {
		short j = i, heb = is_heb((unsigned char)s[i]);
		while (j < n && is_heb((unsigned char)s[j]) == heb)
			j++;
		if (!heb) {
			v_gtext_n(vh, x + i * cw, y, s + i, j - i);
		} else if (heb_mode == HM_UNICODE) {
			unsigned short w[128];
			short k;
			for (k = i; k < j && k - i < 128; k++)
				w[k - i] = heb_idx[(unsigned char)s[k] - 0xC2];
			vst_map_mode(vh, 0);
			v_gtext_w(vh, x + i * cw, y, w, k - i);
			vst_map_mode(vh, 1);
		} else {
			short keep_cw = cw, keep_ch = ch, dw, dh, k;
			char c[1];
			vst_font(vh, 1);
			vst_height(vh, keep_ch >= 16 ? 13 : 6, &dw, &dh);
			for (k = i; k < j; k++) {
				c[0] = s[k];
				v_gtext_n(vh, x + k * keep_cw + (keep_cw - dw) / 2,
					  y + (keep_ch - dh) / 2, c, 1);
			}
			font_reselect();
		}
		i = j;
	}
}

/* in transparent mode (every bold caller's). Bold is never vst_effects'
   here, where text sits in cells: NVDI widens each letter by a pixel or
   more, out of its cell (EHypView, from a photo, 27 Oct 2026). Black
   bold the fast way, the plain text ORed a pixel to the right (text_fx);
   other bold the plain text struck again a pixel to the right
   (text_bold_strike); the guidelines' Speed, text */
static void text(short x, short y, const char *s, short n, short fx, short color)
{
	short thin = fx & GREY_FX, fast, bold;
	fx &= ~GREY_FX;
	fast = color == 1 && text_fx_fast(fx, 1);
	bold = fx & 1;
	if (thin && n > 0) {
		/* a dark grey with only black and white: the text drawn, then
		   one pixel in four of its cells turned white (the VDI's fill
		   pattern 3, white, transparent: the ground is white already) */
		short p[4];
		text(x, y, s, n, fx, color);
		p[0] = x;
		p[1] = y;
		p[2] = x + n * cw - 1;
		p[3] = y + ch - 1;
		vswr_mode(vh, 2);
		vsf_interior(vh, 2);	/* FIS_PATTERN */
		vsf_style(vh, 2);
		vsf_color(vh, 0);
		vr_recfl(vh, p);
		vsf_interior(vh, 1);
		return;
	}
	vst_effects(vh, fx & ~1);
	vst_color(vh, color);
	if (n > 0 && heb_mode != HM_MAP && has_heb(s, n)) {
		if (n > 128)
			n = 128;
		vst_effects(vh, fx);	/* a vector font's, in its own cells */
		heb_runs(x, y, s, n);
		return;
	}
	text_n(vh, x, y, s, n);
	if (fast)
		text_fx(vh, x, y, s, n, fx, color);
	else if (bold)
		text_bold_strike(vh, x, y, s, n);
	if (fast || bold)
		vswr_mode(vh, 2);	/* both may leave it replace */
}

/* text() for plain black text on a ground just filled white (a row of the
   chat, the status line, a field being typed in): on TOS's own screen the
   characters go straight into it (common text_plain, the guidelines'
   Speed); there a cell written whole is what the VDI's transparent text
   leaves on white. Everywhere else, and for any other text, it is text() */
static void text_white(short x, short y, const char *s, short n, short fx, short color)
{
	short st = text_plain_state();

	if (fx || color != 1 || st < 0 || n <= 0 || (x & 7) ||
	    (heb_mode != HM_MAP && has_heb(s, n))) {
		text(x, y, s, n, fx, color);
		return;
	}
	if (st == 0) {		/* the first draw is the VDI's, then checked */
		vst_effects(vh, 0);
		vst_color(vh, 1);
	}
	text_plain(vh, x, y, s, n);
}

/* draw a string that may contain Hebrew in visual order; a right-to-left
 * string is right-aligned to `right` when that's given. Returns the x used. */
static short text_bidi(short x, short y, const char *s, short n, short fx, short color, short right)
{
	static char vis[BIDI_MAX];
	short rtl;
	if (n <= 0 || !bidi_has_rtl(s, n)) {
		text(x, y, s, n, fx, color);
		return x;
	}
	if (n > BIDI_MAX)
		n = BIDI_MAX;
	rtl = bidi_is_rtl(s, n);
	bidi_visual(s, n, rtl, vis);
	if (rtl && right > 0 && right - n * cw > x)
		x = right - n * cw;
	text(x, y, vis, n, fx, color);
	return x;
}

/* the pens of TOS's standard colours (red 2 to dark grey 9), as the
 * sixteen system pens hold them now (guideline 5.2): another palette,
 * NVDI's say, can have them elsewhere. Pens above 15 are never read:
 * others' pictures set them, whatever the VDI's table says */
static short tos_pen[10] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 };

/* grey text (a date heading, a tool step, the reply box's hint,
   "(empty)", a notice): the family's P_DIM where the screen has 16 colours
   or more (the nearest of its pens, its own on 256: EChat's too); with too
   few colours, the text thinned to a dark grey (GREY_FX), never the
   VDI's dotted "light" text, which is hard to read (29 Oct 2026; the chat
   and the reply box since 14 Dec 2026, and mono's dark grey for the
   underline, decided that day) */
static short grey_fx(void);
static short grey_pen(void);

static void pens_init(void)
{
	static const short tos[10][3] = {
		{ 1000, 1000, 1000 }, { 0, 0, 0 }, { 1000, 0, 0 }, { 0, 1000, 0 },
		{ 0, 0, 1000 }, { 0, 1000, 1000 }, { 1000, 1000, 0 }, { 1000, 0, 1000 },
		{ 714, 714, 714 }, { 428, 428, 428 }
	};
	short n = ncolors < 16 ? ncolors : 16, k, p, have[3];

	for (k = 2; k < 10 && k < n; k++) {
		long best = -1;
		for (p = 2; p < n; p++) {	/* not white or black, the background and text */
			long d;
			vq_color(vh, p, have);
			d = (long)(have[0] - tos[k][0]) * (have[0] - tos[k][0]) +
			    (long)(have[1] - tos[k][1]) * (have[1] - tos[k][1]) +
			    (long)(have[2] - tos[k][2]) * (have[2] - tos[k][2]);
			if (best < 0 || d < best || (d == best && p == k)) {
				best = d;
				tos_pen[k] = p;
			}
		}
	}
}

/* the selection bar: the family's one selection colour (theme.c, D42),
   black in monochrome and four colours (theme's colour is 0 there) */
static short sel_pen(void)
{
	return colour ? pen[P_SEL] : 1;
}

static short accent(void)
{
	return ncolors >= 4 ? tos_pen[2] : 1;	/* red where we have colour, else black */
}

/* code blocks in blue, as on claude.ai; four colours have no blue */
static short code_colour(void)
{
	return ncolors >= 16 ? tos_pen[4] : ncolors >= 4 ? tos_pen[3] : 1;
}

/* inline code: red, the standard colours' nearest to claude.ai's
   burgundy, or underlined in black and white */
static short inl_colour(void)
{
	return ncolors >= 4 ? tos_pen[2] : 1;
}

static short inl_fx(void)
{
	return ncolors >= 4 ? 0 : 8;
}

/* n / d on the 68000's own divide, for a quotient under 65,536 (a long
 * divide is a library call: ~2 ms a pixel of the usage ring on an ST) */
static inline unsigned short divu16(unsigned long n, unsigned short d)
{
	__asm__("divu.w %2,%0" : "=d"(n) : "0"(n), "dm"(d));
	return (unsigned short)n;
}

/* a*b on the 68000's own 16-bit multiply */
#define MULU16(a, b) ((unsigned long)(unsigned short)(a) * (unsigned short)(b))

/* degrees clockwise from 12 o'clock to the point (x, y), y pointing up;
 * a close integer approximation of atan2, good to about a degree. For
 * the ring's points (|x|, |y| under 64): every product and quotient fits
 * the 68000's 16-bit multiply and divide */
static short cw_angle(short x, short y)
{
	unsigned short ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
	short a;
	if (!ax && !ay)
		return 0;
	if (ax <= ay)
		a = divu16(MULU16(45 * ax, ay) + (MULU16(ax, ay - ax) << 4), MULU16(ay, ay));
	else
		a = 90 - divu16(MULU16(45 * ay, ax) + (MULU16(ay, ax - ay) << 4), MULU16(ax, ax));
	if (x >= 0)
		return y >= 0 ? a : 180 - a;
	return y < 0 ? 180 + a : 360 - a;
}

/* bitmaps for ring(): the filled part and the track, one bit per pixel */
#define MK_W 4				/* words per row: up to 64 pixels */
#define MK_H 64
static unsigned short mk_fill[MK_W * MK_H], mk_track[MK_W * MK_H];

/* copy a one-bit bitmap to the screen in `color`: mode 1 (replace) also
 * paints its 0 bits white, mode 2 (transparent) leaves them alone */
static void blit_mask(unsigned short *m, short w, short h, short x, short y,
		      short mode, short color)
{
	MFDB src, dst;
	short pxy[8], colors[2];
	memset(&src, 0, sizeof(src));
	memset(&dst, 0, sizeof(dst));
	src.fd_addr = m;
	src.fd_w = MK_W * 16;
	src.fd_h = h;
	src.fd_wdwidth = MK_W;
	src.fd_nplanes = 1;
	pxy[0] = 0;
	pxy[1] = 0;
	pxy[2] = w - 1;
	pxy[3] = h - 1;
	pxy[4] = x;
	pxy[5] = y;
	pxy[6] = x + w - 1;
	pxy[7] = y + h - 1;
	colors[0] = color;
	colors[1] = 0;
	vrt_cpyfm(vh, mode, pxy, &src, &dst, colors);
}

/* a ring (or with thick >= rx, a disc) centred on cx,cy, rx pixels wide
 * and ry tall (pixels aren't square in medium resolution). The first pct
 * percent, clockwise from the top, is filled with colour fc; the rest is
 * the track: solid colour tc, or with `outline` a dotted pattern that
 * looks grey, for screens with too few colours for a real grey. It is worked out off screen
 * and copied over in one go; `opaque` also repaints the background of its
 * box white, so it replaces an older ring without first being erased. */
/* the shapes ring() worked out last, kept: the status line's ring and dot
 * and the list's dots come back the same at every redraw, and working one
 * out is ~130 ms on an 8 MHz ST (the start's first redraw; 13 Nov
 * 2026: the start made faster) */
enum { RING_KEEP = 4 };
static struct {
	short rx, ry, thick, pct, outline, track;	/* rx 0: empty */
	unsigned short fill[MK_W * MK_H], trk[MK_W * MK_H];
} ring_kept[RING_KEEP];
static short ring_next;

static void ring(short cx, short cy, short rx, short ry, short thick, short pct,
		 short fc, short tc, short outline, short opaque)
{
	/* every sum fits 16 bits (rx, ry under 64: x*x + y*y under 8,192),
	   so the 68000 works them in its own registers; x*x by running sums */
	short ri = rx - thick;
	short ro2 = rx * rx + rx, ri2 = ri > 0 ? ri * ri - ri : -1, lim = pct * 36;
	short dy, x, w = 2 * rx + 1, h = 2 * ry + 1, track = 0, k;
	if (rx < 1 || ry < 1 || w > MK_W * 16 || h > MK_H)
		return;
	for (k = 0; k < RING_KEEP; k++)
		if (ring_kept[k].rx == rx && ring_kept[k].ry == ry && ring_kept[k].thick == thick &&
		    ring_kept[k].pct == pct && ring_kept[k].outline == outline)
			break;
	if (k < RING_KEEP) {
		track = ring_kept[k].track;
		memcpy(mk_fill, ring_kept[k].fill, h * MK_W * 2);
		memcpy(mk_track, ring_kept[k].trk, h * MK_W * 2);
		goto drawn;
	}
	memset(mk_fill, 0, sizeof(mk_fill));
	memset(mk_track, 0, sizeof(mk_track));
	for (dy = -ry; dy <= ry; dy++) {
		short y = (long)dy * rx / ry;	/* in the units of x */
		short d2 = rx * rx + y * y;	/* x*x + y*y, x from -rx */
		unsigned short *rf = mk_fill + (dy + ry) * MK_W;
		unsigned short *rt = mk_track + (dy + ry) * MK_W;
		for (x = -rx; x <= rx; d2 += 2 * x + 1, x++) {
			short bx = x + rx;
			if (d2 > ro2 || d2 <= ri2)
				continue;
			/* a whole ring needs no angle: under 64 pixels every point's
			   is below 360 (tests: the same masks as the angle gives) */
			if (pct >= 100 || (pct > 0 && cw_angle(x, -y) * 10 < lim))
				rf[bx >> 4] |= 0x8000 >> (bx & 15);
			else if (!outline || ((x + dy) & 1)) {	/* outline: a dotted grey */
				rt[bx >> 4] |= 0x8000 >> (bx & 15);
				track = 1;
			}
		}
	}
	k = ring_next;
	ring_next = (ring_next + 1) % RING_KEEP;
	ring_kept[k].rx = rx;
	ring_kept[k].ry = ry;
	ring_kept[k].thick = thick;
	ring_kept[k].pct = pct;
	ring_kept[k].outline = outline;
	ring_kept[k].track = track;
	memcpy(ring_kept[k].fill, mk_fill, h * MK_W * 2);
	memcpy(ring_kept[k].trk, mk_track, h * MK_W * 2);
drawn:
	if (opaque && track) {
		blit_mask(mk_track, w, h, cx - rx, cy - ry, 1, tc);
		blit_mask(mk_fill, w, h, cx - rx, cy - ry, 2, fc);
	} else if (opaque) {
		blit_mask(mk_fill, w, h, cx - rx, cy - ry, 1, fc);
	} else {
		if (track)
			blit_mask(mk_track, w, h, cx - rx, cy - ry, 2, tc);
		blit_mask(mk_fill, w, h, cx - rx, cy - ry, 2, fc);
	}
}

/* the Claude "spark": eight rays around a centre */
static void spark(short x, short y, short r)
{
	short d = r * 7 / 10;
	short c = accent();
	line(x - r, y, x + r, y, c);
	line(x, y - r, x, y + r, c);
	line(x - d, y - d, x + d, y + d, c);
	line(x - d, y + d, x + d, y - d, c);
	line(x - r, y + 1, x + r, y + 1, c);
}

/* ClaudeST's own colour roles (common/ui/theme.h): AERA's copper for the
 * badge at the top left and the usage bar's frame, the bar's empty part,
 * and its green-to-red ramp (256 colours; 16 take the nearest of the
 * screen's own, 4 and 2 black and white) */
enum { P_COPPER = P_BASE, P_CDARK, P_EMPTY, P_RAMP, NPEN = P_RAMP + 6 };
static const THEME_ROLE cst_roles[NPEN - P_BASE] = {
	{ { 886, 655, 435 }, { 1000, 0, 0 }, 1, 0 },	/* copper, #e2a76f */
	{ { 722, 451, 200 }, { 1000, 0, 0 }, 1, 0 },	/* dark copper, #b87333 */
	{ { 980, 920, 860 }, { 1000, 1000, 1000 }, 0, 0 },	/* the bar's empty part */
	{ { 200, 760, 300 }, { 0, 1000, 0 }, 0, 0 },	/* the ramp: green */
	{ { 520, 820, 200 }, { 0, 1000, 0 }, 0, 0 },	/* lime */
	{ { 930, 850, 160 }, { 1000, 1000, 0 }, 0, 0 },	/* yellow */
	{ { 960, 660, 130 }, { 1000, 1000, 0 }, 0, 0 },	/* amber */
	{ { 930, 420, 110 }, { 1000, 0, 0 }, 0, 0 },	/* orange */
	{ { 860, 160, 130 }, { 1000, 0, 0 }, 0, 0 },	/* red */
};
static short grey_fx(void)
{
	return ncolors >= 16 ? 0 : GREY_FX;
}

static short grey_pen(void)
{
	return ncolors >= 16 ? pen[P_DIM] : 1;	/* the family's grey for notes and dates (common's theme.c) */
}

#define RICH (ncolors >= 256)

static short copper(void)	/* the copper where the screen has colour, else the accent */
{
	return ncolors >= 16 ? pen[P_COPPER] : accent();
}

/* the badge's spark: eight rays, the long ones two pixels wide; rows twice
   as tall where the system font is 8x8 */
static void spark2(short x, short y, short r, short c)
{
	short q = sys_ch >= 16 ? 1 : 2, rv = r / q, d = r * 6 / 10, dv = d / q, k;
	for (k = -1; k <= 0; k++) {
		line(x - r, y + k, x + r, y + k, c);
		line(x + k, y - rv, x + k, y + rv, c);
	}
	line(x - d, y - dv, x + d, y + dv, c);
	line(x - d, y + dv, x + d, y - dv, c);
}

/* the brand at the top left: the copper spark, "Claude", and "ST" on a
   badge (copper framed in dark copper on 256 colours, the nearest red on
   16, TOS's red on 4, black on 2) */
static void draw_brand(short x)
{
	short cy = wy + title_h / 2, ty = wy + (title_h - ch) / 2;
	short bx1 = x + 8 * cw + 1, bx2 = x + 10 * cw + 2;
	spark2(x + cw / 2, cy, ch / 2 - 1, copper());
	text(x + 2 * cw, ty, "Claude", 6, 1, 1);
	fill(bx1, ty - 1, bx2, ty + ch - 1, RICH ? pen[P_CDARK] : ncolors >= 4 ? copper() : 1);
	if (RICH)
		fill(bx1 + 1, ty, bx2 - 1, ty + ch - 2, pen[P_COPPER]);
	text(bx1 + 1, ty, "ST", 2, 1, RICH ? 1 : 0);
}

/* a frame one pixel wide, its four sides (nothing inside painted) */
static void frame_box(short x1, short y1, short x2, short y2, short c)
{
	fill(x1, y1, x2, y1, c);
	fill(x1, y2, x2, y2, c);
	if (y2 - y1 > 1) {
		fill(x1, y1 + 1, x1, y2 - 1, c);
		fill(x2, y1 + 1, x2, y2 - 1, c);
	}
}

/* the usage bar from x1 to x2, y1 to y2: a frame, a pixel's gap and the
   part used, each pixel painted once (it is drawn again in place) */
static void usage_bar(short x1, short y1, short x2, short y2, short pct)
{
	short e = RICH ? pen[P_EMPTY] : 0, f1 = x1 + 2, f2 = x2 - 2, end, k;
	frame_box(x1, y1, x2, y2, RICH ? pen[P_CDARK] : 1);
	if (x2 - x1 < 4 || y2 - y1 < 4) {
		if (x2 - x1 > 1 && y2 - y1 > 1)
			fill(x1 + 1, y1 + 1, x2 - 1, y2 - 1, e);
		return;
	}
	frame_box(x1 + 1, y1 + 1, x2 - 1, y2 - 1, e);
	if (pct < 0)
		pct = 0;
	if (pct > 100)
		pct = 100;
	end = f1 - 1 + (short)((long)(f2 - f1 + 1) * pct / 100);
	if (RICH) {		/* green to red along the bar, as far as it goes */
		for (k = 0; k < 6; k++) {
			short a = f1 + (f2 - f1 + 1) * k / 6, b = f1 + (f2 - f1 + 1) * (k + 1) / 6 - 1;
			if (a <= end)
				fill(a, y1 + 2, b < end ? b : end, y2 - 2, pen[P_RAMP + k]);
			if (b > end)
				fill(a > end ? a : end + 1, y1 + 2, b, y2 - 2, e);
		}
	} else {
		short c = pct >= 90 ? (ncolors >= 4 ? tos_pen[2] : 1) : ncolors >= 16 ? copper() : 1;
		if (end >= f1)
			fill(f1, y1 + 2, end, y2 - 2, c);
		if (end < f2)
			fill(end + 1, y1 + 2, f2, y2 - 2, e);
	}
}

/* the list's own scroll bar (guideline 5.1): AES objects from
   common/ui/panebar.c at the sidebar's right, from the list's heading down
   to the status lines; the rows end left of it */
static PANEBAR lbar;

static void layout(void)
{
	short min_sb = 18 * cw, max_sb = 30 * cw, r;

	for (r = 0; r < SHOWN_MAX; r++)		/* the pane moves: all of it drawn */
		shown[r].off = -1;

	if (sb_hidden) {
		sb_w = -1;		/* the chat from the window's left edge */
	} else if (sb_user) {
		sb_w = sb_user;
		if (sb_w > ww - 34 * cw)
			sb_w = ww - 34 * cw;
		if (sb_w < 14 * cw)
			sb_w = 14 * cw;
	} else {
		sb_w = ww * 3 / 10;
		if (sb_w < min_sb)
			sb_w = min_sb;
		if (sb_w > max_sb)
			sb_w = max_sb;
		if (ww < 56 * cw)
			sb_w = 16 * cw;
		sb_w -= sb_w % cw;
	}

	row_h = ch + (ch >= 16 ? 4 : 2);
	title_h = ch + (ch >= 16 ? 8 : 4);
	input_h = ch + (ch >= 16 ? 10 : 6);

	px = wx + sb_w + 1;
	pw = ww - sb_w - 1;

	tx = on_byte(px + cw, px);
	tw = px + pw - cw - tx;
	sx = on_byte(wx + cw, wx);
	ty = wy + title_h + 2;
	th = wh - title_h - input_h - 4;
	cols = tw / cw;
	rows = th / ch;
	if (cols < 10)
		cols = 10;
	if (rows < 1)
		rows = 1;

	nav_y = wy + title_h + 2;
	list_y = nav_y + (NNAV + 1) * row_h + 4;
	status_y = wy + wh - 2 * row_h;	/* two lines: connection and usage */
	list_rows = (status_y - 2 - (list_y + row_h)) / row_h;
	if (list_rows < 1)
		list_rows = 1;
	/* the bar's own frame is the lines the list meets: the sidebar's
	   edge, the line over the list and the one over the status (the
	   guidelines, 5.7: one line, never two side by side) */
	lbar.r.w = pb_width();
	lbar.r.x = wx + sb_w + 1 - lbar.r.w;
	lbar.r.y = list_y - 3;
	lbar.r.h = status_y - 2 - lbar.r.y + 1;
#ifdef AES_PROFILE
	{
		/* where the list's bar is, for the speed rig's clicks */
		char b[48];
		snprintf(b, sizeof(b), "LISTBAR %d %d %d %d\n", lbar.r.x, lbar.r.y, lbar.r.w, lbar.r.h);
		nf_debug(b);
	}
#endif
}

static PANEBAR *list_bar(void)
{
	lbar.total = nitems;
	lbar.shown = list_rows;
	lbar.top = list_top;
	return &lbar;
}

static const char *nav_labels[NNAV] = { "+ New chat", "  Search", "  Chats", "  Code",
					 "  Projects", "  Artifacts" };

static short nav_active(short i)
{
	if (nav_pressed >= 0)	/* pressed: show it at once, on mouse-down */
		return i == nav_pressed;
	if (search_mode)	/* typing a search: Search is the active area */
		return i == 1;
	if (nav_pending >= 0)	/* chosen, waiting for the bridge's list */
		return i == nav_pending;
	if (i == 2)
		return !strcmp(list_kind, "CHATS");
	if (i == 3)
		return !strcmp(list_kind, "CODE");
	if (i == 4)
		return !strcmp(list_kind, "PROJECTS") || !strcmp(list_kind, "PROJECT");
	if (i == 5)
		return !strcmp(list_kind, "ARTIFACTS");
	if (i == 1)
		return !strcmp(list_kind, "SEARCH");
	return 0;
}

/* The status area at the bottom of the sidebar, two lines: a dot for the
 * connection (green or red; filled or hollow in monochrome), its words,
 * and at the right the usage ("Week 94%"); below, the usage bar and the
 * time until it resets ("8h 32m"). With `full` the area has just been
 * cleared; otherwise it is updated in place, without erasing it first:
 * the dot is copied over its old picture, the bar painted once a pixel,
 * the text written in replace mode, padded to its full width, and only
 * the strips between them filled. */
static short st_dtx = -1, st_wend = -1;	/* where the status line's words start and end */

/* the usage as the first line's right shows it: "Week 94%", or "94%"
   where the words would have less than 12 cells */
static short usage_words(char *t, short dtx, short right)
{
	char *p = t;
	short room;
	if (usage_pct < 0)
		return 0;
	strcpy(p, usage_lbl);
	p += strlen(p);
	*p++ = ' ';
	if (usage_pct >= 100)
		*p++ = '1';
	if (usage_pct >= 10)
		*p++ = '0' + usage_pct / 10 % 10;
	*p++ = '0' + usage_pct % 10;
	*p++ = '%';
	*p = 0;
	room = (right - dtx) / cw - (short)strlen(t) - 1;
	if (room < 12)
		memmove(t, t + strlen(usage_lbl) + 1, strlen(t + strlen(usage_lbl) + 1) + 1);
	return (short)strlen(t);
}

/* the status line's words alone, in replace mode, padded to their end */
static void draw_status_words(void)
{
	char t[80], pt[48];
	const char *st;
	short n, k;
	if (sb_hidden || st_dtx < 0)
		return;
	n = (st_wend - st_dtx) / cw;
	if (n > (short)sizeof(t) - 1)
		n = sizeof(t) - 1;
	if (n <= 0)
		return;
	st = status_text(pt, n);
	k = strlen(st);
	if (k > n)
		k = n;
	memcpy(t, st, k);
	memset(t + k, ' ', n - k);
	vswr_mode(vh, 1);
	text_white(st_dtx, status_y + (row_h - ch) / 2, t, n, 0, 1);
	vswr_mode(vh, 2);
}

static void draw_status(short full)
{
	if (sb_hidden)		/* it is in the sidebar (W12) */
		return;
	static short last_ux = -1, last_rx = -1, last_sb = -1;
	short x = sx, right = wx + sb_w - 4, n, k, dtx, ux, rx, bx2, y2 = status_y + row_h;
	short bottom = wy + wh - 1, edge = wx + sb_w - 1;
	/* pixels are twice as tall as wide where the system font is 8x8 */
	short sq = sys_ch >= 16 ? 1 : 2;
	short dry = ch / 3 / sq, drx = ch / 3;
	short bh = ch / 2 < 6 ? 6 : ch / 2, by;
	char t[80], u[24];
	short un, rn;

	if (dry < 1)
		dry = 1;
	if (bh > row_h - 2)
		bh = row_h - 2;
	by = y2 + (row_h - bh) / 2;
	dtx = on_byte(x + 2 * drx + cw / 2, x + 2 * drx);	/* the connection's words */
	un = usage_words(u, dtx, right);
	ux = un ? right - un * cw : right;
	st_dtx = dtx;
	st_wend = un ? ux - cw : right;
	if (st_wend < dtx)
		st_wend = dtx;
	/* the second line: the time at the right, unless the bar would be
	   shorter than four cells */
	rn = usage_pct >= 0 ? (short)strlen(usage_rst) : 0;
	rx = rn ? right - rn * cw : right + 1;
	if (rn && rx - cw - x < 4 * cw) {
		rn = 0;
		rx = right + 1;
	}
	bx2 = rn ? rx - cw : right;
	if (!full && (ux != last_ux || rx != last_rx || sb_w != last_sb))	/* the layout moved */
		fill(wx, status_y - 1, edge, bottom, 0);
	else if (!full) {
		/* the strips the drawing below doesn't paint */
		short wend = dtx + (st_wend - dtx) / cw * cw;
		if (x > wx + 1)
			fill(wx + 1, status_y - 1, x - 1, bottom, 0);
		fill(x, status_y - 1, edge, status_y - 1, 0);
		fill(x, status_y, dtx - 1, y2 - 1, 0);		/* round the dot */
		if (wend < ux)
			fill(wend, status_y, ux - 1, y2 - 1, 0);
		if (ux + un * cw <= edge)
			fill(ux + un * cw, status_y, edge, y2 - 1, 0);
		if (usage_pct < 0)
			fill(x, y2, edge, bottom, 0);
		else {
			/* above and below the bar, not into the time's cells */
			fill(x, y2, bx2, by - 1, 0);
			fill(x, by + bh, bx2, bottom, 0);
			if (bx2 + 1 <= (rn ? rx - 1 : edge))
				fill(bx2 + 1, by, rn ? rx - 1 : edge, by + bh - 1, 0);
			if (rn && rx + rn * cw <= edge)
				fill(rx + rn * cw, by, edge, by + bh - 1, 0);
		}
	}
	last_ux = ux;
	last_rx = rx;
	last_sb = sb_w;
	if (ncolors >= 4)
		ring(x + drx, status_y + row_h / 2, drx, dry, drx, 100,
		     online ? tos_pen[3] : tos_pen[2], 0, 0, 1);
	else
		ring(x + drx, status_y + row_h / 2, drx, dry, online ? drx : 2, 100,
		     1, 0, 0, 1);

	vswr_mode(vh, 1);		/* replace: each character paints its cell */
	n = (st_wend - dtx) / cw;
	if (n > (short)sizeof(t) - 1)
		n = sizeof(t) - 1;
	if (n > 0) {
		char pt[48];
		const char *st = status_text(pt, n);
		k = strlen(st);
		if (k > n)
			k = n;
		memcpy(t, st, k);
		memset(t + k, ' ', n - k);
		text_white(dtx, status_y + (row_h - ch) / 2, t, n, 0, 1);
	}
	if (un)
		text_white(ux, status_y + (row_h - ch) / 2, u, un, 0, 1);
	if (rn)
		text_white(rx, y2 + (row_h - ch) / 2, usage_rst, rn, 0, 1);
	vswr_mode(vh, 2);
	if (usage_pct >= 0)
		usage_bar(x, by, bx2, by + bh - 1, usage_pct);
}

/* the navigation's highlight as it was last drawn whole (a bit a row; -1
 * not known): a list that ends with the same one draws only the list
 * (13 Nov 2026: the start made faster) */
static short nav_shown = -1;

static short nav_mask(void)
{
	short i, m = 0;
	for (i = 0; i < NNAV; i++)
		if (nav_active(i))
			m |= 1 << i;
	return m;
}

static void draw_sidebar(void)
{
	if (sb_hidden)
		return;

	short i, y;
	short x = sx, lr = lbar.r.x - 3, lmaxc = (lr + 1 - x) / cw;	/* the rows' right */

	/* white but under the list's bar, which objc_draw paints whole:
	   blanked first, the bar flashed as it scrolled */
	fill(wx, wy, lbar.r.x - 1, wy + wh - 1, 0);
	fill(lbar.r.x, wy, wx + sb_w - 1, lbar.r.y - 1, 0);
	fill(lbar.r.x, lbar.r.y + lbar.r.h, wx + sb_w - 1, wy + wh - 1, 0);
	line(wx + sb_w, wy, wx + sb_w, wy + wh - 1, 1);

	/* brand */
	if (row_visible(wy, wy + title_h)) {
		draw_brand(x);
		line(wx, wy + title_h, wx + sb_w - 1, wy + title_h, 1);
	}

	/* navigation */
	if (row_visible(nav_y, nav_y + NNAV * row_h))
		nav_shown = row_visible(nav_y, nav_y) && row_visible(nav_y + NNAV * row_h - 1, nav_y + NNAV * row_h - 1)
			    ? nav_mask() : -1;
	for (i = 0; i < NNAV; i++) {
		y = nav_y + i * row_h;
		if (!row_visible(y, y + row_h))
			continue;
		if (nav_active(i)) {
			fill(wx + 4, y, wx + sb_w - 5, y + row_h - 2, sel_pen());
			text(x, y + (row_h - ch) / 2 - 1, nav_labels[i], strlen(nav_labels[i]), 1, 0);
		} else {
			text(x, y + (row_h - ch) / 2 - 1, nav_labels[i], strlen(nav_labels[i]), i == 0 ? 1 : 0, 1);
		}
	}
	line(wx + 4, list_y - 3, wx + sb_w - 5, list_y - 3, 1);

	/* the list's heading; its bar scrolls it */
	if (row_visible(list_y, list_y + row_h)) {
		short n = strlen(list_title);
		if (n > lmaxc)
			n = lmaxc;
		text(x, list_y, list_title, n, 1, 1);
	}

	/* items */
	for (i = 0; i < list_rows && list_top + i < nitems; i++) {
		ITEM *it = &items[list_top + i];
		short n = strlen(it->label);
		y = list_y + (i + 1) * row_h;
		if (!row_visible(y - 2, y + row_h - 2))	/* the cursor's frame too */
			continue;
		if (n > lmaxc - (it->pinned ? 1 : 0))
			n = lmaxc - (it->pinned ? 1 : 0);
		if (it->heading) {
			/* a date heading, in grey like claude.ai's: TOS's dark
			   grey where the screen has it; with too few colours, not
			   the dotted "light" text, which is hard to read
			   (29 Oct 2026) */
			text(x, y + (row_h - ch) / 2 - 1, it->label, n, grey_fx(), grey_pen());
			continue;
		}
		{
			short cur = cur_id[0] && !strcmp(it->id, cur_id);
			short target = list_top + i == menu_target;
			short sel = menu_target >= 0 ? target : cur;
			short box[4];
			box[0] = wx + 4;
			box[1] = y - 1;
			box[2] = lr;
			box[3] = y + row_h - 3;
			if (!colour && text_plain_state() > 0 && !bidi_has_rtl(it->label, n)) {
				/* on TOS's own screen: the label in black on the white
				   just filled, then a selected row turned over (common
				   scr_xor), the same pixels as a black box and white
				   words, which TOS's VDI draws the slow way (5.8: a
				   press shown at once) */
				text_white(x, y + (row_h - ch) / 2 - 1, it->label, n, 0, 1);
				if (sel)
					scr_xor(vh, box);
			} else {
				if (sel)
					fill(box[0], box[1], box[2], box[3], sel_pen());
				text_bidi(x, y + (row_h - ch) / 2 - 1, it->label, n, 0, sel ? 0 : 1,
					  lr - 1 - (it->pinned ? cw + 4 : 0));
			}
			if (!sel && cur) {
				/* the open chat, while another item is targeted */
				line(box[0], box[1], box[2], box[1], 1);
				line(box[2], box[1], box[2], box[3], 1);
				line(box[2], box[3], box[0], box[3], 1);
				line(box[0], box[3], box[0], box[1], 1);
			}
			/* a dot in the left margin, as claude.ai's: working (grey,
			   pulsing), waiting for you (yellow, a little bigger), or
			   updated since last read (blue) */
			if (it->state == 'W' || it->state == 'A' || it->unread) {
				short ry = sys_ch >= 16 ? 2 : 1, dx = wx + (cw + 2) / 2, dy = y + row_h / 2 - 1;
				short colour = ncolors >= 16;
				if (it->state == 'W') {
					if (dot_pulse)
						ring(dx, dy, 2, ry, 2, 100, sel ? 0 : colour ? tos_pen[9] : 1, 0, 0, 0);
				} else if (it->state == 'A')
					ring(dx, dy, 3, ry + 1, 3, 100, sel ? 0 : colour ? tos_pen[6] : 1, 0, 0, 0);
				else
					ring(dx, dy, 2, ry, 2, 100, sel ? 0 : colour ? tos_pen[4] : accent(), 0, 0, 0);
			}
			if (it->pinned) {
				/* a small filled diamond: pinned / starred */
				short cx = lr - cw + 3, cy = y + row_h / 2 - 1, k;
				for (k = 0; k <= 3; k++) {
					line(cx - 3 + k, cy - k, cx + 3 - k, cy - k, sel ? 0 : accent());
					line(cx - 3 + k, cy + k, cx + 3 - k, cy + k, sel ? 0 : accent());
				}
			}
		}
		if (list_top + i == lcur) {
			short x1 = wx + 3, x2 = lr + 1, y1 = y - 2, y2 = y + row_h - 2;
			line(x1, y1, x2, y1, 1);
			line(x2, y1, x2, y2, 1);
			line(x2, y2, x1, y2, 1);
			line(x1, y2, x1, y1, 1);
		}
	}
	if (nitems == 0) {
		/* while loading, the bridge's progress ("Looking in chat 3 of 40") */
		const char *e = !list_loading ? "(empty)" : notice[0] ? notice : "Loading...";
		short n = strlen(e);
		if (n > lmaxc)
			n = lmaxc;
		y = list_y + row_h;
		text(x, y + (row_h - ch) / 2 - 1, e, n, grey_fx(), grey_pen());
	}

	/* what of the bar and the status the clip holds: a row drawn alone
	   (a scroll's, the cursor's) draws neither */
	if (clip[2] >= lbar.r.x && row_visible(lbar.r.y, lbar.r.y + lbar.r.h - 1)) {
		GRECT c;
		c.x = clip[0];
		c.y = clip[1];
		c.w = clip[2] - clip[0] + 1;
		c.h = clip[3] - clip[1] + 1;
		pb_draw(list_bar(), &c);
	}
	if (row_visible(status_y - 2, wy + wh - 1)) {
		line(wx, status_y - 2, wx + sb_w - 1, status_y - 2, 1);
		draw_status(1);
	}
}

static const char *model_label(void)
{
	short i;
	for (i = 0; i < nmodel; i++)
		if (!strcmp(mod_id[i], cur_model))
			return mod_lab[i];
	return cur_model;
}

static const char *effort_label(void)
{
	short i;
	for (i = 0; i < neffort; i++)
		if (!strcmp(eff_id[i], cur_effort))
			return eff_lab[i];
	return cur_effort;
}

/* the text of the model chip, e.g. "Opus 5.5 \xfa Medium \x02"; its length */
static short model_chip(char *out)
{
	if (!nmodel || !cur_model[0])
		return 0;
	strlcpy_(out, model_label(), 20);
	if (!strcmp(out, "Default model"))
		out[7] = 0;			/* "Default" */
	if (cur_effort[0] && neffort) {
		/* short names on the chip; the menu spells them out */
		const char *e = !strcmp(cur_effort, "medium") ? "Med" :
				!strcmp(cur_effort, "xhigh") ? "XHigh" : effort_label();
		strcat(out, " \xfa ");
		strcat(out, e);
	}
	strcat(out, " \x02");
	return strlen(out);
}

static void text_font_as(short id, short w, short h);

static void draw_title(void)
{
	short n = strlen(chat_title), maxc = pw / cw - 2, xr = px + pw;
	short ty0 = wy + (title_h - ch) / 2;
	char chip[40];
	short cl = model_chip(chip), scw, sch, big = sys_ch >= 16;

	fill(px, wy, px + pw - 1, wy + title_h, 0);
	/* the model chip ("Opus 5.5 · Med") at the right, in the small system
	 * font (8x8 in ST high, 6x6 in ST medium); the title keeps at least 16
	 * characters, or the chip goes */
	vst_font(vh, 1);
	vst_height(vh, big ? 6 : 4, &scw, &sch);
	text_font_as(1, scw, sch);
	chip_x0 = chip_x1 = 0;
	if (cl && maxc - ((cl + 1) * scw + cw) / cw < 16)
		cl = 0;
	if (cl) {
		short y1 = wy + (title_h - sch) / 2 - 2, y2 = y1 + sch + 3;
		chip_x1 = px + pw - cw / 2 - 1;
		chip_x0 = chip_x1 - (cl + 1) * scw;
		chip_y = y1;
		line(chip_x0, y1, chip_x1, y1, 1);
		line(chip_x1, y1, chip_x1, y2, 1);
		line(chip_x1, y2, chip_x0, y2, 1);
		line(chip_x0, y2, chip_x0, y1, 1);
		text(chip_x0 + scw / 2, y1 + 2, chip, cl, 0, 1);
		xr = chip_x0 - cw;
		maxc -= ((cl + 1) * scw + cw + cw - 1) / cw;
	}
	font_reselect();
	title_cut = n > maxc;
	title_xr = xr;
	if (n > maxc)
		n = maxc;
	text_bidi(tx, ty0, chat_title, n, 1, 1, 0);
	{
		/* a notice from the bridge, or "thinking...", right-aligned */
		const char *t = notice[0] && !list_loading ? notice : busy && !drop_old ? "thinking..." : 0;
		short tl = t ? strlen(t) : 0;
		if (t && tl <= maxc - n - 1)	/* whole, or not at all */
			text(xr - (tl + 1) * cw, ty0, t, tl, grey_fx(), grey_pen());
	}
	line(px, wy + title_h, px + pw - 1, wy + title_h, 1);
}

/* row r of the chat (line li) at y: from column col on when it only grew,
   else the whole row, its ground first */
static void draw_row(short r, short li, short y, short col)
{
	short x;
	LINE *l;

	if (col) {
		/* the line grew or lost its end: only from col on */
		l = &lines[li];
		x = tx + col * cw;
		fill(x, y, px + pw - 1, y + ch - 1, 0);
		text_white(x, y, tb + l->off + col, l->len - col,
		     (l->kind & L_TYPE) == L_GREY ? 2 : 0, (l->kind & L_TYPE) == L_CODE ? code_colour() : 1);
		return;
	}
	fill(px, y, px + pw - 1, y + ch - 1, 0);
	if (li >= nlines)
		return;
	l = &lines[li];
	x = tx;
	if ((l->kind & L_TYPE) == L_HEADER) {
		const char *name = "Claude";
		short n = 6;
		switch (l->role) {
		case 'U': name = "You"; n = 3; break;
		case 'K': name = "Artifact"; n = 8; break;
		case 'E': name = "Error"; n = 5; break;
		case 'I': name = "Info"; n = 4; break;
		}
		if (l->role == 'A') {
			spark(x + cw / 2, y + ch / 2, ch / 2 - 1);
			x += 2 * cw;
		}
		if (l->role == 'U')	/* yours at the right, over the bar */
			x = tx + cols * cw - n * cw;
		text(x, y, name, n, 1, 1);
		return;
	}
	if (l->role == 'U') {
		/* yours right-aligned (30 Nov 2026): the bar at the right, the text
		   ending three cells before it, the column the wrap left free */
		short bx = tx + cols * cw - cw / 2 - 2, k, vis = l->len;
		line(bx, y, bx, y + ch - 1, accent());
		line(bx + 1, y, bx + 1, y + ch - 1, accent());
		for (k = 0; k < l->len; k++)	/* inline code's marks take no cell */
			if (tb[l->off + k] == MK_INL)
				vis--;
		x = tx + (cols - 3) * cw - vis * cw;
	}
	{
		short grey = (l->kind & L_TYPE) == L_GREY;
		short fx = (l->kind & L_TYPE) == L_BOLD ? 1 : grey ? grey_fx() : 0;
		short rtl = (l->kind & L_RTL) != 0;
		short colour = (l->kind & L_TYPE) == L_CODE ? code_colour() : grey ? grey_pen() : 1;
		const char *t = tb + l->off;
		short n = l->len, i, k, inl = (l->kind & L_INL) != 0;
		static char plain[BIDI_MAX];
		if (inl || memchr(t, MK_INL, n)) {
			if (rtl || bidi_has_rtl(t, n)) {	/* Hebrew: no marks */
				for (i = k = 0; i < n && k < BIDI_MAX; i++)
					if (t[i] != MK_INL)
						plain[k++] = t[i];
				t = plain;
				n = k;
			} else {			/* runs, inline code in red */
				/* the plain runs first, which text_white may write
				   whole cells of, then the code over them: its
				   underline reaches into the next cell */
				const char *t0 = t;
				short n0 = n, x0 = x, inl0 = inl, pass;
				for (pass = 0; pass < 2; pass++) {
					t = t0;
					n = n0;
					x = x0;
					inl = inl0;
					for (i = 0; i <= n; i++) {
						if (i < n && t[i] != MK_INL)
							continue;
						if (i > 0 && inl == pass)
							text_white(x, y, t, i, inl ? inl_fx() : fx, inl ? inl_colour() : colour);
						x += i * cw;
						if (i < n) {
							inl = !inl;
							t += i + 1;
							n -= i + 1;
							i = -1;
						}
					}
				}
				if (l->role == 'K')
					line(tx + cw / 2, y, tx + cw / 2, y + ch - 1, 1);
				return;
			}
		}
		if (rtl || bidi_has_rtl(t, n)) {
			static char vis[BIDI_MAX];
			if (n > BIDI_MAX)
				n = BIDI_MAX;
			bidi_visual(t, n, rtl, vis);
			if (rtl)	/* right-aligned, like dir="rtl" */
				x = tx + (l->role == 'U' ? cols - 3 : cols) * cw - n * cw;
			text_white(x, y, vis, n, fx, colour);
		} else {
			text_white(x, y, t, n, fx, colour);
		}
	}
	if (l->role == 'K')	/* after the text, which may write its cells whole */
		line(tx + cw / 2, y, tx + cw / 2, y + ch - 1, 1);
}

/* the progress bar under "Loading...": its caption and how far, then
   the bar, two rows of the text area below the line. The rows it covers
   are no line's on the screen now (shown), so the chat, once in, is
   drawn over them whole */
static void loadbar_box(short *b)
{
	short w = pw - 4 * cw;
	if (w > 40 * cw)
		w = 40 * cw;
	b[0] = px + 2 * cw;
	b[1] = ty + 3 * ch;
	b[2] = w;
	b[3] = 2 * ch + 4;
}

static void draw_loadbar(void)
{
	static char t[56];
	short b[4], h, bx2, done, r, n;
	long pct;

	if (!load_total || !(opening || open_wait))
		return;
	loadbar_box(b);
	pct = load_done >= load_total ? 100 : load_done * 100 / load_total;
	strlcpy_(t, load_cap, sizeof(t) - 8);
	n = strlen(t);
	t[n++] = ' ';
	t[n++] = ' ';
	n = put_num(t + n, (u16)pct) - t;
	t[n++] = '%';
	t[n] = 0;
	if (n > b[2] / cw)
		n = b[2] / cw;
	fill(b[0], b[1], b[0] + b[2] - 1, b[1] + b[3] - 1, 0);
	text(b[0], b[1], t, n, 0, 1);
	h = ch / 2 < 6 ? 6 : ch / 2;
	r = b[1] + ch + 3;
	bx2 = b[0] + b[2] - 1;
	line(b[0], r, bx2, r, 1);
	line(bx2, r, bx2, r + h, 1);
	line(bx2, r + h, b[0], r + h, 1);
	line(b[0], r + h, b[0], r, 1);
	done = (short)((long)(b[2] - 4) * pct / 100);
	if (done > 0)
		fill(b[0] + 2, r + 2, b[0] + 1 + done, r + h - 2, sel_pen());
	for (n = 3; n < 6 && n < SHOWN_MAX; n++)
		shown[n].off = -1;
}

static void draw_text(short from_row)
{
	short r, y;

	if (from_row < 0)
		from_row = 0;
	if (from_row == 0)
		fill(px, wy + title_h + 1, px + pw - 1, ty - 1, 0);
	/* clear and draw row by row so streaming text doesn't flicker */
	for (r = from_row; r < rows; r++) {
		short li = top_line + r, whole, col = 0, again = 0;
		y = ty + r * ch;
		if (!row_visible(y, y + ch))
			continue;
		/* the clip takes the whole row: then it shows what is drawn now */
		whole = clip[0] <= px && clip[2] >= px + pw - 1 && clip[1] <= y && clip[3] >= y + ch - 1;
		if (text_diff && whole && r < SHOWN_MAX) {
			short stale = shown[r].stale;
			if (li >= nlines ? shown[r].off == -2 :
			    shown[r].off == lines[li].off && shown[r].len == lines[li].len &&
			    shown[r].kind == lines[li].kind && shown[r].role == lines[li].role &&
			    (!stale || shown[r].sum == row_sum(lines[li].off, lines[li].len))) {
				shown[r].stale = 0;
				continue;		/* as it is on the screen */
			}
			if (!stale && li < nlines && shown[r].off == lines[li].off && shown[r].kind == lines[li].kind &&
			    shown[r].role == lines[li].role && grows_plainly(li))
				col = shown[r].len < lines[li].len ? shown[r].len : lines[li].len;
			/* the same line drawn again whole where it was (its words
			   wrapped anew): what would flicker */
			again = !stale && !col && li < nlines && shown[r].off == lines[li].off;
		}
		if (r < SHOWN_MAX) {
			shown[r].off = !whole ? -1 : li < nlines ? lines[li].off : -2;
			shown[r].stale = 0;
			if (li < nlines) {
				shown[r].len = lines[li].len;
				shown[r].kind = lines[li].kind;
				shown[r].role = lines[li].role;
			}
		}
		{
			/* a line drawn again in place while the reply comes: off
			   the screen and shown at once, no flicker (common offdraw;
			   on TOS's own screen only, else on it as before). Not a
			   row that only grew (drawn from its end, over white) or
			   that shows another line now (a scroll, the end) */
			short off = again && off_begin(vh, px, y, pw, ch);
			if (off) {
				short piece[4];
				piece[0] = px;
				piece[1] = y;
				piece[2] = px + pw - 1;
				piece[3] = y + ch - 1;
				text_clip(vh, piece);
			}
			draw_row(r, li, y, col);
			if (off) {
				off_end();
				text_clip(vh, clip);
			}
		}
	}
	y = ty + rows * ch;
	if (row_visible(y, wy + wh - input_h - 1))
		fill(px, y, px + pw - 1, wy + wh - input_h - 1, 0);
	draw_loadbar();		/* over what it covers, while a chat comes in */
}

/* the screen update lock taken, and 1 when the window is wholly in view
   (its first rectangle all of it, on the screen): the caller may then copy
   its pixels and calls wind_update(END_UPDATE) after. 0, the lock given
   back, when anything lies over it. Checked inside the lock: under a
   multitasking AES another program's window can come over it between a
   check made before and the copy (the AERA Orchestrator's audit, 13 Dec
   2026) */
static short whole_in_view(void)
{
	short r[4];

	wind_update(BEG_UPDATE);
	wind_get(win, WF_FIRSTXYWH, &r[0], &r[1], &r[2], &r[3]);
	if (r[0] != wx || r[1] != wy || r[2] != ww || r[3] != wh ||
	    wx < 0 || wy < 0 || wx + ww > scr_w || wy + wh > scr_h) {
		wind_update(END_UPDATE);
		return 0;
	}
	return 1;
}

/* move the text area up by n lines on screen (down for n < 0), if the
   window is fully visible */
static short blit_scroll(short n)
{
	short pxy[8], k = n < 0 ? -n : n;

	if (n == 0 || k >= rows)
		return 0;
	if (!whole_in_view())
		return 0;
	pxy[0] = px;
	pxy[1] = ty + (n > 0 ? k * ch : 0);
	pxy[2] = px + pw - 1;
	pxy[3] = pxy[1] + (rows - k) * ch - 1;
	pxy[4] = px;
	pxy[5] = ty + (n > 0 ? 0 : k * ch);
	pxy[6] = px + pw - 1;
	pxy[7] = pxy[5] + (rows - k) * ch - 1;
	graf_mouse(M_OFF, 0);
	text_noclip(vh);
	scr_rows(vh, pxy);	/* by the CPU on TOS's own screen, else vro_cpyfm */
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
	{
		/* what the rows show moved with them; the rows left behind
		   show what they did, which is no line's now */
		short r, m = rows < SHOWN_MAX ? rows : SHOWN_MAX;
		if (n > 0) {
			for (r = 0; r < m; r++)
				if (r + k < m)
					shown[r] = shown[r + k];
				else
					shown[r].off = -1;
		} else {
			for (r = m - 1; r >= 0; r--)
				if (r - k >= 0)
					shown[r] = shown[r - k];
				else
					shown[r].off = -1;
		}
	}
	return 1;
}

/* ---- a one-line text editor, shared by the reply line and dialogs ---- */


static short is_space(char c)
{
	return c == ' ';
}

/* Handles a key for the text in buf (len characters, cursor at *cur).
 * Returns 1 if the key was used. Arrows move the cursor (with Shift: to
 * the start/end; with Control: by word), in screen direction when the
 * text is Hebrew. Backspace/Delete remove, other keys insert. */
static short field_clip(int what, char *buf, short *len, short *cur, short max);
static void reply_clip(int what);

static short edit_key(char *buf, short *len, short *cur, short max, short kstate, short kr)
{
	u8 ascii = kr & 0xff, scan = (kr >> 8) & 0xff, c;
	short shift = key_shift(kstate, kr);	/* also typed while busy (gem.h) */
	short ctrl = key_ctrl(kstate, kr) || scan == 0x73 || scan == 0x74;
	short dir = 0;

	if (scan == 0x4b || scan == 0x73)
		dir = -1;
	else if (scan == 0x4d || scan == 0x74)
		dir = 1;
	if (dir) {
		if (bidi_is_rtl(buf, *len))	/* Hebrew: left goes forward */
			dir = -dir;
		if (shift)
			*cur = dir < 0 ? 0 : *len;
		else if (ctrl) {
			short p = *cur;
			if (dir < 0) {
				while (p > 0 && is_space(buf[p - 1]))
					p--;
				while (p > 0 && !is_space(buf[p - 1]))
					p--;
			} else {
				while (p < *len && !is_space(buf[p]))
					p++;
				while (p < *len && is_space(buf[p]))
					p++;
			}
			*cur = p;
		} else {
			*cur += dir;
			if (*cur < 0)
				*cur = 0;
			if (*cur > *len)
				*cur = *len;
		}
		return 1;
	}
	if (ascii == 0x08) {			/* Backspace */
		if (*cur > 0) {
			memmove(buf + *cur - 1, buf + *cur, *len - *cur);
			(*len)--;
			(*cur)--;
		}
		return 1;
	}
	if (ascii == 0x7f || scan == 0x53) {	/* Delete */
		if (*cur < *len) {
			memmove(buf + *cur, buf + *cur + 1, *len - *cur - 1);
			(*len)--;
		}
		return 1;
	}
	c = key_char(kstate, kr);	/* common's: the Hebrew layout's letter, or the key's own */
	if (c < 32 || c == 127)
		c = 0;
	if (c) {
		if (*len < max) {
			memmove(buf + *cur + 1, buf + *cur, *len - *cur);
			buf[*cur] = c;
			(*len)++;
			(*cur)++;
		}
		return 1;
	}
	return 0;
}

/* Draws the editable text in the area from x (cols characters wide) and
 * the cursor; scrolls *start to keep the cursor visible. Hebrew text is
 * shown right to left and right-aligned. */
static void edit_draw(const char *buf, short len, short cur, short *start,
		      short x, short y, short cols)
{
	static char vis[BIDI_MAX];
	static short pos[BIDI_MAX];
	static u8 odd[BIDI_MAX];
	short n, c, rtl, x0, xc;

	if (cols > BIDI_MAX)
		cols = BIDI_MAX;
	if (cur < *start)
		*start = cur;
	if (cur > *start + cols - 1)
		*start = cur - (cols - 1);
	if (*start > 0 && len - *start < cols - 1)
		*start = len - (cols - 1) > 0 ? len - (cols - 1) : 0;
	n = len - *start;
	if (n > cols)
		n = cols;
	c = cur - *start;

	if (n == 0) {
		fill(x, y, x + 1, y + ch - 1, 1);
		return;
	}
	rtl = bidi_is_rtl(buf, len);
	if (!rtl && !bidi_has_rtl(buf + *start, n)) {
		text_white(x, y, buf + *start, n, 0, 1);
		xc = x + c * cw;
	} else {
		bidi_visual_map(buf + *start, n, rtl, vis, pos, odd);
		x0 = rtl ? x + cols * cw - n * cw : x;
		text(x0, y, vis, n, 0, 1);
		/* the cursor sits before character c, on its leading side */
		if (c < n)
			xc = x0 + (odd[c] ? pos[c] + 1 : pos[c]) * cw;
		else
			xc = x0 + (odd[n - 1] ? pos[n - 1] : pos[n - 1] + 1) * cw;
	}
	if (xc > x)
		xc--;
	fill(xc, y, xc + 1, y + ch - 1, 1);
}

static void draw_input(void)
{
	short y = wy + wh - input_h;
	short x1 = px + cw / 2, x2 = px + pw - cw / 2 - 1;
	short y1 = y + 2, y2 = wy + wh - 3;
	const char *prompt = search_mode ? "Find: " : "> ";
	short pl = strlen(prompt);
	short avail = (x2 - x1) / cw - pl - 2 - (hebrew_kbd ? 3 : 0);
	short tyy = y1 + (y2 - y1 - ch) / 2 + 1;
	short tx0 = on_byte(x1 + cw / 2, x1);

	fill(px, y, px + pw - 1, wy + wh - 1, 0);
	line(px, y, px + pw - 1, y, 1);
	line(x1, y1, x2, y1, 1);
	line(x2, y1, x2, y2, 1);
	line(x2, y2, x1, y2, 1);
	line(x1, y2, x1, y1, 1);
	text(tx0, tyy, prompt, pl, 1, 1);
	if ((natt || held_n) && !search_mode) {
		/* what is attached, or waits for the reply's end: [NAME.TXT] or
		   [3 files], before the text */
		char a[20];
		short n;
		if (natt + held_n == 1) {
			const char *nm = natt ? att_name[0] : held[0], *q;
			for (q = nm; *q; q++)
				if (*q == '\\' || *q == ':')
					nm = q + 1;
			strcpy(a, "[");
			strlcpy_(a + 1, nm, 14);
			strcat(a, "] ");
		} else {
			*put_num(a + 1, natt + held_n) = 0;
			a[0] = '[';
			strcat(a, " files] ");
		}
		n = strlen(a);
		if (n < avail - 8) {
			text(tx0 + pl * cw, tyy, a, n, 1, 1);
			tx0 += n * cw;
			avail -= n;
		}
	}
	if (inlen == 0 && !search_mode) {
		const char *ph = held_n ? "sent when Claude has answered" : busy && !drop_old ? "Claude is replying..." :
				 natt ? "Return sends it" : "Reply to Claude...";
		short n = strlen(ph);
		if (n > avail)
			n = avail;
		text(tx0 + pl * cw, tyy, ph, n, grey_fx(), grey_pen());
		fill(tx0 + pl * cw, tyy, tx0 + pl * cw + 1, tyy + ch - 1, 1);
	} else {
		edit_draw(input, inlen, in_cur, &in_start, tx0 + pl * cw, tyy,
			  avail + 1);
	}
	/* the keyboard types Hebrew: the family's badge at the field's right
	   end (common's hebrew_badge_right, guideline 5.3; nothing while off) */
	hebrew_badge_right(vh, x1 + 1, y1 + 1, x2 - x1 - 1, y2 - y1 - 1, 1);
}

static short rc_intersect(const short *a, short *b)
{
	/* a, b: x,y,w,h. result in b */
	short x1 = a[0] > b[0] ? a[0] : b[0];
	short y1 = a[1] > b[1] ? a[1] : b[1];
	short x2 = (a[0] + a[2] < b[0] + b[2]) ? a[0] + a[2] : b[0] + b[2];
	short y2 = (a[1] + a[3] < b[1] + b[3]) ? a[1] + a[3] : b[1] + b[3];
	b[0] = x1;
	b[1] = y1;
	b[2] = x2 - x1;
	b[3] = y2 - y1;
	return x2 > x1 && y2 > y1;
}

/* redraw the parts in mask that intersect area, honouring the rect list */
static short tip_covers(short x, short y, short w, short h);
static void hide_tip(void);

/* the areas (x, y, w, h each) of the window drawn again, in one turn of
   the AES's (wind_update, the pointer, the font, the window's rectangles
   once): two list rows of a press cost an 8 MHz ST some 23 ms less than
   one redraw each */
static void redraw_areas(short mask, short (*areas)[4], short na);
static short dot_row;		/* D_DOT's row */
static void draw_dot(short j);

static void redraw(short mask, short ax, short ay, short aw, short ah)
{
	short a[1][4];
	a[0][0] = ax;
	a[0][1] = ay;
	a[0][2] = aw;
	a[0][3] = ah;
	redraw_areas(mask, a, 1);
}

static void redraw_areas(short mask, short (*areas)[4], short na)
{
	short r[4], area[4], scr[4], k, n = 0;
	short text_from = mask & D_TEXT ? text_dirty_row : 0;
	short keep_id = cur_font_id, keep_pt = cur_font_pt, keep_cw = cw, keep_ch = ch;

	if (win < 0 || win_icon)
		return;
	scr[0] = 0;
	scr[1] = 0;
	scr[2] = scr_w;
	scr[3] = scr_h;
	for (k = 0; k < na; k++) {
		if (tip_covers(areas[k][0], areas[k][1], areas[k][2], areas[k][3]))
			hide_tip();	/* put back first: what is drawn now is newer */
		if (rc_intersect(scr, areas[k]))
			n++;
		else
			areas[k][2] = areas[k][3] = 0;
	}
	if (!n)
		return;

	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	/* the window's own font, whatever the VDI was left with: the font
	   selector's sample, or the font being measured. Under NVDI another
	   id is another font (it drew the status line in Symbol) */
	set_font(font_id, font_pt);
	vswr_mode(vh, 2);	/* transparent text over our own fills */
	vsf_perimeter(vh, 0);
	vst_alignment(vh, 0, 5);
	wind_get(win, WF_FIRSTXYWH, &r[0], &r[1], &r[2], &r[3]);
	while (r[2] && r[3]) {
		for (k = 0; k < na; k++) {
			if (!areas[k][2])
				continue;
			area[0] = r[0];
			area[1] = r[1];
			area[2] = r[2];
			area[3] = r[3];
			if (!rc_intersect(areas[k], area))
				continue;
			clip[0] = area[0];
			clip[1] = area[1];
			clip[2] = area[0] + area[2] - 1;
			clip[3] = area[1] + area[3] - 1;
			text_clip(vh, clip);
			if (mask & (D_SIDEBAR | D_LIST))
				draw_sidebar();
			else if (mask & D_LOAD)
				draw_loadbar();
			else if (mask & D_WORDS)
				draw_status_words();
			else if (mask & D_DOT) {	/* a few pixels: off the screen, shown at once */
				short off = off_begin(vh, clip[0], clip[1], clip[2] - clip[0] + 1, clip[3] - clip[1] + 1);
				draw_dot(dot_row);
				if (off) {
					off_end();
					text_clip(vh, clip);
				}
			}
			else if (mask & D_STATUS) {
				/* the status drawn again in place (its ring, the
				   connection's words): off the screen and shown at
				   once (common offdraw), else on it as before */
				short off = clip[3] - clip[1] < OFF_ROWS &&
					    off_begin(vh, clip[0], clip[1], clip[2] - clip[0] + 1, clip[3] - clip[1] + 1);
				draw_status(0);
				if (off) {
					off_end();
					text_clip(vh, clip);
				}
			}
			if (mask & D_TITLE)
				draw_title();
			if (mask & D_TEXT)
				draw_text(text_from);
			if (mask & D_INPUT)
				draw_input();
		}
		wind_get(win, WF_NEXTXYWH, &r[0], &r[1], &r[2], &r[3]);
	}
	text_noclip(vh);
	set_font(keep_id, keep_pt);	/* and back to what the caller had */
	cw = keep_cw;
	ch = keep_ch;
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
}

static void update_slider(void)
{
	short size = 1000, pos = 0;
	if (nlines > rows) {
		size = (short)((long)rows * 1000 / nlines);
		pos = (short)((long)top_line * 1000 / (nlines - rows));
	}
	if (size < 30)
		size = 30;
	if (size != last_slider_size) {
		wind_set(win, WF_VSLSIZE, size, 0, 0, 0);
		last_slider_size = size;
	}
	if (pos != last_slider_pos) {
		wind_set(win, WF_VSLIDE, pos, 0, 0, 0);
		last_slider_pos = pos;
	}
}

static void icon_window(GRECT *area);

static void flush_dirty(void)
{
	if (win_icon) {
		/* nothing of it shows: all of it is drawn when it comes back */
		pending_scroll = 0;
		dirty = 0;
		text_dirty_row = 0x7fff;
		icon_window(0);
		return;
	}
	if (opening) {		/* "Loading..." stays until all of it is in */
		pending_scroll = 0;
		dirty &= ~D_TEXT;
		text_dirty_row = 0x7fff;
		if (!dirty)
			return;
	}
	if (pending_scroll) {
		if (text_dirty_row > 0 && blit_scroll(pending_scroll)) {
			short keep = rows - pending_scroll - 1;
			if (keep < text_dirty_row)
				text_dirty_row = keep < 0 ? 0 : keep;
		} else {
			text_dirty_row = 0;
		}
		pending_scroll = 0;
		dirty |= D_TEXT;
	}
	if (!dirty)
		return;
	/* a phase's words never with a reply's text: the next turn that
	   draws nothing else draws them (words_now; a streamed piece on a
	   Falcon 10 ms longer with them) */
	short keep = busy && (dirty & D_TEXT) && !(dirty & D_WHOLE) ? dirty & D_WORDS : 0;
	dirty &= ~keep;
	if (dirty & D_WHOLE) {
		text_dirty_row = 0;
		redraw(D_ALL, wx, wy, ww, wh);
	} else {
		/* the menu and list only: the header never changes, and the
		 * status area has its own update below */
		if (sb_hidden)
			dirty &= ~(D_SIDEBAR | D_LIST | D_STATUS | D_WORDS);
		if (dirty & D_SIDEBAR)
			redraw(D_SIDEBAR, wx, wy + title_h + 1, sb_w, status_y - 2 - (wy + title_h + 1));
		else if (dirty & D_LIST)
			redraw(D_LIST, wx, list_y - 2, sb_w, status_y - list_y);
		if (dirty & D_STATUS)
			redraw(D_STATUS, wx, status_y - 1, sb_w, wy + wh - status_y + 1);
		else if ((dirty & D_WORDS) && st_dtx >= 0)
			redraw(D_WORDS, st_dtx, status_y, st_wend - st_dtx, row_h);
		if (dirty & D_TITLE)
			redraw(D_TITLE, px, wy, pw, title_h + 1);
		if ((dirty & D_LOAD) && !(dirty & D_TEXT)) {	/* a whole text's redraw draws it too */
			short b[4];
			loadbar_box(b);
			redraw(D_LOAD, b[0], b[1], b[2], b[3]);
		}
		if (dirty & D_TEXT) {
			short r0 = text_dirty_row < rows ? text_dirty_row : rows;
			short y0 = ty + r0 * ch;
			text_diff = 1;
			redraw(D_TEXT, px, y0, pw, wy + wh - input_h - y0);
			text_diff = 0;
		}
		if (dirty & D_INPUT)
			redraw(D_INPUT, px, wy + wh - input_h, pw, input_h);
	}
	if (dirty & D_TEXT)
		slider_due = 1;
	dirty = keep;
	text_dirty_row = 0x7fff;
}

/* the status line's words alone, in a turn that draws nothing else */
static void words_now(void)
{
	if ((dirty & D_WORDS) && !win_icon) {
		if (!sb_hidden && st_dtx >= 0)
			redraw(D_WORDS, st_dtx, status_y, st_wend - st_dtx, row_h);
		dirty &= ~D_WORDS;
	}
}

/* ------------------------------------------------------------------ */
/* protocol: lines from the bridge                                     */
/* ------------------------------------------------------------------ */

static short split(char *s, char **f, short max)
{
	short n = 0;
	f[n++] = s;
	while (*s && n < max) {
		if (*s == '\t') {
			*s = 0;
			f[n++] = s + 1;
		}
		s++;
	}
	return n;
}

static void item_flags(ITEM *it, const char *q)
{
	for (; *q; q++) {
		if (*q == 'P')
			it->pinned = 1;
		else if (*q == 'U')
			it->unread = 1;
		else if (*q == 'W' || *q == 'A')
			it->state = *q;
	}
}

static void redraw_dot(short i);
static void redraw_item_row(short i);

/* Claude's answer has come while the window is behind another or an
   icon: a notification where BGEM.NG runs (the guidelines, 4.5; a tester,
   27 Oct 2026), its Show bringing the window to the front; elsewhere
   nothing, as before */
static void on_resize(void);

static void answer_show(short id, short button)
{
	(void)id;
	if (button != 1)
		return;
	if (win_icon) {
		wind_set(win, WF_UNICONIFY, norm_x, norm_y, norm_w, norm_h);
		win_icon = 0;
		on_resize();
	}
	wind_set(win, WF_TOP, 0, 0, 0, 0);
}

static void answered(void)
{
	short top, d;
	wind_get(0, WF_TOP, &top, &d, &d, &d);
	if (win_icon || top != win)
		notify_send("Claude answered", chat_title[0] ? chat_title : "A new chat", "Show", 1);
}

/* the chat or session opened last, while what the bridge is still sending
   of the one before goes by unshown (2 Dec 2026: another chat clicked
   while one came in changed the title, and the first chat's text went on
   coming): its lines are dropped until the bridge names this one (C), or
   the old one's end (S, the last line of every command; Y 0, the end of a
   reply it stopped following, and the start of an error's message) */
static char want_id[40];

static void handle_line(char *s)
{
	char *f[4];
	short n = split(s, f, 4);
	char c = f[0][0];

	if (!online) {
		online = 1;
		dirty |= D_STATUS;
	}
	last_rx = tos_ms();
	ping_at = 0;		/* the gateway is there */
	if (f[0][1] != 0)
		return;		/* all bridge commands are one letter */

	short draining = want_id[0] != 0;	/* this line may be the old chat's */
	if (want_id[0]) {	/* the chat before: its text unshown */
		if (c == 'C' && n > 1 && !strcmp(f[1], want_id)) {
			want_id[0] = 0;
		} else if (c == 'S') {
			want_id[0] = 0;
		} else if (c == 'Y' && n > 1 && f[1][0] == '0') {
			/* the end of the reply before (a Code session followed, a
			   chat's answer): its title, its id and its command's S
			   still come before this chat's lines, and that S had ended
			   the opening, so this chat came in line by line (9 Dec
			   2026) */
			want_id[0] = 0;
			drop_old = 2;
		} else if (strchr("CRMPHgcfBZ", c)) {
			return;
		}
	}

	if (drop_old) {		/* New chat, Account or another chat while a reply came in */
		if (c == 'S') {
			drop_old = 0;
			draining = 1;	/* the reply before's command ends: not this chat's */
		}
		else if (drop_old == 1 && c == 'Y' && n > 1 && f[1][0] == '0')
			drop_old = 2;
		else if (drop_old == 1 ? strchr("CRMPHgcfBZT", c) != 0 : c == 'C' || c == 'T')
			return;
	}

	if (draining && (c == 'S' || c == 'Y')) {
		;		/* the old chat's end, not this one's */
	} else if ((opening || open_wait) && (c == 'S' || c == 'Y')) {
		open_wait = 0;
		if (load_total) {	/* its bar gone with it */
			load_total = 0;
			text_dirty_row = 0;
			dirty |= D_TEXT;
		}
		if (opening) {	/* all of it in: its end, drawn once */
			opening = 0;
			top_line = nlines - rows;
			clamp_top();
			pending_scroll = 0;
			text_dirty_row = 0;
			dirty |= D_TEXT;
			slider_due = 1;
		}
	} else if (open_wait && c == 'R') {
		open_wait = 0;
		opening = 1;
	}

	switch (c) {
	case 'S':			/* S <status> : the connection to claude.ai */
		if (n > 1 && strcmp(status, f[1])) {
			strlcpy_(status, f[1], sizeof(status));
			dirty |= D_STATUS;
		}
		list_loading = 0;
		break;
	case 'u':			/* u [<percent> <reset> [<label>]] : usage; bare: none */
		{
			short v = -1;
			const char *q = n > 1 ? f[1] : "";
			if (*q) {
				for (v = 0; *q >= '0' && *q <= '9'; q++)
					v = v * 10 + (*q - '0');
				if (v > 100)
					v = 100;
			}
			q = n > 3 && *f[3] ? f[3] : "Session";
			if (v != usage_pct || strcmp(usage_rst, n > 2 ? f[2] : "") ||
			    strcmp(usage_lbl, q)) {
				usage_pct = v;
				strlcpy_(usage_rst, n > 2 ? f[2] : "", sizeof(usage_rst));
				strlcpy_(usage_lbl, q, sizeof(usage_lbl));
				dirty |= D_STATUS;
			}
		}
		break;
	case 'l':			/* l <done> <total> <caption> : how far the chat being
				   opened has come (Gateway 2.2); drawn only while it is */
		if ((opening || open_wait) && n > 2) {
			long d = 0, t = 0;
			const char *q;
			for (q = f[1]; *q >= '0' && *q <= '9'; q++)
				d = d * 10 + (*q - '0');
			for (q = f[2]; *q >= '0' && *q <= '9'; q++)
				t = t * 10 + (*q - '0');
			load_done = d;
			load_total = t;
			strlcpy_(load_cap, n > 3 ? f[3] : "Loading", sizeof(load_cap));
			dirty |= t ? D_LOAD : D_TEXT;
			if (!t)
				text_dirty_row = 0;
		}
		break;
	case 'N':			/* N <text> : a passing notice */
		strlcpy_(notice, n > 1 ? f[1] : "", sizeof(notice));
		notice_until = ticks + 125;	/* ~5 s at most; "" clears it */
		dirty |= D_TITLE | (list_loading ? D_SIDEBAR : 0);
		break;
	case 'L':			/* L <kind> <title> : start a list */
		/* a list asked for before Search was picked: keep the pane empty */
		drop_list = search_mode && !(n > 1 && !strcmp(f[1], "SEARCH"));
		if (drop_list)
			break;
		if (n > 1)
			strlcpy_(list_kind, f[1], sizeof(list_kind));
		strlcpy_(list_title, n > 2 ? f[2] : "", sizeof(list_title));
		nitems = 0;
		list_top = 0;
		lcur = -1;
		menu_target = -1;
		nav_pending = -1;
		list_loading = 0;
		/* drawn when the list ends ('E'), once: a list that came over
		   two turns of the loop was drawn empty, then whole (TOS 1.04,
		   an 8 MHz ST: 190 ms more at the start, the hub's runq256) */
		break;
	case 'I':			/* I <id> <label> */
		if (!drop_list && nitems < MAXITEMS && n > 2) {
			strlcpy_(items[nitems].id, f[1], sizeof(items[0].id));
			strlcpy_(items[nitems].label, f[2], sizeof(items[0].label));
			items[nitems].pinned = items[nitems].unread = items[nitems].state = 0;
			if (n > 3)		/* flags: P pinned, U unread, W working, A waits */
				item_flags(&items[nitems], f[3]);
			items[nitems].heading = 0;
			nitems++;
		}
		break;
	case 'd':			/* d <id> <flags> : an item's dot changed */
		if (n > 1) {
			short i;
			for (i = 0; i < nitems; i++)
				if (!items[i].heading && !strcmp(items[i].id, f[1])) {
					items[i].pinned = items[i].unread = items[i].state = 0;
					item_flags(&items[i], n > 2 ? f[2] : "");
					redraw_item_row(i);	/* the dot, and the label's look */
					break;
				}
		}
		break;
	case 'X':			/* X <label> : a heading in the list ("Today") */
		if (!drop_list && nitems < MAXITEMS && n > 1) {
			items[nitems].id[0] = 0;
			strlcpy_(items[nitems].label, f[1], sizeof(items[0].label));
			items[nitems].pinned = items[nitems].unread = items[nitems].state = 0;
			items[nitems].heading = 1;
			nitems++;
		}
		break;
	case 'F':			/* F <name>: where to save the artifact or file? */
		if (n > 1 && save_id[0])
			choose_save_file(f[1]);
		break;
	case 'D':			/* D <hex> [<size>]: a piece of the file being saved;
				   the first one says the whole file's size (1.49's bridge) */
		if (save_fd >= 0 && n > 1)
			save_chunk(f[1], n > 2 ? atol(f[2]) : 0);
		break;
	case 'G':			/* G <size>: the file is complete */
		finish_save();
		break;
	case 'Q':			/* start a picker list */
		npick = 0;
		break;
	case 'J':			/* J <id> <label> : picker entry */
		if (npick < PICKMAX && n > 2) {
			strlcpy_(pick_id[npick], f[1], sizeof(pick_id[0]));
			strlcpy_(pick_label[npick], f[2], sizeof(pick_label[0]));
			npick++;
		}
		break;
	case 'W':			/* show the picker */
		show_picker();
		break;
	case 'E':			/* end of list: its title and rows, drawn once;
					   the navigation too if its highlight moved */
		dirty |= nav_shown == nav_mask() ? D_LIST : D_SIDEBAR;
		break;
	case 'C':			/* C <id> : current chat (for highlight) */
		/* just started, the pane is empty: don't highlight the chat
		 * the bridge kept from our last run */
		if (fresh)
			break;
		if (strcmp(cur_id, n > 1 ? f[1] : "")) {
			strlcpy_(cur_id, n > 1 ? f[1] : "", sizeof(cur_id));
			dirty |= D_LIST;
		}
		break;
	case 'T':			/* T <title> */
		if (strcmp(chat_title, n > 1 ? f[1] : "")) {
			strlcpy_(chat_title, n > 1 ? f[1] : "", sizeof(chat_title));
			dirty |= D_TITLE;
		}
		break;
	case 'R':			/* reset conversation pane */
		clear_text();
		break;
	case 'M':			/* M <role> : begin message */
		ph_role = n > 1 && f[1][0] ? f[1][0] : 'A';
		begin_message(ph_role);
		/* a reply you are waiting for, not a chat being opened */
		reply_off = ph_role == 'A' && phase != PH_NONE ? hdr_off : -1;
		reply_at = tos_ms();
		break;
	case 'P':			/* P <text> : append text */
		if (n > 1) {
			short k = strlen(f[1]);
			append(f[1], k);
			if (phase >= PH_WORK && ph_role == 'A') {
				set_phase(PH_RECV);
				phase_bytes(k);
			}
		}
		break;
	case 'H': {			/* H <text> : bold heading paragraph */
		char m = MK_BOLD;
		if (tlen > 0 && tb[tlen - 1] != '\n')
			append("\n", 1);
		append(&m, 1);
		if (n > 1)
			append(f[1], strlen(f[1]));
		append("\n", 1);
		break;
	}
	case 'g': {			/* g <text> : a grey line (a tool step) */
		char m = MK_GREY;
		if (tlen > 0 && tb[tlen - 1] != '\n')
			append("\n", 1);
		append(&m, 1);
		if (n > 1)
			append(f[1], strlen(f[1]));
		append("\n", 1);
		break;
	}
	case 'f': {			/* f <id> <label> : a file of the chat, saveable */
		char m = MK_GREY;
		if (tlen > 0 && tb[tlen - 1] != '\n')
			append("\n", 1);
		append(&m, 1);		/* (a full buffer is trimmed first) */
		if (n > 2 && strlen(f[1]) < sizeof(cfile[0].id)) {
			if (ncfile == MAXFILES) {	/* the oldest goes */
				memmove(cfile, cfile + 1, (MAXFILES - 1) * sizeof(cfile[0]));
				ncfile--;
			}
			cfile[ncfile].off = tlen - 1;
			strcpy(cfile[ncfile++].id, f[1]);
		}
		if (n > 2)
			append(f[2], strlen(f[2]));
		append("\n", 1);
		break;
	}
	case 'c': {			/* c <text> : a line of a code block */
		char m = MK_CODE;
		if (tlen > 0 && tb[tlen - 1] != '\n')
			append("\n", 1);
		append(&m, 1);
		if (n > 1)
			append(f[1], strlen(f[1]));
		append("\n", 1);
		break;
	}
	case 'B':			/* line break */
		append("\n", 1);
		break;
	case 'Z':			/* end of message */
		if (tlen > 0 && tb[tlen - 1] != '\n')
			append("\n", 1);
		break;
	case 'O':			/* start of the model and effort lists */
		nmodel = neffort = 0;
		break;
	case 'V':			/* V <id> <label> : a model */
		if (nmodel < NMODEL && n > 2) {
			strlcpy_(mod_id[nmodel], f[1], sizeof(mod_id[0]));
			strlcpy_(mod_lab[nmodel], f[2], sizeof(mod_lab[0]));
			nmodel++;
		}
		break;
	case 'U':			/* U <id> <label> : an effort level */
		if (neffort < NEFFORT && n > 2) {
			strlcpy_(eff_id[neffort], f[1], sizeof(eff_id[0]));
			strlcpy_(eff_lab[neffort], f[2], sizeof(eff_lab[0]));
			neffort++;
		}
		break;
	case 'K':			/* K <model> <effort> : the current choice */
		strlcpy_(cur_model, n > 1 ? f[1] : "", sizeof(cur_model));
		strlcpy_(cur_effort, n > 2 ? f[2] : "", sizeof(cur_effort));
		dirty |= D_TITLE;
		/* after (re)connecting, ask for the model saved in CLAUDEST.INF */
		if (!pref_sent) {
			pref_sent = 1;
			if (pref_model[0] && (strcmp(pref_model, cur_model) ||
					      strcmp(pref_effort, cur_effort)))
				tx_cmd("CHOOSE", pref_model, pref_effort);
		}
		break;
	case 'p':			/* p : the bridge answers PING */
		can_ping = 1;
		break;
	case 'a':			/* a <name> : the bridge turned this attachment down */
		if (n > 1) {
			short i;
			for (i = 0; i < natt; i++)
				if (!strcmp(att_name[i], f[1])) {
					for (; i < natt - 1; i++)
						strcpy(att_name[i], att_name[i + 1]);
					natt--;
					dirty |= D_INPUT;
					break;
				}
		}
		break;
	case 'Y':			/* Y 0|1 : busy */
		{
			short was = busy;
			busy = n > 1 && f[1][0] == '1';
			if (was && !busy && drop_old != 2)
				answered();
			if (busy && phase == PH_SEND)
				set_phase(PH_WORK);
			else if (!busy)
				set_phase(PH_NONE);
		}
		dirty |= D_TITLE | D_INPUT;
		break;
	case 'A':			/* A <text> : alert box */
		flush_dirty();
		alert(1, "[1][%s][ OK ]", n > 1 ? f[1] : "");	/* wrapped, Hebrew in order */
		break;
	}
}

static void rx_byte(u8 c)
{
	if (c == '\n') {
		rxline[rxlen] = 0;
		handle_line(rxline);
		rxlen = 0;
	} else if (c != '\r') {
		if (rxlen < (short)sizeof(rxline) - 1)
			rxline[rxlen++] = c;
	}
}

static void ip_to_str(u32 ip, char *p)
{
	short i;
	for (i = 3; i >= 0; i--) {
		short v = (ip >> (i * 8)) & 0xff, d = 100;
		short started = 0;
		for (; d; d /= 10) {
			if (v / d || started || d == 1) {
				*p++ = '0' + v / d;
				started = 1;
			}
			v %= d;
		}
		if (i)
			*p++ = '.';
	}
	*p = 0;
}

static void tcp_failed(short code)
{
	char msg[64];
	strcpy(msg, "Offline: ");
	strlcpy_(msg + 9, sting_error(code), sizeof(msg) - 9);
	set_status(msg);
}

static void tcp_connect(void)
{
	char msg[64];
	short cn, r;

	next_connect = ticks + 375;	/* if this fails, try again in ~15 s */
	if (!sting_init()) {
		set_status("Offline: STinG not loaded");
		return;
	}
	if (!tcp_ip) {
		set_status("Type /connect <Gateway IP>");
		return;
	}
	strcpy(msg, "Connecting to ");
	ip_to_str(tcp_ip, msg + 14);
	set_status(msg);
	cn = sting_open(tcp_ip, tcp_port);
	(void)r;
	if (cn < 0) {
		tcp_failed(cn);
		return;
	}
	/* the connection opens in the background: poll_link() asks STinG
	   (without waiting) each time round, so menus, the About box and
	   everything else keep working meanwhile */
	tcp_opening = cn;
	opening_until = ticks + 8 * 25;		/* ~8 s */
}

/* is the connection being opened established yet? */
static void tcp_check_open(void)
{
	short cn = tcp_opening, r = sting_wait_established(cn, 0);
	if (r == E_NORMAL) {
		tcp_opening = -1;
		tcp_cn = cn;
		rxlen = 0;
		set_status("Connected, loading...");
		send_hello();
		return;
	}
	/* refused or reset: at once; otherwise until the time is up */
	if (r == E_REFUSE || r == E_RRESET || r == E_EOF || ticks >= opening_until) {
		tcp_opening = -1;
		sting_close(cn);
		tcp_failed(r == E_NORMAL ? E_CNTIMEOUT : r);
	}
}

/* what came, for 20 ms at most: then the events again (the guidelines'
   Speed), the rest on the next pass. STinG keeps what isn't read yet,
   and TCP slows the bridge down meanwhile, so nothing is lost; without
   the limit a pass took in 4 KB at network speed, and drawing it kept an
   ST from its events for 840 ms (a long chat arriving: 840 -> 230 ms on
   ST-1, 575 -> 130 on Falcon-4; 40 ms gave 235 and 165) */
/* 1: the last poll_link stopped at its budget with data still coming
   (a burst: the start's lists, models and usage) */
static short link_more;
static short starting = 1;	/* until the first key or click */

static void poll_link(void)
{
	static char buf[256];
	short budget;
	u32 t0 = tos_ms();

	link_more = 0;
	if (tcp_cn < 0) {
		if (tcp_opening >= 0)
			tcp_check_open();
		else if (ticks >= next_connect)
			tcp_connect();
		return;
	}
	for (budget = 16; budget > 0 && tcp_cn >= 0 && tos_ms() - t0 < 20; budget--) {
		short i, n = sting_count(tcp_cn);
		if (n == E_NODATA || n == 0)
			break;
		if (n < 0) {
			tcp_lost(n);
			break;
		}
		if (n > (short)sizeof(buf))
			n = sizeof(buf);
		n = sting_read(tcp_cn, buf, n);
		if (n < 0) {
			tcp_lost(n);
			break;
		}
		for (i = 0; i < n; i++)
			rx_byte((u8)buf[i]);
		link_more = budget == 1 || tos_ms() - t0 >= 20;	/* stopped with more to read */
	}
}

/* ---- settings: CLAUDEST.INF next to the program ---- */

static short parse_ip(const char *s, u32 *ip, u16 *port)
{
	u32 v = 0;
	short parts = 0, n = -1;
	for (;; s++) {
		if (*s >= '0' && *s <= '9') {
			n = (n < 0 ? 0 : n * 10) + (*s - '0');
			if (n > 255)
				return 0;
		} else if (*s == '.' || *s == ':' || *s == ' ' || *s == 0 || *s == '\r' || *s == '\n') {
			if (n < 0)
				return 0;
			v = (v << 8) | n;
			n = -1;
			if (++parts == 4)
				break;
			if (*s != '.')
				return 0;
		} else {
			return 0;
		}
	}
	*ip = v;
	if ((*s == ':' || *s == ' ') && port) {
		u16 p = 0;
		for (s++; *s >= '0' && *s <= '9'; s++)
			p = p * 10 + (*s - '0');
		if (p)
			*port = p;
	}
	return 1;
}

static void parse_config_line(const char *l)
{
	if (!memcmp(l, "tcp ", 4))	/* "serial", "baud" and "port": the cable's, gone */
		parse_ip(l + 4, &tcp_ip, &tcp_port);
	else if (!memcmp(l, "font ", 5)) {
		/* font <id> <points> <hebrew: 0 Atari, 1 ISO, 2 DOS> */
		short v[3] = { 1, 0, 0 }, k = 0;
		for (l += 5; *l && k < 3; k++) {
			while (*l == ' ')
				l++;
			v[k] = 0;
			while (*l >= '0' && *l <= '9')
				v[k] = v[k] * 10 + (*l++ - '0');
		}
		font_id = v[0] > 0 ? v[0] : 1;
		font_pt = v[1];		/* v[2], the Hebrew setting: gone in 2.11 */
	}
	else if (!memcmp(l, "model ", 6)) {
		/* model <id> [<effort>] */
		const char *e = l + 6;
		short k = 0;
		while (*e && *e != ' ' && k < (short)sizeof(pref_model) - 1)
			pref_model[k++] = *e++;
		pref_model[k] = 0;
		while (*e == ' ')
			e++;
		strlcpy_(pref_effort, e, sizeof(pref_effort));
	}
	else if (!memcmp(l, "sidebar ", 8)) {
		short v = 0;
		for (l += 8; *l >= '0' && *l <= '9'; l++)
			v = v * 10 + (*l - '0');
		sb_user = v;
	}
}

/* the AERA INF format (the guidelines, 6.1): "; notes", [SECTION] lines
 * and NAME=value, names in capitals but read in any case. Lines it
 * doesn't know are kept and written back as they were. */
#define INF_KEEP 1024
static char inf_keep[INF_KEEP];
static short inf_keep_len;

static void inf_path(char *out, short size, const char *name)
{
	strlcpy_(out, home_dir, size);
	strlcpy_(out + strlen(out), name, size - strlen(out));
}

/* NAME=... in l: 1, with *v at the value */
static short inf_key(const char *l, const char *name, const char **v)
{
	while (*name) {
		char c = *l++;
		if (c >= 'a' && c <= 'z')
			c -= 32;
		if (c != *name++)
			return 0;
	}
	while (*l == ' ' || *l == '\t')
		l++;
	if (*l++ != '=')
		return 0;
	while (*l == ' ' || *l == '\t')
		l++;
	*v = l;
	return 1;
}

static short inf_old;	/* an old key read: written once the new way */
static short nf_read;	/* NATFEATS= was in the file: a rig's, kept */
static short panes_read;	/* PANES= read: it wins over the old SIDEBAR= (D44) */
/* WINDOW=x,y,w,h (D43; 17 Nov 2026): the place kept, w 0 when none;
   the place the window opened at, to see at the quit whether it moved */
static short place_x, place_y, place_w, place_h;
static short open_x, open_y, open_w, open_h;

static u16 inf_num(const char **v)
{
	u16 n = 0;
	while (**v == ' ' || **v == ',')
		(*v)++;
	while (**v >= '0' && **v <= '9')
		n = n * 10 + (*(*v)++ - '0');
	return n;
}

/* one NAME=value line: 1 if ClaudeST knows the name */
static short inf_setting(const char *l)
{
	const char *v;
	if (inf_key(l, "HOST", &v)) {
		if (!parse_ip(v, &tcp_ip, 0))
			tcp_ip = 0;
	} else if (inf_key(l, "PORT", &v)) {
		u16 n = inf_num(&v);
		if (n)
			tcp_port = n;
	} else if (inf_key(l, "FONT", &v)) {
		/* FONT=name,points; before 2.5 FONT=id,points, read once and
		   written the new way (D43, D44): the id's name is found at
		   the start (font_apply) */
		const char *c = strrchr(v, ',');
		short digits = 1, k;
		for (k = 0; v + k < (c ? c : v + strlen(v)); k++)
			if (v[k] < '0' || v[k] > '9')
				digits = 0;
		if (digits && k) {
			u16 id = inf_num(&v);
			inf_old = 1;
			font_id = id ? id : 1;
			font_pt = inf_num(&v);
			font_name[0] = 0;
		} else {
			short n = c ? c - v : (short)strlen(v);
			if (n > (short)sizeof(font_name) - 1)
				n = sizeof(font_name) - 1;
			memcpy(font_name, v, n);
			font_name[n] = 0;
			if (!strcmp(font_name, "System font"))
				font_name[0] = 0;
			font_id = font_name[0] ? 0 : 1;		/* found by name at the start */
			font_pt = 0;
			if (c) {
				v = c + 1;
				font_pt = inf_num(&v);
			}
		}
	} else if (inf_key(l, "HEBFONT", &v)) {
		inf_old = 1;	/* the setting went in 2.11: read once, not written */
	} else if (inf_key(l, "LOG", &v)) {
		log_on = inf_num(&v) != 0;
	} else if (inf_key(l, "SYSFSEL", &v)) {
		sysfsel = inf_num(&v) != 0;
	} else if (inf_key(l, "NATFEATS", &v)) {
		/* the emulator's console, for the test rigs only (common's
		   nf.S; 15 Nov 2026): written back only when read */
		nf_on = inf_num(&v) != 0;
		nf_read = 1;
	} else if (inf_key(l, "DIALOGS3D", &v))
		;	/* no setting any more (the guidelines, 5.6; a tester,
			   27 Oct 2026): read without it, and not kept */
	else if (inf_key(l, "PANES", &v)) {
		sb_user = inf_num(&v);	/* the chat list's width */
		panes_read = 1;
	} else if (inf_key(l, "SIDEBAR", &v)) {
		/* before 2.11 (D43, D44): read once, written as PANES= */
		u16 n = inf_num(&v);
		if (!panes_read)
			sb_user = n;
		inf_old = 1;
	} else if (inf_key(l, "WINDOW", &v)) {
		place_x = inf_num(&v);
		place_y = inf_num(&v);
		place_w = inf_num(&v);
		place_h = inf_num(&v);
	}
	else if (inf_key(l, "MODEL", &v)) {
		short k = 0;
		while (*v && *v != ' ' && k < (short)sizeof(pref_model) - 1)
			pref_model[k++] = *v++;
		pref_model[k] = 0;
	} else if (inf_key(l, "EFFORT", &v))
		strlcpy_(pref_effort, v, sizeof(pref_effort));
	else
		return 0;
	return 1;
}

static void inf_line(const char *l)
{
	short n;
	if (*l == ';' || *l == '[')
		return;			/* notes and sections are written afresh */
	if (inf_setting(l))
		return;
	{
		const char *v;
		if (inf_key(l, "HEBREW", &v) || inf_key(l, "LINK", &v) || inf_key(l, "BAUD", &v) ||
		    inf_key(l, "SERIALPORT", &v))
			return;		/* retired: HEBREW (F10 only, guideline 5.3); the serial
				   cable's LINK, BAUD, SERIALPORT (2.3): not kept */
	}
	if (strchr(l, '=')) {		/* someone else's setting: keep it */
		n = strlen(l);
		if (inf_keep_len + n + 2 < INF_KEEP) {
			memcpy(inf_keep + inf_keep_len, l, n);
			inf_keep_len += n;
			inf_keep[inf_keep_len++] = '\r';
			inf_keep[inf_keep_len++] = '\n';
		}
		return;
	}
	parse_config_line(l);		/* the format before 1.38: "tcp 1.2.3.4 2323" */
}

static long inf_open(void)
{
	char path[160];
	long fd;
	inf_path(path, sizeof(path), "claudest.inf");
	fd = Fopen(path, 0);
	if (fd < 0) {			/* a save cut short after the old file went */
		inf_path(path, sizeof(path), "claudest.in$");
		fd = Fopen(path, 0);
	}
	if (fd < 0) {			/* settings from before the renames: */
		inf_path(path, sizeof(path), "eclaude.inf");
		fd = Fopen(path, 0);
	}
	if (fd < 0) {			/* EClaude's, then Claude ST's */
		inf_path(path, sizeof(path), "claude.inf");
		fd = Fopen(path, 0);
	}
	return fd;
}

static void load_config(void)
{
	char buf[2048], *p, *l;
	long fd = inf_open();
	long n;
	if (fd < 0)
		return;
	n = Fread((short)fd, sizeof(buf) - 1, buf);
	Fclose((short)fd);
	if (n <= 0)
		return;
	buf[n] = 0;
	inf_keep_len = 0;
	for (l = p = buf; ; p++) {
		if (*p == '\r' || *p == '\n' || *p == 0) {
			char end = *p;
			*p = 0;
			while (*l == ' ' || *l == '\t')
				l++;
			if (*l)
				inf_line(l);
			if (!end)
				break;
			l = p + 1;
		}
	}
}

static char *put_num(char *p, u16 v)
{
	short d = 10000, started = 0;
	for (; d; d /= 10) {
		if (v / d || started || d == 1) {
			*p++ = '0' + v / d;
			started = 1;
		}
		v %= d;
	}
	return p;
}

static char *inf_put(char *p, const char *note, const char *name, const char *val)
{
	strcpy(p, "; ");
	strcat(p, note);
	strcat(p, "\r\n");
	strcat(p, name);
	strcat(p, "=");
	strcat(p, val);
	strcat(p, "\r\n\r\n");
	return p + strlen(p);
}

static char *inf_put_num(char *p, const char *note, const char *name, u16 v)
{
	char n[8];
	*put_num(n, v) = 0;
	return inf_put(p, note, name, n);
}

/* name (next to the program) in one write: NAME.IN$ first, then renamed,
   so a reset in between never leaves half a file (the guidelines, 2.3) */
static void safe_save(const char *name, const char *tmpname, const char *data, long len)
{
	char path[160], tmp[160];
	long fd;
	inf_path(path, sizeof(path), name);
	inf_path(tmp, sizeof(tmp), tmpname);
	fd = Fcreate(tmp, 0);
	if (fd >= 0) {
		long n = Fwrite((short)fd, len, data);
		Fclose((short)fd);
		if (n == len) {
			Fdelete(path);
			if (Frename(tmp, path) == 0)
				return;
		}
		Fdelete(tmp);
	}
	fd = Fcreate(path, 0);		/* no room for both: as before */
	if (fd >= 0) {
		Fwrite((short)fd, len, data);
		Fclose((short)fd);
	}
}

static char inf_text[2048 + INF_KEEP];

/* the INF's whole text for the settings as they are now */
static short config_text(void)
{
	char v[24], *p = inf_text, *text = inf_text;

	strcpy(p, "; ClaudeST settings, written by CLAUDEST.PRG. Lines starting with ; are notes.\r\n"
		  "; Most of these are set in Options > Settings; see the guide.\r\n"
		  "; 1 means on, 0 means off.\r\n\r\n[OPTIONS]\r\n\r\n");
	p += strlen(p);
	v[0] = 0;
	if (tcp_ip)
		ip_to_str(tcp_ip, v);
	p = inf_put(p, "the Gateway's IP address (where the ClaudeST bridge runs)", "HOST", v);
	p = inf_put_num(p, "the Gateway's port, 2323 unless you changed it there", "PORT", tcp_port);
	{
		char *q = v;
		strcpy(q, font_id != 1 && font_name[0] ? font_name : "System font");
		q += strlen(q);
		*q++ = ',';
		*put_num(q, font_pt) = 0;
	}
	p = inf_put(p, "text font: its name (System font, or a GDOS font's), size in points (system font: 0, 8 small, 16 large)",
		    "FONT", v);
	p = inf_put_num(p, "write CLAUDEST.LOG at the quit: 1 on, 0 off (Options > Write a log)", "LOG", log_on);
	p = inf_put_num(p, "Save artifact as and Save file as: 1 the system file selector, 0 ClaudeST's own (Settings > General)", "SYSFSEL",
			sysfsel);
	p = inf_put_num(p, "the chat list's width in pixels, 0 = ClaudeST's choice (drag its edge)", "PANES", sb_user);
	if (place_w) {
		char *q = v;
		q = put_num(q, place_x);
		*q++ = ',';
		q = put_num(q, place_y);
		*q++ = ',';
		q = put_num(q, place_w);
		*q++ = ',';
		*put_num(q, place_h) = 0;
		p = inf_put(p, "the window's place and size: x,y,w,h (moved or sized, kept at the quit)", "WINDOW", v);
	}
	p = inf_put(p, "the model for new chats, empty = claude.ai's default (F9)", "MODEL", pref_model);
	p = inf_put(p, "its effort level, empty = the model's default", "EFFORT", pref_effort);
	if (nf_read)
		p = inf_put_num(p, "the emulator's console, for the test rigs (1 on)", "NATFEATS", (u16)nf_on);
	if (inf_keep_len) {
		strcpy(p, "; settings this version of ClaudeST doesn't use, kept as they were\r\n");
		p += strlen(p);
		memcpy(p, inf_keep, inf_keep_len);
		p += inf_keep_len;
	}
	*p = 0;
	return p - text;
}

/* the values CLAUDEST.INF's text is made from, as read at the start or
   last written: a save with the same values writes nothing (the
   guidelines, 6.1: the INF is written only when a setting changed). The
   values, not the text: an 8 MHz ST's start makes no 2 KB of text */
typedef struct {
	u32 ip;
	long nf;
	u16 port, pt, sys, log, sysfsel, panes, nf_read;
	short px, py, pw, ph;
	char font[sizeof(font_name)], model[sizeof(pref_model)], effort[sizeof(pref_effort)];
} INF_VALUES;
static INF_VALUES inf_was;
static short inf_was_set;	/* 0: write at the next save (an old form read) */

static void config_values(INF_VALUES *c)
{
	memset(c, 0, sizeof(*c));
	c->ip = tcp_ip;
	c->port = tcp_port;
	c->sys = font_id == 1 || !font_name[0];
	if (!c->sys)
		strcpy(c->font, font_name);
	c->pt = font_pt;
	c->log = log_on;
	c->sysfsel = sysfsel;
	c->panes = sb_user;
	c->nf_read = nf_read;
	c->nf = nf_read ? nf_on : 0;
	if (place_w) {
		c->px = place_x;
		c->py = place_y;
		c->pw = place_w;
		c->ph = place_h;
	}
	strcpy(c->model, pref_model);
	strcpy(c->effort, pref_effort);
}

/* the settings as read are the file's: a save of the same writes nothing */
static void config_read(void)
{
	config_values(&inf_was);
	inf_was_set = 1;
}

static void save_config(void)
{
	INF_VALUES now;
	short n;
	config_values(&now);
	if (inf_was_set && !memcmp(&now, &inf_was, sizeof(now)))
		return;		/* nothing changed: no open, no write */
	n = config_text();
	safe_save("claudest.inf", "claudest.in$", inf_text, n);
	inf_was = now;
	inf_was_set = 1;
}

/* a new address or port: connect there, and keep it */
static void use_address(void)
{
	if (tcp_cn >= 0)
		sting_close(tcp_cn);
	if (tcp_opening >= 0)
		sting_close(tcp_opening);
	tcp_cn = tcp_opening = -1;
	online = 0;
	rxlen = 0;
	next_connect = 0;	/* connect on the next tick */
	save_config();
}

/* ------------------------------------------------------------------ */
/* user actions                                                        */
/* ------------------------------------------------------------------ */

static void set_window_name(void)
{
	static char name[] = " ClaudeST ";
	wind_set_str(win, WF_NAME, name);
}

static void do_new_chat(void)
{
	drop_old = busy;	/* the reply before goes by unshown */
	open_code = 0;
	search_mode = 0;
	cur_id[0] = 0;
	strcpy(chat_title, "New chat");
	clear_text();
	begin_message('I');
	append("How can I help you today?", 25);
	tx_cmd("NEW", 0, 0);
	fresh = 0;
	dirty |= D_ALL;
}

/* switching to another area of the sidebar: empty the conversation pane
 * and start afresh, so nothing typed next lands in the previous chat */
static void clear_context(const char *title, const char *hint)
{
	cur_id[0] = 0;
	open_code = 0;
	strlcpy_(chat_title, title, sizeof(chat_title));
	clear_text();
	begin_message('I');
	append(hint, strlen(hint));
	tx_cmd("NEW", "QUIET", 0);
	fresh = 0;
	dirty |= D_ALL;
}

/* the Account page: plan, usage and when it resets, account details */
static void do_account(void)
{
	drop_old = busy;	/* the reply before goes by unshown */
	search_mode = 0;
	clear_context("Account", "Asking claude.ai about your account...");
	tx_cmd("ACCOUNT", 0, 0);
}

static void do_search(void)
{
	search_mode = 1;
	nav_pending = -1;
	inlen = in_cur = in_start = 0;
	input[0] = 0;
	/* no results yet: empty the list until a search is run */
	strlcpy_(list_kind, "SEARCH", sizeof(list_kind));
	strlcpy_(list_title, "Results", sizeof(list_title));
	nitems = 0;
	list_top = 0;
	lcur = -1;
	menu_target = -1;
	dirty |= D_SIDEBAR;
	clear_context("Search", "Type words from a chat's title in the box below "
		      "and press Return. Matching chats appear on the left.");
}

static void do_list(const char *kind)
{
	search_mode = 0;
	nav_pending = !strcmp(kind, "CODE") ? 3 : !strcmp(kind, "PROJECTS") ? 4 :
		      !strcmp(kind, "ARTIFACTS") ? 5 : 2;
	/* empty the list until the new one arrives */
	strlcpy_(list_title, nav_pending == 3 ? "Code" : nav_pending == 4 ? "Projects" :
		 nav_pending == 5 ? "Artifacts" : "Recents", sizeof(list_title));
	nitems = 0;
	list_top = 0;
	lcur = -1;
	menu_target = -1;
	list_loading = 1;
	dirty |= D_SIDEBAR;
	tx_cmd("LIST", kind, 0);
	if (!strcmp(kind, "PROJECTS"))
		clear_context("Projects", "Pick a project on the left to see its chats.");
	else if (!strcmp(kind, "ARTIFACTS"))
		clear_context("Artifacts", "Pick an artifact on the left to view it.");
	else if (!strcmp(kind, "CODE"))
		clear_context("Code", "Pick a Claude Code session on the left to read it. "
			      "What you type then goes to that session.");
	else
		clear_context("New chat", "Pick a chat on the left, or type below "
			      "to start a new one.");
}

/* a file attached to the next message: its data goes to the bridge now,
 * in hex lines (ATTACH <name> <size>, ADATA <hex>..., AEND), and the
 * bridge sends it with the message */
#define ATT_MAX (500L << 20)		/* claude.ai's limit for a file */
#define ATT_LINE 480			/* bytes in an ADATA line */
static void attach_file(const char *path)
{
	char hex[2 * ATT_LINE + 1], size[12], *buf;
	const char *name = path, *p;
	long fd, len, sent = 0, n, piece, got, off;
	short i, pct = -1;
	int tt;

	for (p = path; *p; p++)
		if (*p == '\\' || *p == ':')
			name = p + 1;
	if (!online) {
		alert(1, "[1][ClaudeST isn't connected|to the Gateway, so it can't|attach a file now.][ OK ]");
		return;
	}
	if (busy && !open_code) {	/* a chat's reply: after its end */
		if (held_n + natt >= MAXATT) {
			alert(1, "[1][claude.ai takes up to 20|files in a chat.][ OK ]");
			return;
		}
		strlcpy_(held[held_n++], path, sizeof(held[0]));
		dirty |= D_INPUT;
		return;
	}
	if (natt >= MAXATT) {
		alert(1, "[1][claude.ai takes up to 20|files in a chat.][ OK ]");
		return;
	}
	if (save_fd >= 0) {
		alert(1, "[1][A file is being saved:|attach this one when it's|done.][ OK ]");
		return;
	}
	fd = Fopen(path, 0);
	if (fd < 0) {
		alert(1, "[1][Can't read %s.][ OK ]", name);
		return;
	}
	len = Fseek(0, (short)fd, 2);
	Fseek(0, (short)fd, 0);
	if (len <= 0 || len > ATT_MAX) {
		Fclose((short)fd);
		alert(1, len <= 0 ? "[1][%s is empty.][ OK ]" : "[1][%s is bigger than|claude.ai takes (500 MB).][ OK ]", name);
		return;
	}
	{				/* the size in decimal (put_num takes 16 bits) */
		long v = len;
		short k = 0, j;
		char t[12];
		while (v) {
			t[k++] = '0' + (char)(v % 10);
			v /= 10;
		}
		for (j = 0; j < k; j++)
			size[j] = t[k - 1 - j];
		size[k] = 0;
	}
	tx_cmd("ATTACH", name, size);
	set_phase(PH_SEND);
	graf_mouse(BUSYBEE, 0);
	/* read in big pieces (the guidelines, 6.5), sent a line at a time */
	piece = get_cookie(0x5F435055L) >= 30 ? 32L * 1024 : 16L * 1024;	/* _CPU */
	buf = big_alloc(len < piece ? len : piece, &got, &tt);
	if (!buf) {
		buf = disk_buf;
		got = DISK_BUF;
	}
	piece = got < piece ? got : piece;
	while ((n = Fread((short)fd, piece, buf)) > 0) {
		for (off = 0; off < n; off += ATT_LINE) {
			static const char hx[] = "0123456789ABCDEF";
			short k = (short)(n - off < ATT_LINE ? n - off : ATT_LINE);
			const char *b = buf + off;
			for (i = 0; i < k; i++) {
				hex[2 * i] = hx[((u8)b[i]) >> 4];
				hex[2 * i + 1] = hx[b[i] & 15];
			}
			hex[2 * k] = 0;
			tx_cmd("ADATA", hex, 0);
			sent += k;
			phase_bytes(k);
			/* "Attaching 40%" (in tenths, without overflowing a long) */
			if ((sent == len ? 10 : sent / (len / 10 + 1)) != pct) {
				pct = (short)(sent == len ? 10 : sent / (len / 10 + 1));
				strcpy(notice, "Attaching ");
				*put_num(notice + 10, pct * 10) = 0;
				strcat(notice, "%");
				notice_until = ticks + 250;
				dirty |= D_TITLE;
				flush_dirty();
			}
			if (tcp_cn < 0)
				break;		/* the connection went */
		}
		if (off < n)
			break;
	}
	Fclose((short)fd);
	if (buf != disk_buf)
		big_free(buf);
	graf_mouse(ARROW, 0);
	set_phase(PH_NONE);
	if (sent != len) {
		tx_cmd("UNATTACH", 0, 0);
		natt = 0;
		alert(1, "[1][%s couldn't be sent|to the Gateway.][ OK ]", name);
		dirty |= D_INPUT;
		return;
	}
	tx_cmd("AEND", 0, 0);
	strlcpy_(att_name[natt++], name, sizeof(att_name[0]));
	dirty |= D_INPUT;
}

/* File > Attach file...: the GEM file selector, in the current folder */
static void choose_attach(void)
{
	static char path[160], file[16];
	short drv = (short)Dgetdrv(), button = 0, i;
	char full[180], *p;
	if (!path[0]) {
		path[0] = 'A' + drv;
		path[1] = ':';
		Dgetpath(path + 2, 0);
		p = path + strlen(path);
		if (p[-1] != '\\')
			*p++ = '\\';
		strcpy(p, "*.*");
	}
	file[0] = 0;
	flush_dirty();
	fsel_exinput(path, file, &button, "Attach a file");
	dirty |= D_ALL | D_WHOLE;	/* the selector covered the window */
	if (!button || !file[0])
		return;
	strcpy(full, path);
	p = full;
	for (i = 0; full[i]; i++)
		if (full[i] == '\\')
			p = full + i + 1;
	strcpy(p, file);
	attach_file(full);
}

static void submit(void)
{
	input[inlen] = 0;
	if (!search_mode && !memcmp(input, "/connect ", 9)) {
		u32 ip;
		u16 port = tcp_port;
		if (parse_ip(input + 9, &ip, &port)) {
			tcp_ip = ip;
			tcp_port = port;
			use_address();
		} else {
			alert(1, "[1][Use: /connect 192.168.1.50|or /connect 192.168.1.50:2323|(the Gateway's address)][ OK ]");
			return;
		}
	} else if (search_mode) {
		tx_cmd("FIND", input, 0);
		search_mode = 0;
		dirty |= D_SIDEBAR;
	} else if (held_n) {	/* the files first, after the reply */
		held_send = 1;
		strcpy(notice, "Sent when Claude has answered");
		notice_until = ticks + 250;
		dirty |= D_TITLE;
		return;
	} else if (inlen > 0 || natt) {
		if (fresh) {		/* not into the chat from our last run */
			tx_cmd("NEW", "QUIET", 0);
			fresh = 0;
		}
		tx_cmd("SEND", input, 0);
		set_phase(PH_SEND);
		natt = 0;		/* the bridge sends them with this message */
	} else {
		return;
	}
	inlen = in_cur = in_start = 0;
	input[0] = 0;
	dirty |= D_INPUT;
}

/* the files chosen while a chat's reply came in, now it has ended; then
   the message, if Return was pressed meanwhile */
static void send_held(void)
{
	short i, n = held_n;
	held_n = 0;
	for (i = 0; i < n && online; i++)
		attach_file(held[i]);
	if (held_send) {
		held_send = 0;
		submit();
	}
}

static void open_item(short i)
{
	ITEM *it = &items[i];
	if (it->heading)
		return;
	const char *kind = "CHAT";
	if (!strcmp(list_kind, "PROJECTS"))
		kind = "PROJECT";
	else if (!strcmp(list_kind, "ARTIFACTS"))
		kind = "ARTIFACT";
	else if (!strcmp(list_kind, "CODE"))
		kind = "CODE";
	if (!strcmp(it->id, "..")) {
		do_list("PROJECTS");
		return;
	}
	tx_cmd("OPEN", kind, it->id);
	fresh = 0;
	if (!strcmp(kind, "PROJECT")) {
		static char hint[120];
		strcpy(hint, "Pick a chat of this project on the left, or type below to "
		       "start a new chat in it.");
		clear_context(it->label, hint);
		/* the bridge stays in the project, so a new chat is created there */
	}
	if (!strcmp(kind, "CHAT") || !strcmp(kind, "CODE")) {
		open_code = !strcmp(kind, "CODE");
		load_total = 0;		/* another's bar, if one was coming */
		strlcpy_(cur_id, it->id, sizeof(cur_id));
		strlcpy_(want_id, it->id, sizeof(want_id));
		open_wait = 1;
		opening = 0;
		strlcpy_(chat_title, it->label, sizeof(chat_title));
		clear_text();
		begin_message('I');
		append("Loading...", 10);
		dirty |= D_LIST | D_TITLE;
	}
}

static void update_slider(void);

static void scroll_text(short delta)
{
	short old = top_line, d;
	top_line += delta;
	clamp_top();
	d = top_line - old;
	if (!d)
		return;
	/* what stays on the screen moves; only the rows that come in are
	   drawn (the clip leaves the others alone) */
	if (!pending_scroll && !(dirty & D_TEXT) && blit_scroll(d)) {
		short k = d > 0 ? d : -d;
		text_dirty_row = 0;
		redraw(D_TEXT, px, d > 0 ? ty + (rows - k) * ch : ty, pw, k * ch);
		text_dirty_row = 0x7fff;
		slider_due = 1;
		return;
	}
	text_dirty_row = 0;
	dirty |= D_TEXT;
}

static void list_scrolled(short old);

static void scroll_list(short delta)
{
	short old = list_top;
	list_top += delta;
	if (list_top > nitems - list_rows)
		list_top = nitems - list_rows;
	if (list_top < 0)
		list_top = 0;
	list_scrolled(old);
}

static void about(void);
static void keys_dialog(void);

/* is the gateway still there? Asked when nothing has passed either way
   for PING_QUIET and Claude isn't answering; a gateway that doesn't
   answer within PING_WAIT is taken as gone: offline, and connecting
   again as when it drops */
static void heartbeat(void)
{
	u32 now;
	if (!online || !can_ping || busy)
		return;
	now = tos_ms();
	if (!ping_at) {
		if (now - last_rx > PING_QUIET && now - last_tx > PING_QUIET) {
			tx_cmd("PING", 0, 0);
			ping_at = now;
		}
		return;
	}
	if (now - ping_at < PING_WAIT)
		return;
	ping_at = 0;
	can_ping = 0;
	online = 0;
	if (tcp_cn >= 0)
		sting_close(tcp_cn);
	tcp_cn = -1;
	next_connect = ticks + 125;	/* again in ~5 s */
	set_status("Gateway silent");	/* short: the sidebar is narrow */
}

static void reconnect(void)
{
	if (tcp_cn >= 0)
		sting_close(tcp_cn);
	if (tcp_opening >= 0)
		sting_close(tcp_opening);
	tcp_cn = tcp_opening = -1;
	online = 0;
	next_connect = 0;
}

/* ------------------------------------------------------------------ */
/* popup menus                                                         */
/* ------------------------------------------------------------------ */

static void wait_release(void)
{
	short mx, my, mb, ks, m[8], i;
	AEVENT e;
	for (;;) {
		graf_mkstate(&mx, &my, &mb, &ks);
		if (!(mb & 3))
			break;
		evnt_multi_(MU_TIMER, 0, 0, 0, 10, m, &e);
	}
	/* and a click the AES still holds, such as the one that chose the
	   menu item: a list under the pointer would take it as a choice, and
	   back in the window it lands where it was made, which after a new
	   font can be another sidebar row. 0x101, one click: waiting for two,
	   a zero timer comes first and the click is left to the main loop */
	for (i = 0; i < 4; i++) {
		evnt_multi_(MU_BUTTON | MU_TIMER, 0x101, 3, 0, 0, m, &e);
		if (!(e.which & MU_BUTTON))
			break;
	}
}

/* what a popup covered, repainted at once (unless popup.c put it back) */
static short popup_done(short r)
{
	short saved = text_dirty_row;
	if (popup_put_back)	/* the screen under it is back as it was */
		return r;
	text_dirty_row = 0;
	redraw(D_ALL, popup_area.x, popup_area.y, popup_area.w, popup_area.h);
	text_dirty_row = saved;
	return r;
}

/* list and right-click menus: the AERA programs' shared popup
 * (common/ui/popup.c), above the row it is for when there is no room
 * below. Labels are words: popup_m adds the margin (D15) */
static short menu_popup(short x, short y, short alt_y, const char *const *lab, short n)
{
	text_noclip(vh);	/* popup.c clips by vs_clip, not text.c */
	return popup_done(popup_m_alt(x, y, alt_y, lab, n));
}

/* ------------------------------------------------------------------ */
/* a small GEM-style dialog with one text field                        */
/* ------------------------------------------------------------------ */

static void toggle_hebrew(void);

static short dlg_x, dlg_y, dlg_w, dlg_h, fld_x, fld_y, fld_w, fld_cols;
static short btn_y, btn_h, ok_x, cancel_x, btn_w;

/* The own dialogs' AES objects (the guidelines, 5.6: "Buttons are the
 * AES's"; a tester, 27 Oct 2026): the box, its exit buttons and its
 * choices are a tree the AES draws (objc_draw), in its look, 3D where it
 * has one (dlg_3d); the text and the fields go over it with the VDI. A
 * dialog's place() builds it where the parts are now (own_begin,
 * own_add); its paint draws it first (own_frame). */
enum { OWN_MAX = 12 };
static OBJECT own_t[OWN_MAX];
static short own_ax[OWN_MAX], own_ay[OWN_MAX], own_n;
static short own_c[4];			/* the clip the paint keeps to */
static short own_band_h;		/* the title band's height */
static const char *own_band_name;

/* the dialog's tree, and the name its title band shows (D22, CONTROLS 1:
   a black band, row 0, the full width, white words a cell in, as the
   family's G_BOXTEXT te_color 0x1071 looks). In a window of the AES's
   the window's title says it: the band lies above the window (own_open's
   head), so it is never seen there */
static void own_begin_named(const char *name)
{
	memset(own_t, 0, sizeof(own_t));
	own_t[0].ob_next = own_t[0].ob_head = own_t[0].ob_tail = -1;
	own_t[0].ob_type = G_BOX;
	own_n = 1;
	own_band_name = name;
}

/* a button at x, y on the screen: an exit button, or a choice (RBUTTON) */
static short own_add(short x, short y, short w, short h, short flags, const char *label)
{
	short i = own_n++;
	OBJECT *o = &own_t[i];
	o->ob_next = 0;
	o->ob_head = o->ob_tail = -1;
	o->ob_type = G_BUTTON;
	o->ob_flags = SELECTABLE | flags;
	o->ob_spec = (long)label;
	o->ob_width = w;
	o->ob_height = h;
	own_ax[i] = x;
	own_ay[i] = y;
	if (own_t[0].ob_head < 0)
		own_t[0].ob_head = i;
	else
		own_t[i - 1].ob_next = i;
	own_t[0].ob_tail = i;
	return i;
}

/* object i and what is in it, within the paint's clip */
static void own_draw(short i)
{
	objc_draw(own_t, i, 8, own_c[0], own_c[1], own_c[2] - own_c[0] + 1, own_c[3] - own_c[1] + 1);
}

/* x1..x2, y1..y2 as the box has it: the AES's ground, never white
   (the guidelines, 5.6) */
static void own_clear(short x1, short y1, short x2, short y2)
{
	if (x1 < own_c[0])
		x1 = own_c[0];
	if (y1 < own_c[1])
		y1 = own_c[1];
	if (x2 > own_c[2])
		x2 = own_c[2];
	if (y2 > own_c[3])
		y2 = own_c[3];
	if (x1 <= x2 && y1 <= y2)
		objc_draw(own_t, 0, 8, x1, y1, x2 - x1 + 1, y2 - y1 + 1);
}

static void dlg_field(const char *buf, short len, short cur, short *start)
{
	short ty_ = fld_y + 3;

	fill(fld_x + 1, fld_y + 1, fld_x + fld_w - 2, fld_y + ch + 4, 0);
	edit_draw(buf, len, cur, start, fld_x + cw / 2, ty_, fld_cols - 1);
	/* beside the field: the family's badge while the keyboard types
	   Hebrew (common's hebrew_badge_right), the box's ground either way */
	own_clear(fld_x + fld_w + cw / 2 - 2, fld_y + 1, fld_x + fld_w + 3 * cw, fld_y + ch + 4);
	hebrew_badge_right(vh, fld_x + fld_w + cw / 2 - 2, fld_y + 1, 2 * cw + 2 + cw / 2, ch + 4, 1);
}

/* ClaudeST's own dialogs (the text box, Keys, Settings), drawn with the
 * VDI: over the screen on TOS and EmuTOS, as they always were; in a window
 * of the AES's where it runs several programs at once (MiNT, MagiC: the
 * guidelines, 3.5), with the dialog's name, a mover and a closer (as Esc).
 * A dialog gives its place() (its parts' places from dlg_x, dlg_y: a
 * window can be moved) and its paint(framed): all of it, framed with its
 * shadow over the screen, on white in a window, whose frame is the AES's.
 * In a window its heading, own_head high, would say the window's name
 * again (dlg_band's rule): the window starts below it, so dlg_y is
 * own_head above the window and the heading is never drawn. */
static void (*own_place)(void);
static void (*own_paint)(short framed);
static short own_win;			/* 1: the open one is in a window */
static short own_head;
static short own_clipr[4];

static void own_gem(void)
{
	vswr_mode(vh, 2);
	vsf_perimeter(vh, 0);
	vst_alignment(vh, 0, 5);
}

/* a piece of the dialog's window drawn again (dialog.c asks) */
static void own_piece(short x, short y, short w, short h)
{
	short c[4], d;
	dlg_area(&dlg_x, &dlg_y, &d, &d);
	dlg_y -= own_head;
	own_place();
	own_gem();
	c[0] = x;
	c[1] = y;
	c[2] = x + w - 1;
	c[3] = y + h - 1;
	text_clip(vh, c);
	memcpy(own_c, c, sizeof(own_c));
	own_paint(0);
}

/* the dialog (dlg_w by dlg_h at dlg_x, dlg_y) shown: the mouse is off on
   return over the screen, on in a window */
/* head: how far down the heading reaches (ch / 2 + 2 and its text) */
static void *own_under;		/* the screen under it (dlg_under), on TOS */

static void own_open(const char *name, short head, void (*place)(void), void (*paint)(short framed))
{
	own_band_h = head;
	own_place = place;
	own_paint = paint;
	own_win = 0;
	own_head = 0;
	if (dlg_windowed()) {
		short w = dlg_w, h = dlg_h - head;
		own_head = head;
		dlg_name(name);
		dlg_open_area(own_piece, &dlg_x, &dlg_y, &w, &h);	/* and drawn */
		if (dlg_in_window()) {
			own_win = 1;
			dlg_y -= head;
			place();
			return;
		}
		dlg_close();		/* no window to be had: as on TOS */
		own_head = 0;
	}
	/* on 16 pixels across, so its text is on a byte (the guidelines'
	   Speed: TOS 1.04 draws it 7 times as fast) */
	dlg_x = (dlg_x + 8) & ~15;
	if (dlg_x + dlg_w + 4 > scr_w)
		dlg_x -= 16;
	if (dlg_x < 0)
		dlg_x = 0;
	place();
	wind_update(BEG_UPDATE);
	wind_update(3);		/* BEG_MCTRL */
	/* FMD_START only where own_close's FMD_FINISH follows: with the
	   screen under it saved and put back, neither (MyAES keeps the area
	   from START to FINISH as ours, and our later drawing showed over
	   other windows: common's dialog.c, 14 Dec 2026) */
	own_under = dlg_under(dlg_x, dlg_y, dlg_w, dlg_h);
	if (!own_under)
		form_dial(FMD_START, dlg_x, dlg_y, dlg_w + 3, dlg_h + 3);
	graf_mouse(M_OFF, 0);
	own_gem();
	own_clipr[0] = 0;
	own_clipr[1] = 0;
	own_clipr[2] = scr_w - 1;
	own_clipr[3] = scr_h - 1;
	text_clip(vh, own_clipr);
	memcpy(own_c, own_clipr, sizeof(own_c));
	paint(1);
}

/* a left press at mx, my: on one of the dialog's buttons (EXIT), it is
   shown pressed while the pointer is over it, and acts only when let go
   over it (C7, the guidelines' 5.8: buttons on the release); the button,
   or -1 (let go elsewhere, or the press was on no button) */
static short own_cut(void);

static short own_press(short mx, short my)
{
	short i, in = 1, x, y, b, k, m[8];
	AEVENT e;
	for (i = 1; i < own_n; i++)
		if ((own_t[i].ob_flags & EXIT) && mx >= own_ax[i] && mx < own_ax[i] + own_t[i].ob_width &&
		    my >= own_ay[i] && my < own_ay[i] + own_t[i].ob_height)
			break;
	if (i >= own_n)
		return -1;
	for (;;) {
		short want = in ? SELECTED : 0;
		if ((own_t[i].ob_state & SELECTED) != want) {
			own_t[i].ob_state = (own_t[i].ob_state & ~SELECTED) | want;
			graf_mouse(M_OFF, 0);
			if (own_cut())
				own_draw(i);
			graf_mouse(M_ON, 0);
		}
		graf_mkstate(&x, &y, &b, &k);
		if (!(b & 1))
			break;
		in = x >= own_ax[i] && x < own_ax[i] + own_t[i].ob_width &&
		     y >= own_ay[i] && y < own_ay[i] + own_t[i].ob_height;
		evnt_multi_(MU_TIMER, 0, 0, 0, 20, m, &e);
	}
	if (in) {		/* what it does is drawn next: the button as it was */
		own_t[i].ob_state &= ~SELECTED;
		return i;
	}
	return -1;
}

/* after each event: where a moved window has its parts now */
static void own_moved(void)
{
	short d;
	if (own_win) {
		dlg_area(&dlg_x, &dlg_y, &d, &d);
		dlg_y -= own_head;
		own_place();
	}
}

/* before the dialog's loop draws part of it: 1, clipped to what of it
   may be drawn now; 0 when nothing (in a window behind another program's:
   the AES has it drawn when it shows) */
static short own_cut(void)
{
	short x = dlg_x, y = dlg_y + own_head, w = dlg_w, h = dlg_h - own_head, c[4];
	if (!own_win)
		return 1;		/* the screen, as at the start */
	if (!dlg_cut(&x, &y, &w, &h))
		return 0;
	own_gem();
	c[0] = x;
	c[1] = y;
	c[2] = x + w - 1;
	c[3] = y + h - 1;
	text_clip(vh, c);
	memcpy(own_c, c, sizeof(own_c));
	return 1;
}

/* the dialog put away, the window under it drawn again */
static void own_close(void)
{
	if (own_win) {
		dlg_close();	/* the AES asks for what was under it */
		own_win = 0;
		return;
	}
	text_noclip(vh);
	if (own_under) {
		/* what it covered, put back as it was: nothing under it is drawn
		   again (what changed meanwhile is dirty, and drawn after) */
		dlg_under_back(own_under);
		own_under = 0;
		wind_update(2);
		wind_update(END_UPDATE);
		return;
	}
	wind_update(2);
	wind_update(END_UPDATE);
	{
		short saved = text_dirty_row;
		text_dirty_row = 0;
		redraw(D_ALL, dlg_x, dlg_y, dlg_w + 3, dlg_h + 3);
		text_dirty_row = saved;
	}
	form_dial(FMD_FINISH, dlg_x, dlg_y, dlg_w + 3, dlg_h + 3);
}

/* the box and its buttons, drawn by the AES: over the screen with a
   form's outline, a line round it; in a window, whose frame is the
   AES's, none */
static void own_frame(short framed)
{
	OBJECT *r = own_t;
	short i, k = framed ? 3 : 0;
	r->ob_x = dlg_x + k;
	r->ob_y = dlg_y + k;
	r->ob_width = dlg_w - 2 * k;
	r->ob_height = dlg_h - 2 * k;
	r->ob_state = framed ? OUTLINED : 0;
	r->ob_spec = framed ? 0x00011100L : 0x00001100L;	/* white inside */
	for (i = 1; i < own_n; i++) {
		own_t[i].ob_x = own_ax[i] - r->ob_x;
		own_t[i].ob_y = own_ay[i] - r->ob_y;
	}

	own_t[own_n - 1].ob_flags |= LASTOB;
	dlg_3d(own_t);
	own_draw(0);
	{
		/* the band, the box's top row: its words in black on white,
		   then the row turned over (as a selected list row: on TOS's
		   screen the CPU's, where the AES's white-on-black G_BOXTEXT
		   cost Settings 20 ms on an ST) */
		short box[4], n = strlen(own_band_name);
		box[0] = r->ob_x;
		box[1] = r->ob_y;
		box[2] = r->ob_x + r->ob_width - 1;
		box[3] = r->ob_y + own_band_h - 1;
		if (n > r->ob_width / cw - 2)
			n = r->ob_width / cw - 2;
		fill(box[0], box[1], box[2], box[3], 0);
		text_white((box[0] + cw + 7) & ~7, box[1], own_band_name, n, 0, 1);
		scr_xor(vh, box);
		own_gem();	/* scr_xor leaves the writing mode as replace */
	}
}

/* the text box's state, for its paint */
static const char *td_title, *td_ok;
static char td_edit[128];
static short td_len, td_cur, td_start, td_tl;

static void td_place(void)
{
	fld_x = dlg_x + 2 * cw;
	fld_y = dlg_y + 2 * ch + 2;
	btn_y = dlg_y + dlg_h - btn_h - ch;
	ok_x = dlg_x + dlg_w - 2 * cw - btn_w;
	cancel_x = ok_x - btn_w - 2 * cw;
	own_begin_named(td_title);
	own_add(cancel_x, btn_y, btn_w, btn_h, EXIT, "Cancel");
	own_add(ok_x, btn_y, btn_w, btn_h, EXIT | DEFAULT, td_ok);
}

static void td_paint(short framed)
{
	own_frame(framed);
	/* the field */
	line(fld_x, fld_y, fld_x + fld_w - 1, fld_y, 1);
	line(fld_x + fld_w - 1, fld_y, fld_x + fld_w - 1, fld_y + ch + 5, 1);
	line(fld_x + fld_w - 1, fld_y + ch + 5, fld_x, fld_y + ch + 5, 1);
	line(fld_x, fld_y + ch + 5, fld_x, fld_y, 1);
	dlg_field(td_edit, td_len, td_cur, &td_start);
}

/* Asks for a line of text. buf holds the starting text and receives the
 * result (up to max-1 characters). Returns 1 for OK, 0 for Cancel.
 * Keys: typing, Backspace, Esc empties the field, Clr/Home to its start
 * (Shift+Clr/Home to its end; C14), F10 Hebrew,
 * Return OK, Undo (and the window's closer) Cancel (the guidelines, 3.5).
 * Mouse: the buttons. */
static short text_dialog(const char *title, const char *ok_label, char *buf, short max)
{
	short res = -1, m[8];
	AEVENT e;

	if (max > (short)sizeof(td_edit))
		max = sizeof(td_edit);
	strlcpy_(td_edit, buf, max);
	td_len = strlen(td_edit);
	td_cur = td_len;
	td_start = 0;
	td_title = title;
	td_tl = strlen(title);
	td_ok = ok_label;

	fld_cols = 44;
	if (fld_cols > ww / cw - 10)
		fld_cols = ww / cw - 10;
	fld_w = fld_cols * cw;
	btn_w = 10 * cw;
	btn_h = ch + 6;
	dlg_w = fld_w + 8 * cw;
	dlg_h = 3 * ch + btn_h + ch * 3;
	/* centred (CONTROLS 1: the dialog is always centred) */
	dlg_x = wx + (ww - dlg_w) / 2;
	dlg_y = wy + (wh - dlg_h) / 2;

	own_open(title, ch, td_place, td_paint);
	if (!own_win)
		graf_mouse(M_ON, 0);
	wait_release();

	while (res < 0) {
		dlg_evnt(MU_KEYBD | MU_BUTTON, 0x101, 3, 0, 0, m, &e);
		own_moved();
		if (e.which & MU_KEYBD) {
			u8 sc = e.kreturn >> 8, as = e.kreturn & 0xff;
			short changed = 1;
			if (as == 0x0d)
				res = 1;
			else if (dlg_cancel_key(e.kreturn, 1))	/* Undo, the closer */
				res = 0;
			else if (as == 0x1b)		/* Esc: empty it */
				td_len = td_cur = td_start = 0;
			else if (sc == 0x47) {		/* Clr/Home: its start, with Shift its end */
				td_cur = key_shift(e.kstate, e.kreturn) ? td_len : 0;
				changed = 1;
			}
			else if (sc == 0x44)
				toggle_hebrew();
			else if (clip_key(e.kreturn))
				changed = field_clip(clip_key(e.kreturn), td_edit, &td_len, &td_cur, max - 1);
			else
				changed = edit_key(td_edit, &td_len, &td_cur, max - 1, e.kstate, e.kreturn);
			if (changed && res < 0) {
				graf_mouse(M_OFF, 0);
				if (own_cut())
					dlg_field(td_edit, td_len, td_cur, &td_start);
				graf_mouse(M_ON, 0);
			}
		}
		if (e.which & MU_BUTTON) {
			short b = own_press(e.mx, e.my);
			if (b >= 0)
				res = own_ax[b] == ok_x;
			wait_release();
		}
	}
	own_close();
	dirty |= D_INPUT;	/* the HE badge may have changed */
	td_edit[td_len] = 0;
	if (res == 1)
		strlcpy_(buf, td_edit, max);
	return res;
}

/* Help > Keys..., and the Help key's button when no help viewer runs:
 * ClaudeST's keys, as in ECal and EContact. Any key or click closes it. */
static const char *const keys_k[][2] = {
	{ "Return", "send what you typed" },
	{ "F1  ^N", "a new chat" },
	{ "F2 F6 F3 F4", "Chats, Code, Projects, Artifacts" },
	{ "F5  ^F", "search the chat titles" },
	{ "Shift+^S", "hide or show the chat list" },
	{ "Tab, Return", "pick and open a sidebar item" },
	{ "Insert", "the item's menu (or right-click)" },
	{ "F8  F9", "account; model and effort" },
	{ "F10", "Hebrew keyboard on or off" },
	{ "\x01 \x02", "scroll the chat; Shift: a page" },
	{ "Clr/Home", "the top; Shift: the end" },
	{ "Shift+Del", "clear the reply line" },
	{ "^O", "attach a file; Bksp removes it" },
	{ "^C ^X ^V", "copy, cut, paste" },
	{ "^R", "reconnect to the Gateway" },
	{ "^,", "settings: the Gateway's address" },
	{ "Help", "the user guide" },
	{ "^U  ^Q", "close the window: quit" },
};
enum { KEYS_N = sizeof(keys_k) / sizeof(keys_k[0]), KEYCOL = 13 };
static short keys_lh;

static void keys_place(void)
{
	btn_y = dlg_y + dlg_h - btn_h - ch / 2 - 2;
	ok_x = dlg_x + (dlg_w - btn_w) / 2;
	own_begin_named("ClaudeST's keys");
	own_add(ok_x, btn_y, btn_w, btn_h, EXIT | DEFAULT, "OK");
}

static void keys_paint(short framed)
{
	short lh = keys_lh, i, y, x0 = dlg_x + 2 * cw;
	short cols = dlg_w / cw - 4 - KEYCOL;		/* room for the words */
	own_frame(framed);
	y = dlg_y + ch + 3 + lh / 2;	/* below the band */
	for (i = 0; i < KEYS_N && y + lh <= btn_y; i++, y += lh) {
		short n = strlen(keys_k[i][1]);
		text(x0, y, keys_k[i][0], strlen(keys_k[i][0]), 1, 1);
		text(x0 + KEYCOL * cw, y, keys_k[i][1], n < cols ? n : cols, 0, 1);
	}
}

static void keys_dialog(void)
{
	short m[8], done = 0;
	AEVENT e;

	keys_lh = ch + (ch >= 16 ? 2 : 0);
	btn_w = 10 * cw;
	btn_h = ch + 6;
	dlg_w = (KEYCOL + 36) * cw;
	if (dlg_w > ww - 2 * cw)
		dlg_w = ww - 2 * cw;
	dlg_h = ch + keys_lh * (KEYS_N + 2) + btn_h + ch;
	if (dlg_h > wh - 4) {		/* a low window: no space between rows */
		keys_lh = ch;
		dlg_h = ch + keys_lh * (KEYS_N + 2) + btn_h + ch;
	}
	if (dlg_h > wh - 4)
		dlg_h = wh - 4;
	dlg_x = wx + (ww - dlg_w) / 2;
	dlg_y = wy + (wh - dlg_h) / 2;

	own_open("ClaudeST's keys", ch, keys_place, keys_paint);
	if (!own_win)
		graf_mouse(M_ON, 0);
	wait_release();

	while (!done) {
		dlg_evnt(MU_KEYBD | MU_BUTTON, 0x101, 3, 0, 0, m, &e);
		if (e.which & MU_KEYBD)
			done = 1;
		if ((e.which & MU_BUTTON) && own_press(e.mx, e.my) >= 0)
			done = 1;	/* its OK, let go over it */
		if (e.which & MU_BUTTON)
			wait_release();
	}
	own_close();
}

/* ------------------------------------------------------------------ */
/* the text font (Options > Font), as in EMail and ECal                */
/* ------------------------------------------------------------------ */
/*
 * Options > Font... is the family's Font dialog (common/ui/fontsel.c):
 * the system font and the fixed-width GDOS fonts, by family, style and
 * size. ClaudeST lays text out in character cells, so only those are
 * listed; each font is measured once and the answer kept in
 * CLAUDEST.FNT.
 *
 * Where the system and bitmap fonts keep their Hebrew letters (the
 * Atari character set, or the ISO-8859-8 or DOS 862 places, as Israeli
 * system fonts and many GDOS fonts have them) is set in Options >
 * Settings. A vector font (Speedo, TrueType, Type 1) is asked through
 * NVDI for its Hebrew letters by Unicode (fontsel_hebrew); when it has
 * none, they are drawn in the system font in the same cells.
 */

static short probed_id = -1;

static void on_resize(void);

/* a vector font: its Hebrew letters by Unicode through NVDI, else the
   system font draws them */
static void probe_hebrew(short id)
{
	static short probed_mode, probed_why;
	short why = HW_NONE;
	if (id == 1) {
		heb_mode = HM_MAP;
		heb_why = HW_NONE;
		return;
	}
	if (id == probed_id) {
		heb_mode = probed_mode;
		heb_why = probed_why;
		return;
	}
	probed_id = id;
	/* a bitmap font draws the Atari codes itself; a vector font (or one
	   whose kind the VDI doesn't say) is asked for its Hebrew letters */
	heb_mode = fontsel_hebrew(id, 0, heb_idx, &why);
	heb_why = heb_mode == HM_SYSTEM ? why : HW_NONE;
	probed_mode = heb_mode;
	probed_why = heb_why;
}

/* common's text_font, only when the font is another: each call checks the
 * system font's form again and turns the CPU's text and fills off until a
 * first line has been drawn by the VDI and compared, and every redraw sets
 * the window's font (an 8 MHz ST: the sidebar's fills went to the VDI,
 * ~70 ms of each whole redraw; 13 Nov 2026: the start made faster) */
static short tf_id = -1, tf_w, tf_h;

static void text_font_as(short id, short w, short h)
{
	if (id == tf_id && w == tf_w && h == tf_h)
		return;
	tf_id = id;
	tf_w = w;
	tf_h = h;
	text_font(vh, id, w, h);
}

/* set the font; cw/ch become its cell size. 0 if it isn't there */
static short set_font(short id, short pt)
{
	short w, h;
	if (id == 1) {
		vst_font(vh, 1);
		vst_height(vh, pt == 8 ? 6 : pt == 16 ? 13 : (sys_ch >= 16 ? 13 : 6), &w, &h);
	} else {
		if (vst_font(vh, id) != id)
			return 0;
		vst_point(vh, pt, &w, &h);
	}
	if (w < 4 || h < 6)
		return 0;
	cw = w;
	ch = h;
	vst_alignment(vh, 0, 5);
	text_font_as(id, w, h);
	cur_font_id = id;
	cur_font_pt = pt;
	probe_hebrew(id);
	return 1;
}

/* back to the text font after drawing in another */
static void font_reselect(void)
{
	short keep_cw = cw, keep_ch = ch;
	set_font(cur_font_id, cur_font_pt);
	cw = keep_cw;
	ch = keep_ch;
}

/* a loaded font's name (vqt_name's, its padding cut): id's, into out
   (33 bytes); or, with out's name given and id 0, the id that has it */
static short font_lookup(short id, char *out)
{
	short i, n = 1 + (gdos_fonts > 0 ? gdos_fonts : 0);
	char nm[34];
	for (i = 1; i <= n; i++) {
		short k, fid = vqt_name(vh, i, nm);
		nm[32] = 0;
		for (k = strlen(nm); k > 0 && nm[k - 1] == ' '; k--)
			nm[k - 1] = 0;
		if (id ? fid == id : !strcmp(nm, out)) {
			if (id)
				strcpy(out, nm);
			return fid;
		}
	}
	return 0;
}

/* the chosen font, or the system font if it's gone */
static void font_apply(void)
{
	if (font_id != 1 && gdos_fonts < 0)
		gdos_fonts = vq_gdos() ? vst_load_fonts(vh, 0) : 0;
	if (font_id == 0)		/* FONT=name,points: its id now */
		font_id = font_name[0] ? font_lookup(0, font_name) : 1;
	else if (font_id != 1 && !font_name[0])	/* FONT=id,points (before 2.5) */
		font_lookup(font_id, font_name);
	if (!font_id || !set_font(font_id, font_pt)) {
		font_id = 1;
		font_pt = 0;
		set_font(1, 0);
	}
}

/* the system font at the AES's size, for the dialog's own text */
static void use_sys(void)
{
	set_font(1, sys_ch >= 16 ? 16 : 8);
	cw = sys_cw;
	ch = sys_ch;
}

/* ---- what the shared popup and About box draw with (common/ui/gemui.h;
 * st/ui.h gives them these names) ---- */

void cst_ui_fill(GRECT *r, short color)
{
	if (r->w <= 0 || r->h <= 0)
		return;
	vswr_mode(vh, 1);
	vsf_perimeter(vh, 0);
	fill(r->x, r->y, r->x + r->w - 1, r->y + r->h - 1, color);
}

void cst_ui_line_col(short x1, short y1, short x2, short y2, short color)
{
	vswr_mode(vh, 1);
	line(x1, y1, x2, y2, color);
}

void cst_ui_hline(short x1, short x2, short y)
{
	cst_ui_line_col(x1, y, x2, y, 1);
}

void cst_ui_frame(GRECT *r, short color)
{
	short p[10];
	p[0] = p[6] = p[8] = r->x;
	p[1] = p[3] = p[9] = r->y;
	p[2] = p[4] = r->x + r->w - 1;
	p[5] = p[7] = r->y + r->h - 1;
	vswr_mode(vh, 1);
	vsl_color(vh, color);
	v_pline(vh, 5, p);
}

/* bold, white on black, or light for what can't be used; at most cols
   characters; Hebrew as text() draws it */
void cst_ui_text_at(short x, short y, const char *s, long n, short cols, short flags)
{
	if (n > cols)
		n = cols;
	vswr_mode(vh, 2);
	text(x, y, s, (short)n, (flags & 1) ? 1 : (flags & 128) ? 2 : 0, (flags & 2) ? 0 : 1);
	vst_effects(vh, 0);
}

void cst_ui_clip_on(GRECT *r)
{
	short p[4];
	p[0] = r->x;
	p[1] = r->y;
	p[2] = r->x + r->w - 1;
	p[3] = r->y + r->h - 1;
	text_clip(vh, p);
}

void cst_ui_clip_off(void)
{
	text_noclip(vh);
}

/* ST RAM for a bitmap to blit: the screen can't be fed from TT RAM */
void *cst_ui_st_ram(long n)
{
	static unsigned short fallback[256];
	static void *buf;
	if (!buf) {
		void *p = Mxalloc(sizeof(fallback), 0);
		buf = (long)p > 0 ? p : fallback;
	}
	return n <= (long)sizeof(fallback) ? buf : 0;
}

/* the system font for the shared popup and About box, then the text font
   (and its cell) back */
static short sys_depth, sys_saved_id, sys_saved_pt, sys_saved_cw, sys_saved_ch;

void cst_ui_font_sys_push(void)
{
	if (sys_depth++)
		return;
	sys_saved_id = cur_font_id;
	sys_saved_pt = cur_font_pt;
	sys_saved_cw = cw;
	sys_saved_ch = ch;
	use_sys();
}

void cst_ui_font_sys_pop(void)
{
	if (!sys_depth || --sys_depth)
		return;
	set_font(sys_saved_id, sys_saved_pt);
	cw = sys_saved_cw;
	ch = sys_saved_ch;
}

/* Options > Font...: the family's Font dialog (common/ui/fontsel.c, the
   guidelines 5.3). It lists the system font and the fixed-width GDOS
   fonts, measured once and kept in CLAUDEST.FNT; OK gives take_font the
   font, which the window takes and CLAUDEST.INF keeps */
static void take_font(fontsel *fs)
{
	font_id = fs->id;
	font_pt = fs->pt;
	strlcpy_(font_name, fs->id != 1 ? fs->font : "", sizeof(font_name));
	font_apply();
	save_config();
	on_resize();		/* lay out again, wrap the text anew */
}

static void font_menu(void)
{
	static fontsel fs;
	static char fnt[160];
	inf_path(fnt, sizeof(fnt), "claudest.fnt");
	memset(&fs, 0, sizeof(fs));
	fs.app = "ClaudeST";
	fs.fnt = fnt;
	fs.id = font_id;
	fs.pt = font_pt;
	fs.gdos = gdos_fonts < 0 ? FS_UNLOADED : gdos_fonts;
	fs.apply = take_font;
	flush_dirty();
	fontsel_run(&fs);
	if (fs.gdos >= 0)
		gdos_fonts = fs.gdos;
}

/* The help: EHypView or ST-Guide (as an accessory or a program) shows
 * CLAUDEST.HYP from ClaudeST's own folder (common/ui/help.c). Without a
 * viewer, an alert says how to get one and offers the About box. */

static void help(void)
{
	if (help_key(home_dir, "claudest.hyp", 0, "Keys"))
		keys_dialog();
}

/* the About box: the AERA programs' shared one (common/ui/aboutbox.c),
 * with its status lines in the family's words (the guidelines, 1.3;
 * 27 Oct 2026): how ClaudeST is connected, then the memory. Line 2, what
 * the app holds, is left out: the chats are claude.ai's, none kept here.
 * And the trademarks it names */
static void about(void)
{
	static char conn[64], mem[64];
	ABOUT a = { "ClaudeST", APP_VERSION, "Claude.ai for the Atari ST, TT and Falcon", { conn, mem, 0 },
		    { "Unofficial client, not affiliated with Anthropic or Atari.",
		      "Claude is a trademark of Anthropic PBC.",
		      "Atari is a trademark of Atari Interactive." },
		    icon_bits, icon16_px, icon16_rgb, icon256_px, icon256_rgb };
	/* no address or port on the line. "Gateway", the family's word since
	   7 Nov 2026 (guidelines 7.3; common's ABOUT_GATEWAY says so from
	   AERA-Atari's change, which this copy of common predates) */
	about_net_line(conn, sizeof(conn), "STinG", "Gateway", online ? ABOUT_ONLINE : ABOUT_OFFLINE);
	about_mem_line(mem, sizeof(mem));
	about_show(&a);
}

static void rename_item(const char *kind, ITEM *it)
{
	char name[72];
	short n;
	strlcpy_(name, it->label, sizeof(name));
	if (!text_dialog(!strcmp(kind, "PROJECT") ? "Rename project" :
			 !strcmp(kind, "CODE") ? "Rename session" : "Rename chat",
			 "Rename", name, sizeof(name)))
		return;
	/* trim spaces; an empty or unchanged name changes nothing */
	for (n = strlen(name); n > 0 && name[n - 1] == ' '; n--)
		name[n - 1] = 0;
	if (name[0] && strcmp(name, it->label))
		tx_cmd4("RENAME", kind, it->id, name);
}

static void open_item(short i);

static short item_row_y(short i)
{
	return list_y + (i - list_top + 1) * row_h - 2;
}

/* row j's left margin, its dot alone, as draw_sidebar draws it there: the
   white, the selection's or the open chat's frame where they reach into
   it, and the dot. Nothing else of the sidebar is drawn: the dot pulses
   twice a second, and the whole sidebar drawn for it, clipped to the
   margin, was reported to flicker the list on a Falcon (28 Nov 2026) */
static void draw_dot(short j)
{
	ITEM *it = &items[j];
	short y = list_y + (j - list_top + 1) * row_h, x1 = wx + 1, x2 = sx - 1;
	short cur = cur_id[0] && !strcmp(it->id, cur_id);
	short sel = menu_target >= 0 ? j == menu_target : cur;
	short b0 = wx + 4, b1 = y - 1, b3 = y + row_h - 3;
	fill(x1, y - 2, x2, y + row_h - 3, 0);
	if (b0 <= x2) {
		if (sel)
			fill(b0, b1, x2, b3, sel_pen());
		else if (cur) {
			line(b0, b1, x2, b1, 1);
			line(b0, b3, x2, b3, 1);
			line(b0, b1, b0, b3, 1);
		}
	}
	if (it->state == 'W' && dot_pulse) {
		short ry = sys_ch >= 16 ? 2 : 1, dx = wx + (cw + 2) / 2, dy = y + row_h / 2 - 1;
		ring(dx, dy, 2, ry, 2, 100, sel ? 0 : ncolors >= 16 ? tos_pen[9] : 1, 0, 0, 0);
	}
}

/* a working row's dot as it pulses: its margin alone, left of the label */
static void redraw_dot(short i)
{
	if (i >= list_top && i < list_top + list_rows && i < nitems && !items[i].heading && sx > wx + 1) {
		dot_row = i;
		redraw(D_DOT, wx + 1, item_row_y(i), sx - 1 - wx, row_h);
	}
}

static void redraw_item_row(short i)
{
	/* up to the list's bar, not over it: a row's redraw drew the bar
	   (objc_draw) again each time */
	if (i >= list_top && i < list_top + list_rows && i < nitems)
		redraw(D_SIDEBAR, wx, item_row_y(i), lbar.r.x - wx, row_h + 1);
}

/* the list's rows moved n rows on the screen, as blit_scroll moves the
   text's; 0 when they can't be (covered, or more than the rows shown) */
static short list_blit(short n)
{
	short pxy[8], k = n < 0 ? -n : n, y0 = list_y + row_h - 2;

	if (n == 0 || k >= list_rows)
		return 0;
	if (!whole_in_view())
		return 0;
	pxy[0] = pxy[4] = wx;
	pxy[2] = pxy[6] = lbar.r.x - 1;
	pxy[1] = y0 + (n > 0 ? k * row_h : 0);
	pxy[3] = pxy[1] + (list_rows - k) * row_h - 1;
	pxy[5] = y0 + (n > 0 ? 0 : k * row_h);
	pxy[7] = pxy[5] + (list_rows - k) * row_h - 1;
	graf_mouse(M_OFF, 0);
	text_noclip(vh);
	scr_rows(vh, pxy);	/* by the CPU on TOS's own screen, else vro_cpyfm */
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
	return 1;
}

/* list_top moved from old: the rows that stay are moved, the rows that
   come in and the bar's slider drawn (the guidelines' Speed: "To scroll,
   move what stays on the screen"); the whole list where that can't be */
static void list_scrolled(short old)
{
	short n = list_top - old, k = n < 0 ? -n : n, y0 = list_y + row_h - 2;
	GRECT m;
	if (n == 0)
		return;
	lbar.top = list_top;
	if ((dirty & (D_LIST | D_SIDEBAR)) || !list_blit(n)) {
		dirty |= D_LIST;
		return;
	}
	/* the keyboard cursor's frame ends on the line below its row's: the
	   rows that come in with that line, and the line at the other end of
	   what moved, whose frame went or came */
	if (n > 0) {
		redraw(D_LIST, wx, y0 + (list_rows - k) * row_h, lbar.r.x - wx, k * row_h + 1);
		redraw(D_LIST, wx, y0, lbar.r.x - wx, 1);
	} else {
		redraw(D_LIST, wx, y0, lbar.r.x - wx, k * row_h + 1);
		redraw(D_LIST, wx, y0 + list_rows * row_h, lbar.r.x - wx, 1);
	}
	m = pb_moved(&lbar, old);
	redraw(D_LIST, m.x, m.y, m.w, m.h);
}

static short current_item(void)
{
	short i;
	for (i = 0; i < nitems; i++)
		if (cur_id[0] && !strcmp(items[i].id, cur_id))
			return i;
	return -1;
}

/* highlight (or un-highlight, i = -1) the item a menu acts on, repainting
 * only the rows that change so it shows up instantly */
static void set_menu_target(short i)
{
	short old = menu_target, cur = current_item(), rows3[3], a[3][4], n = 0, k, j;
	flush_dirty();
	menu_target = i;
	/* the rows that change, drawn in one redraw (5.8: a press shown at once) */
	rows3[0] = old;
	rows3[1] = i;
	rows3[2] = cur != old && cur != i ? cur : -1;
	for (k = 0; k < 3; k++) {
		j = rows3[k];
		if (j < list_top || j >= list_top + list_rows || j >= nitems || (k == 1 && j == old))
			continue;
		a[n][0] = wx;
		a[n][1] = item_row_y(j);
		a[n][2] = lbar.r.x - wx;
		a[n][3] = row_h + 1;
		n++;
	}
	if (n)
		redraw_areas(D_SIDEBAR, a, n);
}

/* right-click menu for a sidebar item, like the one on claude.ai */
static void context_menu(short i, short x, short y)
{
	if (items[i].heading)
		return;
	static const char *chat_menu[6];
	static const char *proj_menu[6];
	static const char *art_menu[2] = { "Open", "Save to disk..." };
	ITEM *it = &items[i];
	short r, y0, y1;

	(void)y;
	if (!strcmp(it->id, ".."))
		return;
	if (i < list_top)
		list_top = i;
	if (i >= list_top + list_rows)
		list_top = i - list_rows + 1;
	y0 = item_row_y(i);
	y1 = y0 + row_h;
	set_menu_target(i);		/* highlight the item before the menu opens */

	if (!strcmp(list_kind, "ARTIFACTS")) {
		r = menu_popup(x, y1, y0, art_menu, 2);
		set_menu_target(-1);
		if (r == 0)
			open_item(i);
		else if (r == 1) {
			strlcpy_(save_id, it->id, sizeof(save_id));
			save_kind = "ARTIFACT";
			tx_cmd("SAVE", "ARTIFACT", it->id);
		}
		return;
	}
	if (!strcmp(list_kind, "CODE")) {
		static const char *code_menu[4] = { "Open", "Rename...", "-", "Archive" };
		r = menu_popup(x, y1, y0, code_menu, 4);
		switch (r) {
		case 0: open_item(i); break;
		case 1: rename_item("CODE", it); break;
		case 3: tx_cmd("ARCHIVE", "CODE", it->id); break;
		}
		set_menu_target(-1);
		return;
	}
	if (!strcmp(list_kind, "PROJECTS")) {
		proj_menu[0] = "Open";
		proj_menu[1] = it->pinned ? "Unpin" : "Pin";
		proj_menu[2] = "Rename...";
		proj_menu[3] = "Archive";
		proj_menu[4] = "-";
		proj_menu[5] = "Delete...";
		r = menu_popup(x, y1, y0, proj_menu, 6);
		switch (r) {
		case 0: open_item(i); break;
		case 1: tx_cmd4("PIN", "PROJECT", it->id, it->pinned ? "0" : "1"); break;
		case 2: rename_item("PROJECT", it); break;
		case 3: tx_cmd("ARCHIVE", "PROJECT", it->id); break;
		case 5:
			if (alert(2, "[3][Delete this project?|This can't be undone.][Delete|Cancel]") == 1)
				tx_cmd("DELETE", "PROJECT", it->id);
			break;
		}
		set_menu_target(-1);
		return;
	}
	chat_menu[0] = "Open";
	chat_menu[1] = it->pinned ? "Unpin" : "Pin";
	chat_menu[2] = "Rename...";
	chat_menu[3] = "Move to project...";
	chat_menu[4] = "-";
	chat_menu[5] = "Delete...";
	r = menu_popup(x, y1, y0, chat_menu, 6);
	switch (r) {
	case 0: open_item(i); break;
	case 1: tx_cmd4("PIN", "CHAT", it->id, it->pinned ? "0" : "1"); break;
	case 2: rename_item("CHAT", it); break;
	case 3:
		strlcpy_(pick_chat, it->id, sizeof(pick_chat));
		pick_x = x;
		tx_cmd("PICKPROJ", it->id, 0);
		break;
	case 5:
		if (alert(2, "[3][Delete this chat?|This can't be undone.][Delete|Cancel]") == 1)
			tx_cmd("DELETE", "CHAT", it->id);
		break;
	}
	set_menu_target(-1);
}

/* Save artifact as (the family's 5.12): common's dialog (ui/filepick.c),
 * in the folder last saved to (the current one at the first save) with the
 * name the bridge suggested, the Type pop-up its extension's files or all;
 * the dialog makes the name whole and asks before replacing a file. With
 * "Use the system file selector" ticked (Settings > General), the AES's own
 * with the same name and question. Then ask the bridge for the data */
static char save_dir[FP_PATH], save_recent[FP_RECENT][FP_PATH];

static void choose_save_file(const char *name)
{
	static char file[FP_NAMEW], ext[4];
	static DL_TYPE types[2] = { { 0, ext }, { "All files", "" } };
	static char tname[14];
	static FP_SPEC spec = { "Save artifact as", "Save", "Nothing saved yet", 0, types, 2 };
	const char *dot = strrchr(name, '.');
	short ok, i;
	long fd;

	spec.title = save_kind[0] == 'F' ? "Save file as" : "Save artifact as";
	if (!save_dir[0]) {
		save_dir[0] = 'A' + (char)Dgetdrv();
		save_dir[1] = ':';
		Dgetpath(save_dir + 2, 0);
		if (save_dir[strlen(save_dir) - 1] != '\\')
			strcat(save_dir, "\\");
	}
	strlcpy_(file, name, sizeof(file));
	ext[0] = 0;
	if (dot && dot[1])
		strlcpy_(ext, dot + 1, sizeof(ext));
	for (i = 0; ext[i]; i++)
		if (ext[i] >= 'a' && ext[i] <= 'z')
			ext[i] -= 'a' - 'A';
	if (ext[0]) {
		snprintf(tname, sizeof(tname), "%s files", ext);
		types[0].name = tname;
		spec.types = types;
		spec.ntypes = 2;
	} else {
		spec.types = types + 1;
		spec.ntypes = 1;
	}
	flush_dirty();
	filepick_system = sysfsel;
	ok = (short)filepick_save(&spec, save_dir, save_recent, file, sizeof(file), save_path, sizeof(save_path),
				  poll_link);
	dirty |= D_ALL | D_WHOLE;	/* the dialog covered the window */
	if (!ok) {
		save_id[0] = 0;
		return;
	}
	fd = Fcreate(save_path, 0);
	if (fd < 0) {
		alert(1, "[3][Couldn't create that file.|Is the disk write-protected|or full?][ OK ]");
		save_id[0] = 0;
		return;
	}
	save_fd = (short)fd;
	save_bytes = 0;
	strcpy(notice, "Saving...");
	notice_until = ticks + 250;
	dirty |= D_TITLE;
	tx_cmd("FETCH", save_kind, save_id);
}

static short hexval(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return 0;
}

static void save_done(void)
{
	if (save_buf != disk_buf)
		big_free(save_buf);
	save_buf = 0;
	Fclose(save_fd);
	save_fd = -1;
}

/* what is gathered to the file: 0 when the write failed */
static short save_flush(void)
{
	if (save_len && Fwrite(save_fd, save_len, save_buf) != save_len) {
		save_done();
		Fdelete(save_path);
		save_id[0] = 0;
		alert(1, "[3][Writing the file failed.|The disk may be full.][ OK ]");
		return 0;
	}
	save_len = 0;
	return 1;
}

static void save_chunk(const char *hex, long size)
{
	if (!save_buf) {
		/* the whole file when it fits (an older bridge doesn't say how
		   big it is: up to 1 MB), else a buffer at a time */
		int tt;
		save_buf = big_alloc(size > 0 ? size : 1L << 20, &save_cap, &tt);
		if (!save_buf) {
			save_buf = disk_buf;
			save_cap = DISK_BUF;
		}
		save_len = 0;
	}
	while (hex[0] && hex[1]) {
		if (save_len == save_cap && !save_flush())
			return;
		save_buf[save_len++] = (char)(hexval(hex[0]) << 4 | hexval(hex[1]));
		save_bytes++;
		hex += 2;
	}
}

static void finish_save(void)
{
	if (save_fd < 0)
		return;
	if (save_buf && !save_flush())
		return;
	save_done();
	save_id[0] = 0;
	notice[0] = 0;
	dirty |= D_TITLE;
	flush_dirty();
	alert(1, "[1][Saved %s|%lu bytes][ OK ]", save_path, (unsigned long)save_bytes);
}

/* The model menu: the models, then the effort levels for this model.
 * The current ones are ticked. Opened from the chip, F9 or Options. */
static void model_menu(void)
{
	static char lab[NMODEL + NEFFORT + 1][24];
	const char *lp[NMODEL + NEFFORT + 1];
	short i, n = 0, r, sel = 0;
	if (!nmodel) {
		alert(1, "[1][The Gateway hasn't sent|the list of models yet.][ OK ]");
		return;
	}
	for (i = 0; i < nmodel; i++, n++) {
		short on = !strcmp(mod_id[i], cur_model);
		if (on)
			sel = n;
		strcpy(lab[n], on ? "\x08" : "");	/* ticked in popup_m's margin */
		strlcpy_(lab[n] + on, mod_lab[i], 20);
	}
	if (neffort) {
		strcpy(lab[n++], "-");
		for (i = 0; i < neffort; i++, n++) {
			strcpy(lab[n], strcmp(eff_id[i], cur_effort) ? "" : "\x08");
			strcat(lab[n], "Effort: ");
			strlcpy_(lab[n] + strlen(lab[n]), eff_lab[i], 13);
		}
	}
	for (i = 0; i < n; i++)
		lp[i] = lab[i];
	flush_dirty();
	/* over the chip, the current model over it (D27); with no chip
	   (a narrow window), under the title */
	text_noclip(vh);
	r = popup_done(chip_x0 ? popup_over(chip_x0, chip_y, lp, n, sel)
			       : popup_m(px + pw / 2, wy + title_h + 1, lp, n));
	if (r < 0)
		return;
	if (r < nmodel)
		strlcpy_(pref_model, mod_id[r], sizeof(pref_model));
	else {
		strlcpy_(pref_model, cur_model, sizeof(pref_model));
		strlcpy_(pref_effort, eff_id[r - nmodel - 1], sizeof(pref_effort));
	}
	if (r < nmodel)
		strlcpy_(pref_effort, cur_effort, sizeof(pref_effort));
	pref_sent = 1;
	tx_cmd("CHOOSE", pref_model, pref_effort);
	save_config();
}

/* "New project...": name it in a dialog; the bridge creates the project
 * and moves the chat into it */
static void new_project_for(const char *chat_id)
{
	char name[72];
	short n;
	name[0] = 0;
	if (!text_dialog("New project", "Create", name, sizeof(name)))
		return;
	for (n = strlen(name); n > 0 && name[n - 1] == ' '; n--)
		name[n - 1] = 0;
	if (name[0])
		tx_cmd("NEWPROJ", chat_id, name);
}

static void show_picker(void)
{
	/* "New project..." first, a line, then the existing projects */
	const char *lab[PICKMAX + 3];
	short i, r, t, y0, n = 0;
	char chat[40];
	if (!pick_chat[0])
		return;
	lab[n++] = "New project...";
	if (npick)
		lab[n++] = "-";
	for (i = 0; i < npick; i++)
		lab[n++] = pick_label[i];
	/* highlight the chat being moved again while choosing its project */
	for (t = 0; t < nitems && strcmp(items[t].id, pick_chat); t++)
		;
	if (t < nitems && t >= list_top && t < list_top + list_rows) {
		set_menu_target(t);
		y0 = item_row_y(t);
		r = menu_popup(pick_x, y0 + row_h, y0, lab, n);
	} else {
		flush_dirty();
		r = menu_popup(pick_x, list_y + row_h, -1, lab, n);
	}
	strlcpy_(chat, pick_chat, sizeof(chat));
	pick_chat[0] = 0;
	if (r == 0) {
		/* keep the chat highlighted while its new project is named */
		new_project_for(chat);
	} else if (r >= 2) {
		tx_cmd("MOVE", chat, pick_id[r - 2]);
	}
	set_menu_target(-1);
}

static short list_hit(short mx, short my)
{
	short r;
	if (mx < wx || mx >= lbar.r.x || my < list_y + row_h || my >= status_y - 2)
		return -1;
	r = (my - list_y - row_h) / row_h;
	if (r >= list_rows || list_top + r >= nitems || items[list_top + r].heading)
		return -1;		/* headings can't be clicked */
	return list_top + r;
}

/* ------------------------------------------------------------------ */
/* tooltips: the full text of a cut-off list item or title, shown when  */
/* the mouse rests on it                                               */
/* ------------------------------------------------------------------ */

static short tip_on, tip_x, tip_y, tip_w, tip_h;
static short tip_mx = -1, tip_my = -1, tip_done;
static u32 tip_still;			/* tos_ms when the pointer came to rest */

/* the cut-off text under (mx, my), or 0 */
static const char *tip_text(short mx, short my, short *ty)
{
	short maxc = (lbar.r.x - 2 - (wx + cw)) / cw, i;
	if (mx < lbar.r.x) {
		i = list_hit(mx, my);
		if (i >= 0) {
			*ty = list_y + (i - list_top + 1) * row_h;
			return (short)strlen(items[i].label) > maxc - (items[i].pinned ? 1 : 0)
				? items[i].label : 0;
		}
		if (my >= list_y && my < list_y + row_h) {
			*ty = list_y;
			return (short)strlen(list_title) > maxc ? list_title : 0;
		}
		return 0;
	}
	if (my >= wy && my < wy + title_h && mx >= px && mx < title_xr && title_cut) {
		*ty = wy;
		return chat_title;
	}
	return 0;
}

/* the screen under the tip, kept as it showed and put back as it was:
   one copy, where drawing the window under it again took an 8 MHz ST
   some 300 ms, and the AES's redraw after form_dial as much again (a list
   row pressed with a tip up, 5.8's 50 ms) */
static void *tip_mem;
static MFDB tip_under;

static void tip_copy(short back)
{
	short p[8];
	MFDB scr;
	memset(&scr, 0, sizeof(scr));
	p[0] = back ? 0 : tip_x;
	p[1] = back ? 0 : tip_y;
	p[2] = p[0] + tip_w + 2;
	p[3] = p[1] + tip_h + 2;
	p[4] = back ? tip_x : 0;
	p[5] = back ? tip_y : 0;
	p[6] = p[4] + tip_w + 2;
	p[7] = p[5] + tip_h + 2;
	vro_cpyfm(vh, 3, p, back ? &tip_under : &scr, back ? &scr : &tip_under);
}

/* is any of x, y, w, h under the tip? */
static short tip_covers(short x, short y, short w, short h)
{
	return tip_on && x < tip_x + tip_w + 3 && x + w > tip_x && y < tip_y + tip_h + 3 && y + h > tip_y;
}

static void hide_tip(void)
{
	short saved;
	if (!tip_on)
		return;
	tip_on = 0;
	if (tip_mem) {
		wind_update(BEG_UPDATE);
		graf_mouse(M_OFF, 0);
		tip_copy(1);
		graf_mouse(M_ON, 0);
		wind_update(END_UPDATE);
		free(tip_mem);
		tip_mem = 0;
		return;
	}
	saved = text_dirty_row;
	text_dirty_row = 0;
	redraw(D_ALL, tip_x, tip_y, tip_w + 3, tip_h + 3);
	text_dirty_row = saved;
	form_dial(FMD_FINISH, tip_x, tip_y, tip_w + 3, tip_h + 3);
}

static void show_tip(short mx, const char *t, short ty)
{
	short n = strlen(t), maxn = scr_w / cw - 4, clipr[4], top, wtop, d;
	wind_get(0, WF_TOP, &wtop, &d, &d, &d);
	if (wtop != win)
		return;		/* a desk accessory is in front */
	if (n > maxn)
		n = maxn;
	tip_w = (n + 1) * cw;
	tip_h = ch + 4;
	tip_x = mx - cw;
	if (tip_x + tip_w + 3 > scr_w)
		tip_x = scr_w - tip_w - 3;
	if (tip_x < 0)
		tip_x = 0;
	tip_y = ty + row_h;		/* just below the text, or above it */
	if (ty == wy)
		tip_y = wy + title_h + 2;
	if (tip_y + tip_h + 3 > scr_h)
		tip_y = ty - tip_h - 3;
	top = tip_y;
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	clipr[0] = 0;
	clipr[1] = 0;
	clipr[2] = scr_w - 1;
	clipr[3] = scr_h - 1;
	text_clip(vh, clipr);
	{
		/* what the tip covers, to put back (hide_tip); without the
		   memory, the window drawn again as before */
		short w16 = (tip_w + 3 + 15) & ~15;
		tip_y = top;
		tip_under.fd_w = w16;
		tip_under.fd_h = tip_h + 3;
		tip_under.fd_wdwidth = w16 / 16;
		tip_under.fd_stand = 0;
		tip_under.fd_nplanes = planes;
		tip_under.fd_r1 = tip_under.fd_r2 = tip_under.fd_r3 = 0;
		tip_mem = malloc((long)w16 / 8 * planes * (tip_h + 3));
		tip_under.fd_addr = tip_mem;
		if (tip_mem)
			tip_copy(0);
		else	/* hide_tip's FMD_FINISH follows only this way (see
			   own_open) */
			form_dial(FMD_START, tip_x, top, tip_w + 3, tip_h + 3);
	}
	vswr_mode(vh, 1);
	fill(tip_x + 2, top + 2, tip_x + tip_w + 1, top + tip_h + 1, 1);	/* shadow */
	fill(tip_x, top, tip_x + tip_w - 1, top + tip_h - 1, 0);
	line(tip_x, top, tip_x + tip_w - 1, top, 1);
	line(tip_x + tip_w - 1, top, tip_x + tip_w - 1, top + tip_h - 1, 1);
	line(tip_x + tip_w - 1, top + tip_h - 1, tip_x, top + tip_h - 1, 1);
	line(tip_x, top + tip_h - 1, tip_x, top, 1);
	text_bidi(tip_x + cw / 2, top + 2, t, n, 0, 1, 0);
	text_noclip(vh);
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
	tip_on = 1;
}

/* called every turn of the main loop: show a tip after the family's
   TIP_DELAY at rest (common tooltip.h, D18: 700 ms, timed by the clock,
   not by turns of the loop). The box is ClaudeST's own: what it covers is
   kept and put back, where common's has the window drawn again (300 ms
   on an ST: a row pressed with a tip up, 5.8) */
static void tip_poll(short events)
{
	short mx, my, mb, ks, ty;
	const char *t;
	if (win_icon)
		return;
	graf_mkstate(&mx, &my, &mb, &ks);
	if (mx != tip_mx || my != tip_my || (events & (MU_KEYBD | MU_BUTTON)) || mb) {
		hide_tip();
		tip_mx = mx;
		tip_my = my;
		tip_still = tos_ms();
		tip_done = 0;
		return;
	}
	if (tip_on || tip_done || tos_ms() - tip_still < TIP_DELAY)
		return;
	tip_done = 1;			/* once per resting place */
	t = tip_text(mx, my, &ty);
	if (t) {
		/* BubbleGEM's first, when it runs (D18): a Hebrew title in the
		   order it is seen, as ClaudeST's own box draws it (text_bidi) */
		static char vis[BIDI_MAX + 1];
		short n = strlen(t);
		const char *b = t;
		if (bidi_has_rtl(t, n)) {
			if (n > BIDI_MAX)
				n = BIDI_MAX;
			bidi_visual(t, n, bidi_is_rtl(t, n), vis);
			vis[n] = 0;
			b = vis;
		}
		if (!tip_bubble(b, mx, my))
			show_tip(mx, t, ty);
	}
}

/* the file of the chat on the text pane's row at MY, else -1 */
static short file_hit(short mx, short my)
{
	short li, i;
	long p;
	if (!ncfile || mx < tx || mx >= tx + tw || my < ty || my >= ty + rows * ch)
		return -1;
	li = top_line + (my - ty) / ch;
	if (li >= nlines || (lines[li].kind & L_TYPE) != L_GREY)
		return -1;
	for (p = lines[li].off; p > 0 && tb[p - 1] != MK_GREY && tb[p - 1] != '\n'; p--)
		;
	for (i = 0; i < ncfile; i++)
		if (cfile[i].off == p - 1)
			return i;
	return -1;
}

/* save a file of the chat: the bridge suggests a name (F), then the Save
   dialog, as for an artifact */
static void save_file(short i)
{
	if (save_fd >= 0) {
		alert(1, "[1][A file is being saved:|save this one when it's done.][ OK ]");
		return;
	}
	strlcpy_(save_id, cfile[i].id, sizeof(save_id));
	save_kind = "FILE";
	tx_cmd("SAVE", "FILE", cfile[i].id);
}

static void handle_rclick(short mx, short my)
{
	short i = list_hit(mx, my);
	if (i >= 0) {
		context_menu(i, mx, my);
		return;
	}
	i = file_hit(mx, my);
	if (i >= 0) {
		static const char *file_menu[1] = { "Save to disk..." };
		if (menu_popup(mx, my, my, file_menu, 1) == 0)
			save_file(i);
	}
}

/* ------------------------------------------------------------------ */
/* the draggable divider between sidebar and conversation              */
/* ------------------------------------------------------------------ */

static short divider_x(void)
{
	return wx + sb_w;
}

static void set_divider_watch(void)
{
	if (sb_hidden)		/* no divider: a box no pointer reaches */
		evnt_set_m1(0, -8, -8, 1, 1);
	else
		evnt_set_m1(over_divider, divider_x() - 2, wy, 5, wh);
}

/* the window's visible rectangles while the divider is dragged, as
   x1 y1 x2 y2, read again at each step of the drag (under the screen
   update lock: an AES may still let another program top its window over
   ClaudeST's meanwhile) */
#define DRAG_RECTS 32
static short drag_r[DRAG_RECTS][4], drag_nr;

static void drag_rects(void)
{
	short r[4];

	drag_nr = 0;
	wind_get(win, WF_FIRSTXYWH, &r[0], &r[1], &r[2], &r[3]);
	while (r[2] > 0 && r[3] > 0 && drag_nr < DRAG_RECTS) {
		short x1 = r[0] > wx ? r[0] : wx, y1 = r[1] > wy ? r[1] : wy;
		short x2 = r[0] + r[2] < wx + ww ? r[0] + r[2] : wx + ww;
		short y2 = r[1] + r[3] < wy + wh ? r[1] + r[3] : wy + wh;
		if (x1 < 0)
			x1 = 0;
		if (y1 < 0)
			y1 = 0;
		if (x2 > scr_w)
			x2 = scr_w;
		if (y2 > scr_h)
			y2 = scr_h;
		if (x2 > x1 && y2 > y1) {
			drag_r[drag_nr][0] = x1;
			drag_r[drag_nr][1] = y1;
			drag_r[drag_nr][2] = x2 - 1;
			drag_r[drag_nr][3] = y2 - 1;
			drag_nr++;
		}
		wind_get(win, WF_NEXTXYWH, &r[0], &r[1], &r[2], &r[3]);
	}
}

/* the divider's two columns turned over (common scr_xor: by the CPU on
   TOS's own screen, else the VDI's XOR fill, the same pixels as the two
   XOR lines before), in each of the window's visible rectangles only:
   under a multitasking AES another program's window can lie over part
   of ClaudeST's (the AERA Orchestrator's audit, 13 Dec 2026) */
static void xor_divider(short x)
{
	short i, p[4];

	for (i = 0; i < drag_nr; i++) {
		p[0] = x > drag_r[i][0] ? x : drag_r[i][0];
		p[1] = drag_r[i][1];
		p[2] = x + 1 < drag_r[i][2] ? x + 1 : drag_r[i][2];
		p[3] = drag_r[i][3];
		if (p[0] <= p[2])
			scr_xor(vh, p);
	}
}

static void on_resize(void);

static void drag_divider(void)
{
	short mx, my, mb, ks, x, last = -1, m[8], clipr[4];
	short minx = wx + 14 * cw, maxx = wx + ww - 34 * cw;
	AEVENT e;

	wind_update(BEG_UPDATE);
	wind_update(3);
	graf_mouse(FLAT_HAND, 0);
	clipr[0] = wx;
	clipr[1] = wy;
	clipr[2] = wx + ww - 1;
	clipr[3] = wy + wh - 1;
	text_clip(vh, clipr);
	vswr_mode(vh, 3);		/* XOR */
	vsl_color(vh, 1);
	do {
		graf_mkstate(&mx, &my, &mb, &ks);
		x = mx < minx ? minx : mx > maxx ? maxx : mx;
		if (x != last) {
			graf_mouse(M_OFF, 0);
			drag_rects();
			if (last >= 0)
				xor_divider(last);
			xor_divider(x);
			graf_mouse(M_ON, 0);
			last = x;
		}
		evnt_multi_(MU_TIMER, 0, 0, 0, 10, m, &e);
	} while (mb & 1);
	graf_mouse(M_OFF, 0);
	drag_rects();
	xor_divider(last);
	graf_mouse(M_ON, 0);
	vswr_mode(vh, 2);
	text_noclip(vh);
	wind_update(2);
	wind_update(END_UPDATE);
	if (last - wx != sb_w) {
		sb_user = last - wx;
		on_resize();
		save_config();
	}
	over_divider = 0;
	graf_mouse(ARROW, 0);
	set_divider_watch();
}

/* the list bar's scrolling (pb_click): the rows and the bar drawn now */
static int list_bar_scroll(long n)
{
	short old = list_top;
	scroll_list((short)n);	/* lbar.top too, drawn or not */
	if (list_top == old)
		return 0;
	flush_dirty();
	return 1;
}

static int list_bar_goto(long t)
{
	return list_bar_scroll(t - list_top);
}

static void handle_msg(short *msg);

/* a list's press (the guidelines' 5.8, 1 Nov 2026): the row is
   shown selected on the press, and what it does waits for the release.
   common's press_track waits for it, the link served and messages handled
   meanwhile; 1 if it came up over x1..x2, y1..y2 (moved while held is a
   drag, which ClaudeST's rows don't take: nothing) */
static short press_old = -1;	/* the list row chosen before a press, still drawn so */

/* press_track's turns: the row chosen before the press drawn unchosen in
   the first (5.8, guidelines 1bad614: an 8 MHz ST draws the pressed row in
   the press's own turn, some 48 ms, and the old one in the next), then the
   link served */
static void press_idle(void)
{
	if (press_old >= 0) {
		short o = press_old;
		press_old = -1;
		redraw_item_row(o);
	}
	poll_link();
}

static short released_in(short mx, short my, short x1, short y1, short x2, short y2)
{
	GRECT r;
	short dx, dy, in;
	r.x = x1;
	r.y = y1;
	r.w = x2 - x1 + 1;
	r.h = y2 - y1 + 1;
	in = press_track(&r, mx, my, press_idle, handle_msg, &dx, &dy) == PRESS_IN;
	press_idle();		/* let go at once: the old row before the action */
	return in;
}

static void handle_click(short mx, short my)
{
	short i;
	if (mx < wx || my < wy || mx >= wx + ww || my >= wy + wh)
		return;
	if (pb_part(list_bar(), mx, my) != PB_NONE) {
		pb_click(&lbar, mx, my, list_bar_scroll, list_bar_goto);
		return;
	}
	if (!sb_hidden && mx >= divider_x() - 2 && mx <= divider_x() + 2) {
		drag_divider();
		return;
	}
	if (chip_x0 && mx >= chip_x0 && mx <= chip_x1 && my < wy + title_h) {
		model_menu();
		return;
	}
	if (mx < wx + sb_w && my >= status_y) {	/* the status line: Account */
		do_account();
		return;
	}
	if (mx < wx + sb_w) {
		for (i = 0; i < NNAV; i++) {
			short y = nav_y + i * row_h;
			if (my >= y && my < y + row_h) {
				nav_pressed = i;
				dirty |= D_SIDEBAR;
				flush_dirty();		/* shown pressed at once */
				if (!released_in(mx, my, wx, y, wx + sb_w - 1, y + row_h - 1))
					return;		/* let go elsewhere: nothing */
				switch (i) {
				case 0: do_new_chat(); break;
				case 1: do_search(); break;
				case 2: do_list("CHATS"); break;
				case 3: do_list("CODE"); break;
				case 4: do_list("PROJECTS"); break;
				case 5: do_list("ARTIFACTS"); break;
				}
				return;
			}
		}
		if (my >= list_y + row_h && my < status_y - 2) {
			i = list_top + (my - list_y - row_h) / row_h;
			if (i < nitems && (my - list_y - row_h) / row_h < list_rows && !items[i].heading) {
				short y = list_y + row_h + (i - list_top) * row_h;	/* as the press found it */
				short cur = current_item();
				/* selected at once, on the press: this row in this turn,
				   the one chosen before it in the next (press_idle) */
				flush_dirty();
				menu_target = i;
				redraw_item_row(i);
				press_old = cur != i ? cur : -1;
				if (released_in(mx, my, wx, y, lbar.r.x - 1, y + row_h - 1))
					open_item(i);	/* on the release over it */
				set_menu_target(-1);
			}
		}
		return;
	}
	i = file_hit(mx, my);
	if (i >= 0) {		/* a file of the chat: saved, as a click on claude.ai's file card */
		save_file(i);
		return;
	}
	if (my >= ty && my < ty + th) {
		/* click in upper/lower half of the text pages it */
		scroll_text(my < ty + th / 2 ? -(rows - 1) : rows - 1);
	}
}

/* the Hebrew keyboard switched (common's set_hebrew_kbd calls it): the
   typing field's badge. It always starts off and isn't kept in the INF:
   F10 only (guideline 5.3, 8 Nov 2026); an old HEBREW= line is
   ignored and goes at the next save. */
static void hebrew_changed(void)
{
	dirty |= D_INPUT;
}

static void toggle_hebrew(void)
{
	set_hebrew_kbd(!hebrew_kbd);
}

/* ST RAM for common's bitmaps (gemui.h: the Hebrew badge), taken once */
void *st_ram(long n)
{
	static void *p;
	if (n > 1024)
		return 0;
	if (!p) {
		p = (void *)Mxalloc(1024, 0);
		if ((long)p == -32 || (long)p <= 0)
			p = (void *)Malloc(1024);
		if ((long)p <= 0)
			p = 0;
	}
	return p;
}

static void move_cursor(short d)
{
	short start, was = lcur, top = list_top;
	if (nitems == 0)
		return;
	lcur = lcur < 0 ? (d > 0 ? list_top : list_top + list_rows - 1) : lcur + d;
	if (lcur >= nitems)
		lcur = nitems - 1;
	if (lcur < 0)
		lcur = 0;
	/* step over date headings; at either end, turn back */
	start = lcur;
	while (lcur >= 0 && lcur < nitems && items[lcur].heading)
		lcur += d > 0 ? 1 : -1;
	if (lcur < 0 || lcur >= nitems) {
		for (lcur = start; lcur >= 0 && lcur < nitems && items[lcur].heading; )
			lcur += d > 0 ? -1 : 1;
		if (lcur < 0 || lcur >= nitems) {
			lcur = -1;		/* nothing but headings */
			return;
		}
	}
	if (lcur < list_top)
		list_top = lcur;
	if (lcur >= list_top + list_rows)
		list_top = lcur - list_rows + 1;
	list_scrolled(top);	/* the list moved, or marked to be drawn */
	if (dirty & D_LIST)
		return;
	/* the rows the cursor left and came to; moved, it came to a row
	   that came in, drawn already */
	redraw_item_row(was);
	if (list_top == top)
		redraw_item_row(lcur);
}

/* Options > Settings... (^,): the family's dialog (common/ui/settings.c;
 * the guidelines, 6.1): the list of pages at the left, Cancel and OK at
 * the bottom right, the keyboard's reach (D25). Pages in the family's
 * order: General ("Use the system file selector", 5.12), Gateway (its
 * address and port, 7.3's words; "Secure" until 2 Dec 2026); it opens on
 * Gateway, the page the guide's set-up step names. No headings, no
 * explanations, no Advanced: the log is Options' alone (the family's
 * change of 3 Dec 2026; what each setting does is in the help's Settings
 * chapter). (Look, with "Hebrew in fonts", went in 2.11: 17 Nov 2026) */
static char sd_addr[16], sd_port[6];
static short sd_sysfsel;
static short sd_addr_obj, sd_port_obj;

static void sd_gateway(SETTINGS *s, short x, short y, void *user)
{
	(void)y; (void)user;
	set_text(s, x, set_y(s, 0), "Through the Gateway:");
	set_text(s, x + 3, set_y(s, 1), "Address");
	sd_addr_obj = set_field(s, x + 12, set_y(s, 1), sd_addr, 15, 'X');
	set_text(s, x + 3, set_y(s, 2), "Port");
	sd_port_obj = set_field(s, x + 12, set_y(s, 2), sd_port, 5, '9');
}

static void sd_general(SETTINGS *s, short x, short y, void *user)
{
	(void)y; (void)user;
	set_tick(s, x, set_y(s, 0), "Use the system file selector", &sd_sysfsel);
}

/* OK: an address that reads as one and a port from 1 to 65535, or the
   page again with an alert that says what to type (D30) */
static int sd_check(SETTINGS *s, void *user)
{
	u32 ip;
	long port = 0;
	const char *q = sd_port;
	(void)user;
	if (!parse_ip(sd_addr, &ip, 0) || !ip) {
		alert(1, "[1][Please type the Gateway's|IP address, for example|192.168.1.50.][ OK ]");
		set_show(s, 0);
		set_focus(s, sd_addr_obj);
		return 0;
	}
	while (*q >= '0' && *q <= '9' && port < 100000L)
		port = port * 10 + (*q++ - '0');
	if (*q || port < 1 || port > 65535L) {
		alert(1, "[1][The port is a number|from 1 to 65535: 2323|unless you changed it|on the Gateway.][ OK ]");
		set_show(s, 0);
		set_focus(s, sd_port_obj);
		return 0;
	}
	return 1;
}

static void settings_uncovered(short x, short y, short w, short h)
{
	redraw(D_ALL, x, y, w, h);
}

static void settings_open(void)
{
	static const SET_PAGE pages[] = {
		{ "General", sd_general }, { "Gateway", sd_gateway }
	};
	SET_DEF d;
	short ok;

	sd_addr[0] = 0;
	if (tcp_ip)
		ip_to_str(tcp_ip, sd_addr);
	*put_num(sd_port, tcp_port) = 0;
	sd_sysfsel = sysfsel;
	memset(&d, 0, sizeof(d));
	d.title = "Settings";
	d.pages = pages;
	d.npages = 2;
	/* the Gateway page's three rows from row 2 (with their gaps), a row of
	   air above Cancel and OK (the guidelines, 3 Dec 2026: settings_crowded
	   0, the speed rig's check) */
	d.height = 9;
	d.first = 1;		/* Gateway */
	d.check = sd_check;
	settings_uncover = settings_uncovered;
	ok = settings_dialog(&d);
#ifdef AES_PROFILE
	{
		char b[24];
		snprintf(b, sizeof(b), "SETCROWDED %d\n", settings_crowded);
		nf_debug(b);
	}
#endif
	if (!ok)
		return;
	{
		u32 ip = 0;
		u16 port = 0;
		const char *q = sd_port;
		short changed;
		parse_ip(sd_addr, &ip, 0);
		while (*q >= '0' && *q <= '9')
			port = port * 10 + (*q++ - '0');
		changed = ip != tcp_ip || port != tcp_port;
		tcp_ip = ip;
		tcp_port = port;
		sysfsel = sd_sysfsel;
		if (changed)
			use_address();	/* connects again, saves */
		else
			save_config();
	}
}

static void do_list(const char *kind);
static void set_sidebar(short hide);

/* Esc in the window (the guidelines, 3.5; a tester, 27 Oct 2026):
   the reply, several lines, is never emptied by it (Shift+Delete does
   that); a search, a field of one line, is, and Esc does nothing else
   there. It lets go of the item picked in the sidebar */
static void esc_key(void)
{
	if (lcur >= 0) {
		lcur = -1;
		dirty |= D_LIST;
	}
	if (search_mode && inlen) {
		inlen = in_cur = in_start = 0;
		dirty |= D_INPUT;
	}
}

static void handle_key(short kstate, short kr)
{
	u8 ascii = kr & 0xff;
	u8 scan = (kr >> 8) & 0xff;
	short shift = key_shift(kstate, kr);	/* also typed while busy (gem.h) */

	if (crash_test(scan))		/* test builds only: F1-F4 crash on purpose */
		return;
	switch (scan) {
	case 0x48: scroll_text(shift ? -(rows - 1) : -1); return;	/* up */
	case 0x50: scroll_text(shift ? rows - 1 : 1); return;		/* down */
	case 0x47: scroll_text(shift ? 32000 : -32000); return;		/* Clr/Home */
	case 0x62: help(); return;					/* Help */
	case 0x61: return;	/* Undo: undoes nothing yet (3.2: as ^Z, not Esc) */
	case 0x52:						/* Insert: item menu */
		if (sb_hidden)
			return;
		{
			/* under the selected row, at its left; with nothing
			   selected in view, the list's first item, at the
			   pane's top left (10 Nov 2026: D17) */
			short i = lcur;
			if (i < 0 && cur_id[0])	/* the chat open, if listed */
				for (i = 0; i < nitems && (items[i].heading || strcmp(items[i].id, cur_id)); i++)
					;
			if (i < list_top || i >= nitems || i >= list_top + list_rows)
				for (i = list_top; i < nitems && i < list_top + list_rows && items[i].heading; i++)
					;
			if (i >= list_top && i < nitems && i < list_top + list_rows)
				context_menu(i, wx + 4, 0);	/* opens under the row */
		}
		return;
	case 0x0f: move_cursor(shift ? -1 : 1); return;			/* Tab */
	case 0x3b: do_new_chat(); return;				/* F1 */
	case 0x3c: set_sidebar(0); do_list("CHATS"); return;		/* F2 */
	case 0x3d: set_sidebar(0); do_list("PROJECTS"); return;		/* F3 */
	case 0x3e: set_sidebar(0); do_list("ARTIFACTS"); return;	/* F4 */
	case 0x3f: set_sidebar(0); do_search(); return;			/* F5 */
	case 0x40: set_sidebar(0); do_list("CODE"); return;		/* F6 */
	case 0x42: do_account(); return;				/* F8 */
	case 0x43: model_menu(); return;				/* F9 */
	case 0x44: toggle_hebrew(); return;				/* F10 */
	}
	if (key_ctrl(kstate, kr) && scan == 0x33) {	/* ^, (0x0c, kstate 0 if typed while busy) */
		settings_open();
		return;
	}
	if (scan == 0x53 && shift) {		/* Shift+Delete clears the reply line */
		inlen = in_cur = in_start = 0;
		dirty |= D_INPUT;
		return;
	}
	if (ascii == 0x08 && !inlen && held_n && !search_mode) {
		held_n--;		/* one waiting for the reply's end: never sent */
		if (!held_n)
			held_send = 0;
		dirty |= D_INPUT;
		return;
	}
	if (ascii == 0x08 && !inlen && natt && !search_mode) {
		/* Backspace on an empty line: the last attached file goes; the
		   bridge says so with an a line, which takes it off the list */
		tx_cmd("DETACH", att_name[natt - 1], 0);
		return;
	}
	if (clip_key(kr)) {
		reply_clip(clip_key(kr));
		return;
	}
	switch (ascii) {
	case 0x0e: do_new_chat(); return;	/* ^N */
	case 0x06: set_sidebar(0); do_search(); return;	/* ^F */
	case 0x13: set_sidebar(!sb_hidden); return;	/* Shift+^S (^S alone: the Shift lost while busy) */
	case 0x0f: choose_attach(); return;	/* ^O */
	case 0x12: reconnect(); return;		/* ^R */
	case 0x11: quit = 1; return;		/* ^Q */
	case 0x15: quit = 1; return;		/* ^U: closes the one window (3.2) */
	case 0x17: return;			/* ^W: the next window; there is one */
	case 0x0d:				/* Return / Enter */
		if (inlen == 0 && !search_mode && lcur >= 0 && lcur < nitems) {
			short i = lcur;
			lcur = -1;
			dirty |= D_LIST;
			open_item(i);
		} else {
			submit();
		}
		return;
	case 0x1b:				/* Esc */
		esc_key();
		return;
	}
	/* editing keys and typing (key_char handles the Hebrew layout) */
	if (edit_key(input, &inlen, &in_cur, INMAX, kstate, kr))
		dirty |= D_INPUT;
}

/* ------------------------------------------------------------------ */
/* window management                                                   */
/* ------------------------------------------------------------------ */

#define WKIND (NAME | CLOSER | FULLER | MOVER | SIZER | UPARROW | DNARROW | VSLIDE)

/* the chat list hidden or shown (Shift+^S; a list asked for shows it): the
   chat takes the window's width, the text wrapped anew, as a resize does;
   the menu item says what it will do next */
static void set_sidebar(short hide)
{
	short o = mbar_object(&mb, C_SIDEBAR);
	if (hide == sb_hidden)
		return;
	sb_hidden = hide;
	if (o >= 0) {
		char *t = strstr((char *)mb.tree[o].ob_spec, hide ? "Hide" : "Show");
		if (t)
			memcpy(t, hide ? "Show" : "Hide", 4);
	}
	if (tip_on)
		hide_tip();
	over_divider = 0;
	graf_mouse(ARROW, 0);
	on_resize();
}

static void on_resize(void)
{
	short at_end;
	if (win_icon)		/* laid out when it comes back */
		return;
	wind_get(win, WF_WORKXYWH, &wx, &wy, &ww, &wh);
	at_end = at_bottom();
	layout();
	rewrap_all();
	if (at_end)
		top_line = nlines - rows;
	clamp_top();
	last_slider_pos = last_slider_size = -1;
	update_slider();
	set_divider_watch();
	dirty |= D_ALL | D_WHOLE;
}

/* the window's work area on a multiple of 8 across (the guidelines'
   Speed: text on the 8-pixel grid; common's wind_x8), narrower by what it
   moved where it would reach past the desk's right edge */
static void x8_box(short *x, short y, short *w, short h)
{
	short x8 = wind_x8(icon_kind(WKIND), *x, y, *w, h);
	if (x8 + *w > desk_x + desk_w)
		*w = desk_x + desk_w - x8;
	*x = x8;
}

static void set_curr(short x, short y, short w, short h)
{
	short minw = 48 * cw, minh = 14 * ch;
	if (w < minw)
		w = minw;
	if (h < minh)
		h = minh;
	x8_box(&x, y, &w, h);
	wind_set(win, WF_CURRXYWH, x, y, w, h);
	on_resize();
}

/* VA_START (common/ui/av.c), from the desktop or another program, and
   files dropped on the window: attached to the next message, as on
   claude.ai */
/* ---- the clipboard (common/ui/clip.c) ---- */

static void say_notice(const char *s)
{
	strlcpy_(notice, s, sizeof(notice));
	notice_until = ticks + 125;
	dirty |= D_TITLE;
}

/* text into a field at the cursor: a reply is one line, so line breaks
   and tabs become spaces and control characters stay out; 0 when not
   all of it fitted */
static int field_paste(char *buf, short *len, short *cur, short max, const char *t)
{
	for (; *t; t++) {
		u8 c = (u8)*t;
		if (c == '\n' || c == '\t')
			c = ' ';
		if (c < 32 || (c == ' ' && *cur > 0 && buf[*cur - 1] == ' '))
			continue;
		if (*len >= max)
			return 0;
		memmove(buf + *cur + 1, buf + *cur, *len - *cur);
		buf[(*cur)++] = (char)c;
		(*len)++;
	}
	return 1;
}

/* ^C ^X ^V on a field with nothing selected: all of it */
static short field_clip(int what, char *buf, short *len, short *cur, short max)
{
	char t[INMAX + 1];
	if (what == CLIP_PASTE) {
		clip_get(t, sizeof(t));
		if (!field_paste(buf, len, cur, max, t))
			say_notice("Only the start fits");
		return 1;
	}
	if (!*len || !clip_put(buf, *len) || what != CLIP_CUT)
		return 0;
	*len = *cur = 0;
	return 1;
}

/* Claude's last answer, a line for each paragraph */
static void copy_answer(void)
{
	long p, s = -1, e, k = 0;
	char *t;
	for (p = tlen - 3; p >= 0 && s < 0; p--)
		if (tb[p] == MK_HEADER && tb[p + 1] == 'A' && tb[p + 2] == '\n' && (!p || tb[p - 1] == '\n'))
			s = p + 3;
	if (s < 0) {
		say_notice("No answer to copy");
		return;
	}
	for (e = s; e < tlen && !(tb[e] == MK_HEADER && tb[e - 1] == '\n'); e++)
		;
	if (!(t = malloc(e - s + 1)))
		return;
	for (p = s; p < e; p++)
		if (tb[p] == MK_INL)
			t[k++] = '`';		/* inline code as in Markdown */
		else if (tb[p] != MK_BOLD && tb[p] != MK_GREY && tb[p] != MK_CODE)
			t[k++] = tb[p];
	while (k > 0 && t[k - 1] == '\n')
		k--;
	say_notice(clip_put(t, k) ? "Copied to the clipboard." : "Couldn't write the clipboard.");	/* D50 */
	free(t);
}

/* ^C ^X ^V in the reply line; ^C on an empty one copies Claude's answer */
static void reply_clip(int what)
{
	if (what == CLIP_COPY && !inlen) {
		copy_answer();
		return;
	}
	if (field_clip(what, input, &inlen, &in_cur, INMAX)) {
		in_start = 0;
		dirty |= D_INPUT;
		if (what == CLIP_COPY)
			say_notice("Copied to the clipboard.");
	}
}

static void av_start(const char *s)
{
	char path[200];
	const char *p = s;
	wind_set(win, WF_TOP, 0, 0, 0, 0);
	while ((p = av_arg(p, path, sizeof(path))) != 0)
		attach_file(path);
}

/* the iconified window (common/ui/iconify.c): the icon, and under it
   whether Claude is busy or the bridge isn't there. From a redraw
   message, area; from ClaudeST itself (0), only when that changed */
static void icon_window(GRECT *area)
{
	static const char *shown = "-";
	const char *s = busy ? "busy" : online ? "" : "offline";
	if (!area && s == shown)
		return;
	shown = s;
	icon_redraw(win, area, icon_bits, icon16_px, s);
}

static void handle_msg(short *msg)
{
	if (notify_message(msg))	/* BGEM.NG's own */
		return;
	switch (msg[0]) {
	case MN_SELECTED:
		switch (mbar_command(&mb, msg[4])) {
		case C_ABOUT: about(); break;
		case C_NEW: do_new_chat(); break;
		case C_FIND: set_sidebar(0); do_search(); break;
		case C_SIDEBAR: set_sidebar(!sb_hidden); break;
		case C_REF: reconnect(); break;
		case C_ACCT: do_account(); break;
		case C_FONT: font_menu(); break;
		case C_HELP: help(); break;
		case C_KEYS: keys_dialog(); break;
		case C_SET: settings_open(); break;
		case C_LOG: log_on = !log_on; log_menu(); save_config(); break;
		case C_ATTACH: choose_attach(); break;
		case C_CUT: reply_clip(CLIP_CUT); break;
		case C_COPY: reply_clip(CLIP_COPY); break;
		case C_PASTE: reply_clip(CLIP_PASTE); break;
		case C_ANSWER: copy_answer(); break;
		case C_QUIT: quit = 1; break;	/* lost with Close window in 2.2 (11 Nov 2026) */
		}
		menu_tnormal(mb.tree, msg[3], 1);
		break;
	case WM_REDRAW:
		if (msg[3] == win && win_icon) {
			GRECT a;
			a.x = msg[4];
			a.y = msg[5];
			a.w = msg[6];
			a.h = msg[7];
			icon_window(&a);
		} else if (msg[3] == win && (dirty & D_WHOLE)) {
			/* the whole window is to be drawn this turn (flush_dirty,
			   below): the area with it, once. The start drew its window
			   twice, for the AES's redraw and for D_ALL (an 8 MHz ST:
			   ~260 ms; 13 Nov 2026: the start made faster) */
		} else if (msg[3] == win) {
			short saved = text_dirty_row;
			text_dirty_row = 0;
			redraw(D_ALL, msg[4], msg[5], msg[6], msg[7]);
			text_dirty_row = saved;
			if (pending_scroll) {
				/* the screen no longer matches the pre-scroll state */
				pending_scroll = 0;
				text_dirty_row = 0;
				dirty |= D_TEXT;
			}
		}
		break;
	case WM_ICONIFY:
	case WM_ALLICONIFY:
		if (win_icon)
			break;
		hide_tip();
		over_divider = 0;
		graf_mouse(ARROW, 0);
		win_icon = 1;
		wind_get(win, WF_CURRXYWH, &norm_x, &norm_y, &norm_w, &norm_h);
		wind_set(win, WF_ICONIFY, msg[4], msg[5], msg[6], msg[7]);
		break;
	case WM_UNICONIFY:
		if (!win_icon)
			break;
		wind_set(win, WF_UNICONIFY, msg[4], msg[5], msg[6], msg[7]);
		win_icon = 0;
		on_resize();
		break;
	case WM_TOPPED:
		wind_set(win, WF_TOP, 0, 0, 0, 0);
		break;
	case WM_BOTTOMED:
		wind_set(win, WF_BOTTOM, 0, 0, 0, 0);
		break;
	case WM_CLOSED:
	case AP_TERM:
		quit = 1;
		break;
	case WM_FULLED: {
		short cx, cy, cw_, ch_, fx, fy, fw, fh;
		if (win_icon)
			break;
		wind_get(win, WF_CURRXYWH, &cx, &cy, &cw_, &ch_);
		wind_get(win, WF_FULLXYWH, &fx, &fy, &fw, &fh);
		x8_box(&fx, fy, &fw, fh);	/* full, as set_curr makes it */
		if (cx == fx && cy == fy && cw_ == fw && ch_ == fh)
			wind_get(win, WF_PREVXYWH, &fx, &fy, &fw, &fh);
		set_curr(fx, fy, fw, fh);
		break;
	}
	case WM_SIZED:
	case WM_MOVED:
		if (win_icon)	/* the icon goes where it is put, as it is */
			wind_set(win, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
		else
			set_curr(msg[4], msg[5], msg[6], msg[7]);
		break;
	case WM_ARROWED: {
		/* the pane under the pointer (a wheel, on AESes that send it
		   so), else the text, whose the window's sliders are (D37) */
		ARROW_PANE panes[1];
		short n = 0, page;
#ifdef AES_PROFILE
		{
			/* each WM_ARROWED handed to the program, and the button then:
			   a hold the machine saw as a click gives one with the button
			   up, one dropped by common's gem_emu.c one with it down (the
			   arrowed check, 5 Dec 2026) */
			char b[40];
			short ax, ay, ab, ak;
			graf_mkstate(&ax, &ay, &ab, &ak);
			snprintf(b, sizeof(b), "ARROWED %d %d %ld\n", msg[4], ab & 1, tos_ms());
			nf_debug(b);
		}
#endif
		if (!sb_hidden && nitems > list_rows) {
			panes[0].r.x = wx;
			panes[0].r.y = list_y;
			panes[0].r.w = sb_w;
			panes[0].r.h = status_y - 2 - list_y;
			panes[0].id = 1;
			n = 1;
		}
		if (arrow_target(panes, n, 0)) {
			page = list_rows > 1 ? list_rows - 1 : 1;
			switch (msg[4]) {
			case 0: scroll_list(-page); break;
			case 1: scroll_list(page); break;
			case 2: scroll_list(-1); break;
			case 3: scroll_list(1); break;
			}
			break;
		}
		switch (msg[4]) {
		case 0: scroll_text(-(rows - 1)); break;
		case 1: scroll_text(rows - 1); break;
		case 2: scroll_text(-1); break;
		case 3: scroll_text(1); break;
		}
		break;
	}
	case WM_VSLID:
		if (nlines > rows) {
			short want = (short)((long)msg[4] * (nlines - rows) / 1000);
			scroll_text(want - top_line);
		}
		break;
	default: {
		const char *va;
		DROP d;
		/* dropped: files are attached, text goes into the reply line */
		switch (dd_message(msg, DD_WANT_FILES | DD_WANT_TEXT, &d)) {
		case DD_FILES:
			av_start(d.data);
			break;
		case DD_TEXT:
			wind_set(win, WF_TOP, 0, 0, 0, 0);
			if (!field_paste(input, &inlen, &in_cur, INMAX, d.data))
				say_notice("Only the start fits");
			dirty |= D_INPUT;
			break;
		case DD_NONE:
			if (av_message(msg, &va) == AV_START)
				av_start(va);
		}
		dd_done(&d);
		break;
	}
	}
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

static long phystop_get(void)
{
	volatile long *p;	/* phystop ($42E), the top of ST RAM; through a */
	__asm__("" : "=a"(p) : "0"(0x42EL));	/* register: GCC won't take a constant address */
	return *p;
}

/* the text buffer: 96 KB, else 48, else 24. On a 1 MB machine 24 KB
   from the start (decided 26 Nov 2026): the 1 MB ST beside an accessory
   had too little left for GEM, and the bridge sends a chat's last 14
   messages; a full buffer drops its oldest half (trim_buffer) */
static short alloc_buffers(void)
{
	long sizes[3] = { 98304L, 49152L, 24576L };
	short i = Supexec(phystop_get) <= 0x100000L ? 2 : 0;
	for (; i < 3; i++) {
		tcap = sizes[i];
		maxlines = (short)(tcap / 16);
		tb = Malloc(tcap + (long)maxlines * sizeof(LINE));
		if ((long)tb > 0) {
			lines = (LINE *)(tb + tcap);
			return 1;
		}
	}
	return 0;
}

/* ClaudeST crashed and CRASH.LOG is written (common/atari/crash.c): say
   so, let the connection go, and leave GEM tidy */
static void crash_quit(const char *what)
{
	char a[200];
	graf_mouse(ARROW, 0);
	snprintf(a, sizeof(a), "[3][ClaudeST has crashed|(%s).|What happened is in|CRASH.LOG, next to CLAUDEST.PRG.][ Quit ]", what);
	form_alert(1, a);
	if (tcp_cn >= 0)
		sting_close(tcp_cn);
	if (win > 0) {
		wind_close(win);
		wind_delete(win);
	}
	if (mb.tree)
		menu_bar(mb.tree, 0);
	v_clsvwk(vh);
	appl_exit();
}

/* while a dialog is in a window (MiNT, MagiC: the guidelines, 3.5), the
   AES's requests to draw ClaudeST's own window, handled as ever */
static void dialog_redraw(const short *msg)
{
	short m[8], i;
	for (i = 0; i < 8; i++)
		m[i] = msg[i];
	handle_msg(m);
}

/* Which machine (common's cpucheck.c, cpucheck_cf.S; the guidelines, 7.4:
   two packages, the same file names, each build names the other package).
   The standard CLAUDEST.PRG runs on any 68000 or better; on a FireBee
   (_CF_) it sends the user to the FireBee package. The FireBee's
   CLAUDEST.PRG (ColdFire code) runs only where _CF_ is, and sends any other
   machine to the standard package. An alert's lines are 30 characters at most (TOS cuts
   them there). Then app_main, what main() was */
const long cpu_need = 0;
#ifdef __mcoldfire__
const char cpu_alert[] = "[3][CLAUDEST.PRG is for the|FireBee. On an ST, a TT or a|Falcon, install ClaudeST's|standard package.][ Quit ]";
#else
const char cpu_alert[] = "[3][ClaudeST cannot run on|this machine.][ Quit ]";	/* never: cpu_need is 0 */
const char cpu_cf_alert[] = "[3][CLAUDEST.PRG is for the ST,|TT and Falcon. On the FireBee,|install ClaudeST's FireBee|package.][ Quit ]";
#endif

int app_main(void)
{
	static char about_ready;
	static long last_user;
	short work_out[57], dx, dy, dw, dh, wbox, hbox;
	short msg[8];
	AEVENT ev;

	/* the heap holds what ClaudeST uses (its menu, a few KB), not a
	   quarter of what is free: the rest is GEM's, NVDI's and the
	   accessories' (a 4 MB Falcon under NVDI, a 1 MB ST). What a dialog's
	   screen or a copy took goes back once it is let go (heap_trim, below) */
	heap_grain = 16384;
	hebrew_kbd_hook = hebrew_changed;	/* F10 only (guideline 5.3): the badge */
	apid = appl_init();
	if (apid < 0)
		return 1;
	key_state_init();	/* Shift typed during the long start keeps its state (gem.h) */
	tip_init(0);		/* BubbleGEM's text buffer (tip_bubble); the box is ClaudeST's own */
	phys = graf_handle(&cw, &ch, &wbox, &hbox);
	dlg_title = "ClaudeST";		/* dialogs in a window (3.5) */
	notify_init("CLAUDEST");	/* BGEM.NG's notifications (4.5) */
	notify_ask();
	notify_clicked = answer_show;
	dlg_redraw_hook = dialog_redraw;
	sys_cw = cst_gl_wchar = cw;
	sys_ch = cst_gl_hchar = ch;
	/* our folder, for CLAUDEST.INF, the font list and the help: the
	   program's own, not the current one, which TOS leaves at the
	   desktop's when another program starts us (guidelines 6.1) */
	strlcpy_(home_dir, app_dir(), sizeof(home_dir));
	pf_size_open = pf_handle_size;	/* futil.c's pf_load: open, then ask */
	load_config();
	config_read();		/* the settings as the file has them */
	crash_install(home_dir, "ClaudeST", APP_VERSION);
	crash_cleanup = crash_quit;
	help_init();			/* memory the help viewer may read */
	av_init("CLAUDEST");		/* the desktop's AV server, if there is one */
	vh = v_opnvwk_(phys, work_out);
	if (!vh) {		/* NVDI out of memory: once more, after a moment */
		evnt_timer_(500);
		vh = v_opnvwk_(phys, work_out);
	}
	if (!vh) {		/* never draw with handle 0 (rule 2.1) */
		alert(1, "[3][ClaudeST can't open its screen: the VDI has no memory for it. "
		      "%ld KB were free; the accessories hold the rest.][ Quit ]",
		      (long)Malloc(-1L) / 1024);
		appl_exit();
		return 1;
	}
	scr_w = work_out[0] + 1;
	scr_h = work_out[1] + 1;
	ncolors = work_out[13];
	pens_init();
	if (!screen_check("ClaudeST", scr_w)) {	/* not in ST low */
		v_clsvwk(vh);
		appl_exit();
		return 1;
	}

	if (!alloc_buffers()) {
		alert(1, "[3][ClaudeST: not enough memory.][ Quit ]");
		v_clsvwk(vh);
		appl_exit();
		return 1;
	}

	if (mbar_build(&mb, bar, sys_cw, sys_ch, scr_w, scr_h)) {
		alert(1, "[3][ClaudeST: not enough memory.][ Quit ]");
		v_clsvwk(vh);
		appl_exit();
		return 1;
	}
	log_menu();
	menu_bar(mb.tree, 1);
	graf_mouse(ARROW, 0);

	wind_get(0, WF_WORKXYWH, &dx, &dy, &dw, &dh);
	desk_x = dx;
	desk_y = dy;
	desk_w = dw;
	desk_h = dh;
	vq_extnd(vh, 1, work_out);
	pb_vdi(vh);		/* the list's bar: its slider's move by the VDI (common's fast way) */
	planes = work_out[4];
	theme_init(ncolors >= 16, cst_roles, NPEN - P_BASE);	/* the family's selection colour (D42) and
								   ClaudeST's own: after planes */
	win = wind_create(icon_kind(WKIND), dx, dy, dw, dh);
	/* the place kept in WINDOW=, if it is on this screen and not under
	   the smallest size; else the whole desk (D39, D43) */
	if (place_w >= 48 * cw && place_h >= 14 * ch && place_x >= dx && place_y >= dy &&
	    (long)place_x + place_w <= (long)dx + dw && (long)place_y + place_h <= (long)dy + dh) {
		dx = place_x;
		dy = place_y;
		dw = place_w;
		dh = place_h;
	}
	x8_box(&dx, dy, &dw, dh);
	open_x = dx;
	open_y = dy;
	open_w = dw;
	open_h = dh;
	if (win < 0) {
		alert(1, "[3][ClaudeST: no window available.][ Quit ]");
		menu_bar(mb.tree, 0);
		v_clsvwk(vh);
		appl_exit();
		return 1;
	}
	set_window_name();
	/* the slider as the empty pane has it, set while the window is shut:
	   the AES draws it with the frame, not again a turn later (an 8 MHz
	   ST; 13 Nov 2026: the start made faster) */
	wind_set(win, WF_VSLSIZE, 1000, 0, 0, 0);
	wind_set(win, WF_VSLIDE, 0, 0, 0, 0);
	last_slider_size = 1000;
	last_slider_pos = 0;
	wind_open(win, dx, dy, dw, dh);
	wind_get(win, WF_WORKXYWH, &wx, &wy, &ww, &wh);
	font_apply();		/* the text font saved in CLAUDEST.INF */
	if (inf_old) {		/* an old key read once, written the new way (D44): */
		inf_was_set = 0;	/* the same settings, but not the file's form */
		save_config();
	}
	layout();
	set_divider_watch();

	begin_message('I');
	{
		static const char hi[] = "Welcome to ClaudeST. Connecting to the Gateway "
			"(ClaudeST's bridge) over the network...";
		append(hi, sizeof(hi) - 1);
	}

	dirty = D_ALL | D_WHOLE;
	if (crash_previous()) {
		flush_dirty();
		crash_offer("ClaudeST", "next to CLAUDEST.PRG");
	}

	while (!quit) {
		/* 0x101/3/0: wake on any button press, left or right */
		evnt_multi_(MU_KEYBD | MU_BUTTON | MU_MESAG | MU_TIMER | (win_icon ? 0 : MU_M1),
			    0x101, 3, 0, 40, msg, &ev);
		if (win_icon)	/* an icon takes no keys or clicks */
			ev.which &= ~(MU_KEYBD | MU_BUTTON);
		ticks++;
		if (ev.which & (MU_KEYBD | MU_BUTTON | MU_MESAG))
			last_user = ticks;
		if ((ev.which & MU_TIMER) && !about_ready && online && !dirty && ticks - last_user > 75) {
			/* the About box's 256-colour icon map, made while idle
			   (common a769b86): its first opening finds it made. Not
			   on the first timer event, which is still the start's (20
			   ms slower on Falcon-4:256 with NVDI), nor soon after a key
			   or click (the next one waited 30 ms): online, nothing to
			   draw, and 3 s with nothing from the user */
			ABOUT a;
			memset(&a, 0, sizeof(a));
			a.icon256 = icon256_px;
			a.icon256_rgb = icon256_rgb;
			about_prepare(&a);
			about_ready = 1;
		}
		heap_trim();	/* what a dialog or a copy let go, back to GEMDOS */
		tip_poll(ev.which);
		if (ev.which & MU_MESAG)
			handle_msg(msg);
		if (ev.which & MU_KEYBD)
			handle_key(ev.kstate, ev.kreturn);
		if (ev.which & MU_M1) {
			/* hand cursor over the divider */
			over_divider = !over_divider;
			graf_mouse(over_divider ? FLAT_HAND : ARROW, 0);
			set_divider_watch();
		}
		if (ev.which & MU_BUTTON) {
			if (ev.mbutton & 2)
				handle_rclick(ev.mx, ev.my);
			else
				handle_click(ev.mx, ev.my);
			/* act on the press: keep drawing and receiving while the
			 * button is still down, so one press acts only once */
			for (;;) {
				short bx, by, bb, bk, m2[8];
				AEVENT e2;
				flush_dirty();
				graf_mkstate(&bx, &by, &bb, &bk);
				if (!(bb & 3)) {
					if (nav_pressed >= 0) {
						nav_pressed = -1;
						dirty |= D_SIDEBAR;
						flush_dirty();
					}
					break;
				}
				evnt_multi_(MU_TIMER, 0, 0, 0, 20, m2, &e2);
				poll_link();
			}
		}
		poll_link();
		if ((held_n || held_send) && !busy)
			send_held();
		if (notice[0] && ticks > notice_until) {
			notice[0] = 0;
			dirty |= D_TITLE | D_SIDEBAR;
		}
		if (dirty && tip_on)
			hide_tip();	/* keep the tip from being drawn over */
		/* keep saying hello until the bridge answers (~every 5s) */
		{
			/* the working dots pulse, about twice a second */
			static long pulse_at;
			if (ticks - pulse_at >= 12) {
				short i;
				pulse_at = ticks;
				dot_pulse ^= 1;
				for (i = list_top; i < nitems && i < list_top + list_rows; i++)
					if (items[i].state == 'W')
						redraw_dot(i);
			}
		}
		if (!online && ticks - last_hello > 125 && tcp_cn >= 0)
			send_hello();
		heartbeat();
		phase_due();
		{
			/* a reply arriving is drawn at most every 100 ms, a few
			   pieces at a time; what the user did, at once */
			static u32 text_at;
			u32 now = tos_ms();
			short drew = 0;
			/* at the start, a burst (the list, the models, the usage, one
			   after another) is drawn once it has come, not a part each
			   turn: an ST drew the title and status three times, 130 to
			   230 ms each (the guidelines' Speed, the start's 2,000) */
			if (ev.which & (MU_KEYBD | MU_BUTTON))
				starting = 0;	/* the user's from now on: drawn as ever */
			if (starting && link_more)
				;
			else if (!busy || !(dirty & D_TEXT) || (ev.which & (MU_KEYBD | MU_BUTTON)) || now - text_at >= 100) {
				if (dirty & D_TEXT)
					text_at = now;
				drew = dirty || pending_scroll;
				flush_dirty();
			} else
				words_now();
			/* the AES redraws the slider (45 ms on an ST): not in the
			   pass that scrolled or drew, nor while a key is in */
			if (slider_due && !drew && !(ev.which & (MU_KEYBD | MU_BUTTON))) {
				slider_due = 0;
				update_slider();
			}
		}
	}

	/* the four longest stretches between event calls (common's gem.c),
	   for the gateway's log: where a real machine waits (the guidelines'
	   Speed). Gateways before 1.65 take BYE and leave the rest */
	tx_cmd("BYE", aes_slowest(), 0);
	quit_step(0);
	if (tcp_cn >= 0)
		sting_close(tcp_cn);
	if (tcp_opening >= 0)
		sting_close(tcp_opening);
	quit_step("the Gateway's connection closed");
	{
		/* moved or sized: the place kept (WINDOW=, written only then: 6.1) */
		short x, y, w, h;
		if (win_icon) {
			x = norm_x;
			y = norm_y;
			w = norm_w;
			h = norm_h;
		} else
			wind_get(win, WF_CURRXYWH, &x, &y, &w, &h);
		if (x != open_x || y != open_y || w != open_w || h != open_h) {
			place_x = x;
			place_y = y;
			place_w = w;
			place_h = h;
			save_config();
		}
	}
	wind_close(win);
	wind_delete(win);
	quit_step("window closed");
	menu_bar(mb.tree, 0);
	av_exit();
	theme_exit();
	quit_step("colours, menu bar and AV given back");
	v_clsvwk(vh);
	quit_step("VDI given back");
	Mfree(tb);
	crash_remove();
	{
		char l[160];
		strlcpy_(l, "crash catcher off; hooked over it: ", sizeof(l));
		strlcpy_(l + strlen(l), crash_over()[0] ? crash_over() : "nothing", sizeof(l) - strlen(l));
		quit_step(l);
	}
	appl_exit();
	quit_step("out of the AES");
	return 0;
}
