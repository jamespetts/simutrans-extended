/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_OVERTAKING_MODE_H
#define GUI_OVERTAKING_MODE_H


#include "gui_frame.h"
#include "components/action_listener.h"
#include "components/gui_button.h"
#include "components/gui_colorbox.h"
#include "components/gui_divider.h"
#include "components/gui_fixedwidth_textarea.h"
#include "components/gui_label.h"
#include "../utils/cbuffer_t.h"

class player_t;

#define MAX_OVERTAKING_MODE 4

/**
 * Draws a British road sign glyph representing a road lane use mode.
 */
class gui_lane_use_glyph_t : public gui_component_t, public gui_action_creator_t
{
private:
	overtaking_mode_t mode;

public:
	gui_lane_use_glyph_t(overtaking_mode_t mode = twoway_mode);

	void set_mode(overtaking_mode_t m) { mode = m; }
	overtaking_mode_t get_mode() const { return mode; }

	bool infowin_event(const event_t *ev) OVERRIDE;
	void draw(scr_coord offset) OVERRIDE;

	scr_size get_min_size() const OVERRIDE { return size; }
	scr_size get_max_size() const OVERRIDE { return size; }
};


/**
 * Dialogue to select the lane use mode applied when building or upgrading
 * roads, road bridges and road tunnels, while displaying the road lane use
 * map overlay.
 */
class lane_use_frame_t : public gui_frame_t, private action_listener_t
{
private:
	button_t mode_button[MAX_OVERTAKING_MODE];
	gui_lane_use_glyph_t mode_glyph[MAX_OVERTAKING_MODE];
	cbuffer_t intro_buf;
	cbuffer_t desc_buf[MAX_OVERTAKING_MODE];
	gui_colorbox_t legend_oneway_box;
	gui_colorbox_t legend_prohibited_box;

	void select_mode(overtaking_mode_t mode);
	void update_button_states();

public:
	lane_use_frame_t();
	~lane_use_frame_t();

	static scr_coord get_default_pos(scr_size dlg_size, player_t *player);

	bool action_triggered(gui_action_creator_t *, value_t) OVERRIDE;
	void draw(scr_coord pos, scr_size size) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "overtaking_mode_frame.txt"; }
};

#endif
