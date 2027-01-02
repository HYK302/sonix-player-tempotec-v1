#include "contactsdb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "src/system/pim/pimfile.h"

#define FILES_MAX 1000

typedef struct {
	char *name;
	int file;
	long at;
} person_t;

static person_t *people;
static int people_count;
static char **files;
static int file_count;
static unsigned loaded_sum;
static bool loaded;

typedef struct {
	char full[128], parts[128], work[128], contact[128];
	long at;
} reader_t;

// "Family;Given;Middle;Prefix;Suffix", given name first as it is said, unless
// it is written in a script that puts the family first.
static void join_name(char *value, char *out, size_t size) {
	char *family = value, *given = strchr(value, ';');
	if (given) {
		*given++ = '\0';
		char *more = strchr(given, ';');
		if (more) {
			*more = '\0';
		}
	}
	pimfile_unescape(family);
	if (given) {
		pimfile_unescape(given);
	}
	bool family_first = (unsigned char)family[0] >= 0xE3; // kana, Han and Hangul
	if (given && given[0] && family[0]) {
		snprintf(out, size, family_first ? "%s%s" : "%s %s", family_first ? family : given, family_first ? given : family);
	} else {
		snprintf(out, size, "%s", family[0] ? family : given ? given : "");
	}
}

static bool line_cb(char *name, char *params, char *value, long at, void *user) {
	(void)params;
	reader_t *r = user;
	if (strcasecmp(name, "BEGIN") == 0) {
		memset(r, 0, sizeof(*r));
		r->at = at;
	} else if (strcasecmp(name, "FN") == 0) {
		pimfile_unescape(value);
		snprintf(r->full, sizeof(r->full), "%s", value);
	} else if (strcasecmp(name, "N") == 0) {
		join_name(value, r->parts, sizeof(r->parts));
	} else if (strcasecmp(name, "ORG") == 0) {
		value[strcspn(value, ";")] = '\0';
		pimfile_unescape(value);
		snprintf(r->work, sizeof(r->work), "%s", value);
	} else if ((strcasecmp(name, "TEL") == 0 || strcasecmp(name, "EMAIL") == 0) && !r->contact[0]) {
		snprintf(r->contact, sizeof(r->contact), "%s", value);
	} else if (strcasecmp(name, "END") == 0) {
		const char *shown = r->full[0] ? r->full : r->parts[0] ? r->parts : r->work[0] ? r->work : r->contact;
		char *copy = shown[0] ? strdup(shown) : NULL;
		if (copy) {
			people[people_count++] = (person_t){copy, file_count - 1, r->at};
		}
	}
	return people_count < CONTACTSDB_MAX;
}

static void read_cb(const char *path, void *user) {
	(void)user;
	if (people_count >= CONTACTSDB_MAX || file_count >= FILES_MAX || !(files[file_count] = strdup(path))) {
		return;
	}
	file_count++;
	reader_t r = {0};
	pimfile_read(path, 0, line_cb, &r);
}

static int by_name(const void *a, const void *b) {
	return strcasecmp(((const person_t *)a)->name, ((const person_t *)b)->name);
}

int contactsdb_load(const char *folder) {
	unsigned sum = pimfile_each(folder, "vcf", NULL, NULL);
	if (loaded && sum == loaded_sum) {
		return people_count;
	}
	while (people_count > 0) {
		free(people[--people_count].name);
	}
	while (file_count > 0) {
		free(files[--file_count]);
	}
	if (!people) {
		people = calloc(CONTACTSDB_MAX, sizeof(*people));
		files = calloc(FILES_MAX, sizeof(*files));
	}
	if (!people || !files) {
		return 0;
	}
	loaded = true;
	loaded_sum = sum;
	pimfile_each(folder, "vcf", read_cb, NULL);
	qsort(people, (size_t)people_count, sizeof(people[0]), by_name);
	return people_count;
}

const char *contactsdb_name(int index) { return index >= 0 && index < people_count ? people[index].name : ""; }

typedef struct {
	void (*cb)(contact_field_t field, const char *text, void *user);
	void *user;
} details_t;

static bool detail_cb(char *name, char *params, char *value, long at, void *user) {
	(void)params, (void)at;
	static const struct {
		const char *name;
		contact_field_t field;
	} FIELDS[] = {
		{"ORG", CONTACT_WORK},		{"TITLE", CONTACT_WORK}, {"TEL", CONTACT_PHONE}, {"EMAIL", CONTACT_EMAIL},
		{"ADR", CONTACT_ADDRESS}, {"BDAY", CONTACT_BIRTHDAY}, {"URL", CONTACT_WEB},	{"NOTE", CONTACT_NOTE},
	};
	details_t *d = user;
	if (strcasecmp(name, "END") == 0) {
		return false;
	}
	for (size_t i = 0; i < sizeof(FIELDS) / sizeof(FIELDS[0]); i++) {
		if (strcasecmp(name, FIELDS[i].name) != 0) {
			continue;
		}
		// The parts of an address and of a workplace, without the empty ones.
		char text[512];
		size_t used = 0;
		if (FIELDS[i].field == CONTACT_ADDRESS || FIELDS[i].field == CONTACT_WORK) {
			for (char *part = value; part && used < sizeof(text) - 1;) {
				char *end = part;
				while (*end && (*end != ';' || (end > part && end[-1] == '\\'))) {
					end++;
				}
				char *next = *end ? end + 1 : NULL;
				*end = '\0';
				pimfile_unescape(part);
				if (part[0]) {
					used += (size_t)snprintf(text + used, sizeof(text) - used, "%s%s", used ? ", " : "", part);
				}
				part = next;
			}
			value = text;
			text[used ? sizeof(text) - 1 : 0] = '\0';
		} else {
			pimfile_unescape(value);
		}
		if (value[0]) {
			d->cb(FIELDS[i].field, value, d->user);
		}
	}
	return true;
}

void contactsdb_details(int index, void (*cb)(contact_field_t field, const char *text, void *user), void *user) {
	if (index < 0 || index >= people_count) {
		return;
	}
	details_t d = {cb, user};
	pimfile_read(files[people[index].file], people[index].at, detail_cb, &d);
}
