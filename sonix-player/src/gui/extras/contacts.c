#include "contacts.h"

#include <limits.h>
#include <stdio.h>

#include "src/gui/library/textview.h"
#include "src/gui/shell/ipodmenu.h"
#include "src/gui/shell/switcher.h"
#include "src/system/core/lang.h"
#include "src/system/pim/contactsdb.h"

#define ROWS_MAX 500 // a row is an object, and there is not memory for any number
#define DETAILS_MAX 40

static lv_obj_t *list_screen, *person_screen;
static ipodmenu_t *list_menu, *person_menu;
static const char *root;
static char details[DETAILS_MAX][512];
static int detail_count;

static const char *const FIELD_TAGS[] = {"contact_work",	 "contact_phone", "contact_email", "contact_address",
										 "contact_birthday", "contact_web",	  "contact_note"};
static contact_field_t detail_fields[DETAILS_MAX];

// What is too long for its row is read in full on a page of its own.
static void detail_picked(int id) { textview_open_text(tr(FIELD_TAGS[detail_fields[id]]), details[id], NULL, false); }

static void detail_cb(contact_field_t field, const char *text, void *user) {
	(void)user;
	if (detail_count < DETAILS_MAX) {
		detail_fields[detail_count] = field;
		snprintf(details[detail_count++], sizeof(details[0]), "%s", text);
	}
}

static void person_picked(int index) {
	detail_count = 0;
	contactsdb_details(index, detail_cb, NULL);
	ipodmenu_clear(person_menu);
	ipodmenu_set_title(person_menu, contactsdb_name(index));
	for (int i = 0; i < detail_count; i++) {
		ipodmenu_add_text(person_menu, details[i], NULL, detail_picked, i);
	}
	ipodmenu_set_note(person_menu, detail_count ? NULL : tr("contact_empty"));
	switch_screen(person_screen);
}

void contacts_open(void) {
	if (!gui_card_available()) {
		gui_notify_no_card();
		return;
	}
	char folder[PATH_MAX];
	snprintf(folder, sizeof(folder), "%s/Contacts", root);
	int count = contactsdb_load(folder);
	ipodmenu_clear(list_menu);
	for (int i = 0; i < count && i < ROWS_MAX; i++) {
		ipodmenu_add_text(list_menu, contactsdb_name(i), NULL, person_picked, i);
	}
	ipodmenu_set_note(list_menu, count ? NULL : tr("contacts_empty"));
	switch_screen(list_screen);
}

void contacts_init(gui_config_t *cfg) {
	root = cfg->sd_root_path ? cfg->sd_root_path : "";
	list_screen = lv_obj_create(NULL);
	list_menu = ipodmenu_build(list_screen, "contacts");
	person_screen = lv_obj_create(NULL);
	person_menu = ipodmenu_build(person_screen, "contacts");
}
