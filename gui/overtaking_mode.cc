/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

/*
 * Dialogue to choose the lane use mode for building or upgrading roads,
 * road bridges and road tunnels, while showing the road lane use map overlay.
 */

#include "overtaking_mode.h"
#include "simwin.h"
#include "tool_selector.h"
#include "../boden/wege/strasse.h"
#include "../dataobj/environment.h"
#include "../dataobj/translator.h"
#include "../display/simgraph.h"
#include "../player/simplay.h"
#include "../simmenu.h"
#include "../simtool.h"
#include "../simworld.h"
#include "../sys/simsys.h"


namespace {
	const overtaking_mode_t mode_order[MAX_OVERTAKING_MODE] = {
		oneway_mode,
		twoway_mode,
		prohibited_mode,
		invalid_mode
	};

	const char *const mode_label_keys[MAX_OVERTAKING_MODE] = {
		"oneway",
		"twoway",
		"prohibited",
		"do not change the mode for existing ways"
	};

	const char *const mode_desc_keys[MAX_OVERTAKING_MODE] = {
		"One-way traffic in the direction you drag.",
		"Two-way traffic; overtaking allowed (default for new roads).",
		"Two-way traffic; overtaking prohibited.",
		"Existing roads keep their mode; new roads are two-way."
	};

	scr_coord_val get_glyph_dimension()
	{
		// Keep an odd pixel size so circular and triangular signs stay symmetric.
		return (scr_coord_val)max(27, (D_BUTTON_HEIGHT + 10) | 1);
	}

	void draw_filled_triangle_scanlines(scr_coord_val cx, scr_coord_val top_y, scr_coord_val height, scr_coord_val max_half_w, PIXVAL color)
	{
		if (height <= 1) {
			display_fillbox_wh_clip_rgb(cx, top_y, 1, 1, color, true);
			return;
		}
		for (scr_coord_val dy = 0; dy < height; dy++) {
			const scr_coord_val hw = (dy * max_half_w + (height - 1) / 2) / (height - 1);
			display_fillbox_wh_clip_rgb(cx - hw, top_y + dy, hw * 2 + 1, 1, color, true);
		}
	}

	void draw_filled_circle_scanlines(scr_coord_val cx, scr_coord_val cy, int radius, PIXVAL color)
	{
		if (radius <= 0) {
			display_fillbox_wh_clip_rgb(cx, cy, 1, 1, color, true);
			return;
		}
		// Use symmetric scanlines instead of display_filled_circle_rgb(), which draws
		// one extra pixel on the right at y == cy.
		const int r2 = radius * radius + radius / 2;
		int dx = radius;
		for (int dy = 0; dy <= radius; dy++) {
			while (dx > 0 && dy * dy + dx * dx > r2) {
				dx--;
			}
			display_fillbox_wh_clip_rgb(cx - dx, cy - dy, dx * 2 + 1, 1, color, true);
			if (dy > 0) {
				display_fillbox_wh_clip_rgb(cx - dx, cy + dy, dx * 2 + 1, 1, color, true);
			}
		}
	}

	void draw_car_silhouette(scr_coord_val cx, scr_coord_val cy, scr_coord_val scale, PIXVAL body_col, PIXVAL window_col, PIXVAL wheel_col)
	{
		// Compact front/rear-view car silhouette sized for the No overtaking sign.
		const scr_coord_val roof_half = max((scr_coord_val)1, scale);
		const scr_coord_val body_half = max((scr_coord_val)2, (scr_coord_val)(scale + 1));
		const scr_coord_val roof_h = max((scr_coord_val)3, (scr_coord_val)(scale + 2));
		const scr_coord_val body_h = max((scr_coord_val)3, (scr_coord_val)(scale * 2 + 1));

		const scr_coord_val roof_y = cy - roof_h;
		const scr_coord_val body_y = cy;

		// Roof and windscreen
		display_fillbox_wh_clip_rgb(cx - roof_half, roof_y, roof_half * 2 + 1, roof_h, body_col, true);
		display_fillbox_wh_clip_rgb(cx - roof_half + 1, roof_y + 1, max(1, roof_half * 2 - 1), max(1, roof_h - 1), window_col, true);

		// Lower body
		display_fillbox_wh_clip_rgb(cx - body_half, body_y, body_half * 2 + 1, body_h, body_col, true);

		// Wheels
		const scr_coord_val wheel_y = body_y + body_h;
		const scr_coord_val wheel_w = max(1, scale);
		const scr_coord_val wheel_h = max(1, scale);
		display_fillbox_wh_clip_rgb(cx - body_half, wheel_y, wheel_w, wheel_h, wheel_col, true);
		display_fillbox_wh_clip_rgb(cx + body_half - wheel_w + 1, wheel_y, wheel_w, wheel_h, wheel_col, true);
	}
}


gui_lane_use_glyph_t::gui_lane_use_glyph_t(overtaking_mode_t mode_) :
	gui_component_t(false),
	mode(mode_)
{
	const scr_coord_val dim = get_glyph_dimension();
	set_size(scr_size(dim, dim));
}


bool gui_lane_use_glyph_t::infowin_event(const event_t *ev)
{
	if (IS_LEFTRELEASE(ev)
		&& 0 <= ev->click_pos.x && ev->click_pos.x < size.w && 0 <= ev->click_pos.y && ev->click_pos.y < size.h
		&& 0 <= ev->mouse_pos.x && ev->mouse_pos.x < size.w && 0 <= ev->mouse_pos.y && ev->mouse_pos.y < size.h) {
		call_listeners((long)mode);
		return true;
	}
	return false;
}


void gui_lane_use_glyph_t::draw(scr_coord offset)
{
	const scr_coord origin = pos + offset;
	const scr_coord_val s = size.w;
	const scr_coord_val cx = origin.x + s / 2;
	const scr_coord_val cy = origin.y + s / 2;

	const PIXVAL sign_red = get_system_color({ 204, 16, 24 });
	const PIXVAL sign_blue = get_system_color({ 0, 85, 164 });
	const PIXVAL sign_navy = get_system_color({ 0, 52, 110 });
	const PIXVAL sign_white = get_system_color({ 255, 255, 255 });
	const PIXVAL sign_black = get_system_color({ 24, 24, 24 });

	switch (mode) {
		case oneway_mode:
		{
			// British TSRGD 652: blue rectangular sign with white border and upward white arrow.
			const scr_coord_val rw = (s * 3 / 4) | 1;
			const scr_coord_val rh = s - 2;
			const scr_coord_val rx = cx - rw / 2;
			const scr_coord_val ry = origin.y + 1;
			display_filled_roundbox_clip(rx, ry, rw, rh, sign_navy, true);
			display_filled_roundbox_clip(rx + 1, ry + 1, rw - 2, rh - 2, sign_white, true);
			display_filled_roundbox_clip(rx + 2, ry + 2, rw - 4, rh - 4, sign_blue, true);

			// Upward arrow centered inside the blue rectangle.
			const scr_coord_val head_h = max(6, rh / 3);
			const scr_coord_val tip_y = ry + 4;
			const scr_coord_val head_hw = max(4, (rw - 6) / 2);
			for (scr_coord_val dy = 0; dy < head_h; dy++) {
				const scr_coord_val hw = (dy * head_hw + head_h / 2) / head_h;
				display_fillbox_wh_clip_rgb(cx - hw, tip_y + dy, hw * 2 + 1, 1, sign_white, true);
			}
			const scr_coord_val shaft_hw = max(1, head_hw / 3);
			const scr_coord_val shaft_h = max(4, (ry + rh - 4) - (tip_y + head_h));
			display_fillbox_wh_clip_rgb(cx - shaft_hw, tip_y + head_h, shaft_hw * 2 + 1, shaft_h, sign_white, true);
			break;
		}

		case twoway_mode:
		{
			// Red warning triangle with opposing left and right arrows.
			const scr_coord_val top_y = origin.y + 1;
			const scr_coord_val tri_h = s - 2;
			const scr_coord_val max_hw = (s - 2) / 2;
			draw_filled_triangle_scanlines(cx, top_y, tri_h, max_hw, sign_red);

			const scr_coord_val border = max(3, s / 9);
			const scr_coord_val inner_top = top_y + border * 2;
			const scr_coord_val inner_h = max(6, tri_h - border * 3);
			const scr_coord_val inner_hw = max(4, max_hw - border - 2);
			draw_filled_triangle_scanlines(cx, inner_top, inner_h, inner_hw, sign_white);

			// Two horizontal opposing arrows stacked with clear white margin inside the triangle.
			const scr_coord_val y_upper = inner_top + (inner_h * 46) / 100;
			const scr_coord_val y_lower = inner_top + (inner_h * 76) / 100;
			const scr_coord_val hw_upper = max(3, (inner_hw * 48) / 100);
			const scr_coord_val hw_lower = max(4, (inner_hw * 68) / 100);

			// Upper arrow pointing left
			display_fillbox_wh_clip_rgb(cx - hw_upper + 2, y_upper, hw_upper * 2 - 2, 1, sign_black, true);
			display_fillbox_wh_clip_rgb(cx - hw_upper, y_upper, 1, 1, sign_black, true);
			display_fillbox_wh_clip_rgb(cx - hw_upper + 1, y_upper - 1, 2, 3, sign_black, true);
			display_fillbox_wh_clip_rgb(cx - hw_upper + 2, y_upper - 2, 1, 5, sign_black, true);

			// Lower arrow pointing right
			display_fillbox_wh_clip_rgb(cx - hw_lower, y_lower, hw_lower * 2 - 2, 1, sign_black, true);
			display_fillbox_wh_clip_rgb(cx + hw_lower, y_lower, 1, 1, sign_black, true);
			display_fillbox_wh_clip_rgb(cx + hw_lower - 2, y_lower - 1, 2, 3, sign_black, true);
			display_fillbox_wh_clip_rgb(cx + hw_lower - 2, y_lower - 2, 1, 5, sign_black, true);
			break;
		}

		case prohibited_mode:
		{
			// British Warboys TSRGD 632: red circular ring with black left car and red right car.
			const int outer_r = (s - 2) / 2;
			const int border = max(3, s / 8);
			const int inner_r = max(5, outer_r - border);
			draw_filled_circle_scanlines(cx, cy, outer_r, sign_red);
			draw_filled_circle_scanlines(cx, cy, inner_r, sign_white);

			const scr_coord_val car_scale = max(1, s / 18);
			const scr_coord_val car_sep = max(4, (inner_r * 45) / 100);
			draw_car_silhouette(cx - car_sep, cy, car_scale, sign_black, sign_white, sign_black);
			draw_car_silhouette(cx + car_sep, cy, car_scale, sign_red, sign_white, sign_black);
			break;
		}

		case invalid_mode:
		default:
		{
			// Neutral rounded badge with an equals mark for "keep existing mode".
			const scr_coord_val box_s = s - 4;
			const scr_coord_val bx = cx - box_s / 2;
			const scr_coord_val by = cy - box_s / 2;
			display_filled_roundbox_clip(bx, by, box_s, box_s, color_idx_to_rgb(MN_GREY0), true);
			display_filled_roundbox_clip(bx + 1, by + 1, box_s - 2, box_s - 2, color_idx_to_rgb(MN_GREY3), true);
			const scr_coord_val bar_w = max(8, box_s / 2);
			const scr_coord_val bar_h = max(2, box_s / 9);
			const scr_coord_val bar_x = cx - bar_w / 2;
			display_fillbox_wh_clip_rgb(bar_x, cy - bar_h - 1, bar_w, bar_h, color_idx_to_rgb(COL_WHITE), true);
			display_fillbox_wh_clip_rgb(bar_x, cy + 2, bar_w, bar_h, color_idx_to_rgb(COL_WHITE), true);
			break;
		}
	}
}


lane_use_frame_t::lane_use_frame_t() :
	gui_frame_t(translator::translate("Lane use"))
{
	set_table_layout(1, 0);
	set_spacing(scr_size(D_H_SPACE, D_V_SPACE));

	scr_coord_val max_desc_w = proportional_string_width(translator::translate("Applies to roads, bridges and tunnels built or upgraded:"));
	for (int i = 0; i < MAX_OVERTAKING_MODE; i++) {
		max_desc_w = max(max_desc_w, (scr_coord_val)proportional_string_width(translator::translate(mode_desc_keys[i])));
	}
	const scr_coord_val text_w = min(max(max_desc_w + D_H_SPACE, D_BUTTON_WIDTH * 2 + 80), 480);
	const scr_coord_val full_w = get_glyph_dimension() + D_H_SPACE + text_w;

	intro_buf.append(translator::translate("Applies to roads, bridges and tunnels built or upgraded:"));
	new_component<gui_fixedwidth_textarea_t>(&intro_buf, full_w);

	add_table(2, 0)->set_alignment(ALIGN_CENTER_V | ALIGN_LEFT);
	set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	for (int i = 0; i < MAX_OVERTAKING_MODE; i++) {
		mode_glyph[i].set_mode(mode_order[i]);
		mode_glyph[i].add_listener(this);
		add_component(&mode_glyph[i]);

		gui_aligned_container_t *right_col = add_table(1, 0);
		right_col->set_spacing(scr_size(0, 2));
		{
			mode_button[i].init(button_t::roundbox_state | button_t::flexible, mode_label_keys[i]);
			mode_button[i].add_listener(this);
			right_col->add_component(&mode_button[i]);

			desc_buf[i].append(translator::translate(mode_desc_keys[i]));
			right_col->new_component<gui_fixedwidth_textarea_t>(&desc_buf[i], text_w);
		}
		end_table();
	}
	end_table();

	new_component<gui_divider_t>();

	add_table(6, 1)->set_alignment(ALIGN_CENTER_V);
	{
		new_component<gui_label_t>("Map overlay:");

		legend_oneway_box.init(color_idx_to_rgb(strasse_t::overtaking_mode_to_color(oneway_mode)), scr_size(D_INDICATOR_BOX_WIDTH, LINEASCENT / 2 + 2), true);
		add_component(&legend_oneway_box);
		new_component<gui_label_t>("oneway");

		new_component<gui_margin_t>(D_H_SPACE, 0);

		legend_prohibited_box.init(color_idx_to_rgb(strasse_t::overtaking_mode_to_color(prohibited_mode)), scr_size(D_INDICATOR_BOX_WIDTH, LINEASCENT / 2 + 2), true);
		add_component(&legend_prohibited_box);
		new_component<gui_label_t>("prohibited");
	}
	end_table();

	update_button_states();

	reset_min_windowsize();
	set_windowsize(get_min_windowsize());

	// Show the road lane use / one-way overlay while this dialogue is open.
	strasse_t::show_masked_ribi = true;
	if (world()) {
		world()->set_dirty();
	}
}


lane_use_frame_t::~lane_use_frame_t()
{
	strasse_t::show_masked_ribi = false;
	if (world()) {
		world()->set_dirty();
	}
}


void lane_use_frame_t::update_button_states()
{
	const overtaking_mode_t current = tool_build_way_t::get_lane_use_mode();
	for (int i = 0; i < MAX_OVERTAKING_MODE; i++) {
		mode_button[i].pressed = (mode_order[i] == current);
	}
}


void lane_use_frame_t::select_mode(overtaking_mode_t mode)
{
	tool_build_way_t::set_lane_use_mode(mode);
	update_button_states();
}


bool lane_use_frame_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	for (int i = 0; i < MAX_OVERTAKING_MODE; i++) {
		if (comp == &mode_button[i] || comp == &mode_glyph[i]) {
			select_mode(mode_order[i]);
			return true;
		}
	}
	return false;
}


void lane_use_frame_t::draw(scr_coord pos, scr_size size)
{
	update_button_states();
	gui_frame_t::draw(pos, size);
}


scr_coord lane_use_frame_t::get_default_pos(scr_size dlg_size, player_t *player)
{
	if (player == NULL && world()) {
		player = world()->get_active_player();
	}

	toolbar_t *road_tb = NULL;
	uint32 road_tb_idx = 0;
	tool_t *const lane_tool = (DIALOG_LANE_USE < tool_t::dialog_tool.get_count()) ? tool_t::dialog_tool[DIALOG_LANE_USE] : NULL;

	for (uint32 i = 1; i < tool_t::toolbar_tool.get_count(); i++) {
		toolbar_t *cand = tool_t::toolbar_tool[i];
		if (cand == NULL || cand == toolbar_last_used_t::last_used_tools) {
			continue;
		}
		if (lane_tool && cand->contains_tool(lane_tool)) {
			road_tb = cand;
			road_tb_idx = i;
			break;
		}
		if (road_tb == NULL && cand->get_default_param(NULL) && strcmp(cand->get_default_param(NULL), "ROADTOOLS") == 0) {
			road_tb = cand;
			road_tb_idx = i;
		}
	}

	if (road_tb == NULL) {
		scr_coord fallback(env_t::menupos == MENU_LEFT ? env_t::iconsize.w + D_H_SPACE : D_H_SPACE,
			env_t::menupos == MENU_TOP ? env_t::iconsize.h * 2 + D_TITLEBAR_HEIGHT + D_V_SPACE : D_V_SPACE);
		win_clamp_xywh_position(fallback, dlg_size, true);
		return fallback;
	}

	if (!win_get_magic(magic_toolbar + road_tb_idx) && player) {
		road_tb->update(player);
	}
	tool_selector_t *tb_sel = road_tb->get_tool_selector();
	if (tb_sel == NULL) {
		scr_coord fallback(D_H_SPACE, env_t::iconsize.h + D_V_SPACE);
		win_clamp_xywh_position(fallback, dlg_size, true);
		return fallback;
	}

	const scr_size tb_size = tb_sel->get_windowsize();
	scr_coord tb_pos(-1, -1);

	if (gui_frame_t *open_tb = win_get_magic(magic_toolbar + road_tb_idx)) {
		tb_pos = win_get_pos(open_tb);
	}
	else if (env_t::remember_window_positions && win_get_remembered_pos(magic_toolbar + road_tb_idx, tb_pos)) {
		win_clamp_xywh_position(tb_pos, tb_size, false);
	}
	else {
		scr_coord btn_center(env_t::iconsize.w / 2, env_t::iconsize.h / 2);
		if (!tool_t::toolbar_tool.empty() && tool_t::toolbar_tool[0]->get_tool_selector()) {
			tool_t::toolbar_tool[0]->get_tool_selector()->get_tool_icon_center(road_tb, btn_center);
		}
		tb_pos.x = btn_center.x - tb_size.w / 2;
		tb_pos.y = btn_center.y - tb_size.h - get_tile_raster_width() / 4;
		win_clamp_xywh_position(tb_pos, tb_size, true);
	}

	// Place just below and to the right of the road toolstrip, avoiding overlap
	// with the strip itself and with the main menubar / status bar.
	scr_coord pos(tb_pos.x + tb_size.w + D_H_SPACE, tb_pos.y + tb_size.h + D_V_SPACE);

	const scr_coord_val bottom_limit = display_get_height() - win_get_statusbar_height() - (env_t::menupos == MENU_BOTTOM ? env_t::iconsize.h : 0);
	if (pos.y + dlg_size.h > bottom_limit) {
		const scr_coord_val above_y = tb_pos.y - dlg_size.h - D_V_SPACE;
		const scr_coord_val top_limit = (env_t::menupos == MENU_TOP ? env_t::iconsize.h : (env_t::menupos == MENU_BOTTOM ? win_get_statusbar_height() : 0));
		if (above_y >= top_limit) {
			pos.y = above_y;
		}
	}

	win_clamp_xywh_position(pos, dlg_size, true);
	return pos;
}
