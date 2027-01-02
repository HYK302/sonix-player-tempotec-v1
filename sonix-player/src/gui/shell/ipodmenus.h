#ifndef IPODMENUS_H
#define IPODMENUS_H

#include "src/gui/shell/gui.h"

// What the fixed look's home screen leads to: Music, Videos, Extras, Settings
// and the menus under them. The order is the iPod nano's; what the original had
// no row for comes after its own. Built on music_screen, morepage_screen and
// settings_screen in place of the pages the other themes have there.

// After every page a row leads to.
void ipodmenus_init(gui_config_t *cfg);

lv_obj_t *ipodmenus_videos(void);

#endif // IPODMENUS_H
