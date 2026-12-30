#include "datetext.h"

#include <stdio.h>
#include <string.h>

#include "lvgl/lvgl.h"
#include "src/system/core/lang.h"

const char *const DATETEXT_DAYS[7] = {"time_mon", "time_tue", "time_wed", "time_thu", "time_fri", "time_sat", "time_sun"};

// In time_date_format {w} is the day of the week, {d} the day, {n} the month's
// number, {m} its name, {b} the first three letters of that.
void datetext_format(const struct tm *date, char *out, size_t size) {
	const char *month = tr("timeset_month_names");
	for (int i = 0; i < date->tm_mon && strchr(month, '\n'); i++) {
		month = strchr(month, '\n') + 1;
	}
	int month_len = (int)strcspn(month, "\n");

	size_t used = 0;
	for (const char *p = tr("time_date_format"); *p && used < size - 1;) {
		char *at = out + used;
		size_t room = size - used;
		int wrote = 1;
		if (p[0] == '{' && p[1] && p[2] == '}') {
			switch (p[1]) {
			case 'w': wrote = snprintf(at, room, "%s", tr(DATETEXT_DAYS[(date->tm_wday + 6) % 7])); break;
			case 'd': wrote = snprintf(at, room, "%d", date->tm_mday); break;
			case 'n': wrote = snprintf(at, room, "%02d", date->tm_mon + 1); break;
			case 'm': wrote = snprintf(at, room, "%.*s", month_len, month); break;
			case 'b': wrote = snprintf(at, room, "%.*s", LV_MIN(month_len, 3), month); break;
			default: wrote = 0; break;
			}
			p += 3;
		} else {
			*at = *p++;
		}
		used = LV_MIN(used + (size_t)wrote, size - 1);
	}
	out[used] = '\0';
}
