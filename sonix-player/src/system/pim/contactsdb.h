#ifndef CONTACTSDB_H
#define CONTACTSDB_H

// The people in the card's Contacts folder, out of the .vcf files any phone or
// address book exports. The names are kept; the rest is read when it is asked
// for. Never written.

#define CONTACTSDB_MAX 1000

// Reads the folder again if anything in it has changed. Returns how many.
int contactsdb_load(const char *folder);
const char *contactsdb_name(int index); // in order of the alphabet

typedef enum {
	CONTACT_WORK, // who they work for
	CONTACT_PHONE,
	CONTACT_EMAIL,
	CONTACT_ADDRESS,
	CONTACT_BIRTHDAY,
	CONTACT_WEB,
	CONTACT_NOTE,
} contact_field_t;

void contactsdb_details(int index, void (*cb)(contact_field_t field, const char *text, void *user), void *user);

#endif // CONTACTSDB_H
