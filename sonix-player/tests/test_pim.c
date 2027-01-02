// The Calendars, Contacts and Clocks pages without their pages: .ics and .vcf
// files as real programs write them, and summer time in both hemispheres.

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/system/pim/calendardb.h"
#include "src/system/pim/contactsdb.h"
#include "src/system/pim/worldclock.h"

static int failures;
#define CHECK(cond)                                                                                                    \
	do {                                                                                                               \
		if (!(cond)) {                                                                                                 \
			failures++;                                                                                                \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                            \
		}                                                                                                              \
	} while (0)

static char dir[] = "/tmp/sonix-pim-XXXXXX";

static void put(const char *name, const char *text) {
	char path[300];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE *f = fopen(path, "wb");
	CHECK(f != NULL);
	if (f) {
		fputs(text, f);
		fclose(f);
	}
}

static void drop(const char *name) {
	char path[300];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	unlink(path);
}

// What is on a day, as "minute title|minute title|".
static const char *on(int y, int m, int d) {
	static char out[600];
	calendardb_entry_t e[16];
	int count = calendardb_on(calendardb_day(y, m, d), e, 16);
	out[0] = '\0';
	for (int i = 0; i < count; i++) {
		size_t used = strlen(out);
		snprintf(out + used, sizeof(out) - used, "%d %s|", e[i].minute, e[i].title);
	}
	CHECK(calendardb_busy(calendardb_day(y, m, d)) == (count > 0));
	return out;
}
#define ON(y, m, d, want)                                                                                              \
	do {                                                                                                               \
		const char *got = on(y, m, d);                                                                                 \
		if (strcmp(got, want)) {                                                                                       \
			failures++;                                                                                                \
			fprintf(stderr, "FAIL line %d: %d-%d-%d is '%s', not '%s'\n", __LINE__, y, m, d, got, want);               \
		}                                                                                                              \
	} while (0)

#define EVENT(body) "BEGIN:VEVENT\r\n" body "END:VEVENT\r\n"

static void test_days(void) {
	CHECK(calendardb_day(1970, 1, 1) == 0);
	CHECK(calendardb_weekday(calendardb_day(2027, 1, 2)) == 6); // a Saturday
	for (int day = -800; day < 60000; day += 13) {
		int y, m, d;
		calendardb_date(day, &y, &m, &d);
		CHECK(calendardb_day(y, m, d) == day);
	}
}

static void test_calendar(void) {
	put("a.ics",
		"\xEF\xBB\xBF" "BEGIN:VCALENDAR\r\nVERSION:2.0\r\n"
		"BEGIN:VTIMEZONE\r\nTZID:Asia/Seoul\r\nBEGIN:STANDARD\r\nDTSTART:19700101T000000\r\nEND:STANDARD\r\nEND:VTIMEZONE\r\n"
		EVENT("DTSTART;TZID=\"Asia/Seoul:x\":20270105T093000\r\nDTEND;TZID=Asia/Seoul:20270105T103000\r\n"
			  "SUMMARY;LANGUAGE=en:Dentist\\, then\r\n  lunch\r\nLOCATION:Main St\r\n"
			  "BEGIN:VALARM\r\nSUMMARY:not this\r\nDTSTART:20300101\r\nEND:VALARM\r\n")
		EVENT("DTSTART;VALUE=DATE:20270105\r\nDTEND;VALUE=DATE:20270108\r\nSUMMARY:Trip\r\n")
		EVENT("DTSTART:20270201T080000\r\nRRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=MO,WE;COUNT=5\r\nSUMMARY:Gym\r\n")
		EVENT("DTSTART:20270115T120000\r\nRRULE:FREQ=MONTHLY;UNTIL=20270415T235959\r\nSUMMARY:Rent\r\n")
		EVENT("DTSTART:20270108T190000\r\nRRULE:FREQ=MONTHLY;BYDAY=2FR\r\nSUMMARY:Club\r\n")
		EVENT("DTSTART:20270131T190000\r\nRRULE:FREQ=MONTHLY;BYDAY=-1SU\r\nSUMMARY:Last\r\n")
		EVENT("DTSTART;VALUE=DATE:20200229\r\nRRULE:FREQ=YEARLY\r\nSUMMARY:Leap\r\n")
		EVENT("UID:d1\r\nDTSTART:20270301T070000\r\nRRULE:FREQ=DAILY;COUNT=5\r\nEXDATE:20270302T070000\r\nSUMMARY:Pill\r\n")
		EVENT("UID:d1\r\nRECURRENCE-ID:20270303T070000\r\nDTSTART:20270303T210000\r\nSUMMARY:Late pill\r\n")
		EVENT("DTSTART:20270105T110000\r\nSTATUS:CANCELLED\r\nSUMMARY:Off\r\n")
		EVENT("SUMMARY:No date\r\n")
		"END:VCALENDAR\r\n");
	calendardb_load(dir);
	CHECK(calendardb_count() == 9);
	ON(2027, 1, 4, "");
	ON(2027, 1, 5, "-1 Trip|570 Dentist, then lunch|");
	ON(2027, 1, 7, "-1 Trip|");
	ON(2027, 1, 8, "1140 Club|");
	// Every other week, five times in all.
	ON(2027, 2, 1, "480 Gym|");
	ON(2027, 2, 3, "480 Gym|");
	ON(2027, 2, 8, "");
	ON(2027, 2, 15, "480 Gym|720 Rent|");
	ON(2027, 2, 17, "480 Gym|");
	ON(2027, 3, 1, "420 Pill|480 Gym|");
	ON(2027, 3, 31, "");
	ON(2027, 4, 15, "720 Rent|");
	ON(2027, 5, 15, "");
	ON(2027, 2, 12, "1140 Club|");
	ON(2027, 2, 19, "");
	ON(2027, 2, 28, "1140 Last|");
	ON(2027, 2, 21, "");
	ON(2028, 2, 29, "-1 Leap|");
	// One day taken out of a series and one moved.
	ON(2027, 3, 2, "");
	ON(2027, 3, 3, "1260 Late pill|");
	ON(2027, 3, 4, "420 Pill|");
	ON(2027, 3, 5, "420 Pill|");
	ON(2027, 3, 6, "");

	// A file added is read without being asked for.
	put("b.ics", "BEGIN:VCALENDAR\nBEGIN:VEVENT\nDTSTART:20270104T000000\nSUMMARY:New\nEND:VEVENT\nEND:VCALENDAR");
	calendardb_load(dir);
	ON(2027, 1, 4, "0 New|");
	drop("a.ics");
	drop("b.ics");
	calendardb_load(dir);
	CHECK(calendardb_count() == 0);
}

static char details[800];
static void detail(contact_field_t field, const char *text, void *user) {
	(void)user;
	size_t used = strlen(details);
	snprintf(details + used, sizeof(details) - used, "%d:%s|", (int)field, text);
}
static const char *about(int index) {
	details[0] = '\0';
	contactsdb_details(index, detail, NULL);
	return details;
}

static void test_contacts(void) {
	put("phone.vcf",
		"BEGIN:VCARD\r\nVERSION:3.0\r\nN:Stone;Mary;;;\r\nFN:Mary Stone\r\nORG:Acme\\, Inc.;Sales\r\n"
		"item1.TEL;TYPE=CELL:010-1234\r\nTEL;TYPE=WORK:02-999\r\nADR;TYPE=HOME:;;1 Hill Rd;Leeds;;LS1;UK\r\n"
		"NOTE:one\\ntwo\r\nPHOTO;ENCODING=b:AAAA\r\n BBBB\r\nEND:VCARD\r\n"
		"BEGIN:VCARD\r\nVERSION:2.1\r\nN;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:=EA=B9=80;=EB=AF=BC=\r\n=EC=88=98;;;\r\n"
		"TEL;CELL:010-5678\r\nBDAY:1990-05-06\r\nEND:VCARD\r\n"
		"BEGIN:VCARD\r\nEMAIL:a@b.example\r\nEND:VCARD\r\nBEGIN:VCARD\r\nVERSION:3.0\r\nEND:VCARD\r\n");
	CHECK(contactsdb_load(dir) == 3);
	CHECK(strcmp(contactsdb_name(0), "a@b.example") == 0);
	CHECK(strcmp(contactsdb_name(1), "Mary Stone") == 0);
	CHECK(strcmp(contactsdb_name(2), "\xEA\xB9\x80\xEB\xAF\xBC\xEC\x88\x98") == 0); // the family name first
	CHECK(strcmp(contactsdb_name(3), "") == 0);
	CHECK(strcmp(about(1), "0:Acme, Inc., Sales|1:010-1234|1:02-999|3:1 Hill Rd, Leeds, LS1, UK|6:one\ntwo|") == 0);
	CHECK(strcmp(about(2), "1:010-5678|4:1990-05-06|") == 0);
	CHECK(strcmp(about(9), "") == 0);
	drop("phone.vcf");
	CHECK(contactsdb_load(dir) == 0);
}

static int offset(const char *city, int y, int m, int d, int utc_minute) {
	int index = worldclock_find(city);
	CHECK(index >= 0);
	return index < 0 ? 0 : worldclock_offset(worldclock_city(index), (time_t)calendardb_day(y, m, d) * 86400 + utc_minute * 60);
}

static void test_clocks(void) {
	CHECK(worldclock_find("atlantis") == -1);
	CHECK(worldclock_city(-1) == NULL && worldclock_city(worldclock_count()) == NULL);
	for (int i = 0; i < worldclock_count(); i++) {
		CHECK(worldclock_find(worldclock_city(i)->id) == i);
		CHECK(i == 0 || strcmp(worldclock_city(i - 1)->name, worldclock_city(i)->name) < 0);
	}
	CHECK(offset("seoul", 2027, 7, 1, 0) == 540);
	// 2027: the United States change on 14 March and 7 November, Europe on
	// 28 March and 31 October, Australia on 4 April and 3 October, New Zealand
	// on 4 April and 26 September.
	CHECK(offset("new_york", 2027, 3, 14, 6 * 60 + 59) == -300);
	CHECK(offset("new_york", 2027, 3, 14, 7 * 60) == -240);
	CHECK(offset("new_york", 2027, 11, 7, 5 * 60 + 59) == -240);
	CHECK(offset("new_york", 2027, 11, 7, 6 * 60) == -300);
	CHECK(offset("london", 2027, 3, 28, 59) == 0);
	CHECK(offset("london", 2027, 3, 28, 60) == 60);
	CHECK(offset("london", 2027, 10, 31, 60) == 0);
	CHECK(offset("sydney", 2027, 4, 3, 15 * 60 + 59) == 660);
	CHECK(offset("sydney", 2027, 4, 3, 16 * 60) == 600);
	CHECK(offset("sydney", 2027, 10, 2, 16 * 60) == 660);
	CHECK(offset("auckland", 2027, 4, 3, 14 * 60) == 720);
	CHECK(offset("auckland", 2027, 9, 25, 13 * 60 + 59) == 720);
	CHECK(offset("auckland", 2027, 9, 25, 14 * 60) == 780);
}

int main(void) {
	CHECK(mkdtemp(dir) != NULL);
	test_days();
	test_calendar();
	test_contacts();
	test_clocks();
	rmdir(dir);
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	puts("pim: calendars, contacts and clocks");
	return 0;
}
