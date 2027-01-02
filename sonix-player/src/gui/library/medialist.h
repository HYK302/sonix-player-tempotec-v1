#ifndef MEDIALIST_H
#define MEDIALIST_H

#include "src/gui/shell/gui.h"
#include "src/system/library/library.h"

#include "lvgl/lvgl.h"

// The library index pages: one screen for name lists (albums, artists, album
// artists, genres), one for one artist's or one genre's records, and one for
// track lists (all tracks, and the tracks of whatever was tapped). A screen each
// rather than one reused, so the back chevron walks artists -> that artist's
// albums -> the album's tracks and back out again the way it should.
//
// Rows are a fixed pool windowed over the scroll position, the same technique
// as the file browser, and the data is windowed with them: the page holds the
// row ids the list is made of (four bytes each) and reads a bandful of actual
// rows back as the viewport moves, so the library has no size ceiling.
extern lv_obj_t *medialist_screen;
extern lv_obj_t *medialist_tracks_screen;
// The middle level: one artist's or one genre's records. Its own screen and
// not the first one reused, because the way back from an album's tracks is
// those albums and the way back from those is the artist or genre list -- three
// lists, and a screen cannot be two of them at once.
extern lv_obj_t *medialist_albums_screen;

void medialist_init(gui_config_t *cfg);

// "Go to the current track": All tracks, Albums, Artists, Album artists and
// Genres open scrolled to the row of what is playing -- the track itself in
// All tracks, its album, artist, album artist or genre in the others. Off by
// default; Music > Display options.
bool medialist_go_to_current(void);
void medialist_set_go_to_current(bool on);

// How the player's own list of `kind` narrowed by `filter` is ordered right now:
// by name or by date, which way round, and an artist's tracks grouped by
// record or not. What SonixLink follows, so a list on the phone reads in the
// same order and a track tapped there gets the same queue as here.
void medialist_list_order(library_list_t kind, library_filter_t filter, library_order_t *order, bool *desc);

// The same choices as bits, for the phone to order its own lists by: bit
// `kind` of `desc_mask` set is that list reversed, of `added_mask` that list by
// date added.
void medialist_sort_prefs(unsigned *desc_mask, unsigned *added_mask, bool *artist_by_album, bool *favourites_reversed);

// Loads the list and switches to the right screen. For LIBRARY_LIST_TRACKS
// the filter narrows to one album/artist/genre (LIBRARY_FILTER_NONE = all);
// for the name kinds both filter arguments are ignored.
void medialist_open(const char *title, library_list_t kind, library_filter_t filter, const char *filter_value);

// The same, beginning at the song that is on, or at the record it is on.
void medialist_open_at_playing(const char *title, library_list_t kind, library_filter_t filter, const char *filter_value);

// One artist's records, under a row for all their songs.
void medialist_open_artist(const char *name);
lv_obj_t *medialist_artist_screen(void);
void medialist_open_years(void);
void medialist_open_most_played(void);

// The whole library in a random order, from a random track, with the player
// opened on it. False when there is nothing in the library.
bool medialist_shuffle_all(void);

// Re-reads what is playing and moves the accent mark to whichever rows now
// carry it. Called from the player whenever the track changes; cheap enough
// to call on a track that has not (it walks two dozen pool rows).
void medialist_notify_now_playing(void);

// The list on screen brought up to date with the index, for a page that comes
// back into view without being loaded again: the player sheet sliding off it.
// Nothing happens when the list has not changed or no list is on screen.
void medialist_refresh_visible(void);

// The same track list, filled from an explicit set of paths rather than from
// the index: what a playlist's contents are. There is no query behind it, so
// this is the one list still held whole in RAM -- a playlist file is a few
// hundred lines, not a library.
//
// `names` may be NULL, or hold NULLs, in which case the file name is used;
// `paths` and `names` are copied. `playlist` is the name of the playlist the
// list came from, or NULL when it came from somewhere else -- it is what makes
// the ellipsis offer to take a track out of the list rather than add it to
// another one.
// Opens a list of downloaded tracks (YouTube Music offline cache, etc.).
// Same as medialist_open_paths but marks the list as downloads so it is not
// mixed into the user's own music library.
void medialist_open_downloads(const char *title, const char *const *paths, const char *const *names,
						  const char *const *artists, int count);

void medialist_open_paths(const char *title, const char *const *paths, const char *const *names,
						  const char *const *artists, int count, const char *playlist);

// A playlist was renamed while its track list was still open behind the
// playlists page. The list keeps the name it was opened with, and would go on
// writing to a file that no longer exists, so it is told the new one.
void medialist_playlist_renamed(const char *old_name, const char *new_name);

#endif /* MEDIALIST_H */
