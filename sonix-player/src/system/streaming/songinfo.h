#ifndef SONGINFO_H
#define SONGINFO_H

#include <stddef.h>

// What is on air, from the web service of a station that leaves it out of the
// stream itself. Two answers are understood: Radio France's (FIP and France
// Musique) and Radio Paradise's.
//
// Leaves "Artist - Title" in `out`, or nothing when no song is named. Returns how
// many seconds to wait before asking again: what the service says, within reason.
#define SONGINFO_WAIT_MIN 10
#define SONGINFO_WAIT_MAX 300
int songinfo_parse(const char *body, char *out, size_t size);

#endif /* SONGINFO_H */
