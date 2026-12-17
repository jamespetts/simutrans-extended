/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "gui_schedule_item.h"
#include "../simwin.h"

#include "../../simworld.h"
#include "../../simhalt.h"

#include "../../dataobj/environment.h"
#include "../../descriptor/skin_desc.h"
#include "../../display/simgraph.h"
#include "../../display/viewport.h"


#define L_ROUTEBAR_WIDTH ((D_ENTRY_NO_WIDTH-4)>>1)

void display_framed_circle_rgb(scr_coord_val x0, scr_coord_val  y0, int radius, const PIXVAL base_color, const PIXVAL frame_color)
{
	display_filled_circle_rgb(x0 + radius, y0 + radius, radius, frame_color);
	display_filled_circle_rgb(x0 + radius, y0 + radius, radius - 1, base_color);
}

gui_colored_route_bar_t::gui_colored_route_bar_t(uint8 p_col, uint8 style_, bool flexible_h)
{
	style = style_;
	flexible_height = flexible_h;
	base_color = color_idx_to_rgb(p_col - p_col%8 + 3);
	size = scr_size(D_ENTRY_NO_WIDTH, LINESPACE);
}

gui_colored_route_bar_t::gui_colored_route_bar_t(PIXVAL line_color, uint8 style_, bool flexible_h)
{
	style = style_;
	flexible_height = flexible_h;
	base_color = line_color;
	size = scr_size(D_ENTRY_NO_WIDTH, LINESPACE);
}

void gui_colored_route_bar_t::draw(scr_coord offset)
{
	offset += pos + scr_coord(2,0);
	const uint8 width = L_ROUTEBAR_WIDTH;
	scr_coord_val offset_x = D_ENTRY_NO_WIDTH/4-1;
	if (!flexible_height) {
		size = scr_size(D_ENTRY_NO_WIDTH, LINESPACE);
	}

	const bool draw_break = broken && style != line_style::reversed && style != line_style::none && size.h >= 10;
	scr_coord_val cy = (break_center_y >= 0) ? (offset.y + break_center_y) : (offset.y + size.h / 2);
	if (draw_break) {
		const scr_coord_val min_cy = offset.y + 4;
		const scr_coord_val max_cy = offset.y + size.h - 5;
		if (cy < min_cy) { cy = min_cy; }
		if (cy > max_cy) { cy = max_cy; }
	}
	const scr_coord_val crack_left = offset.x + offset_x - 4;
	const scr_coord_val crack_right = offset.x + offset_x + width + 4;
	const scr_coord_val crack_span = max((scr_coord_val)8, crack_right - crack_left);
	auto crack_dy = [&](scr_coord_val px) -> scr_coord_val {
		const scr_coord_val dx = clamp(px - crack_left, (scr_coord_val)0, crack_span);
		const scr_coord_val q1 = crack_span / 4;
		const scr_coord_val q2 = (crack_span * 55) / 100;
		const scr_coord_val q3 = (crack_span * 80) / 100;
		if (dx <= q1) {
			return q1 > 0 ? (scr_coord_val)(1 - (3 * dx) / q1) : (scr_coord_val)-2;
		}
		if (dx <= q2) {
			return q2 > q1 ? (scr_coord_val)(-2 + (4 * (dx - q1)) / (q2 - q1)) : (scr_coord_val)2;
		}
		if (dx <= q3) {
			return q3 > q2 ? (scr_coord_val)(2 - (4 * (dx - q2)) / (q3 - q2)) : (scr_coord_val)-2;
		}
		return crack_span > q3 ? (scr_coord_val)(-2 + (3 * (dx - q3)) / (crack_span - q3)) : (scr_coord_val)1;
	};

	// Helper: draw one vertical column x0..x0+w-1 across [offset.y, offset.y+size.h),
	// carving out the jagged craze gap when draw_break is true.
	auto draw_vstripe = [&](scr_coord_val x0, scr_coord_val w, PIXVAL col, bool dashed_stripe) {
		if (!draw_break) {
			if (!dashed_stripe) {
				display_fillbox_wh_clip_rgb(x0, offset.y, w, size.h, col, true);
			}
			else {
				for (int h = 1; h + 2 < size.h; h += 4) {
					display_fillbox_wh_clip_rgb(x0, offset.y + h, w, 2, col, true);
				}
			}
			return;
		}
		for (scr_coord_val px = x0; px < x0 + w; px++) {
			const scr_coord_val cut = cy + crack_dy(px);
			const scr_coord_val top_end = min(offset.y + size.h, cut - 2);
			const scr_coord_val bot_start = max(offset.y, cut + 3);
			if (!dashed_stripe) {
				if (top_end > offset.y) {
					display_vline_wh_clip_rgb(px, offset.y, top_end - offset.y, col, true);
				}
				if (offset.y + size.h > bot_start) {
					display_vline_wh_clip_rgb(px, bot_start, (offset.y + size.h) - bot_start, col, true);
				}
			}
			else {
				for (int h = 1; h + 2 < size.h; h += 4) {
					const scr_coord_val y0 = offset.y + h;
					const scr_coord_val y1 = y0 + 2;
					if (y1 <= top_end || y0 >= bot_start) {
						display_vline_wh_clip_rgb(px, y0, 2, col, true);
					}
				}
			}
		}
	};

	const PIXVAL alert_colval = (alert_level==1) ? COL_CAUTION : (alert_level==2) ? COL_WARNING : color_idx_to_rgb(COL_RED+1);
	// edge lines (only when not broken; a broken leg shows the jagged tear instead)
	if (alert_level && !draw_break) {
		switch (style) {
		default:
			display_blend_wh_rgb(offset.x + offset_x-2, offset.y, width+4, size.h, alert_colval, 60);
			break;
		case line_style::dashed:
		case line_style::thin:
			display_blend_wh_rgb(offset.x + offset_x,   offset.y, width,   size.h, alert_colval, 60);
			break;
		case line_style::reversed:
		case line_style::none:
			break;
		}
	}

	// base line/image
	switch (style) {
		case line_style::solid:
		default:
			draw_vstripe(offset.x + offset_x, width, base_color, false);
			break;
		case line_style::thin:
		{
			const uint8 border_width = 2 + D_ENTRY_NO_WIDTH % 2;
			draw_vstripe(offset.x + D_ENTRY_NO_WIDTH/2 - 3, border_width, base_color, false);
			break;
		}
		case line_style::doubled:
		{
			const uint8 border_width = width > 6 ? 3 : 2;
			draw_vstripe(offset.x + offset_x, border_width, base_color, false);
			draw_vstripe(offset.x + D_ENTRY_NO_WIDTH - 4 - offset_x - border_width, border_width, base_color, false);
			break;
		}
		case line_style::downward:
			for (uint8 i = 0; i < width; i++) {
				display_vline_wh_clip_rgb(offset.x+offset_x+i, offset.y, size.h -abs(width/2-i), base_color, true);
			}
			break;
		case line_style::dashed:
			draw_vstripe(offset.x + offset_x + 1, width - 2, base_color, true);
			break;
		case line_style::reversed:
			if (skinverwaltung_t::reverse_arrows) {
				display_color_img_with_tooltip(skinverwaltung_t::reverse_arrows->get_image_id(0), offset.x + (D_ENTRY_NO_WIDTH-10)/2, offset.y+2, 0, false, false, "Vehicles make a round trip between the schedule endpoints, visiting all stops in reverse after reaching the end.");
			}
			else {
				display_proportional_clip_rgb(offset.x, offset.y, translator::translate("[R]"), ALIGN_LEFT, SYSCOL_TEXT_STRONG, true);
			}
			break;
		case line_style::none:
			size = scr_size(0,0);
			break;
	}

	if (draw_break) {
		// Draw the crisp horizontal lightning-bolt fracture across the tear gap.
		scr_coord_val prev_y = cy + crack_dy(crack_left);
		for (scr_coord_val px = crack_left; px <= crack_right; px++) {
			const scr_coord_val cur_y = cy + crack_dy(px);
			const scr_coord_val y_top = min(prev_y, cur_y);
			const scr_coord_val y_bot = max(prev_y, cur_y);
			display_vline_wh_clip_rgb(px, y_top, (y_bot - y_top) + 2, COL_DANGER, true);
			prev_y = cur_y;
		}
	}

	if (leg_tooltip != NULL && leg_tooltip[0] != '\0') {
		const scr_coord mouse = get_mouse_pos();
		if (mouse.x >= crack_left - 1 && mouse.x <= crack_right + 1
			&& mouse.y >= offset.y && mouse.y <= offset.y + size.h) {
			win_set_tooltip(mouse + TOOLTIP_MOUSE_OFFSET, leg_tooltip, this);
		}
	}
	if (size != get_size()) {
		set_size(size);
	}
}


gui_waypoint_box_t::gui_waypoint_box_t(PIXVAL line_color, uint8 line_style, koord3d pos3d, waytype_t wt)
	: gui_colored_route_bar_t(line_color, line_style, false)
{
	entry_pos = pos3d;
	grund_t *gr = world()->lookup_kartenboden(entry_pos.get_2d());
	if (gr) {
		weg_t *weg = gr->get_weg(wt);
		if (weg) {
			player_nr = weg->get_owner_nr();
			if (player_nr==PLAYER_UNOWNED) {
				player_nr = PUBLIC_PLAYER_NR;
			}
		}
	}
}

void gui_waypoint_box_t::draw(scr_coord offset)
{
	gui_colored_route_bar_t::draw(offset);
	// draw waypoint symbol on the color bar
	offset += pos;
	scr_coord_val radius = L_ROUTEBAR_WIDTH >> 1;
	display_framed_circle_rgb(offset.x + size.w/2 - radius, offset.y + size.h/2 - radius, radius, color_idx_to_rgb(world()->get_player(player_nr)->get_player_color1() + env_t::gui_player_color_dark), highlight ? color_idx_to_rgb(COL_YELLOW) : color_idx_to_rgb(COL_WHITE));
}

bool gui_waypoint_box_t::infowin_event(const event_t *ev)
{
	if(entry_pos != koord3d::invalid) {
		if (IS_LEFTRELEASE(ev)) {
			halthandle_t halt = haltestelle_t::get_halt(entry_pos, world()->get_public_player());
			if (halt.is_bound()) {
				if( IS_SHIFT_PRESSED(ev) ) {
					halt->show_detail();
				}
				else {
					halt->show_info();
				}
				return true;
			}
			return false;
		}
		else if (IS_RIGHTRELEASE(ev)) {
			world()->get_viewport()->change_world_position(entry_pos);
			return true;
		}
	}
	return false;
}

gui_schedule_entry_number_t::gui_schedule_entry_number_t(uint8 number_, uint8 p_col, uint8 style_, scr_size size_, koord3d pos_)
{
	number = number_ + 1;
	style = style_;
	p_color_idx = p_col;
	size=size_;
	set_size(size);
	entry_pos = pos_;

	lb_number.set_align(gui_label_t::centered);
	lb_number.set_size(size);
	add_component(&lb_number);
}

void gui_schedule_entry_number_t::draw(scr_coord offset)
{
	const PIXVAL base_colval = color_idx_to_rgb(p_color_idx-p_color_idx%8 + 3);
	      PIXVAL text_colval = color_idx_to_rgb(p_color_idx-p_color_idx%8 + env_t::gui_player_color_dark);
	if (number > 99) {
		size.w = proportional_string_width("000") + 6;
	}

	// draw the back image
	switch (style) {
		case number_style::halt:
			display_filled_roundbox_clip(pos.x+offset.x+2, pos.y+offset.y,   size.w-4, size.h,   base_colval, false);
			text_colval = color_idx_to_rgb(COL_WHITE);
			break;
		case number_style::interchange:
			display_filled_roundbox_clip(pos.x+offset.x,   pos.y+offset.y,   size.w,   size.h,   base_colval, false);
			display_filled_roundbox_clip(pos.x+offset.x+2, pos.y+offset.y+2, size.w-4, size.h-4, highlight ? color_idx_to_rgb(COL_YELLOW) : color_idx_to_rgb(COL_WHITE), false);
			break;
		case number_style::depot:
			for (uint8 i = 0; i < 3; i++) {
				const scr_coord_val w = (size.w/2) * (i+1)/4;
				display_fillbox_wh_clip_rgb(pos.x+offset.x + (size.w - w*2)/2, pos.y+offset.y + i, w*2, 1, color_idx_to_rgb(91), false);
			}
			display_fillbox_wh_clip_rgb(pos.x+offset.x, pos.y+offset.y + 3, size.w, size.h - 3, color_idx_to_rgb(91), false);
			text_colval = color_idx_to_rgb(COL_WHITE);
			break;
		case number_style::none:
			display_fillbox_wh_clip_rgb(pos.x+offset.x + size.w/2 - D_ENTRY_NO_WIDTH/4+1, pos.y+offset.y, (D_ENTRY_NO_WIDTH-4)/2, size.h, base_colval, true);
			break;
		case number_style::waypoint:
		{
			const scr_coord_val bar_width = (D_ENTRY_NO_WIDTH-4)/2;
			const scr_coord_val radius = min(bar_width, size.h)/2;
			display_fillbox_wh_clip_rgb(pos.x+offset.x + size.w/2 - D_ENTRY_NO_WIDTH/4+1, pos.y+offset.y, bar_width, size.h, base_colval, true);
			display_framed_circle_rgb( pos.x+offset.x + size.w/2 - radius, pos.y+offset.y+ size.h/2-radius, radius, base_colval, highlight ? color_idx_to_rgb(COL_YELLOW) : color_idx_to_rgb(COL_WHITE));
			break;
		}
		default:
			display_fillbox_wh_clip_rgb(pos.x+offset.x, pos.y+offset.y, size.w, size.h, base_colval, false);
			text_colval = color_idx_to_rgb(COL_WHITE);
			break;
	}
	if (style != number_style::waypoint && number>0) {
		lb_number.buf().printf("%u", number);
		lb_number.set_color(text_colval);
	}
	lb_number.update();
	lb_number.set_fixed_width(size.w);

	gui_container_t::draw(offset);
}

bool gui_schedule_entry_number_t::infowin_event(const event_t *ev)
{
	if(entry_pos != koord3d::invalid) {
		if (IS_LEFTRELEASE(ev)) {
			halthandle_t halt = haltestelle_t::get_halt(entry_pos, world()->get_public_player());
			if (halt.is_bound()) {
				if( IS_SHIFT_PRESSED(ev) ) {
					halt->show_detail();
				}
				else {
					halt->show_info();
				}
				return true;
			}
			return false;
		}
		else if (IS_RIGHTRELEASE(ev)) {
			world()->get_viewport()->change_world_position(entry_pos);
			return true;
		}
	}
	return false;
}

gui_convoy_arrow_t::gui_convoy_arrow_t(PIXVAL col, bool rev, scr_size size_)
{
	color = col;
	reverse = rev;
	size = size_;
	set_size(size);
}

void gui_convoy_arrow_t::draw(scr_coord offset)
{
	offset += pos+padding;
	display_convoy_arrow_wh_clip_rgb(offset.x, offset.y, size.w - (padding.w<<1), size.h - (padding.h<<1), color, reverse, false);
}
