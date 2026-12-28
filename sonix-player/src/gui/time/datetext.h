#ifndef DATETEXT_H
#define DATETEXT_H

#include <stddef.h>
#include <time.h>

// The short names of the days as translation tags, Monday first.
extern const char *const DATETEXT_DAYS[7];

// A date without its year, "Sun, Dec 27", in the interface's language and in
// the order that language writes it.
void datetext_format(const struct tm *date, char *out, size_t size);
// The same with nothing shortened, "Sunday, December 27".
void datetext_format_long(const struct tm *date, char *out, size_t size);

#endif // DATETEXT_H
