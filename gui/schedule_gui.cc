/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "../simline.h"
#include "../simcolor.h"
#include "../simdepot.h"
#include "../simhalt.h"
#include "../simworld.h"
#include "../simmenu.h"
#include "../simconvoi.h"
#include "../simtool.h"
#include "../display/simgraph.h"
#include "../display/viewport.h"

#include "../utils/simstring.h"
#include "../utils/cbuffer_t.h"

#include "../boden/grund.h"

#include "../obj/zeiger.h"

#include "../dataobj/schedule.h"
#include "../dataobj/loadsave.h"
#include "../dataobj/translator.h"
#include "../dataobj/environment.h"

#include "../player/simplay.h"
#include "../vehicle/vehicle.h"

#include "../tpl/vector_tpl.h"

#include <algorithm>

#include "depot_frame.h"
#include "fleet_management_frame.h"
#include "gui_theme.h"
#include "schedule_gui.h"
#include "line_item.h"

#include "components/gui_button.h"
#include "components/gui_textarea.h"
#include "components/gui_waytype_image_box.h"
#include "minimap.h"
#include "consist_order_gui.h"
#include "convoy_item.h"

static karte_ptr_t welt;

enum schedule_picker_purpose_t {
	schedule_purpose_couple = 1,
	schedule_purpose_uncouple,
	schedule_purpose_trigger
};

static const char *schedule_picker_line_name(linehandle_t line)
{
	return line.is_bound() ? line->get_name() : translator::translate("No line");
}

static uint32 schedule_picker_line_vehicles(linehandle_t line)
{
	uint32 vehicles = 0;
	for (uint32 i = 0; i < line->count_convoys(); i++) {
		vehicles += line->get_convoy(i)->get_vehicle_count();
	}
	return vehicles;
}

static void schedule_picker_consist_depot_text(convoihandle_t cnv, char *buf, size_t size)
{
	const koord3d pos = cnv->get_home_depot();
	const grund_t *const gr = pos != koord3d::invalid ? world()->lookup(pos) : NULL;
	const depot_t *const depot = gr != NULL ? gr->get_depot() : NULL;
	if (depot != NULL) {
		snprintf(buf, size, "%s %s", depot->get_name(), pos.get_2d().get_fullstr());
	}
	else if (pos != koord3d::invalid) {
		snprintf(buf, size, "%s", pos.get_2d().get_fullstr());
	}
	else {
		snprintf(buf, size, "%s", translator::translate("Not set"));
	}
}

// Picker model for a line or Consist target of the selected schedule entry.
// It lists the lines or convoys of the schedule's way type registered at the
// current stop, plus a row that clears the target, and reports the chosen
// object to the schedule window while that window is still open.
class schedule_target_picker_model_t : public fleet_picker_model_t
{
	schedule_gui_t *frame;
	player_t *player;
	halthandle_t halt;
	waytype_t waytype;
	bool consist_mode;
	uint16 current_id;
	linehandle_t exclude_line;
	sint32 purpose;
	ptrdiff_t host_magic;
	const char *title;
	vector_tpl<linehandle_t> lines;
	vector_tpl<convoihandle_t> convoys;

public:
	schedule_target_picker_model_t(schedule_gui_t *frame_, player_t *player_, halthandle_t halt_,
		waytype_t waytype_, bool consist_mode_, uint16 current_id_,
		linehandle_t exclude_line_, sint32 purpose_) :
		frame(frame_), player(player_), halt(halt_), waytype(waytype_),
		consist_mode(consist_mode_), current_id(current_id_),
		exclude_line(exclude_line_), purpose(purpose_),
		host_magic(frame_ != NULL ? frame_->get_window_magic() : 0)
	{
		title = translator::translate(consist_mode ? "Choose a consist" : "Choose a line");
	}

	void collect_candidates(bool, waytype_t) OVERRIDE
	{
		lines.clear();
		convoys.clear();
		if (!halt.is_bound()) {
			return;
		}
		if (consist_mode) {
			for (uint32 i = 0; i < halt->registered_convoys.get_count(); i++) {
				const convoihandle_t cnv = halt->registered_convoys[i];
				if (!cnv.is_bound() || cnv->get_schedule() == NULL
					|| cnv->get_schedule()->get_waytype() != waytype) {
					continue;
				}
				convoys.append(cnv);
			}
			sort_candidates(0, false);
		}
		else {
			for (uint32 i = 0; i < halt->registered_lines.get_count(); i++) {
				const linehandle_t line = halt->registered_lines[i];
				if (!line.is_bound() || line->get_schedule() == NULL
					|| line->get_schedule()->get_waytype() != waytype
					|| (exclude_line.is_bound() && line.get_id() == exclude_line.get_id())) {
					continue;
				}
				lines.append(line);
			}
			sort_candidates(0, false);
		}
	}

	void sort_candidates(uint8 column, bool reverse) OVERRIDE
	{
		const uint8 column_count = consist_mode ? 4 : 3;
		if (column >= column_count) {
			return;
		}
		if (consist_mode) {
			std::sort(convoys.begin(), convoys.end(), [column](const convoihandle_t &a, const convoihandle_t &b) {
				int cmp = 0;
				switch (column) {
					case 0: cmp = strcmp(a->get_name(), b->get_name()); break;
					case 1: cmp = strcmp(schedule_picker_line_name(a->get_line()), schedule_picker_line_name(b->get_line())); break;
					case 2: cmp = (int)a->get_vehicle_count() - (int)b->get_vehicle_count(); break;
					case 3: {
						char a_depot[192], b_depot[192];
						schedule_picker_consist_depot_text(a, a_depot, sizeof(a_depot));
						schedule_picker_consist_depot_text(b, b_depot, sizeof(b_depot));
						cmp = strcmp(a_depot, b_depot);
						break;
					}
				}
				if (cmp == 0) {
					cmp = strcmp(a->get_name(), b->get_name());
				}
				return cmp < 0;
			});
			if (reverse) {
				std::reverse(convoys.begin(), convoys.end());
			}
		}
		else {
			std::sort(lines.begin(), lines.end(), [column](const linehandle_t &a, const linehandle_t &b) {
				int cmp = 0;
				switch (column) {
					case 0: cmp = strcmp(a->get_name(), b->get_name()); break;
					case 1: cmp = (int)a->count_convoys() - (int)b->count_convoys(); break;
					case 2: cmp = (int)schedule_picker_line_vehicles(a) - (int)schedule_picker_line_vehicles(b); break;
				}
				if (cmp == 0) {
					cmp = strcmp(a->get_name(), b->get_name());
				}
				return cmp < 0;
			});
			if (reverse) {
				std::reverse(lines.begin(), lines.end());
			}
		}
	}

	void fill_rows(gui_scrolled_list_t &list, const scr_coord_val *widths) OVERRIDE
	{
		const uint8 column_count = get_column_count();
		list.new_component<fleet_row_t>(column_count);
		fleet_row_t *const none_row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
		if (none_row != NULL) {
			none_row->set_column_widths(widths, column_count);
			none_row->set_cell(0, translator::translate(consist_mode ? "No consist" : "No line"), SYSCOL_TEXT_INACTIVE);
			for (uint8 c = 1; c < column_count; c++) {
				none_row->set_cell(c, "-");
			}
			none_row->selected = current_id == 0;
		}
		if (consist_mode) {
			for (uint32 i = 0; i < convoys.get_count(); i++) {
				const convoihandle_t cnv = convoys[i];
				list.new_component<fleet_row_t>(column_count);
				fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
				if (row == NULL) {
					continue;
				}
				row->set_column_widths(widths, column_count);
				const image_id image = cnv->get_vehicle_count() > 0 ? cnv->front()->get_desc()->get_base_image() : IMG_EMPTY;
				const uint8 owner_nr = cnv->get_owner() != NULL ? cnv->get_owner()->get_player_nr() : player->get_player_nr();
				row->set_name_cell(cnv->get_name(), image, owner_nr);
				row->set_cell(1, schedule_picker_line_name(cnv->get_line()));
				row->set_cell(2, (sint64)cnv->get_vehicle_count());
				char depot[192];
				schedule_picker_consist_depot_text(cnv, depot, sizeof(depot));
				row->set_cell(3, depot);
				row->selected = current_id != 0 && cnv.get_id() == current_id;
			}
		}
		else {
			for (uint32 i = 0; i < lines.get_count(); i++) {
				const linehandle_t line = lines[i];
				list.new_component<fleet_row_t>(column_count);
				fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
				if (row != NULL) {
					row->set_column_widths(widths, column_count);
					row->set_cell(0, line->get_name(), line->get_line_color());
					row->set_cell(1, (sint64)line->count_convoys());
					row->set_cell(2, (sint64)schedule_picker_line_vehicles(line));
					row->selected = current_id != 0 && line.get_id() == current_id;
				}
			}
		}
	}

	void report(const vector_tpl<sint32> &selection) OVERRIDE
	{
		if (selection.empty() || selection[0] < 0) {
			return;
		}
		const uint32 index = (uint32)selection[0];
		if (index == 0) {
			if (is_host_live()) {
				frame->apply_picked_target(purpose, linehandle_t(), convoihandle_t());
			}
			return;
		}
		const uint32 entry = index - 1;
		if (!is_host_live()) {
			return;
		}
		if (consist_mode) {
			if (entry < convoys.get_count()) {
				frame->apply_picked_target(purpose, linehandle_t(), convoys[entry]);
			}
		}
		else if (entry < lines.get_count()) {
			frame->apply_picked_target(purpose, lines[entry], convoihandle_t());
		}
	}

	void append_row_keys(vector_tpl<uint64> &keys) const OVERRIDE
	{
		// The clear-target row uses 0; object ids are offset by 1.
		keys.append(0);
		if (consist_mode) {
			for (const convoihandle_t cnv : convoys) {
				keys.append(1 + (uint64)cnv.get_id());
			}
		}
		else {
			for (const linehandle_t line : lines) {
				keys.append(1 + (uint64)line.get_id());
			}
		}
	}

	player_t *get_player() const OVERRIDE { return player; }
	const char *get_title() const OVERRIDE { return title; }
	uint8 get_column_count() const OVERRIDE { return consist_mode ? 4 : 3; }
	const char *get_column_title(uint8 column) const OVERRIDE
	{
		static const char *const line_titles[3] = { "Line", "Consists", "Vehicles" };
		static const char *const consist_titles[4] = { "Consist", "Line", "Vehicles", "Home depot" };
		if (consist_mode) {
			return column < 4 ? consist_titles[column] : "";
		}
		return column < 3 ? line_titles[column] : "";
	}
	scr_coord_val get_column_width(uint8 column) const OVERRIDE
	{
		static const scr_coord_val line_widths[3] = { 240, 80, 80 };
		static const scr_coord_val consist_widths[4] = { 240, 140, 75, 190 };
		if (consist_mode) {
			return column < 4 ? consist_widths[column] : 0;
		}
		return column < 3 ? line_widths[column] : 0;
	}
	scr_coord_val get_minimum_width() const OVERRIDE { return consist_mode ? 700 : 520; }
	bool is_host_live() const OVERRIDE { return frame != NULL && host_magic != 0 && win_get_magic(host_magic) == frame; }
};


#define L_ENTRY_NO_HEIGHT (LINESPACE+4)
#define L_ENTRY_NO_WIDTH (proportional_string_width("88")+6)

// helper class
gui_wait_loading_schedule_t::gui_wait_loading_schedule_t(uint32 flags_, uint16 val_)
{
	val = val_;
	flags = flags_;
	size.h = L_ENTRY_NO_HEIGHT;
}

void gui_wait_loading_schedule_t::draw(scr_coord offset)
{
	const scr_coord_val img_width = skinverwaltung_t::goods->get_image(0)->get_pic()->w;
	scr_coord_val left = img_width+2;
	size.w = img_width + 8; // symbol_width + margin + border*2 + bar_width
	if (val || flags & schedule_entry_t::discharge_payload || flags & schedule_entry_t::pick_up_only || flags & schedule_entry_t::set_down_only) {
		display_color_img(skinverwaltung_t::goods->get_image_id(0), pos.x+offset.x, pos.y+offset.y + D_GET_CENTER_ALIGN_OFFSET(skinverwaltung_t::goods->get_image(0)->get_pic()->h, size.h), 0, false, false);
		if (val || flags & schedule_entry_t::discharge_payload) {
			const PIXVAL bgcolor = val ? color_idx_to_rgb(MN_GREY2) : color_idx_to_rgb(COL_RED+1);
			display_ddd_box_clip_rgb(   pos.x+offset.x+left,   pos.y+offset.y,   6, size.h,   color_idx_to_rgb(MN_GREY0), color_idx_to_rgb(MN_GREY4)); // frame
			display_fillbox_wh_clip_rgb(pos.x+offset.x+left+1, pos.y+offset.y+1, 4, size.h-2, bgcolor, true);                                          // background
			if (val) {
				const scr_coord_val bar_height = (size.h-2)*val/100;
				display_fillbox_wh_clip_rgb(pos.x+offset.x+left+1, pos.y+offset.y+(size.h-2)+1-bar_height, 4, bar_height, COL_IN_TRANSIT, true);       // load limit
			}
			left += 6;
		}
		if (flags & schedule_entry_t::pick_up_only) {
			left += display_fluctuation_triangle_rgb(pos.x+offset.x+left+1, pos.y+offset.y+D_GET_CENTER_ALIGN_OFFSET(7, size.h), 7, false, 1);
		}
		else if(flags & schedule_entry_t::set_down_only){
			left += display_fluctuation_triangle_rgb(pos.x+offset.x+left+1, pos.y+offset.y+D_GET_CENTER_ALIGN_OFFSET(7, size.h), 7, false, -1);
		}
		size.w = left+1;
		set_size(size);
	}
}


#define L_COUPLE_ORDER_LABEL_WIDTH (proportional_string_width("88")+D_H_SPACE)
gui_schedule_couple_order_t::gui_schedule_couple_order_t(uint16 leave_, uint16 join_)
{
	leave = leave_;
	join = join_;
	size.h = L_ENTRY_NO_HEIGHT;
	lb_leave.init(color_idx_to_rgb(COL_WHITE), gui_label_t::centered);
	lb_leave.set_pos(scr_coord(0, 2));
	lb_leave.set_size(scr_size(L_COUPLE_ORDER_LABEL_WIDTH, D_LABEL_HEIGHT));
	lb_join.init(color_idx_to_rgb(COL_WHITE), gui_label_t::centered);
	lb_join.set_size(scr_size(L_COUPLE_ORDER_LABEL_WIDTH, D_LABEL_HEIGHT));
	lb_leave.set_fixed_width(L_COUPLE_ORDER_LABEL_WIDTH);
	lb_join.set_fixed_width(L_COUPLE_ORDER_LABEL_WIDTH);
	add_component(&lb_leave);
	add_component(&lb_join);
}

void gui_schedule_couple_order_t::draw(scr_coord offset)
{
	scr_coord_val total_x = 0;
	if (leave || join) {
		lb_leave.set_visible(leave);
		lb_join.set_visible(join);
		if (leave) {
			display_veh_form_wh_clip_rgb(pos.x+offset.x, pos.y+offset.y+2, L_COUPLE_ORDER_LABEL_WIDTH + LINESPACE/2, LINEASCENT+2, SYSCOL_DOWN_TRIANGLE, true, true, 3, HAS_POWER|BIDIRECTIONAL);
			lb_leave.buf().printf("%u", leave);
			total_x += L_COUPLE_ORDER_LABEL_WIDTH + LINESPACE/2;
		}
		if (join) {
			display_veh_form_wh_clip_rgb(pos.x+offset.x + total_x, pos.y+offset.y+2, L_COUPLE_ORDER_LABEL_WIDTH + LINESPACE/2, LINEASCENT+2, SYSCOL_UP_TRIANGLE, true, false, 3, HAS_POWER|BIDIRECTIONAL);
			lb_join.buf().printf("%u", join);
			lb_join.set_pos(scr_coord(total_x + LINESPACE/2, 2));
			total_x += L_COUPLE_ORDER_LABEL_WIDTH + LINESPACE/2;
		}
		lb_leave.update();
		lb_join.update();
		gui_container_t::draw(offset);
	}
	size.w = total_x;
}



gui_schedule_entry_t::gui_schedule_entry_t(player_t* pl, schedule_entry_t e, uint n, bool air_wt, uint8 line_color_index) :
	referring_plate(0),
	stop(&stop_buf, 240),
	entry_no(n, pl->get_player_nr(), 0), wpbox(0,0,e.pos), // <-- mod here for EX15
	reformation_badge(SYSCOL_TH_TEXT_TOP, gui_label_t::centered, SYSCOL_TH_BACKGROUND_TOP)
{
	player = pl;
	entry  = e;
	// Seed the range-stop marker from the schedule_entry_t argument so that
	// rows created outside schedule_gui_stats_t (uncouple_entry_picker_t, and
	// the rows built by schedule_gui_t::update_uncouple_entry_display() and
	// schedule_gui_t::update_couple_entry_display()) show a forced range stop
	// without a marker refresh.
	range_info.forced = entry.is_flag_set(schedule_entry_t::force_range_stop);
	number = n;
	is_current = false;
	is_air_wt = air_wt;
	set_table_layout(9,0);
	set_spacing(scr_size(1,0));
	set_alignment(ALIGN_LEFT | ALIGN_TOP);

	add_table(1,1)->set_margin(scr_size(0, 2), scr_size(0, 0));
	{
		bt_del.init(button_t::imagebox, NULL);
		bt_del.set_image(skinverwaltung_t::gadget->get_image_id(SKIN_GADGET_CLOSE));
		bt_del.set_size(gui_theme_t::gui_arrow_left_size);
		bt_del.background_color = color_idx_to_rgb(COL_RED);
		bt_del.add_listener(this);
		add_component(&bt_del);
	}
	end_table();
	//new_component<gui_margin_t>(D_H_SPACE); // UI TODO: Use variables to make the right margins

	img_layover.set_image(skinverwaltung_t::layover ? skinverwaltung_t::layover->get_image_id(0) : IMG_EMPTY, true);
	img_layover.set_tooltip(translator::translate("if_this_is_set,_convoy_will_go_into_lay_over_state_at_this_stop"));
	img_layover.set_rigid(true); // false breaks the layout
	img_layover.set_visible(false);
	add_component(&img_layover); //1

	img_hourglass.set_image(skinverwaltung_t::waiting_time ? skinverwaltung_t::waiting_time->get_image_id(0) : IMG_EMPTY, true);
	img_hourglass.set_rigid(true);
	img_hourglass.set_visible(entry.is_flag_set(schedule_entry_t::wait_for_time) || (entry.minimum_loading > 0 && entry.waiting_time_shift > 0));
	add_component(&img_hourglass); //2

	wait_loading = new_component<gui_wait_loading_schedule_t>(entry.flags, entry.minimum_loading); // 3

	entry_no.set_visible(true);
	entry_no.set_rigid(false);
	wpbox.set_visible(false);
	wpbox.set_rigid(false);
	wpbox.set_flexible_height(true);
	cont_entry_no = add_table(2,1);
	cont_entry_no->set_spacing(scr_size(0,0));
	{
		add_component(&entry_no);
		add_component(&wpbox);
	}
	end_table();

	// Vertical stop block: stop name and inline badges on top, replenishment
	// wait row directly underneath so it is clearly separate from the stop
	// name while visually belonging to this stop.
	cont_stop_block = add_table(1, 0); // 5
	cont_stop_block->set_spacing(scr_size(0, 1));
	cont_stop_block->set_shrink_to_min(true);
	{
		cont_stop_row = add_table(7,1);
		cont_stop_row->set_alignment(ALIGN_LEFT | ALIGN_CENTER_V);
		cont_stop_row->set_shrink_to_min(true);
		{
			img_nc_alert.set_image(skinverwaltung_t::alerts ? skinverwaltung_t::alerts->get_image_id(4) : IMG_EMPTY, true);
			img_nc_alert.set_tooltip(translator::translate("NO CONTROL TOWER"));
			img_nc_alert.set_visible(false);
			add_component(&img_nc_alert); // 5-1

			couple_order = new_component<gui_schedule_couple_order_t>(entry.condition_bitfield_receiver, entry.condition_bitfield_broadcaster); // 5-2
			reformation_badge.set_visible(false);
			reformation_badge.set_rigid(false);
			reformation_badge.set_padding(scr_size(3, 1));
			add_component(&reformation_badge);

			add_component(&stop); // 5-4

			img_ignore_choose.set_image(skinverwaltung_t::ignore_choose ? skinverwaltung_t::ignore_choose->get_image_id(0) : skinverwaltung_t::alerts ? skinverwaltung_t::alerts->get_image_id(1) : IMG_EMPTY, true);
			img_ignore_choose.set_tooltip(translator::translate("If this is set, choose signals will be ignored while this convoy is heading to this destination."));
			img_ignore_choose.set_rigid(false);
			img_ignore_choose.set_visible(false);
			add_component(&img_ignore_choose); //5-5

			lb_reverse.set_visible(true);
			lb_reverse.buf().append("[<<]");
			lb_reverse.set_color(SYSCOL_TEXT_STRONG);
			lb_reverse.update();
			add_component(&lb_reverse); // 5-6

			referring_marker.set_table_layout(2,1);
			referring_marker.set_spacing(scr_size(1,0));
			referring_marker.add_component(&referring_plate);
			referring_marker.add_component(&lb_referring_more);
			referring_marker.set_visible(false);
			add_component(&referring_marker); // 5-7
		}
		end_table();

		cont_refuel_row = add_table(2, 1);
		cont_refuel_row->set_spacing(scr_size(D_H_SPACE / 2, 0));
		cont_refuel_row->set_alignment(ALIGN_LEFT | ALIGN_CENTER_V);
		cont_refuel_row->set_shrink_to_min(true);
		cont_refuel_row->set_rigid(false);
		cont_refuel_row->set_visible(false);
		{
			img_refuel.set_image(skinverwaltung_t::vehicle_replenishment ? skinverwaltung_t::vehicle_replenishment->get_image_id(0)
				: (skinverwaltung_t::refuel ? skinverwaltung_t::refuel->get_image_id(1) : IMG_EMPTY), true);
			img_refuel.set_tooltip(translator::translate("if_this_is_set,_this_stop_will_at_all_times_be_considered_a_range_stop"));
			add_component(&img_refuel);
			add_component(&lb_refuel_wait);
		}
		end_table();
	}
	end_table();

	new_component<gui_fill_t>(); // 7
	cont_pos = add_table(2,1); //8
	cont_pos->set_spacing(NO_SPACING);
	cont_pos->set_margin(scr_size(0, 2), scr_size(0, 0));
	{
		// pos button and label
		bt_pos.set_typ(button_t::posbutton_automatic);
		bt_pos.set_targetpos3d(entry.pos);
		add_component(&bt_pos); // 8-1
		lb_pos.set_align(gui_label_t::right);
		lb_pos.buf().printf("(%s) ", entry.pos.get_str());
		lb_pos.set_tooltip(translator::translate("can_also_jump_to_the_coordinate_by_right-clicking_on_the_entry"));
		lb_pos.update();
		lb_pos.set_fixed_width(lb_pos.get_min_size().w + D_H_SPACE);
		add_component(&lb_pos); // 8-2
	}
	end_table();
	new_component<gui_empty_t>(); // 9

	// 2nd row
	lb_distance.set_fixed_width(proportional_string_width("(0000km) "));
	lb_distance.set_align(gui_label_t::right);
	lb_distance.set_rigid(true);
	lb_distance.buf().append("");
	lb_distance.update();
	add_component(&lb_distance, 4); // 5

	PIXVAL base_color;
	switch (line_color_index) {
		case 254:
			base_color = color_idx_to_rgb(player->get_player_color1()+4);
			break;
		case 255:
			base_color = color_idx_to_rgb(player->get_player_color1()+2);
			break;
		default:
			base_color = line_color_idx_to_rgb(line_color_index);
			break;
	}
	route_bar = new_component<gui_colored_route_bar_t>(base_color, 0, true); // 6
	wpbox.set_color(base_color);
	route_bar->set_visible(true);

	lb_speed_limit.set_color(SYSCOL_TEXT_STRONG);
	add_component(&lb_speed_limit); // 7
	new_component<gui_fill_t>();  //8
	new_component<gui_empty_t>(); // 9

	update_label();
	update_range_stop_marker();
}

void gui_schedule_entry_t::update_label()
{
	halthandle_t halt = haltestelle_t::get_halt(entry.pos, player);
	wait_loading->init_data(entry.flags, entry.minimum_loading);
	couple_order->set_value(entry.condition_bitfield_receiver, entry.condition_bitfield_broadcaster);

	bool no_control_tower = false; // This flag is left in case the pakset doesn't have alert symbols. UI TODO: Make this unnecessary
	wpbox.set_visible(false);
	if(welt->lookup(entry.pos) && welt->lookup(entry.pos)->get_depot() != NULL){
		// Depot check must come first, as depot and dock tiles can overlap at sea
		entry_no.set_number_style(gui_schedule_entry_number_t::number_style::depot);
		entry_no.set_color(player->get_player_color1());
	}
	else if (halt.is_bound()) {
		const bool is_interchange = (halt->registered_lines.get_count() + halt->registered_convoys.get_count())>1;
		entry_no.set_number_style(is_interchange ? gui_schedule_entry_number_t::number_style::interchange : gui_schedule_entry_number_t::number_style::halt);
		entry_no.set_color(halt->get_owner()->get_player_color1());

		if (is_air_wt) {
			img_nc_alert.set_visible(halt->has_no_control_tower());
			if (!halt->has_no_control_tower() && !skinverwaltung_t::alerts) {
				no_control_tower = true;
			}
		}
	}
	else {
		entry_no.set_number_style(gui_schedule_entry_number_t::number_style::waypoint);
		entry_no.set_color(player->get_player_color1()); // can't get the owner of the way without passing the value of waytype
		wpbox.set_visible(true);
	}
	entry_no.set_visible(!wpbox.is_visible());

	img_layover.set_visible(entry.is_flag_set(schedule_entry_t::lay_over));

	if (entry.is_flag_set(schedule_entry_t::ignore_choose)) {
		lb_pos.set_color(color_idx_to_rgb(COL_BLUE));
		img_ignore_choose.set_visible(true);
	}
	else {
		lb_pos.set_color(SYSCOL_TEXT);
		img_ignore_choose.set_visible(false);
	}

	cbuffer_t raw_stop;
	schedule_t::gimme_stop_name(raw_stop, world(), player, entry, no_control_tower); // UI TODO: After porting the function, remove this function
	// Strip trailing spaces appended by gimme_stop_name(): a trailing space at
	// the wrap width causes gui_fixedwidth_textarea_t to emit an empty line.
	const char *raw_str = (const char *)raw_stop;
	size_t trimmed_len = strlen(raw_str);
	while (trimmed_len > 0 && raw_str[trimmed_len - 1] == ' ') {
		trimmed_len--;
	}
	stop_buf.clear();
	stop_buf.append(raw_str, trimmed_len);
	update_stop_wrap();

	img_hourglass.set_visible(entry.is_flag_set(schedule_entry_t::wait_for_time) || (entry.minimum_loading > 0 && entry.waiting_time_shift > 0));
	lb_reverse.set_visible(entry.reverse == 1);

	if (entry.max_speed_kmh != 65535) {
		lb_speed_limit.buf().printf("%u %s", entry.max_speed_kmh, "km/h");
	}
	else {
		lb_speed_limit.buf().clear();
	}
	lb_speed_limit.update();
}


void gui_schedule_entry_t::set_available_width(scr_coord_val row_width)
{
	if (available_row_width == row_width) {
		return;
	}
	available_row_width = row_width;
	update_stop_wrap();
}


void gui_schedule_entry_t::set_pos_text_width(scr_coord_val width)
{
	if (width > 0) {
		lb_pos.set_fixed_width(width + D_H_SPACE);
	}
}


void gui_schedule_entry_t::update_stop_wrap()
{
	// Sum the fixed columns explicitly (including row-2 colspan lb_distance)
	// so a wide replenishment sub-row does not skew the stop-name wrap width.
	const scr_coord_val row1_0_3_w =
		(bt_del.is_visible() ? bt_del.get_min_size().w : 0)
		+ img_layover.get_min_size().w
		+ img_hourglass.get_min_size().w
		+ wait_loading->get_min_size().w + 3;
	const scr_coord_val cols_0_3_w = max(row1_0_3_w, lb_distance.get_min_size().w);
	const scr_coord_val col4_w = max(
		cont_entry_no ? cont_entry_no->get_min_size().w : (scr_coord_val)0,
		route_bar ? route_bar->get_min_size().w : (scr_coord_val)0);
	const scr_coord_val inner_other_w = cont_stop_row
		? max((scr_coord_val)0, cont_stop_row->get_min_size().w - stop.get_min_size().w)
		: 0;
	const scr_coord_val right_w = cont_pos ? cont_pos->get_min_size().w : 0;
	const scr_coord_val overhead = 12;
	const scr_coord_val avail_w = available_row_width > 0
		? max((scr_coord_val)80, available_row_width - cols_0_3_w - col4_w - inner_other_w - right_w - overhead)
		: 240;
	const scr_coord_val natural_w = (scr_coord_val)display_calc_proportional_string_len_width((const char *)stop_buf, stop_buf.len()) + 2;
	const scr_coord_val target_w = max((scr_coord_val)1, min(natural_w, avail_w));
	if (stop.get_size().w != target_w) {
		stop.set_width(target_w);
	}
	else {
		stop.recalc_size();
	}
}

void gui_schedule_entry_t::set_range_stop_marker(const schedule_range_stop_info_t &info)
{
	if (info == range_info) {
		return;
	}
	range_info = info;
	update_range_stop_marker();
}

void gui_schedule_entry_t::update_refuel_color()
{
	if (is_current) {
		lb_refuel_wait.set_color(SYSCOL_LIST_TEXT_SELECTED_FOCUS);
		return;
	}
	if (range_info.forced && !range_info.is_depot && !range_info.halt_replenishes) {
		lb_refuel_wait.set_color(COL_DANGER);
	}
	else if (range_info.is_depot) {
		lb_refuel_wait.set_color(SYSCOL_TEXT_WEAK);
	}
	else if (range_info.wait_covered) {
		lb_refuel_wait.set_color(COL_SAFETY);
	}
	else {
		lb_refuel_wait.set_color(SYSCOL_TEXT_STRONG);
	}
}


void gui_schedule_entry_t::update_range_stop_marker()
{
	const bool marked = range_info.forced || range_info.automatic;
	if (cont_refuel_row) {
		cont_refuel_row->set_visible(marked);
	}
	if (!marked) {
		return;
	}

	const image_id icon = skinverwaltung_t::vehicle_replenishment
		? skinverwaltung_t::vehicle_replenishment->get_image_id(0)
		: (skinverwaltung_t::refuel ? skinverwaltung_t::refuel->get_image_id(range_info.forced ? 1 : 0) : IMG_EMPTY);
	img_refuel.set_image(icon, true);

	refuel_tooltip.clear();
	lb_refuel_wait.buf().clear();
	char time_buf[32];
	time_buf[0] = '\0';
	if (range_info.wait_seconds > 0) {
		welt->sprintf_time_secs(time_buf, lengthof(time_buf), range_info.wait_seconds);
	}
	char full_time_buf[32];
	full_time_buf[0] = '\0';
	if (range_info.full_wait_seconds > 0) {
		welt->sprintf_time_secs(full_time_buf, lengthof(full_time_buf), range_info.full_wait_seconds);
	}

	// Category 1: Forced range stop whose halt has no matching facility.
	if (range_info.forced && !range_info.is_depot && !range_info.halt_replenishes) {
		lb_refuel_wait.buf().append(translator::translate("No replenishment here"));
		refuel_tooltip.append(translator::translate("Force range stop is set, but this stop has no facility to replenish this consist. Add a suitable building here, clear Force range stop in Details, or add a depot to the schedule."));
	}
	// Category 2: Depot replenishment.
	else if (range_info.is_depot) {
		lb_refuel_wait.buf().append(translator::translate(range_info.conditional_depot
			? "Replenish in depot (if needed)" : "Replenish in depot"));
		refuel_tooltip.append(translator::translate(range_info.conditional_depot
			? "Conditional depot visit: visited only when maintenance or replenishment is needed. The depot restores range during the visit with no separate wait."
			: "Depot replenishment: the depot restores this consist's range during the visit with no separate wait."));
	}
	// Category 3: Every range-limited vehicle is already replaced by an order here.
	else if (range_info.wait_covered) {
		lb_refuel_wait.buf().append(translator::translate("Replenish: 0:00 (replaced)"));
		if (full_time_buf[0] != '\0') {
			refuel_tooltip.printf(translator::translate("The consist order here replaces every range-limited vehicle, avoiding the %s replenishment wait (a brief shunting pause still applies). If no fresh vehicle is waiting here, the consist waits %s to replenish instead."),
				full_time_buf, full_time_buf);
		}
		else {
			refuel_tooltip.append(translator::translate("This stop is a replenishment point, but the consist order replaces every range-limited vehicle here."));
		}
	}
	else {
		// Halt replenishment wait label.
		if (range_info.forced) {
			if (time_buf[0] != '\0') {
				lb_refuel_wait.buf().printf(translator::translate("Replenish: %s (forced)"), time_buf);
			}
			else {
				lb_refuel_wait.buf().append(translator::translate("Forced range stop"));
			}
		}
		else if (time_buf[0] != '\0') {
			lb_refuel_wait.buf().printf(translator::translate("Replenish: %s"), time_buf);
		}
		else {
			lb_refuel_wait.buf().append(translator::translate("Replenish"));
		}

		// Threshold distinguishing a long replenishment dwell (such as resting
		// draught animals or slow charging) from a brief fuel or water stop.
		const bool long_wait = range_info.wait_seconds >= 1800;
		const bool is_air_or_water = range_info.waytype == air_wt || range_info.waytype == water_wt;
		const char *wait_str = time_buf[0] != '\0' ? time_buf : "0:00";

		// Category 4: Draught animals / biological traction with limited range
		// and a long replenishment dwell (checked before water_wt so horse-drawn
		// canal barges receive draught-animal staging guidance too).
		if (range_info.has_bio_limiting && long_wait) {
			if (range_info.is_multi_vehicle) {
				refuel_tooltip.printf(translator::translate(range_info.forced
					? "Forced replenishment stop: draught animals rest here for %s on every visit. To avoid this long wait, stage fresh animals at this stop and swap them in using a consist order on the Modify consist tab; the tired animals will recover here while the service continues."
					: "Draught animals rest here for %s because remaining range does not reach the next replenishment point. To avoid this long wait, stage fresh animals at this stop and swap them in using a consist order on the Modify consist tab; the tired animals will recover here while the service continues."),
					wait_str);
			}
			else {
				refuel_tooltip.printf(translator::translate(range_info.forced
					? "Forced replenishment stop: draught animals rest here for %s on every visit. Because this is a single indivisible vehicle, the animals cannot be swapped separately at this stop."
					: "Draught animals rest here for %s because remaining range does not reach the next replenishment point. Because this is a single indivisible vehicle, the animals cannot be swapped separately at this stop."),
					wait_str);
			}
		}
		// Category 5: Aircraft and powered ships (normal turnaround refuelling;
		// no swap or staging action advised).
		else if (is_air_or_water) {
			refuel_tooltip.printf(translator::translate(range_info.forced
				? "Forced replenishment stop: refuels here alongside loading on every visit (%s)."
				: "Refuels here alongside loading (%s), as remaining range does not reach the next replenishment point."),
				wait_str);
		}
		// Category 6: Battery / fuel-cell bi-mode vehicle that can recharge
		// on the move from electrified ways.
		else if (range_info.has_electric_rechargeable_limiting) {
			refuel_tooltip.printf(translator::translate(range_info.forced
				? "Forced replenishment stop: recharges here alongside loading on every visit (%s). Electrifying more of the route allows this consist to recharge while running on electric power instead of stopping."
				: "Recharges here alongside loading (%s). Electrifying more of the route allows this consist to recharge while running on electric power instead of stopping."),
				wait_str);
		}
		// Category 7: Multi-vehicle land consist with a long non-bio dwell.
		else if (range_info.is_multi_vehicle && long_wait) {
			refuel_tooltip.printf(translator::translate(range_info.forced
				? "Forced replenishment stop: replenishes here alongside loading on every visit (%s). To avoid a long wait, a fresh powered vehicle waiting at this stop can be swapped in using a consist order on the Modify consist tab."
				: "Replenishes here alongside loading (%s). To avoid a long wait, a fresh powered vehicle waiting at this stop can be swapped in using a consist order on the Modify consist tab."),
				wait_str);
		}
		// Category 8: Brief refuelling/watering stop or single-vehicle road/rail consist.
		else {
			refuel_tooltip.printf(translator::translate(range_info.forced
				? "Forced replenishment stop: replenishes here alongside loading on every visit (%s)."
				: "Replenishes here alongside loading (%s), as remaining range does not reach the next replenishment point."),
				wait_str);
		}

		if (range_info.replaced_positions > 0) {
			refuel_tooltip.append(" ");
			refuel_tooltip.printf(translator::translate("%u range-limited vehicle(s) are already replaced by the order here; the wait is for the rest."),
				(unsigned)range_info.replaced_positions);
		}
	}

	update_refuel_color();
	lb_refuel_wait.update();
	img_refuel.set_tooltip(refuel_tooltip);
	lb_refuel_wait.set_tooltip(refuel_tooltip);
}


void gui_schedule_entry_t::set_leg_marker(uint8 grade, uint32 revision, const char *tooltip)
{
	if (revision == leg_marker_revision && grade == leg_marker_grade) {
		return;
	}
	leg_marker_revision = revision;
	leg_marker_grade = grade;
	// 2 = leg_slow (amber highlight on route_bar), 3 = leg_blocked (jagged
	// craze-shaped tear break across route_bar).
	const bool show = grade >= 2;
	leg_warning_tooltip.clear();
	if (show && tooltip != NULL) {
		leg_warning_tooltip.append(tooltip);
	}
	if (route_bar) {
		route_bar->set_broken(grade == 3);
		route_bar->set_alert_level(grade == 2 ? 1 : 0);
		route_bar->set_tooltip(show ? (const char *)leg_warning_tooltip : NULL);
	}
}


void gui_schedule_entry_t::set_reformation_marker(schedule_t *sch, uint32 index)
{
	if (sch == NULL || index >= sch->entries.get_count())
	{
		reformation_badge.set_visible(false);
		update_stop_wrap();
		return;
	}
	const schedule_entry_t &e = sch->entries[index];
	const bool couple = e.is_flag_set(schedule_entry_t::couple);
	const bool uncouple = e.is_flag_set(schedule_entry_t::uncouple);
	const bool has_order = sch->entry_has_consist_order(e.unique_entry_id)
		&& sch->get_consist_order(e.unique_entry_id).get_count() > 0;
	if (!couple && !uncouple && !has_order)
	{
		reformation_badge.set_visible(false);
		update_stop_wrap();
		return;
	}

	reformation_tooltip.clear();
	char badge = 'R';
	PIXVAL colour = SYSCOL_TEXT;
	if (couple && uncouple)
	{
		badge = '!';
		colour = COL_DANGER;
		reformation_tooltip.append(translator::translate("This entry sets both Couple and Divide, which is invalid."));
	}
	else if (couple)
	{
		badge = 'C';
		colour = COL_SAFETY;
		reformation_tooltip.append(translator::translate("Couples at this stop."));
	}
	else if (uncouple)
	{
		badge = 'D';
		colour = COL_CAUTION;
		reformation_tooltip.append(translator::translate("Divides at this stop."));
	}
	else
	{
		badge = 'R';
		colour = SYSCOL_TEXT;
		reformation_tooltip.append(translator::translate("Re-forms the consist at this stop."));
	}

	if (has_order)
	{
		const consist_order_t &order = sch->get_consist_order(e.unique_entry_id);
		uint32 replace_count = 0;
		for (uint32 i = 0; i < order.get_count(); i++)
		{
			if (order.get_order(i).is_replace())
			{
				replace_count++;
			}
		}
		if (reformation_tooltip.len() > 0)
		{
			reformation_tooltip.append(" ");
		}
		reformation_tooltip.printf(translator::translate("%u positions, %u with Replace."), order.get_count(), replace_count);
	}

	const uint16 target_id = couple ? e.target_id_couple : (uncouple ? e.target_id_uncouple : 0);
	if (target_id != 0)
	{
		const bool is_convoy = couple
			? e.is_flag_set(schedule_entry_t::couple_target_is_line_or_cnv)
			: e.is_flag_set(schedule_entry_t::uncouple_target_is_line_or_cnv);
		cbuffer_t target;
		if (is_convoy)
		{
			convoihandle_t cnv;
			cnv.set_id(target_id);
			if (cnv.is_bound())
			{
				target.printf("%s: %s", translator::translate("Consist"), cnv->get_name());
			}
		}
		else
		{
			linehandle_t line;
			line.set_id(target_id);
			if (line.is_bound())
			{
				target.printf("%s: %s", translator::translate("Line"), line->get_name());
			}
		}
		if (target.len() > 0)
		{
			reformation_tooltip.append("\n");
			reformation_tooltip.append(target);
		}
	}

	reformation_badge.buf().clear();
	reformation_badge.buf().printf("%c", badge);
	reformation_badge.set_color(colour);
	reformation_badge.update();
	reformation_badge.set_tooltip(reformation_tooltip);
	reformation_badge.set_visible(true);
	update_stop_wrap();
}

void gui_schedule_entry_t::set_referring(const schedule_reference_summary_t &summary)
{
	referring_tooltip.clear();
	if (summary.count == 0) {
		referring_marker.set_visible(false);
		return;
	}

	referring_tooltip.append(summary.tooltip);
	if (summary.first_line.is_bound()) {
		const PIXVAL color = summary.first_line->get_line_color_index() == 255
			? color_idx_to_rgb(summary.first_line->get_owner()->get_player_color1() + 4)
			: summary.first_line->get_line_color();
		referring_plate.set_base_color(color);
		referring_plate.set_line(summary.first_line);
	}
	else if (summary.first_convoy.is_bound()) {
		referring_plate.set_base_color(color_idx_to_rgb(summary.first_convoy->get_owner()->get_player_color1() + 4));
		referring_plate.clear_text();
		referring_plate.set_style(simline_t::no_letter_code);
		referring_plate.init_size(LINESPACE);
	}
	else {
		referring_marker.set_visible(false);
		return;
	}

	if (summary.count > 1) {
		lb_referring_more.buf().printf("+%u", summary.count - 1);
		lb_referring_more.update();
		lb_referring_more.set_visible(true);
	}
	else {
		lb_referring_more.set_visible(false);
	}
	referring_marker.set_visible(true);
	referring_marker.set_size(referring_marker.get_min_size());
}

void gui_schedule_entry_t::set_distance(koord3d next_pos, uint32 distance_to_next_halt, uint16 range_limit)
{
	// uint32 distance_to_next_pos;
	const uint32 distance_to_next_pos = shortest_distance(next_pos.get_2d(), entry.pos.get_2d()) * world()->get_settings().get_meters_per_tile();
	if (distance_to_next_pos != distance_to_next_halt || !welt->lookup(entry.pos)->get_halt().is_bound()) {
		// Either is not a station
		lb_distance.buf().printf("(%.1f%s)", (double)(distance_to_next_pos/1000.0), "km");
	}
	else {
		lb_distance.buf().printf("%4.1f%s", (double)(distance_to_next_pos / 1000.0), "km");
	}
	lb_distance.set_color(range_limit && range_limit < (uint16)distance_to_next_halt/1000 ? COL_DANGER : SYSCOL_TEXT);
	route_bar->set_alert_level(range_limit && range_limit < (uint16)distance_to_next_halt/1000 ? 3 : 0);
	lb_distance.update();
}

void gui_schedule_entry_t::set_speed_limit(uint32 speed)
{
	if (speed!=65535) {
		lb_speed_limit.buf().printf("%u %s", speed, "km/h");
	}
	lb_speed_limit.update();
}

void gui_schedule_entry_t::set_line_style(uint8 s)
{
	route_bar->set_line_style(s);
	wpbox.set_line_style(s);
}

void gui_schedule_entry_t::set_active(bool yesno)
{
	is_current = yesno;
	stop.set_color(yesno ? SYSCOL_TEXT_HIGHLIGHT : SYSCOL_TEXT);
	lb_pos.set_color(yesno ? SYSCOL_TEXT_HIGHLIGHT : SYSCOL_TEXT);
	update_refuel_color();
	entry_no.set_highlight(yesno);
	wpbox.set_highlight(yesno);
}

void gui_schedule_entry_t::draw(scr_coord offset)
{
	update_label();
	const scr_coord_val row1_h = (route_bar && route_bar->get_pos().y > 0)
		? route_bar->get_pos().y
		: (scr_coord_val)L_ENTRY_NO_HEIGHT;
	if (is_current) {
		display_blend_wh_rgb(pos.x+offset.x, pos.y+offset.y, size.w, row1_h, SYSCOL_LIST_BACKGROUND_SELECTED_F, 75);
	}
	// When row 1 is taller than the entry number (because the stop name
	// wrapped or the replenishment line is shown beneath it), extend the
	// outgoing route bar upward to meet the bottom of the entry number so the
	// vertical route line connects continuously with zero break.
	scr_coord saved_bar_pos;
	scr_size saved_bar_size;
	bool extended_bar = false;
	if (route_bar && route_bar->is_visible() && !wpbox.is_visible() && cont_entry_no) {
		const uint8 st = route_bar->get_line_style();
		if (st != gui_colored_route_bar_t::line_style::reversed && st != gui_colored_route_bar_t::line_style::none) {
			const scr_coord_val entry_bottom = cont_entry_no->get_pos().y + entry_no.get_size().h;
			const scr_coord_val bar_bottom = route_bar->get_pos().y + route_bar->get_size().h;
			if (entry_bottom < route_bar->get_pos().y && bar_bottom > entry_bottom) {
				saved_bar_pos = route_bar->get_pos();
				saved_bar_size = route_bar->get_size();
				route_bar->set_pos(scr_coord(saved_bar_pos.x, entry_bottom));
				route_bar->set_size(scr_size(saved_bar_size.w, bar_bottom - entry_bottom));
				// Keep any route-break tear centred in row 2 (the gap between
				// the two stops), below this stop's highlight band.
				route_bar->set_break_center_y((saved_bar_pos.y - entry_bottom) + saved_bar_size.h / 2);
				extended_bar = true;
			}
			else {
				route_bar->set_break_center_y(-1);
			}
		}
	}
	gui_aligned_container_t::draw(offset);
	if (extended_bar) {
		route_bar->set_pos(saved_bar_pos);
		route_bar->set_size(saved_bar_size);
		route_bar->set_break_center_y(-1);
	}
	if (referring_marker.is_visible() && referring_marker.getroffen(get_mouse_pos() - offset - pos)) {
		win_set_tooltip(offset + pos + referring_marker.get_pos() + referring_marker.get_size() - scr_coord(2,2), referring_tooltip, this);
	}
}

bool gui_schedule_entry_t::infowin_event(const event_t *ev)
{
	if( ev->ev_class == EVENT_CLICK ) {
		if(  IS_RIGHTCLICK(ev)  ) {
			// just center on it
			welt->get_viewport()->change_world_position( entry.pos );
		}
		else {
			call_listeners(number);
		}
		return true;
	}
	return gui_aligned_container_t::infowin_event(ev);
}

bool gui_schedule_entry_t::action_triggered(gui_action_creator_t *c, value_t )
{
	if ( c == &bt_del ) {
		call_listeners( DELETE_FLAG | number);
		return true;
	}

	return false;
}


bool gui_pickable_schedule_entry_t::infowin_event(const event_t *ev)
{
	if (IS_RIGHTCLICK(ev)) {
		return gui_schedule_entry_t::infowin_event(ev);
	}
	if (IS_LEFTCLICK(ev)) {
		// Child buttons first (posbutton etc.); the picker swallows their actions.
		if (gui_aligned_container_t::infowin_event(ev)) {
			return true;
		}
		// getroffen() takes parent-relative coordinates, but dispatch moved
		// the origin to this row: add pos back. Without this, only a row at
		// 0,0 can ever arm.
		if (getroffen(ev->click_pos + pos)) {
			press_armed = true;
			set_active(true);
		}
		// Never swallow the press: the scrollpane must still start
		// content-drag, and wheel/drag scrolling keeps working.
		return false;
	}
	if (IS_LEFTRELEASE(ev)) {
		if (press_armed) {
			press_armed = false;
			set_active(false);
			// Release events route by press position, so this row always
			// sees its own release: commit only if the cursor never left.
			if (getroffen(ev->mouse_pos + pos)) {
				call_listeners(target_unique_id);
			}
			return true;
		}
		return false;
	}
	return gui_schedule_entry_t::infowin_event(ev);
}


bool gui_pickable_schedule_entry_t::action_triggered(gui_action_creator_t *, value_t)
{
	// del/swap are decorative in the picker: swallow everything from children.
	// The only thing this row emits is the release commit (unique id).
	return true;
}


uncouple_entry_picker_t::uncouple_entry_picker_t(player_t *pl, schedule_t *target_snapshot, halthandle_t halt, const char *target_name, bool for_couple_) :
	gui_frame_t("", NULL),
	target_schedule(target_snapshot),
	player(pl),
	for_couple(for_couple_),
	scroll(&rows, true, true)
{
	set_owner(pl);
	title.printf("%s: %s", translator::translate("Select target entry"), target_name);
	set_name(title);

	rows.set_table_layout(1, 0);
	rows.set_margin(scr_size(0, 0), scr_size(0, 0));
	rows.set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	for (uint8 i = 0; i < target_schedule->get_count(); i++) {
		halthandle_t eh = haltestelle_t::get_halt(target_schedule->entries[i].pos, player);
		if (eh.is_bound() && eh == halt) {
			gui_pickable_schedule_entry_t *row = rows.new_component<gui_pickable_schedule_entry_t>(player, target_schedule->entries[i], i);
			row->add_listener(this);
		}
	}

	set_table_layout(1, 0);
	set_margin(scr_size(0, D_V_SPACE), scr_size(D_H_SPACE, 0));

	// Request the full row width: the default pane minimum (a standard
	// dialog width) is narrower than a schedule-entry row, which would
	// squeeze rows under the scrollbars and leave dead click zones. The
	// vertical scrollbar chrome is added on top: without it the content
	// area ends up one scrollbar narrower than the longest row and the
	// horizontal bar impinges on the stop list.
	scroll.set_min_width(rows.get_min_size().w + D_SCROLLBAR_WIDTH);
	scroll.set_maximize(true);
	add_table(1, 1)->set_table_frame(true, true);
	{
		add_component(&scroll);
	}
	end_table();

	set_resizemode(diagonal_resize);
	reset_min_windowsize();
	set_windowsize(get_min_windowsize());
}


bool uncouple_entry_picker_t::action_triggered(gui_action_creator_t *, value_t p)
{
	// Pickable rows swallow their child buttons' actions and emit nothing
	// but the release commit, and nothing else listens to this window's
	// rows: any action here is a row commit (picked unique entry id).
	call_listeners(p);
	destroy_win(this); // kill-list-deferred while inside event handling
	return true;
}


// shows/deletes highlighting of tiles
void schedule_gui_stats_t::highlight_schedule( schedule_t *markschedule, bool marking )
{
	marking &= env_t::visualize_schedule;
	uint8 n = 0;
	FORX(minivec_tpl<schedule_entry_t>, const& i, schedule->entries, n++) {
		if (grund_t* const gr = welt->lookup(i.pos)) {
			for(  uint idx=0;  idx<gr->get_top();  idx++  ) {
				obj_t *obj = gr->obj_bei(idx);
				if(  marking  ) {
					if(  !obj->is_moving()  ) {
						obj->set_flag( obj_t::highlight );
					}
				}
				else {
					obj->clear_flag( obj_t::highlight );
				}
			}
			gr->set_flag( grund_t::dirty );
			// here on water
			if(  gr->is_water()  ||  gr->ist_natur()  ) {
				if(  marking  ) {
					gr->set_flag( grund_t::marked );
				}
				else {
					gr->clear_flag( grund_t::marked );
				}
			}

			schedule_marker_t *marker = gr->find<schedule_marker_t>();
			if (marking) {
				if (!marker) {
					marker = new schedule_marker_t(i.pos, player, markschedule->get_waytype());
					marker->set_color( line_color_index>=254 ? color_idx_to_rgb(player->get_player_color1()+4) : line_color_idx_to_rgb(line_color_index) );
					gr->obj_add(marker);
				}
				uint8 number_style = gui_schedule_entry_number_t::halt;
				if (haltestelle_t::get_halt(i.pos, player).is_bound()) {
					;
				}
				else if (gr->get_depot() != NULL) {
					number_style = gui_schedule_entry_number_t::depot;
				}
				else {
					number_style = gui_schedule_entry_number_t::waypoint;
				}
				marker->set_entry_data(n, number_style, markschedule->is_mirrored(), (i.reverse == 1));
				marker->set_selected((i == markschedule->get_current_entry()));
			}
			else if (marker) {
				// remove marker
				gr->obj_remove(marker);
			}
		}
	}
}


cbuffer_t schedule_gui_stats_t::buf;



schedule_gui_stats_t::schedule_gui_stats_t()
{
	set_table_layout(1,0);
	set_margin(scr_size(0,0), scr_size(0,0));
	set_spacing(scr_size(D_H_SPACE, 0));
	last_schedule = NULL;

	current_stop_mark = new zeiger_t(koord3d::invalid, NULL);
	current_stop_mark->set_image(tool_t::general_tool[TOOL_SCHEDULE_ADD]->cursor);
}



schedule_gui_stats_t::~schedule_gui_stats_t()
{
	delete current_stop_mark;
	delete last_schedule;
}

void schedule_gui_stats_t::update_schedule()
{
	// compare schedules
	bool ok = (last_schedule != NULL) && last_schedule->matches(world(), schedule);
	for (uint i = 0; ok && i < last_schedule->entries.get_count(); i++) {
		ok = last_schedule->entries[i] == schedule->entries[i];
	}
	if (ok) {
		if (!last_schedule->empty()) {
			entries[last_schedule->get_current_stop()]->set_active(false);
			entries[schedule->get_current_stop()]->set_active(true);
			last_schedule->set_current_stop(schedule->get_current_stop());
		}
	}
	else {
		remove_all();
		entries.clear();
		buf.clear();
		buf.append(translator::translate("Please click on the map to add\nwaypoints or stops to this\nschedule."));
		if (schedule->empty()) {
			add_table(1,1)->set_margin(scr_size(D_MARGIN_LEFT, D_MARGIN_TOP), scr_size(D_MARGIN_RIGHT, D_MARGIN_BOTTOM));
			new_component<gui_textarea_t>(&buf);
			end_table();
		}
		else {
			const grund_t* gr_0 = welt->lookup(schedule->entries[0].pos);
			const uint8 base_line_style = schedule->is_mirrored() ? gui_colored_route_bar_t::line_style::doubled : gui_colored_route_bar_t::line_style::solid;
			const bool is_air_wt = schedule->get_waytype() == air_wt;
			scr_coord_val pos_text_width = 0;
			for (uint i = 0; i < schedule->entries.get_count(); i++) {
				char pos_buf[64];
				snprintf(pos_buf, sizeof(pos_buf), "(%s) ", schedule->entries[i].pos.get_str());
				pos_text_width = max(pos_text_width, (scr_coord_val)proportional_string_width(pos_buf));
			}

			for (uint i = 0; i < schedule->entries.get_count(); i++) {
				const grund_t* gr_i = welt->lookup(schedule->entries[i].pos);
				entries.append(new_component<gui_schedule_entry_t>(player, schedule->entries[i], i, is_air_wt, line_color_index));
				entries.back()->set_pos_text_width(pos_text_width);
				if (i< schedule->entries.get_count()-1) {
					const grund_t* gr_i1 = welt->lookup(schedule->entries[i+1].pos);
					entries[i]->set_distance(schedule->entries[i + 1].pos, 0, range_limit);
					//entries[i]->set_distance(schedule->entries[i+1].pos, schedule->calc_distance_to_next_halt(player, i), range_limit);
					if (schedule->entries[i].pos == schedule->entries[i+1].pos) {
						entries[i]->set_line_style(gui_colored_route_bar_t::line_style::thin);
					}
					else if((gr_i && gr_i->get_depot()) || (gr_i1 && gr_i1->get_depot())) {
						entries[i]->set_line_style(gui_colored_route_bar_t::line_style::dashed);
					}
					else {
						entries[i]->set_line_style(base_line_style);
					}
				}
				entries[i]->set_speed_limit(schedule->entries[i].max_speed_kmh);
				entries.back()->add_listener(this);
			}
			if (schedule->entries.get_count()>1) {
				if (schedule->is_mirrored()) {
					entries[schedule->entries.get_count()-1]->set_line_style(gui_colored_route_bar_t::line_style::reversed);
				}
				else {
					entries[schedule->entries.get_count()-1]->set_distance((gr_0 && gr_0->get_depot()) ? schedule->entries[1].pos : schedule->entries[0].pos, 0, range_limit);
					entries[schedule->entries.get_count()-1]->set_line_style(gui_colored_route_bar_t::line_style::dashed);
				}
			}
			apply_referring_summaries();
			entries[schedule->get_current_stop()]->set_active(true);
		}
		if (last_schedule) {
			last_schedule->copy_from(schedule);
		}
		else {
			last_schedule = schedule->copy();
		}
	}
	highlight_schedule(schedule, true);
}

void schedule_gui_stats_t::set_referring_summaries(const vector_tpl<schedule_reference_summary_t> &summaries, const schedule_t *target)
{
	referring_ids.clear();
	referring_summaries.clear();
	if (target == NULL) {
		return;
	}
	for (uint i = 0; i < summaries.get_count() && i < target->entries.get_count(); i++) {
		if (summaries[i].count > 0) {
			referring_ids.append(target->entries[i].unique_entry_id);
			referring_summaries.append(summaries[i]);
		}
	}
	apply_referring_summaries();
}


void schedule_gui_stats_t::apply_referring_summaries()
{
	for (uint i = 0; i < entries.get_count() && i < schedule->entries.get_count(); i++) {
		const uint16 unique_id = schedule->entries[i].unique_entry_id;
		bool found = false;
		for (uint j = 0; j < referring_ids.get_count(); j++) {
			if (referring_ids[j] == unique_id) {
				entries[i]->set_referring(referring_summaries[j]);
				found = true;
				break;
			}
		}
		if (!found) {
			entries[i]->set_referring(schedule_reference_summary_t());
		}
		entries[i]->set_reformation_marker(schedule, i);
	}
}


void schedule_gui_stats_t::update_range_stop_markers()
{
	const uint8 count = schedule->get_count();
	const bool simplified_maintenance = welt->get_settings().get_simplified_maintenance();
	// One flag per schedule entry; count is a uint8, so 256 elements cover
	// every valid index.
	bool automatic[256] = { false };

	if (!simplified_maintenance && range_stop_full_km != 0 && count != 0) {
		const waytype_t wt = schedule->get_waytype();
		const uint64 steps_per_km = (uint64)welt->get_settings().get_steps_per_km();
		const uint64 full_steps = (uint64)range_stop_full_km * steps_per_km;
		// Read the shared cache without modifying it; the window holds a
		// working copy that may differ from the live schedule, in which case
		// the cache rejects it and the coordinate estimate is shown instead.
		const route_distance_cache_t *cache = display_convoy != NULL
			? &display_convoy->get_route_distance_cache()
			: (display_line != NULL ? &display_line->get_route_distance_cache() : NULL);
		uint64 remaining_steps = full_steps;
		if (display_convoy != NULL) {
			const uint64 convoy_remaining = display_convoy->get_min_remaining_range_steps();
			if (convoy_remaining != UINT64_MAX_VALUE) {
				remaining_steps = min(convoy_remaining, full_steps);
			}
		}
		// The Expanded Sequence is the schedule visits with the return leg of
		// a mirrored schedule listed separately. One traversal returns to the
		// starting visit.
		const uint32 steps = (schedule->is_mirrored() && count > 1) ? (count * 2 - 2) : count;
		uint8 index = range_stop_start_index < count ? range_stop_start_index : 0;
		bool reversed = range_stop_start_reversed;
		for (uint32 step = 0; step < steps; step++) {
			if (schedule->is_replenishment_point(index, player, wt, range_stop_traction_types)) {
				uint8 next_index;
				bool next_reversed;
				uint64 distance_steps = 0;
				bool has_next = cache != NULL
					&& cache->sum_to_next_replenishment(schedule, player, wt, range_stop_traction_types, index, reversed, distance_steps);
				if (!has_next) {
					has_next = schedule->find_next_replenishment_point_steps(player, wt, range_stop_traction_types, index, reversed, next_index, next_reversed, distance_steps);
				}
				if (!has_next || distance_steps > remaining_steps) {
					// Replenish here: without a next replenishment point the
					// consist cannot leave, and a gap beyond the remaining
					// range cannot be driven.
					automatic[index] = true;
					remaining_steps = full_steps;
				}
				else {
					remaining_steps -= distance_steps;
				}
			}
			schedule->increment_index(&index, &reversed);
		}
	}

	// The rows and the schedule are rebuilt together; the smaller count keeps
	// a mismatch from indexing past either of them.
	uint row_count = entries.get_count();
	if (row_count > count) {
		row_count = count;
	}
	for (uint i = 0; i < row_count; i++) {
		schedule_range_stop_info_t info;
		info.automatic = !simplified_maintenance && automatic[i];
		info.forced = !simplified_maintenance && schedule->entries[i].is_flag_set(schedule_entry_t::force_range_stop);
		info.waytype = schedule->get_waytype();
		if (info.automatic || info.forced) {
			const grund_t *const gr = welt->lookup(schedule->entries[i].pos);
			info.is_depot = gr != NULL && gr->get_depot() != NULL;
			info.conditional_depot = info.is_depot
				&& schedule->entries[i].is_flag_set(schedule_entry_t::conditional_skip);
			info.halt_replenishes = !info.is_depot
				&& schedule->is_replenishment_point((uint8)i, player, info.waytype, range_stop_traction_types);
			fill_replenishment_info(schedule->entries[i], info);
		}
		entries[i]->set_range_stop_marker(info);
	}
}

void schedule_gui_stats_t::fill_replenishment_info(const schedule_entry_t &e, schedule_range_stop_info_t &info)
{
	if (display_convoy == NULL && display_line == NULL) {
		return;
	}
	const bool has_order = schedule->entry_has_consist_order(e.unique_entry_id)
		&& schedule->get_consist_order(e.unique_entry_id).get_count() > 0;
	const consist_order_t *order = has_order ? &schedule->get_consist_order(e.unique_entry_id) : NULL;

	uint32 longest = 0;
	uint32 full_longest = 0;
	bool any_limited = false;
	bool any_unreplaced_limited = false;
	uint8 max_replaced = 0;
	const uint32 cnv_count = display_convoy != NULL ? 1 : display_line->count_convoys();
	for (uint32 c = 0; c < cnv_count; c++) {
		const convoi_t *cnv = display_convoy != NULL ? display_convoy : display_line->get_convoy(c).get_rep();
		if (cnv == NULL) {
			continue;
		}
		if (cnv->get_vehicle_count() > 1) {
			info.is_multi_vehicle = true;
		}
		uint8 replaced_here = 0;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++) {
			const vehicle_t *v = cnv->get_vehicle(i);
			if (!v->has_limited_range()) {
				continue;
			}
			any_limited = true;
			const vehicle_desc_t *const desc = v->get_desc();
			const uint32 seconds = desc->get_replenishment_seconds();
			if (seconds > full_longest) {
				full_longest = seconds;
			}
			if (order != NULL && i < order->get_count() && order->get_order(i).is_replace()) {
				replaced_here++;
				continue;
			}
			any_unreplaced_limited = true;
			if (seconds > longest) {
				longest = seconds;
			}
			const uint16 traction = desc->get_traction_type();
			if (traction & (1 << vehicle_desc_t::bio)) {
				info.has_bio_limiting = true;
			}
			if ((traction & (1 << vehicle_desc_t::electric))
				&& (traction & ((1 << vehicle_desc_t::battery) | (1 << vehicle_desc_t::fuel_cell)))
				&& desc->get_recharge_from_electrified_way()) {
				info.has_electric_rechargeable_limiting = true;
			}
		}
		if (replaced_here > max_replaced) {
			max_replaced = replaced_here;
		}
	}
	info.wait_seconds = longest;
	info.full_wait_seconds = full_longest;
	info.wait_covered = any_limited && !any_unreplaced_limited;
	info.replaced_positions = max_replaced;
}

void schedule_gui_stats_t::set_size(scr_size new_size)
{
	for (gui_schedule_entry_t *entry : entries) {
		entry->set_available_width(new_size.w);
	}
	const scr_size min_s = gui_aligned_container_t::get_min_size();
	gui_aligned_container_t::set_size(scr_size(max(new_size.w, min_s.w), max(new_size.h, min_s.h)));
}


scr_size schedule_gui_stats_t::get_min_size() const
{
	scr_size s = gui_aligned_container_t::get_min_size();
	// Cap the reported minimum width so the enclosing scrollpane never forces
	// horizontal overflow and can shrink back down when the window narrows
	// (each entry wraps its stop name to the width set_size() receives).
	const scr_coord_val max_min_w = 240;
	if (s.w > max_min_w) {
		s.w = max_min_w;
	}
	return s;
}


void schedule_gui_stats_t::draw(scr_coord offset)
{
	update_schedule();
	update_range_stop_markers();
	// Route Compatibility Markers: at most one route search per frame,
	// results published per entry (see gui/schedule_leg_evaluator.h).
	leg_evaluator.step(schedule, player, display_convoy, display_line);
	uint row_count = entries.get_count();
	if (row_count > schedule->get_count()) {
		row_count = schedule->get_count();
	}
	for (uint i = 0; i < row_count; i++) {
		entries[i]->set_leg_marker((uint8)leg_evaluator.get_result((uint8)i).grade,
			leg_evaluator.get_revision((uint8)i), leg_evaluator.get_tooltip((uint8)i));
	}
	if (size.w > 0) {
		for (gui_schedule_entry_t *entry : entries) {
			entry->set_available_width(size.w);
		}
	}
	const scr_size min_s = gui_aligned_container_t::get_min_size();
	const scr_size target(max(size.w, min_s.w), min_s.h);
	if (size != target) {
		gui_aligned_container_t::set_size(target);
	}
	gui_aligned_container_t::draw(offset);
}

bool schedule_gui_stats_t::action_triggered(gui_action_creator_t *, value_t v)
{
	// has to be one of the entries
	if( v.i & DELETE_FLAG ) {
		uint8 delete_stop = v.i & 0x00FF;
		highlight_schedule( schedule, false );
		schedule->remove_entry( delete_stop );
		highlight_schedule(  schedule, true );
		call_listeners( schedule->get_current_stop() );
	}
	else {
		call_listeners(v);
	}
	return true;
}


schedule_gui_t::schedule_gui_t(schedule_t* sch_, player_t* player_, convoihandle_t cnv_) :
	gui_frame_t("", NULL),
	depot_order_explanation(&depot_order_explanation_buf, 280),
	stats(new schedule_gui_stats_t()),
	scroll(stats, false, true)
{
	schedule = NULL;
	player = NULL;
	tabs.add_listener(this);
	tabs.add_tab(&cont_settings_1, translator::translate("entry_setting_1"));
	if (sch_) {
		init(sch_, player_, cnv_);
	}
}

schedule_gui_t::~schedule_gui_t()
{
	if(  player  ) {
		update_tool( false );
		// hide schedule on minimap (may not current, but for safe)
		minimap_t::get_instance()->set_selected_cnv( convoihandle_t() );
	}
	delete schedule;
	delete stats;
}



void schedule_gui_t::init(schedule_t* schedule_, player_t* player, convoihandle_t cnv)
{
	// initialization
	this->old_schedule = schedule_;
	this->cnv = cnv;
	this->player = player;

	if (!cnv.is_bound()) {
		old_line = new_line = linehandle_t();
	}
	else {
		// set this schedule as current to show on minimap if possible
		minimap_t::get_instance()->set_selected_cnv( cnv );
		old_line = new_line = cnv->get_line();
		title.printf("%s - %s", translator::translate("Fahrplan"), cnv->get_name());
		gui_frame_t::set_name(title);
		if (old_line.is_bound()) {
			min_range = old_line->get_min_range() ? old_line->get_min_range() : UINT16_MAX;
			// set line color for marker
			stats->set_line_color_index(old_line->get_line_color_index());
		}
		if (cnv->get_min_range()) {
			min_range = min(min_range, cnv->get_min_range());
		}
		img_electric.set_visible(cnv->needs_electrification());
	}
	old_line_count = 0;

	init_components();
}


void schedule_gui_t::init(linehandle_t line)
{
	if (!line.is_bound()) return;

	old_line = line;
	this->old_schedule = line->get_schedule()->copy();
	cnv = convoihandle_t();
	player = line->get_owner();
	stats->set_line_color_index(line->get_line_color_index());
	// has this line a single running convoi?
	if(  line->count_convoys() > 0  ) {
		minimap_t::get_instance()->set_selected_cnv(line->get_convoy(0));
		apply_line_state(line);
	}
	init_components();
}


/**
 * Applies the state that depends on the selected line to the window.
 * The minimum range is the range of the line, limited by the range of the convoy.
 */
void schedule_gui_t::apply_line_state(linehandle_t line)
{
	if (!line.is_bound()) {
		return;
	}

	stats->set_line_color_index(line->get_line_color_index());
	img_electric.set_visible(line->needs_electrification());

	min_range = line->get_min_range() ? line->get_min_range() : UINT16_MAX;
	if (cnv.is_bound() && cnv->get_min_range()) {
		min_range = min(min_range, cnv->get_min_range());
	}
	stats->range_limit = min_range;
	img_refuel.set_visible(min_range && min_range != UINT16_MAX
		&& !welt->get_settings().get_simplified_maintenance());

	if (min_range && min_range != UINT16_MAX) {
		lb_min_range.buf().printf(translator::translate("Range: %u km"), min_range);
		lb_min_range.update();
	}
	lb_min_range.set_visible(min_range && min_range != UINT16_MAX);
}

void schedule_gui_t::update_range_stop_note()
{
	if (welt->get_settings().get_simplified_maintenance())
	{
		img_refuel.set_visible(false);
		lb_range_stop_note.set_visible(false);
		lb_min_range.set_tooltip(translator::translate("In simplified maintenance mode, every stop replenishes range. This is the maximum distance between consecutive stops."));
		return;
	}
	const linehandle_t line = get_line();
	const bool line_view = !cnv.is_bound() && line.is_bound();
	if (line_view && line->count_convoys() == 0) {
		const char *no_consist = translator::translate("Automatic range stops need the range of a consist. This line has no consist, so the schedule shows no automatic range stops.");
		lb_range_stop_note.set_text("No consist assigned");
		lb_range_stop_note.set_tooltip(no_consist);
		lb_range_stop_note.set_visible(true);
		lb_min_range.set_tooltip(no_consist);
		return;
	}
	if (line_view) {
		uint16 first_range = 0;
		for (int i = 0; i < (int)line->count_convoys(); i++) {
			const uint16 range = line->get_convoy(i)->get_min_range();
			if (range == 0) {
				continue;
			}
			if (first_range == 0) {
				first_range = range;
			}
			else if (range != first_range) {
				const char *advisory = translator::translate("The consists on this line have different ranges. The range shown and the automatic range stops are those of the most restrictive consist.");
				lb_range_stop_note.set_text("(advisory)");
				lb_range_stop_note.set_tooltip(advisory);
				lb_range_stop_note.set_visible(true);
				lb_min_range.set_tooltip(advisory);
				return;
			}
		}
	}
	lb_range_stop_note.set_visible(false);
	lb_min_range.set_tooltip(NULL);
	img_refuel.set_visible(min_range && min_range != UINT16_MAX);
}


void schedule_gui_t::open_consist_order()
{
	// Opens new window to alter the consist order at the selected entry.
	const uint16 entry_id = schedule->entries[schedule->get_current_stop()].unique_entry_id;
	consist_order_frame_t *win = dynamic_cast<consist_order_frame_t*>(win_get_magic(magic_consist_order));
	if (!win) {
		create_win({ -1, -1 }, new consist_order_frame_t(player, this, entry_id), w_info, magic_consist_order);
		win = dynamic_cast<consist_order_frame_t*>(win_get_magic(magic_consist_order));
	}
	else {
		// Re-target the singleton to this schedule/entry (saves
		// any unsaved edits to the previous target first, even on
		// a same-entry-id schedule switch).
		win->retarget(this, entry_id);
	}
	top_win(win);
}


void schedule_gui_t::collect_referring_schedules(vector_tpl<schedule_reference_summary_t> &summaries) const
{
	summaries.clear();
	if (!old_schedule || !player) {
		return;
	}
	summaries.resize(old_schedule->get_count());

	const bool target_is_convoy = cnv.is_bound();
	const linehandle_t target_line = get_line();
	const uint16 target_id = target_is_convoy ? cnv.get_id() : target_line.get_id();
	if (target_id == 0) {
		return;
	}

	for (uint8 pn = 0; pn < MAX_PLAYER_COUNT; pn++) {
		const player_t *const p = welt->get_player(pn);
		if (p == NULL) {
			continue;
		}

		for (uint8 pass = 0; pass < 2; pass++) {
			const uint32 object_count = pass == 0
				? p->simlinemgmt.get_all_lines().get_count()
				: welt->convoys().get_count();

			for (uint32 i = 0; i < object_count; i++) {
				schedule_t *referring_schedule;
				const char *object_name;
				bool is_convoy;
				linehandle_t referring_line;
				convoihandle_t referring_convoy;

				if (pass == 0) {
					referring_line = p->simlinemgmt.get_all_lines()[i];
					if (!referring_line.is_bound()) {
						continue;
					}
					if (!target_is_convoy && referring_line.get_id() == target_id) {
						continue;
					}
					referring_schedule = referring_line->get_schedule();
					object_name = referring_line->get_name();
					is_convoy = false;
				}
				else {
					referring_convoy = welt->convoys()[i];
					if (!referring_convoy.is_bound() || referring_convoy->get_owner() != p) {
						continue;
					}
					// A convoy on a line carries a copy of the line's schedule.
					// The line is marked once; marking every copy would repeat
					// the same reference for every convoy on the line.
					if (referring_convoy->get_line().is_bound()) {
						continue;
					}
					if (target_is_convoy && referring_convoy.get_id() == target_id) {
						continue;
					}
					referring_schedule = referring_convoy->get_schedule();
					object_name = referring_convoy->get_name();
					is_convoy = true;
				}

				if (referring_schedule == NULL) {
					continue;
				}

				for (uint32 j = 0; j < referring_schedule->entries.get_count(); j++) {
					const schedule_entry_t &entry = referring_schedule->entries[j];
					const bool couple = entry.is_flag_set(schedule_entry_t::couple)
						&& entry.is_flag_set(schedule_entry_t::couple_target_is_line_or_cnv) == target_is_convoy
						&& entry.target_id_couple == target_id;
					const bool uncouple = entry.is_flag_set(schedule_entry_t::uncouple)
						&& entry.is_flag_set(schedule_entry_t::uncouple_target_is_line_or_cnv) == target_is_convoy
						&& entry.target_id_uncouple == target_id;
					if (!couple && !uncouple) {
						continue;
					}

					const uint16 target_unique_id = couple
						? entry.target_unique_entry_couple
						: entry.target_unique_entry_uncouple;
					const uint8 target_entry = old_schedule->get_entry_from_unique_id(target_unique_id);
					if (target_entry == 255) {
						// The referenced entry no longer exists, so there is no
						// row to carry a marker. The runtime reports the broken
						// target where the order is evaluated.
						continue;
					}

					schedule_reference_summary_t &summary = summaries[target_entry];
					if (summary.count == 0) {
						if (is_convoy) {
							summary.first_convoy = referring_convoy;
						}
						else {
							summary.first_line = referring_line;
						}
					}
					summary.count++;

					summary.tooltip.printf("%s %s (%s)\n",
						translator::translate(is_convoy ? "Convoy" : "Line"),
						object_name,
						p->get_name());
					summary.tooltip.append("  ");
					summary.tooltip.append(translator::translate("from entry"));
					summary.tooltip.printf(" %u (", j + 1);
					schedule_t::gimme_short_stop_name(summary.tooltip, welt, p, referring_schedule, j, 30);
					summary.tooltip.append("): ");
					summary.tooltip.append(translator::translate(couple ? "Couple target" : "Uncouple target"));
					summary.tooltip.append("\n");
				}
			}
		}
	}
}


void schedule_gui_t::update_referring_markers()
{
	vector_tpl<schedule_reference_summary_t> summaries;
	collect_referring_schedules(summaries);
	stats->set_referring_summaries(summaries, old_schedule);
}

// Initializations that are not required when executing the revert schedule are performed here.
void schedule_gui_t::init_components()
{
	// init frame
	set_owner(player);

	line_selector.set_highlight_color(color_idx_to_rgb(player->get_player_color1() + 1));

	filter_btn_all_pas.init(button_t::imagebox_state, NULL, scr_coord(0, 0), scr_size(D_BUTTON_HEIGHT, D_BUTTON_HEIGHT));
	filter_btn_all_pas.set_image(skinverwaltung_t::passengers->get_image_id(0));
	filter_btn_all_pas.set_tooltip("filter_pas_line");
	filter_btn_all_pas.add_listener(this);

	filter_btn_all_mails.init(button_t::imagebox_state, NULL, scr_coord(0,0), scr_size(D_BUTTON_HEIGHT, D_BUTTON_HEIGHT));
	filter_btn_all_mails.set_image(skinverwaltung_t::mail->get_image_id(0));
	filter_btn_all_mails.set_tooltip("filter_mail_line");
	filter_btn_all_mails.add_listener(this);

	filter_btn_all_freights.init(button_t::imagebox_state, NULL, scr_coord(0, 0), scr_size(D_BUTTON_HEIGHT, D_BUTTON_HEIGHT));
	filter_btn_all_freights.set_image(skinverwaltung_t::goods->get_image_id(0));
	filter_btn_all_freights.set_tooltip("filter_freight_line");
	filter_btn_all_freights.add_listener(this);

	bt_promote_to_line.init(button_t::roundbox, "promote to line", scr_coord(0, 0), D_BUTTON_SIZE);
	bt_promote_to_line.set_tooltip("Create a new line based on this schedule");
	bt_promote_to_line.add_listener(this);

	img_electric.set_image(skinverwaltung_t::electricity->get_image_id(0), true);
	img_electric.set_tooltip(translator::translate("This line/convoy needs electrification"));
	img_electric.set_rigid(false);

	bt_add.init(button_t::roundbox_state, "Add Stop", scr_coord(0, 0), D_BUTTON_SIZE);
	bt_add.set_tooltip("Appends stops at the end of the schedule");
	bt_add.add_listener(this);

	bt_insert.init(button_t::roundbox_state, "Ins Stop", scr_coord(0, 0), D_BUTTON_SIZE);
	bt_insert.set_tooltip("Insert stop before the current stop");
	bt_insert.add_listener(this);

	bt_move_up.init(button_t::roundbox, "Move up");
	bt_move_up.set_tooltip("Move the selected schedule entry up.");
	bt_move_up.add_listener(this);

	bt_move_down.init(button_t::roundbox, "Move down");
	bt_move_down.set_tooltip("Move the selected schedule entry down.");
	bt_move_down.add_listener(this);

	//bt_revert.init(button_t::roundbox, "Revert schedule");
	//bt_revert.set_tooltip("Revert to original schedule");
	//bt_revert.add_listener(this);

	lb_min_range.set_rigid(false);

	bt_mirror.init(button_t::square_automatic, "return ticket");
	bt_mirror.set_tooltip("Vehicles make a round trip between the schedule endpoints, visiting all stops in reverse after reaching the end.");
	bt_mirror.add_listener(this);

	bt_bidirectional.init(button_t::square_automatic, "Alternate directions");
	bt_bidirectional.set_tooltip("When adding convoys to the line, every second convoy will follow it in the reverse direction.");
	bt_bidirectional.add_listener(this);

	bt_same_spacing_shift.init(button_t::square_automatic, "Use same shift for all stops.");
	bt_same_spacing_shift.set_tooltip("Use one spacing shift value for all stops in schedule.");
	bt_same_spacing_shift.add_listener(this);

	build_table();
}

void schedule_gui_t::build_table()
{
	// prepare editing
	old_schedule->start_editing();
	schedule = old_schedule->copy();

	// init stats
	stats->player = player;
	stats->schedule = schedule;
	stats->range_limit = min_range;
	stats->update_schedule();
	stats->add_listener(this);
	update_referring_markers();

	set_table_layout(1,0);
	set_margin(scr_size(0,D_V_SPACE), scr_size(D_H_SPACE,0));

	if (cnv.is_bound()) {
		add_table(4,1)->set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE, D_V_SPACE));
		{
			new_component<gui_label_t>("Serves Line:");
			line_selector.clear_elements();
			init_line_selector();
			line_selector.add_listener(this);
			add_component(&line_selector);

			add_table(3,1)->set_spacing(scr_size(0,0));
			{
				filter_btn_all_pas.disable();
				add_component(&filter_btn_all_pas);

				filter_btn_all_mails.disable();
				add_component(&filter_btn_all_mails);

				filter_btn_all_freights.disable();
				add_component(&filter_btn_all_freights);
			}
			end_table();

			add_component(&bt_promote_to_line);
		}
		end_table();
	}

	// bottom table
	add_table(2,0)->set_alignment(ALIGN_TOP);
	{
		// left: route setting
		add_table(1,0);
		{
			// buttons
			add_table(3,1)->set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE, D_V_SPACE));
			{
				new_component<gui_waytype_image_box_t>(schedule->get_waytype());
				add_component(&img_electric);

				add_table(5,1)->set_spacing(scr_size(0,0));
				{
					bt_add.pressed = true;
					add_component(&bt_add);

					bt_insert.pressed = false;
					add_component(&bt_insert);

					new_component<gui_margin_t>(D_H_SPACE);
					add_component(&bt_move_up);
					add_component(&bt_move_down);
				}
				end_table();
			}
			end_table();

			add_table(7,1);
			{
				new_component<gui_margin_t>(D_H_SPACE);
				img_refuel.set_image(skinverwaltung_t::vehicle_range ? skinverwaltung_t::vehicle_range->get_image_id(0)
					: (skinverwaltung_t::refuel ? skinverwaltung_t::refuel->get_image_id(0) : IMG_EMPTY), true);
				img_refuel.set_tooltip(translator::translate("Maximum distance this consist can travel before it must replenish."));
				img_refuel.set_rigid(false);
				img_refuel.set_visible(min_range && min_range != UINT16_MAX);
				add_component(&img_refuel);

				if (min_range && min_range != UINT16_MAX) {
					lb_min_range.buf().printf(translator::translate("Range: %u km"), min_range);
					lb_min_range.update();
				}
				lb_min_range.set_visible(min_range && min_range != UINT16_MAX);
				add_component(&lb_min_range);

				lb_range_stop_note.set_visible(false);
				add_component(&lb_range_stop_note);

				new_component<gui_fill_t>();
				add_table(2,1);
				{
					new_component<gui_image_t>()->set_image(skinverwaltung_t::reverse_arrows ? skinverwaltung_t::reverse_arrows->get_image_id(0) : IMG_EMPTY, true);
					// Mirror schedule/alternate directions
					bt_mirror.pressed = schedule->is_mirrored();
					add_component(&bt_mirror);
				}
				end_table();

				bt_bidirectional.pressed = schedule->is_bidirectional();
				add_component(&bt_bidirectional);
			}
			end_table();

			scroll.set_maximize(true);
			add_table(1,1)->set_table_frame(true,true);
			{
				add_component(&scroll);
			}
			end_table();
		}
		end_table();

		// right: selected entry setting
		add_table(1,0);
		{
			const uint8 spacing_shift_mode = welt->get_settings().get_spacing_shift_mode();
			if (!cnv.is_bound() && spacing_shift_mode > settings_t::SPACING_SHIFT_PER_LINE) {
				//Same spacing button
				bt_same_spacing_shift.pressed = schedule->is_same_spacing_shift();
				add_component(&bt_same_spacing_shift);
			}

			add_table(2,1);
			{
				entry_no = new_component<gui_schedule_entry_number_t>(-1, player->get_player_nr(), 0);
				entry_no->set_rigid(true);
				add_component(&lb_entry_pos);
			}
			end_table();

			add_component(&tabs);

			cont_settings_1.set_table_frame(true);
			cont_settings_1.set_table_layout(1,0);
			cont_settings_1.set_margin(scr_size(D_H_SPACE, D_MARGIN_TOP), scr_size(0, D_V_SPACE));
			cont_settings_1.add_table(2,0)->set_spacing(scr_size(0,0));
			{
				// Minimum loading
				cont_settings_1.new_component<gui_image_t>()->set_image(skinverwaltung_t::goods->get_image_id(0), true);
				cont_settings_1.add_table(4,1);
				{
					lb_load.buf().append(translator::translate("Full load"));
					lb_load.update();
					cont_settings_1.add_component(&lb_load);
					numimp_load.init(schedule->get_current_entry().minimum_loading, 0, 100, 10, false);
					numimp_load.set_width(70);
					numimp_load.add_listener(this);
					cont_settings_1.add_component(&numimp_load);
					cont_settings_1.new_component<gui_label_t>("%");
					cont_settings_1.new_component<gui_empty_t>();
				}
				cont_settings_1.end_table();

				cont_settings_1.new_component<gui_margin_t>(D_H_SPACE);
				bt_pickup_only.init(button_t::square_automatic, "bt_pickup_only");
				bt_pickup_only.set_tooltip("help_txt_pickup_only");
				bt_pickup_only.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::pick_up_only);
				bt_pickup_only.add_listener(this);
				cont_settings_1.add_component(&bt_pickup_only);

				cont_settings_1.new_component<gui_margin_t>(D_H_SPACE);
				bt_setdown_only.init(button_t::square_automatic, "bt_setdown_only");
				bt_setdown_only.set_tooltip("help_txt_setdown_only");
				bt_setdown_only.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::set_down_only);
				bt_setdown_only.add_listener(this);
				cont_settings_1.add_component(&bt_setdown_only);

				cont_settings_1.new_component<gui_margin_t>(D_H_SPACE);
				bt_discharge_payload.init(button_t::square_automatic, "bt_discharge_payload");
				bt_discharge_payload.set_tooltip("help_txt_discharge_payload");
				bt_discharge_payload.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::discharge_payload);
				bt_discharge_payload.add_listener(this);
				cont_settings_1.add_component(&bt_discharge_payload);

				cont_settings_1.new_component<gui_margin_t>(D_H_SPACE);
				bt_conditional_skip.init(button_t::square_automatic, "Conditional skip");
				bt_conditional_skip.set_tooltip("If this is set, this stop is skipped when there is nothing to do here: a depot visit is skipped unless maintenance is needed, and a station stop is skipped when the consist is empty.");
				bt_conditional_skip.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_skip);
				bt_conditional_skip.add_listener(this);
				cont_settings_1.add_component(&bt_conditional_skip);
			}
			cont_settings_1.end_table();

			cont_settings_1.add_table(5,0)->set_spacing(scr_size(D_H_SPACE,0));
			{
				if (!cnv.is_bound()) {
					// Wait for time
					cont_settings_1.new_component<gui_image_t>()->set_image(skinverwaltung_t::waiting_time ? skinverwaltung_t::waiting_time->get_image_id(0) : IMG_EMPTY, true);
					bt_wait_for_time.init(button_t::square_automatic, "Wait for time");
					bt_wait_for_time.set_tooltip("If this is set, convoys will wait until one of the specified times before departing, the specified times being fractions of a month.");
					bt_wait_for_time.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::wait_for_time);
					bt_wait_for_time.add_listener(this);
					cont_settings_1.add_component(&bt_wait_for_time,4);
					//cont_settings_1.new_component<gui_empty_t>();
				}

				if (cnv.is_bound()) {
					cont_settings_1.new_component<gui_image_t>()->set_image(skinverwaltung_t::waiting_time ? skinverwaltung_t::waiting_time->get_image_id(0) : IMG_EMPTY, true);
				}
				else {
					cont_settings_1.new_component<gui_margin_t>(D_CHECKBOX_WIDTH);
				}
				// Maximum waiting time
				lb_wait.buf().append(translator::translate("month wait time"));
				lb_wait.update();
				cont_settings_1.add_component(&lb_wait);

				if (schedule->get_current_entry().waiting_time_shift == 0) {
					strcpy(str_parts_month, translator::translate("off"));
					strcpy(str_parts_month_as_clock, translator::translate("off"));
				}
				else {
					sprintf(str_parts_month, "1/%d", 1 << (16 - schedule->get_current_entry().waiting_time_shift));
					sint64 ticks_waiting = welt->ticks_per_world_month >> (16 - schedule->get_current_entry().waiting_time_shift);
					welt->sprintf_ticks(str_parts_month_as_clock, sizeof(str_parts_month_as_clock), ticks_waiting + 1);
				}

				cont_settings_1.add_table(4,1);
				{
					bt_wait_prev.init(button_t::arrowleft, NULL, scr_coord(0, 0));
					bt_wait_prev.add_listener(this);
					cont_settings_1.add_component(&bt_wait_prev);

					lb_waitlevel_as_clock.init(SYSCOL_TEXT_HIGHLIGHT, gui_label_t::right);
					lb_waitlevel_as_clock.buf().append("off");
					lb_waitlevel_as_clock.set_fixed_width(proportional_string_width("--:--:--"));
					lb_waitlevel_as_clock.update();
					cont_settings_1.add_component(&lb_waitlevel_as_clock);

					bt_wait_next.init(button_t::arrowright, NULL, scr_coord(0, 0));
					bt_wait_next.add_listener(this);
					cont_settings_1.add_component(&bt_wait_next);

					cont_settings_1.new_component<gui_empty_t>();
				}
				cont_settings_1.end_table();
				cont_settings_1.new_component<gui_empty_t>();
			}
			cont_settings_1.end_table();


			if (!cnv.is_bound()) {
				cont_settings_1.add_table(5,2)->set_spacing(scr_size(D_H_SPACE,0));
				{
					// Spacing
					cont_settings_1.new_component<gui_margin_t>(D_CHECKBOX_WIDTH<<1);
					lb_spacing.set_text("Spacing (departures/month)");
					lb_spacing.set_tooltip(translator::translate("help_txt_departure_per_month"));
					cont_settings_1.add_component(&lb_spacing);

					// The stored value is departures per year; the control shows
					// departures per month in hundredths, stepping by 0.10.
					numimp_spacing.init(schedule_t::spacing_to_monthly_hundredths(schedule->get_spacing()), 0,
						schedule_t::spacing_to_monthly_hundredths(999), 10, true, 5, true, 2);
					numimp_spacing.add_listener(this);
					cont_settings_1.add_component(&numimp_spacing);

					lb_spacing_as_clock.init(SYSCOL_TEXT);
					lb_spacing_as_clock.buf().append(str_spacing_as_clock);
					lb_spacing_as_clock.set_fixed_width(proportional_string_width("--:--:--"));
					lb_spacing_as_clock.update();
					cont_settings_1.add_component(&lb_spacing_as_clock);
					cont_settings_1.new_component<gui_empty_t>();

					// Spacing shift
					cont_settings_1.new_component<gui_margin_t>(D_CHECKBOX_WIDTH<<1);
					lb_shift.init(translator::translate("time shift"), scr_coord(0, 0));
					lb_shift.set_tooltip(translator::translate("help_txt_departure_time_shift"));
					cont_settings_1.add_component(&lb_shift);

					if (spacing_shift_mode > settings_t::SPACING_SHIFT_DISABLED) {
						numimp_spacing_shift.init(schedule->get_current_entry().spacing_shift, 0, welt->get_settings().get_spacing_shift_divisor(), 1);
						numimp_spacing_shift.add_listener(this);
						cont_settings_1.add_component(&numimp_spacing_shift);
					}
					else {
						cont_settings_1.new_component<gui_empty_t>();
					}

					if (spacing_shift_mode > settings_t::SPACING_SHIFT_PER_LINE) {
						cont_settings_1.add_table(2,1);
						{
							lb_plus.init("+", scr_coord(0, 0));
							cont_settings_1.add_component(&lb_plus);

							lb_spacing_shift_as_clock.set_align(gui_label_t::right);
							lb_spacing_shift_as_clock.set_fixed_width(proportional_string_width("--:--:--"));
							lb_spacing_shift_as_clock.set_text_pointer(str_spacing_shift_as_clock, false);
							cont_settings_1.add_component(&lb_spacing_shift_as_clock);
						}
						cont_settings_1.end_table();
					}
					else {
						cont_settings_1.new_component<gui_empty_t>();
					}
					cont_settings_1.new_component<gui_empty_t>();

				}
				cont_settings_1.end_table();
			}

			// Force range stop
			cont_settings_1.add_table(3,1)->set_spacing(scr_size(D_H_SPACE, 0));
			{
				cont_settings_1.new_component<gui_image_t>()->set_image(skinverwaltung_t::vehicle_replenishment
					? skinverwaltung_t::vehicle_replenishment->get_image_id(0)
					: (skinverwaltung_t::refuel ? skinverwaltung_t::refuel->get_image_id(1) : IMG_EMPTY), true);
				bt_range_stop.init(button_t::square_automatic, "force_range_stop");
				bt_range_stop.set_tooltip("if_this_is_set,_this_stop_will_at_all_times_be_considered_a_range_stop");
				bt_range_stop.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::force_range_stop);
				bt_range_stop.add_listener(this);
				cont_settings_1.add_component(&bt_range_stop);
				cont_settings_1.new_component<gui_empty_t>();
			}
			cont_settings_1.end_table();

			// Ignore choose sign/signal
			cont_settings_1.add_table(3,1)->set_spacing(scr_size(D_H_SPACE, 0));
			{
				cont_settings_1.new_component<gui_image_t>()->set_image(skinverwaltung_t::ignore_choose ? skinverwaltung_t::ignore_choose->get_image_id(0) : skinverwaltung_t::alerts ? skinverwaltung_t::alerts->get_image_id(1) : IMG_EMPTY, true);
				bt_ignore_choose.init(button_t::square_automatic, "ignore_choose_on_arrival");
				bt_ignore_choose.set_tooltip("If this is set, choose signals will be ignored while this convoy is heading to this destination.");
				bt_ignore_choose.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::ignore_choose);
				bt_ignore_choose.add_listener(this);
				cont_settings_1.add_component(&bt_ignore_choose);
				cont_settings_1.new_component<gui_empty_t>();
			}
			cont_settings_1.end_table();

			// Speed limit
			cont_settings_1.add_table(4,2)->set_spacing(scr_size(D_H_SPACE,0));
			{
				cont_settings_1.new_component<gui_margin_t>(D_CHECKBOX_WIDTH);
				bt_speed_limit.init(button_t::square_state, "enable_speed_limit");
				bt_speed_limit.pressed = (schedule->get_current_entry().max_speed_kmh!=65535);
				bt_speed_limit.set_tooltip(translator::translate("help_txt_speed_limit_between_two_points"));
				bt_speed_limit.add_listener(this);
				cont_settings_1.add_component(&bt_speed_limit,3);

				cont_settings_1.new_component<gui_margin_t>(D_CHECKBOX_WIDTH);
				lb_speed_limit.init("Speed limit:", scr_coord(0,0), bt_speed_limit.pressed ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED );
				cont_settings_1.add_component(&lb_speed_limit);
				numimp_speed_limit.init(schedule->get_current_entry().max_speed_kmh, 0, 65535, 1);
				numimp_speed_limit.set_value(schedule->get_current_entry().max_speed_kmh);
				numimp_speed_limit.add_listener(this);
				cont_settings_1.add_component(&numimp_speed_limit);

				lb_speed_limit_kmh.init(" km/h", scr_coord(0,0), bt_speed_limit.pressed ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
				cont_settings_1.add_component(&lb_speed_limit_kmh);
			}
			cont_settings_1.end_table();

		cont_settings_2.set_table_frame(true);
		cont_settings_2.set_table_layout(1, 0);
		cont_settings_2.set_margin(scr_size(D_H_SPACE, D_MARGIN_TOP), scr_size(0, D_V_SPACE));
			// Modify consist button (line and convoy schedules: the runtime
			// supports convoy-level orders; per-entry visibility is handled
			// by cont_settings_2 in update_selection).
			cont_settings_2.add_table(2,1)->set_spacing(scr_size(D_H_SPACE,1));
			{
				bt_consist_order.init(button_t::roundbox_state, "modify_consist", scr_coord(0,0), D_WIDE_BUTTON_SIZE);
				bt_consist_order.set_tooltip("modify_the_consist_at_this_schedule_entry");
				if (skinverwaltung_t::open_window) {
					bt_consist_order.set_image(skinverwaltung_t::open_window->get_image_id(0));
					bt_consist_order.set_image_position_right(true);
				}
				bt_consist_order.add_listener(this);
				bt_consist_order.pressed = false;
				cont_settings_2.add_component(&bt_consist_order);
				lb_consist_order_modified.init("(*)", scr_coord(0,0), SYSCOL_TEXT_HIGHLIGHT);
				cont_settings_2.add_component(&lb_consist_order_modified);
			}
			cont_settings_2.end_table();

			cont_settings_2.add_table(3,0)->set_spacing(scr_size(D_H_SPACE, 0));
			{
				// Issuing Lay over
				cont_settings_2.new_component<gui_image_t>()->set_image(skinverwaltung_t::layover ? skinverwaltung_t::layover->get_image_id(0): IMG_EMPTY, true);
				bt_lay_over.init(button_t::square_automatic, "lay_over");

				// Check whether the station has layover facilities and disable the button if so.
				halthandle_t halt = haltestelle_t::get_halt(schedule->get_current_entry().pos, player);
				bt_lay_over.add_listener(this);
				bt_lay_over.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::lay_over);
				if (!halt.is_bound() || !halt->can_lay_over())
				{
					bt_lay_over.disable();
					bt_lay_over.set_tooltip("helptxt_no_layover_enabled_at_stop");
				}
				else
				{
					bt_lay_over.set_tooltip("if_this_is_set,_convoy_will_go_into_lay_over_state_at_this_stop");
				}

				cont_settings_2.add_component(&bt_lay_over);
				cont_settings_2.new_component<gui_empty_t>();
			}
			cont_settings_2.end_table();

			cont_settings_2.new_component<gui_divider_t>();
			bt_couple.init(button_t::square_automatic, "Couple at this stop");
			bt_couple.set_tooltip("Couple with the selected line or consist at this stop.");
			bt_couple.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::couple);
			bt_couple.add_listener(this);
			cont_settings_2.add_component(&bt_couple);
			cont_settings_2.new_component<gui_label_t>("couple target")->set_tooltip(translator::translate("The line or consist that this consist couples with at this stop"));
			cont_settings_2.add_table(4,1)->set_spacing(scr_size(0,0));
			{
				cont_settings_2.new_component<gui_margin_t>(D_CHECKBOX_WIDTH << 1);
				bt_couple_is_line.add_listener(this);
				bt_couple_is_cnv.add_listener(this);
				bt_couple_is_line.init(button_t::roundbox_left_state, "Line");
				bt_couple_is_line.set_tooltip(translator::translate("The couple target is a line"));
				bt_couple_is_cnv.init(button_t::roundbox_right_state, "Consist");
				bt_couple_is_cnv.set_tooltip(translator::translate("The couple target is an individual consist"));
				cont_settings_2.add_component(&bt_couple_is_line);
				cont_settings_2.add_component(&bt_couple_is_cnv);
				cont_settings_2.new_component<gui_fill_t>();
			}
			cont_settings_2.end_table();
			cont_settings_2.add_table(2,1)->set_spacing(scr_size(0,0));
			{
				cont_settings_2.new_component<gui_margin_t>(D_CHECKBOX_WIDTH<<1);
				couple_line_selector = cont_settings_2.new_component<fleet_selector_t>(fleet_picker_line, player->get_player_nr(), "No line chosen");
				couple_line_selector->add_listener(this);
				couple_line_selector->set_visible(false);
				couple_consist_selector = cont_settings_2.new_component<fleet_selector_t>(fleet_picker_consist, player->get_player_nr(), "No consist chosen");
				couple_consist_selector->add_listener(this);
				couple_consist_selector->set_visible(false);
			}
			cont_settings_2.end_table();

			bt_couple_entry_picker.init(button_t::roundbox, "Use this target schedule from...");
			bt_couple_entry_picker.set_tooltip("The schedule entry at which the vehicles taken by this consist are travelling when the coupling takes place");
			bt_couple_entry_picker.add_listener(this);
			cont_settings_2.add_table(2, 1)->set_spacing(scr_size(0, 0));
			{
				cont_settings_2.new_component<gui_margin_t>(D_CHECKBOX_WIDTH<<1);
				cont_settings_2.add_component(&bt_couple_entry_picker);
			}
			cont_settings_2.end_table();
			bt_couple_sch_reversed.init(button_t::square_automatic, "Target schedule is reversed");
			bt_couple_sch_reversed.set_tooltip("The target line's or consist's schedule is traversed in reverse from the selected entry");
			bt_couple_sch_reversed.add_listener(this);
			cont_settings_2.add_table(2, 1)->set_spacing(scr_size(0, 0));
			{
				cont_settings_2.new_component<gui_margin_t>(D_CHECKBOX_WIDTH<<1);
				cont_settings_2.add_component(&bt_couple_sch_reversed);
			}
			cont_settings_2.end_table();
			update_couple_entry_button();
			cont_couple_entry.set_table_layout(1, 0);
			update_couple_entry_display();
			cont_settings_2.add_table(2, 1)->set_spacing(scr_size(0, 0));
			{
				cont_settings_2.new_component<gui_margin_t>(D_CHECKBOX_WIDTH<<1);
				cont_settings_2.add_component(&cont_couple_entry);
			}
			cont_settings_2.end_table();

			cont_settings_2.new_component<gui_divider_t>();

			bt_uncouple.init(button_t::square_automatic, "Divide at this stop");
			bt_uncouple.set_tooltip("Divide this consist at this stop, with the divided portion joining the selected line or consist.");
			bt_uncouple.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::uncouple);
			bt_uncouple.add_listener(this);
			cont_settings_2.add_component(&bt_uncouple);
			cont_settings_2.new_component<gui_label_t>("uncouple target")->set_tooltip(translator::translate("The line or consist that the divided portion joins at this stop"));

			cont_settings_2.add_table(4,1)->set_spacing(scr_size(0, 0));
			{
				cont_settings_2.new_component<gui_margin_t>(D_CHECKBOX_WIDTH << 1);
				bt_uncouple_is_line.add_listener(this);
				bt_uncouple_is_cnv.add_listener(this);
				bt_uncouple_is_line.init(button_t::roundbox_left_state, "Line");
				bt_uncouple_is_line.set_tooltip(translator::translate("The uncouple target is a line"));
				bt_uncouple_is_cnv.init(button_t::roundbox_right_state, "Consist");
				bt_uncouple_is_cnv.set_tooltip(translator::translate("The uncouple target is an individual consist"));
				cont_settings_2.add_component(&bt_uncouple_is_line);
				cont_settings_2.add_component(&bt_uncouple_is_cnv);
				cont_settings_2.new_component<gui_fill_t>();
			}
			cont_settings_2.end_table();
			cont_settings_2.add_table(2, 1)->set_spacing(scr_size(0, 0));
			{
				cont_settings_2.new_component<gui_margin_t>(D_CHECKBOX_WIDTH<<1);
				uncouple_line_selector = cont_settings_2.new_component<fleet_selector_t>(fleet_picker_line, player->get_player_nr(), "No line chosen");
				uncouple_line_selector->add_listener(this);
				uncouple_line_selector->set_visible(false);
				uncouple_consist_selector = cont_settings_2.new_component<fleet_selector_t>(fleet_picker_consist, player->get_player_nr(), "No consist chosen");
				uncouple_consist_selector->add_listener(this);
				uncouple_consist_selector->set_visible(false);
			}
			cont_settings_2.end_table();

			bt_uncouple_entry_picker.init(button_t::roundbox, "Use this target schedule from...");
			bt_uncouple_entry_picker.set_tooltip(translator::translate("The schedule entry at which the uncoupled portion continues"));
			bt_uncouple_entry_picker.add_listener(this);
			cont_settings_2.add_table(2, 1)->set_spacing(scr_size(0, 0));
			{
				cont_settings_2.new_component<gui_margin_t>(D_CHECKBOX_WIDTH<<1);
				cont_settings_2.add_component(&bt_uncouple_entry_picker);
			}
			cont_settings_2.end_table();
			bt_uncouple_sch_reversed.init(button_t::square_automatic, "Target schedule is reversed");
			bt_uncouple_sch_reversed.set_tooltip("The target line's or consist's schedule is traversed in reverse from the selected entry");
			bt_uncouple_sch_reversed.add_listener(this);
			cont_settings_2.add_table(2, 1)->set_spacing(scr_size(0, 0));
			{
				cont_settings_2.new_component<gui_margin_t>(D_CHECKBOX_WIDTH<<1);
				cont_settings_2.add_component(&bt_uncouple_sch_reversed);
			}
			cont_settings_2.end_table();
			update_uncouple_entry_button();
			cont_uncouple_entry.set_table_layout(1, 0);
			update_uncouple_entry_display();
			cont_settings_2.add_table(2, 1)->set_spacing(scr_size(0, 0));
			{
				cont_settings_2.new_component<gui_margin_t>(D_CHECKBOX_WIDTH<<1);
				cont_settings_2.add_component(&cont_uncouple_entry);
			}
			cont_settings_2.end_table();
			update_direction_controls();

		// Triggers tab: separated from Modify consist so each tab holds one
		// coherent group and fits vertically in the default window.
		cont_settings_3.set_table_frame(true);
		cont_settings_3.set_table_layout(1, 0);
		cont_settings_3.set_margin(scr_size(D_H_SPACE, D_MARGIN_TOP), scr_size(0, D_V_SPACE));

			// Conditional depart
			cont_settings_3.add_table(3,2);
			{
				cont_settings_3.new_component<gui_vehicle_bar_t>(SYSCOL_UP_TRIANGLE, scr_size(VEHICLE_BAR_HEIGHT*2, VEHICLE_BAR_HEIGHT))->set_flags(3, vehicle_desc_t::unknown_constraint, HAS_POWER|BIDIRECTIONAL);
				cont_settings_3.new_component<gui_label_t>("wait_for_trigger")->set_tooltip(translator::translate("if_this_is_set,_convoys_will_wait_until_this_condition_is_broadcasted_by_another_convoy_The_convoy_holding_here_is_the_receiver:_it_departs_once_a_sender_broadcasts_this_number_to_its_line._Waiting_and_sending_are_armed_separately_at_each_stop."));
				conditional_depart.set_width(numimp_load.get_size().w);
				conditional_depart.init(schedule->get_current_entry().condition_bitfield_receiver, 0, 15, 1);
				conditional_depart.add_listener(this);
				cont_settings_3.add_component(&conditional_depart);

				// Condition broadcast
				cont_settings_3.new_component<gui_vehicle_bar_t>(SYSCOL_DOWN_TRIANGLE, scr_size(VEHICLE_BAR_HEIGHT*2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, 3, HAS_POWER|BIDIRECTIONAL);
				cont_settings_3.new_component<gui_label_t>("broadcast_trigger_on_arrival")->set_tooltip(translator::translate("if_this_is_set,_convoy_will_broadcast_this_condition_to_other_convoys_at_this_station_when_arriving_The_convoy_arriving_here_is_the_sender:_the_target_line_below_is_notified._Waiting_and_sending_are_armed_separately_at_each_stop."));
				condition_broadcast.set_width(60);
				condition_broadcast.set_value(schedule->get_current_entry().condition_bitfield_broadcaster);
				condition_broadcast.set_limits(0, 15);
				condition_broadcast.set_increment_mode(1);
				condition_broadcast.add_listener(this);
				cont_settings_3.add_component(&condition_broadcast);
			}
			cont_settings_3.end_table();

			// Wait for the trigger before or after the scheduled waiting and
			// loading time: one segmented pair, one or neither pressed, never
			// both (same widget system as the Line/Consist pairs).
			cont_settings_3.add_table(4,1)->set_spacing(scr_size(0,0));
			{
				cont_settings_3.new_component<gui_margin_t>(D_CHECKBOX_WIDTH << 1);
				bt_cond_before_wait.add_listener(this);
				bt_cond_after_wait.add_listener(this);
				bt_cond_before_wait.init(button_t::roundbox_left_state, "Before wait");
				bt_cond_before_wait.set_tooltip(translator::translate("The consist waits for the trigger before carrying out the scheduled waiting and loading time"));
				bt_cond_after_wait.init(button_t::roundbox_right_state, "After wait");
				bt_cond_after_wait.set_tooltip(translator::translate("The consist carries out the scheduled waiting and loading time first, then waits for the trigger before departing"));
				cont_settings_3.add_component(&bt_cond_before_wait);
				cont_settings_3.add_component(&bt_cond_after_wait);
				cont_settings_3.new_component<gui_fill_t>();
			}
			cont_settings_3.end_table();

			// Send trigger
			cont_settings_3.new_component<gui_divider_t>();
			bt_send_trigger.init(button_t::square_automatic, "Send trigger on arrival");
			bt_send_trigger.set_tooltip("If this is set, the consist broadcasts its condition number to the target line or consist when arriving at this stop.");
			bt_send_trigger.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::send_trigger);
			bt_send_trigger.add_listener(this);
			cont_settings_3.add_component(&bt_send_trigger);
			cont_settings_3.new_component<gui_label_t>("condition_trigger")->set_tooltip(translator::translate("Select the line or consist to be notified when this stop broadcasts its condition"));
			cont_settings_3.add_table(4,1)->set_spacing(scr_size(0,0));
			{
				cont_settings_3.new_component<gui_margin_t>(D_CHECKBOX_WIDTH << 1);
				bt_trigger_is_line.add_listener(this);
				bt_trigger_is_cnv.add_listener(this);
				bt_trigger_is_line.init(button_t::roundbox_left_state, "Line");
				bt_trigger_is_line.set_tooltip(translator::translate("The trigger target is a line"));
				bt_trigger_is_cnv.init(button_t::roundbox_right_state, "Consist");
				bt_trigger_is_cnv.set_tooltip(translator::translate("The trigger target is an individual consist"));
				cont_settings_3.add_component(&bt_trigger_is_line);
				cont_settings_3.add_component(&bt_trigger_is_cnv);
				cont_settings_3.new_component<gui_fill_t>();
			}
			cont_settings_3.end_table();
			cont_settings_3.add_table(2,1)->set_spacing(scr_size(0, 0));
			{
				cont_settings_3.new_component<gui_margin_t>(D_CHECKBOX_WIDTH << 1);
				condition_line_selector = cont_settings_3.new_component<fleet_selector_t>(fleet_picker_line, player->get_player_nr(), "No line chosen");
				condition_line_selector->add_listener(this);
				condition_line_selector->set_visible(false);
				condition_consist_selector = cont_settings_3.new_component<fleet_selector_t>(fleet_picker_consist, player->get_player_nr(), "No consist chosen");
				condition_consist_selector->add_listener(this);
				condition_consist_selector->set_visible(false);
			}
			cont_settings_3.end_table();
			bt_clear_triggers_on_dep.init(button_t::square_automatic, "Clear stored triggers on departure");
			bt_clear_triggers_on_dep.set_tooltip("If this is set, all stored triggers are discarded when the consist departs; otherwise only the triggers waited for here are discarded.");
			bt_clear_triggers_on_dep.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::clear_stored_triggers_on_dep);
			bt_clear_triggers_on_dep.add_listener(this);
			cont_settings_3.add_component(&bt_clear_triggers_on_dep);
			bt_trigger_one_only.init(button_t::square_automatic, "Trigger one consist only");
			bt_trigger_one_only.set_tooltip("If this is set, only the earliest-arriving waiting consist on the target line is released.");
			bt_trigger_one_only.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::trigger_one_only);
			bt_trigger_one_only.add_listener(this);
			cont_settings_3.add_component(&bt_trigger_one_only);

		// Depot departure consist. A depot entry uses this tab instead of the
		// stop settings tabs: an order here re-forms the Convoy from the
		// Depot Vehicle Pool, while a blank order leaves it together.
		cont_depot_order.set_table_frame(true);
		cont_depot_order.set_table_layout(1, 0);
		cont_depot_order.set_margin(scr_size(D_H_SPACE, D_MARGIN_TOP), scr_size(0, D_V_SPACE));
		bt_depot_consist_order.init(button_t::roundbox_state, "modify_consist", scr_coord(0,0), D_WIDE_BUTTON_SIZE);
		bt_depot_consist_order.set_tooltip("modify_the_consist_at_this_depot_entry");
		if (skinverwaltung_t::open_window) {
			bt_depot_consist_order.set_image(skinverwaltung_t::open_window->get_image_id(0));
			bt_depot_consist_order.set_image_position_right(true);
		}
		bt_depot_consist_order.add_listener(this);
		bt_depot_consist_order.pressed = false;
		cont_depot_order.add_component(&bt_depot_consist_order);
		lb_depot_order_status.init(SYSCOL_TEXT, gui_label_t::left);
		cont_depot_order.add_component(&lb_depot_order_status);
		depot_order_explanation_buf.clear();
		depot_order_explanation_buf.append(translator::translate("depot_order_explanation"));
		const scr_coord_val station_tab_w = max(cont_settings_1.get_min_size().w,
			max(cont_settings_2.get_min_size().w, cont_settings_3.get_min_size().w));
		depot_order_explanation.set_width(max((scr_coord_val)220, station_tab_w - 2 * D_H_SPACE));
		cont_depot_order.add_component(&depot_order_explanation);

		}
		end_table();
	}
	end_table();

	// Compute the window minimum size with all three station tabs present so a
	// schedule whose first entry is a depot still opens tall enough to fit
	// every station tab without clipping or vertical scrolling.
	tabs.clear();
	tabs.add_tab(&cont_settings_1, translator::translate("entry_setting_1"));
	tabs.add_tab(&cont_settings_2, translator::translate("entry_setting_2"));
	tabs.add_tab(&cont_settings_3, translator::translate("entry_setting_3"));
	cont_settings_2.set_visible(true);
	cont_settings_3.set_visible(true);

	// Reserve one selector row per target in the minimum-size calculation.
	// The Consist selector is the wider of each pair; update_selection() then
	// shows the selector that matches the active Line/Consist mode.
	couple_consist_selector->set_visible(true);
	uncouple_consist_selector->set_visible(true);
	condition_consist_selector->set_visible(true);

	set_resizemode(diagonal_resize);
	reset_min_windowsize();
	set_windowsize(get_min_windowsize());

	mode = adding;
	update_selection();

	if( cnv.is_bound() ) {
		line_selector.set_width_fixed(true);
	}
}


void schedule_gui_t::update_tool(bool set)
{
	if(!set  ||  mode==removing  ||  mode==undefined_mode) {
		// reset tools, if still selected ...
		if(welt->get_tool(player->get_player_nr())==tool_t::general_tool[TOOL_SCHEDULE_ADD]) {
			if(tool_t::general_tool[TOOL_SCHEDULE_ADD]->get_default_param()==(const char *)schedule) {
				welt->set_tool( tool_t::general_tool[TOOL_QUERY], player );
			}
		}
		else if(welt->get_tool(player->get_player_nr())==tool_t::general_tool[TOOL_SCHEDULE_INS]) {
			if(tool_t::general_tool[TOOL_SCHEDULE_INS]->get_default_param()==(const char *)schedule) {
				welt->set_tool( tool_t::general_tool[TOOL_QUERY], player );
			}
		}
	}
	else {
		//  .. or set them again
		if(mode==adding) {
			tool_t::general_tool[TOOL_SCHEDULE_ADD]->set_default_param((const char *)schedule);
			welt->set_tool( tool_t::general_tool[TOOL_SCHEDULE_ADD], player );
		}
		else if(mode==inserting) {
			tool_t::general_tool[TOOL_SCHEDULE_INS]->set_default_param((const char *)schedule);
			welt->set_tool( tool_t::general_tool[TOOL_SCHEDULE_INS], player );
		}
	}
}


void schedule_gui_t::refresh_target_selectors()
{
	if (schedule == NULL || schedule->empty() || couple_line_selector == NULL) {
		return;
	}
	const schedule_entry_t &e = schedule->get_current_entry();
	const halthandle_t halt = haltestelle_t::get_halt(e.pos, player);
	const bool halt_bound = halt.is_bound();

	couple_line_selector->set_visible(bt_couple_is_line.pressed);
	couple_consist_selector->set_visible(bt_couple_is_cnv.pressed);
	linehandle_t couple_line;
	if (e.target_id_couple != 0 && !e.is_flag_set(schedule_entry_t::couple_target_is_line_or_cnv)) {
		couple_line.set_id(e.target_id_couple);
	}
	couple_line_selector->set_line(couple_line);
	convoihandle_t couple_cnv;
	if (e.target_id_couple != 0 && e.is_flag_set(schedule_entry_t::couple_target_is_line_or_cnv)) {
		couple_cnv.set_id(e.target_id_couple);
	}
	couple_consist_selector->set_consist(couple_cnv);
	const bool couple_enabled = e.is_flag_set(schedule_entry_t::couple) && halt_bound;
	couple_line_selector->set_enabled(couple_enabled);
	couple_consist_selector->set_enabled(couple_enabled);

	uncouple_line_selector->set_visible(bt_uncouple_is_line.pressed);
	uncouple_consist_selector->set_visible(bt_uncouple_is_cnv.pressed);
	linehandle_t uncouple_line;
	if (e.target_id_uncouple != 0 && !e.is_flag_set(schedule_entry_t::uncouple_target_is_line_or_cnv)) {
		uncouple_line.set_id(e.target_id_uncouple);
	}
	uncouple_line_selector->set_line(uncouple_line);
	convoihandle_t uncouple_cnv;
	if (e.target_id_uncouple != 0 && e.is_flag_set(schedule_entry_t::uncouple_target_is_line_or_cnv)) {
		uncouple_cnv.set_id(e.target_id_uncouple);
	}
	uncouple_consist_selector->set_consist(uncouple_cnv);
	const bool uncouple_enabled = e.is_flag_set(schedule_entry_t::uncouple) && halt_bound;
	uncouple_line_selector->set_enabled(uncouple_enabled);
	uncouple_consist_selector->set_enabled(uncouple_enabled);

	condition_line_selector->set_visible(bt_trigger_is_line.pressed);
	condition_consist_selector->set_visible(bt_trigger_is_cnv.pressed);
	linehandle_t condition_line;
	if (e.target_id_condition_trigger != 0 && !e.is_flag_set(schedule_entry_t::cond_trigger_is_line_or_cnv)) {
		condition_line.set_id(e.target_id_condition_trigger);
	}
	condition_line_selector->set_line(condition_line);
	convoihandle_t condition_cnv;
	if (e.target_id_condition_trigger != 0 && e.is_flag_set(schedule_entry_t::cond_trigger_is_line_or_cnv)) {
		condition_cnv.set_id(e.target_id_condition_trigger);
	}
	condition_consist_selector->set_consist(condition_cnv);
	const bool condition_enabled = e.is_flag_set(schedule_entry_t::send_trigger) && halt_bound;
	condition_line_selector->set_enabled(condition_enabled);
	condition_consist_selector->set_enabled(condition_enabled);
}

void schedule_gui_t::open_target_picker(bool consist_mode, sint32 purpose, uint16 current_id)
{
	if (schedule == NULL || schedule->empty()) {
		return;
	}
	const halthandle_t halt = haltestelle_t::get_halt(schedule->get_current_entry().pos, player);
	if (!halt.is_bound()) {
		return;
	}
	create_win(new fleet_picker_frame_t(
		new schedule_target_picker_model_t(this, player, halt, schedule->get_waytype(),
			consist_mode, current_id, consist_mode ? linehandle_t() : old_line, purpose),
		false), w_info, magic_none);
}

void schedule_gui_t::apply_picked_target(sint32 purpose, linehandle_t line, convoihandle_t picked_cnv)
{
	if (schedule == NULL || schedule->empty() || !is_window_open()) {
		return;
	}
	schedule_entry_t &e = schedule->entries[schedule->get_current_stop()];
	if (purpose == schedule_purpose_couple) {
		if (line.is_bound()) {
			e.target_id_couple = line.get_id();
			e.clear_flag(schedule_entry_t::couple_target_is_line_or_cnv);
		}
		else if (picked_cnv.is_bound()) {
			e.target_id_couple = picked_cnv.get_id();
			e.set_flag(schedule_entry_t::couple_target_is_line_or_cnv);
		}
		else {
			e.target_id_couple = 0;
		}
		e.target_unique_entry_couple = 0;
		e.clear_flag(schedule_entry_t::couple_target_sch_is_reversed);
		update_couple_entry_button();
		request_couple_entry_display();
		update_direction_controls();
		close_entry_picker();
	}
	else if (purpose == schedule_purpose_uncouple) {
		if (line.is_bound()) {
			e.target_id_uncouple = line.get_id();
			e.clear_flag(schedule_entry_t::uncouple_target_is_line_or_cnv);
		}
		else if (picked_cnv.is_bound()) {
			e.target_id_uncouple = picked_cnv.get_id();
			e.set_flag(schedule_entry_t::uncouple_target_is_line_or_cnv);
		}
		else {
			e.target_id_uncouple = 0;
		}
		e.target_unique_entry_uncouple = 0;
		e.clear_flag(schedule_entry_t::uncouple_target_sch_is_reversed);
		update_uncouple_entry_button();
		request_uncouple_entry_display();
		update_direction_controls();
		close_entry_picker();
	}
	else if (purpose == schedule_purpose_trigger) {
		if (line.is_bound()) {
			e.target_id_condition_trigger = line.get_id();
			e.clear_flag(schedule_entry_t::cond_trigger_is_line_or_cnv);
		}
		else if (picked_cnv.is_bound()) {
			e.target_id_condition_trigger = picked_cnv.get_id();
			e.set_flag(schedule_entry_t::cond_trigger_is_line_or_cnv);
		}
		else {
			e.target_id_condition_trigger = 0;
		}
	}
	refresh_target_selectors();
	if (cnv.is_bound()) {
		update_selection();
	}
}

ptrdiff_t schedule_gui_t::get_window_magic() const
{
	if (cnv.is_bound() && old_schedule != NULL) {
		return (ptrdiff_t)old_schedule;
	}
	const linehandle_t line = get_line();
	if (line.is_bound()) {
		return (ptrdiff_t)line.get_rep();
	}
	return 0;
}

bool schedule_gui_t::is_window_open() const
{
	const ptrdiff_t magic = get_window_magic();
	return magic != 0 && win_get_magic(magic) == this;
}

void schedule_gui_t::default_target_mode(bool &line_pressed, bool &cnv_pressed)
{
	line_pressed = false;
	cnv_pressed = false;
	if (!schedule->empty()) {
		halthandle_t halt = haltestelle_t::get_halt(schedule->entries[schedule->get_current_stop()].pos, player);
		if (halt.is_bound()) {
			const waytype_t wt = schedule->get_waytype();
			for (uint32 i = 0; i < halt->registered_lines.get_count(); i++) {
				const linehandle_t line = halt->registered_lines[i];
				if (line.is_bound() && wt == line->get_schedule()->get_waytype() && line != old_line) {
					line_pressed = true;
					break;
				}
			}
			if (!line_pressed) {
				for (uint32 i = 0; i < halt->registered_convoys.get_count(); i++) {
					if (wt == halt->registered_convoys[i]->get_schedule()->get_waytype()) {
						cnv_pressed = true;
						break;
					}
				}
			}
		}
	}
	if (!line_pressed && !cnv_pressed) {
		// Nothing eligible (or no halt info): consist mode shows the
		// placeholder. The radio invariant (exactly one pressed) holds.
		cnv_pressed = true;
	}
}


void schedule_gui_t::update_arm_gating()
{
	if (schedule->empty()) {
		return;
	}
	const schedule_entry_t &e = schedule->get_current_entry();
	// Picker button text and enablement are refreshed here, after the
	// Line/Consist mode has been restored for the shown entry, and before the
	// disarm gating below can disable them.
	update_uncouple_entry_button();
	update_couple_entry_button();
	const bool waiting = e.is_flag_set(schedule_entry_t::conditional_depart_before_wait)
		|| e.is_flag_set(schedule_entry_t::conditional_depart_after_wait);
	const bool sending = e.is_flag_set(schedule_entry_t::send_trigger);
	conditional_depart.enable(waiting);
	bt_clear_triggers_on_dep.enable(waiting);
	condition_broadcast.enable(sending);
	bt_trigger_is_line.enable(sending);
	bt_trigger_is_cnv.enable(sending);
	// trigger_one_only releases waiting consists on a target line; it has
	// no effect when the target is one consist.
	bt_trigger_one_only.enable(sending && bt_trigger_is_cnv.pressed);
	const bool coupling = e.is_flag_set(schedule_entry_t::couple);
	bt_couple_is_line.enable(coupling);
	bt_couple_is_cnv.enable(coupling);
	if (!coupling) {
		bt_couple_entry_picker.disable();
	}
	const bool dividing = e.is_flag_set(schedule_entry_t::uncouple);
	bt_uncouple_is_line.enable(dividing);
	bt_uncouple_is_cnv.enable(dividing);
	if (!dividing) {
		bt_uncouple_entry_picker.disable();
	}
	update_direction_controls();
	refresh_target_selectors();
}

schedule_t* schedule_gui_t::get_uncouple_target_schedule()
{
	if (schedule->empty()) {
		return NULL;
	}
	const schedule_entry_t &e = schedule->get_current_entry();
	if (!e.target_id_uncouple) {
		return NULL;
	}
	if (!e.is_flag_set(schedule_entry_t::uncouple_target_is_line_or_cnv)) {
		linehandle_t line;
		line.set_id(e.target_id_uncouple);
		if (line.is_bound()) {
			return line->get_schedule();
		}
	}
	else {
		convoihandle_t cnv;
		cnv.set_id(e.target_id_uncouple);
		if (cnv.is_bound()) {
			return cnv->get_schedule();
		}
	}
	return NULL;
}

schedule_t* schedule_gui_t::get_couple_target_schedule()
{
	if (schedule->empty()) {
		return NULL;
	}
	const schedule_entry_t &e = schedule->get_current_entry();
	if (!e.target_id_couple) {
		return NULL;
	}
	if (!e.is_flag_set(schedule_entry_t::couple_target_is_line_or_cnv)) {
		linehandle_t line;
		line.set_id(e.target_id_couple);
		if (line.is_bound()) {
			return line->get_schedule();
		}
	}
	else {
		convoihandle_t cnv;
		cnv.set_id(e.target_id_couple);
		if (cnv.is_bound()) {
			return cnv->get_schedule();
		}
	}
	return NULL;
}


void schedule_gui_t::update_uncouple_entry_button()
{
	if (bt_uncouple_is_line.pressed) {
		bt_uncouple_entry_picker.set_text("Use this target line from...");
	}
	else if (bt_uncouple_is_cnv.pressed) {
		bt_uncouple_entry_picker.set_text("Use this target consist from...");
	}
	else {
		bt_uncouple_entry_picker.set_text("Use this target schedule from...");
	}
	bt_uncouple_entry_picker.enable(get_uncouple_target_schedule() != NULL);
}

void schedule_gui_t::update_couple_entry_button()
{
	if (bt_couple_is_line.pressed) {
		bt_couple_entry_picker.set_text("Use this target line from...");
	}
	else if (bt_couple_is_cnv.pressed) {
		bt_couple_entry_picker.set_text("Use this target consist from...");
	}
	else {
		bt_couple_entry_picker.set_text("Use this target schedule from...");
	}
	bt_couple_entry_picker.enable(get_couple_target_schedule() != NULL);
}


void schedule_gui_t::update_uncouple_entry_display()
{
	cont_uncouple_entry.remove_all();
	uncouple_entry_row = NULL;
	bool shown = false;
	// The picked stop has no greyed rendering (its colours belong to
	// update_label()), so it is hidden while Divide is unchecked; the
	// stored pick is preserved and reappears on arming.
	if (schedule->get_current_entry().is_flag_set(schedule_entry_t::uncouple)) {
		if (schedule_t* target = get_uncouple_target_schedule()) {
			const uint16 uid = schedule->get_current_entry().target_unique_entry_uncouple;
			for (uint8 i = 0; i < target->get_count(); i++) {
				if (target->entries[i].unique_entry_id == uid) {
					uncouple_entry_row = cont_uncouple_entry.new_component<gui_schedule_entry_t>(player, target->entries[i], i);
					uncouple_entry_row->add_listener(this);
					shown = true;
					break;
				}
			}
		}
	}
	cont_uncouple_entry.set_visible(shown);
}

void schedule_gui_t::update_couple_entry_display()
{
	cont_couple_entry.remove_all();
	couple_entry_row = NULL;
	bool shown = false;
	// As for the uncouple display: hidden while Couple is unchecked, but the
	// stored pick is preserved and reappears on arming.
	if (schedule->get_current_entry().is_flag_set(schedule_entry_t::couple)) {
		if (schedule_t* target = get_couple_target_schedule()) {
			const uint16 uid = schedule->get_current_entry().target_unique_entry_couple;
			for (uint8 i = 0; i < target->get_count(); i++) {
				if (target->entries[i].unique_entry_id == uid) {
					couple_entry_row = cont_couple_entry.new_component<gui_schedule_entry_t>(player, target->entries[i], i);
					couple_entry_row->add_listener(this);
					shown = true;
					break;
				}
			}
		}
	}
	cont_couple_entry.set_visible(shown);
}

void schedule_gui_t::update_direction_controls()
{
	if (schedule->empty()) {
		return;
	}
	schedule_entry_t &e = schedule->entries[schedule->get_current_stop()];
	// A direction is usable only while its order is armed and the target
	// schedule is mirrored; an armed order whose target cannot be reversed
	// drops a stale flag. While disarmed the stored flag is preserved (the
	// button is merely greyed), like the other gated controls.
	const bool coupling = e.is_flag_set(schedule_entry_t::couple);
	schedule_t *const couple_target = get_couple_target_schedule();
	const bool couple_reversible = coupling && couple_target != NULL && couple_target->is_mirrored();
	bt_couple_sch_reversed.enable(couple_reversible);
	if (coupling && !couple_reversible) {
		e.clear_flag(schedule_entry_t::couple_target_sch_is_reversed);
	}
	bt_couple_sch_reversed.pressed = e.is_flag_set(schedule_entry_t::couple_target_sch_is_reversed);

	const bool dividing = e.is_flag_set(schedule_entry_t::uncouple);
	schedule_t *const uncouple_target = get_uncouple_target_schedule();
	const bool uncouple_reversible = dividing && uncouple_target != NULL && uncouple_target->is_mirrored();
	bt_uncouple_sch_reversed.enable(uncouple_reversible);
	if (dividing && !uncouple_reversible) {
		e.clear_flag(schedule_entry_t::uncouple_target_sch_is_reversed);
	}
	bt_uncouple_sch_reversed.pressed = e.is_flag_set(schedule_entry_t::uncouple_target_sch_is_reversed);
}

void schedule_gui_t::update_selection()
{
	// UI TODO: update components only when needed

	old_line_count = player->simlinemgmt.get_line_count();
	last_schedule_count = schedule->get_count();

	numimp_load.disable();
	numimp_load.set_value( 0 );
	conditional_depart.set_value(0);
	condition_broadcast.set_value(0);
	bt_wait_prev.disable();
	numimp_spacing.disable();
	numimp_spacing_shift.disable();
	lb_spacing_as_clock.buf().append(translator::translate("off"));
	lb_spacing_as_clock.update();
	lb_plus.set_visible(false);
	lb_entry_pos.set_visible(false);
	sprintf(str_spacing_shift_as_clock, "%s", translator::translate("off") );

	strcpy( str_parts_month, translator::translate("off") );
	bt_wait_next.disable();

	// entry number and halt name
	entry_no->set_visible(false);
	lb_entry_pos.set_visible(false);

	tabs.set_visible(!schedule->empty());
	bt_move_up.enable(false);
	bt_move_down.enable(false);
	if (!schedule->empty()) {
		schedule->set_current_stop(min(schedule->get_count() - 1, schedule->get_current_stop()));
		const uint8 current_stop = schedule->get_current_stop();
		bt_move_up.enable(schedule->get_count() >= 2 && current_stop > 0);
		bt_move_down.enable(schedule->get_count() >= 2 && current_stop + 1 < schedule->get_count());
		const grund_t *gr = welt->lookup(schedule->get_current_entry().pos);
		const bool is_depot = gr ? (welt->lookup(schedule->get_current_entry().pos)->get_depot()!=NULL) : false;
		bt_wait_for_time.enable(is_depot ? false : true); // ??? waypoint ?
		bt_wait_for_time.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::wait_for_time);
		bt_ignore_choose.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::ignore_choose);
		bt_lay_over.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::lay_over);
		bt_range_stop.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::force_range_stop);
		bt_pickup_only.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::pick_up_only);
		bt_setdown_only.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::set_down_only);
		bt_discharge_payload.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::discharge_payload);
		bt_conditional_skip.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_skip);
		bt_conditional_skip.enable();
		bt_conditional_skip.set_tooltip("If this is set, this stop is skipped when there is nothing to do here: a depot visit is skipped unless maintenance is needed, and a station stop is skipped when the consist is empty.");
		bt_couple.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::couple);
		bt_uncouple.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::uncouple);
		bt_send_trigger.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::send_trigger);
		bt_cond_before_wait.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_depart_before_wait);
		bt_cond_after_wait.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_depart_after_wait);
		bt_clear_triggers_on_dep.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::clear_stored_triggers_on_dep);
		bt_trigger_one_only.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::trigger_one_only);
		request_uncouple_entry_display();
		request_couple_entry_display();
		bt_speed_limit.pressed = (schedule->get_current_entry().max_speed_kmh != 65535);
		numimp_speed_limit.set_value(schedule->get_current_entry().max_speed_kmh);
		numimp_speed_limit.enable(bt_speed_limit.pressed);
		lb_speed_limit.set_color( bt_speed_limit.pressed ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
		lb_speed_limit_kmh.set_color(bt_speed_limit.pressed ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
		entry_no->set_visible(true);
		lb_entry_pos.set_visible(true);
		lb_entry_pos.buf().printf("(%s)", schedule->entries[current_stop].pos.get_str());
		lb_entry_pos.update();
		halthandle_t halt = haltestelle_t::get_halt(schedule->entries[current_stop].pos, player);
		if(  halt.is_bound()  ) {
			const bool is_interchange = (halt->registered_lines.get_count() + halt->registered_convoys.get_count()) > 1;
			entry_no->init(current_stop, halt->get_owner()->get_player_color1(),
				is_depot ? gui_schedule_entry_number_t::number_style::depot :
				is_interchange ? gui_schedule_entry_number_t::number_style::interchange : gui_schedule_entry_number_t::number_style::halt);

			// Conditional skip has no effect at a reversing stop: skipping it
			// would move the turning point of the schedule.
			if (schedule->is_reversing_stop(current_stop))
			{
				bt_conditional_skip.disable();
				bt_conditional_skip.set_tooltip("Conditional skip has no effect at a reversing stop.");
			}

			// tab1 componets
			if(!schedule->get_current_entry().is_flag_set(schedule_entry_t::wait_for_time))
			{
				numimp_load.enable();
				numimp_load.set_value( schedule->entries[current_stop].minimum_loading );
				bt_pickup_only.enable();
			}
			else if(!schedule->get_spacing())
			{
				// Cannot have wait for time without some spacing.
				// 12 departures per year is one departure per month.
				schedule->set_spacing(12);
				numimp_spacing.set_value(schedule_t::spacing_to_monthly_hundredths(12));
			}

			const bool maximum_wait_entry = schedule->entries[current_stop].minimum_loading > 0
				|| schedule->get_current_entry().is_flag_set(schedule_entry_t::wait_for_time)
				|| schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_depart_before_wait)
				|| schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_depart_after_wait);
			if (schedule->entries[current_stop].minimum_loading > 0 || schedule->get_current_entry().is_flag_set(schedule_entry_t::wait_for_time)) {
				bt_wait_prev.enable();
				bt_setdown_only.disable();
				numimp_spacing.enable();
				numimp_spacing_shift.enable();
				numimp_spacing_shift.set_value(schedule->get_current_entry().spacing_shift);
				if (schedule->get_spacing() ) {
					lb_plus.set_visible(true);
					welt->sprintf_ticks(str_spacing_as_clock, sizeof(str_spacing_as_clock), (welt->ticks_per_world_month * 12u) / schedule->get_spacing());
					welt->sprintf_ticks(str_spacing_shift_as_clock, sizeof(str_spacing_as_clock),
							schedule->entries[current_stop].spacing_shift * welt->ticks_per_world_month / welt->get_settings().get_spacing_shift_divisor() + 1
							);
					lb_spacing_as_clock.buf().clear();
					lb_spacing_as_clock.buf().append(str_spacing_as_clock);
					lb_spacing_as_clock.update();
				}
				bt_wait_next.enable();
			}
			else if (maximum_wait_entry) {
				// A trigger wait also honours the maximum waiting time. The
				// value applies here even though the entry does not wait for a
				// minimum load or a departure time.
				bt_wait_prev.enable();
				bt_wait_next.enable();
			}
			if(  maximum_wait_entry &&  schedule->entries[current_stop].waiting_time_shift>0  ) {
				sprintf( str_parts_month, "1/%d",  1<<(16-schedule->entries[current_stop].waiting_time_shift) );
				sint64 ticks_waiting = welt->ticks_per_world_month >> (16-schedule->get_current_entry().waiting_time_shift);
				welt->sprintf_ticks(str_parts_month_as_clock, sizeof(str_parts_month_as_clock), ticks_waiting + 1);
			}
			else {
				strcpy( str_parts_month, translator::translate("off") );
				strcpy( str_parts_month_as_clock, translator::translate("off") );
			}

			lb_waitlevel_as_clock.buf().append(str_parts_month_as_clock);
			lb_waitlevel_as_clock.update();
			bt_setdown_only.enable();
			bt_discharge_payload.enable();
			bt_ignore_choose.enable();

			// A station shows Details (entry_setting_1), Modify consist
			// (entry_setting_2) and Signals & triggers (entry_setting_3).
			// Rebuild the tab set only when the previous entry was a depot or
			// a waypoint so the active tab is preserved across station clicks.
			cont_settings_2.set_visible(true);
			cont_settings_3.set_visible(true);
			if (tabs.get_count() != 3 || tabs.get_tab(0) != &cont_settings_1
				|| tabs.get_tab(1) != &cont_settings_2 || tabs.get_tab(2) != &cont_settings_3) {
				tabs.clear();
				tabs.add_tab(&cont_settings_1, translator::translate("entry_setting_1"));
				tabs.add_tab(&cont_settings_2, translator::translate("entry_setting_2"));
				tabs.add_tab(&cont_settings_3, translator::translate("entry_setting_3"));
			}
			lb_consist_order_modified.set_visible(schedule->orders.get(schedule->entries[schedule->get_current_stop()].unique_entry_id).get_count());
			bt_lay_over.enable(halt->can_lay_over());
			const bool simplified_maintenance = welt->get_settings().get_simplified_maintenance();
			const linehandle_t schedule_line = get_line();
			const uint16 schedule_traction_types = cnv.is_bound() ? cnv->get_traction_types() : (schedule_line.is_bound() ? schedule_line->get_traction_types() : 0);
			const bool halt_can_replenish = halt->can_replenish(schedule->get_waytype(), schedule_traction_types);
			const bool forced_range_stop = schedule->get_current_entry().is_flag_set(schedule_entry_t::force_range_stop);
			if (simplified_maintenance)
			{
				// Every halt replenishes range in this mode, so a range stop
				// has no effect. Keep an existing flag clearable.
				bt_range_stop.enable(forced_range_stop);
				bt_range_stop.set_tooltip(forced_range_stop
					? "Range stops have no effect in simplified maintenance mode; clear the flag to remove it."
					: "Disabled in simplified maintenance mode.");
			}
			else
			{
				// Keep the control enabled for an existing flag so that the player
				// can clear it after the facility has been removed.
				bt_range_stop.enable(halt_can_replenish || forced_range_stop);
				if (halt_can_replenish || forced_range_stop)
				{
					bt_range_stop.set_tooltip("if_this_is_set,_this_stop_will_at_all_times_be_considered_a_range_stop");
				}
				else
				{
					bt_range_stop.set_tooltip("This stop has no building that replenishes this transport type.");
				}
			}
			if (forced_range_stop)
			{
				bt_conditional_skip.disable();
				bt_conditional_skip.set_tooltip("A forced range stop cannot be conditionally skipped.");
			}
			if (schedule->get_current_entry().condition_bitfield_receiver > 0)
			{
				conditional_depart.set_value(schedule->get_current_entry().condition_bitfield_receiver);
			}
			if (schedule->get_current_entry().condition_bitfield_broadcaster > 0)
			{
				condition_broadcast.set_value(schedule->get_current_entry().condition_bitfield_broadcaster);
			}

		if (current_stop != last_toggle_stop) {
			// Showing another entry: restore the stored Line/Consist mode,
			// or default it (radio behaviour: exactly one mode is always
			// pressed). Within an entry the mode is kept: update_selection()
			// runs after every action and rebuilds the selectors.
			if (schedule->get_current_entry().target_id_couple) {
				bt_couple_is_line.pressed = !schedule->get_current_entry().is_flag_set(schedule_entry_t::couple_target_is_line_or_cnv);
				bt_couple_is_cnv.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::couple_target_is_line_or_cnv);
			}
			else {
				default_target_mode(bt_couple_is_line.pressed, bt_couple_is_cnv.pressed);
			}
			if (schedule->get_current_entry().target_id_uncouple) {
				bt_uncouple_is_line.pressed = !schedule->get_current_entry().is_flag_set(schedule_entry_t::uncouple_target_is_line_or_cnv);
				bt_uncouple_is_cnv.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::uncouple_target_is_line_or_cnv);
			}
			else {
				default_target_mode(bt_uncouple_is_line.pressed, bt_uncouple_is_cnv.pressed);
			}
			if (schedule->get_current_entry().target_id_condition_trigger) {
				bt_trigger_is_line.pressed = !schedule->get_current_entry().is_flag_set(schedule_entry_t::cond_trigger_is_line_or_cnv);
				bt_trigger_is_cnv.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::cond_trigger_is_line_or_cnv);
			}
			else {
				default_target_mode(bt_trigger_is_line.pressed, bt_trigger_is_cnv.pressed);
			}
			last_toggle_stop = current_stop;
		}

			update_arm_gating();
		}
		else {
			// not a station
			if (is_depot) {
				entry_no->init(current_stop, 0, gui_schedule_entry_number_t::number_style::depot);
				// A depot entry shows the Depot Consist Order tab instead of
				// the Details and Consist re-formation tabs.
				if (tabs.get_count() != 1 || tabs.get_tab(0) != &cont_depot_order) {
					tabs.clear();
					tabs.add_tab(&cont_depot_order, translator::translate("depot_order"));
				}
				const uint16 entry_id = schedule->entries[schedule->get_current_stop()].unique_entry_id;
				const bool has_order = schedule->entry_has_consist_order(entry_id)
					&& schedule->get_consist_order(entry_id).get_count() > 0;
				lb_depot_order_status.buf().clear();
				lb_depot_order_status.buf().append(translator::translate(has_order ? "depot_order_set" : "depot_order_unchanged"));
				lb_depot_order_status.update();
				bt_depot_consist_order.pressed = has_order;
			}
			else {
				entry_no->init(old_line.is_bound() ? old_line->get_line_color_index() : 255, player->get_player_nr(), gui_schedule_entry_number_t::number_style::waypoint);
				// A waypoint shows only the Details tab.
				if (tabs.get_count() != 1 || tabs.get_tab(0) != &cont_settings_1) {
					tabs.clear();
					tabs.add_tab(&cont_settings_1, translator::translate("entry_setting_1"));
				}
			}
			bt_discharge_payload.disable();
			bt_setdown_only.disable();
			bt_pickup_only.disable();
			bt_wait_for_time.disable();
			// Conditional skip stays usable on depot entries (skip the
			// visit unless maintenance is needed); waypoints keep the
			// stored value but cannot use it.
			bt_conditional_skip.pressed = schedule->get_current_entry().is_flag_set(schedule_entry_t::conditional_skip);
			if (is_depot) {
				bt_conditional_skip.enable();
				bt_conditional_skip.set_tooltip("If this is set, this stop is skipped when there is nothing to do here: a depot visit is skipped unless maintenance is needed, and a station stop is skipped when the consist is empty.");
			}
			else {
				bt_conditional_skip.disable();
				bt_conditional_skip.set_tooltip("Conditional skip has no effect at a waypoint.");
			}

			// tab2 / tab3 components
			cont_settings_2.set_visible(false);
			cont_settings_3.set_visible(false);
			bt_lay_over.disable();
			bt_range_stop.disable();
			bt_ignore_choose.disable();
		}
	}

	lb_load.set_color(numimp_load.enabled() ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
	lb_wait.set_color(bt_wait_prev.enabled() ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
	lb_shift.set_color(bt_wait_prev.enabled() ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
	lb_waitlevel_as_clock.set_color(bt_wait_prev.enabled() ? SYSCOL_TEXT_HIGHLIGHT : SYSCOL_BUTTON_TEXT_DISABLED);
	lb_spacing.set_color(numimp_spacing.enabled() ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
	lb_spacing_as_clock.set_color(schedule->get_spacing() ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
	lb_spacing_shift.set_color(schedule->get_spacing() ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
	lb_spacing_shift_as_clock.set_color(schedule->get_spacing() ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
}

/**
 * Mouse clicks are hereby reported to its GUI-Components
 */
bool schedule_gui_t::infowin_event(const event_t *ev)
{
	if(  ev->ev_class == INFOWIN  &&  ev->ev_code == WIN_CLOSE  &&  schedule!=NULL  ) {

		stats->highlight_schedule(schedule, false);

		update_tool( false );
		destroy_win(magic_consist_order); // it may creates data conflicts
		close_entry_picker();
		schedule->cleanup();
		schedule->finish_editing();
		// A couple order with no coupling target selected is not authorable and is
		// removed with a notice (the pool mode needs no couple flag).
		schedule->remove_couple_without_target(welt);
		// now apply the changes
		if(  cnv.is_bound()  ) {
			// do not send changes if the convoi is about to be deleted
			if(  cnv->get_state() != convoi_t::SELF_DESTRUCT  ) {
				// if a line is selected
				bool send_schedule = true;
				if(  new_line.is_bound()  ) {
					// if the selected line is different to the convoi's line, apply it
					if(  new_line!=cnv->get_line()  ) {
						char id[16];
						sprintf( id, "%i,%i", new_line.get_id(), schedule->get_current_stop() );
						cnv->call_convoi_tool( 'l', id );
						send_schedule = false;
					}
				}
				if(  send_schedule  ) {
					cbuffer_t buf;
					schedule->sprintf_schedule( buf );
					if(  tool_param_fits_network( buf )  ) {
						cnv->call_convoi_tool( 'g', buf );
					}
					else {
						show_tool_param_too_large_msg();
					}
				}

				if(  cnv->in_depot()  ) {
					const grund_t *const ground = welt->lookup( cnv->get_home_depot() );
					if(  ground  ) {
						const depot_t *const depot = ground->get_depot();
						if(  depot  ) {
							depot_frame_t *const frame = dynamic_cast<depot_frame_t *>( win_get_magic( (ptrdiff_t)depot ) );
							if(  frame  ) {
								frame->update_data();
							}
						}
					}
				}
			}
		}
	}
	else if(  ev->ev_class == INFOWIN  &&  (ev->ev_code == WIN_TOP  ||  ev->ev_code == WIN_OPEN)  &&  schedule!=NULL  ) {
		// just to be sure, renew the tools ...
		update_tool( true );
		if(  cnv.is_bound()  ) {
			minimap_t::get_instance()->set_selected_cnv(cnv);
		}
	}
	else if (!line_selector.is_dropped() && ((ev->ev_class == EVENT_CLICK && (ev)->ev_code == MOUSE_WHEELUP) || (ev->ev_class == EVENT_KEYBOARD && ev->ev_code == SIM_KEY_UP)) && schedule->entries.get_count()>1) {
		if (schedule->get_current_stop()){
			schedule->set_current_stop(schedule->get_current_stop()-1);
			update_selection();
		}
		return true;
	}
	else if (!line_selector.is_dropped() && ((ev->ev_class == EVENT_CLICK && (ev)->ev_code == MOUSE_WHEELDOWN) || (ev->ev_class == EVENT_KEYBOARD && ev->ev_code == SIM_KEY_DOWN)) && schedule->entries.get_count()>1 && schedule->get_current_stop() < schedule->entries.get_count()) {
		schedule->set_current_stop(schedule->get_current_stop()+1);
		update_selection();
		return true;
	}

	return gui_frame_t::infowin_event(ev);
}


bool schedule_gui_t::action_triggered( gui_action_creator_t *comp, value_t p)
{
	if( player!=welt->get_active_player() || welt->get_active_player()->is_locked()) { return true; }
DBG_MESSAGE("schedule_gui_t::action_triggered()","comp=%p combo=%p",comp,&line_selector);
	// Live picker window, if any (NULL when closed): its commit is handled
	// in the chain below alongside the other components.
	uncouple_entry_picker_t *open_picker = dynamic_cast<uncouple_entry_picker_t*>(win_get_magic(magic_uncouple_entry_picker));
	if(comp == &bt_add) {
		mode = adding;
		bt_add.pressed = true;
		bt_insert.pressed = false;
		update_tool( true );
	}
	else if(comp == &bt_insert) {
		mode = inserting;
		bt_add.pressed = false;
		bt_insert.pressed = true;
		update_tool( true );
	}
	else if (comp == &bt_move_up) {
		if (!schedule->empty() && schedule->get_current_stop() > 0) {
			schedule->move_entry_forward(schedule->get_current_stop());
			update_selection();
		}
	}
	else if (comp == &bt_move_down) {
		if (!schedule->empty() && schedule->get_current_stop() + 1 < schedule->get_count()) {
			schedule->move_entry_backward(schedule->get_current_stop());
			update_selection();
		}
	}
	/*else if(comp == &bt_revert) {
		// revert changes and tell listener
	}*/
	else if (comp == &bt_mirror) {
		schedule->set_mirrored(bt_mirror.pressed);
	}
	else if (comp == &bt_bidirectional) {
		schedule->set_bidirectional(bt_bidirectional.pressed);
	}
	else if (comp == &bt_same_spacing_shift) {
		schedule->set_same_spacing_shift(bt_same_spacing_shift.pressed);
		if ( schedule->is_same_spacing_shift() ) {
		    for(  uint8 i=0;  i<schedule->entries.get_count();  i++  ) {
				schedule->entries[i].spacing_shift = schedule->entries[schedule->get_current_stop()].spacing_shift;
			}
		}
	}
	else if (comp == &line_selector) {
// 		uint32 selection = p.i;
//DBG_MESSAGE("schedule_gui_t::action_triggered()","line selection=%i",selection);
		if(  line_scrollitem_t *li = dynamic_cast<line_scrollitem_t*>(line_selector.get_selected_item())  ) {
			new_line = li->get_line();
			stats->set_line_color_index(new_line->get_line_color_index());
			stats->highlight_schedule( schedule, false );
			schedule->copy_from( new_line->get_schedule() );
			schedule->start_editing();
		}
		else {
			// remove line
			new_line = linehandle_t();
			stats->set_line_color_index(254);
			line_selector.set_selection( 0 );
		}
	}
	else if (comp == &filter_btn_all_pas) {
		line_type_flags ^= (1 << simline_t::all_pas);
		filter_btn_all_pas.pressed = line_type_flags & (1 << simline_t::all_pas);
		init_line_selector();
	}
	else if (comp == &filter_btn_all_mails) {
		line_type_flags ^= (1 << simline_t::all_mail);
		filter_btn_all_mails.pressed = line_type_flags & (1 << simline_t::all_mail);
		init_line_selector();
	}
	else if (comp == &filter_btn_all_freights) {
		line_type_flags ^= (1 << simline_t::all_freight);
		filter_btn_all_freights.pressed = line_type_flags & (1 << simline_t::all_freight);
		init_line_selector();
	}
	else if(comp == &bt_promote_to_line) {
		// update line schedule via tool!
		schedule->remove_couple_without_target(welt);
		cbuffer_t buf;
		buf.printf( "c,0,%i,%ld,", (int)schedule->get_type(), (long)(uint64)old_schedule );
		schedule->sprintf_schedule( buf );
		if(  tool_param_fits_network( buf )  ) {
			tool_t *tool = create_tool( TOOL_CHANGE_LINE | SIMPLE_TOOL );
			tool->set_default_param(buf);
			welt->set_tool( tool, player );
			// since init always returns false, it is safe to delete immediately
			delete tool;
		}
		else {
			show_tool_param_too_large_msg();
		}
	}
	else if (comp == stats) {
		// click on one of the schedule entries
		const int line = p.i;

		if(  line >= 0 && line < schedule->get_count()  ) {
			schedule->set_current_stop( line );
			close_entry_picker(); // entry switch: picker snapshot is stale
			if(  mode == removing  ) {
				stats->highlight_schedule( schedule, false );
				schedule->remove();
				action_triggered( &bt_add, value_t() );
			}
			update_selection();
		}
	}
	else if (!schedule->empty()) {
		if (comp == &bt_wait_for_time)
		{
			if (bt_wait_for_time.pressed)
			{
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::wait_for_time);
			}
			else
			{
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::wait_for_time);
			}
			update_selection();
		}
		else if (comp == &numimp_load) {
			schedule->entries[schedule->get_current_stop()].minimum_loading = (uint16)p.i;
			if (schedule->entries[schedule->get_current_stop()].minimum_loading > 0) {
				bt_setdown_only.pressed = false;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::set_down_only);
			}
			update_selection();
		}
		else if (comp == &bt_pickup_only) {
			if (bt_pickup_only.pressed) {
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::pick_up_only);
				bt_setdown_only.pressed = false;
				bt_discharge_payload.pressed = false;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::set_down_only);
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::discharge_payload);
			}
			else {
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::pick_up_only);
			}
		}
		else if (comp == &bt_setdown_only) {
			if (bt_setdown_only.pressed) {
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::set_down_only);
				bt_pickup_only.pressed = false;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::pick_up_only);
			}
			else {
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::set_down_only);
			}
		}
		else if (comp == &bt_discharge_payload) {
			if (bt_discharge_payload.pressed) {
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::discharge_payload);
				bt_pickup_only.pressed = false;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::pick_up_only);
			}
			else {
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::discharge_payload);
			}
		}
		else if (comp == &bt_wait_prev) {
			sint8& wait = schedule->entries[schedule->get_current_stop()].waiting_time_shift;
			if (wait > 7) {
				wait--;
			}
			else if (wait > 0) {
				wait = 0;
			}
			else {
				wait = 16;
			}
			update_selection();
		}
		else if (comp == &bt_wait_next) {
			sint8& wait = schedule->entries[schedule->get_current_stop()].waiting_time_shift;
			if (wait == 0) {
				wait = 7;
			}
			else if (wait < 16) {
				wait++;
			}
			else {
				wait = 0;
			}
			update_selection();
		}
		else if (comp == &numimp_spacing) {
			const int spacing = schedule_t::monthly_hundredths_to_spacing(p.i);
			schedule->set_spacing(spacing);
			numimp_spacing.set_value(schedule_t::spacing_to_monthly_hundredths(spacing));
			update_selection();
		}
		else if (comp == &numimp_spacing_shift) {
			if (schedule->is_same_spacing_shift()) {
				for (uint8 i = 0; i < schedule->entries.get_count(); i++) {
					schedule->entries[i].spacing_shift = p.i;
				}
			}
			else {
				schedule->entries[schedule->get_current_stop()].spacing_shift = p.i;
			}
			update_selection();
		}
		else if (comp == &bt_speed_limit) {
			bt_speed_limit.pressed = !bt_speed_limit.pressed;
			if (bt_speed_limit.pressed==false) {
				schedule->entries[schedule->get_current_stop()].max_speed_kmh = 65535;
			}
			else {
				// set convoy max speed
				numimp_speed_limit.set_value(get_min_top_speed_kmh());
				schedule->entries[schedule->get_current_stop()].max_speed_kmh = numimp_speed_limit.get_value();
			}
			numimp_speed_limit.enable(bt_speed_limit.pressed);
			lb_speed_limit.set_color(bt_speed_limit.pressed ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
			lb_speed_limit_kmh.set_color(bt_speed_limit.pressed ? SYSCOL_TEXT : SYSCOL_BUTTON_TEXT_DISABLED);
			// Refresh the entry in the schedule list on the left, which displays the speed limit.
			update_current_entry();
		}
		else if (comp == &numimp_speed_limit) {
			schedule->entries[schedule->get_current_stop()].max_speed_kmh = numimp_speed_limit.get_value();
			if (numimp_speed_limit.get_value()==65535) {
				bt_speed_limit.pressed = false;
			}
			update_current_entry();
		}
		else if (comp == &bt_ignore_choose)
		{
			if (bt_ignore_choose.pressed)
			{
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::ignore_choose);
			}
			else
			{
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::ignore_choose);
			}
		}
		else if (comp == &conditional_depart){
			schedule->entries[schedule->get_current_stop()].condition_bitfield_receiver = conditional_depart.get_value();
		}
		else if (comp == &condition_broadcast) {
			schedule->entries[schedule->get_current_stop()].condition_bitfield_broadcaster = condition_broadcast.get_value();
		}
		else if (comp == &bt_lay_over)
		{
			if (bt_lay_over.pressed)
			{
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::lay_over);
			}
			else
			{
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::lay_over);
			}
		}
		else if (comp == &bt_range_stop) {
			if (bt_range_stop.pressed)
			{
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::force_range_stop);
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::conditional_skip);
			}
			else
			{
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::force_range_stop);
			}
		}
		else if (comp == &bt_conditional_skip) {
			if (bt_conditional_skip.pressed)
			{
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::conditional_skip);
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::force_range_stop);
			}
			else
			{
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::conditional_skip);
			}
		}
		else if (comp == &bt_couple)
		{
			if (bt_couple.pressed)
			{
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::couple);
			}
			else
			{
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::couple);
			}
			update_arm_gating();
			// Refresh the picked-stop display (hidden while disarmed).
			request_couple_entry_display();
		}
		else if (comp == &bt_uncouple)
		{
			if (bt_uncouple.pressed)
			{
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::uncouple);
				update_uncouple_entry_button();
			}
			else
			{
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::uncouple);
			}
			update_arm_gating();
			// Refresh the picked-stop display (hidden while disarmed).
			request_uncouple_entry_display();
		}
		// Line/Consist pairs are radios (the segmented pair is Simutrans'
		// exclusive-choice widget; there is no round radio button): pressing
		// one side always presses it and releases the other. There is no
		// unpressed state; switching modes clears the other mode's target.
		else if (comp == &bt_couple_is_line) {
			if (!bt_couple_is_line.pressed) {
				bt_couple_is_line.pressed = true;
				bt_couple_is_cnv.pressed = false;
				schedule->entries[schedule->get_current_stop()].target_id_couple = 0;
				schedule->entries[schedule->get_current_stop()].target_unique_entry_couple = 0;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::couple_target_is_line_or_cnv);
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::couple_target_sch_is_reversed);
				refresh_target_selectors();
				update_couple_entry_button();
				request_couple_entry_display();
				update_direction_controls();
				close_entry_picker();
			}
		}
		else if (comp == &bt_couple_is_cnv) {
			if (!bt_couple_is_cnv.pressed) {
				bt_couple_is_cnv.pressed = true;
				bt_couple_is_line.pressed = false;
				schedule->entries[schedule->get_current_stop()].target_id_couple = 0;
				schedule->entries[schedule->get_current_stop()].target_unique_entry_couple = 0;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::couple_target_is_line_or_cnv);
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::couple_target_sch_is_reversed);
				refresh_target_selectors();
				update_couple_entry_button();
				request_couple_entry_display();
				update_direction_controls();
				close_entry_picker();
			}
		}
		else if (comp == &bt_uncouple_is_line) {
			if (!bt_uncouple_is_line.pressed) {
				bt_uncouple_is_line.pressed = true;
				bt_uncouple_is_cnv.pressed = false;
				schedule->entries[schedule->get_current_stop()].target_id_uncouple = 0;
				schedule->entries[schedule->get_current_stop()].target_unique_entry_uncouple = 0;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::uncouple_target_is_line_or_cnv);
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::uncouple_target_sch_is_reversed);
				refresh_target_selectors();
				update_uncouple_entry_button();
				request_uncouple_entry_display();
				update_direction_controls();
				close_entry_picker();
			}
		}
		else if (comp == &bt_uncouple_is_cnv) {
			if (!bt_uncouple_is_cnv.pressed) {
				bt_uncouple_is_cnv.pressed = true;
				bt_uncouple_is_line.pressed = false;
				schedule->entries[schedule->get_current_stop()].target_id_uncouple = 0;
				schedule->entries[schedule->get_current_stop()].target_unique_entry_uncouple = 0;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::uncouple_target_is_line_or_cnv);
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::uncouple_target_sch_is_reversed);
				refresh_target_selectors();
				update_uncouple_entry_button();
				request_uncouple_entry_display();
				update_direction_controls();
				close_entry_picker();
			}
		}
		else if (comp == condition_line_selector->get_choose_button() || comp == condition_consist_selector->get_choose_button()) {
			open_target_picker(comp == condition_consist_selector->get_choose_button(), schedule_purpose_trigger,
				schedule->get_current_entry().target_id_condition_trigger);
		}
		else if (comp == &bt_send_trigger)
		{
			if (bt_send_trigger.pressed)
			{
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::send_trigger);
			}
			else
			{
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::send_trigger);
			}
			update_arm_gating();
		}
		// Before/after pair: one or neither pressed, never both (roundbox
		// state buttons do not flip themselves, so pressed is set here).
		else if (comp == &bt_cond_before_wait) {
			if (bt_cond_before_wait.pressed) {
				bt_cond_before_wait.pressed = false;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::conditional_depart_before_wait);
			}
			else {
				bt_cond_before_wait.pressed = true;
				bt_cond_after_wait.pressed = false;
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::conditional_depart_before_wait);
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::conditional_depart_after_wait);
			}
			update_arm_gating();
		}
		else if (comp == &bt_cond_after_wait) {
			if (bt_cond_after_wait.pressed) {
				bt_cond_after_wait.pressed = false;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::conditional_depart_after_wait);
			}
			else {
				bt_cond_after_wait.pressed = true;
				bt_cond_before_wait.pressed = false;
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::conditional_depart_after_wait);
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::conditional_depart_before_wait);
			}
			update_arm_gating();
		}
		// Trigger-target Line/Consist pair: exclusive, exactly one pressed
		// (same convention as the couple/uncouple pairs); switching clears
		// the stored target.
		else if (comp == &bt_trigger_is_line) {
			if (!bt_trigger_is_line.pressed) {
				bt_trigger_is_line.pressed = true;
				bt_trigger_is_cnv.pressed = false;
				schedule->entries[schedule->get_current_stop()].target_id_condition_trigger = 0;
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::cond_trigger_is_line_or_cnv);
				update_arm_gating();
			}
		}
		else if (comp == &bt_trigger_is_cnv) {
			if (!bt_trigger_is_cnv.pressed) {
				bt_trigger_is_cnv.pressed = true;
				bt_trigger_is_line.pressed = false;
				schedule->entries[schedule->get_current_stop()].target_id_condition_trigger = 0;
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::cond_trigger_is_line_or_cnv);
				update_arm_gating();
			}
		}
		else if (comp == &bt_clear_triggers_on_dep)
		{
			if (bt_clear_triggers_on_dep.pressed)
			{
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::clear_stored_triggers_on_dep);
			}
			else
			{
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::clear_stored_triggers_on_dep);
			}
		}
		else if (comp == &bt_trigger_one_only)
		{
			if (bt_trigger_one_only.pressed)
			{
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::trigger_one_only);
			}
			else
			{
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::trigger_one_only);
			}
		}
		else if (comp == couple_line_selector->get_choose_button() || comp == couple_consist_selector->get_choose_button()) {
			open_target_picker(comp == couple_consist_selector->get_choose_button(), schedule_purpose_couple,
				schedule->get_current_entry().target_id_couple);
		}
		else if (comp == uncouple_line_selector->get_choose_button() || comp == uncouple_consist_selector->get_choose_button()) {
			open_target_picker(comp == uncouple_consist_selector->get_choose_button(), schedule_purpose_uncouple,
				schedule->get_current_entry().target_id_uncouple);
		}
		else if (comp == &bt_uncouple_entry_picker) {
			// Open the target-entry picker over a snapshot of the live target schedule.
			if (schedule_t* target = get_uncouple_target_schedule()) {
				close_entry_picker(); // fresh, never stale
				schedule_t* snap = target->copy();
				halthandle_t halt = haltestelle_t::get_halt(schedule->get_current_entry().pos, player);
				cbuffer_t target_name;
				const schedule_entry_t &e = schedule->get_current_entry();
				if (!e.is_flag_set(schedule_entry_t::uncouple_target_is_line_or_cnv)) {
					linehandle_t line;
					line.set_id(e.target_id_uncouple);
					if (line.is_bound()) {
						target_name.printf("%s", line->get_name());
					}
				}
				else {
					convoihandle_t target_cnv;
					target_cnv.set_id(e.target_id_uncouple);
					if (target_cnv.is_bound()) {
						target_name.printf("%s", target_cnv->get_name());
					}
				}
				create_win({ -1, -1 }, new uncouple_entry_picker_t(player, snap, halt, target_name), w_info, magic_uncouple_entry_picker);
				if (uncouple_entry_picker_t *win = dynamic_cast<uncouple_entry_picker_t*>(win_get_magic(magic_uncouple_entry_picker))) {
					win->add_listener(this);
					top_win(win);
				}
				else {
					delete snap;
				}
			}
		}
		else if (comp == &bt_couple_entry_picker) {
			// As for the uncouple picker, over the couple target's schedule.
			if (schedule_t* target = get_couple_target_schedule()) {
				close_entry_picker(); // fresh, never stale
				schedule_t* snap = target->copy();
				halthandle_t halt = haltestelle_t::get_halt(schedule->get_current_entry().pos, player);
				cbuffer_t target_name;
				const schedule_entry_t &e = schedule->get_current_entry();
				if (!e.is_flag_set(schedule_entry_t::couple_target_is_line_or_cnv)) {
					linehandle_t line;
					line.set_id(e.target_id_couple);
					if (line.is_bound()) {
						target_name.printf("%s", line->get_name());
					}
				}
				else {
					convoihandle_t target_cnv;
					target_cnv.set_id(e.target_id_couple);
					if (target_cnv.is_bound()) {
						target_name.printf("%s", target_cnv->get_name());
					}
				}
				create_win({ -1, -1 }, new uncouple_entry_picker_t(player, snap, halt, target_name, true), w_info, magic_uncouple_entry_picker);
				if (uncouple_entry_picker_t *win = dynamic_cast<uncouple_entry_picker_t*>(win_get_magic(magic_uncouple_entry_picker))) {
					win->add_listener(this);
					top_win(win);
				}
				else {
					delete snap;
				}
			}
		}
		else if (open_picker && comp == open_picker) {
			// Picker commit: store the picked unique entry id in the field
			// the picker was opened for. (The picker closes itself.)
			if (open_picker->is_for_couple()) {
				schedule->entries[schedule->get_current_stop()].target_unique_entry_couple = (uint16)p.i;
				request_couple_entry_display();
			}
			else {
				schedule->entries[schedule->get_current_stop()].target_unique_entry_uncouple = (uint16)p.i;
				request_uncouple_entry_display();
			}
		}
		else if (comp == uncouple_entry_row) {
			// Inline display row: red X clears the selection (swap is
			// hidden); plain clicks on the row are ignored. Deferred:
			// this handler runs inside the row's own dispatch, so the
			// row must not be removed synchronously here.
			if (p.i & DELETE_FLAG) {
				schedule->entries[schedule->get_current_stop()].target_unique_entry_uncouple = 65535;
				uncouple_entry_row = NULL;
				cont_uncouple_entry.set_visible(false);
				request_uncouple_entry_display();
			}
		}
		else if (comp == couple_entry_row) {
			// Couple parallel of the uncouple display row; the deferred
			// rebuild has the same reason.
			if (p.i & DELETE_FLAG) {
				schedule->entries[schedule->get_current_stop()].target_unique_entry_couple = 65535;
				couple_entry_row = NULL;
				cont_couple_entry.set_visible(false);
				request_couple_entry_display();
			}
		}
		else if (comp == &bt_couple_sch_reversed) {
			if (bt_couple_sch_reversed.pressed) {
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::couple_target_sch_is_reversed);
			}
			else {
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::couple_target_sch_is_reversed);
			}
		}
		else if (comp == &bt_uncouple_sch_reversed) {
			if (bt_uncouple_sch_reversed.pressed) {
				schedule->entries[schedule->get_current_stop()].set_flag(schedule_entry_t::uncouple_target_sch_is_reversed);
			}
			else {
				schedule->entries[schedule->get_current_stop()].clear_flag(schedule_entry_t::uncouple_target_sch_is_reversed);
			}
		}
		else if (comp == &bt_consist_order || comp == &bt_depot_consist_order) {
			open_consist_order();
		}
	}

	// recheck lines
	if(  cnv.is_bound()  ) {
		// unequal to line => remove from line ...
		if(  new_line.is_bound()  &&  !schedule->matches(welt,new_line->get_schedule())  ) {
			new_line = linehandle_t();
			line_selector.set_selection(0);
			stats->set_line_color_index(254);
		}
		// only assign old line, when new_line is not equal
		if(  !new_line.is_bound()  &&  old_line.is_bound()  &&   schedule->matches(welt,old_line->get_schedule())  ) {
			new_line = old_line;
			init_line_selector();
			apply_line_state(new_line);
		}
		update_selection();
	}
	return true;
}


void schedule_gui_t::set_new_line(linehandle_t line)
{
	if (!cnv.is_bound() || !line.is_bound()) {
		return;
	}

	// Retain the explicit assignment to the newly created line while rebuilding the selector.
	new_line = line;
	apply_line_state(line);

	init_line_selector(true);
	update_selection();
}


void schedule_gui_t::init_line_selector(bool keep_current_line)
{
	if( cnv.is_bound() ) {
		line_selector.clear_elements();
		int selection = 0;
		vector_tpl<linehandle_t> lines;

		player->simlinemgmt.get_lines(cnv->get_schedule()->get_type(), &lines, line_type_flags, true);

		// Revalidate ordinary selections against the schedule the convoy currently runs.
		// Note that this is the committed schedule of the convoy and not the schedule that
		// is being edited in this window: while the user edits, the two differ, so a line
		// that was selected for the edited schedule would be dropped by this check.
		// A newly created line is therefore selected explicitly (see set_new_line),
		// which bypasses the check.
		if (!keep_current_line && new_line.is_bound() && !cnv->get_schedule()->matches(welt, new_line->get_schedule())) {
			if (old_line.is_bound() && cnv->get_schedule()->matches(welt, old_line->get_schedule())) {
				new_line = old_line;
			}
			else {
				new_line = linehandle_t();
			}
		}
		int offset = 0;
		if (!new_line.is_bound()) {
			selection = 0;
			offset = 1;
			line_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("<no line>"), SYSCOL_TEXT);
		}

		FOR(vector_tpl<linehandle_t>, line, lines) {
			line_selector.new_component<line_scrollitem_t>(line);
			if (!new_line.is_bound()) {
				if (cnv->get_schedule()->matches(welt, line->get_schedule())) {
					selection = line_selector.count_elements() - 1;
					new_line = line;
					stats->set_line_color_index(new_line->get_line_color_index());
				}
			}
			else if (new_line == line) {
				selection = line_selector.count_elements() - 1;
			}
		}

		line_selector.set_selection(selection);
		line_scrollitem_t::sort_mode = line_scrollitem_t::SORT_BY_NAME;
		line_selector.sort(offset);
		old_line_count = player->simlinemgmt.get_line_count();

		last_schedule_count = cnv->get_schedule()->get_count();
	}
}



void schedule_gui_t::draw(scr_coord pos, scr_size size)
{
	// Deferred inline-display rebuild (see request_uncouple_entry_display):
	// structural changes run here, outside any event dispatch, mirroring
	// schedule_gui_stats_t::draw/update_schedule.
	if (uncouple_display_dirty && schedule) {
		uncouple_display_dirty = false;
		update_uncouple_entry_display();
	}
	if (couple_display_dirty && schedule) {
		couple_display_dirty = false;
		update_couple_entry_display();
	}
	// The automatic range stops follow the selected consist's position,
	// direction and remaining range, so the inputs are refreshed every frame.
	// The row markers are then updated by schedule_gui_stats_t::draw().
	const linehandle_t line = get_line();
	uint16 range_stop_full_km = 0;
	uint16 range_stop_remaining_km = 0;
	uint16 range_stop_traction_types = 0;
	uint8 range_stop_start_index = 0;
	bool range_stop_start_reversed = false;
	if (cnv.is_bound()) {
		range_stop_full_km = cnv->get_min_range();
		range_stop_remaining_km = cnv->get_min_remaining_range();
		range_stop_traction_types = cnv->get_traction_types();
		range_stop_start_reversed = cnv->get_reverse_schedule();
		if (cnv->get_schedule() != NULL && cnv->get_schedule()->get_current_stop() < schedule->get_count()) {
			range_stop_start_index = cnv->get_schedule()->get_current_stop();
		}
	}
	else if (line.is_bound()) {
		range_stop_full_km = line->get_min_range();
		range_stop_remaining_km = range_stop_full_km;
		range_stop_traction_types = line->get_traction_types();
	}
	stats->set_range_stop_state(range_stop_full_km, range_stop_remaining_km, range_stop_traction_types, range_stop_start_index, range_stop_start_reversed);
	stats->set_display_source(cnv.is_bound() ? cnv.get_rep() : NULL,
		!cnv.is_bound() && line.is_bound() ? line.get_rep() : NULL);
	update_range_stop_note();
	if (cnv.is_bound()) {
		if (cnv->get_goods_catg_index().is_contained(goods_manager_t::INDEX_PAS)) {
			filter_btn_all_pas.enable();
		}
		if (cnv->get_goods_catg_index().is_contained(goods_manager_t::INDEX_MAIL)) {
			filter_btn_all_mails.enable();
		}
		for (uint8 catg_index = goods_manager_t::INDEX_NONE + 1; catg_index < goods_manager_t::get_max_catg_index(); catg_index++)
		{
			if (cnv->get_goods_catg_index().is_contained(catg_index)) {
				filter_btn_all_freights.enable();
				break;
			}
		}
	}
	if(  player->simlinemgmt.get_line_count()!=old_line_count  ||  last_schedule_count!=schedule->get_count()  ) {
		// lines added or deleted
		init_line_selector();
		last_schedule_count = schedule->get_count();
		update_selection();
	}

	// after loading in network games, the schedule might still being updated
	if(  cnv.is_bound()  &&  cnv->get_state()==convoi_t::EDIT_SCHEDULE  &&  schedule->is_editing_finished()  ) {
		assert( convoi_t::EDIT_SCHEDULE==1 ); // convoi_t::EDIT_SCHEDULE is 1
		schedule->start_editing();
		cnv->call_convoi_tool( 's', "1" );
	}

	// always dirty, to cater for shortening of halt names and change of selections
	set_dirty();
	resize(scr_coord(0,0));
	gui_frame_t::draw(pos,size);
}


void schedule_gui_t::map_rotate90( sint16 y_size)
{
	schedule->rotate90(y_size);
}


void schedule_gui_t::rdwr(loadsave_t *file)
{
	// this handles only schedules of bound convois
	// lines are handled by line_management_gui_t

	// window size
	scr_size size = get_windowsize();
	size.rdwr( file );

	// convoy data
	convoi_t::rdwr_convoihandle_t(file, cnv);

	// schedules
	if(  file->is_loading()  ) {
		// dummy types
		old_schedule = new truck_schedule_t();
		schedule = new truck_schedule_t();
	}
	old_schedule->rdwr(file);
	schedule->rdwr(file);

	if(  file->is_loading()  ) {
		if(  cnv.is_bound() ) {
			// now we can open the window ...
			scr_coord const& pos = win_get_pos(this);
			schedule_gui_t *w = new schedule_gui_t( cnv->get_schedule(), cnv->get_owner(), cnv );
			create_win(pos, w, w_info, (ptrdiff_t)cnv->get_schedule());
			w->set_windowsize( size );
			w->schedule->copy_from( schedule );
			cnv->get_schedule()->finish_editing();
			w->schedule->finish_editing();
		}
		else {
			dbg->error( "schedule_gui_t::rdwr", "Could not restore schedule window for (%d)", cnv.get_id() );
		}
		player = NULL;
		delete old_schedule;
		delete schedule;
		schedule = old_schedule = NULL;
		cnv = convoihandle_t();
		destroy_win( this );
	}
}
