// The Composers and Compilations lists, from a real scan of a temporary card
// into the real database. The tags are told by the file's name.

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/system/core/config.h"
#include "src/system/db/sqlite3.h"
#include "src/system/decode/apedec.h"
#include "src/system/decode/mp4.h"
#include "src/system/library/cue.h"
#include "src/system/library/geniusbuild.h"
#include "src/system/library/geniusdb.h"
#include "src/system/library/library.h"
#include "src/system/library/metadata.h"
#include "src/system/playback/playlist.h"

static int failures;

#define CHECK(cond)                                                                                                 \
	do {                                                                                                            \
		if (!(cond)) {                                                                                              \
			failures++;                                                                                             \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                     \
		}                                                                                                           \
	} while (0)

mp4_codec_t mp4_audio_codec(const mp4_file_t *m) {
	(void)m;
	return MP4_CODEC_NONE;
}

const unsigned char *mp4_audio_config(const mp4_file_t *m, int *len) {
	(void)m;
	if (len) {
		*len = 0;
	}
	return NULL;
}

int mp4_audio_sample_rate(const mp4_file_t *m) {
	(void)m;
	return 0;
}

bool mp4_file_has_video(const char *path) {
	(void)path;
	return false;
}

mp4_file_t *mp4_open(const char *path) {
	(void)path;
	return NULL;
}

void mp4_close(mp4_file_t *m) { (void)m; }

bool apedec_probe(const char *filepath, int *rate, int *bits) {
	(void)filepath;
	if (rate) {
		*rate = 0;
	}
	if (bits) {
		*bits = 0;
	}
	return false;
}

bool playlist_is_junk_name(const char *name) {
	(void)name;
	return false;
}

// For Cover Flow: the order wanted is that of the table.
static const struct {
	const char *artist, *album_artist, *album;
} FLOW[] = {
	{"abba", "", "Arrival"},
	{"ABBA", "", "Voulez-Vous"},
	{"The Beatles", "", "Help!"},
	{"Guest", "Beatles", "Let It Be"}, // filed under whose record it is
	{"\xc3\x89toile", "", "Nuit"},
	{"Zebra", "", "A Album"},
	{"Zebra", "", "Z Album"},
	{"Zebra", "", "1 Album"}, // after the letters, albums too
	{"Somebody", "Various Artists", "Hits"},
	{"Somebody", "various artists", "More Hits"},
	{"!!!", "", "Louden"},
	{"2Pac", "", "Me"},
	{"\xec\x95\x84\xec\x9d\xb4\xec\x9c\xa0", "", "Palette"},
};
#define FLOW_COUNT ((int)(sizeof(FLOW) / sizeof(FLOW[0])))

void metadata_read(const char *path, song_metadata_t *out) {
	memset(out, 0, sizeof(*out));
	const char *name = strrchr(path, '/');
	name = name ? name + 1 : path;
	snprintf(out->title, sizeof(out->title), "%s", name);
	out->title[strcspn(out->title, ".")] = '\0';
	snprintf(out->artist, sizeof(out->artist), "%s", "Someone");
	int flow;
	if (sscanf(name, "flow%d", &flow) == 1) {
		snprintf(out->artist, sizeof(out->artist), "%s", FLOW[flow].artist);
		snprintf(out->album_artist, sizeof(out->album_artist), "%s", FLOW[flow].album_artist);
		snprintf(out->album, sizeof(out->album), "%s", FLOW[flow].album);
		return;
	}
	if (strncmp(name, "bach", 4) == 0) {
		snprintf(out->composer, sizeof(out->composer), "%s", "Bach");
		snprintf(out->album, sizeof(out->album), "%s", "Suites");
	} else if (strncmp(name, "arvo", 4) == 0) {
		snprintf(out->composer, sizeof(out->composer), "%s", "Arvo");
		snprintf(out->album, sizeof(out->album), "%s", "Now 1");
		out->compilation = true;
	} else {
		snprintf(out->album, sizeof(out->album), "%s", "Plain");
	}
}

geniusbuild_result_t geniusbuild_run(const char *path, const atomic_bool *cancel, geniusbuild_progress_cb progress,
									 void *user) {
	(void)path;
	(void)cancel;
	(void)progress;
	(void)user;
	return GENIUSBUILD_CURRENT;
}

bool geniusdb_open(const char *path) {
	(void)path;
	return true;
}

void geniusdb_close(void) {}
bool geniusdb_available(void) { return true; }

static char seen[600];
static bool row(const char *name, const char *path, const char *artist, void *user) {
	(void)path, (void)artist, (void)user;
	size_t used = strlen(seen);
	snprintf(seen + used, sizeof(seen) - used, "%.*s|", (int)strcspn(name, "\x1f"), name);
	return true;
}
static const char *list(library_list_t kind, library_filter_t filter, const char *value) {
	seen[0] = '\0';
	// As the pages read: through a handle, a windowful of rows at a time.
	library_index_t *index = library_index_open(kind, filter, value, LIBRARY_ORDER_DEFAULT, false);
	CHECK(index != NULL);
	if (index) {
		int count = library_index_count(index);
		CHECK(library_index_window(index, 0, count, row, NULL) == count);
		for (int i = 0; i < count; i++) {
			char name[100], rest[600];
			snprintf(rest, sizeof(rest), "%s", seen);
			char *at = rest;
			for (int skip = 0; skip < i; skip++) {
				at = strchr(at, '|') + 1;
			}
			snprintf(name, sizeof(name), "%.*s", (int)strcspn(at, "|"), at);
			CHECK(kind != LIBRARY_LIST_COMPOSERS || library_index_find_name(index, name) == i);
		}
		library_index_close(index);
	}
	return seen;
}
static void expect(int line, const char *got, const char *want) {
	if (strcmp(got, want)) {
		failures++;
		fprintf(stderr, "FAIL line %d: '%s', not '%s'\n", line, got, want);
	}
}
#define LIST(kind, filter, value, want) expect(__LINE__, list(kind, filter, value), want)

static void put(const char *dir, const char *name) {
	char path[300];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE *f = fopen(path, "wb");
	CHECK(f != NULL);
	if (f) {
		fputs("x", f);
		fclose(f);
	}
}

static void scan(const char *dir) {
	CHECK(library_scan_start(dir));
	for (int i = 0; i < 1000 && library_scan_running(); i++) {
		usleep(10000);
	}
	CHECK(!library_scan_running());
}

// The albums by artist and then by name, letters first; found again by the value
// a track of theirs is asked for; and with no letters for a strip to go by.
static void test_flow_order(const char *dir) {
	char path[300], card[300];
	snprintf(card, sizeof(card), "%s/flow", dir);
	CHECK(mkdir(card, 0755) == 0);
	for (int i = 0; i < FLOW_COUNT; i++) {
		snprintf(path, sizeof(path), "flow%d.mp3", FLOW_COUNT - 1 - i);
		put(card, path);
	}
	snprintf(path, sizeof(path), "%s/flow.db", dir);
	CHECK(library_open(path));
	scan(card);
	library_index_t *index = library_index_open(LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_ARTIST, false);
	CHECK(library_index_count(index) == FLOW_COUNT);
	seen[0] = '\0';
	library_index_window(index, 0, FLOW_COUNT, row, NULL);
	char want[600] = "";
	for (int i = 0; i < FLOW_COUNT; i++) {
		size_t used = strlen(want);
		snprintf(want + used, sizeof(want) - used, "%s|", FLOW[i].album);
		char value[300];
		snprintf(path, sizeof(path), "%s/flow%d.mp3", card, i);
		CHECK(library_track_album_value(path, value, sizeof(value)) && library_index_find_name(index, value) == i);
	}
	expect(__LINE__, seen, want);
	int counts[LIBRARY_INDEX_BUCKETS];
	CHECK(!library_index_buckets(index, counts));
	library_index_close(index);
	library_close();
	for (int i = 0; i < FLOW_COUNT; i++) {
		snprintf(path, sizeof(path), "%s/flow%d.mp3", card, i);
		unlink(path);
	}
	rmdir(card);
	snprintf(path, sizeof(path), "%s/flow.db", dir);
	unlink(path);
}

int main(void) {
	char dir[] = "/tmp/sonix-composers-XXXXXX", path[300], card[300];
	CHECK(mkdtemp(dir) != NULL);
	snprintf(path, sizeof(path), "%s/c.ini", dir);
	config_init(path);
	snprintf(card, sizeof(card), "%s/card", dir);
	CHECK(mkdir(card, 0755) == 0);
	put(card, "bach1.mp3");
	put(card, "bach2.mp3");
	put(card, "arvo.mp3");
	put(card, "other.mp3");
	snprintf(path, sizeof(path), "%s/library.db", dir);
	CHECK(library_open(path));
	LIST(LIBRARY_LIST_COMPOSERS, LIBRARY_FILTER_NONE, NULL, "");

	scan(card);
	CHECK(library_track_count() == 4);
	LIST(LIBRARY_LIST_COMPOSERS, LIBRARY_FILTER_NONE, NULL, "Arvo|Bach|");
	LIST(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_COMPOSER, "Bach", "bach1|bach2|");
	LIST(LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_COMPOSER, "Arvo", "Now 1|");
	LIST(LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_COMPILATION, NULL, "Now 1|");
	LIST(LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_NONE, NULL, "Now 1|Plain|Suites|");

	// Gone from the card, gone from the lists, and read twice is not two.
	snprintf(path, sizeof(path), "%s/arvo.mp3", card);
	unlink(path);
	scan(card);
	LIST(LIBRARY_LIST_COMPOSERS, LIBRARY_FILTER_NONE, NULL, "Bach|");
	LIST(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_COMPOSER, "Bach", "bach1|bach2|");
	LIST(LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_COMPILATION, NULL, "");
	library_close();
	test_flow_order(dir);

	const char *const left[] = {"card/bach1.mp3", "card/bach2.mp3", "card/other.mp3", "library.db", "c.ini"};
	for (size_t i = 0; i < sizeof(left) / sizeof(left[0]); i++) {
		snprintf(path, sizeof(path), "%s/%s", dir, left[i]);
		unlink(path);
	}
	rmdir(card);
	rmdir(dir);
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	puts("composers: scanned, listed, filtered and pruned");
	return 0;
}
