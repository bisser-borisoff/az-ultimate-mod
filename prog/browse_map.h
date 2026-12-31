/* SPDX-License-Identifier: GPL-3.0-only */
/* browse_map.h: where EP147 (XDJ-AZ fw 2.00, md5 8daa1de5...) keeps what the stock BROWSE shows.
 *
 * Read only. Every read goes through br_rd(), so the same code runs in another process
 * (process_vm_readv) or, with a different br_rd(), inside EP147 on its message thread.
 * Everything starts at a fixed global: no heap search. How each offset was found and how sure
 * it is: docs/az-mods-2/browse-probe/report.md. The part "what else lies over the list" was added for this program: read
 * in EP147's code (constructors), not yet seen on a running deck. */
#ifndef BROWSE_MAP_H
#define BROWSE_MAP_H
#include "utf8.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef uint64_t ea; /* an address in EP147 */
int br_rd(ea a, void *out, size_t n); /* 1 = all n bytes read. The user of this header supplies it. */

/* ---- meow::ObjectMap<Type>: a hash table per type, {+8 buckets, +0x18 u32 count}; a bucket is a
 * list of {u64 id, Type *obj, next}. One object per type here. */
#define MAP_VIEWSTATE 0x3fe9680 /* gui::IViewStateGetter -> gui::ViewObjectManager */
#define MAP_DISPDATA  0x3fb3cb0 /* gui::disp_data::IBrowseDispDataAccess -> BrowseDispData */
#define MAP_BROWSER   0x3fe6b18 /* gui::browser_logic::BrowserData */
#define MAP_FILTER    0x3fea0e0 /* trackfiltersetting_adapter::ISettingData -> adapter + 0x10 */
#define G_CHECKER     0x3fe8a98 /* BrowseDispDataChecker*; +0x48 its BrowseDispData* (second way) */

/* vtables, checked before anything behind them is believed */
#define VT_VIEWOBJ  0x2d436e0 /* gui::ViewObjectManager: +0x18 ViewTransitionManager */
#define VT_VTM      0x2d45460 /* gui::ViewTransitionManager: +0x150 the current view */
#define VT_BDD      0x317f388 /* gui::disp_data::BrowseDispData */
#define VT_STATUS   0x2d3d1c8
#define VT_POSITION 0x2d3d230
#define VT_ROOT     0x2d3d2c8
#define VT_SUB      0x2cd9588
#define VT_TINFO    0x2cd95e0
#define VT_LIST     0x2cd9640 /* gui::disp_data::BrowseDispList */
#define VT_LINE     0x2cd9620 /* gui::disp_data::BrowseLineData */
#define VT_MENU     0x2d3d268
#define VT_CHECKER  0x2d3d300
#define VT_TLW      0x2ef9338 /* gui::browse::TrackListWidget */
#define VT_TLH      0x2ef7800 /* gui::browse::TrackListHeader */
#define VT_FILTER   0x3157e20 /* TrackFilterSettingAdapter (object = map pointer - 0x10) */
#define VT_SWPIX    0x34f6228 /* juce::SoftwarePixelData */

/* ---- BrowseDispData. A shown value is {value, u64 stamp at +8}; the stamp is the generation in
 * which it last changed. */
#define BDD_STATUS 0x58
#define BDD_POS    0x60
#define BDD_ROOT   0x68
#define BDD_SUB    0x70
#define BDD_TINFO  0x78
#define BDD_LISTS  0x80 /* BrowseDispList[], count at +0x90: 0 the open list, 1 the right pane */
#define BDD_NLISTS 0x90
#define BDD_MENU   0xa0
#define BDD_GEN    0xb0 /* u64, +1 at the start of every publish */

#define LIST_SIZE  0x200
#define L_ISTRACKS 0x08 /* u32 1 = track rows, 0 = category / playlist rows */
#define L_TITLE    0x18 /* juce::String: the header */
#define L_KIND     0x38 /* u32 category of the rows (GUI enum) */
#define L_TOTAL    0x58 /* s32 */
#define L_SEARCH   0x68 /* u8 */
#define L_SEL      0x78 /* s32 selected row, -1 none */
#define L_FIRST    0x88 /* s32 row number of the first line held */
#define L_SORTCOL  0x98 /* u8 0 '#', 1 title, 2 sub column, 3 BPM, 4 key, 5 none */
#define L_SORTDESC 0xb8 /* u8 1 = descending */
#define L_FILTER   0xf8 /* u8 1 = track filter applied */
#define L_LINES    0x158 /* boost::circular_buffer: begin, end, first, last, count */

#define LINE_SIZE  0x78
#define R_LOADED   0x08 /* u8 on a deck (or the folder / playlist it was loaded from) */
#define R_PLAYED   0x09
#define R_PREVIEW  0x0a /* u8 LINK CUE is playing this row. Only with BrowserData +0xf0 != 0: a folder row reads 1 */
#define R_KEYMATCH 0x0b /* u8 the key fits the master deck */
#define R_BLOCKED  0x0c /* u8 EP147 computes depth/permission at 20af178..21c, 20af784, stores at 20af300 */
#define R_ICON     0x10 /* u32, the pictures by name: 0 none, 1 folder, 2 open folder, 3 album; a track: 4, 5 tagged, 6 hot cue, 7 both, 8 to 11 the same with a comment, 12 on a deck;
                         * 0xd genre, artist, playlist, time, BPM, label, 0x13 rating, 0x14 key, bitrate, 0x16 year, 0x17 no color, 0x18..0x1f colors, 0x20 comment, history, original artist, remixer, 0x24 date added, 0x27..0x2c deck 1..6 */
#define R_COLOR    0x14 /* u32 kind of the sub column's dot (0x18..0x1f = color 1..8) */
#define R_POS      0x18 /* f32 LINK CUE position, 0..1 */
#define R_NUM      0x20 /* juce::String x5 */
#define R_TITLE    0x28
#define R_SUB      0x30
#define R_BPM      0x38
#define R_KEY      0x40
#define R_ART      0x48 /* juce::Image */
#define R_WAVE     0x50 /* juce::Image, the small preview waveform */
#define R_DLON     0x58 /* u8 preview download active (0x20af550) */
#define R_DLPOS    0x5c /* f32 share (0x20af560, scaled by 150 at 0x1f6f204) */
#define R_PREVIEWABLE 0x60 /* separate u8, stock headphones at 0x1f6f044 */
#define R_STATE    0x69 /* u8 status icon */

/* ---- BrowserData, the model behind it */
#define M_DECKS    0x68 /* std::map header; node {+0x20 u32 type 1, +0x24 u32 deck, +0x30 Deck*} */
#define M_PREV_TID 0xf0 /* u64 TrackID (media u48, type u8), +0xf8 u32 content id, +0x100 f32 */
#define M_BUSY     0x1b9 /* u8 waiting for the library */
#define M_TAB      0x1ba /* u8 whose lists these are: 0 BrowseView's, 1 TagListView's, 2 PlaylistView's, 3 SearchView's (so in all 36 readings of the deck; the filter keeps it) */
#define M_MEDIA    0x1e0 /* u64 */
#define M_MEDIAMAP 0x220 /* std::map header; node {+0x20 MediaID, +0x28 media object*} */
#define M_PAGE0    0x248 /* page* of the open list; +0x250 of the right pane */
#define PAGE_REC   0x78  /* page {u32 total, u32 first, vector<rec>}; rec +8 kind, +0xc id */
#define MO_TABS    0x58  /* media object: std::map header; node {+0x20 u8 tab, +0x28 list state*} */
#define LS_CAT     0x50  /* u16 category, +0x64 u32 level, +0x68 vector of 0x28-byte levels */

/* ---- INFO. The "i" of the header turns BrowserData's flag (0x20345e8; not in FOLDER, not over an empty list), and it stays turned for all lists of all views. Whether the panel shows is
 * told by Status: only while the open list is one of tracks and one is chosen (0x20afb60). The panel, TrackInfoWidget, one for all views (0x1ebd3e0), 560 x 630 at 720,70 over the list, is
 * for the eye only: no buttons, no tabs, no Edit Rating (that question is WAVEFORM's alone); a finger on it ends there (seen in the emulator, 2026-12-27).
 * What it shows is made from one record of the chosen track, which the library brings after each step of the cursor (thrown away at the step: 0x2012e78; filled: 0x20123e8), not only
 * while the panel is open. More is in it than the stock panel shows: the title, the year, the bit rate */
#define VT_TRACKINFO 0x2d4c898 /* gui::browse::BrowseListView::TrackInfoWidget */
#define ST_INFO     0x08  /* in Status: u8 it shows */
#define M_REC       0x258 /* record*, 0 not here yet */
#define REC_SIZE    0x48
#define REC_TID     0x00  /* u64 TrackID (media u48, type u8) */
#define REC_ID      0x08  /* u32 */
#define REC_FIELDS  0x10  /* vector of {u8 which, u32 number at +4, juce::String at +8} */
#define REC_ARTID   0x28  /* u32, 0: it has no cover */
#define REC_COVER   0x30  /* juce::Image, 0 until it is read */
enum { RF_ALBUM = 0x02, RF_TITLE = 0x04, RF_GENRE = 0x06, RF_ARTIST = 0x07, RF_STARS = 0x0a, RF_LEN = 0x0b /* s */, RF_BPM = 0x0d /* x 100 */, RF_KEY = 0x0f, RF_RATE = 0x10 /* kbit/s */, RF_YEAR = 0x11,
       RF_COLOR = 0x13 /* none; + 1..8 the color, with its name */, RF_COMMENT = 0x23, RF_ADDED = 0x2e };

/* ---- the widget: only for the columns and the scroll position */
#define VIEW_TLW0  0xda0  /* in every BrowseListView: the full-width track list ... */
#define VIEW_TLW1  0x1148 /* ... and the narrow one of the two-pane screens */

/* ---- what else lies over the list, and the panes' own scroll positions. From the constructors of BrowseDispData (0x20ac490),
 * BrowseBaseView (0x1b0af68), BrowseListView (0x1b11310), PlaylistView (0x1b1e9a0) and TrackFilterEditView (0x1b30f68) */
#define VT_LOADMENU 0x2d3d2a0 /* gui::disp_data::LoadMenu, "Select Deck To Load": +8 u8 open */
#define BDD_LOADMENU 0xa8
#define VT_BROWSEVIEW   0x2d4ea68
#define VT_PLAYLISTVIEW 0x2d523c8
#define VT_TAGLISTVIEW  0x2d541e8
#define VT_FILTERVIEW   0x2d5c198
#define VT_WAVEVIEW     0x2d61ae0 /* gui::waveform::WaveformView */
#define VT_SOURCEVIEW   0x2d5ab98 /* SourceSelectView */
#define VT_HLW      0x2ef2ec8 /* gui::browse::HierarchyListWidget: +0x48 its list box, +0xb8 its header, +0x268 its juce::Component */
#define VT_HLH      0x2ef1528 /* gui::browse::HierarchyListHeader */
#define VT_CLW      0x2ef1080 /* gui::browse::CategoryListWidget: +0x48 its list box, +0x98 its juce::Component */
#define VT_JUMPCOMP 0x2ef4278 /* gui::JumpModeComponent's juce::Component: the big letter while the knob jumps */
/* its children, the backmost first: the arrows of PAGE JUMP (1d1a778 makes the picture of them), then the letter; the one that shows is the one to draw. Seen in
 * the emulator (2026-12-26): both 150 x 150 at 590,319 and RGB, three bytes a pixel, the black ground and the frame in them */
#define VT_IMAGECOMP 0x350c620 /* juce::ImageComponent */
#define IC_IMAGE    0xd8       /* ... its juce::Image */
#define ST_JUMP     0x48 /* in Status: u32 the jump mode, u16 the letter at +0x58 */
#define ST_LETTER   0x58
#define ST_LOADING  0x28
/* a deck's strip in it: SimpleWaveform2DeckWidget; in that CautionWidget, "E-8306: NO FILE" or "Not Loaded.": one juce::Label */
#define VT_STRIP2   0x30923c0 /* gui::waveform::SimpleWaveform2DeckFieldWidget */
#define VT_STRIP    0x3093300
#define VT_CAUTION  0x309da58
#define VT_LABEL    0x350c7c0
#define LB_TEXT     0x170
/* gui::playlist_bank::PlaylistCategoryWidget, a part of PlaylistView: its buttons (gui::TogglesImageButton*) and the crosses of the delete mode (components).
 * A button's state: PLAYLIST 1 lit; a bank 0 holds a list, 1 none, or, when it is switched off too, the open one; the bin 1 while it waits for the bank to clear, off when
 * all are empty (0x1b942f8, 0x1b944c8; every state seen in the emulator, 2026-12-26) */
#define PV_BANKS    0x1718
#define PB_FIRST    0xc8
#define PB_SIZE     0x58
#define PB_LIST     0xd8
#define PB_BIN      0x100
#define VT_TOGGLES  0x314c8d0
#define TG_STATE    0x1f4
/* the lists' own word that there is nothing: they write EMPTY across the middle (0x1d142d8, 0x1d460c8) */
#define LW_EMPTY    0x59
/* the header's font size button: SA_BUTTONS' second (gui::ToggleImagesButton), 0 small (rows of 44 px), 1, 2 large */
#define SB_FONT     0xd0
#define VT_TIMAGES  0x2cd9780
#define TI_STATE    0x1e0
/* the filter's keys: two widgets, the one that shows tells the deck's setting for the names */
#define VT_KEYWIDGET 0x2eacaf0
#define VT_KEYCLASSIC 0x2e77628
#define VT_STRIPS   0x309c160 /* gui::waveform::SimpleWaveformFieldWidget: the decks' strips at the foot, ours covers them (seen on the deck: 0,695 1280x105) */
#define VT_WAITCOMP 0x2efa680 /* gui::WaitDispComponent's: the turning circle */
#define VIEW_SIZE   0x1a00 /* a browse view with all that is a part of it */
#define VIEW_KIDS0  0x160  /* in a browse view: two bare components that hold the lists and what comes over them */
#define VIEW_KIDS1  0x258
#define VIEW_HLW0   0x740
#define VIEW_HLW1   0xa70
#define VIEW_CLW    0x1708 /* BrowseView's left menu */
#define VIEW_STATUS 0x1500 /* StatusAreaWidget*: the header; +0xf0 its Browse buttons, 228 px wide, 346 with COLUMN EDIT, 464 while editing */
#define SA_BUTTONS  0xf0
#define HLW_HEADER  0xb8
#define HLW_COMP    0x268
#define TLW_COMP    0x2e0
#define FV_PROPERTY 0x158 /* TrackFilterEditView: the BPM / KEY page's component* */
#define FV_MYTAG    0x160 /* ... MY TAG's */
/* TrackFilterEditView 0x1b30f68. Page number: 0x25b59a0. Header: 0x1b30190.
 * The page's four widgets (0x1c967e0) and the four states (0x213f058)
 * are joined in slot order by 0x1c98560. See docs/mytag.md. */
#define FV_TABS     0x170
#define FV_BUFFER   0x180
#define FV_COUNT    0x238
#define FV_WAIT     0x23c
#define FV_RESET    0x270
#define VT_PROPERTY 0x2ead9d0
#define VT_FOLLOW   0x2ea12e0 /* TrackFilterFollowingMasterWidget */
#define FP_FOLLOW   0xf0      /* 0x1caa488 */
#define FF_BUTTON   0xc8      /* 0x1ca7254 */
#define VT_FTABS    0x2eb14a8
#define VT_FBAR     0x3505960
#define VT_FBUFFER  0x31a4ad8
#define VT_MYTAG    0x2e3e8f0
#define VT_MT_GROUP 0x2e3e588
#define VT_MT_CHECK 0x2e3c4c8
#define VT_MT_IMAGE 0x314c560
#define VT_MT_RULE  0x2e3c968
#define VT_MT_LIST  0x2e3e740
#define VT_MT_HOLDER 0x34ffe50 /* plain juce::Component */
#define VT_MT_BOX   0x2e3f4e8
#define VT_MT_MODEL 0x2e3f418
#define VT_MT_VP    0x32135b0
#define VT_MT_ROW   0x32133a0 /* ListBox row, constructed at 0x23527bc */
#define MT_ROW_INDEX 0x158 /* consumed on release at 0x235a23c */
#define MT_ROW_DRAG 0x125 /* drag suppressed the click, 0x234e650 */
#define MT_ROW_CONTACT 0x120 /* number of presses, 0x234e688/0x234e468 */
#define MT_ROW_Y 0x108 /* last screen y processed by this row, 0x234e7bc/0x234e5e4 */
#define MT_VELOCITY 0x210 /* double, px per tick before decay, 0x2351a38 */
#define VT_MT_VALID 0x2d434f0 /* TrackFilterValidState at group +8 */
#define FT_BAR      0xc8
#define FT_INDEX    0x128
#define FB_GROUPS   0x3f8 /* four TrackFilterMyTagGroupState*, 0x213f8a0 */
#define MT_GROUPS   0xc8 /* four MyTagFilterGroupWidget* */
#define MT_CHECK    0xc8 /* in a group widget, 0x1c962d8 */
#define MT_RULE     0xd0
#define MT_LIST     0xd8
#define MT_HOLDER   0xc8 /* in MyTagFilterListWidget, has the ListBox as child */
#define MT_IMAGE    0xc8 /* check box widget: StateControllableImageComponent, Label */
#define MT_LABEL    0xd0
#define MT_UNCHECKED 0xe0 /* inverted by 0x1c96a20 */
#define MT_AND      0xc8 /* in MyTagFilterCriteriaWidget */
#define MT_OR       0xd0
/* MyTagFilterList::ListBox (0x1c9a990, 0x2357090), ListViewport (0x2351470, 0x2350da0). */
enum { MT_MODEL = 0xd8, MT_VP = 0xe0, MT_ROWS = 0xf8, MT_HEIGHT = 0xfc,
       MT_DRAG = 0x111, MT_TOP = 0x124, MT_OWNER = 0x278, MT_ROWH = 60, MT_PIXELS = 501 };
/* State 0x213cea0, populated at 0x2154868. Model +0x10 points inside this very
 * state at +0x100. 0x1c9b750 counts its vector, 0x1c9a6a8 paints it in order. */
enum { MT_VALID = 8, MT_ON = 0x58, MT_NAME = 0xa8, MT_ANY = 0xf8, MT_ITEMS = 0x100,
       MT_VECTOR = MT_ITEMS + 0x48, MT_ID_COPY = MT_ITEMS + 0x60, MT_SOURCE = 0x10,
       MT_ITEM_SIZE = 16, MT_CHOSEN = 4, MT_TEXT = 8 };
/* juce::Component: +0x18 parent, +0x20 x y w h (s32), +0x40 children (count at +0x50), +0xc0 bit 1 visible */
#define COMP_OFF    0x1000 /* of its flags, u16 at +0xc0: switched off (0x0002: it shows) */
#define COMP_SIZE   0xc8

/* ---- the small windows over the list. Each is a child of the view, hidden until it is wanted; one set for each view. Read in EP147's constructors and seen in the emulator (2026-12-27).
 * LOAD: "Select Deck To Load": a cover over the whole screen (a finger on it beside the window closes it), in it LoadMenuWidget at 0,576 1280 x 125: buttons of 246 x 80 at y 612, the X 40 x 40.
 *   A button's TB_IMAGE 1: the knob stands on it (0x1cd6b80; it begins on the X, and a push there closes). Switched off: a computer has the deck, or PRO DJ LINK (3 and 4), or a recording.
 *   A deck that plays has the same button as any other. What a press on it does, usecase::load::LoadController::isLoadLocked (0xa7b908) decides: EJECT/LOAD LOCK off: the track is loaded and
 *   the deck stops; on: nothing is loaded, message 30 "PAUSE track or set LOAD LOCK". Both done in the emulator
 * SORT: SubCategorySelectPopupWidget: its component is at +0xb0 of it and covers the screen; the list lies at +0x38 (x y w h)
 * MENU: BrowseMenuWidget, 0,576 1280 x 125: a finger beside it goes to the list as ever. Its two buttons are pictures; which, TB_IMAGE tells
 * ASK: OkCancelPopupWidget, over the whole screen; a finger beside its box is CANCEL */
#define VT_COVERLOAD 0x2ebf558 /* gui::CoveredWithLoadMenuWidget */
#define CL_MENU      0xc8
#define VT_LOADW     0x2ec9788 /* gui::LoadMenuWidget */
#define LM_BUTTONS   0xc8      /* gui::ToggleImagesButton* x5: deck 3, 1, 2, 4, the X */
#define LM_AIR       0xf0      /* the ON AIR marks, in the same order: components that show or not */
#define VT_SORTCOMP  0x2f77d08 /* gui::browse::SubCategorySelectPopupWidget's component */
#define SO_OBJ       0xb0
#define SO_RECT      0x38
#define SO_LIST      0x58      /* its list box */
#define SO_NAMES     0x60      /* juce::String[], count s32 at +0x70 */
#define LB_ROWS      0xf8
#define LB_PICKED    0x110     /* a list of ranges {s32 from, to}, count s32 at +0x120 */
#define VT_BMENU     0x2eb1778 /* gui::BrowseMenuWidget */
#define BM_BUTTONS   0xc8      /* gui::ToggleImagesButton* x3: the first, the second, the X */
#define VT_OKCANCEL  0x2f1d988 /* gui::OkCancelPopupWidget */
#define OC_BUTTONS   0x258     /* OK, CANCEL */
/* the decks, by way of WaveformView (made once, it is in the view manager's list all the time): stock_map.h */
#define VTM_VIEWS    0x138     /* View*[], count s32 at +0x148 */
#define WV_DECKS     0x220
#define DK_UTILITY   0x1010    /* +0x19c u32 1: EJECT/LOAD LOCK */
#define DK_LOAD      0x1050
#define DK_PLAY      0x1130    /* +0xa9 u8 */

/* ---- SEARCH. SearchView is a BrowseListView as the others are, with the list from the left edge; its results are the open list (L_SEARCH in it). What is typed goes to its header's TextEditorForTouch,
 * and with each letter the library looks anew. The keyboard lies over the lower part of the list and the decks' strips, from the first tap on the field until the knob turns, the list is touched
 * or a small window opens; it is a part of the view itself. Its pages are four children, of which one shows; space and backspace are its own. TI_STATE 1: the key is pressed. A key does its thing
 * when it is let go. All seen in the emulator (2026-12-27), its places and names too (brkeys.h) */
#define VT_SEARCHVIEW 0x2d531e8 /* gui::browse::SearchView */
#define SV_KEYBOARD  0x1748
#define VT_KEYBOARD  0x2fd44b8 /* gui::SoftwareKeyboardWidget, 0,518 1280 x 282 */
#define VT_KEYSABC   0x2f797a8 /* gui::LowercaseKeyWidget */
#define VT_KEYS123   0x2f971b8 /* gui::NumberAndSymbol1KeyWidget */
#define VT_KEYSCAPS  0x2fd9760 /* gui::UppercaseKeyWidget */
#define VT_KEYSMORE  0x2fb52e8 /* gui::NumberAndSymbol2KeyWidget */
#define TV_SEARCHBAR 0x2ffa6e0 /* status_area::browse::SearchBarWidget: at 102,10 544 x 50 of the header; one of two bars in it shows: */
#define TV_NORMALBAR 0x2ff95f8 /* NormalSearchBarWidget: the field and its X; the other, SearchTracksBarWidget, is not known here */
#define VT_FIELD     0x3013788 /* status_area::TextEditorForTouch, a juce::TextEditor */
#define TE_CARET     0x24c     /* s32: before which letter the caret stands (+0x248 is how many letters there are) */
#define TE_SECTIONS  0x250     /* section*[], count s32 at +0x260; a section: +0x10 atoms, count s32 at +0x20; an atom, 16 bytes: juce::String, float width, u32 how many letters */

/* ---- the track filter's settings: gui::trackfiltersetting_adapter::TrackFilterSettingAdapter +0x140. Its own setters write them (BPM 0x1f9a440, KEY 0x1f9a578,
 * RATING 0x1f9a690, COLOR 0x1f9a770), the player's answer too (0x1f97cf8). Colors: gui::TrackFilterColor, eight bytes, one a button from the left (pink, red, orange,
 * yellow, green, aqua, blue, purple: names in 0x1ca7a58), goes there as a u64 with bit i for byte i (0x2147740) */
#define FS_AT 0x140
enum { FS_MASTER = 0, FS_BPM = 2, FS_RANGE = 4, FS_BPM_ON, FS_KEY, FS_KEY_ON, FS_RATING, FS_RATING_ON, FS_COLORS = 0x10, FS_COLOR_ON = 0x18, FS_SIZE };

__attribute__((unused)) static int br_u8(ea a, uint8_t *v) { return br_rd(a, v, 1); }
static int br_u32(ea a, uint32_t *v) { return br_rd(a, v, 4); }
static int br_u64(ea a, uint64_t *v) { return br_rd(a, v, 8); }
static int br_is(ea o, ea vt) { /* o is an object of the class with that vtable */
    uint64_t v = 0;
    return o >= 0x10000 && !(o & 7) && br_u64(o, &v) && v == vt;
}
/* the one object registered for a type; 0 until EP147 has made it */
static ea br_registered(ea map) {
    uint64_t b = 0, t[128];
    uint32_t n = 0;
    if (!br_u64(map + 8, &b) || !br_u32(map + 0x18, &n) || !b || (b & 7) || !n || n > 4096)
        return 0;
    for (uint32_t i = 0; i < n; i += 128) {
        const uint32_t m = n - i < 128 ? n - i : 128;
        if (!br_rd(b + 8ull * i, t, 8ull * m))
            return 0;
        for (uint32_t j = 0; j < m; j++)
            for (uint64_t e = t[j], k = 0; e && k < 64; k++) {
                uint64_t nd[3];
                if (!br_rd(e, nd, sizeof nd))
                    return 0;
                if (nd[1])
                    return nd[1];
                e = nd[2];
            }
    }
    return 0;
}
/* a juce::String (one char*, UTF-8, NUL-terminated) at address a. 1 = read to its end or cut */
static int br_str(ea a, char *out, size_t cap) {
    uint64_t p = 0;
    size_t n = 0;
    out[0] = 0;
    if (!br_u64(a, &p) || p < 0x10000)
        return 0;
    while (n + 1 < cap) { /* never past the page the text ends in */
        size_t room = 0x1000 - ((p + n) & 0xfff), want = cap - 1 - n;
        if (want > room)
            want = room;
        if (!br_rd(p + n, out + n, want)) {
            out[utf8_span(out, n)] = 0;
            return out[0] != 0;
        }
        for (size_t i = 0; i < want; i++)
            if (!out[n + i]) {
                if (utf8_span(out, n + i) == n + i) return 1;
                out[0] = 0;
                return 0;
            }
        n += want;
    }
    out[utf8_span(out, n)] = 0;
    return 1;
}
/* std::map in-order walk. header = &_M_header (+8 root, +0x10 leftmost). 0 at the end */
static ea br_map_first(ea header) {
    uint64_t v = 0;
    return br_u64(header + 0x10, &v) && v != header ? v : 0;
}
static ea br_map_next(ea header, ea nd) {
    uint64_t l[4]; /* color, parent, left, right */
    if (!br_rd(nd, l, sizeof l))
        return 0;
    if (l[3]) {
        nd = l[3];
        for (int i = 0; i < 64; i++) {
            if (!br_rd(nd, l, sizeof l))
                return 0;
            if (!l[2])
                return nd;
            nd = l[2];
        }
        return 0;
    }
    for (int i = 0; i < 64; i++) {
        ea up = l[1];
        if (!up || up == header || !br_rd(up, l, sizeof l))
            return 0;
        if (l[3] != nd)
            return up;
        nd = up;
    }
    return 0;
}

/* The preview follows the selected medium, even if no deck is playing
 * from it. 2057ea0 -> 1fb2ef0 finds the map value (node+28), 2057cb8
 * dereferences it and tests +10. For a missing row in INFO or LINK CUE.
 * Only look up a real MediaID. Do not copy EP147's insert-on-miss. */
static inline int br_medium_rgb(ea m, uint64_t media)
{
    if (!(media & 255) || !((media >> 32) & 31)) return 0;
    const ea header = m + M_MEDIAMAP;
    ea node = br_map_first(header);
    for (int i = 0; node && i < 16; i++, node = br_map_next(header, node)) {
        uint64_t pair[2], check[2], current;
        uint32_t mode;
        if (node < 0x10000 || node >= (1ull << 48) || (node & 7) || !br_rd(node+0x20, pair, 16)) return 0;
        if (((pair[0] ^ media) & 0xffffffffffffull) != 0) continue;
        const ea a = pair[1];
        return a >= 0x10000 && a < (1ull << 48) && !(a & 7) && br_u32(a+0x10, &mode) && mode == 3 &&
               br_rd(node+0x20, check, 16) && !memcmp(pair, check, 16) && br_u64(m+M_MEDIA, &current) && current == media;
    }
    return 0;
}

/* The name of the view on the screen ("BrowseView", "TrackFilterEditView", "WaveformView", ...).
 * *view = the component. */
static inline int br_view(char *name, size_t cap, ea *view) {
    ea vo = br_registered(MAP_VIEWSTATE);
    uint64_t tm = 0, v = 0;
    name[0] = 0;
    *view = 0;
    if (!br_is(vo, VT_VIEWOBJ) || !br_u64(vo + 0x18, &tm) || !br_is(tm, VT_VTM) || !br_u64(tm + 0x150, &v) || !v)
        return 0;
    *view = v;
    return br_str(v + 0xf8, name, cap);
}
static inline ea wave_view(void)
{
    static __thread ea wave;
    if (!br_is(wave, VT_WAVEVIEW)) {
        uint64_t tm = 0, arr = 0, p[64];
        uint32_t n = 0;
        const ea vo = br_registered(MAP_VIEWSTATE);
        wave = 0;
        if (!br_is(vo, VT_VIEWOBJ) || !br_u64(vo + 0x18, &tm) || !br_is(tm, VT_VTM) || !br_u64(tm + VTM_VIEWS, &arr) || !br_u32(tm + VTM_VIEWS + 16, &n) || !n || n > 64 || !br_rd(arr, p, 8u * n)) return 0;
        for (uint32_t i = 0; i < n && !wave; i++) if (br_is(p[i], VT_WAVEVIEW)) wave = p[i];
        if (!wave) return 0;
    }
    return wave;
}
static inline ea br_dispdata(void) {
    ea b = br_registered(MAP_DISPDATA);
    return br_is(b, VT_BDD) ? b : 0;
}
#endif
