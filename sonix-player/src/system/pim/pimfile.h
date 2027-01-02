#ifndef PIMFILE_H
#define PIMFILE_H

#include <stdbool.h>
#include <stddef.h>

// What a calendar file (.ics) and a contacts file (.vcf) have in common: lines
// of NAME;PARAMETERS:VALUE, a long one folded over several.

// Called with each whole line, which it may write on. `at` is where in the file
// the line began. Return false to stop.
typedef bool (*pimfile_line_cb)(char *name, char *params, char *value, long at, void *user);

// Reads from `from` on. A quoted-printable value, which old phones write, is
// handed over decoded. False when the file cannot be read.
bool pimfile_read(const char *path, long from, pimfile_line_cb cb, void *user);

// Undoes the backslashes in place: \n, \, and \; become what they stand for.
void pimfile_unescape(char *text);

// Every file in `folder` ending in `.type`, folders within it included. Returns
// a sum that changes when a file is added, taken away or written again.
unsigned pimfile_each(const char *folder, const char *type, void (*cb)(const char *path, void *user), void *user);

#endif // PIMFILE_H
