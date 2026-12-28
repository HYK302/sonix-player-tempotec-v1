#include "datetext.h"

#include <stdio.h>
#include <string.h>

#include "lvgl/lvgl.h"
#include "src/system/core/lang.h"

const char *const DATETEXT_DAYS[7] = {"time_mon", "time_tue", "time_wed", "time_thu", "time_fri", "time_sat", "time_sun"};

// The line `index` of a list with one name on each.
static const char *nth(const char *list, int index, int *len) {
	for (; index > 0 && strchr(list, '\n'); index--) {
		list = strchr(list, '\n') + 1;
	}
	*len = (int)strcspn(list, "\n");
	return list;
}

// In a format {w} is the day of the week, {W} the whole word for it, {d} the
// day, {n} the month's number, {m} its name, {b} the first three letters of that.
static void format(const char *pattern, const struct tm *date, char *out, size_t size) {
	int month_len, day_len;
	const char *month = nth(tr("timeset_month_names"), date->tm_mon, &month_len);
	const char *day = nth(tr("time_day_names"), (date->tm_wday + 6) % 7, &day_len);

	size_t used = 0;
	for (const char *p = pattern; *p && used < size - 1;) {
		char *at = out + used;
		size_t room = size - used;
		int wrote = 1;
		if (p[0] == '{' && p[1] && p[2] == '}') {
			switch (p[1]) {
			case 'w': wrote = snprintf(at, room, "%s", tr(DATETEXT_DAYS[(date->tm_wday + 6) % 7])); break;
			case 'W': wrote = snprintf(at, room, "%.*s", day_len, day); break;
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

void datetext_format(const struct tm *date, char *out, size_t size) {
	format(tr("time_date_format"), date, out, size);
}
void datetext_format_long(const struct tm *date, char *out, size_t size) {
	format(tr("time_date_format_long"), date, out, size);
}
