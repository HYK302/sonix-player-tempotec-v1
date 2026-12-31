#include "songinfo.h"

#include <stdio.h>
#include <string.h>

#include "src/system/core/json.h"

int songinfo_parse(const char *body, char *out, size_t size) {
	out[0] = '\0';
	json_doc_t doc;
	if (!body || !json_parse(body, &doc)) {
		return SONGINFO_WAIT_MIN;
	}

	long wait;
	int root = json_root(&doc), now = json_get(&doc, root, "now");
	if (now >= 0) {
		// Radio France: "Artist • Title" on one line. Between two songs, and
		// now and then during one, the channel's motto stands there without a time.
		if (json_obj_long(&doc, now, "startTime", 0) > 0) {
			char line[256];
			json_obj_str(&doc, now, "secondLine", line, sizeof(line));
			const char *const dot = " \xe2\x80\xa2 ";
			char *cut = strstr(line, dot);
			if (cut) {
				*cut = '\0';
				snprintf(out, size, "%s - %s", line, cut + strlen(dot));
			} else {
				snprintf(out, size, "%s", line);
			}
		}
		wait = json_obj_long(&doc, root, "delayToRefresh", 0) / 1000;
	} else {
		// Radio Paradise: `time` is what is left of the song.
		char artist[128], title[128];
		json_obj_str(&doc, root, "artist", artist, sizeof(artist));
		json_obj_str(&doc, root, "title", title, sizeof(title));
		snprintf(out, size, "%s%s%s", artist, artist[0] && title[0] ? " - " : "", title);
		wait = json_obj_long(&doc, root, "time", 0) + 2;
	}
	json_free(&doc);
	return wait < SONGINFO_WAIT_MIN ? SONGINFO_WAIT_MIN : wait > SONGINFO_WAIT_MAX ? SONGINFO_WAIT_MAX : (int)wait;
}
