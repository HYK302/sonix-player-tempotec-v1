#include "medialist.h"

#include <limits.h>

#include "src/system/library/playlists.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "src/gui/library/explicitmark.h"
#include "src/gui/library/listmarks.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/ipodbar.h"
#include "src/gui/shell/ipodmarks.h"
#include "src/gui/shell/ipodmenu.h"
#include "src/gui/settings/musicsettings.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/library/playlistpage.h"
#include "src/gui/shell/popover.h"
#include "src/gui/nowplaying/trackmenu.h"
#include "src/system/core/config.h"
#include "src/system/playback/device_state.h"
#include "src/system/core/lang.h"
#include "src/system/playback/playlist.h"
#include "src/system/device/power.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/toast.h"
#include "src/gui/shell/wheel.h"

lv_obj_t *medialist_screen;
lv_obj_t *medialist_tracks_screen;
lv_obj_t *medialist_albums_screen;

// Measured off a film of the original laid over this 240x320. A list of names or
// of songs is ten plain rows to a screen; a list of records is six, each with its
// cover flush at the left and a second, grey line under the name.
#define SONG_H 30
#define SONG_X 5
#define SONG_BASE 21
#define RECORD_H 50
#define RECORD_TEXT_X 60
#define RECORD_NAME_BASE 21
#define RECORD_SUB_BASE 39
#define RECORD_ALONE_BASE 31 // the name, where there is no second line
#define RECORD_RIGHT 14		// the chevron's, kept free whether it is there or not
#define SPEAKER_RIGHT 22	// from its left edge to the right end of the row
#define STRIP_H 36			// the buttons over a list being chosen from or arranged
#define STRIP_BTN 34
#define SUB_INK lv_color_hex(0x8c8c8c)
#define LINE_RGB 0xe7e7e7
#define ROW_POOL 12

// How many rows are held in RAM for a query-backed list: the twelve on screen
// plus enough either side that a flick does not fetch on every frame. At about
// 770 bytes a row this is 36 KB, whatever the size of the library.
#define WINDOW_ROWS 48

// Where in the coverloader's slot table each pool lives (the browser owns
// 0..9; see coverloader.h).
#define SLOT_BASE_NAMES 12
#define SLOT_BASE_TRACKS 24
#define SLOT_BASE_ARTIST_ALBUMS 72

// A hard ceiling on how many rows are copied into RAM, for the one kind of list
// that still copies them: a playlist file handed in as an array of paths. A
// query-backed list has no ceiling -- it holds row ids and reads the rows a
// windowful at a time -- so a library is as large as the card allows.
#define MAX_ENTRIES 20000

// How often finished artwork is collected while any is pending.
#define THUMB_POLL_MS 150

// ---------------------------------------------------------------------------
// The A-Z strip
//
// A column of letters down the right edge of the long alphabetical lists, the
// way a phone's contacts do it: it appears while the list is moving, a press
// anywhere on it jumps to that letter, and sliding a finger down it walks the
// alphabet. The letter under the finger is drawn large in the middle of the
// screen, because a finger on the strip covers the strip.
//
// '#' comes first because that is where the list itself starts: digits and
// punctuation sort above A (see library_index_letter).
// ---------------------------------------------------------------------------
// '#', A to Z, and one at the end for everything the collation files BELOW Z:
// Cyrillic, Greek, kana, Hangul, CJK. Without it those rows sit under the strip
// with no letter pointing at them, which on a card with Russian tags reads as
// "the artist is not in the list at all".
//
// The names are library.c's: the handles count their rows into these same
// buckets, and two spellings of the same number is how they would drift apart.
#define INDEX_BUCKETS LIBRARY_INDEX_BUCKETS
#define INDEX_PAST_Z_SLOT LIBRARY_INDEX_PAST_Z_SLOT
#define INDEX_BAR_WIDTH 28
#define INDEX_COMPACT_BAR_WIDTH 20	// 28 px is a ninth of a 240 px panel
#define INDEX_BAR_PAD_V 4			// so the first and last letter are not flush
#define INDEX_HIDE_MS 1500	// no touch for this long: it goes
#define INDEX_GRIP_WIDTH 14	// the scrollbar's edge of the screen, where a press calls the strip
#define INDEX_HINT_MS 450	// the big letter outstays the finger by a moment
#define INDEX_MIN_ROWS 30	// shorter lists are quicker to just scroll
#define INDEX_ENGAGE_PX 6	// upward or downward movement that claims the press
#define INDEX_YEARS_MAX 128 // distinct years a list by year can jump to

typedef struct {
	char *name;
	char *path; // the track's file; on album rows a representative track
				// (cover source); NULL on the other name lists
	char *artist; // supplied with an ad-hoc path list, such as Tidal downloads
} entry_t;

// One row of a query-backed list, as read back from the database. Fixed
// buffers rather than pointers: the whole point is that there are only ever
// WINDOW_ROWS of these, so a few kilobytes bought once beats an allocation per
// row bound.
typedef struct {
	char name[256];
	char path[512];
	char artist[128]; // a track's artist, an album's; empty on the other lists
	bool has_path;
} winrow_t;

typedef struct {
	lv_obj_t *button;
	lv_obj_t *icon; // the cover; hidden on the plain rows
	lv_obj_t *label;
	lv_obj_t *detail; // the grey line under the name, where there is a cover
	lv_obj_t *grip;	  // what a row is carried by while a playlist is arranged; NULL on name lists
	lv_obj_t *check;  // the tick on a chosen row in selection mode
	int index;
	bool playing; // the speaker is beside it

	bool has_thumb;
	bool thumb_requested;
	bool thumb_settled;
	cover_image_t thumb;
	char thumb_path[512]; // the file the picture, or the request for it, is of
} row_t;

// A row that is not one of the list's own: every song there is, above the
// records; what to do with the On-The-Go playlist, under its songs.
typedef struct {
	lv_obj_t *obj;
	lv_obj_t *label;
	lv_obj_t *sub;
} extra_t;

// Everything one of the two screens owns.
typedef struct {
	lv_obj_t *screen;
	lv_obj_t *list;	 // the scrollable viewport
	lv_obj_t *body;	 // fixed-height canvas the rows are placed on
	lv_obj_t *empty; // "nothing here" message
	lv_obj_t *strip; // the buttons of selection mode, over the list
	extra_t all, save, clear;
	bool has_all; // `all` heads this list
	bool reordering;	   // and whether it is in it now
	bool reorder_moved;	   // whether anything actually moved while it was
	gui_config_t *cfg;	 // kept for the heading, which is re-measured per list
	row_t rows[ROW_POOL];

	// A list is either a query -- which is held as a handle over its row ids,
	// four bytes a row, with the rows themselves read back a windowful at a
	// time -- or an arbitrary list of paths handed in by the caller, which has
	// no query behind it and is still kept whole. `from_paths` says which.
	library_index_t *ix;
	library_order_t list_order; // what the handle was opened with, to open it again
	bool list_desc;
	unsigned play_counts_rev;
	bool index_wanted; // whether this KIND of list has a strip at all
	winrow_t *window; // WINDOW_ROWS of them, allocated once with the panel
	int window_first; // index of window[0]; -1 when nothing is cached
	int window_count;

	// Path-backed lists only, with a count of its own: p->count below is the
	// length of the LIST, which for a query-backed one comes from the handle
	// and says nothing at all about this array.
	entry_t *entries;
	int entries_count;

	int count;

	bool is_tracks;		 // which flavour of row this screen shows
	int slot_base;		 // this panel's coverloader slots
	library_list_t kind; // what the name list is listing (albums, artists...)

	// Enough to reload the very same list under a different order, which is
	// what choosing another order does.
	library_filter_t filter;
	char filter_value[256];
	char title[160];

	bool from_paths; // filled by medialist_open_paths: not a query, cannot reorder
	// The playlist this list came from, empty when it came from anywhere else.
	// It is what lets a row's menu offer to take a track out of the list it is
	// looking at, rather than to put it into another one.
	char playlist[NAME_MAX + 1];

	// Which list is loaded (kind|filter|value) and where it was scrolled to,
	// so reopening the same list puts the user back where they were.
	char signature[600];
	int saved_scroll;

	// The A-Z strip down the right edge and the letter it shows in the middle
	// of the screen while a finger is on it. index_row[] is the strip read from
	// top to bottom -- already turned round on a Z-A list -- and holds the row
	// each letter jumps to.
	lv_obj_t *index_bar;
	lv_obj_t *index_grip; // unseen, over the scrollbar: a press on it brings the strip up
	lv_obj_t *index_letters[INDEX_BUCKETS];
	// How many of index_letters exist, and which bucket slot each one shows.
	// index_shown == INDEX_BUCKETS is the uncollapsed strip, one per bucket.
	int index_shown;
	int index_slot_of[INDEX_BUCKETS];
	lv_obj_t *index_hint;
	lv_obj_t *index_hint_label;
	int index_row[INDEX_BUCKETS];
	bool index_enabled; // this list is one the strip makes sense on
	bool index_desc;	// the list runs Z-A, so the strip does too
	// On a list by year the strip holds its years instead of the letters, and
	// this is how many: 0 on a list by name.
	int index_year_count;
	int index_years[INDEX_YEARS_MAX];	 // 0 for the rows without a year
	int index_year_rows[INDEX_YEARS_MAX]; // where each begins
	uint32_t index_wanted_at;
	uint32_t index_hint_at;
	// Where a press on the strip started, and whether it has turned out to be
	// the strip's rather than the page's. Until it has, nothing moves.
	lv_point_t index_press;
	bool index_engaged;

	// Selection mode, on the lists panel_selectable() allows: "Select" in a row's
	// menu starts it, taps then choose rows, and a strip over the list holds the
	// way out and what can be done with them.
	bool selecting;
	struct sel_item *sel;
	int sel_count;
	int sel_cap;
	lv_obj_t *sel_queue_btn;
	lv_obj_t *sel_fav_btn;
	lv_obj_t *sel_add_btn;
	lv_obj_t *sel_delete_btn; // when Music > Settings > Library allows it
	lv_obj_t *sel_unfav_btn;  // favourites only
	lv_obj_t *sel_unlist_btn; // a playlist only
	lv_obj_t *sel_close_btn;  // also the way out of arranging a playlist
} panel_t;

// A chosen row: where it was in the list, and what it stands for -- a track's
// path, or the name of an album or an artist.
struct sel_item {
	int index;
	char *key;
};

static panel_t panel_names;
static panel_t panel_tracks;
static void panel_layout(panel_t *p);
static void rows_rebind(panel_t *p);
// One artist's records: a name list like panel_names, on a screen of its own so
// it can sit between the artist list and an album's tracks.
static panel_t panel_artist_albums;

static lv_timer_t *thumb_timer;

// ---------------------------------------------------------------------------
// Ordering, remembered
//
// Per list kind, because "Z-A" is a decision about a particular list and not a
// mood: setting Albums to Z-A and finding Artists reversed too would be a
// surprise. Kept as one bitmask so it is one line of config rather than five.
// ---------------------------------------------------------------------------

static unsigned sort_desc_mask;
// Which lists run by when their files arrived rather than by name. Same shape
// as sort_desc_mask, and the two combine: "newest first" is by date, reversed.
static unsigned sort_added_mask;
// Which lists run by release year. Same shape again; a list is by year or by
// date or by name, never two of them, and the direction bit says which way.
static unsigned sort_year_mask;
// Set while a list is opened from the song that is on: it then begins at that
// song, or at the record it is on.
static bool start_on_playing;

static void panel_open(const char *title, library_list_t kind, library_filter_t filter, const char *filter_value);

// "Go to the current track": the five lists the Music page opens start at the
// row of whatever is playing. Off by default.
static bool go_to_current;

// Read on first use rather than in medialist_init(): the music
// settings page is built before it (see gui_init), so a switch built from it
// at init time would show the default rather than what the user chose, and then
// write that default back the first time it was touched.
static bool view_settings_loaded;

static void load_view_settings(void) {
	if (view_settings_loaded) {
		return;
	}
	view_settings_loaded = true;
	go_to_current = config_get_int("library", "go_to_current", 0) != 0;
}

bool medialist_go_to_current(void) {
	load_view_settings();
	return go_to_current;
}

void medialist_set_go_to_current(bool on) {
	load_view_settings();
	go_to_current = on;
	config_set_int("library", "go_to_current", on ? 1 : 0);
	config_save();
}

static bool sort_is_desc(library_list_t kind) { return (sort_desc_mask & (1u << (unsigned)kind)) != 0; }

static void sort_set_desc(library_list_t kind, bool desc) {
	if (desc) {
		sort_desc_mask |= 1u << (unsigned)kind;
	} else {
		sort_desc_mask &= ~(1u << (unsigned)kind);
	}
	config_set_int("library", "sort_desc", (long)sort_desc_mask);
	config_save();
}

static bool sort_is_added(library_list_t kind) { return (sort_added_mask & (1u << (unsigned)kind)) != 0; }

static void sort_set_added(library_list_t kind, bool added) {
	if (added) {
		sort_added_mask |= 1u << (unsigned)kind;
	} else {
		sort_added_mask &= ~(1u << (unsigned)kind);
	}
	config_set_int("library", "sort_added", (long)sort_added_mask);
	config_save();
}

static bool sort_is_year(library_list_t kind) { return (sort_year_mask & (1u << (unsigned)kind)) != 0; }

static void sort_set_year(library_list_t kind, bool year) {
	if (year) {
		sort_year_mask |= 1u << (unsigned)kind;
	} else {
		sort_year_mask &= ~(1u << (unsigned)kind);
	}
	config_set_int("library", "sort_year", (long)sort_year_mask);
	config_save();
}

// The lists that can run by date as well as by name: every track, every
// record, every artist and every album artist -- the last three by their
// newest file, so an artist with a new record comes up with it. Genres have no
// date worth going by, and a list inside one album or one artist is short
// enough, and ordered by disc, so that a date there would only scramble it.
static bool sort_can_date(library_list_t kind, library_filter_t filter) {
	return (kind == LIBRARY_LIST_TRACKS || kind == LIBRARY_LIST_ALBUMS || kind == LIBRARY_LIST_ARTISTS ||
			kind == LIBRARY_LIST_ALBUM_ARTISTS) &&
		   filter == LIBRARY_FILTER_NONE;
}

// The lists that can run by release year: every track and every record. An
// artist has no year of their own -- the first record and the last are both
// fair answers -- so the name lists stay out.
static bool sort_can_year(library_list_t kind, library_filter_t filter) {
	return (kind == LIBRARY_LIST_TRACKS || kind == LIBRARY_LIST_ALBUMS) && filter == LIBRARY_FILTER_NONE;
}

// The lists that always run by release date: an artist's records, and whatever
// came out in one year.
static bool sort_is_released(library_list_t kind, library_filter_t filter) {
	return (kind == LIBRARY_LIST_ALBUMS &&
			(filter == LIBRARY_FILTER_ARTIST || filter == LIBRARY_FILTER_ALBUM_ARTIST)) ||
		   ((kind == LIBRARY_LIST_ALBUMS || kind == LIBRARY_LIST_TRACKS) && filter == LIBRARY_FILTER_YEAR);
}

// The order a list is opened with, and whether the handle reads it backwards.
// Z-A and newest first are the ascending list read backwards; by year the
// database runs it either way itself, so the rows without a year stay at the
// end in both.
static void sort_order_for(library_list_t kind, library_filter_t filter, library_order_t *order, bool *desc) {
	bool reversed = sort_is_desc(kind);
	if (sort_is_released(kind, filter)) {
		*order = LIBRARY_ORDER_YEAR;
		*desc = false;
	} else if (sort_can_year(kind, filter) && sort_is_year(kind)) {
		*order = reversed ? LIBRARY_ORDER_YEAR_DESC : LIBRARY_ORDER_YEAR;
		*desc = false;
	} else if (sort_can_date(kind, filter) && sort_is_added(kind)) {
		*order = LIBRARY_ORDER_ADDED;
		*desc = reversed;
	} else {
		*order = LIBRARY_ORDER_DEFAULT;
		*desc = reversed;
	}
}

// ---------------------------------------------------------------------------
// model
// ---------------------------------------------------------------------------

static void model_clear(panel_t *p) {
	// Its own count, not p->count. They agree on a path-backed list and have
	// nothing to do with each other on a query-backed one, where entries is
	// NULL while p->count is a whole library -- which is a walk off the front
	// of a null pointer on the second list opened in the same panel.
	for (int i = 0; i < p->entries_count; i++) {
		free(p->entries[i].name);
		free(p->entries[i].path);
		free(p->entries[i].artist);
	}
	free(p->entries);
	p->entries = NULL;
	p->entries_count = 0;
	p->count = 0;

	library_index_close(p->ix);
	p->ix = NULL;
	p->window_first = -1;
	p->window_count = 0;
}

// ---------------------------------------------------------------------------
// Reading a row
//
// Every part of the page that draws or acts on a row goes through here, so
// neither backend is visible anywhere else. The strings belong to the panel and
// stay put only until the window next moves, which is why the callers that hold
// on to one copy it first.
// ---------------------------------------------------------------------------

static void index_rebuild(panel_t *p, bool enabled, bool descending);
static void row_drop_thumb(panel_t *p, row_t *row);

typedef struct {
	panel_t *panel;
	int filled;
} window_fill_t;

static bool window_fill_cb(const char *name, const char *path, const char *artist, void *user) {
	window_fill_t *fill = user;
	if (fill->filled >= WINDOW_ROWS) {
		return false;
	}
	winrow_t *row = &fill->panel->window[fill->filled++];
	snprintf(row->name, sizeof(row->name), "%s", name && name[0] ? name : tr("medialist_no_name"));
	row->has_path = path != NULL;
	snprintf(row->path, sizeof(row->path), "%s", path ? path : "");
	snprintf(row->artist, sizeof(row->artist), "%s", artist ? artist : "");
	return true;
}

// Row ids are only a promise until something rewrites the table, and a rescan
// or a card coming back rewrites all of them. The handle notices; this is what
// acts on it -- the same list, asked for again. Without it the page keeps a
// handle that hands out nothing and never recovers.
static void panel_refresh_stale(panel_t *p) {
	bool play_counts_changed =
		p->kind == LIBRARY_LIST_MOST_PLAYED && p->play_counts_rev != library_play_counts_revision();
	if (p->from_paths || !p->ix || (!library_index_stale(p->ix) && !play_counts_changed)) {
		return;
	}

	library_index_t *fresh =
		library_index_open(p->kind, p->filter, p->filter_value, p->list_order, p->list_desc);
	library_index_close(p->ix);
	p->ix = fresh;
	p->play_counts_rev = library_play_counts_revision();
	p->count = library_index_count(fresh);
	p->window_first = -1;
	p->window_count = 0;

	// The rows underneath may have moved, so every pooled row has to be bound
	// again, and the letters have to be counted again. A row that comes back
	// with the same file keeps its picture (row_bind).
	for (int i = 0; i < ROW_POOL; i++) {
		p->rows[i].index = -2;
	}
	panel_layout(p);
	index_rebuild(p, p->index_wanted, p->index_desc);
}

// Brings `index` into the cached band, reading a windowful around it. The band
// is placed a few rows before the wanted one so that scrolling back up does not
// refetch on every row.
static bool window_cover(panel_t *p, int index) {
	if (!p->ix || index < 0 || index >= p->count) {
		return false;
	}
	if (!p->window) {
		// Bought once per panel and kept: two of these for the life of the
		// process is seventy kilobytes, against an allocation per row bound.
		p->window = calloc(WINDOW_ROWS, sizeof(*p->window));
		if (!p->window) {
			return false;
		}
	}
	if (p->window_first >= 0 && index >= p->window_first && index < p->window_first + p->window_count) {
		return true;
	}

	int first = index - ROW_POOL;
	if (first < 0) {
		first = 0;
	}
	if (first + WINDOW_ROWS > p->count) {
		first = p->count - WINDOW_ROWS;
	}
	if (first < 0) {
		first = 0;
	}

	window_fill_t fill = {.panel = p, .filled = 0};
	library_index_window(p->ix, first, WINDOW_ROWS, window_fill_cb, &fill);
	p->window_first = first;
	p->window_count = fill.filled;
	return index >= first && index < first + fill.filled;
}

// The name of a row, and its path when it has one. False when the row is not
// there -- a stale handle, or an index past the end.
static bool row_at(panel_t *p, int index, const char **name_out, const char **path_out) {
	if (index < 0 || index >= p->count) {
		return false;
	}
	if (p->from_paths) {
		if (name_out) {
			*name_out = p->entries[index].name;
		}
		if (path_out) {
			*path_out = p->entries[index].path;
		}
		return true;
	}
	if (!window_cover(p, index)) {
		return false;
	}
	const winrow_t *row = &p->window[index - p->window_first];
	if (name_out) {
		*name_out = row->name;
	}
	if (path_out) {
		*path_out = row->has_path ? row->path : NULL;
	}
	return true;
}

// The artist the database gave a row, or NULL: a list of paths handed in has
// none, and neither has a row whose artist tag is empty.
static const char *row_artist_at(panel_t *p, int index) {
	if (p->from_paths) {
		return index >= 0 && index < p->count ? p->entries[index].artist : NULL;
	}
	if (index < 0 || index >= p->count || !window_cover(p, index)) {
		return NULL;
	}
	const char *artist = p->window[index - p->window_first].artist;
	return artist[0] ? artist : NULL;
}

// The same, copied out, for a caller that has to keep it across another read.
static bool row_path_copy(panel_t *p, int index, char *out, size_t size) {
	const char *path = NULL;
	if (!row_at(p, index, NULL, &path) || !path) {
		if (size > 0) {
			out[0] = '\0';
		}
		return false;
	}
	snprintf(out, size, "%s", path);
	return true;
}

typedef struct {
	panel_t *panel;
	int capacity;
} load_ctx_t;

static bool load_row_cb(const char *name, const char *path, const char *artist, void *user) {
	load_ctx_t *ctx = user;
	panel_t *p = ctx->panel;

	if (p->count >= MAX_ENTRIES) {
		return false;
	}

	if (p->count == ctx->capacity) {
		int grown = ctx->capacity ? ctx->capacity * 2 : 256;
		entry_t *bigger = realloc(p->entries, (size_t)grown * sizeof(entry_t));
		if (!bigger) {
			return false;
		}
		p->entries = bigger;
		ctx->capacity = grown;
	}

	p->entries[p->count].name = strdup(name && name[0] ? name : tr("medialist_no_name"));
	p->entries[p->count].path = path ? strdup(path) : NULL;
	p->entries[p->count].artist = artist && artist[0] ? strdup(artist) : NULL;
	if (!p->entries[p->count].name || (artist && artist[0] && !p->entries[p->count].artist)) {
		free(p->entries[p->count].name);
		free(p->entries[p->count].path);
		free(p->entries[p->count].artist);
		p->entries[p->count].name = NULL;
		p->entries[p->count].path = NULL;
		p->entries[p->count].artist = NULL;
		return false;
	}
	p->count++;
	p->entries_count = p->count;
	return true;
}

// ---------------------------------------------------------------------------
// rows, windowing and artwork (the browser's technique)
// ---------------------------------------------------------------------------

// The lists whose rows carry a cover: the records, and a list of paths handed in
// with a second line of its own.
static bool panel_covers(const panel_t *p) { return p->kind == LIBRARY_LIST_ALBUMS || p->from_paths; }

static int row_h(const panel_t *p) { return panel_covers(p) ? RECORD_H : SONG_H; }

// Where the list's own rows begin, and where the one at `index` is.
static int head_h(const panel_t *p) { return p->has_all ? RECORD_H : 0; }
static int row_y(const panel_t *p, int index) { return head_h(p) + index * row_h(p); }

static bool is_on_the_go(const panel_t *p) {
	return p->kind == LIBRARY_LIST_PLAYLIST && p->count > 0 && strcmp(p->playlist, PLAYLISTS_ON_THE_GO) == 0;
}

static int body_height(const panel_t *p) {
	return LV_MAX(row_y(p, p->count) + (is_on_the_go(p) ? 2 * SONG_H : 0), 1);
}

static int list_height(const panel_t *p) { return lv_obj_get_style_height(p->list, 0); }

// The rows give way to the scrollbar.
static int rows_w(const panel_t *p) {
	return (int)p->cfg->screen_width - (body_height(p) > list_height(p) ? THEME_IPOD_SCROLLBAR_W : 0);
}

static void extra_place(extra_t *x, bool shown, int y, int w) {
	if (!x->obj) {
		return;
	}
	lv_obj_set_hidden(x->obj, !shown);
	lv_obj_set_y(x->obj, y);
	lv_obj_set_width(x->obj, w);
}

// The canvas under the rows, and everything on it that is not one of them. For
// whenever the list has become longer or shorter.
static void panel_layout(panel_t *p) {
	int w = rows_w(p), foot = row_y(p, p->count);
	lv_obj_set_size(p->body, w, body_height(p));
	extra_place(&p->all, p->has_all, 0, w);
	extra_place(&p->save, is_on_the_go(p), foot, w);
	extra_place(&p->clear, is_on_the_go(p), foot + SONG_H, w);
	lv_obj_set_hidden(p->empty, p->count > 0 || p->has_all);
}

static int row_slot(panel_t *p, const row_t *row) { return p->slot_base + (int)(row - p->rows); }

// What a row shows before its cover arrives, or instead of it: a note on grey.
static void row_show_glyph(row_t *row) {
	lv_image_set_src(row->icon, &icon_music2);
	theme_icon_fit_scale(row->icon, &icon_music2, 24);
	lv_obj_set_style_image_recolor(row->icon, lv_color_hex(0x9aa1a8), 0);
	lv_obj_set_style_image_recolor_opa(row->icon, LV_OPA_COVER, 0);
}

// A cover must not be tinted, so the recolour the glyph relies on is switched
// off for as long as a picture is on the row -- the chosen row's white with it,
// which the glyph may have been given before the picture came.
static void row_show_cover(row_t *row, const lv_image_dsc_t *dsc) {
	lv_image_set_src(row->icon, dsc);
	lv_image_set_scale(row->icon, LV_SCALE_NONE);
	lv_obj_set_style_image_recolor_opa(row->icon, LV_OPA_TRANSP, 0);
	lv_obj_remove_state(row->icon, WHEEL_CHOSEN);
}

static void row_drop_thumb(panel_t *p, row_t *row) {
	coverloader_release(row_slot(p, row));

	if (row->has_thumb) {
		row_show_glyph(row); // stop pointing at the pixels before they go
		cover_free(&row->thumb);
		row->has_thumb = false;
	}

	row->thumb_requested = false;
	row->thumb_settled = false;
	row->thumb_path[0] = '\0';
}

// ---------------------------------------------------------------------------
// What is playing
//
// The song that is on has a speaker beside it. What is playing is kept here
// rather than asked per row: a row is bound on every scroll step, and this turns
// that into one string compare.
// ---------------------------------------------------------------------------

static char np_path[512];
static char np_album[256];
// The playing track's record as an Albums row names it -- the name and the key
// that tells same-named albums apart -- or empty when the file is not indexed.
static char np_album_value[300];
static char np_artist[256];
static char np_album_artist[256];
static char np_genre[128];
static char np_year[16];

static void np_cache_refresh(void) {
	device_state_t state;
	device_state_get(&state);

	snprintf(np_path, sizeof(np_path), "%s", state.current_file);
	snprintf(np_album, sizeof(np_album), "%s", state.metadata.album);
	snprintf(np_artist, sizeof(np_artist), "%s", state.metadata.artist);
	snprintf(np_album_artist, sizeof(np_album_artist), "%s", state.metadata.album_artist);
	snprintf(np_genre, sizeof(np_genre), "%s", state.metadata.genre);
	if (state.metadata.year > 0) {
		snprintf(np_year, sizeof(np_year), "%d", state.metadata.year);
	} else {
		np_year[0] = '\0';
	}
	if (!np_path[0] || !library_track_album_value(np_path, np_album_value, sizeof(np_album_value))) {
		np_album_value[0] = '\0';
	}

	// An album with no album-artist tag still belongs to its artist, which is
	// what the mark in Album artists is looked up by.
	if (!np_album_artist[0]) {
		snprintf(np_album_artist, sizeof(np_album_artist), "%s", np_artist);
	}
}

static bool entry_is_now_playing(panel_t *p, int index) {
	const char *path = NULL;
	return p->is_tracks && np_path[0] && row_at(p, index, NULL, &path) && path && strcmp(path, np_path) == 0;
}

// The texts of a row, as wide as what is at its right end leaves them.
static void row_fit(const panel_t *p, const row_t *row) {
	bool covers = panel_covers(p);
	int x = covers ? RECORD_TEXT_X : SONG_X;
	int right = covers ? RECORD_RIGHT : SONG_X;
	if (row->playing) {
		right = SPEAKER_RIGHT + 4;
	}
	if (p->selecting || p->reordering) {
		right = SONG_H;
	}
	lv_obj_set_width(row->label, rows_w(p) - right - x);
	lv_obj_set_width(row->detail, rows_w(p) - right - x);
}

static void row_update_playmark(panel_t *p, row_t *row) {
	bool playing = entry_is_now_playing(p, row->index);
	if (playing != row->playing) {
		row->playing = playing;
		row_fit(p, row);
		lv_obj_invalidate(row->button);
	}
}

static void panel_refresh_playmarks(panel_t *p) {
	for (int i = 0; i < ROW_POOL; i++) {
		row_update_playmark(p, &p->rows[i]);
	}
}

static void window_update(panel_t *p);

void medialist_notify_now_playing(void) {
	// Before the pages exist (the boot-time restore refreshes the player
	// before the GUI is finished) there is nothing to mark.
	if (!panel_names.rows[0].button) {
		return;
	}
	np_cache_refresh();
	if (panel_tracks.kind == LIBRARY_LIST_MOST_PLAYED && panel_tracks.ix &&
		panel_tracks.play_counts_rev != library_play_counts_revision()) {
		window_update(&panel_tracks);
	}
	panel_refresh_playmarks(&panel_names);
	panel_refresh_playmarks(&panel_tracks);
	panel_refresh_playmarks(&panel_artist_albums);
}

// ---------------------------------------------------------------------------
// Selection
// ---------------------------------------------------------------------------

static library_filter_t filter_for(library_list_t kind);

// The lists rows can be chosen on: tracks, albums, artists, album artists, a
// playlist, the favourites, the most played tracks, and years, read from the
// index. Not genres, and not a list handed in as paths.
static bool panel_selectable(const panel_t *p) {
	if (p->from_paths) {
		return false;
	}
	return p->kind == LIBRARY_LIST_TRACKS || p->kind == LIBRARY_LIST_ALBUMS || p->kind == LIBRARY_LIST_ARTISTS ||
		   p->kind == LIBRARY_LIST_ALBUM_ARTISTS || p->kind == LIBRARY_LIST_PLAYLIST ||
		   p->kind == LIBRARY_LIST_FAVOURITES || p->kind == LIBRARY_LIST_MOST_PLAYED ||
		   p->kind == LIBRARY_LIST_YEARS;
}

// What a row stands for in the selection: its position on a playlist, which
// can hold the same track twice; the track on the other track lists; the name
// on the rest. `buf` holds the position.
static const char *row_key(const panel_t *p, int index, const char *name, const char *path, char *buf,
						   size_t size) {
	if (p->kind == LIBRARY_LIST_PLAYLIST) {
		snprintf(buf, size, "#%d", index);
		return buf;
	}
	return p->is_tracks ? path : name;
}

static int sel_find(const panel_t *p, const char *key) {
	if (!key) {
		return -1;
	}
	for (int i = 0; i < p->sel_count; i++) {
		if (strcmp(p->sel[i].key, key) == 0) {
			return i;
		}
	}
	return -1;
}

static void row_update_selection(panel_t *p, row_t *row, const char *name, const char *path) {
	char buf[16];
	bool chosen = p->selecting && sel_find(p, row_key(p, row->index, name, path, buf, sizeof(buf))) >= 0;
	lv_obj_set_hidden(row->check, !chosen);
}

static void sel_clear(panel_t *p) {
	for (int i = 0; i < p->sel_count; i++) {
		free(p->sel[i].key);
	}
	free(p->sel);
	p->sel = NULL;
	p->sel_count = 0;
	p->sel_cap = 0;
}

static void show_if(lv_obj_t *obj, bool show) {
	if (show) {
		lv_obj_set_hidden(obj, false);
	} else {
		lv_obj_set_hidden(obj, true);
	}
}

// Whether a selection on this list may delete the tracks it holds. The option
// is off until it is turned on in Music > Settings > Library, and only a list
// of tracks can be deleted from: a row that stands for an album or an artist is
// not a file.
static bool panel_can_delete(const panel_t *p) {
	return p->is_tracks && musicsettings_allow_delete();
}

// Selection mode's buttons, four on every list: the queue first, close last,
// and in between what fits the list. A playlist trades "add to a playlist" for
// "take out of this one", the favourites trade the star for its removal.
static void sel_buttons_show(panel_t *p, bool on) {
	bool playlist = p->kind == LIBRARY_LIST_PLAYLIST;
	bool favourites = p->kind == LIBRARY_LIST_FAVOURITES;
	show_if(p->sel_queue_btn, on);
	show_if(p->sel_fav_btn, on && !favourites);
	show_if(p->sel_add_btn, on && !playlist);
	show_if(p->sel_delete_btn, on && panel_can_delete(p));
	show_if(p->sel_unfav_btn, on && favourites);
	show_if(p->sel_unlist_btn, on && playlist);
	show_if(p->sel_close_btn, on);
}

// The strip comes between the title bar and the list, and takes its height from
// the list's.
static void strip_show(panel_t *p) {
	bool on = p->selecting || p->reordering;
	sel_buttons_show(p, p->selecting);
	show_if(p->sel_close_btn, on);
	lv_obj_set_hidden(p->strip, !on);
	int top = IPODBAR_H + (on ? STRIP_H : 0);
	lv_obj_set_y(p->list, top);
	lv_obj_set_height(p->list, (int)p->cfg->screen_height - top);
	panel_layout(p);
	rows_rebind(p);
}

static void selection_stop(panel_t *p) {
	if (!p->selecting) {
		return;
	}
	p->selecting = false;
	sel_clear(p);
	strip_show(p);
}

static void selection_start(panel_t *p) {
	if (p->selecting) {
		return;
	}
	p->selecting = true;
	strip_show(p);
}

// Chooses the row at `index`, or lets it go. Letting go of the last one leaves
// the mode.
static void selection_toggle(panel_t *p, row_t *row, int index) {
	const char *name = NULL, *path = NULL;
	if (!row_at(p, index, &name, &path)) {
		return;
	}
	char buf[16];
	const char *key = row_key(p, index, name, path, buf, sizeof(buf));
	if (!key || !key[0]) {
		return;
	}

	int at = sel_find(p, key);
	if (at >= 0) {
		free(p->sel[at].key);
		p->sel[at] = p->sel[--p->sel_count];
		if (p->sel_count == 0) {
			selection_stop(p);
			return;
		}
	} else {
		if (p->sel_count == p->sel_cap) {
			int cap = p->sel_cap ? p->sel_cap * 2 : 16;
			struct sel_item *grown = realloc(p->sel, (size_t)cap * sizeof(*grown));
			if (!grown) {
				return;
			}
			p->sel = grown;
			p->sel_cap = cap;
		}
		char *copy = strdup(key);
		if (!copy) {
			return;
		}
		p->sel[p->sel_count].index = index;
		p->sel[p->sel_count].key = copy;
		p->sel_count++;
	}
	if (row) {
		row_update_selection(p, row, name, path);
	}
}

static row_t *row_of_button(panel_t *p, lv_obj_t *button) {
	for (int i = 0; i < ROW_POOL; i++) {
		if (p->rows[i].button == button) {
			return &p->rows[i];
		}
	}
	return NULL;
}

static void row_menu_open(panel_t *p, lv_obj_t *anchor, int index);

// A song or a record held is asked what to do with it. While rows are being
// chosen a long press chooses like a tap.
static void row_long_pressed_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	if (ipodmenu_is_swipe() || p->reordering) {
		return;
	}
	lv_obj_t *obj = lv_event_get_current_target(e);
	row_t *row = row_of_button(p, obj);
	if (row && (row->index < 0 || row->index >= p->count)) {
		return;
	}

	// The lift that ends this press would otherwise arrive as a tap.
	lv_indev_t *indev = lv_indev_active();
	if (indev) {
		lv_indev_wait_release(indev);
	}
	if (!p->selecting) {
		row_menu_open(p, obj, row ? row->index : -1);
	} else if (row) {
		selection_toggle(p, row, row->index);
	}
}

static void reorder_done(panel_t *p);

static void sel_close_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	if (p->reordering) {
		reorder_done(p);
	} else {
		selection_stop(p);
	}
}

static int sel_by_index(const void *a, const void *b) {
	const struct sel_item *x = a, *y = b;
	return (x->index > y->index) - (x->index < y->index);
}

// The paths gathered for "add to playlist", in the order they go in.
typedef struct {
	char **paths;
	int count;
	int cap;
} path_list_t;

#define SELECTION_MAX_TRACKS 20000

static bool path_list_add(path_list_t *l, const char *path) {
	if (!path || !path[0] || l->count >= SELECTION_MAX_TRACKS) {
		return l->count < SELECTION_MAX_TRACKS;
	}
	if (l->count == l->cap) {
		int cap = l->cap ? l->cap * 2 : 64;
		char **grown = realloc(l->paths, (size_t)cap * sizeof(*grown));
		if (!grown) {
			return false;
		}
		l->paths = grown;
		l->cap = cap;
	}
	char *copy = strdup(path);
	if (!copy) {
		return false;
	}
	l->paths[l->count++] = copy;
	return true;
}

static bool collect_path_cb(const char *name, const char *path, const char *artist, void *user) {
	(void)name;
	(void)artist;
	return path_list_add(user, path);
}

static void path_list_free(path_list_t *l) {
	for (int i = 0; i < l->count; i++) {
		free(l->paths[i]);
	}
	free(l->paths);
	l->paths = NULL;
	l->count = l->cap = 0;
}

// Positions into a path list, sorted by path, for finding the repeats.
static char **dedupe_base;
static int dedupe_cmp(const void *a, const void *b) {
	int x = *(const int *)a, y = *(const int *)b;
	int c = strcmp(dedupe_base[x], dedupe_base[y]);
	return c ? c : (x > y) - (x < y);
}

// Drops every path already seen earlier in the list, keeping the order.
static void path_list_dedupe(path_list_t *l) {
	if (l->count < 2) {
		return;
	}
	int *order = malloc((size_t)l->count * sizeof(*order));
	bool *drop = calloc((size_t)l->count, sizeof(*drop));
	if (!order || !drop) {
		free(order);
		free(drop);
		return;
	}
	for (int i = 0; i < l->count; i++) {
		order[i] = i;
	}
	dedupe_base = l->paths;
	qsort(order, (size_t)l->count, sizeof(*order), dedupe_cmp);
	for (int i = 1; i < l->count; i++) {
		if (strcmp(l->paths[order[i]], l->paths[order[i - 1]]) == 0) {
			drop[order[i]] = true; // the later of the two, since ties sort by position
		}
	}
	int kept = 0;
	for (int i = 0; i < l->count; i++) {
		if (drop[i]) {
			free(l->paths[i]);
		} else {
			l->paths[kept++] = l->paths[i];
		}
	}
	l->count = kept;
	free(order);
	free(drop);
}

// The tracks behind the chosen rows, in list order, without repeats: the rows
// themselves on a track list; on the others, each album's tracks in its running
// order, each artist's gathered by record. Leaves the mode.
static void sel_gather(panel_t *p, path_list_t *list) {
	qsort(p->sel, (size_t)p->sel_count, sizeof(*p->sel), sel_by_index);

	for (int i = 0; i < p->sel_count; i++) {
		if (p->kind == LIBRARY_LIST_PLAYLIST) {
			char path[512];
			if (row_path_copy(p, p->sel[i].index, path, sizeof(path)) && !path_list_add(list, path)) {
				break;
			}
			continue;
		}
		if (p->is_tracks) {
			if (!path_list_add(list, p->sel[i].key)) {
				break;
			}
			continue;
		}
		library_order_t order = p->kind == LIBRARY_LIST_ALBUMS ? LIBRARY_ORDER_DEFAULT : LIBRARY_ORDER_ALBUM;
		library_index_t *ix = library_index_open(LIBRARY_LIST_TRACKS, filter_for(p->kind), p->sel[i].key, order, false);
		int total = library_index_count(ix);
		bool more = true;
		for (int first = 0; first < total && more; first += 256) {
			int want = total - first < 256 ? total - first : 256;
			int got = library_index_window(ix, first, want, collect_path_cb, list);
			more = got == want && list->count < SELECTION_MAX_TRACKS;
		}
		library_index_close(ix);
	}
	path_list_dedupe(list);
	selection_stop(p);
}

static void sel_add_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	if (!p || !p->selecting || p->sel_count == 0) {
		return;
	}
	path_list_t list = {NULL, 0, 0};
	sel_gather(p, &list);
	if (list.count == 0) {
		gui_notify_popup("playlist_cannot_add_the_tracks");
	} else {
		playlistpage_add_tracks((const char *const *)list.paths, list.count);
	}
	path_list_free(&list);
}

// Each track right after the one playing, the first chosen first -- see
// playlist_insert_next() -- and the queue on disk written now rather than at
// the next track change.
static void sel_queue_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	if (!p || !p->selecting || p->sel_count == 0) {
		return;
	}
	path_list_t list = {NULL, 0, 0};
	sel_gather(p, &list);
	int queued = 0;
	for (int i = 0; i < list.count; i++) {
		queued += playlist_insert_next(list.paths[i]) ? 1 : 0;
	}
	if (queued > 0) {
		device_state_queue_changed();
		toast_success(queued == 1 ? "added_to_the_queue" : "queue_tracks_added");
	} else {
		gui_notify_popup("playlist_cannot_add_the_tracks");
	}
	path_list_free(&list);
}

static void sel_fav_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	if (!p || !p->selecting || p->sel_count == 0) {
		return;
	}
	path_list_t list = {NULL, 0, 0};
	sel_gather(p, &list);
	if (list.count == 0) {
		gui_notify_popup("favourites_cannot_add_the_tracks");
	} else {
		playlistpage_add_favourites((const char *const *)list.paths, list.count);
	}
	path_list_free(&list);
}

static void window_update(panel_t *p);

// Taking rows out of the list on screen. Asked first: a slip of the finger on a
// selection of fifty is fifty tracks to find again.
static panel_t *remove_panel;
static int *remove_positions; // a playlist: positions in the list
static char **remove_paths;	  // the favourites: the tracks
static int remove_count;

static void remove_pending_free(void) {
	for (int i = 0; remove_paths && i < remove_count; i++) {
		free(remove_paths[i]);
	}
	free(remove_paths);
	free(remove_positions);
	remove_paths = NULL;
	remove_positions = NULL;
	remove_count = 0;
	remove_panel = NULL;
}

static void remove_confirmed(void *user) {
	(void)user;
	panel_t *p = remove_panel;
	if (!p || remove_count == 0) {
		remove_pending_free();
		return;
	}
	int removed = 0;
	if (remove_positions) {
		removed = playlists_remove_positions(p->playlist, remove_positions, remove_count);
	} else {
		removed = library_fav_remove_many((const char *const *)remove_paths, remove_count);
	}
	int wanted = remove_count;
	remove_pending_free();

	// The index behind the list has moved on; the list follows it.
	panel_refresh_stale(p);
	window_update(p);

	if (removed == wanted) {
		toast_success(removed == 1 ? "medialist_track_removed" : "medialist_tracks_removed");
	} else if (removed > 0) {
		toast_error("medialist_some_tracks_not_removed");
	} else {
		gui_notify_popup("medialist_remove_failed");
	}
}

static void sel_remove_ask(panel_t *p) {
	if (!p || !p->selecting || p->sel_count == 0) {
		return;
	}
	remove_pending_free();
	qsort(p->sel, (size_t)p->sel_count, sizeof(*p->sel), sel_by_index);

	int n = p->sel_count;
	if (p->kind == LIBRARY_LIST_PLAYLIST) {
		remove_positions = malloc((size_t)n * sizeof(*remove_positions));
		for (int i = 0; remove_positions && i < n; i++) {
			remove_positions[remove_count++] = p->sel[i].index;
		}
	} else {
		remove_paths = calloc((size_t)n, sizeof(*remove_paths));
		for (int i = 0; remove_paths && i < n; i++) {
			remove_paths[remove_count] = strdup(p->sel[i].key);
			if (remove_paths[remove_count]) {
				remove_count++;
			}
		}
	}
	bool playlist = p->kind == LIBRARY_LIST_PLAYLIST;
	selection_stop(p);
	if (remove_count == 0) {
		remove_pending_free();
		return;
	}
	remove_panel = p;

	char message[96];
	if (remove_count == 1) {
		snprintf(message, sizeof(message), "%s", tr("selection_one_track"));
	} else {
		snprintf(message, sizeof(message), tr("selection_tracks_count"), remove_count);
	}
	confirm_show(playlist ? "medialist_remove_from_playlist_2" : "remove_from_favourites_2", message, "remove",
				 remove_confirmed, NULL);
}

static void sel_unlist_cb(lv_event_t *e) { sel_remove_ask(lv_event_get_user_data(e)); }

static void sel_unfav_cb(lv_event_t *e) { sel_remove_ask(lv_event_get_user_data(e)); }

// ---------------------------------------------------------------------------
// Deleting tracks from the card
//
// Off unless it is turned on in Music > Settings > Library, and offered only
// on a list of tracks: those are the rows that name a file. Asked first with
// the number of files in the question, because this is the one action in the
// lists that cannot be undone -- a star can be put back, a playlist entry
// re-added, a deleted recording cannot.
//
// The files go, and then their rows do: the index would otherwise keep
// answering with tracks that are not on the card until the next Detect
// changes, which is exactly the list the user has just cleaned.
// ---------------------------------------------------------------------------

static panel_t *delete_panel;
static char **delete_paths;
static int delete_count;

static void delete_pending_free(void) {
	for (int i = 0; delete_paths && i < delete_count; i++) {
		free(delete_paths[i]);
	}
	free(delete_paths);
	delete_paths = NULL;
	delete_count = 0;
	delete_panel = NULL;
}

// A file this player may delete: on the card it was given, and a file rather
// than one track of a cue sheet -- "sheet.cue?track=3" is not a path to unlink,
// and the sheet it belongs to is somebody else's selection.
static bool deletable_path(const char *path) {
	if (!path || !path[0] || strstr(path, "?track=")) {
		return false;
	}
	const char *root = playlist_card_root();
	if (!root || !root[0]) {
		return false;
	}
	size_t len = strlen(root);
	return strncmp(path, root, len) == 0 && path[len] == '/';
}

static void delete_confirmed(void *user) {
	(void)user;
	panel_t *p = delete_panel;
	int asked = delete_count;
	int deleted = 0;

	char **gone = asked > 0 ? calloc((size_t)asked, sizeof(*gone)) : NULL;
	for (int i = 0; gone && i < delete_count; i++) {
		if (deletable_path(delete_paths[i]) && unlink(delete_paths[i]) == 0) {
			gone[deleted++] = delete_paths[i];
		}
	}
	if (deleted > 0) {
		library_remove_tracks((const char *const *)gone, deleted);
	}
	free(gone);
	delete_pending_free();

	if (p) {
		// The index moved under the list: everything the rows stand for is
		// read again, and the ones that went are gone from it.
		panel_refresh_stale(p);
		window_update(p);
	}

	if (deleted == asked && asked > 0) {
		toast_success(deleted == 1 ? "medialist_track_deleted" : "medialist_tracks_deleted");
	} else if (deleted > 0) {
		toast_error("medialist_some_tracks_not_deleted");
	} else {
		gui_notify_popup("medialist_cannot_delete_the_tracks");
	}
}

static void sel_delete_ask(panel_t *p) {
	if (!p || !p->selecting || p->sel_count == 0 || !panel_can_delete(p)) {
		return;
	}

	delete_pending_free();
	qsort(p->sel, (size_t)p->sel_count, sizeof(*p->sel), sel_by_index);
	delete_paths = calloc((size_t)p->sel_count, sizeof(*delete_paths));
	if (!delete_paths) {
		return;
	}
	for (int i = 0; i < p->sel_count; i++) {
		char path[512];
		if (row_path_copy(p, p->sel[i].index, path, sizeof(path)) && path[0]) {
			delete_paths[delete_count] = strdup(path);
			if (delete_paths[delete_count]) {
				delete_count++;
			}
		}
	}

	selection_stop(p);
	if (delete_count == 0) {
		delete_pending_free();
		return;
	}
	delete_panel = p;

	// The count in the message and the warning after it, because the title is
	// one line and "Delete from the card?" on its own does not say how much.
	char count[96];
	if (delete_count == 1) {
		snprintf(count, sizeof(count), "%s", tr("selection_one_track"));
	} else {
		snprintf(count, sizeof(count), tr("selection_tracks_count"), delete_count);
	}
	char message[320];
	snprintf(message, sizeof(message), "%s. %s", count, tr("medialist_delete_note"));
	confirm_show("medialist_delete_from_card", message, "delete", delete_confirmed, NULL);
}

static void sel_delete_cb(lv_event_t *e) { sel_delete_ask(lv_event_get_user_data(e)); }

static void row_bind(panel_t *p, row_t *row, int index) {
	if (row->index == index) {
		return;
	}

	const char *name = NULL;
	const char *path = NULL;
	bool found = index >= 0 && index < p->count && row_at(p, index, &name, &path);

	// The same file as before -- the list read again under the row, or the row
	// back where it was -- keeps its picture, or the request already made for
	// it, rather than being emptied and loaded again.
	if (!found || !path || !row->thumb_path[0] || strcmp(path, row->thumb_path) != 0) {
		row_drop_thumb(p, row);
	}
	row->index = index;

	if (!found) {
		// Past the end, or the handle went stale under the list, or the row is
		// gone. Hiding the row is what a reload will fix; drawing a neighbour's
		// name would not look like a fault at all.
		lv_obj_set_hidden(row->button, true);
		return;
	}

	lv_obj_set_hidden(row->button, false);

	bool covers = panel_covers(p);
	lv_obj_set_size(row->button, rows_w(p), row_h(p));
	lv_obj_set_pos(row->button, 0, row_y(p, index));

	// An album row is named by its value -- name and key, see library.h -- and
	// only the name is for reading.
	char shown[sizeof(((winrow_t *)0)->name)];
	char decorated[sizeof(shown) + sizeof(EXPLICIT_MARK)];
	library_album_title(name, shown, sizeof(shown));
	// A track wears the marker from its own advisory tag; an album from any
	// one of its tracks. The undecorated name stays what the menu, the
	// filters and the queue use.
	bool marked = p->is_tracks ? library_track_explicit(path)
							   : (p->kind == LIBRARY_LIST_ALBUMS && library_album_explicit(name));
	explicit_decorate(decorated, sizeof(decorated), shown, marked);
	lv_label_set_text(row->label, decorated);

	// Under an artist's record how many songs it has, under any other whose it is.
	char count[48];
	const char *detail = NULL;
	if (p->kind == LIBRARY_LIST_ALBUMS && sort_is_released(p->kind, p->filter) && p->filter != LIBRARY_FILTER_YEAR) {
		int songs = library_album_track_count(name);
		snprintf(count, sizeof(count), tr(songs == 1 ? "one_song" : "songs_count"), songs);
		detail = count;
	} else if (covers) {
		detail = row_artist_at(p, index);
	}
	lv_label_set_text(row->detail, detail ? detail : "");
	lv_obj_set_hidden(row->detail, !detail);
	ipodbar_place(row->label, &font_ipod_row, covers ? RECORD_TEXT_X : SONG_X,
				  !covers ? SONG_BASE : detail ? RECORD_NAME_BASE : RECORD_ALONE_BASE);

	lv_obj_set_hidden(row->icon, !covers);
	if (row->has_thumb) {
		row_show_cover(row, &row->thumb.dsc);
	} else {
		row_show_glyph(row);
	}
	row->playing = entry_is_now_playing(p, index);
	row_fit(p, row);
	if (row->grip) {
		lv_obj_set_hidden(row->grip, !p->reordering);
	}
	row_update_selection(p, row, name, path);
	lv_obj_invalidate(row->button);
}

// Every row bound again in place, for what changes a row's shape and not its
// entry. The same file keeps its picture.
static void rows_rebind(panel_t *p) {
	for (int i = 0; i < ROW_POOL; i++) {
		p->rows[i].index = -2;
	}
	window_update(p);
}

// Requests artwork for the visible rows and collects what the worker has
// finished. Same loop as the browser's thumbs_update.
static void thumbs_update(panel_t *p) {
	if (!panel_covers(p)) {
		return; // a picture nobody would see
	}

	bool anything_pending = false;

	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &p->rows[i];
		if (row->index < 0 || row->index >= p->count || row->thumb_settled) {
			continue;
		}

		const char *source = NULL;
		if (!row_at(p, row->index, NULL, &source)) {
			// The list went stale under the row: the next window_update() reads
			// it again and binds the row anew. Not "no artwork".
			if (!p->from_paths && library_index_stale(p->ix)) {
				anything_pending = true;
				continue;
			}
			row->thumb_settled = true;
			continue;
		}
		if (!source) {
			row->thumb_settled = true; // nothing to load art from
			continue;
		}

		if (!row->thumb_requested) {
			coverloader_request(row_slot(p, row), source, RECORD_H);
			row->thumb_requested = true;
			snprintf(row->thumb_path, sizeof(row->thumb_path), "%s", source);
		}

		bool finished = false;
		cover_image_t image;
		if (coverloader_take(row_slot(p, row), &image, &finished)) {
			row->thumb = image;
			row->has_thumb = true;
			row->thumb_settled = true;
			row_show_cover(row, &row->thumb.dsc);
		} else if (finished) {
			row->thumb_settled = true; // no artwork in this file
		} else {
			anything_pending = true;
		}
	}

	if (anything_pending) {
		lv_timer_resume(thumb_timer);
	}
}

static void thumb_timer_cb(lv_timer_t *timer) {
	lv_timer_pause(timer); // thumbs_update resumes it while work is pending

	// Every panel that draws covers, the artist-records screen included: a panel
	// left out of this list asks the worker for its jackets and has nobody to
	// collect them, so its covers only appear when something else calls
	// window_update() by hand.
	//
	// window_update() rather than thumbs_update() alone, so a list that went
	// stale while its covers were loading is read again and finishes them.
	panel_t *const panels[] = {&panel_names, &panel_tracks, &panel_artist_albums};
	lv_obj_t *active = lv_screen_active();
	for (size_t i = 0; i < sizeof(panels) / sizeof(panels[0]); i++) {
		if (active == panels[i]->screen) {
			window_update(panels[i]);
			return;
		}
	}
}

static void window_update(panel_t *p) {
	panel_refresh_stale(p);

	if (p->count == 0) {
		for (int i = 0; i < ROW_POOL; i++) {
			row_bind(p, &p->rows[i], -1);
		}
		return;
	}

	int scroll = lv_obj_get_scroll_y(p->list);
	if (scroll < 0) {
		scroll = 0;
	}

	int first = (scroll - head_h(p)) / row_h(p) - 1; // one more above, for the wheel to step to
	if (first + ROW_POOL > p->count) {
		first = p->count - ROW_POOL;
	}
	if (first < 0) {
		first = 0;
	}

	// index -> widget index % ROW_POOL, so a one-step slide of the band
	// rebinds exactly one row instead of renaming all of them.
	for (int i = 0; i < ROW_POOL; i++) {
		int index = first + i;
		row_bind(p, &p->rows[index % ROW_POOL], index < p->count ? index : -1);
	}

	// row_bind() is a no-op when a row's index has not moved, so a row whose
	// *content* changed underneath it (the list reloaded to the same length,
	// a reorder) would keep the mark it was given last time. Re-deciding it
	// for the whole pool here is twelve string compares and makes the mark
	// self-correcting whatever route the list took to get here.
	panel_refresh_playmarks(p);

	thumbs_update(p);
}

void medialist_refresh_visible(void) {
	panel_t *const panels[] = {&panel_names, &panel_tracks, &panel_artist_albums};
	lv_obj_t *active = lv_screen_active();
	for (size_t i = 0; i < sizeof(panels) / sizeof(panels[0]); i++) {
		if (panels[i]->rows[0].button && active == panels[i]->screen) {
			window_update(panels[i]);
			return;
		}
	}
}

// Takes one entry out of the model and lays the list out again. Used when the
// user removes the thing a row stands for -- a favourite, a playlist entry --
// so the row goes at once instead of at the next visit to the page. Reloading
// the whole list would work too, but it loses the scroll position and throws
// away every thumbnail already decoded.
static void model_remove(panel_t *p, int index) {
	if (index < 0 || index >= p->count) {
		return;
	}

	// Only a list of paths gets here. A query-backed one is rebuilt instead:
	// everything that can take a row out of one (unstarring, for now) moves row
	// ids as it does so, which the handle notices and panel_refresh_stale acts
	// on -- and the caller runs that first.
	if (!p->from_paths) {
		return;
	}

	free(p->entries[index].name);
	free(p->entries[index].path);
	memmove(&p->entries[index], &p->entries[index + 1], (size_t)(p->count - index - 1) * sizeof(entry_t));
	p->count--;
	p->entries_count = p->count;

	// Every pooled row now stands for a different entry, so none of them may
	// keep the artwork or the index it had.
	for (int i = 0; i < ROW_POOL; i++) {
		row_drop_thumb(p, &p->rows[i]);
		p->rows[i].index = -2;
	}

	panel_layout(p);
	window_update(p);
}

// ---------------------------------------------------------------------------
// the A-Z strip
// ---------------------------------------------------------------------------

static const char *const INDEX_TEXT[INDEX_BUCKETS] = {"#", "A", "B", "C", "D", "E", "F", "G", "H", "I",
													  "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S",
													  "T", "U", "V", "W", "X", "Y", "Z", "\xE2\x80\xA6"};


// How many letters a strip `bar_height` tall can print without the column
// growing past it.  On the 240x320 panel the strip holds about fourteen of the
// twenty-eight buckets: laying out all of them makes the column overflow the
// bar -- flex has no negative gaps -- so the lower letters are drawn outside
// it or clipped, and the press mapping, which asks the labels where they are,
// answers the bottom of the strip with the wrong letter.
static int index_letters_that_fit(int bar_height) {
	int line = lv_font_get_line_height(&font_ui_14);
	if (line <= 0) {
		return INDEX_BUCKETS;
	}
	int fits = (bar_height - 2 * INDEX_BAR_PAD_V) / line;
	if (fits >= INDEX_BUCKETS) {
		return INDEX_BUCKETS;
	}
	return fits < 2 ? 2 : fits;
}

// The bucket the i-th of `shown` labels stands for: the two ends are always
// '#' and the past-Z bucket, the rest are spread evenly between them.  The
// buckets with no label of their own stay reachable -- see index_go_at().
static int index_label_slot(int i, int shown) {
	if (shown >= INDEX_BUCKETS) {
		return i;
	}
	if (shown < 2) {
		return 0;
	}
	return (i * (INDEX_BUCKETS - 1) + (shown - 1) / 2) / (shown - 1);
}

static void index_show_bar(panel_t *p, bool shown) {
	if (!p->index_bar) {
		return;
	}
	if (shown) {
		lv_obj_set_hidden(p->index_bar, false);
		lv_obj_move_foreground(p->index_bar);
	} else {
		lv_obj_set_hidden(p->index_bar, true);
	}
}

// The strip is wanted: a finger is on it, or on the scrollbar. Called often, so
// it only notes the moment; the timer takes it away again.
static void index_flash(panel_t *p) {
	if (!p->index_enabled) {
		return;
	}
	p->index_wanted_at = lv_tick_get();
	if (p->index_bar && lv_obj_is_hidden(p->index_bar)) {
		index_show_bar(p, true);
	}
}

static void index_hint_show(panel_t *p, int slot) {
	if (!p->index_hint) {
		return;
	}
	int bucket = p->index_desc ? INDEX_BUCKETS - 1 - slot : slot;
	lv_label_set_text(p->index_hint_label, INDEX_TEXT[bucket]);
	lv_obj_set_hidden(p->index_hint, false);
	lv_obj_move_foreground(p->index_hint);
	p->index_hint_at = lv_tick_get();
}

static bool index_by_year(const panel_t *p) {
	return !p->from_paths && (p->list_order == LIBRARY_ORDER_YEAR || p->list_order == LIBRARY_ORDER_YEAR_DESC);
}

// The year the i-th of the strip's labels stands for: one each while they fit,
// and spread evenly over the years, both ends included, when they do not.
static int index_year_slot(const panel_t *p, int i) {
	int count = p->index_year_count;
	if (count <= p->index_shown || p->index_shown < 2) {
		return i;
	}
	return (i * (count - 1) + (p->index_shown - 1) / 2) / (p->index_shown - 1);
}

// The strip of a list by year. The years are printed by their last two digits,
// which is what its width holds; the card in the middle says them in full.
static void index_rebuild_years(panel_t *p) {
	p->index_year_count = library_index_year_starts(p->ix, p->index_years, p->index_year_rows, INDEX_YEARS_MAX);
	if (p->index_year_count < 2) {
		p->index_enabled = false; // nowhere to jump to
		return;
	}
	for (int i = 0; i < p->index_shown; i++) {
		bool used = i < p->index_year_count;
		lv_obj_set_hidden(p->index_letters[i], !used);
		if (used) {
			int year = p->index_years[index_year_slot(p, i)];
			if (year > 0) {
				lv_label_set_text_fmt(p->index_letters[i], "%02d", year % 100);
			} else {
				lv_label_set_text(p->index_letters[i], "-");
			}
		}
	}
}

// Rebuilds the letter -> row map from the model, and decides whether this list
// gets a strip at all.
static void index_rebuild_map(panel_t *p, bool enabled, bool descending) {
	p->index_enabled = enabled && p->count >= INDEX_MIN_ROWS;
	p->index_desc = descending;

	if (!p->index_bar) {
		return;
	}

	index_show_bar(p, false);
	if (p->index_hint) {
		lv_obj_set_hidden(p->index_hint, true);
	}

	if (!p->index_enabled) {
		return;
	}

	bool by_year = index_by_year(p);
	p->index_year_count = 0;
	if (p->index_hint_label) {
		// Four digits do not fit the card at the letters' size.
		lv_obj_set_style_text_font(p->index_hint_label, by_year ? &font_ui_32 : &font_ui_64_bold, 0);
	}
	if (by_year) {
		index_rebuild_years(p);
		return;
	}
	for (int i = 0; i < p->index_shown; i++) {
		lv_obj_set_hidden(p->index_letters[i], false);
	}

	// Where each letter's rows begin.
	//
	// Taken from the counts the handle keeps as it goes past (see
	// library_index_open): the first row of a bucket is the sum of the ones
	// before it. That holds only because bucket order and collation order are
	// the same thing: '#' covers the groups the collation files above A, A-Z is
	// Latin folded to its first letter, and the last bucket is everything filed
	// below Z.
	//
	// A list of paths has no handle and no counts, so it walks its own names --
	// those lists are a playlist long, not a library long.
	int first[INDEX_BUCKETS];
	for (int i = 0; i < INDEX_BUCKETS; i++) {
		first[i] = -1;
	}

	int counts[LIBRARY_INDEX_BUCKETS];
	if (!p->from_paths && library_index_buckets(p->ix, counts)) {
		int seen = 0;
		for (int bucket = 0; bucket < INDEX_BUCKETS; bucket++) {
			if (counts[bucket] > 0) {
				// Ascending, the bucket starts after everything before it.
				// Descending, the list is the same rows read from the other
				// end, so it starts that far from the bottom.
				first[bucket] = descending ? p->count - seen - counts[bucket] : seen;
				seen += counts[bucket];
			}
		}
	} else if (p->from_paths) {
		for (int i = 0; i < p->entries_count; i++) {
			int bucket = library_index_slot(library_index_letter(p->entries[i].name));
			if (first[bucket] < 0) {
				first[bucket] = i;
			}
		}
	} else {
		// No trustworthy counts: better no strip than one that lands on the
		// wrong rows.
		p->index_enabled = false;
		return;
	}

	// Top to bottom on screen, which is the alphabet turned round on a Z-A
	// list. The label texts follow the same order, so the strip always reads
	// the way the list under it runs.
	for (int slot = 0; slot < INDEX_BUCKETS; slot++) {
		int bucket = descending ? INDEX_BUCKETS - 1 - slot : slot;
		p->index_row[slot] = first[bucket];
	}
	for (int i = 0; i < p->index_shown; i++) {
		int slot = p->index_slot_of[i];
		int bucket = descending ? INDEX_BUCKETS - 1 - slot : slot;
		lv_label_set_text(p->index_letters[i], INDEX_TEXT[bucket]);
	}


	// A letter nothing starts with still has to answer: it lands on the first
	// row of the next letter that does, which is where those rows would be.
	// The ones past the last letter in use fall back to the previous.
	int next = -1;
	for (int slot = INDEX_BUCKETS - 1; slot >= 0; slot--) {
		if (p->index_row[slot] >= 0) {
			next = p->index_row[slot];
		} else {
			p->index_row[slot] = next;
		}
	}
	int previous = -1;
	for (int slot = 0; slot < INDEX_BUCKETS; slot++) {
		if (p->index_row[slot] >= 0) {
			previous = p->index_row[slot];
		} else {
			p->index_row[slot] = previous;
		}
	}
}

static void index_rebuild(panel_t *p, bool enabled, bool descending) {
	index_rebuild_map(p, enabled, descending);
	if (p->index_grip) {
		lv_obj_set_hidden(p->index_grip, !p->index_enabled);
	}
}

static void index_scroll_to_row(panel_t *p, int row) {
	lv_obj_scroll_to_y(p->list, row_y(p, row), LV_ANIM_OFF);
	p->saved_scroll = lv_obj_get_scroll_y(p->list);
	window_update(p);
}

static void index_go(panel_t *p, int slot) {
	if (slot < 0) {
		slot = 0;
	}
	if (slot >= INDEX_BUCKETS) {
		slot = INDEX_BUCKETS - 1;
	}

	index_hint_show(p, slot); // the letter shows even where there are no rows

	int row = p->index_row[slot];
	if (row < 0) {
		return;
	}

	index_scroll_to_row(p, row);
}

// The same for a list by year: the year under the finger, in the middle of the
// screen, and the first row of it at the top of the list.
static void index_go_year_at(panel_t *p, lv_point_t point) {
	int count = p->index_year_count;
	int slot = 0;
	if (count <= p->index_shown) {
		// Every year has its label: the nearest one.
		int best = INT32_MAX;
		for (int i = 0; i < count; i++) {
			lv_area_t area;
			lv_obj_get_coords(p->index_letters[i], &area);
			int distance = LV_ABS(point.y - (area.y1 + area.y2) / 2);
			if (distance < best) {
				best = distance;
				slot = i;
			}
		}
	} else {
		lv_area_t top_area;
		lv_area_t bottom_area;
		lv_obj_get_coords(p->index_letters[0], &top_area);
		lv_obj_get_coords(p->index_letters[p->index_shown - 1], &bottom_area);
		int span = bottom_area.y2 - top_area.y1;
		slot = span > 0 ? (point.y - top_area.y1) * count / span : 0;
		slot = LV_CLAMP(0, slot, count - 1);
	}

	if (p->index_hint && p->index_hint_label) {
		if (p->index_years[slot] > 0) {
			lv_label_set_text_fmt(p->index_hint_label, "%d", p->index_years[slot]);
		} else {
			lv_label_set_text(p->index_hint_label, "-");
		}
		lv_obj_set_hidden(p->index_hint, false);
		lv_obj_move_foreground(p->index_hint);
		p->index_hint_at = lv_tick_get();
	}
	index_scroll_to_row(p, p->index_year_rows[slot]);
}

// The slot the finger is over. Asked of the letters themselves rather than
// worked out from the strip's height: the row of labels is laid out with even
// gaps around it, so it does not quite fill the box, and arithmetic on the box
// answers a press near either end with the neighbouring letter.
static void index_go_at(panel_t *p, lv_point_t point) {
	if (p->index_shown <= 0) {
		return; // never built
	}
	if (p->index_year_count > 0) {
		index_go_year_at(p, point);
		return;
	}
	if (p->index_shown >= INDEX_BUCKETS) {
		for (int slot = 0; slot < INDEX_BUCKETS; slot++) {
			lv_area_t area;
			lv_obj_get_coords(p->index_letters[slot], &area);
			if (point.y <= area.y2) {
				index_go(p, slot);
				return;
			}
		}
		index_go(p, INDEX_BUCKETS - 1); // past the last letter: the last letter
		return;
	}

	// A collapsed strip has no label for most buckets, so the labels' span --
	// first letter's top to last letter's bottom -- is divided into the whole
	// twenty-eight instead.  Every letter stays reachable, printed or not.
	lv_area_t top_area;
	lv_area_t bottom_area;
	lv_obj_get_coords(p->index_letters[0], &top_area);
	lv_obj_get_coords(p->index_letters[p->index_shown - 1], &bottom_area);
	int span = bottom_area.y2 - top_area.y1;
	if (span <= 0) {
		index_go(p, 0);
		return;
	}
	int offset = point.y - top_area.y1;
	if (offset < 0) {
		offset = 0;
	}
	index_go(p, offset * INDEX_BUCKETS / span);
}

// The strip carries the page's own gestures as well -- the swipe back and the
// pull that brings the player in -- so a press on it does not commit to the
// alphabet until it is clear that is what it is. Sideways belongs to the page;
// up and down, or a tap that does not move at all, belongs to the strip. Which
// is why nothing jumps on the press itself: a swipe that begins over the strip
// would have moved the list first and slid the page away over the result.
static void index_bar_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	lv_event_code_t code = lv_event_get_code(e);

	// The page took the gesture: the strip is out of it until the next press.
	if (switcher_back_drag_active() || player_sheet_drag_active()) {
		p->index_engaged = false;
		index_show_bar(p, false);
		return;
	}

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		switcher_claim_press(); // nor does a flick too quick to engage go home
		lv_indev_t *indev = lv_indev_active();
		if (code == LV_EVENT_RELEASED && !p->index_engaged && indev && lv_event_get_current_target(e) == p->index_bar) {
			// It never moved: a tap on a letter, which is the other way the
			// strip is meant to be used. Acted on at the lift. A tap on the
			// scrollbar only brings the strip up: there was no letter to aim at.
			lv_point_t point;
			lv_indev_get_point(indev, &point);
			index_go_at(p, point);
		}
		p->index_hint_at = lv_tick_get(); // from here the big letter fades out
		p->index_engaged = false;
		return;
	}

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_point_t point;
	lv_indev_get_point(indev, &point);

	index_flash(p); // the strip stays up for as long as a finger is on it

	if (code == LV_EVENT_PRESSED) {
		p->index_press = point;
		p->index_engaged = false;
		return;
	}
	if (code != LV_EVENT_PRESSING) {
		return;
	}

	if (!p->index_engaged) {
		int dx = LV_ABS(point.x - p->index_press.x);
		int dy = LV_ABS(point.y - p->index_press.y);
		if (dx > dy) {
			return; // going sideways: this is the page's, not the strip's
		}
		if (dy < INDEX_ENGAGE_PX) {
			return; // not enough to tell yet
		}
		p->index_engaged = true;
		switcher_claim_press(); // sliding up the strip is not the swipe home
	}

	index_go_at(p, point);
}

// ---------------------------------------------------------------------------
// The sentinel
//
// The strip's two objects are built once and never deleted, so a bad pointer in
// either can only mean something wrote over the panel -- and in panel_t they sit
// immediately after a 600-byte char buffer. They are therefore written down when
// they are built and checked before they are used: if the two disagree the log
// says so and the strip switches itself off.
//
// The copy is kept outside panel_t on purpose. One stored next to what it guards
// is overwritten by the same run of bytes that overwrote the original, and would
// agree with it all the way into the fault.
// ---------------------------------------------------------------------------

static struct {
	const panel_t *panel;
	lv_obj_t *bar;
	lv_obj_t *hint;
	bool reported;
} index_built[3];
static int index_built_count;

static void index_guard_note(panel_t *p) {
	for (int i = 0; i < index_built_count; i++) {
		if (index_built[i].panel == p) {
			index_built[i].bar = p->index_bar;
			index_built[i].hint = p->index_hint;
			return;
		}
	}
	if (index_built_count >= (int)(sizeof(index_built) / sizeof(index_built[0]))) {
		return;
	}
	index_built[index_built_count].panel = p;
	index_built[index_built_count].bar = p->index_bar;
	index_built[index_built_count].hint = p->index_hint;
	index_built_count++;
}

// False when the panel no longer holds the objects it was built with. Says so
// once, then takes the strip out of service: a pointer that has changed by
// itself is not one to hand to LVGL.
static bool index_guard_ok(panel_t *p) {
	for (int i = 0; i < index_built_count; i++) {
		if (index_built[i].panel != p) {
			continue;
		}
		if (p->index_bar == index_built[i].bar && p->index_hint == index_built[i].hint) {
			return true;
		}
		if (!index_built[i].reported) {
			index_built[i].reported = true;
			fprintf(stderr,
					"medialist: the A-Z strip was overwritten (bar %p, was %p; hint %p, was %p) -- "
					"switching it off\n",
					(void *)p->index_bar, (void *)index_built[i].bar, (void *)p->index_hint,
					(void *)index_built[i].hint);
			fflush(stderr);
		}
		p->index_bar = NULL;
		p->index_hint = NULL;
		p->index_enabled = false;
		return false;
	}
	return true; // never recorded: there is nothing to compare against
}

// Takes the strip and the big letter away once nothing has asked for them for
// a moment. One timer for all three panels; only the one on screen can be
// showing anything.
static void index_tick(panel_t *p) {
	if (!index_guard_ok(p)) {
		return;
	}
	if (p->index_bar && !lv_obj_is_hidden(p->index_bar) && lv_tick_elaps(p->index_wanted_at) > INDEX_HIDE_MS) {
		index_show_bar(p, false);
	}
	if (p->index_hint && !lv_obj_is_hidden(p->index_hint) && lv_tick_elaps(p->index_hint_at) > INDEX_HINT_MS) {
		lv_obj_set_hidden(p->index_hint, true);
	}
}

static void index_timer_cb(lv_timer_t *timer) {
	(void)timer;
	// All three: the artist's albums has a strip of its own, and a panel left
	// out here has nothing to hide its strip again once it has shown.
	index_tick(&panel_names);
	index_tick(&panel_tracks);
	index_tick(&panel_artist_albums);
}

// Whether this panel's list runs by date rather than by name.
static bool sort_by_date(const panel_t *p) { return sort_can_date(p->kind, p->filter) && sort_is_added(p->kind); }

// Whether it runs by release year.
static bool sort_by_year(const panel_t *p) { return sort_can_year(p->kind, p->filter) && sort_is_year(p->kind); }

// The strip's own tint is a hand-set colour, so it needs telling when the
// palette moves; the letters and the card behind the big letter follow their
// shared styles on their own.
static void index_theme_refresh(void) {
	panel_t *panels[] = {&panel_names, &panel_tracks, &panel_artist_albums};
	for (size_t i = 0; i < sizeof(panels) / sizeof(panels[0]); i++) {
		if (panels[i]->index_bar) {
			theme_glass_index_bar(panels[i]->index_bar);
		}
		if (panels[i]->index_hint) {
			lv_obj_set_style_bg_color(panels[i]->index_hint, theme()->accent, 0);
			if (panels[i]->index_hint_label) {
				lv_obj_set_style_text_color(panels[i]->index_hint_label, theme_on_accent(), 0);
			}
		}
	}
}

// The strip and the big letter, built once with the panel and hidden.
static void index_build(panel_t *p, gui_config_t *cfg) {
	bool compact = cfg->screen_width < 320;
	int bar_width = compact ? INDEX_COMPACT_BAR_WIDTH : INDEX_BAR_WIDTH;
	int content_top = IPODBAR_H;
	int bar_height = cfg->screen_height - content_top - 8;

	p->index_bar = lv_obj_create(p->screen);
	lv_obj_remove_style_all(p->index_bar);
	lv_obj_set_size(p->index_bar, bar_width, bar_height);
	lv_obj_align(p->index_bar, LV_ALIGN_TOP_RIGHT, -2, content_top + 4);
	lv_obj_set_style_pad_ver(p->index_bar, INDEX_BAR_PAD_V, 0);
	lv_obj_set_style_radius(p->index_bar, bar_width / 2, 0);
	theme_glass_index_bar(p->index_bar);
	lv_obj_set_scrollable(p->index_bar, false);
	lv_obj_set_hidden(p->index_bar, true);
	lv_obj_set_flex_flow(p->index_bar, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(p->index_bar, LV_FLEX_ALIGN_SPACE_AROUND, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	// The strip takes its own presses -- it must not scroll the list underneath
	// -- but it is still part of the page, so the swipe back and the pull that
	// brings the player in start on it as well. Which of the three a press is
	// gets decided in index_bar_cb, from the direction it moves.
	lv_obj_set_clickable(p->index_bar, true);
	lv_obj_add_event_cb(p->index_bar, index_bar_cb, LV_EVENT_PRESSED, p);
	lv_obj_add_event_cb(p->index_bar, index_bar_cb, LV_EVENT_PRESSING, p);
	lv_obj_add_event_cb(p->index_bar, index_bar_cb, LV_EVENT_RELEASED, p);
	lv_obj_add_event_cb(p->index_bar, index_bar_cb, LV_EVENT_PRESS_LOST, p);
	switcher_attach_back_gesture(p->index_bar);
	player_sheet_attach_drag(p->index_bar, true);

	// The strip does not come up by itself: the scrollbar's edge of the page is
	// watched, and a press there shows it and goes on as a press on the strip.
	p->index_grip = lv_obj_create(p->screen);
	lv_obj_remove_style_all(p->index_grip);
	lv_obj_set_size(p->index_grip, INDEX_GRIP_WIDTH, bar_height);
	lv_obj_align(p->index_grip, LV_ALIGN_TOP_RIGHT, 0, content_top + 4);
	lv_obj_set_scrollable(p->index_grip, false);
	lv_obj_set_clickable(p->index_grip, true);
	lv_obj_set_hidden(p->index_grip, true);
	lv_obj_add_event_cb(p->index_grip, index_bar_cb, LV_EVENT_PRESSED, p);
	lv_obj_add_event_cb(p->index_grip, index_bar_cb, LV_EVENT_PRESSING, p);
	lv_obj_add_event_cb(p->index_grip, index_bar_cb, LV_EVENT_RELEASED, p);
	lv_obj_add_event_cb(p->index_grip, index_bar_cb, LV_EVENT_PRESS_LOST, p);
	switcher_attach_back_gesture(p->index_grip);
	player_sheet_attach_drag(p->index_grip, true);

	p->index_shown = index_letters_that_fit(bar_height);
	for (int i = 0; i < p->index_shown; i++) {
		p->index_slot_of[i] = index_label_slot(i, p->index_shown);
		p->index_letters[i] = lv_label_create(p->index_bar);
		lv_label_set_text(p->index_letters[i], INDEX_TEXT[p->index_slot_of[i]]);
		lv_obj_add_style(p->index_letters[i], &theme_style_text_dim, 0);
		lv_obj_set_style_text_font(p->index_letters[i], &font_ui_14, 0);
		lv_obj_set_style_pad_all(p->index_letters[i], 0, 0);
		// The presses belong to the strip as a whole: the letter under the
		// finger comes from where it is, not from which label it landed on.
		lv_obj_set_clickable(p->index_letters[i], false);
	}

	// The letter under the finger, in the middle of the screen where the hand
	// is not. In the accent colour rather than the card one: it lands on top of
	// a list of cards, and a card on cards is a card nobody sees.
	p->index_hint = lv_obj_create(p->screen);
	lv_obj_remove_style_all(p->index_hint);
	lv_obj_set_size(p->index_hint, compact ? 88 : 132, compact ? 84 : 124);
	lv_obj_align(p->index_hint, LV_ALIGN_CENTER, 0, 0);
	lv_obj_set_style_bg_color(p->index_hint, theme()->accent, 0);
	lv_obj_set_style_bg_opa(p->index_hint, LV_OPA_90, 0);
	lv_obj_set_style_radius(p->index_hint, compact ? 18 : 26, 0);
	lv_obj_set_scrollable(p->index_hint, false);
	lv_obj_set_clickable(p->index_hint, false);
	lv_obj_set_hidden(p->index_hint, true);

	p->index_hint_label = lv_label_create(p->index_hint);
	lv_label_set_text(p->index_hint_label, "");
	lv_obj_set_style_text_font(p->index_hint_label, &font_ui_64_bold, 0);
	lv_obj_set_style_text_color(p->index_hint_label, theme_on_accent(), 0);
	lv_obj_center(p->index_hint_label);

	index_guard_note(p);
}

static void scroll_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	p->saved_scroll = lv_obj_get_scroll_y(p->list);
	window_update(p);
}

// ---------------------------------------------------------------------------
// clicks
// ---------------------------------------------------------------------------

static library_filter_t filter_for(library_list_t kind) {
	switch (kind) {
	case LIBRARY_LIST_ALBUMS:
		return LIBRARY_FILTER_ALBUM;
	case LIBRARY_LIST_ARTISTS:
		return LIBRARY_FILTER_ARTIST;
	case LIBRARY_LIST_ALBUM_ARTISTS:
		return LIBRARY_FILTER_ALBUM_ARTIST;
	case LIBRARY_LIST_GENRES:
		return LIBRARY_FILTER_GENRE;
	case LIBRARY_LIST_YEARS:
		return LIBRARY_FILTER_YEAR;
	case LIBRARY_LIST_COMPOSERS:
		return LIBRARY_FILTER_COMPOSER;
	default:
		return LIBRARY_FILTER_NONE;
	}
}

static void row_clicked_cb(lv_event_t *e) {
	if (ipodmenu_is_swipe()) {
		return; // a swipe across the list, not a tap
	}

	panel_t *p = lv_event_get_user_data(e);
	if (p->reordering) {
		// The list is being arranged, not listened to. A tap that started a
		// track here would replace what is playing with the entry the user was
		// only trying to take hold of.
		return;
	}
	lv_obj_t *button = lv_event_get_current_target(e);

	if (p->selecting) {
		row_t *row = row_of_button(p, button);
		if (row && row->index >= 0 && row->index < p->count) {
			selection_toggle(p, row, row->index);
		}
		return;
	}

	// Which pool row was hit.
	int index = -1;
	for (int i = 0; i < ROW_POOL; i++) {
		if (p->rows[i].button == button) {
			index = p->rows[i].index;
			break;
		}
	}
	if (index < 0 || index >= p->count) {
		return;
	}

	char path[512];
	char name[256];
	{
		const char *n = NULL;
		const char *pth = NULL;
		if (!row_at(p, index, &n, &pth)) {
			return;
		}
		snprintf(name, sizeof(name), "%s", n ? n : "");
		snprintf(path, sizeof(path), "%s", pth ? pth : "");
		if (p->is_tracks && !pth) {
			return;
		}
	}

	if (p->is_tracks) {
		// The queue is this list, so next/prev walk it -- not the folder the
		// file happens to live in.
		//
		// A query-backed list hands the queue a copy of its row ids, not its
		// rows: the queue is then the same four bytes a track the list is,
		// instead of a second full set of paths beside it.
		bool queued = false;
		if (!p->from_paths) {
			// The same refresh menu_tracks_open() does, and for the same reason:
			// a clone of a stale handle is stale too, and the queue cannot read
			// the path of the row it was told to start on. The rows are bound
			// again with it, so the list the player sheet slides back over is
			// the one the handle holds.
			//
			// It also keeps the reopen off the audio thread's back: done here,
			// the index is current before playback is asked for, instead of
			// being rebuilt inside playlist_current_path() while the playback
			// thread is trying to take the Bluetooth transport again.
			window_update(p);
			if (index >= p->count) {
				return; // the list got shorter under the finger
			}
			queued = device_state_play_index(library_index_clone(p->ix), index);
		} else {
			const char **paths = malloc((size_t)p->entries_count * sizeof(char *));
			if (paths) {
				for (int i = 0; i < p->entries_count; i++) {
					paths[i] = p->entries[i].path;
				}
				device_state_play_list(paths, p->entries_count, index);
				free(paths);
				queued = true;
			}
		}

		if (queued) {
			// If this list is an album, say so: "play consecutive albums"
			// needs to know which record is ending to pick the next one.
			if (p->filter == LIBRARY_FILTER_ALBUM) {
				playlist_set_album(p->filter_value);
			}
			player_refresh_now_playing();
		} else {
			player_play_file(path); // out of memory: at least play it
		}
		switch_screen(player_screen);
		return;
	}

	// An artist, a genre, a year: the records, with every song at their head. A
	// record: its songs.
	panel_open(name, p->kind == LIBRARY_LIST_ALBUMS ? LIBRARY_LIST_TRACKS : LIBRARY_LIST_ALBUMS, filter_for(p->kind),
			   name);
}

// The row over an artist's records: their songs, whatever they are on.
static void all_clicked_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	if (ipodmenu_is_swipe() || p->selecting) {
		return;
	}
	char value[sizeof(p->filter_value)];
	snprintf(value, sizeof(value), "%s", p->filter_value);
	panel_open(tr("all_songs"), LIBRARY_LIST_TRACKS, p->filter, value);
}

// ---------------------------------------------------------------------------
// The On-The-Go playlist
//
// Saving gives it a number and a life of its own, and the next song added from
// Now Playing begins another; clearing throws it away. Either way the list on
// screen is no more, and the page goes back to the playlists.
// ---------------------------------------------------------------------------

static void on_the_go_save_cb(lv_event_t *e) {
	(void)e;
	if (ipodmenu_is_swipe()) {
		return;
	}
	char name[64];
	int number = 1;
	do {
		snprintf(name, sizeof(name), "%s %d", PLAYLISTS_ON_THE_GO, number++);
	} while (playlists_exists(name) && number < 10000);
	if (!playlists_rename(PLAYLISTS_ON_THE_GO, name)) {
		gui_notify_popup("playlist_cannot_rename_the_playlist");
		return;
	}
	toast_success(name);
	switcher_navigate_back();
}

static void on_the_go_clear(void *user) {
	(void)user;
	if (playlists_delete(PLAYLISTS_ON_THE_GO)) {
		switcher_navigate_back();
	} else {
		gui_notify_popup("playlist_cannot_delete_the_playlist");
	}
}

static void on_the_go_clear_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	if (ipodmenu_is_swipe()) {
		return;
	}
	char message[48];
	snprintf(message, sizeof(message), tr(p->count == 1 ? "one_song" : "songs_count"), p->count);
	confirm_show("on_the_go_clear", message, "delete", on_the_go_clear, NULL);
}

// One of the small transparent glyph buttons of the strip.
static lv_obj_t *strip_button(panel_t *p, const lv_image_dsc_t *glyph, lv_event_cb_t cb) {
	lv_obj_t *btn = lv_obj_create(p->strip);
	lv_obj_remove_style_all(btn);
	lv_obj_set_size(btn, STRIP_BTN, STRIP_BTN);
	lv_obj_set_scrollable(btn, false);
	lv_obj_set_hidden(btn, true);
	lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, p);

	lv_obj_t *image = lv_image_create(btn);
	lv_image_set_src(image, glyph);
	theme_icon_fit_scale(image, glyph, 20);
	lv_obj_set_style_image_recolor(image, lv_color_hex(0x2b2f34), 0);
	lv_obj_set_style_image_recolor_opa(image, LV_OPA_COVER, 0);
	lv_obj_center(image);
	return btn;
}

// ---------------------------------------------------------------------------
// Reordering a playlist by hand
//
// A playlist is the one list whose order is the user's rather than the
// database's: it comes back ORDER BY idx, and idx is what a drag rewrites. So
// arranging is a mode, entered from a row's menu and left by the strip's cross.
//
// While it is on, each row has a grip at its right, and that grip is the handle:
// dragging it moves the entry, dragging anywhere else still scrolls the list.
//
// What moves is written down as it happens, one entry per drop, inside a
// transaction, so leaving the mode has nothing to commit and nothing is ever
// held half-reordered in memory.
// ---------------------------------------------------------------------------

// How close to the top or bottom edge a finger has to be before the list starts
// moving under it, and how far it moves each time the event comes round.
#define REORDER_EDGE_PX 70
#define REORDER_EDGE_STEP 18

// Only one drag can be in flight, so this is one set of variables rather than a
// set per panel.
static panel_t *drag_panel;
static int drag_from = -1; // the entry being carried, by position in the list
static int drag_to = -1;   // where it would land if the finger lifted now
static lv_obj_t *drop_line;

// The accent rule that says where the entry would land. Drawn on the body, in
// the list's own coordinates, so it scrolls with the rows.
static void drop_line_show(panel_t *p, int before_index) {
	if (!drop_line) {
		drop_line = lv_obj_create(p->body);
		lv_obj_set_ignore_layout(drop_line, true);
		lv_obj_set_scrollable(drop_line, false);
		lv_obj_set_clickable(drop_line, false);
		lv_obj_set_style_border_width(drop_line, 0, 0);
		lv_obj_set_style_shadow_width(drop_line, 0, 0);
		lv_obj_set_style_pad_all(drop_line, 0, 0);
		lv_obj_add_style(drop_line, &theme_style_accent_bg, 0);
		lv_obj_set_style_radius(drop_line, 2, 0);
	} else if (lv_obj_get_parent(drop_line) != p->body) {
		lv_obj_set_parent(drop_line, p->body);
	}
	lv_obj_set_size(drop_line, rows_w(p), 3);
	lv_obj_set_pos(drop_line, 0, row_y(p, before_index) - 1);
	lv_obj_set_hidden(drop_line, false);
	lv_obj_move_foreground(drop_line);
}

static void drop_line_hide(void) {
	if (drop_line) {
		lv_obj_set_hidden(drop_line, true);
	}
}

// The entry the row being carried would take, from where the finger is.
static int index_under(const panel_t *p, lv_coord_t y) {
	lv_area_t body;
	lv_obj_get_coords(p->body, &body);
	int inside = (int)(y - body.y1);
	int index = (inside - head_h(p)) / row_h(p);
	if (index < 0) {
		index = 0;
	}
	if (index > p->count - 1) {
		index = p->count - 1;
	}
	return index;
}

// Marks the row being carried, so the user can see which one they have. Runs
// over the pool because the row for an index moves as the list scrolls.
static void drag_mark_rows(panel_t *p) {
	for (int i = 0; i < ROW_POOL; i++) {
		bool carried = drag_panel == p && p->rows[i].index >= 0 && p->rows[i].index == drag_from;
		lv_obj_set_style_border_width(p->rows[i].button, carried ? 2 : 0, 0);
		if (carried) {
			lv_obj_set_style_border_color(p->rows[i].button, theme()->accent, 0);
			lv_obj_set_style_border_opa(p->rows[i].button, LV_OPA_COVER, 0);
		}
	}
}

static void drag_end(void) {
	panel_t *p = drag_panel;
	drop_line_hide();
	drag_panel = NULL;
	int from = drag_from;
	int to = drag_to;
	drag_from = -1;
	drag_to = -1;
	if (p) {
		drag_mark_rows(p);
	}

	if (!p || from < 0 || to < 0 || from == to || !p->playlist[0]) {
		return;
	}

	if (!library_playlist_move(p->playlist, from, to)) {
		toast_error("medialist_reorder_failed");
		return;
	}
	p->reorder_moved = true;

	// The move bumped the playlist generation, so the handle this page holds is
	// stale by definition. Forgetting the pool's indices as well is what makes
	// every row rebind: the ids under them have moved, and a row whose index
	// has not changed would otherwise keep the name it had.
	for (int i = 0; i < ROW_POOL; i++) {
		p->rows[i].index = -1;
	}
	window_update(p);
	drag_mark_rows(p);
}

static void grip_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	lv_event_code_t code = lv_event_get_code(e);

	if (!p->reordering) {
		return;
	}
	lv_event_stop_bubbling(e);

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		drag_end();
		return;
	}

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_point_t point;
	lv_indev_get_point(indev, &point);

	if (code == LV_EVENT_PRESSED) {
		lv_obj_t *button = lv_event_get_current_target(e);
		drag_panel = p;
		drag_from = -1;
		for (int i = 0; i < ROW_POOL; i++) {
			if (p->rows[i].grip == button) {
				drag_from = p->rows[i].index;
				break;
			}
		}
		if (drag_from < 0 || drag_from >= p->count) {
			drag_panel = NULL;
			drag_from = -1;
			return;
		}
		drag_to = drag_from;
		drag_mark_rows(p);
		return;
	}
	if (code != LV_EVENT_PRESSING || drag_panel != p || drag_from < 0) {
		return;
	}

	// The list follows the finger when it reaches either end, so an entry can
	// be carried past the screenful it started on.
	lv_area_t view;
	lv_obj_get_coords(p->list, &view);
	int step = 0;
	if (point.y < view.y1 + REORDER_EDGE_PX) {
		step = -REORDER_EDGE_STEP;
	} else if (point.y > view.y2 - REORDER_EDGE_PX) {
		step = REORDER_EDGE_STEP;
	}
	if (step != 0) {
		int scroll = lv_obj_get_scroll_y(p->list);
		int limit = body_height(p) - lv_obj_get_height(p->list);
		if (limit < 0) {
			limit = 0;
		}
		int wanted = scroll + step;
		wanted = wanted < 0 ? 0 : (wanted > limit ? limit : wanted);
		if (wanted != scroll) {
			lv_obj_scroll_to_y(p->list, wanted, LV_ANIM_OFF);
			window_update(p);
			drag_mark_rows(p);
		}
	}

	drag_to = index_under(p, point.y);
	drop_line_show(p, drag_to > drag_from ? drag_to + 1 : drag_to);
}

static void reorder_start(void *user) {
	panel_t *p = user;
	p->reordering = true;
	p->reorder_moved = false;
	strip_show(p);
}

// Leaves the mode without a word, for the routes that are not the strip's cross:
// walking off the page, the list being reloaded under it, a card going away.
static void reorder_stop(panel_t *p) {
	drag_end();
	if (!p->reordering) {
		return;
	}
	p->reordering = false;
	p->reorder_moved = false;
	strip_show(p);
}

// There is nothing to save: every drop was written when it happened. So this only
// says what changed.
static void reorder_done(panel_t *p) {
	bool moved = p->reorder_moved;
	reorder_stop(p);
	if (moved) {
		toast_success("medialist_playlist_order_saved");
	}
}

// Lets go of the artwork a panel asked for and has not got yet. The worker
// takes requests lowest slot first, and the name lists' slots come before the
// track lists': left queued, a page of covers nobody can see any more is
// decoded before the rows of the album just opened. Coming back to the panel
// asks for them again (screen_loaded_cb), and what was finished meanwhile is
// in the thumbnail cache by then.
static void panel_abandon_thumbs(panel_t *p) {
	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &p->rows[i];
		if (row->thumb_requested && !row->thumb_settled) {
			coverloader_release(row_slot(p, row));
			row->thumb_requested = false;
		}
	}
}

static void screen_unloaded_cb(lv_event_t *e) {
	reorder_stop(lv_event_get_user_data(e));
	selection_stop(lv_event_get_user_data(e));
	panel_abandon_thumbs(lv_event_get_user_data(e));
}

// Set while a list is reopened under a new ordering: it comes back at the top,
// not on what is playing. A new order is something to read from the start of;
// the next time the list is entered, it opens on the current track again.
static bool reopening_resorted;

// Reopens whatever this panel is showing, under whatever the ordering now is.
// The signature is cleared first so the list comes back at the top: after a
// re-sort the old scroll position points at nothing in particular.
static void reload_current(panel_t *p) {
	if (p->from_paths) {
		return;
	}
	char title[sizeof(p->title)];
	char value[sizeof(p->filter_value)];
	snprintf(title, sizeof(title), "%s", p->title);
	snprintf(value, sizeof(value), "%s", p->filter_value);

	p->signature[0] = '\0';
	reopening_resorted = true;
	panel_open(title, p->kind, p->filter, value[0] ? value : NULL);
	reopening_resorted = false;
}

// The ways a datable list can run, as the menu offers them -- the last two only
// on the lists that have a year. Each is a set of bits, and the menu's tick is
// whichever set is on now.
typedef enum {
	SORT_NAME_AZ,
	SORT_NAME_ZA,
	SORT_ADDED_NEW,
	SORT_ADDED_OLD,
	SORT_YEAR_UP,
	SORT_YEAR_DOWN,
	SORT_CHOICES,
} sort_choice_t;

// The row the menu was opened on: an action can take the row away with the thing
// it stands for, and a further menu opens beside it.
static panel_t *menu_panel;
static int menu_index = -1;
static lv_obj_t *menu_anchor;

static void sort_picked(void *user) {
	panel_t *p = menu_panel;
	if (!p) {
		return;
	}
	sort_choice_t choice = (sort_choice_t)(intptr_t)user;
	sort_set_added(p->kind, choice == SORT_ADDED_NEW || choice == SORT_ADDED_OLD);
	sort_set_year(p->kind, choice == SORT_YEAR_UP || choice == SORT_YEAR_DOWN);
	sort_set_desc(p->kind, choice == SORT_NAME_ZA || choice == SORT_ADDED_NEW || choice == SORT_YEAR_DOWN);
	reload_current(p);
}

static void menu_sort_action(void *user) {
	(void)user;
	panel_t *p = menu_panel;
	// A name list has one other way to run, so this just flips to it: a
	// menu with two entries would be a slower way of doing the same.
	if (!sort_can_date(p->kind, p->filter)) {
		sort_set_desc(p->kind, !sort_is_desc(p->kind));
		reload_current(p);
		return;
	}

	bool desc = sort_is_desc(p->kind);
	sort_choice_t current = desc ? SORT_NAME_ZA : SORT_NAME_AZ;
	if (sort_by_year(p)) {
		current = desc ? SORT_YEAR_DOWN : SORT_YEAR_UP;
	} else if (sort_by_date(p)) {
		current = desc ? SORT_ADDED_NEW : SORT_ADDED_OLD;
	}

	static const char *const labels[SORT_CHOICES] = {
		[SORT_NAME_AZ] = "medialist_sort_name_az",	   [SORT_NAME_ZA] = "medialist_sort_name_za",
		[SORT_ADDED_NEW] = "medialist_sort_added_new", [SORT_ADDED_OLD] = "medialist_sort_added_old",
		[SORT_YEAR_UP] = "medialist_sort_year_up",	   [SORT_YEAR_DOWN] = "medialist_sort_year_down",
	};
	int n = sort_can_year(p->kind, p->filter) ? SORT_CHOICES : SORT_YEAR_UP;
	popover_item_t items[SORT_CHOICES];
	for (int i = 0; i < n; i++) {
		items[i] = (popover_item_t){labels[i], sort_picked, (void *)(intptr_t)i, i == (int)current, false};
	}
	popover_show(menu_anchor, items, n);
}

// Favourites reversed: the most recently starred track on top. The database
// returns the list in its own order, oldest first.
static bool fav_reversed;

static void menu_reverse_action(void *user) {
	(void)user;
	fav_reversed = !fav_reversed;
	config_set_int("library", "fav_reversed", fav_reversed ? 1 : 0);
	config_save();
	reload_current(menu_panel);
}

void medialist_open_artist(const char *name) {
	if (name && name[0]) {
		medialist_open(name, LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_ARTIST, name);
	}
}

lv_obj_t *medialist_artist_screen(void) { return medialist_albums_screen; }

void medialist_open_years(void) {
	medialist_open(tr("music_years"), LIBRARY_LIST_YEARS, LIBRARY_FILTER_NONE, NULL);
}

void medialist_open_most_played(void) {
	medialist_open(tr("music_most_played"), LIBRARY_LIST_MOST_PLAYED, LIBRARY_FILTER_NONE, NULL);
}

// Copies the path of the one row a window was asked for.
static bool take_one_path_cb(const char *name, const char *path, const char *artist, void *user) {
	(void)name;
	(void)artist;
	char *out = user;
	snprintf(out, 512, "%s", path ? path : "");
	return false; // one row is all that was wanted
}

// ---------------------------------------------------------------------------
// Playing all of a list
//
// "Play all" in a row's menu asks how: there are several sensible ways to start
// an artist and no reason to choose one of them for the user. What differs is
// where playback starts and in what order it goes on.
//
// The album chaining option keeps working through this. What it needs is a
// record to carry on from when the queue runs out, so the queue is stamped with
// the list's last one.
// ---------------------------------------------------------------------------

// The tracks the menu plays, as a handle. What that is depends on what the list
// underneath is showing:
//
//   a list of tracks  -- those tracks, in the order they are on screen. Whether
//                        that is all of them, one artist's, one artist's
//                        gathered by record, the favourites or a playlist, the
//                        list is the answer;
//   a list of records -- the tracks of those records, gathered by record and
//                        each record in its running order, so "in sequence"
//                        starts at the top of the list and works down.
//
// NULL when there is nothing to play, which includes a list handed in as an
// array of paths: there is no query behind one, and menu_paths_collect() below
// is what that case uses instead.
//
// The caller owns it: device_state_play_index() takes it, and the callers that
// only read it close it themselves.
static library_index_t *menu_tracks_open(panel_t *p) {
	if (!p || p->from_paths) {
		return NULL;
	}

	// The handle the queue is about to be built from has to be the current one.
	// Row ids are only a promise, and a stale handle hands out a clone that is
	// stale too: library_index_window() refuses it and the queue cannot read the
	// path of the track it was told to start on. The rows are bound again with
	// it.
	window_update(p);

	library_index_t *ix = NULL;
	if (p->kind == LIBRARY_LIST_TRACKS || p->kind == LIBRARY_LIST_FAVOURITES || p->kind == LIBRARY_LIST_MOST_PLAYED ||
		p->kind == LIBRARY_LIST_PLAYLIST) {
		ix = library_index_clone(p->ix);
	} else if (p->kind == LIBRARY_LIST_ALBUMS) {
		ix = library_index_open(LIBRARY_LIST_TRACKS, p->filter, p->filter_value[0] ? p->filter_value : NULL,
								sort_is_released(p->kind, p->filter) ? LIBRARY_ORDER_YEAR : LIBRARY_ORDER_ALBUM, false);
	}

	if (ix && library_index_count(ix) > 0) {
		return ix;
	}
	library_index_close(ix);
	return NULL;
}

// The record the queue ends on, for album chaining to carry on from: the last
// row of the album list the user is looking at, which is the same list the
// queue was built from.
//
// Cleared when the list is not one of records. A queue of tracks has no record
// to be the end of, and a leftover name from an earlier list would send the
// chaining off after the wrong one.
static void stamp_last_album(const panel_t *p) {
	const char *name = NULL;
	if (p->kind == LIBRARY_LIST_ALBUMS && p->count > 0 && row_at((panel_t *)p, p->count - 1, &name, NULL) && name &&
		name[0]) {
		playlist_set_album(name);
		return;
	}
	playlist_set_album("");
}

// The playable paths of a list handed in as an array, for the lists that have
// no query behind them. The caller frees the array; the strings belong to the
// panel and outlive the call.
static int menu_paths_collect(const panel_t *p, const char ***out) {
	*out = NULL;
	if (!p || !p->from_paths || p->entries_count <= 0) {
		return 0;
	}
	const char **paths = malloc((size_t)p->entries_count * sizeof(*paths));
	if (!paths) {
		return 0;
	}
	int usable = 0;
	for (int i = 0; i < p->entries_count; i++) {
		if (p->entries[i].path) {
			paths[usable++] = p->entries[i].path;
		}
	}
	if (usable == 0) {
		free(paths);
		return 0;
	}
	*out = paths;
	return usable;
}

static void play_artist(panel_t *p, bool shuffled) {
	if (!p) {
		return;
	}

	// Mode first: with shuffle already on, the queue deals its random order as
	// it is loaded, so it comes out shuffled in one step. Which of the two
	// shuffles is the "Continuous shuffle" option -- the plain one stops at the
	// end of the deal, the other comes round again in the same order.
	playback_mode_t shuffle_mode =
		musicsettings_endless_shuffle() ? PLAYBACK_MODE_SHUFFLE_REPEAT : PLAYBACK_MODE_SHUFFLE;
	playlist_set_mode(shuffled ? shuffle_mode : PLAYBACK_MODE_NORMAL);

	if (p->from_paths) {
		const char **paths = NULL;
		int count = menu_paths_collect(p, &paths);
		if (count == 0) {
			return;
		}
		int start = shuffled && count > 1 ? (int)lv_rand(0, (uint32_t)(count - 1)) : 0;
		device_state_play_list(paths, count, start);
		free(paths);
	} else {
		library_index_t *ix = menu_tracks_open(p);
		if (!ix) {
			return;
		}
		int count = library_index_count(ix);
		int start = shuffled && count > 1 ? (int)lv_rand(0, (uint32_t)(count - 1)) : 0;
		if (!device_state_play_index(ix, start)) {
			return; // the handle was taken either way
		}
	}
	stamp_last_album(p);
	device_state_refresh_normalization();

	player_refresh_now_playing();
	switch_screen(player_screen);
}

bool medialist_shuffle_all(void) {
	library_index_t *ix =
		library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
	int count = ix ? library_index_count(ix) : 0;
	if (count <= 0) {
		library_index_close(ix);
		return false;
	}
	// The mode before the queue, for the reason play_artist() gives.
	device_state_set_album_chaining_random(false);
	playlist_set_mode(musicsettings_endless_shuffle() ? PLAYBACK_MODE_SHUFFLE_REPEAT : PLAYBACK_MODE_SHUFFLE);
	if (!device_state_play_index(ix, count > 1 ? (int)lv_rand(0, (uint32_t)(count - 1)) : 0)) {
		return false; // the handle was taken either way
	}
	playlist_set_album("");
	device_state_refresh_normalization();
	player_refresh_now_playing();
	switch_screen(player_screen);
	return true;
}

static void play_menu_shuffle(void *user) {
	(void)user;
	panel_t *p = menu_panel;
	// A list dealt at random is not a walk through the records one after the
	// other, so the random-order chaining stops here: what follows this list is
	// the next record again.
	device_state_set_album_chaining_random(false);
	play_artist(p, true);
}

static void play_menu_sequence(void *user) {
	(void)user;
	panel_t *p = menu_panel;
	device_state_set_album_chaining_random(false);
	play_artist(p, false);
}

// "Play albums in random order": one of the records on this list, drawn at
// random, played through from its first track -- and, with "Play albums back to
// back" on, the records after it drawn at random too, each in its own running
// order. What is random is the order of the records, not of the tracks.
//
// One record rather than a queue of all of them, because that is what the
// chaining already does with a record: the queue is the record being listened
// to, and the one after it is decided when it ends. It also keeps a library of
// ten thousand tracks from being copied into the queue to play twenty.
static void play_menu_albums_random(void *user) {
	(void)user;
	panel_t *p = menu_panel;
	if (!p || p->from_paths || p->kind != LIBRARY_LIST_ALBUMS || p->count <= 0) {
		return;
	}

	int pick = p->count > 1 ? (int)lv_rand(0, (uint32_t)(p->count - 1)) : 0;
	const char *name = NULL;
	if (!row_at(p, pick, &name, NULL) || !name || !name[0]) {
		return;
	}
	char album[256];
	snprintf(album, sizeof(album), "%s", name);

	// The records are shuffled, the tracks are not: a shuffled queue would
	// scramble the record that was just drawn. Turning the mode off is part of
	// what this action means, and it is saved like any other mode change.
	device_state_set_album_chaining_random(true);
	playlist_set_mode(PLAYBACK_MODE_NORMAL);

	library_index_t *ix = library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_ALBUM, album, LIBRARY_ORDER_DEFAULT, false);
	if (!ix || !device_state_play_index(ix, 0)) {
		return;
	}
	// The queue is this record, so the chaining knows which one has ended and
	// can draw the next.
	playlist_set_album(album);
	device_state_refresh_normalization();
	player_refresh_now_playing();
	switch_screen(player_screen);
}

// One of the artist's tracks, chosen at random, put after what is playing.
// Reads the one row it needs out of the handle rather than the whole list.
static void play_menu_random_track(void *user) {
	(void)user;
	panel_t *p = menu_panel;
	if (!p) {
		return;
	}

	char path[512] = "";
	if (p->from_paths) {
		const char **paths = NULL;
		int count = menu_paths_collect(p, &paths);
		if (count == 0) {
			return;
		}
		int pick = count > 1 ? (int)lv_rand(0, (uint32_t)(count - 1)) : 0;
		snprintf(path, sizeof(path), "%s", paths[pick]);
		free(paths);
	} else {
		library_index_t *ix = menu_tracks_open(p);
		if (!ix) {
			return;
		}
		int count = library_index_count(ix);
		int pick = count > 1 ? (int)lv_rand(0, (uint32_t)(count - 1)) : 0;
		library_index_window(ix, pick, 1, take_one_path_cb, path);
		library_index_close(ix);
	}

	if (path[0] && playlist_insert_next(path)) {
		device_state_queue_changed();
		toast_success("added_to_the_queue");
	}
}

static void menu_play_all_action(void *user) {
	(void)user;
	panel_t *p = menu_panel;
	if (!p || p->count <= 0) {
		return;
	}
	popover_item_t items[4];
	int n = 0;
	items[n++] = (popover_item_t){"medialist_play_in_sequence", play_menu_sequence, NULL};
	items[n++] = (popover_item_t){"medialist_play_in_random_order", play_menu_shuffle, NULL};
	// An order for records that do not chain is a sentence about nothing.
	if (p->kind == LIBRARY_LIST_ALBUMS && !p->from_paths && device_state_album_chaining()) {
		items[n++] = (popover_item_t){"medialist_play_albums_in_random_order", play_menu_albums_random, NULL};
	}
	items[n++] = (popover_item_t){"medialist_queue_random_track", play_menu_random_track, NULL};
	popover_show(menu_anchor, items, n);
}

// The menu of a row.
static char menu_path[512];
static char menu_name[256];

// The row goes now, not at the next visit. Only when the list is one whose
// membership the action just changed: taking a track out of the favourites has
// to empty its row in the favourites list, and has to leave every other list
// alone.
static void menu_drop_row_if_listed(void) {
	// The index was taken when the popover opened, and a list can reload
	// underneath one -- a scan finishing, a sort flipped. Checking that the row
	// still stands for the same track before dropping it costs one compare and
	// stops the wrong row disappearing; the file itself is always operated on by
	// path, so it is only ever the view that could go out of step.
	// The list may have been rebuilt under the open popover -- unstarring is
	// itself one of the things that rebuilds it.
	if (menu_panel) {
		panel_refresh_stale(menu_panel);
	}
	if (menu_panel && menu_index >= 0 && menu_index < menu_panel->count) {
		// The row may well be outside the cached band by now -- the popover
		// survives a scroll -- so this is a read that can go to the database.
		// Once per menu action, which is nothing.
		char path[512];
		if (row_path_copy(menu_panel, menu_index, path, sizeof(path)) && strcmp(path, menu_path) == 0) {
			model_remove(menu_panel, menu_index);
		}
	}
	menu_panel = NULL;
	menu_index = -1;
}

static void menu_playlist_remove_action(void *user) {
	(void)user;
	if (!menu_panel || !menu_panel->playlist[0] || !menu_path[0]) {
		return;
	}
	if (playlists_remove_track(menu_panel->playlist, menu_path)) {
		toast_success("medialist_track_removed");
		menu_drop_row_if_listed();
	} else {
		gui_notify_popup("medialist_remove_failed");
	}
}

static void menu_fav_action(void *user) {
	(void)user;
	if (!menu_path[0]) {
		return;
	}
	// No notification popup -- the change itself is the feedback.
	bool was_favourite = library_fav_contains(menu_path);
	library_fav_toggle(menu_path, menu_name, "");

	// Taken out of the favourites while looking at the favourites: the row is
	// about to stand for something that is no longer in the list, so it goes.
	if (was_favourite && menu_panel && menu_panel->kind == LIBRARY_LIST_FAVOURITES) {
		menu_drop_row_if_listed();
	}
}

static void menu_playlist_action(void *user) {
	(void)user;
	if (menu_path[0]) {
		playlistpage_add_track(menu_path);
	}
}

// "Add to queue": the track goes in right after the one playing, and a second
// one after that -- see playlist_insert_next().
//
// And the queue on disk is refreshed here rather than left to the next track
// change: the mirror only writes it when a track is loaded, so a track queued
// and then a power-off would be a track the next boot has never heard of.
static void menu_queue_action(void *user) {
	(void)user;
	if (!menu_path[0]) {
		return;
	}
	if (playlist_insert_next(menu_path)) {
		device_state_queue_changed();
		toast_success("added_to_the_queue");
	}
}

static void menu_details_action(void *user) {
	(void)user;
	if (menu_path[0]) {
		trackmenu_details_open(menu_path);
	}
}

// "Show album": the record this track came off, with everything else on it.
// The album name is looked up again at the moment it is asked for rather than
// carried on every row -- one query against a path that is already indexed,
// against a string per entry in a list that can run to thousands.
static char menu_album[256];

static void menu_album_action(void *user) {
	(void)user;
	if (menu_album[0]) {
		panel_open(menu_album, LIBRARY_LIST_TRACKS, LIBRARY_FILTER_ALBUM, menu_album);
	}
}

static void menu_select_action(void *user) {
	(void)user;
	panel_t *p = menu_panel;
	int index = menu_index;
	if (!p || index < 0) {
		return;
	}
	selection_start(p);
	for (int i = 0; i < ROW_POOL; i++) {
		if (p->rows[i].index == index) {
			selection_toggle(p, &p->rows[i], index);
			return;
		}
	}
	selection_toggle(p, NULL, index);
}

// The lists whose direction, or more, can be chosen.
static bool panel_sortable(library_list_t kind, library_filter_t filter) {
	return ((kind == LIBRARY_LIST_TRACKS || kind == LIBRARY_LIST_ALBUMS) && filter == LIBRARY_FILTER_NONE) ||
		   kind == LIBRARY_LIST_ARTISTS || kind == LIBRARY_LIST_ALBUM_ARTISTS || kind == LIBRARY_LIST_YEARS;
}

// What can be done with the row at `index`, and under that with the list as a
// whole. -1 is a row that is not one of the list's own, and gets the second half.
static void row_menu_open(panel_t *p, lv_obj_t *anchor, int index) {
	menu_panel = p;
	menu_index = index;
	menu_anchor = anchor;
	menu_path[0] = menu_name[0] = menu_album[0] = '\0';

	popover_item_t items[12];
	int n = 0;
	const char *name = NULL;
	const char *path = NULL;
	if (p->is_tracks && index >= 0 && row_at(p, index, &name, &path) && path) {
		snprintf(menu_path, sizeof(menu_path), "%s", path);
		snprintf(menu_name, sizeof(menu_name), "%s", name ? name : "");
		if (!library_track_album_value(menu_path, menu_album, sizeof(menu_album))) {
			menu_album[0] = '\0';
		}
		items[n++] = (popover_item_t){library_fav_contains(menu_path) ? "remove_from_favourites"
																	  : "medialist_add_to_favourites",
									  menu_fav_action, NULL};
		items[n++] = (popover_item_t){"add_to_queue", menu_queue_action, NULL};
		// Inside a playlist the useful action is the opposite one.
		if (p->playlist[0]) {
			items[n++] = (popover_item_t){"medialist_remove_from_playlist", menu_playlist_remove_action, NULL};
		} else {
			items[n++] = (popover_item_t){"add_to_playlist", menu_playlist_action, NULL};
		}
		// Not when this list already is that album.
		if (menu_album[0] && !(p->filter == LIBRARY_FILTER_ALBUM && library_album_same(p->filter_value, menu_album))) {
			items[n++] = (popover_item_t){"show_album", menu_album_action, NULL};
		}
		items[n++] = (popover_item_t){"details", menu_details_action, NULL};
	}
	if (index >= 0 && panel_selectable(p)) {
		items[n++] = (popover_item_t){"medialist_select", menu_select_action, NULL};
	}
	if (p->count > 0 && (p->is_tracks || p->kind == LIBRARY_LIST_ALBUMS)) {
		items[n++] = (popover_item_t){"medialist_play_all", menu_play_all_action, NULL};
	}
	if (!p->from_paths && panel_sortable(p->kind, p->filter)) {
		items[n++] = (popover_item_t){"medialist_sort", menu_sort_action, NULL};
	}
	// A playlist is the only list whose order belongs to the user.
	if (p->kind == LIBRARY_LIST_PLAYLIST) {
		items[n++] = (popover_item_t){"medialist_reorder", reorder_start, p};
	}
	if (p->kind == LIBRARY_LIST_FAVOURITES) {
		items[n++] = (popover_item_t){"medialist_newest_on_top", menu_reverse_action, NULL, fav_reversed, false};
	}
	if (n > 0) {
		popover_show(anchor, items, n);
	}
}

// ---------------------------------------------------------------------------
// construction
// ---------------------------------------------------------------------------

// The blue of a chosen row, the speaker of the one that is on, the line between
// two records. The covers lie over all of it.
static void row_draw_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	lv_obj_t *obj = lv_event_get_target_obj(e);
	int w = lv_obj_get_width(obj), h = lv_obj_get_height(obj);
	const row_t *row = row_of_button(p, obj);
	bool chosen = lv_obj_has_state(obj, WHEEL_CHOSEN);
	if (chosen) {
		ipodmenu_draw_blue(e, w, h, (!p->is_tracks || !row) && !p->selecting);
	} else if (h == RECORD_H) {
		ipodmarks_rect(e, RECORD_H, h - 1, w - RECORD_H, 1, LINE_RGB, LV_OPA_COVER);
	}
	if (row && row->playing && !p->selecting && !p->reordering) {
		listmarks_speaker(e, w - SPEAKER_RIGHT, (h - LISTMARKS_SPEAKER_H) / 2, chosen ? 0xffffff : 0x000000);
	}
}

static lv_obj_t *row_create(panel_t *p, int height, lv_event_cb_t clicked) {
	lv_obj_t *obj = lv_obj_create(p->body);
	lv_obj_remove_style_all(obj);
	lv_obj_set_size(obj, p->cfg->screen_width, height);
	lv_obj_set_scrollable(obj, false);
	lv_obj_set_hidden(obj, true);
	// Presses go row -> body -> list, and the swipes that begin on a row with them.
	lv_obj_set_event_bubble(obj, true);
	lv_obj_add_event_cb(obj, row_draw_cb, LV_EVENT_DRAW_MAIN, p);
	lv_obj_add_event_cb(obj, clicked, LV_EVENT_CLICKED, p);
	return obj;
}

static lv_obj_t *row_text(lv_obj_t *row, const lv_font_t *font, int x, int base, lv_color_t ink) {
	lv_obj_t *label = lv_label_create(row);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	lv_label_set_text(label, "");
	lv_obj_set_height(label, lv_font_get_line_height(font));
	lv_obj_set_style_text_color(label, ink, 0);
	ipodbar_place(label, font, x, base);
	return label;
}

static void all_icon_draw_cb(lv_event_t *e) { listmarks_all_songs(e); }

static void extra_create(panel_t *p, extra_t *x, const char *text, lv_event_cb_t clicked) {
	bool all = x == &p->all;
	x->obj = row_create(p, all ? RECORD_H : SONG_H, clicked);
	int left = all ? RECORD_TEXT_X : SONG_X, w = (int)p->cfg->screen_width - THEME_IPOD_SCROLLBAR_W - left - RECORD_RIGHT;
	x->label = row_text(x->obj, &font_ipod_row, left, all ? RECORD_NAME_BASE : SONG_BASE, lv_color_black());
	lv_label_set_text(x->label, tr(text));
	lv_obj_set_width(x->label, w);
	if (!all) {
		return;
	}
	x->sub = row_text(x->obj, &font_ipod_by, left, RECORD_SUB_BASE, SUB_INK);
	lv_label_set_text(x->sub, tr(text));
	lv_obj_set_width(x->sub, w);
	lv_obj_t *icon = lv_obj_create(x->obj);
	lv_obj_remove_style_all(icon);
	lv_obj_set_size(icon, LISTMARKS_ALL_SIDE, LISTMARKS_ALL_SIDE);
	lv_obj_set_clickable(icon, false);
	lv_obj_add_event_cb(icon, all_icon_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
	lv_obj_add_event_cb(x->obj, row_long_pressed_cb, LV_EVENT_LONG_PRESSED, p);
}

// Coming back to a list through the back chevron. The library can have been
// rescanned, or the card taken out and put back, while the page sat on the
// stack: without this the rows keep the labels they were bound with and every
// tap is dead until the user scrolls.
static void screen_loaded_cb(lv_event_t *e) {
	panel_t *p = lv_event_get_user_data(e);
	if (p) {
		window_update(p);
	}
}

static void build_panel(panel_t *p, gui_config_t *cfg, bool is_tracks, int slot_base) {
	p->cfg = cfg;
	p->is_tracks = is_tracks;
	p->slot_base = slot_base;
	p->window_first = -1;

	lv_obj_add_event_cb(p->screen, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, p);
	p->list = ipodmenu_plain_page(p->screen, "songs");
	ipodmenu_scrollbar(p->list);
	lv_obj_add_event_cb(p->list, scroll_cb, LV_EVENT_SCROLL, p);

	p->body = lv_obj_create(p->list);
	lv_obj_remove_style_all(p->body);
	lv_obj_set_size(p->body, cfg->screen_width, 1);
	lv_obj_set_scrollable(p->body, false);
	// Row presses bubble row -> body -> list; without this flag they stop here
	// and the swipe gestures never see a press that began on a row.
	lv_obj_set_event_bubble(p->body, true);

	p->strip = lv_obj_create(p->screen);
	lv_obj_remove_style_all(p->strip);
	lv_obj_set_pos(p->strip, 0, IPODBAR_H);
	lv_obj_set_size(p->strip, cfg->screen_width, STRIP_H);
	lv_obj_set_style_bg_color(p->strip, lv_color_hex(0xe3e6e9), 0);
	lv_obj_set_style_bg_opa(p->strip, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(p->strip, false);
	lv_obj_set_hidden(p->strip, true);
	lv_obj_set_flex_flow(p->strip, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(p->strip, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	// Add the chosen rows to the queue, to the favourites, to a playlist, take
	// them out of the favourites or of this playlist, and leave the mode.
	// sel_buttons_show() picks from them. The one that deletes files is not next
	// to the way out, which a thumb looking for it should reach without passing
	// over this.
	p->sel_queue_btn = strip_button(p, &icon_list_queue, sel_queue_cb);
	p->sel_fav_btn = strip_button(p, &icon_heart_outline, sel_fav_cb);
	p->sel_delete_btn = strip_button(p, &icon_trash, sel_delete_cb);
	p->sel_add_btn = strip_button(p, &icon_list_plus, sel_add_cb);
	p->sel_unfav_btn = strip_button(p, &icon_heart_filled, sel_unfav_cb);
	p->sel_unlist_btn = strip_button(p, &icon_list_x, sel_unlist_cb);
	p->sel_close_btn = strip_button(p, &icon_close, sel_close_cb);

	p->empty = lv_label_create(p->list);
	lv_label_set_long_mode(p->empty, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(p->empty, lv_pct(84));
	lv_label_set_text(p->empty, tr("library_empty_note"));
	lv_obj_set_style_text_align(p->empty, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_font(p->empty, &font_ipod_artist, 0);
	lv_obj_set_style_text_color(p->empty, lv_color_hex(0x5a5f66), 0);
	lv_obj_align(p->empty, LV_ALIGN_TOP_MID, 0, 120);
	lv_obj_set_hidden(p->empty, true);

	if (p == &panel_artist_albums) {
		extra_create(p, &p->all, "all_songs", all_clicked_cb);
	}
	if (is_tracks) {
		extra_create(p, &p->save, "on_the_go_save", on_the_go_save_cb);
		extra_create(p, &p->clear, "on_the_go_clear", on_the_go_clear_cb);
	}

	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &p->rows[i];
		row->button = row_create(p, SONG_H, row_clicked_cb);
		lv_obj_add_event_cb(row->button, row_long_pressed_cb, LV_EVENT_LONG_PRESSED, p);

		row->icon = lv_image_create(row->button);
		lv_obj_set_size(row->icon, RECORD_H, RECORD_H);
		lv_image_set_inner_align(row->icon, LV_IMAGE_ALIGN_CENTER);
		lv_obj_set_style_bg_color(row->icon, lv_color_hex(0xdfe2e5), 0);
		lv_obj_set_style_bg_opa(row->icon, LV_OPA_COVER, 0);

		row->label = row_text(row->button, &font_ipod_row, SONG_X, SONG_BASE, lv_color_black());
		row->detail = row_text(row->button, &font_ipod_by, RECORD_TEXT_X, RECORD_SUB_BASE, SUB_INK);

		if (is_tracks) {
			row->grip = lv_obj_create(row->button);
			lv_obj_remove_style_all(row->grip);
			lv_obj_set_size(row->grip, 40, SONG_H);
			lv_obj_align(row->grip, LV_ALIGN_RIGHT_MID, 0, 0);
			lv_obj_set_hidden(row->grip, true);
			lv_obj_set_scrollable(row->grip, false);
			// A press on it must not find the list to scroll.
			lv_obj_set_scroll_chain_ver(row->grip, false);
			lv_obj_add_event_cb(row->grip, grip_cb, LV_EVENT_PRESSED, p);
			lv_obj_add_event_cb(row->grip, grip_cb, LV_EVENT_PRESSING, p);
			lv_obj_add_event_cb(row->grip, grip_cb, LV_EVENT_RELEASED, p);
			lv_obj_add_event_cb(row->grip, grip_cb, LV_EVENT_PRESS_LOST, p);
			lv_obj_t *image = lv_image_create(row->grip);
			lv_image_set_src(image, &icon_grip);
			theme_icon_fit_scale(image, &icon_grip, 20);
			lv_obj_set_style_image_recolor(image, lv_color_hex(0x6a7077), 0);
			lv_obj_set_style_image_recolor_opa(image, LV_OPA_COVER, 0);
			lv_obj_align(image, LV_ALIGN_RIGHT_MID, -5, 0);
		}

		row->check = lv_image_create(row->button);
		lv_image_set_src(row->check, &icon_check);
		theme_icon_fit_scale(row->check, &icon_check, 20);
		lv_obj_set_style_image_recolor(row->check, lv_color_hex(WHEEL_BLUE_FOOT), 0);
		lv_obj_set_style_image_recolor_opa(row->check, LV_OPA_COVER, 0);
		lv_obj_align(row->check, LV_ALIGN_RIGHT_MID, -5, 0);
		lv_obj_set_hidden(row->check, true);

		row->index = -1;
	}

	// Walking off the page leaves the mode. Otherwise the panel comes back to
	// another list still in it -- with a playlist name in p->playlist that is no
	// longer the list on screen, which is the one way a drop could be written
	// to the wrong playlist.
	lv_obj_add_event_cb(p->screen, screen_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, p);

	// The player sheet can be pulled in from the list, like everywhere else,
	// and the swipe-back drag can start on it too.
	player_sheet_attach_drag(p->list, true); // a page surface: swiping left pulls the player in
	switcher_attach_back_gesture(p->list);

	// Last, so both sit above the rows they cover.
	index_build(p, cfg);
}

// ---------------------------------------------------------------------------
// opening
// ---------------------------------------------------------------------------

// The row of the list `p` has just loaded that it begins on: with "Go to the
// current track" on, the playing track in All tracks, and in the name lists
// whatever it belongs to; opened from Now Playing, the song on its record or the
// record among the artist's. -1 for the top.
static int current_row(panel_t *p) {
	if (!p->ix || reopening_resorted || (!start_on_playing && !medialist_go_to_current())) {
		return -1;
	}
	np_cache_refresh();
	if (!np_path[0]) {
		return -1;
	}
	if (start_on_playing) {
		return p->is_tracks ? library_index_find_path(p->ix, np_path)
							: library_index_find_name(p->ix, np_album_value[0] ? np_album_value : np_album);
	}
	switch (p->kind) {
	case LIBRARY_LIST_TRACKS:
		return p->filter == LIBRARY_FILTER_NONE ? library_index_find_path(p->ix, np_path) : -1;
	case LIBRARY_LIST_ALBUMS:
		if (p->filter != LIBRARY_FILTER_NONE) {
			return -1;
		}
		return library_index_find_name(p->ix, np_album_value[0] ? np_album_value : np_album);
	case LIBRARY_LIST_ARTISTS:
		return library_index_find_name(p->ix, np_artist);
	case LIBRARY_LIST_ALBUM_ARTISTS:
		return library_index_find_name(p->ix, np_album_artist);
	case LIBRARY_LIST_GENRES:
		return library_index_find_name(p->ix, np_genre);
	case LIBRARY_LIST_YEARS:
		return library_index_find_name(p->ix, np_year);
	default:
		return -1;
	}
}

void medialist_open(const char *title, library_list_t kind, library_filter_t filter, const char *filter_value) {
	panel_open(title, kind, filter, filter_value);
}

void medialist_open_at_playing(const char *title, library_list_t kind, library_filter_t filter, const char *filter_value) {
	start_on_playing = true;
	panel_open(title, kind, filter, filter_value);
	start_on_playing = false;
}

static void panel_open(const char *title, library_list_t kind, library_filter_t filter, const char *filter_value) {
	// Nothing to open without the card. The index lives on it, so every list
	// here would come up empty -- and an empty list under a title, with "scan
	// the library" written across it, tells the user to do the one thing that
	// cannot work right now.
	if (!library_is_open()) {
		gui_notify_no_card();
		return;
	}

	// Which of the three screens this list belongs on. Tracks are always the
	// last level; an album list narrowed to one artist, genre, or year is the
	// middle one; everything else is where a walk starts.
	bool tracks_like = (kind == LIBRARY_LIST_TRACKS || kind == LIBRARY_LIST_FAVOURITES ||
						kind == LIBRARY_LIST_MOST_PLAYED || kind == LIBRARY_LIST_PLAYLIST);
	bool artist_albums = kind == LIBRARY_LIST_ALBUMS &&
						 (filter == LIBRARY_FILTER_ARTIST || filter == LIBRARY_FILTER_ALBUM_ARTIST ||
						  filter == LIBRARY_FILTER_GENRE || filter == LIBRARY_FILTER_YEAR ||
						  filter == LIBRARY_FILTER_COMPOSER);
	panel_t *p = tracks_like ? &panel_tracks : (artist_albums ? &panel_artist_albums : &panel_names);

	// Whatever this panel was showing before, it is not showing it now.
	reorder_stop(p);
	selection_stop(p);

	p->has_all = artist_albums;
	p->kind = kind;
	// A playlist is a query like any other, and the query's value is its
	// name -- which is also what a row's menu needs to know to offer taking a
	// track out of it.
	if (kind == LIBRARY_LIST_PLAYLIST) {
		snprintf(p->playlist, sizeof(p->playlist), "%s", filter_value ? filter_value : "");
	} else {
		p->playlist[0] = '\0';
	}
	p->filter = filter;
	p->from_paths = false;
	snprintf(p->filter_value, sizeof(p->filter_value), "%s", filter_value ? filter_value : "");
	// Callers hand an album's value in as its title as well; the heading shows
	// the name.
	library_album_title(title, p->title, sizeof(p->title));

	// Coming back to the very list that was open before? Then put the user
	// back where they left it instead of at the top.
	char signature[600];
	snprintf(signature, sizeof(signature), "%d|%d|%s", (int)kind, (int)filter, filter_value ? filter_value : "");
	bool same_list = strcmp(signature, p->signature) == 0;
	snprintf(p->signature, sizeof(p->signature), "%s", signature);

	ipodbar_set_title(p->screen, p->title);

	// The empty note names the thing this list is short of. The generic one
	// tells the user to scan the library, which is the wrong instruction for
	// Most played -- that list fills from listening, and the scan it demands
	// changes nothing. (A rescan is also exactly what a confused user tries,
	// so a note that sends them there hides the real answer.)
	lv_label_set_text(p->empty,
					  tr(kind == LIBRARY_LIST_MOST_PLAYED ? "library_empty_most_played" : "library_empty_note"));

	bool sortable = panel_sortable(kind, filter);
	bool by_date = sort_by_date(p);

	// Every pool row lets go of its artwork *before* the entries under it are
	// freed and reloaded.
	for (int i = 0; i < ROW_POOL; i++) {
		row_drop_thumb(p, &p->rows[i]);
		p->rows[i].index = -2; // force a rebind (indices may look unchanged)
	}

	model_clear(p);
	library_order_t order = LIBRARY_ORDER_DEFAULT;
	bool sort_desc = false;
	sort_order_for(kind, filter, &order, &sort_desc);

	// Z-A is the same list read backwards. The database has already done the
	// hard part -- the collation groups by script, folds case and accents and
	// skips leading articles -- and reading that backwards is exactly "the
	// other way round", where a second DESC query would only be the same sort
	// again. Reversed favourites are the same list read backwards as well: the
	// database returns it oldest-starred first, and with the button on, the
	// newest belongs on top.
	bool desc = (sortable && sort_desc) || (kind == LIBRARY_LIST_FAVOURITES && fav_reversed);

	p->from_paths = false;
	p->list_order = order;
	p->list_desc = desc;
	p->play_counts_rev = library_play_counts_revision();
	p->ix = library_index_open(kind, filter, filter_value, order, desc);
	p->count = library_index_count(p->ix);

	panel_layout(p);

	// The A-Z strip, on the two long flat lists: all the tracks and all the
	// records. The others are either short (an artist's albums) or not filed by
	// letter at all (an artist's tracks gathered by record, Favourites in the
	// order they were starred), and a strip of letters on those would point at
	// rows that are not where it says. By year they get it with the years in it.
	p->index_wanted = !by_date && ((kind == LIBRARY_LIST_TRACKS && filter == LIBRARY_FILTER_NONE) ||
								   (kind == LIBRARY_LIST_ALBUMS && !artist_albums) || kind == LIBRARY_LIST_ARTISTS ||
								   kind == LIBRARY_LIST_ALBUM_ARTISTS);
	index_rebuild(p, p->index_wanted, sortable && sort_is_desc(kind));

	// The same list resumes at its old scroll position; a different one
	// starts at the top -- unless it opens on what is playing.
	int target_scroll = same_list ? p->saved_scroll : 0;
	int list_h = list_height(p);
	int current = current_row(p);
	if (current >= 0) {
		// In the middle of the screen rather than at the top, so the rows
		// around it show where in the list it is.
		target_scroll = LV_MAX(row_y(p, current) - (list_h - row_h(p)) / 2, 0);
	}
	target_scroll = LV_MIN(target_scroll, LV_MAX(body_height(p) - list_h, 0));
	lv_obj_scroll_to_y(p->list, target_scroll, LV_ANIM_OFF);
	p->saved_scroll = target_scroll;
	window_update(p);

	switch_screen(p->screen);
	if (current >= 0) {
		wheel_start_at(p->screen, p->rows[current % ROW_POOL].button);
	}
}

// A track list built from paths handed in rather than queried: a playlist's
// contents. It reuses the tracks panel wholesale -- covers and row playback --
// by filling the model through the very callback library_for_each would have used.
void medialist_open_downloads(const char *title, const char *const *paths, const char *const *names,
			      const char *const *artists, int count) {
	medialist_open_paths(title, paths, names, artists, count, NULL);
}

void medialist_open_paths(const char *title, const char *const *paths, const char *const *names,
						  const char *const *artists, int count, const char *playlist) {
	panel_t *p = &panel_tracks;
	reorder_stop(p);
	selection_stop(p);
	p->has_all = false;
	p->kind = LIBRARY_LIST_TRACKS;
	p->filter = LIBRARY_FILTER_NONE;
	p->from_paths = true;
	snprintf(p->playlist, sizeof(p->playlist), "%s", playlist ? playlist : "");

	// Never "the same list" as a database one: the contents can change under
	// a playlist between visits, so always start at the top.
	snprintf(p->signature, sizeof(p->signature), "paths|%s", title ? title : "");

	ipodbar_set_title(p->screen, title ? title : "");
	// This panel can have just come from Most played, whose empty note names
	// a different remedy; a playlist goes back to the generic one.
	lv_label_set_text(p->empty, tr("library_empty_note"));

	for (int i = 0; i < ROW_POOL; i++) {
		row_drop_thumb(p, &p->rows[i]);
		p->rows[i].index = -2;
	}

	model_clear(p);
	load_ctx_t ctx = {.panel = p, .capacity = 0};
	for (int i = 0; i < count; i++) {
		if (!paths || !paths[i] || !paths[i][0]) {
			continue;
		}
		const char *name = (names && names[i] && names[i][0]) ? names[i] : NULL;
		if (!name) {
			const char *slash = strrchr(paths[i], '/');
			name = slash ? slash + 1 : paths[i];
		}
		const char *artist = (artists && artists[i] && artists[i][0]) ? artists[i] : NULL;
		if (!load_row_cb(name, paths[i], artist, &ctx)) {
			break;
		}
	}

	panel_layout(p);

	// No A-Z strip on a playlist: its order is the one the user put it in.
	p->index_wanted = false;
	index_rebuild(p, false, false);

	lv_obj_scroll_to_y(p->list, 0, LV_ANIM_OFF);
	p->saved_scroll = 0;
	window_update(p);

	switch_screen(p->screen);
}

void medialist_playlist_renamed(const char *old_name, const char *new_name) {
	panel_t *p = &panel_tracks;
	if (!old_name || !new_name || !new_name[0] || strcmp(p->playlist, old_name) != 0) {
		return;
	}
	snprintf(p->playlist, sizeof(p->playlist), "%s", new_name);
	// The name is also the query: the list is a handle over the table called
	// after it, so a rename that stopped at the heading would leave the panel
	// asking for a table that is no longer there the next time it reloads.
	if (p->kind == LIBRARY_LIST_PLAYLIST) {
		snprintf(p->filter_value, sizeof(p->filter_value), "%s", new_name);
		snprintf(p->title, sizeof(p->title), "%s", new_name);
		snprintf(p->signature, sizeof(p->signature), "%d|%d|%s", (int)p->kind, (int)p->filter, new_name);
	}
	// The heading is the playlist's name here, and the list is still on screen
	// behind the page the rename was typed on.
	ipodbar_set_title(p->screen, new_name);
}

void medialist_init(gui_config_t *cfg) {
	coverloader_start();

	sort_desc_mask = (unsigned)config_get_int("library", "sort_desc", 0);
	sort_added_mask = (unsigned)config_get_int("library", "sort_added", 0);
	sort_year_mask = (unsigned)config_get_int("library", "sort_year", 0);
	load_view_settings();
	fav_reversed = config_get_int("library", "fav_reversed", 0) != 0;

	panel_names.screen = medialist_screen;
	panel_tracks.screen = medialist_tracks_screen;
	panel_artist_albums.screen = medialist_albums_screen;

	build_panel(&panel_names, cfg, false, SLOT_BASE_NAMES);
	build_panel(&panel_tracks, cfg, true, SLOT_BASE_TRACKS);
	build_panel(&panel_artist_albums, cfg, false, SLOT_BASE_ARTIST_ALBUMS);
	thumb_timer = lv_timer_create(thumb_timer_cb, THUMB_POLL_MS, NULL);
	lv_timer_pause(thumb_timer);

	// The A-Z strip fades itself out; one timer serves all three panels.
	//
	// Registered for standby: with the screen dark there is no strip to take
	// away and nobody to see it go, and five wake-ups a second all night is
	// exactly the sort of thing power_screen_off() exists to stop.
	lv_timer_t *index_timer = lv_timer_create(index_timer_cb, 200, NULL);
	power_pause_in_standby(index_timer);
	theme_register_refresh(index_theme_refresh);
}

// ---------------------------------------------------------------------------
// The order, for SonixLink
// ---------------------------------------------------------------------------

// The same decisions the lists themselves make: which lists
// can be reversed or put by date or by year.
void medialist_list_order(library_list_t kind, library_filter_t filter, library_order_t *order, bool *desc) {
	bool sortable = panel_sortable(kind, filter);
	library_order_t sort_order = LIBRARY_ORDER_DEFAULT;
	bool sort_desc = false;
	sort_order_for(kind, filter, &sort_order, &sort_desc);
	if (order) {
		*order = sort_order;
	}
	if (desc) {
		*desc = (sortable && sort_desc) || (kind == LIBRARY_LIST_FAVOURITES && fav_reversed);
	}
}

void medialist_sort_prefs(unsigned *desc_mask, unsigned *added_mask, bool *artist_by_album, bool *favourites_reversed) {
	// The app knows names and dates, not years: a list the player runs by year
	// is described to it as A-Z rather than as a direction it would apply to
	// the names.
	if (desc_mask) {
		*desc_mask = sort_desc_mask & ~sort_year_mask;
	}
	if (added_mask) {
		*added_mask = sort_added_mask;
	}
	// An artist's tracks always run by title now; their records are a page of
	// their own.
	if (artist_by_album) {
		*artist_by_album = false;
	}
	if (favourites_reversed) {
		*favourites_reversed = fav_reversed;
	}
}
