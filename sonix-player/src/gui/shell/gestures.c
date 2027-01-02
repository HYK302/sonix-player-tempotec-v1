#include "gestures.h"

#include "src/system/core/config.h"

// Read once and kept: it is asked for on every press.
static bool loaded;
static bool swipe_up_home;

bool gestures_swipe_up_home(void) {
	if (!loaded) {
		loaded = true;
		swipe_up_home = config_get_bool("ui", "swipe_up_home", true);
	}
	return swipe_up_home;
}

void gestures_set_swipe_up_home(bool on) {
	loaded = true;
	swipe_up_home = on;
	config_set_bool("ui", "swipe_up_home", on);
	config_save();
}
