#include "pimfile.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define LINE_MAX_BYTES 4096
#define DEPTH_MAX 3

static int hex_of(int c) {
	return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static void unquote(char *text) {
	char *out = text;
	for (const char *in = text; *in; in++) {
		if (in[0] == '=' && in[1] && hex_of(in[1]) >= 0 && hex_of(in[2]) >= 0) {
			*out++ = (char)(hex_of(in[1]) << 4 | hex_of(in[2]));
			in += 2;
		} else {
			*out++ = *in;
		}
	}
	*out = '\0';
}

static bool has_param(const char *params, const char *what) {
	size_t len = strlen(what);
	for (const char *p = params; *p; p++) {
		if (strncasecmp(p, what, len) == 0) {
			return true;
		}
	}
	return false;
}

static void chop(char *line) {
	size_t len = strlen(line);
	while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
		line[--len] = '\0';
	}
}

static bool hand_over(char *line, long at, pimfile_line_cb cb, void *user) {
	// The colon that ends the parameters is the first one outside quotes.
	bool quoted = false;
	char *colon = NULL, *semi = NULL;
	for (char *p = line; *p && !colon; p++) {
		if (*p == '"') {
			quoted = !quoted;
		} else if (!quoted && *p == ':') {
			colon = p;
		} else if (!quoted && *p == ';' && !semi) {
			semi = p;
		}
	}
	if (!colon) {
		return true;
	}
	*colon = '\0';
	char *params = colon; // empty
	if (semi) {
		*semi = '\0';
		params = semi + 1;
	}
	// "item1.TEL" is a TEL that belongs with something else.
	char *dot = strrchr(line, '.');
	char *name = dot ? dot + 1 : line;
	char *value = colon + 1;
	if (has_param(params, "QUOTED-PRINTABLE")) {
		unquote(value);
	}
	return cb(name, params, value, at, user);
}

bool pimfile_read(const char *path, long from, pimfile_line_cb cb, void *user) {
	FILE *f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	char *line = malloc(LINE_MAX_BYTES), *next = malloc(LINE_MAX_BYTES);
	bool ok = line && next && fseek(f, from, SEEK_SET) == 0;
	bool have = false, tail = false; // `tail`: still inside a line too long to keep
	long line_at = from;
	while (ok) {
		long at = ftell(f);
		if (!fgets(next, LINE_MAX_BYTES, f)) {
			break;
		}
		bool whole = strchr(next, '\n') != NULL;
		if (tail) {
			tail = !whole;
			continue;
		}
		tail = !whole && !feof(f);
		chop(next);
		char *text = next;
		if (at == 0 && strncmp(text, "\xEF\xBB\xBF", 3) == 0) {
			text += 3;
		}
		size_t used = have ? strlen(line) : 0;
		bool soft = have && used > 0 && line[used - 1] == '=' && strstr(line, "QUOTED-PRINTABLE");
		if (have && (text[0] == ' ' || text[0] == '\t' || soft)) {
			if (soft) {
				line[--used] = '\0';
			}
			snprintf(line + used, LINE_MAX_BYTES - used, "%s", soft ? text : text + 1);
			continue;
		}
		if (have && !hand_over(line, line_at, cb, user)) {
			have = false;
			break;
		}
		snprintf(line, LINE_MAX_BYTES, "%s", text);
		line_at = at;
		have = true;
	}
	if (ok && have) {
		hand_over(line, line_at, cb, user);
	}
	free(line);
	free(next);
	fclose(f);
	return ok;
}

void pimfile_unescape(char *text) {
	char *out = text;
	for (const char *in = text; *in; in++) {
		if (in[0] == '\\' && in[1]) {
			in++;
			*out++ = *in == 'n' || *in == 'N' ? '\n' : *in;
		} else {
			*out++ = *in;
		}
	}
	*out = '\0';
}

static void walk(const char *folder, const char *type, int depth, void (*cb)(const char *, void *), void *user,
				 unsigned *sum) {
	DIR *dir = opendir(folder);
	if (!dir) {
		return;
	}
	struct dirent *entry;
	while ((entry = readdir(dir))) {
		char path[PATH_MAX];
		struct stat st;
		if (entry->d_name[0] == '.' ||
			snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name) >= (int)sizeof(path) || stat(path, &st) != 0) {
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			if (depth < DEPTH_MAX) {
				walk(path, type, depth + 1, cb, user, sum);
			}
			continue;
		}
		const char *dot = strrchr(entry->d_name, '.');
		if (dot && strcasecmp(dot + 1, type) == 0) {
			unsigned h = 2166136261u;
			for (const char *p = path; *p; p++) {
				h = (h ^ (unsigned char)*p) * 16777619u;
			}
			*sum += h ^ (unsigned)st.st_mtime ^ (unsigned)st.st_size * 31u;
			if (cb) {
				cb(path, user);
			}
		}
	}
	closedir(dir);
}

unsigned pimfile_each(const char *folder, const char *type, void (*cb)(const char *path, void *user), void *user) {
	unsigned sum = 0;
	walk(folder, type, 0, cb, user, &sum);
	return sum;
}
