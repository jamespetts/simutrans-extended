/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "consist_order_gui.h"
#include <algorithm>
#include "convoi_detail_t.h"
#include "fleet_management_frame.h"
#include "convoi_frame.h"
#include "convoy_item.h"
#include "halt_detail.h"
#include "schedule_gui.h"
#include "simwin.h"
#include "messagebox.h"
#include "vehicle_detail.h"
#include "../bauer/goods_manager.h"
#include "../bauer/vehikelbauer.h"
#include "../boden/grund.h"
#include "../dataobj/loadsave.h"
#include "../display/viewport.h"
#include "../descriptor/goods_desc.h"
#include "../simhalt.h"
#include "../simline.h"
#include "../simconvoi.h"
#include "../simdepot.h"
#include "../simworld.h"
#include "../unicode.h"
#include "../vehicle/vehicle.h"
#include "components/gui_convoy_assembler.h"
#include "components/gui_divider.h"
#include "components/gui_table.h"
#include "components/gui_textarea.h"
#include "components/gui_waytype_image_box.h"
#include "../player/finance.h"


#define L_OWN_VEHICLE_COUNT_WIDTH (proportional_string_width("8,888") + D_H_SPACE)
#define L_OWN_VEHICLE_LABEL_OFFSET_LEFT (L_OWN_VEHICLE_COUNT_WIDTH + VEHICLE_BAR_HEIGHT*4+D_H_SPACE)

int vehicle_scrollitem_t::sort_mode = 0;
bool vehicle_scrollitem_t::sortreverse = false;

scr_size consist_list_t::get_min_size() const
{
	scr_size base = gui_scrolled_list_t::get_min_size();
	scr_coord_val wide = 0, tall = 0;
	for(  sint32 i = 0;  i < get_count();  i++  ) {
		if(  const scrollitem_t* const item = get_element(i)  ) {
			const scr_size m = item->get_min_size();
			scr_coord_val w = m.w;
			// Editable items report a fixed D_BUTTON_WIDTH instead of their
			// text width (e.g. convoy names); floor at the real text width.
			if(  const char* const t = item->get_text()  ) {
				w = max(w, (scr_coord_val)(2 * D_H_SPACE + display_calc_proportional_string_len_width(t, strlen(t))));
			}
			wide = max(wide, w);
			tall = max(tall, m.h);
		}
	}
	if(  wide > 0  ) {
		// Fit the widest item plus the list's own chrome: container side
		// margins and the vertical scrollbar, which is normally visible.
		wide += 2 * D_H_SPACE + D_SCROLLBAR_WIDTH;
	}
	else {
		// Empty list: keep a sane absolute floor so the column never collapses.
		wide = D_BUTTON_WIDTH * 2;
	}
	base.w = max(base.w, wide);
	if(  tall > 0  ) {
		base.h = max(base.h, min_rows * tall);
	}
	return base;
}


void consist_list_t::refresh()
{
	sort(0);
	// Row breathing room: top margin above the first row plus a small gap
	// between rows. sort() via reset_container_size() zeroes both.
	container.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, 0));
	container.set_spacing(scr_size(D_H_SPACE, D_V_SPACE / 2));
	container.set_size(container.get_min_size());
	set_scroll_position(0, 0);
}


// Consist-copier list rows: identical to convoy rows. The empty-list
// placeholder uses the shared translation key in convoy_scrollitem_t.
class consist_scrollitem_t : public convoy_scrollitem_t
{
public:
	consist_scrollitem_t(convoihandle_t c = convoihandle_t(), bool auto_text_color = false) : convoy_scrollitem_t(c, auto_text_color) { }

	// Sort state of the copier list: criterion (convoi_frame_t::sort_mode_t)
	// and direction. Static like the other sort settings in this window, so
	// the choice is kept when the window is reopened.
	static int sort_mode;
	static bool sortreverse;
	static bool compare(const gui_component_t *a, const gui_component_t *b);
};


int consist_scrollitem_t::sort_mode = convoi_frame_t::by_name;
bool consist_scrollitem_t::sortreverse = false;


// Non-editable consist entry for the representative selector: choosing the
// consist to fill from must not offer the inline rename that
// convoy_scrollitem_t's editable entries add to a combobox.
class representative_scrollitem_t : public convoy_scrollitem_t
{
public:
	representative_scrollitem_t(convoihandle_t c) : convoy_scrollitem_t(c, false) { }
	bool is_editable() const OVERRIDE { return false; }
};


bool consist_scrollitem_t::compare(const gui_component_t *aa, const gui_component_t *bb)
{
	const consist_scrollitem_t *a = dynamic_cast<const consist_scrollitem_t*>(aa);
	const consist_scrollitem_t *b = dynamic_cast<const consist_scrollitem_t*>(bb);
	const convoihandle_t ca = a ? a->get_convoy() : convoihandle_t();
	const convoihandle_t cb = b ? b->get_convoy() : convoihandle_t();
	// The empty-list placeholder has no convoy: keep it at the bottom in
	// either direction.
	if (!ca.is_bound() || !cb.is_bound()) {
		return ca.is_bound();
	}
	return convoi_frame_t::compare_convois(ca, cb, (convoi_frame_t::sort_mode_t)sort_mode, sortreverse);
}


// One line or consist registered at a stop that may be chosen as a named
// recipient of leftover vehicles in the shared fleet picker.
struct leftover_recipient_choice_t
{
	linehandle_t line;
	convoihandle_t convoy;
	bool is_convoy = false;

	uint16 get_id() const { return is_convoy ? convoy.get_id() : line.get_id(); }
	const char *get_name() const { return is_convoy ? convoy->get_name() : line->get_name(); }
	PIXVAL get_color() const { return is_convoy ? convoy->get_status_color() : line->get_line_color(); }
	bool is_valid() const { return is_convoy ? convoy.is_bound() : line.is_bound(); }
};

// Picker model for a named leftover-vehicle recipient. It lists the lines
// and consists of the schedule's way type registered at the edited stop, and
// reports the chosen line or consist to the consist-order window while that
// window is still open. With a target convoy and vehicle index it serves the
// Loose stock tab's per-row Recipient edit instead: the report sends the
// recipient tool command for that one pool vehicle.
class leftover_recipient_picker_model_t : public fleet_picker_model_t
{
	consist_order_frame_t *frame;
	player_t *player;
	halthandle_t halt;
	waytype_t waytype;
	uint16 current_id;
	bool current_is_convoy;
	const char *title;
	convoihandle_t target_convoy;
	uint8 target_index;
	vector_tpl<leftover_recipient_choice_t> entries;

	void collect_candidates(bool, waytype_t) OVERRIDE
	{
		entries.clear();
		if (!halt.is_bound()) {
			return;
		}
		for (uint32 i = 0; i < halt->registered_lines.get_count(); i++) {
			const linehandle_t line = halt->registered_lines[i];
			if (!line.is_bound() || line->get_schedule() == NULL || line->get_schedule()->get_waytype() != waytype) {
				continue;
			}
			leftover_recipient_choice_t choice;
			choice.line = line;
			entries.append(choice);
		}
		for (uint32 i = 0; i < halt->registered_convoys.get_count(); i++) {
			const convoihandle_t cnv = halt->registered_convoys[i];
			if (!cnv.is_bound() || cnv->get_schedule() == NULL || cnv->get_schedule()->get_waytype() != waytype) {
				continue;
			}
			leftover_recipient_choice_t choice;
			choice.convoy = cnv;
			choice.is_convoy = true;
			entries.append(choice);
		}
		// Default order is by name; the picker's sort headers re-sort the list.
		sort_candidates(0, false);
	}

	void sort_candidates(uint8 column, bool reverse) OVERRIDE
	{
		if (column >= 2) {
			return;
		}
		std::sort(entries.begin(), entries.end(), [column](const leftover_recipient_choice_t &a, const leftover_recipient_choice_t &b) {
			int cmp = column == 1 ? (int)a.is_convoy - (int)b.is_convoy : strcmp(a.get_name(), b.get_name());
			if (cmp == 0) {
				cmp = column == 1 ? strcmp(a.get_name(), b.get_name()) : (int)a.is_convoy - (int)b.is_convoy;
			}
			return cmp < 0;
		});
		if (reverse) {
			std::reverse(entries.begin(), entries.end());
		}
	}

	void fill_rows(gui_scrolled_list_t &list, const scr_coord_val *widths) OVERRIDE
	{
		for (uint32 i = 0; i < entries.get_count(); i++) {
			const leftover_recipient_choice_t &choice = entries[i];
			if (!choice.is_valid()) {
				continue;
			}
			list.new_component<fleet_row_t>(2);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row == NULL) {
				continue;
			}
			row->set_column_widths(widths, 2);
			row->set_cell(0, choice.get_name(), choice.get_color());
			row->set_cell(1, translator::translate(choice.is_convoy ? "Consist" : "Line"));
			row->selected = current_id != 0 && choice.is_convoy == current_is_convoy && choice.get_id() == current_id;
		}
		if (list.get_count() == 0) {
			list.new_component<fleet_row_t>(1);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row != NULL) {
				row->set_cell(0, translator::translate("No line or consist is available at this stop."));
				row->set_disabled(true);
			}
		}
	}

	void report(const vector_tpl<sint32> &selection) OVERRIDE
	{
		if (selection.empty() || selection[0] < 0 || (uint32)selection[0] >= entries.get_count()) {
			return;
		}
		const leftover_recipient_choice_t &choice = entries[selection[0]];
		if (!choice.is_valid() || !is_host_live()) {
			return;
		}
		if (target_convoy.is_bound()) {
			frame->set_loose_vehicle_recipient(target_convoy, target_index, choice.get_id(),
				choice.is_convoy ? (uint8)vehicle_t::loose_recipient_is_convoy : 0);
		}
		else {
			frame->set_leftover_recipient(choice.get_id(), choice.is_convoy);
		}
	}

	void append_row_keys(vector_tpl<uint64> &keys) const OVERRIDE
	{
		for (uint32 i = 0; i < entries.get_count(); i++) {
			uint64 key = (uint64)entries[i].get_id() + 1;
			if (entries[i].is_convoy) {
				key |= (uint64)1 << 32;
			}
			keys.append(key);
		}
	}

public:
	leftover_recipient_picker_model_t(consist_order_frame_t *frame_, player_t *player_, halthandle_t halt_, waytype_t waytype_, uint16 current_id_, bool current_is_convoy_, convoihandle_t target_convoy_ = convoihandle_t(), uint8 target_index_ = 0) :
		frame(frame_), player(player_), halt(halt_), waytype(waytype_),
		current_id(current_id_), current_is_convoy(current_is_convoy_),
		title(translator::translate("Choose a line or consist")),
		target_convoy(target_convoy_), target_index(target_index_)
	{
	}

	player_t *get_player() const OVERRIDE { return player; }
	const char *get_title() const OVERRIDE { return title; }
	uint8 get_column_count() const OVERRIDE { return 2; }
	const char *get_column_title(uint8 column) const OVERRIDE
	{
		static const char *const titles[2] = { "Name", "Type" };
		return column < 2 ? titles[column] : "";
	}
	scr_coord_val get_column_width(uint8 column) const OVERRIDE
	{
		static const scr_coord_val widths[2] = { 260, 90 };
		return column < 2 ? widths[column] : 0;
	}
	scr_coord_val get_minimum_width() const OVERRIDE { return 420; }
	bool is_host_live() const OVERRIDE { return win_get_magic(magic_consist_order) == frame; }
};

// One entry of the home-depot filter dropdown: the "All" template (invalid
// position), or a depot of the player, identified by its position.
class depot_filter_scrollitem_t : public gui_scrolled_list_t::const_text_scrollitem_t
{
	koord3d depot_pos;
	cbuffer_t text_buf;

public:
	// dep == NULL builds the "All" template entry.
	depot_filter_scrollitem_t(depot_t *dep = NULL) :
		gui_scrolled_list_t::const_text_scrollitem_t(NULL, SYSCOL_TEXT)
	{
		if (dep) {
			text_buf.printf("%s %s", dep->get_name(), dep->get_pos().get_2d().get_fullstr());
			depot_pos = dep->get_pos();
		}
		else {
			text_buf.append(translator::translate("All"));
			depot_pos = koord3d::invalid;
		}
		set_text_pointer(text_buf);
	}

	koord3d get_depot_pos() const { return depot_pos; }
};

// sort option for Vehicle Picker
static const char *vp_sort_text[vehicle_scrollitem_t::SORT_MODES] = {
	"Name",
	"by_own",
	"Leistung",
	"cl_btn_sort_max_speed",
	"Intro. date",
	"Role"
};


vehicle_scrollitem_t::vehicle_scrollitem_t(own_vehicle_t own_veh_)
	: gui_label_t(own_veh_.veh_type == nullptr ? "Vehicle not found" : own_veh_.veh_type->get_name(), SYSCOL_TEXT)
{
	own_veh = own_veh_;

	set_focusable(true);
	focused = false;
	selected = false;

	if( own_veh.veh_type!=nullptr ) {
		label.buf().printf("%5u", own_veh.count);
		label.update();
		label.set_fixed_width(proportional_string_width("8,888"));

		// vehicle color bar
		uint16 month_now = world()->get_current_month();
		colorbar.set_flags(own_veh.veh_type->get_basic_constraint_prev(), own_veh.veh_type->get_basic_constraint_next(), own_veh.veh_type->get_interactivity());
		colorbar_edge.set_flags(own_veh.veh_type->get_basic_constraint_prev(), own_veh.veh_type->get_basic_constraint_next(), own_veh.veh_type->get_interactivity());
		colorbar.init(own_veh.veh_type->get_vehicle_status_color());
		colorbar_edge.init(SYSCOL_LIST_TEXT_SELECTED_FOCUS, colorbar.get_size()+scr_size(2,2));
	}
	else {
		set_color(SYSCOL_EDIT_TEXT_DISABLED);
	}
}


scr_size vehicle_scrollitem_t::get_min_size() const
{
	return scr_size(L_OWN_VEHICLE_LABEL_OFFSET_LEFT + gui_label_t::get_min_size().w,LINESPACE);
}


void vehicle_scrollitem_t::draw(scr_coord offset)
{
	scr_coord_val left = D_H_SPACE;
	if( own_veh.veh_type!=nullptr ) {
		if (selected) {
			display_fillbox_wh_clip_rgb(pos.x+offset.x, pos.y+offset.y, get_size().w, get_size().h+1, (focused ? SYSCOL_LIST_BACKGROUND_SELECTED_F : SYSCOL_LIST_BACKGROUND_SELECTED_NF), true);
			color = SYSCOL_LIST_TEXT_SELECTED_FOCUS;
			label.set_color(SYSCOL_LIST_TEXT_SELECTED_FOCUS);
			colorbar_edge.draw(pos + offset + scr_coord(L_OWN_VEHICLE_COUNT_WIDTH-1, D_GET_CENTER_ALIGN_OFFSET(colorbar.get_size().h, get_size().h)-1));
		}
		else {
			color = SYSCOL_TEXT;
			label.set_color(SYSCOL_TEXT);
		}

		label.draw(pos+offset + scr_coord(left,0));
		colorbar.draw(pos+offset + scr_coord(L_OWN_VEHICLE_COUNT_WIDTH, D_GET_CENTER_ALIGN_OFFSET(colorbar.get_size().h, get_size().h)));
		left = L_OWN_VEHICLE_LABEL_OFFSET_LEFT;
	}
	gui_label_t::draw(offset+scr_coord(left,0));
}


bool vehicle_scrollitem_t::compare(const gui_component_t *aa, const gui_component_t *bb)
{
	const vehicle_scrollitem_t *a = dynamic_cast<const vehicle_scrollitem_t*>(aa);
	const vehicle_scrollitem_t *b = dynamic_cast<const vehicle_scrollitem_t*>(bb);
	int cmp = 0;
	switch (sort_mode) {
		case by_own:
			cmp = a->own_veh.count - b->own_veh.count;
			return sortreverse ? cmp > 0 : cmp < 0;
		case by_power:
			cmp = vehicle_builder_t::compare_vehicles(a->get_vehicle(), b->get_vehicle(), (vehicle_builder_t::sort_mode_t)vehicle_builder_t::sb_power);
			break;
		case by_max_speed:
			cmp = vehicle_builder_t::compare_vehicles(a->get_vehicle(), b->get_vehicle(), (vehicle_builder_t::sort_mode_t)vehicle_builder_t::sb_speed);
			break;
		case by_intro_date:
			cmp = vehicle_builder_t::compare_vehicles(a->get_vehicle(), b->get_vehicle(), (vehicle_builder_t::sort_mode_t)vehicle_builder_t::sb_intro_date);
			break;
		case by_role:
			cmp = vehicle_builder_t::compare_vehicles(a->get_vehicle(), b->get_vehicle(), (vehicle_builder_t::sort_mode_t)vehicle_builder_t::sb_role);
			break;
		default: // by_name
			cmp = vehicle_builder_t::compare_vehicles(a->get_vehicle(), b->get_vehicle(), (vehicle_builder_t::sort_mode_t)vehicle_builder_t::sb_name);
			break;
	}

	return sortreverse ? cmp <= 0 : cmp > 0;
}



bool gui_vehicle_element_list_t::infowin_event(const event_t *ev)
{
	int sel_index = index_at(scr_coord(0,0) - pos, ev->mouse_pos.x, ev->mouse_pos.y);
	if( sel_index != -1 ) {
		if( (IS_LEFTCLICK(ev) || IS_LEFTDBLCLK(ev)) || (IS_RIGHTCLICK(ev) || IS_RIGHTDBLCLK(ev))) {
			value_t p;
			p.i = (IS_LEFTCLICK(ev) || IS_LEFTDBLCLK(ev)) ? sel_index : -(++sel_index);
			call_listeners(p);
			return true;
		}
	}
	return false;
}


gui_consist_order_shifter_t::gui_consist_order_shifter_t(consist_order_t *order_, uint32 index, consist_order_frame_t *frame_)
{
	order = order_;
	frame = frame_;
	slot_index = index;

	//set_margin(scr_size(D_H_SPACE,D_V_SPACE), scr_size(D_H_SPACE, 0));
	set_table_layout(4,1);
	set_spacing(scr_size(0, D_V_SPACE));

	bt_forward.init(button_t::roundbox_left, "<");
	bt_forward.enable(slot_index > 0);
	bt_forward.add_listener(this);
	add_component(&bt_forward);

	bt_remove.init(button_t::box, "X");
	bt_remove.background_color=color_idx_to_rgb(COL_RED);
	bt_remove.set_tooltip(translator::translate("Remove this slot from the consist order."));
	bt_remove.add_listener(this);
	add_component(&bt_remove);

	bt_backward.init(button_t::roundbox_right, ">");
	bt_backward.enable(slot_index < order->get_count()-1);
	bt_backward.add_listener(this);
	add_component(&bt_backward);

	bt_select.init(button_t::roundbox, "Select");
	bt_select.set_tooltip(translator::translate("Select this position for the Fill, Replace, Attach and Detach operations."));
	bt_select.add_listener(this);
	add_component(&bt_select);
}

bool gui_consist_order_shifter_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	if (slot_index >= order->get_count()) return false;

	if (comp == &bt_select) {
		if (frame) {
			frame->select_operation_slot(slot_index, (uint8)event_get_last_control_shift());
		}
		return true;
	}
	if (comp == &bt_remove) {
		order->remove_order(slot_index);
		if (frame) {
			frame->remove_expanded(slot_index);
			frame->selection_after_remove(slot_index);
		}
	}
	if (comp == &bt_forward && slot_index > 0) {
		order->move_element(slot_index, slot_index - 1);
		if (frame) {
			frame->swap_expanded(slot_index, slot_index - 1);
			frame->selection_after_swap(slot_index, slot_index - 1);
		}
	}
	if (comp == &bt_backward) {
		// move_element ignores the out-of-range target when already last
		order->move_element(slot_index, slot_index + 1);
		if (frame) {
			frame->swap_expanded(slot_index, slot_index + 1);
			frame->selection_after_swap(slot_index, slot_index + 1);
		}
	}
	return true;
}


// Class display name for a passenger/mail category: accommodation names first
// (must_carry_class is about accommodation carried), then wealth, then fare —
// whichever series the pakset translates is shown, so a missing series falls
// through instead of falling back to numbers.
static const char *rule_class_name(uint8 catg, uint8 cls)
{
	if (catg != goods_manager_t::INDEX_PAS && catg != goods_manager_t::INDEX_MAIL) {
		return nullptr;
	}
	const char *name = goods_manager_t::get_default_accommodation_class_name(catg, cls);
	if (name && name[0]) {
		return name;
	}
	name = goods_manager_t::get_translated_wealth_name(catg, cls);
	if (name && name[0]) {
		return name;
	}
	return goods_manager_t::get_translated_fare_class_name(catg, cls);
}


// Compact one-line description of a rule-based alternative for the slot list.
static void rule_summary(cbuffer_t &buf, uint32 number, const vehicle_description_element &rule, uint8 catg)
{
	buf.clear();
	buf.printf("%s %u (", translator::translate("Rule"), number);
	if (rule.engine_type >= 10) {
		buf.append(translator::translate("Any"));
	}
	else {
		buf.append(translator::translate(vehicle_builder_t::engine_type_names[rule.engine_type + 1]));
	}
	if (rule.must_carry_class) {
		const char *name = rule_class_name(catg, rule.must_carry_class);
		if (name && name[0]) {
			buf.append(", ");
			buf.append(name);
		}
		else {
			buf.printf(", class %u+", rule.must_carry_class);
		}
	}
	uint32 limits = 0;
	if (rule.min_catering || rule.max_catering != 5) limits++;
	if (rule.min_range || rule.max_range != UINT32_MAX_VALUE) limits++;
	if (rule.min_brake_force || rule.max_brake_force != 65535) limits++;
	if (rule.min_power || rule.max_power != UINT32_MAX_VALUE) limits++;
	if (rule.min_tractive_effort || rule.max_tractive_effort != UINT32_MAX_VALUE) limits++;
	if (rule.min_topspeed || rule.max_topspeed != UINT32_MAX_VALUE) limits++;
	if (rule.min_weight || rule.max_weight != UINT32_MAX_VALUE) limits++;
	if (rule.min_axle_load || rule.max_axle_load != UINT32_MAX_VALUE) limits++;
	if (rule.min_capacity || rule.max_capacity != 65535) limits++;
	if (rule.min_running_cost || rule.max_running_cost != UINT32_MAX_VALUE) limits++;
	if (rule.min_fixed_cost || rule.max_fixed_cost != UINT32_MAX_VALUE) limits++;
	if (rule.min_fuel_per_km || rule.max_fuel_per_km != UINT32_MAX_VALUE) limits++;
	if (rule.min_staff_hundredths || rule.max_staff_hundredths != UINT32_MAX_VALUE) limits++;
	if (rule.min_drivers || rule.max_drivers != UINT32_MAX_VALUE) limits++;
	if (limits) {
		buf.printf(", %u limits", limits);
	}
	else {
		buf.append(translator::translate(", match-all"));
	}
	if (rule.empty) {
		buf.append(translator::translate(", wildcard"));
	}
	if (rule.load_requirement == vehicle_description_element::load_only_loaded) {
		buf.append(translator::translate(", loaded vehicles only"));
	}
	else if (rule.load_requirement == vehicle_description_element::load_only_empty) {
		buf.append(translator::translate(", empty vehicles only"));
	}
	buf.append(")");
}


gui_vehicle_description_element_t::gui_vehicle_description_element_t(consist_order_t *order_, uint32 index, waytype_t wt, consist_order_frame_t *frame_) :
	vde(&vde_vec),
	scrolly(&vde, false, true)
{
	order = order_;
	slot_index = index;
	way_type = wt;
	frame = frame_;

	if (slot_index < order->get_count()) {
		set_table_layout(1,0);
		set_alignment(ALIGN_TOP);

		// A wildcard alternative disregards its attribute rules. This is not
		// the separate option that permits the slot itself to be omitted.
		bt_can_empty.init(button_t::square_automatic, "Any vehicle may occupy this slot");
		bt_can_empty.set_tooltip(translator::translate("Make every rule-based alternative in this slot a wildcard that matches any vehicle."));
		bt_can_empty.add_listener(this);
		add_component(&bt_can_empty);

		bt_optional.init(button_t::square_automatic, "This slot may be omitted");
		bt_optional.set_tooltip(translator::translate("Allow this slot to remain unfilled at any position; later mandatory slots move forward."));
		bt_optional.add_listener(this);
		add_component(&bt_optional);

		// The rotation setting: do not keep the vehicle already in this position.
		// The position is then filled from the other vehicles in the consist and
		// from loose stock at the stop, preferring a vehicle that does not need
		// replenishment. Same-type substitutions (a fresh horse, locomotive or
		// trailer for a tired one) need this flag because the end-state list is
		// identical before and after the swap.
		bt_replace.init(button_t::square_automatic, "Replace the vehicle here");
		bt_replace.set_tooltip("Do not keep the vehicle already in this position. The position is filled from the other vehicles in the consist and from loose stock at this stop, preferring a vehicle that does not need replenishment. If no other matching vehicle is available, the order cannot be carried out and the consist continues unchanged.");
		bt_replace.add_listener(this);
		add_component(&bt_replace);

		load_row = add_table(2,1);
		{
			new_component<gui_label_t>("Required load state");
			load_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Any load state"), SYSCOL_TEXT);
			load_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Loaded vehicles only"), SYSCOL_TEXT);
			load_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Empty vehicles only"), SYSCOL_TEXT);
			load_selector.add_listener(this);
			add_component(&load_selector);
		}
		end_table();

		// Category label indented like the slot contents.
		{
			catg_row = add_table(2,1);
			catg_row->set_alignment(ALIGN_TOP | ALIGN_CENTER_V);
			new_component<gui_margin_t>(D_H_SPACE, 0);
			catg_row->add_component(&lb_catg);
			end_table();
		}

		// constraints check indicator
		state_tbl = add_table(2,1);
		state_tbl->set_spacing(scr_size(0, 0));
		state_tbl->set_force_equal_columns(true);
		{
			state_prev.set_show_frame(false);
			state_next.set_show_frame(false);
			add_component(&state_prev);
			add_component(&state_next);
		}
		end_table();
		const scr_coord grid = gui_convoy_assembler_t::get_grid(way_type);
		vde.set_grid(grid);
		vde.set_placement(gui_convoy_assembler_t::get_placement(way_type));
		vde.set_player_nr(world()->get_active_player_nr());
		vde.set_max_width(grid.x+ 2 * gui_image_list_t::BORDER);
		vde.add_listener(this);

		scrolly.set_maximize(true);
		// image list height
		scrolly.set_min_height(grid.y+D_H_SPACE*2);
		gui_aligned_container_t *tbl_orders = add_table(1,2);
		tbl_orders->set_alignment(ALIGN_TOP | ALIGN_CENTER_H);
		tbl_orders->set_table_frame(false,true);
		tbl_orders->set_margin(scr_size(0,0), scr_size(D_SCROLLBAR_WIDTH,0));
		{
			add_component(&scrolly);
			new_component<gui_fill_t>(false, true);
		}
		end_table();

		// Rule alternatives are indented under the slot like its images, so
		// wrap them (header + list) in a container with a left margin.
		rule_wrap = add_table(1,0);
		rule_wrap->set_table_layout(1,0);
		rule_wrap->set_margin(scr_size(D_H_SPACE,0), scr_size(0,0));
		rule_wrap->set_alignment(ALIGN_TOP);
		{
			rule_header = rule_wrap->new_component<gui_label_t>("Rule-based alternatives:");
			rule_table = rule_wrap->new_component<gui_aligned_container_t>();
			rule_table->set_table_layout(1,0);
			rule_table->set_alignment(ALIGN_TOP);
		}
		end_table();

		bt_add_rule.init(button_t::roundbox, "Add rule");
		bt_add_rule.set_tooltip(translator::translate("Add a rule-based alternative to this slot"));
		bt_add_rule.add_listener(this);
		add_component(&bt_add_rule);

		// Compact form (design P4): a badges line stands in for the controls
		// that apply_compact() hides, and the expander reveals them again.
		add_component(&lb_badges);
		bt_expand.init(button_t::roundbox, "Details");
		bt_expand.set_tooltip(translator::translate("Show or hide the full settings for this position."));
		bt_expand.add_listener(this);
		add_component(&bt_expand);

		update();
	}
}


// Compact form: the image, the badges line and the Details expander stand
// in for the full control set. The hidden components stay alive with their
// state; only visibility and the expander label change.
void gui_vehicle_description_element_t::apply_compact()
{
	if (load_row == nullptr) {
		// Constructed for an out-of-range slot: no controls were built.
		return;
	}
	const bool compact = frame && frame->is_compact_slot(slot_index);
	bt_can_empty.set_visible(!compact);
	bt_optional.set_visible(!compact);
	bt_replace.set_visible(!compact);
	load_row->set_visible(!compact);
	catg_row->set_visible(!compact);
	state_tbl->set_visible(!compact);
	rule_wrap->set_visible(!compact);
	bt_add_rule.set_visible(!compact);
	lb_badges.set_visible(compact);
	// button_t::set_text translates exactly once, so pass untranslated keys.
	bt_expand.set_text(compact ? "Details" : "Hide details");
}


void gui_vehicle_description_element_t::update()
{
	clear_ptr_vector(vde_vec);
	if (slot_index < order->get_count()) {
		consist_order_element_t elem = order->access_order(slot_index);
		old_count = elem.get_count();
		bt_optional.pressed = elem.is_optional();
		bt_replace.pressed = elem.is_replace();
		bt_replace.enable(old_count > 0);
		uint8 load_requirement = old_count ? elem.get_vehicle_description(0).load_requirement : (uint8)vehicle_description_element::load_any;
		for (uint32 i = 1; i < old_count; i++) {
			if (elem.get_vehicle_description(i).load_requirement != load_requirement) {
				load_requirement = vehicle_description_element::load_any;
				break;
			}
		}
		load_selector.set_selection(load_requirement);
		load_selector.enable(old_count > 0);
		// Slot-level display: checked iff every alternative is a wildcard.
		// Individual alternatives are edited in the rule editor window.
		if (old_count == 0) {
			bt_can_empty.pressed = false;
			bt_can_empty.disable();
		}
		else {
			bt_can_empty.enable();
			bool all_empty = true;
			for (uint32 i = 0; i < old_count; i++) {
				if (!elem.get_vehicle_description(i).empty) {
					all_empty = false;
					break;
				}
			}
			bt_can_empty.pressed = all_empty;
		}

		// Slot goods category (replaces the dead btn_goods key, which is in no translation file).
		lb_catg.buf().clear();
		const uint8 slot_catg = elem.get_catg_index();
		if (slot_catg != goods_manager_t::INDEX_NONE && slot_catg < goods_manager_t::get_max_catg_index()) {
			lb_catg.buf().printf("%s: %s", translator::translate("Category"), translator::translate(goods_manager_t::get_info_catg_index(slot_catg)->get_catg_name()));
		}
		else {
			lb_catg.buf().printf("%s: %s", translator::translate("Category"), translator::translate("none"));
		}
		lb_catg.update();

		// update images
		uint32 specifics = 0;
		for (uint8 i = 0; i < elem.get_count(); i++) {
			if (const vehicle_desc_t* veh_type = elem.get_vehicle_description(i).specific_vehicle) {
				specifics++;
				gui_image_list_t::image_data_t* img_data = new gui_image_list_t::image_data_t(veh_type->get_name(), veh_type->get_base_image());
				// The vehicle state bar color here is determined only by the timeline
				const PIXVAL state_col = veh_type->get_vehicle_status_color();
				img_data->lcolor = state_col;
				img_data->rcolor = state_col;
				img_data->basic_coupling_constraint_prev = veh_type->get_basic_constraint_prev();
				img_data->basic_coupling_constraint_next = veh_type->get_basic_constraint_next();
				img_data->interactivity = veh_type->get_interactivity();
				vde_vec.append(img_data);
			}
			// Rule-based alternatives (specific_vehicle == nullptr) are listed below, not as images.
		}

		// rebuild the rule-alternative rows
		rule_table->remove_all();
		rule_alt_indices.clear();
		rule_edit_buttons.clear();
		rule_remove_buttons.clear();
		scrolly.set_visible(specifics > 0);
		uint32 rule_no = 0;
		for (uint32 i = 0; i < elem.get_count(); i++) {
			if (elem.get_vehicle_description(i).specific_vehicle) {
				continue;
			}
			rule_alt_indices.append(i);
			rule_table->add_table(3,1);
			{
				cbuffer_t summary;
				rule_summary(summary, ++rule_no, elem.get_vehicle_description(i), elem.get_catg_index());
				// NOTE: new_component() already adds (and takes ownership), so the
				// components must NOT also be passed to add_component() — that
				// would insert every widget twice and wrap phantom rows.
				gui_label_buf_t *lb = rule_table->new_component<gui_label_buf_t>();
				lb->buf().append(summary);
				lb->update();

				button_t *bt_edit = rule_table->new_component<button_t>();
				bt_edit->init(button_t::roundbox, "Edit");
				bt_edit->set_tooltip(translator::translate("Edit this rule alternative"));
				bt_edit->add_listener(this);
				rule_edit_buttons.append(bt_edit);

				button_t *bt_del = rule_table->new_component<button_t>();
				bt_del->init(button_t::roundbox, "Remove");
				bt_del->set_tooltip(translator::translate("Remove this rule alternative from the slot"));
				bt_del->add_listener(this);
				rule_remove_buttons.append(bt_del);
			}
			rule_table->end_table();
		}
		rule_table->set_size(rule_table->get_min_size());
		rule_header->set_visible(!rule_alt_indices.empty());

		// update connection statuses
		state_prev.set_color(order->get_constraint_state_color(slot_index, false));
		state_next.set_color(order->get_constraint_state_color(slot_index));

		// Compact badges: one letter per active setting, so the compact card
		// shows the position's configuration without the full control set.
		// "-" when nothing is active keeps a hover target for the tooltip.
		cbuffer_t badges;
		if (elem.is_replace()) {
			badges.append("R");
		}
		if (elem.is_optional()) {
			badges.append(badges.len() ? " O" : "O");
		}
		for (uint32 i = 0; i < old_count; i++) {
			if (elem.get_vehicle_description(i).load_requirement != vehicle_description_element::load_any) {
				badges.append(badges.len() ? " L" : "L");
				break;
			}
		}
		if (!badges.len()) {
			badges.append("-");
		}
		lb_badges.buf().clear();
		lb_badges.buf().append(badges);
		lb_badges.update();

		// Badge tooltip: the slot's named types, then the letters spelled
		// out with the full form's checkbox wording.
		badge_tip.clear();
		bool named = false;
		for (uint32 i = 0; i < old_count; i++) {
			if (const vehicle_desc_t *veh_type = elem.get_vehicle_description(i).specific_vehicle) {
				if (named) {
					badge_tip.append(", ");
				}
				badge_tip.append(translator::translate(veh_type->get_name()));
				named = true;
			}
		}
		if (!named) {
			badge_tip.append(translator::translate("none"));
		}
		badge_tip.append(". ");
		badge_tip.append(translator::translate("R: Replace the vehicle here. O: this slot may be omitted. L: only loaded or only empty vehicles are accepted."));
		lb_badges.set_tooltip(badge_tip);
	}
	apply_compact();
	set_size(get_min_size());
}

void gui_vehicle_description_element_t::show_vehicle_detail(uint32 index)
{
	if (slot_index < order->get_count()) {
		consist_order_element_t elem = order->access_order(slot_index);
		if (const vehicle_desc_t* veh_type = elem.get_vehicle_description(index).specific_vehicle) {
			vehicle_detail_t *win = dynamic_cast<vehicle_detail_t*>(win_get_magic(magic_vehicle_detail_for_consist_order));
			if (!win) {
				create_win(new vehicle_detail_t(veh_type), w_info, magic_vehicle_detail_for_consist_order);
			}
			else {
				win->set_vehicle(veh_type);
				top_win(win, false);
			}
		}
	}
}


void gui_vehicle_description_element_t::open_rule_editor(uint32 alt_index)
{
	consist_rule_editor_t *win = dynamic_cast<consist_rule_editor_t*>(win_get_magic(magic_consist_rule_editor));
	if (!win) {
		create_win(new consist_rule_editor_t(world()->get_active_player(), order, slot_index, alt_index, way_type), w_info, magic_consist_rule_editor);
	}
	else {
		win->retarget(world()->get_active_player(), order, slot_index, alt_index, way_type);
		top_win(win, false);
	}
}

void gui_vehicle_description_element_t::draw(scr_coord offset)
{
	if (slot_index < order->get_count()) {
		consist_order_element_t elem = order->access_order(slot_index);
		if (elem.get_count() != old_count) {
			update();
		}
		gui_aligned_container_t::draw(offset);
	}
}

bool gui_vehicle_description_element_t::action_triggered(gui_action_creator_t *comp, value_t p)
{
	if (order->get_count() <= slot_index) { return false; }

	if (comp == &bt_expand) {
		if (frame) {
			frame->set_slot_expanded(slot_index, frame->is_compact_slot(slot_index));
		}
		return true;
	}
	if (comp == &bt_can_empty) {
		// square_automatic has already flipped pressed; store it slot-wide.
		consist_order_element_t &elem = order->access_order(slot_index);
		for (uint32 i = 0; i < elem.get_count(); i++) {
			elem.access_vehicle_description(i).set_empty(bt_can_empty.pressed);
		}
		order->touch();
		update();
	}
	else if (comp == &bt_optional) {
		order->access_order(slot_index).set_optional(bt_optional.pressed);
		order->touch();
		update();
	}
	else if (comp == &bt_replace) {
		order->access_order(slot_index).set_replace(bt_replace.pressed);
		order->touch();
		update();
	}
	else if (comp == &load_selector) {
		consist_order_element_t &elem = order->access_order(slot_index);
		const uint8 requirement = (uint8)(load_selector.get_selection() < 0 ? vehicle_description_element::load_any : load_selector.get_selection());
		for (uint32 i = 0; i < elem.get_count(); i++) {
			elem.access_vehicle_description(i).load_requirement = requirement;
		}
		order->touch();
		update();
	}
	else if (comp == &bt_add_rule) {
		consist_order_element_t &elem = order->access_order(slot_index);
		elem.append_rule();
		order->touch();
		open_rule_editor(elem.get_count() - 1);
	}
	else if (comp == &vde && slot_index < order->get_count()) {
		if (p.i<0) {
			uint32 index = -1 - p.i;
			consist_order_element_t &elem = order->access_order(slot_index);
			if(index<elem.get_count()){
				elem.remove_vehicle_description_at(index);
				order->touch();
			}
		}
		else {
			show_vehicle_detail((uint32)p.i);
		}
	}
	else {
		for (uint32 k = 0; k < rule_edit_buttons.get_count(); k++) {
			if (comp == rule_edit_buttons[k]) {
				open_rule_editor(rule_alt_indices[k]);
				break;
			}
			if (comp == rule_remove_buttons[k]) {
				consist_order_element_t &elem = order->access_order(slot_index);
				elem.remove_vehicle_description_at(rule_alt_indices[k]);
				order->touch();
				break;
			}
		}
	}
	return true;
}


cont_order_overview_t::cont_order_overview_t(consist_order_t *order, waytype_t wt, consist_order_frame_t *frame_)
{
	this->order = order;
	way_type = wt;
	frame = frame_;
	// The frame constructs this before its own selection members, but the
	// order is still empty here, so the card loop below (which queries the
	// frame's selection set) does not run until a later rebuild.
	init_table();
}


// One checkbox row per constrainable line in the rule editor, in
// consist_rule_editor_t::bt_use/num_min/num_max order.
enum rule_line_index {
	line_class = 0,
	line_catering,
	line_range,
	line_brake,
	line_power,
	line_effort,
	line_speed,
	line_weight,
	line_axle,
	line_capacity,
	line_runcost,
	line_fixcost,
	line_fuel,
	line_staff,
	line_drivers
};

struct rule_line_def_t {
	const char *name;
	uint32 type_max;    // value meaning "no limit" in the data
	uint32 edit_max;    // largest value offered in the number inputs
	uint32 default_min; // finite range installed when a line is ticked
	uint32 default_max;
};

// The shared min()/max() in simtypes.h take and return SIGNED int. Any uint32
// bound above INT_MAX (i.e. every UINT32_MAX_VALUE "no limit" ceiling) narrows
// to a negative on conversion, so min()/max() on rule bounds silently computed
// garbage: set_line() stored U32MAX, refresh displayed 0 after sint32+clamp,
// validation failed everything red. Local unsigned versions for all uint32
// bounds below; the int helpers stay for genuine int quantities.
static inline uint32 umin32(uint32 a, uint32 b) { return a < b ? a : b; }
static inline uint32 umax32(uint32 a, uint32 b) { return a > b ? a : b; }

// Checkbox tooltip of a rule line. The fuel bound applies to every traction
// mode of a vehicle (vehicle_t::desc_matches_rule compares it with each mode),
// so the fuel line says so and its suggested range covers every mode.
static const char *rule_line_tooltip(uint8 line)
{
	return line == line_fuel
		? "The fuel-rate bound applies to every traction mode of a vehicle. The suggested range covers the lowest and highest fuel rate of every mode of every available vehicle."
		: "Constrain this line (unchecked means any value)";
}

// Finite defaults are arbitrary starting points for newly checked lines,
// per user request; the user narrows them as needed.
static const rule_line_def_t rule_line_defs[consist_rule_editor_t::LINE_COUNT] = {
	{ "Minimum class carried", 255, 255, 1, 1 },
	{ "Catering level", 5, 5, 1, 5 },
	{ "Range (km)", UINT32_MAX_VALUE, 999999, 0, 1000 },
	{ "Brake force (kN)", 65535, 65535, 0, 500 },
	{ "Power (kW)", UINT32_MAX_VALUE, 999999, 0, 2000 },
	{ "Tractive effort (kN)", UINT32_MAX_VALUE, 999999, 0, 500 },
	{ "Top speed (km/h)", UINT32_MAX_VALUE, 9999, 0, 200 },
	{ "Weight (t)", UINT32_MAX_VALUE, 99999, 0, 1000 },
	{ "Axle load (t)", UINT32_MAX_VALUE, 9999, 0, 30 },
	{ "Capacity", 65535, 65535, 0, 200 },
	{ "Maintenance cost", UINT32_MAX_VALUE, 99999999, 0, 1000000 },
	{ "Fixed maintenance", UINT32_MAX_VALUE, 99999999, 0, 1000000 },
	{ "Fuel per km", UINT32_MAX_VALUE, 9999999, 0, 100000 },
	{ "Staff", UINT32_MAX_VALUE, 999999, 0, 10000 },
	{ "Drivers", UINT32_MAX_VALUE, 999, 0, 10 },
};


consist_rule_editor_t::consist_rule_editor_t() :
	gui_frame_t(translator::translate("Set vehicle by rules"))
{
	set_table_layout(1,0);
	set_alignment(ALIGN_TOP);

	add_table(2,1);
	{
		new_component<gui_label_t>("Traction type");
		// Index 0 is "any" (matcher wildcard); the rest follow the engine enum.
		engine_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Any"), SYSCOL_TEXT);
		for (uint8 i = 0; i < 10; i++) {
			engine_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(vehicle_builder_t::engine_type_names[i + 1]), SYSCOL_TEXT);
		}
		engine_selector.add_listener(this);
		add_component(&engine_selector);
	}
	end_table();

	add_table(2,1);
	{
		new_component<gui_label_t>("Goods category");
		// The options depend on the slot's specific vehicles (one category per
		// slot), so they are built in build_catg_list() on every retarget.
		catg_selector.add_listener(this);
		add_component(&catg_selector);
	}
	end_table();

	bt_empty.init(button_t::square_automatic, "This alternative matches any vehicle");
	bt_empty.set_tooltip(translator::translate("Make this alternative a wildcard that disregards its attribute rules. This does not make the slot optional."));
	bt_empty.add_listener(this);
	add_component(&bt_empty);

	add_table(2,1);
	{
		new_component<gui_label_t>("Minimum class carried");
		class_selector.add_listener(this);
		add_component(&class_selector);
	}
	end_table();

	// Shows how many vehicles the rule can draw on; makes an empty pool obvious
	// instead of every line simply turning red.
	add_component(&lb_pool);

	// One checkbox row per constrainable line. Unticked lines show their
	// effective range (0 to the attainable maximum) greyed out; ticking
	// installs the real pool span and enables the inputs.
	for (uint8 l = 1; l < LINE_COUNT; l++) {
		add_table(3,1);
		{
			bt_use[l].init(button_t::square_automatic, rule_line_defs[l].name);
			bt_use[l].set_tooltip(rule_line_tooltip(l));
			bt_use[l].add_listener(this);
			add_component(&bt_use[l]);
			num_min[l].add_listener(this);
			add_component(&num_min[l]);
			num_max[l].add_listener(this);
			add_component(&num_max[l]);
		}
		end_table();
	}

	add_table(2,1);
	{
		bt_ok.init(button_t::roundbox, "OK");
		bt_ok.set_tooltip(translator::translate("Apply these rules"));
		bt_ok.add_listener(this);
		add_component(&bt_ok);
		bt_cancel.init(button_t::roundbox, "Cancel");
		bt_cancel.set_tooltip(translator::translate("Discard changes"));
		bt_cancel.add_listener(this);
		add_component(&bt_cancel);
	}
	end_table();

	set_resizemode(diagonal_resize);
	reset_min_windowsize();
}


consist_rule_editor_t::consist_rule_editor_t(player_t *player_, consist_order_t *order_, uint32 slot, uint32 alt, waytype_t wt) :
	consist_rule_editor_t()
{
	retarget(player_, order_, slot, alt, wt);
	set_windowsize(get_min_windowsize());
	resize(scr_size(0,0));
}


void consist_rule_editor_t::retarget(player_t *player_, consist_order_t *order_, uint32 slot, uint32 alt, waytype_t wt)
{
	player = player_;
	set_owner(player);
	order = order_;
	slot_index = slot;
	alt_index = alt;
	waytype = wt;
	// Edit a copy; OK writes it back, Cancel (or re-targeting) discards it.
	if (structured()) {
		edit_elem = order->access_order(slot_index).get_vehicle_description(alt_index);
		edit_catg = order->access_order(slot_index).get_catg_index();
		init_line_used();
		sanitise_lines();
	}
	build_catg_list();
	refresh();
	reset_min_windowsize();
	resize(scr_size(0,0));
}


void consist_rule_editor_t::rdwr(loadsave_t *file)
{
	// Window records of this window are only written at Extended 15 revision 5
	// or newer (see rdwr_all_win in simwin.cc), so the payload shape needs no
	// version gate of its own.
	scr_size size = get_windowsize();
	size.rdwr( file );

	uint8 player_nr = player ? player->get_player_nr() : 0;
	file->rdwr_byte( player_nr );

	file->rdwr_long( slot_index );
	file->rdwr_long( alt_index );
	uint8 wt = (uint8)waytype;
	file->rdwr_byte( wt );
	file->rdwr_byte( edit_catg );
	// The uncommitted working copy of the rule being edited.
	edit_elem.rdwr( file );
	// The explicit per-line "constrains" flags; the class line has none.
	for (uint8 l = 1; l < LINE_COUNT; l++) {
		file->rdwr_bool( line_used[l] );
	}

	if (file->is_loading()) {
		// The edited rule lives in the consist-order window's working copy of
		// the order; that window is saved before this one, so it is restored
		// first (see rdwr_all_win in simwin.cc).
		consist_order_frame_t *frame = dynamic_cast<consist_order_frame_t*>( win_get_magic( magic_consist_order ) );
		player = welt->get_player( player_nr );
		waytype = (waytype_t)wt;
		if (player  &&  frame) {
			order = &frame->get_edit_order();
		}
		if (player == NULL || order == NULL || !valid()) {
			dbg->error( "consist_rule_editor_t::rdwr", "Could not restore rule editor window (slot %d alternative %d)", slot_index, alt_index );
			player = NULL;
			order = NULL;
			destroy_win( this );
			return;
		}
		set_owner( player );
		build_catg_list();
		refresh();
		reset_min_windowsize();
		set_windowsize( size );
	}
}


// Slot and alternative still exist (content comes from the working copy).
bool consist_rule_editor_t::structured() const
{
	return order != nullptr
		&& slot_index < order->get_count()
		&& alt_index < order->access_order(slot_index).get_count();
}


bool consist_rule_editor_t::valid() const
{
	return structured()
		&& order->access_order(slot_index).get_vehicle_description(alt_index).specific_vehicle == nullptr;
}


void consist_rule_editor_t::get_line(uint8 line, uint32 &mn, uint32 &mx) const
{
	switch (line) {
		case line_class: mn = mx = edit_elem.must_carry_class; break;
		case line_catering: mn = edit_elem.min_catering; mx = edit_elem.max_catering; break;
		case line_range: mn = edit_elem.min_range; mx = edit_elem.max_range; break;
		case line_brake: mn = edit_elem.min_brake_force; mx = edit_elem.max_brake_force; break;
		case line_power: mn = edit_elem.min_power; mx = edit_elem.max_power; break;
		case line_effort: mn = edit_elem.min_tractive_effort; mx = edit_elem.max_tractive_effort; break;
		case line_speed: mn = edit_elem.min_topspeed; mx = edit_elem.max_topspeed; break;
		case line_weight: mn = edit_elem.min_weight; mx = edit_elem.max_weight; break;
		case line_axle: mn = edit_elem.min_axle_load; mx = edit_elem.max_axle_load; break;
		case line_capacity: mn = edit_elem.min_capacity; mx = edit_elem.max_capacity; break;
		case line_runcost: mn = edit_elem.min_running_cost; mx = edit_elem.max_running_cost; break;
		case line_fixcost: mn = edit_elem.min_fixed_cost; mx = edit_elem.max_fixed_cost; break;
		case line_fuel: mn = edit_elem.min_fuel_per_km; mx = edit_elem.max_fuel_per_km; break;
		case line_staff: mn = edit_elem.min_staff_hundredths; mx = edit_elem.max_staff_hundredths; break;
		default: mn = edit_elem.min_drivers; mx = edit_elem.max_drivers; break;
	}
}


void consist_rule_editor_t::set_line(uint8 line, uint32 mn, uint32 mx)
{
	const uint32 tmax = rule_line_defs[line].type_max;
	mn = umin32(mn, tmax);
	mx = umin32(mx, tmax);
	switch (line) {
		case line_class: edit_elem.must_carry_class = (uint8)mn; break;
		case line_catering: edit_elem.min_catering = (uint8)mn; edit_elem.max_catering = (uint8)mx; break;
		case line_range: edit_elem.min_range = mn; edit_elem.max_range = mx; break;
		case line_brake: edit_elem.min_brake_force = (uint16)mn; edit_elem.max_brake_force = (uint16)mx; break;
		case line_power: edit_elem.min_power = mn; edit_elem.max_power = mx; break;
		case line_effort: edit_elem.min_tractive_effort = mn; edit_elem.max_tractive_effort = mx; break;
		case line_speed: edit_elem.min_topspeed = mn; edit_elem.max_topspeed = mx; break;
		case line_weight: edit_elem.min_weight = mn; edit_elem.max_weight = mx; break;
		case line_axle: edit_elem.min_axle_load = mn; edit_elem.max_axle_load = mx; break;
		case line_capacity: edit_elem.min_capacity = (uint16)mn; edit_elem.max_capacity = (uint16)mx; break;
		case line_runcost: edit_elem.min_running_cost = mn; edit_elem.max_running_cost = mx; break;
		case line_fixcost: edit_elem.min_fixed_cost = mn; edit_elem.max_fixed_cost = mx; break;
		case line_fuel: edit_elem.min_fuel_per_km = mn; edit_elem.max_fuel_per_km = mx; break;
		case line_staff: edit_elem.min_staff_hundredths = mn; edit_elem.max_staff_hundredths = mx; break;
		default: edit_elem.min_drivers = mn; edit_elem.max_drivers = mx; break;
	}
}


// Seed the explicit per-line flags from the stored bounds on first display, so
// an existing constrained rule shows as ticked. Class is a dropdown, not a row.
// Seed the explicit per-line flags from the stored bounds on first display.
// Only a range that differs from the unconstrained 0..type-max counts as
// used: in particular a stored 0..0 (written by earlier builds) is unused,
// not a "match exactly zero" constraint.
void consist_rule_editor_t::init_line_used()
{
	for (uint8 l = 1; l < LINE_COUNT; l++) {
		uint32 mn = 0, mx = 0;
		get_line(l, mn, mx);
		line_used[l] = !(mn == 0 && mx == rule_line_defs[l].type_max)
			&& !(mn == 0 && mx == 0);
	}
}


// Repair a stored rule whose bounds are unusable: either the range excludes the
// entire pool, or it is degenerate (empty, or exactly 0..0 — the value written
// by an earlier build before pool-derived defaults existed). Widening to the
// attainable pool span means opening the editor never presents a rule that is
// red on arrival or full of meaningless zeros.
void consist_rule_editor_t::sanitise_lines()
{
	vector_tpl<const vehicle_desc_t*> pool;
	collect_pool(pool);
	if (pool.empty()) {
		return;
	}
	for (uint8 l = 1; l < LINE_COUNT; l++) {
		if (!line_used[l]) {
			continue;
		}
		uint32 mn = 0, mx = 0;
		get_line(l, mn, mx);
		const bool degenerate = (mn > mx) || (mn == 0 && mx == 0);
		if (!degenerate && rule_line_matchable(l)) {
			continue;
		}
		uint32 pmn = 0, pmx = 0;
		if (pool_attr_bounds(l, pmn, pmx) && (pmx > 0 || pmn > 0)) {
			set_line(l, pmn, pmx);
		}
		else {
			set_line(l, rule_line_defs[l].default_min, rule_line_defs[l].default_max);
		}
	}
}


// One checkbox row per constrainable line. An unticked line shows the range
// that would apply (0 to the attainable maximum) greyed out, so the inputs are
// always meaningful and no sentinel is ever displayed; ticking installs the
// real pool span and enables them.
void consist_rule_editor_t::refresh_line(uint8 line)
{
	if (line == line_class) {
		return; // class uses the dropdown, handled in refresh()
	}
	const bool on = line_used[line];
	bt_use[line].pressed = on;
	uint32 mn = 0, mx = 0;
	get_line(line, mn, mx);
	const uint32 cap_u = umax32((uint32)1, line_edit_max[line]);
	const sint32 cap = (sint32)umin32(cap_u, (uint32)SINT32_MAX_VALUE);
	num_min[line].set_limits(0, cap);
	num_max[line].set_limits(0, cap);
	if (on) {
		num_min[line].set_value((sint32)umin32(mn, (uint32)cap));
		num_max[line].set_value((sint32)umin32(mx, (uint32)cap));
	}
	else {
		num_min[line].set_value(0);
		num_max[line].set_value(cap);
	}
	// enable()/disable() reapply the text colour, so disable first, then clear
	// any red left by validate() (disabled lines stay greyed either way).
	num_min[line].enable(on);
	num_max[line].enable(on);
	num_min[line].set_color(SYSCOL_EDIT_TEXT);
	num_max[line].set_color(SYSCOL_EDIT_TEXT);
}


// The goods category is a property of the whole slot: every specific vehicle
// in it must share it (consist_order_element_t::set_catg_index refuses changes
// that contradict them), so with specific vehicles present offer only their
// category alongside the wildcard.
void consist_rule_editor_t::build_catg_list()
{
	bool have_specific = false;
	uint8 established = goods_manager_t::INDEX_NONE;
	if (structured()) {
		const consist_order_element_t &slot = order->get_order(slot_index);
		for (uint32 i = 0; i < slot.get_count(); i++) {
			const vehicle_desc_t *v = slot.get_vehicle_description(i).specific_vehicle;
			if (v) {
				established = v->get_freight_type()->get_catg_index();
				have_specific = true;
				break;
			}
		}
	}

	catg_selector.clear_elements();
	catg_values.clear();
	catg_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Any"), SYSCOL_TEXT);
	catg_values.append(consist_order_element_t::any_catg_index);
	if (!have_specific  ||  established == goods_manager_t::INDEX_NONE) {
		catg_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("none"), SYSCOL_TEXT);
		catg_values.append(goods_manager_t::INDEX_NONE);
	}
	for (uint8 i = 0; i < goods_manager_t::get_max_catg_index(); i++) {
		if (i == goods_manager_t::INDEX_NONE  ||  (have_specific  &&  i != established)) {
			continue;
		}
		const goods_desc_t* info = goods_manager_t::get_info_catg_index(i);
		catg_selector.new_component<gui_scrolled_list_t::img_label_scrollitem_t>(translator::translate(info->get_catg_name()), SYSCOL_TEXT, info->get_catg_symbol());
		catg_values.append(i);
	}
}


void consist_rule_editor_t::refresh()
{
	if (!structured()) {
		return;
	}
	engine_selector.set_selection(edit_elem.engine_type >= 10 ? 0 : edit_elem.engine_type + 1);

	sint32 sel = 0;
	for (uint32 i = 0; i < catg_values.get_count(); i++) {
		if (catg_values[i] == edit_catg) {
			sel = i;
			break;
		}
	}
	catg_selector.set_selection(sel);

	bt_empty.pressed = edit_elem.empty;

	rebuild_class_list();

	// Repair unusable stored bounds before anything is displayed or measured.
	sanitise_lines();

	// Vehicles the rule can draw on (fleet + buyable new), and the per-line
	// spans over that pool.
	vector_tpl<const vehicle_desc_t*> pool;
	collect_pool(pool);
	lb_pool.buf().clear();
	if (pool.empty()) {
		lb_pool.buf().append(translator::translate("No vehicles of this way type and category are available."));
	}
	else {
		lb_pool.buf().printf("%s: %u", translator::translate("Available vehicles"), pool.get_count());
	}
	lb_pool.update();

	for (uint8 l = 1; l < LINE_COUNT; l++) {
		uint32 pmn = 0, pmx = 0;
		line_edit_max[l] = pool_attr_bounds(l, pmn, pmx) && pmx > 0
			? pmx
			: rule_line_defs[l].edit_max;
	}

	for (uint8 l = 1; l < LINE_COUNT; l++) {
		refresh_line(l);
	}
	validate();
}


// Class options follow the slot category. Passengers/mail use the canonical
// pakset class names (p_class[]/m_class[], e.g. "Low", "Medium"); the pakset
// decides how many there are, so nothing here assumes five. Class 0 is the
// lowest class and, as a minimum, means "unrestricted" (the matcher treats
// must_carry_class 0 as no constraint), so it is offered as that instead.
// The Any wildcard uses the passenger classes, as those are the canonical ones;
// a specific non-passenger/mail goods category has no meaningful class.
uint8 consist_rule_editor_t::class_name_catg() const
{
	if (edit_catg == goods_manager_t::INDEX_PAS || edit_catg == goods_manager_t::INDEX_MAIL) {
		return edit_catg;
	}
	if (edit_catg == consist_order_element_t::any_catg_index) {
		return goods_manager_t::INDEX_PAS;
	}
	return 255; // no class
}


uint8 consist_rule_editor_t::class_option_count() const
{
	const uint8 catg = class_name_catg();
	if (catg != 255) {
		return goods_manager_t::get_classes_catg_index(catg);
	}
	// Unclassified category: allow up to the largest class count any pool
	// vehicle declares (its class constraint simply never matches).
	uint8 m = 0;
	vector_tpl<const vehicle_desc_t*> pool;
	collect_pool(pool);
	for (auto const desc : pool) {
		m = max(m, desc->get_number_of_classes());
	}
	return m;
}


void consist_rule_editor_t::rebuild_class_list()
{
	class_selector.clear_elements();
	clear_ptr_vector(class_numeric_labels);
	const uint8 catg = class_name_catg();
	class_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Unrestricted"), SYSCOL_TEXT);
	const uint8 count = class_option_count();
	// Selection N means class N (0 = unrestricted), so options run 1..count-1.
	for (uint8 i = 1; i < count; i++) {
		const char *name = rule_class_name(catg, i);
		if (name && name[0]) {
			class_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(name), SYSCOL_TEXT);
		}
		else {
			cbuffer_t *entry = new cbuffer_t();
			entry->printf("Class %u+", i);
			class_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>((const char *)*entry, SYSCOL_TEXT);
			// The combo stores the pointer, so the text must outlive it.
			class_numeric_labels.append(entry);
		}
	}
	class_selector.set_selection(min(edit_elem.must_carry_class, count ? count - 1 : 0));
}


// Pool membership for validation: this waytype, introduced (not in the future);
// retired vehicles count as "in the past". Without a timeline, everything counts.
// Way type and category must match the rule's slot. The Any wildcard accepts
// any category.
static bool pool_desc_matches(const vehicle_desc_t *desc, waytype_t waytype, uint8 catg)
{
	if (waytype == invalid_wt || desc->get_waytype() != waytype) {
		return false;
	}
	if (catg != consist_order_element_t::any_catg_index
		&& desc->get_freight_type()->get_catg_index() != catg) {
		return false;
	}
	return true;
}


// Buyable new: with the timeline on, only vehicles already introduced count.
static bool pool_desc_buyable(const vehicle_desc_t *desc, waytype_t waytype, uint8 catg)
{
	return pool_desc_matches(desc, waytype, catg)
		&& (!world()->get_settings().get_use_timeline()
			|| desc->get_intro_year_month() <= world()->get_current_month());
}


// The vehicles an order or rule may draw on: the player's own fleet (convoys
// and depots), anything currently buyable new, and vehicle types currently
// offered second-hand by another player. Deduplicated by descriptor.
static void collect_vehicle_pool(player_t *player, waytype_t waytype, uint8 catg, vector_tpl<const vehicle_desc_t*> &out)
{
	out.clear();
	if (waytype == invalid_wt) {
		return;
	}
	for (auto const desc : vehicle_builder_t::get_info(waytype)) {
		if (pool_desc_buyable(desc, waytype, catg) && !out.is_contained(desc)) {
			out.append(desc);
		}
	}
	if (world()->get_second_hand_market() != NULL) {
		for (second_hand_listing_t *const listing : world()->get_second_hand_market()->get_listings()) {
			if (listing->vehicle == NULL
				|| (player != NULL && listing->seller_nr == player->get_player_nr())) {
				continue;
			}
			const vehicle_desc_t *desc = listing->vehicle->get_desc();
			if (desc != NULL && pool_desc_matches(desc, waytype, catg) && !out.is_contained(desc)) {
				out.append(desc);
			}
		}
	}
	if (player != nullptr) {
		for (auto const cnv : world()->convoys()) {
			if (!cnv.is_bound() || cnv->get_owner() != player) {
				continue;
			}
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++) {
				const vehicle_desc_t *desc = cnv->get_vehicle(i)->get_desc();
				if (desc && pool_desc_matches(desc, waytype, catg) && !out.is_contained(desc)) {
					out.append(desc);
				}
			}
		}
		for (auto const dep : depot_t::get_depot_list()) {
			if (dep->get_owner() != player) {
				continue;
			}
			for (auto const veh : dep->get_vehicle_list()) {
				const vehicle_desc_t *desc = veh->get_desc();
				if (desc && pool_desc_matches(desc, waytype, catg) && !out.is_contained(desc)) {
					out.append(desc);
				}
			}
		}
	}
}


// The rule editor's pool: the same set, narrowed to the slot's category.
void consist_rule_editor_t::collect_pool(vector_tpl<const vehicle_desc_t*> &out) const
{
	collect_vehicle_pool(player, waytype, edit_catg, out);
}


// Span of one attribute across all pool vehicles (introduce-able now or in
// the past, not retired, of this way type and category). Used for tick
// defaults and input maxima so every displayed bound is attainable.
bool consist_rule_editor_t::pool_attr_bounds(uint8 line, uint32 &mn, uint32 &mx) const
{
	vector_tpl<const vehicle_desc_t*> pool;
	collect_pool(pool);
	if (pool.empty()) {
		return false;
	}
	mn = UINT32_MAX_VALUE;
	mx = 0;
	for (auto const desc : pool) {
		uint32 v = 0;
		switch (line) {
			case line_catering: v = desc->get_catering_level(); break;
			case line_range:    v = desc->get_range(); break;
			case line_brake:    v = desc->get_brake_force(); break;
			case line_power:    v = desc->get_power(); break;
			case line_effort:   v = desc->get_tractive_effort(); break;
			case line_speed:    v = desc->get_topspeed(); break;
			case line_weight:   v = desc->get_weight(); break;
			case line_axle:     v = desc->get_axle_load(); break;
			case line_capacity: v = (uint32)desc->get_total_capacity(); break;
			case line_runcost:  v = desc->get_running_cost(); break;
			case line_fixcost:
			{
				// The consist-order rule stores these bounds as 32-bit values
				// in the savegame and the network format, so clamp a wider
				// descriptor cost instead of truncating it.
				const sint64 fixed_cost = desc->get_fixed_cost();
				v = fixed_cost > (sint64)UINT32_MAX_VALUE ? UINT32_MAX_VALUE : (uint32)fixed_cost;
				break;
			}
			case line_fuel:
			{
				// vehicle_t::desc_matches_rule compares the fuel bound with
				// every mode of the vehicle, so the pooled span covers every
				// mode rather than the vehicle's first mode.
				for (uint8 mode = 0; mode < desc->get_traction_mode_count(); mode++)
				{
					const uint32 mode_fuel = desc->get_reference_fuel_per_km(mode);
					if (mode_fuel < mn) mn = mode_fuel;
					if (mode_fuel > mx) mx = mode_fuel;
				}
				continue;
			}
			case line_staff:    v = desc->get_total_staff_hundredths(); break;
			case line_drivers:  v = desc->get_total_drivers(); break;
			default: return false;
		}
		if (v < mn) mn = v;
		if (v > mx) mx = v;
	}
	return true;
}


// Shared probe builder for one checked line: the working copy with every
// other line relaxed to unconstrained, keeping engine/category/class context.
void consist_rule_editor_t::build_line_probe(uint8 line, vehicle_description_element &probe) const
{
	probe = edit_elem;
	for (uint8 l = 0; l < LINE_COUNT; l++) {
		if (l != line) {
			// Relax every line other than the one under test.
			switch (l) {
				case line_class: probe.must_carry_class = 0; break;
				case line_catering: probe.min_catering = 0; probe.max_catering = 255; break;
				case line_range: probe.min_range = 0; probe.max_range = UINT32_MAX_VALUE; break;
				case line_brake: probe.min_brake_force = 0; probe.max_brake_force = 65535; break;
				case line_power: probe.min_power = 0; probe.max_power = UINT32_MAX_VALUE; break;
				case line_effort: probe.min_tractive_effort = 0; probe.max_tractive_effort = UINT32_MAX_VALUE; break;
				case line_speed: probe.min_topspeed = 0; probe.max_topspeed = UINT32_MAX_VALUE; break;
				case line_weight: probe.min_weight = 0; probe.max_weight = UINT32_MAX_VALUE; break;
				case line_axle: probe.min_axle_load = 0; probe.max_axle_load = UINT32_MAX_VALUE; break;
				case line_capacity: probe.min_capacity = 0; probe.max_capacity = 65535; break;
				case line_runcost: probe.min_running_cost = 0; probe.max_running_cost = UINT32_MAX_VALUE; break;
				case line_fixcost: probe.min_fixed_cost = 0; probe.max_fixed_cost = UINT32_MAX_VALUE; break;
				case line_fuel: probe.min_fuel_per_km = 0; probe.max_fuel_per_km = UINT32_MAX_VALUE; break;
				case line_staff: probe.min_staff_hundredths = 0; probe.max_staff_hundredths = UINT32_MAX_VALUE; break;
				default: probe.min_drivers = 0; probe.max_drivers = UINT32_MAX_VALUE; break;
			}
		}
	}
}


// Number of pool vehicles satisfying one checked line (same probe as
// rule_line_matchable, but counting instead of stopping at the first).
uint32 consist_rule_editor_t::count_line_matches(uint8 line) const
{
	if (edit_elem.empty || waytype == invalid_wt) {
		return 0;
	}
	vehicle_description_element probe;
	build_line_probe(line, probe);
	vector_tpl<const vehicle_desc_t*> pool;
	collect_pool(pool);
	uint32 matches = 0;
	for (auto const desc : pool) {
		if (!vehicle_t::desc_matches_rule(desc, edit_catg, probe)) {
			continue;
		}
		if (probe.must_carry_class && probe.must_carry_class >= desc->get_number_of_classes()) {
			continue;
		}
		matches++;
	}
	return matches;
}


// Whether some pool vehicle can satisfy one checked line of the working copy,
// keeping the other lines and the engine/category context. An empty rule
// alternative matches trivially at runtime, so it is always satisfiable.
bool consist_rule_editor_t::rule_line_matchable(uint8 line) const
{
	if (edit_elem.empty) {
		return true;
	}
	if (waytype == invalid_wt) {
		return true; // no pool to check against: do not block the player
	}
	return count_line_matches(line) > 0;
}


void consist_rule_editor_t::validate()
{
	if (!structured()) {
		return;
	}
	vector_tpl<const vehicle_desc_t*> pool;
	collect_pool(pool);
	if (pool.empty()) {
		// No vehicles to test against: nothing can be judged attainable, so do
		// not red every line. OK is blocked with the real reason instead.
		for (uint8 l = 1; l < LINE_COUNT; l++) {
			if (line_used[l]) {
				num_min[l].set_color(SYSCOL_EDIT_TEXT);
				num_max[l].set_color(SYSCOL_EDIT_TEXT);
			}
		}
		bt_ok.disable();
		bt_ok.set_tooltip(translator::translate("No vehicles of this way type and category are available."));
		return;
	}
	bool all_ok = true;
	bool first = true;
	reason_buf.clear();
	for (uint8 l = 0; l < LINE_COUNT; l++) {
		const bool active = l == line_class ? edit_elem.must_carry_class != 0 : line_used[l];
		const bool ok = !active || rule_line_matchable(l);
		if (l != line_class && line_used[l]) {
			// gui_numberinput_t::set_value() repaints itself on every change
			// (and greys when disabled), so the red marking is re-applied last.
			num_min[l].set_color(ok ? SYSCOL_EDIT_TEXT : color_idx_to_rgb(COL_RED));
			num_max[l].set_color(ok ? SYSCOL_EDIT_TEXT : color_idx_to_rgb(COL_RED));
			bt_use[l].set_tooltip(ok
				? rule_line_tooltip(l)
				: translator::translate("No available vehicle can meet these limits"));
		}
		if (!ok) {
			all_ok = false;
			if (!first) {
				reason_buf.append(", ");
			}
			first = false;
			reason_buf.append(translator::translate(rule_line_defs[l].name));
		}
	}
	bt_ok.enable(all_ok);
	if (all_ok) {
		bt_ok.set_tooltip(translator::translate("Apply these rules"));
	}
	else {
		cbuffer_t full;
		full.printf("%s %s", translator::translate("Cannot apply: no matching vehicle for:"), (const char *)reason_buf);
		reason_buf.clear();
		reason_buf.append(full);
		bt_ok.set_tooltip(reason_buf);
	}
}


void consist_rule_editor_t::draw(scr_coord pos, scr_size size)
{
	if (!valid()) {
		destroy_win(this);
		return;
	}
	gui_frame_t::draw(pos, size);
}


bool consist_rule_editor_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	if (!structured()) {
		return false;
	}
	if (comp == &engine_selector) {
		const sint32 sel = engine_selector.get_selection();
		edit_elem.engine_type = sel <= 0 ? vehicle_desc_t::MAX_TRACTION_TYPE : (uint8)(sel - 1);
		validate();
	}
	else if (comp == &catg_selector) {
		const sint32 sel = catg_selector.get_selection();
		if (sel >= 0 && (uint32)sel < catg_values.get_count()) {
			edit_catg = catg_values[sel];
		}
		refresh();
	}
	else if (comp == &class_selector) {
		const sint32 sel = class_selector.get_selection();
		edit_elem.must_carry_class = sel <= 0 ? 0 : (uint8)sel;
		validate();
	}
	else if (comp == &bt_empty) {
		// square_automatic has already flipped pressed; store it.
		edit_elem.set_empty(bt_empty.pressed);
		validate();
	}
	else if (comp == &bt_ok) {
		if (!valid()) {
			return false;
		}
		order->access_order(slot_index).access_vehicle_description(alt_index) = edit_elem;
		order->access_order(slot_index).set_catg_index(edit_catg);
		order->touch();
		destroy_win(this);
	}
	else if (comp == &bt_cancel) {
		destroy_win(this);
	}
	else {
		for (uint8 l = 1; l < LINE_COUNT; l++) {
			if (comp == &bt_use[l]) {
				// square_automatic has already flipped pressed.
				line_used[l] = bt_use[l].pressed;
				if (line_used[l]) {
					// Default to the real span of this attribute across available
					// vehicles of this way type (the minimum and maximum attainable
					// values), not the hard-coded type ceilings. A degenerate scan
					// result (no vehicle, or all vehicles equal to the attribute's
					// zero default) falls back to a sane finite range, so a ticked
					// line never narrows itself to "0..0" and validates.
					uint32 pmn = 0, pmx = 0;
					if (pool_attr_bounds(l, pmn, pmx) && (pmx > 0 || pmn > 0)) {
						set_line(l, pmn, pmx);
					}
					else {
						set_line(l, rule_line_defs[l].default_min, rule_line_defs[l].default_max);
					}
				}
				else {
					set_line(l, 0, rule_line_defs[l].type_max);
				}
				refresh_line(l);
				validate();
				// Toggling hides/shows the number inputs in this row: the window
				// must be re-laid-out or the row overlaps.
				reset_min_windowsize();
				set_windowsize(get_min_windowsize());
				resize(scr_size(0,0));
				return false;
			}
			if (comp == &num_min[l] || comp == &num_max[l]) {
				uint32 mn = 0, mx = 0;
				get_line(l, mn, mx);
				mn = (uint32)max(num_min[l].get_value(), 0);
				mx = (uint32)max(num_max[l].get_value(), 0);
				// Keep the stored range inside the pool span so it is attainable.
				if (mn > line_edit_max[l]) mn = line_edit_max[l];
				if (mx > line_edit_max[l]) mx = line_edit_max[l];
				set_line(l, mn, mx);
				refresh_line(l);
				validate();
				reset_min_windowsize();
				set_windowsize(get_min_windowsize());
				resize(scr_size(0,0));
				return false;
			}
		}
		return false;
	}
	return false;
}

void cont_order_overview_t::init_table()
{
	selection_dirty = false;
	remove_all();
	old_count = order->get_count();
	old_mod_count = order->get_mod_count();
	set_table_layout(2,0);
	set_alignment(ALIGN_TOP);
	set_margin(scr_size(D_MARGIN_LEFT, 0), scr_size(D_MARGIN_RIGHT, D_SCROLLBAR_HEIGHT));
	if (!old_count) {
		// order is empty
		buf.clear();
		buf.append(translator::translate("Select the vehicles that you want to make up this consist at this stop\nand onwards on this schedule."));
		new_component<gui_textarea_t>(&buf);
	}
	else{
		const uint16 sel= abs(selected_index)-1;
		const bool is_append_mode = (selected_index>0);
		add_table(old_count+is_append_mode, 1);
		{
			for (uint8 col = 0; col < old_count; col++) {
				if (is_append_mode && (col == sel)) {
					gui_colored_label_t *lb = new_component<gui_colored_label_t>(SYSCOL_TD_BACKGROUND_HIGHLIGHT);
					lb->set_padding(scr_size(3,3));
					lb->buf().append("+");
					lb->update();
				}
				gui_aligned_container_t *tbl_orders = add_table(1, 3);
				tbl_orders->set_alignment(ALIGN_TOP | ALIGN_CENTER_H);
				tbl_orders->set_spacing(scr_size(0,0));
				new_component<gui_consist_order_shifter_t>(order, col, frame);
				new_component<gui_margin_t>(0,D_V_SPACE);
				new_component<gui_consist_order_element_t>(order, col, way_type, frame->is_slot_selected(col), frame);
				end_table();
			}
		}
		end_table();
		new_component<gui_fill_t>();
	}
	set_size(get_min_size());
}

gui_consist_order_element_t::gui_consist_order_element_t(consist_order_t *order, uint32 index, waytype_t wt, bool sel, consist_order_frame_t *frame_)
{
	selected = sel;
	frame = frame_;
	slot_index = index;
	set_table_layout(1,2);
	set_alignment(ALIGN_TOP | ALIGN_CENTER_H);
	set_spacing(scr_size(0,0));
	set_margin(scr_size(D_H_SPACE,0), scr_size(0,0));
	set_table_frame(true);

	gui_colored_label_t *th = new_component<gui_colored_label_t>(selected ? SYSCOL_TH_TEXT_SELECTED : SYSCOL_TH_TEXT_TOP, gui_label_t::centered, selected ? SYSCOL_TH_BACKGROUND_SELECTED : SYSCOL_TH_BACKGROUND_TOP);
	th->buf().printf(" %u ", index+1);
	th->set_underline(selected);
	th->set_padding(scr_size(0,3));
	th->update();

	new_component<gui_vehicle_description_element_t>(order, index, wt, frame);
	set_size(get_min_size());
}

bool gui_consist_order_element_t::infowin_event(const event_t *ev)
{
	// Let the controls inside the card handle their own clicks (the checkboxes,
	// the vehicle images and the rule buttons), and treat a click on the card
	// background as a selection of this position for the operation bar.
	if (gui_aligned_container_t::infowin_event(ev)) {
		return true;
	}
	if (frame && ev->ev_class == EVENT_CLICK && !IS_RIGHTCLICK(ev)) {
		frame->select_operation_slot(slot_index, (uint8)((IS_SHIFT_PRESSED(ev) ? SIM_MOD_SHIFT : 0) | (IS_CONTROL_PRESSED(ev) ? SIM_MOD_CTRL : 0)));
		return true;
	}
	return false;
}

void gui_consist_order_element_t::draw(scr_coord offset)
{
	if (selected) {
		// draw background
		display_fillbox_wh_clip_rgb(pos.x + offset.x, pos.y + offset.y, size.w, size.h, SYSCOL_TD_BACKGROUND_HIGHLIGHT, false);
	}
	gui_aligned_container_t::draw(offset);
}


sint32 gui_arriving_formation_t::position_at(scr_coord_val x) const
{
	// The cell grid of gui_convoy_formation_t::draw_formation.
	const scr_coord_val grid_width = D_BUTTON_WIDTH / 3;
	const scr_coord_val cell_x = x - D_MARGIN_LEFT;
	if (!cnv.is_bound() || cell_x < 0) {
		return -1;
	}
	const uint32 index = (uint32)(cell_x / grid_width);
	return index < cnv->get_vehicle_count() ? (sint32)index : -1;
}


bool gui_arriving_formation_t::infowin_event(const event_t *ev)
{
	// Act on release, not press: the enclosing scroll pane starts a content
	// drag from an unswallowed press, so pressing and dragging still scrolls
	// a long formation and only a release without a drag selects. click_pos
	// is the press position, which is the cell the click started in.
	if (IS_LEFTRELEASE(ev) && ev->click_pos.y >= 0 && ev->click_pos.y < size.h) {
		const sint32 index = position_at(ev->click_pos.x);
		if (index >= 0) {
			call_listeners(value_t(index));
			return true;
		}
	}
	return false;
}


void gui_arriving_formation_t::draw(scr_coord offset)
{
	gui_convoy_formation_t::draw(offset);
	if (!cnv.is_bound()) {
		return;
	}
	// offset already contains this component's position (gui_container_t::draw
	// passes pos + offset down), so subtract only offset.
	const scr_coord local = get_mouse_pos() - offset;
	if (local.y < 0 || local.y >= size.h) {
		return;
	}
	const sint32 index = position_at(local.x);
	if (index < 0) {
		return;
	}
	tooltip_buf.clear();
	tooltip_buf.printf("%u: %s", (uint32)(index + 1), translator::translate(cnv->get_vehicle(index)->get_desc()->get_name()));
	win_set_tooltip(get_mouse_pos() + TOOLTIP_MOUSE_OFFSET, tooltip_buf.get_str(), this);
}

void cont_order_overview_t::draw(scr_coord offset)
{
	if (order) {
		if (order->get_count() != old_count || order->get_mod_count() != old_mod_count || selection_dirty) {
			init_table();
		}
		gui_aligned_container_t::draw(offset);
	}
}


consist_order_frame_t::consist_order_frame_t(player_t* player, schedule_gui_t *owner, uint16 entry_id)
	: gui_frame_t(translator::translate("consist_order")),
	halt_number(255),
	cont_order_overview(&order, owner && owner->get_edit_schedule() ? owner->get_edit_schedule()->get_waytype() : invalid_wt, this),
	arriving_formation(convoihandle_t()),
	scrollx_arriving(&arriving_formation, true, false),
	scl_vehicles(gui_scrolled_list_t::listskin, vehicle_scrollitem_t::compare),
	scl_convoys(gui_scrolled_list_t::listskin, consist_scrollitem_t::compare),
	// Vertical scroll keeps expanded cards reachable when the window minimum
	// is clamped to the screen and the pane cannot grow to fit them.
	scroll_order(&cont_order, true, true),
	scrollx_departure(&cont_departure_preview, true, false),
	img_convoy(convoihandle_t()),
	formation(convoihandle_t(), false),
	scrollx_formation(&formation, true, false),
	scroll_loose_stock(&cont_loose_stock, false, true)
{
	if (player && owner) {
		this->player = player;
		set_owner(player);
		init(owner, entry_id);
		init_table();
	}
}


consist_order_frame_t::~consist_order_frame_t()
{
	for (auto tip : departure_tooltips) {
		delete tip;
	}
	for (auto text : loose_stock_texts) {
		delete text;
	}
}


void consist_order_frame_t::save_order()
{
	if (player && schedule) {
		schedule->orders.remove(unique_entry_id);
		if (order.get_count()) {
			schedule->orders.put(unique_entry_id, order);
		}
		schedule->parse_orders();
		// The owning schedule window's "(*)" marker is set in
		// schedule_gui_t::update_selection(), which is not otherwise called when
		// this window closes. Refresh it so the marker reflects the order that
		// was just written into the working copy.
		if (owner) {
			owner->refresh_consist_order_state();
		}
	}
}


// Choose the consist whose current formation the editor fills and shows in
// the arriving strip. A consist-bound schedule always uses its own consist; a
// line-bound schedule uses the consist chosen in the selector beside the
// strip label, defaulting to the line's first consist. draw() calls this
// every frame; only a change of the line's consists rebuilds the selector.
void consist_order_frame_t::update_representative()
{
	const bool consist_bound = owner && owner->get_cnv().is_bound();
	const linehandle_t line = owner ? owner->get_line() : linehandle_t();
	const bool line_bound = !consist_bound && line.is_bound();

	uint32 signature = 1u;
	if (consist_bound) {
		signature = signature * 33u + owner->get_cnv().get_id();
	}
	else if (line_bound) {
		signature = signature * 33u + line.get_id();
		for (uint32 i = 0; i < line->count_convoys(); i++) {
			signature = signature * 33u + line->get_convoy(i).get_id();
		}
	}
	if (signature != representative_signature) {
		representative_signature = signature;
		const convoihandle_t keep = representative_convoy;
		int keep_index = -1;
		representative_selector.clear_elements();
		if (line_bound) {
			for (uint32 i = 0; i < line->count_convoys(); i++) {
				const convoihandle_t cnv = line->get_convoy(i);
				representative_selector.new_component<representative_scrollitem_t>(cnv);
				if (cnv == keep) {
					keep_index = (int)i;
				}
			}
		}
		if (representative_selector.count_elements() > 0) {
			representative_selector.set_selection(max(keep_index, 0));
		}
		representative_selector.set_visible(line_bound && representative_selector.count_elements() > 0);
	}

	representative_convoy = convoihandle_t();
	if (consist_bound) {
		representative_convoy = owner->get_cnv();
	}
	else if (line_bound && representative_selector.count_elements() > 0) {
		const representative_scrollitem_t *item = dynamic_cast<const representative_scrollitem_t*>(representative_selector.get_element(representative_selector.get_selection()));
		if (item) {
			representative_convoy = item->get_convoy();
		}
	}
	arriving_formation.set_cnv(representative_convoy);

	lb_representative.buf().clear();
	representative_tooltip.clear();
	representative_tooltip.append(translator::translate("Click a vehicle in the arriving formation to select its position in the order. When the order is empty, this first copies the whole formation into the order."));
	if (representative_convoy.is_bound()) {
		lb_representative.buf().printf("%s: %s", translator::translate("Arriving formation"), representative_convoy->get_name());
		if (line_bound) {
			lb_representative.buf().append(translator::translate(" (representative)"));
			representative_tooltip.append("\n");
			representative_tooltip.append(translator::translate("The formation shown is this consist's formation now. Orders at earlier stops may change the formation that arrives at this stop."));
		}
	}
	else {
		lb_representative.buf().append(translator::translate("Arriving formation: no consist assigned"));
	}
	lb_representative.set_tooltip(representative_tooltip.get_str());
	lb_representative.update();
	bt_fill_from_representative.enable(representative_convoy.is_bound());
}


void consist_order_frame_t::update_operation_bar()
{
	// Drop positions that no longer exist (order shrank); the primary is
	// always the first selected position.
	for (uint32 i = selected_slots.get_count(); i-- > 0;) {
		if (selected_slots[i] >= order.get_count()) {
			selected_slots.remove_at(i);
		}
	}
	while (expanded_slots.get_count() > order.get_count()) {
		expanded_slots.remove_at(expanded_slots.get_count() - 1);
	}
	selected_operation_slot = selected_slots.empty() ? -1 : (sint16)selected_slots[0];
	const bool has_selection = !selected_slots.empty();
	bt_replace_operation.enable(has_selection);
	bt_detach_operation.enable(has_selection);
	bool all_replace = has_selection;
	for (uint32 i = 0; i < selected_slots.get_count(); i++) {
		if (!order.get_order(selected_slots[i]).is_replace()) {
			all_replace = false;
			break;
		}
	}
	bt_replace_operation.pressed = all_replace;
	bt_change_to_type.enable(has_selection && selected_vehicle != NULL);
	for (uint32 i = 0; i < loose_stock_change_buttons.get_count(); i++) {
		loose_stock_change_buttons[i]->enable(has_selection);
	}
	lb_selected_position.buf().clear();
	if (has_selection) {
		const uint32 first = selected_slots[0];
		const uint32 last = selected_slots[selected_slots.get_count() - 1];
		const bool contiguous = (last - first + 1) == selected_slots.get_count();
		if (selected_slots.get_count() == 1) {
			lb_selected_position.buf().printf(translator::translate("Position %u of %u."), first + 1, order.get_count());
		}
		else if (contiguous) {
			lb_selected_position.buf().printf(translator::translate("Positions %u-%u of %u."), first + 1, last + 1, order.get_count());
		}
		else {
			lb_selected_position.buf().printf(translator::translate("%u positions of %u."), selected_slots.get_count(), order.get_count());
		}
	}
	else {
		lb_selected_position.buf().append(translator::translate(representative_convoy.is_bound() ? "No position selected." : "No consist assigned."));
	}
	lb_selected_position.update();
}


void consist_order_frame_t::sync_picker_marker()
{
	const sint16 value = (sint16)numimp_append_target.get_value();
	cont_order_overview.set_picker_index(tabs.get_active_tab_index() == 2
		? (edit_action_selector.get_selection() == 0 ? value : (sint16)-value)
		: 0);
}


void consist_order_frame_t::set_primary_slot(sint16 i)
{
	selected_operation_slot = i;
	selection_anchor = i;
	selected_slots.clear();
	if (i >= 0) {
		selected_slots.append((uint32)i);
	}
}


bool consist_order_frame_t::is_slot_selected(uint32 i) const
{
	return selected_slots.is_contained(i);
}


bool consist_order_frame_t::is_compact_slot(uint32 i) const
{
	return compact_cards && !(i < expanded_slots.get_count() && expanded_slots[i]);
}


void consist_order_frame_t::set_slot_expanded(uint32 i, bool expanded)
{
	while (expanded_slots.get_count() <= i) {
		expanded_slots.append(false);
	}
	expanded_slots[i] = expanded;
	cont_order_overview.mark_selection_dirty();
}


void consist_order_frame_t::swap_expanded(uint32 a, uint32 b)
{
	if (a < expanded_slots.get_count() && b < expanded_slots.get_count()) {
		const bool t = expanded_slots[a];
		expanded_slots[a] = expanded_slots[b];
		expanded_slots[b] = t;
	}
}


void consist_order_frame_t::remove_expanded(uint32 i)
{
	if (i < expanded_slots.get_count()) {
		expanded_slots.remove_at(i);
	}
}


void consist_order_frame_t::selection_after_remove(uint32 i)
{
	for (uint32 s = selected_slots.get_count(); s-- > 0;) {
		if (selected_slots[s] == i) {
			selected_slots.remove_at(s);
		}
		else if (selected_slots[s] > i) {
			selected_slots[s]--;
		}
	}
	if (selection_anchor == (sint16)i) {
		selection_anchor = -1;
	}
	else if (selection_anchor > (sint16)i) {
		selection_anchor--;
	}
	selected_operation_slot = selected_slots.empty() ? -1 : (sint16)selected_slots[0];
	numimp_append_target.set_value(selected_operation_slot >= 0 ? selected_operation_slot + 1 : order.get_count() + 1);
	sync_picker_marker();
	cont_order_overview.mark_selection_dirty();
	update_operation_bar();
}


void consist_order_frame_t::selection_after_swap(uint32 a, uint32 b)
{
	if (a >= order.get_count() || b >= order.get_count()) {
		// The reorder did not happen (move_element ignores an out-of-range
		// target, e.g. moving the last position back).
		return;
	}
	const bool had_a = selected_slots.is_contained(a);
	const bool had_b = selected_slots.is_contained(b);
	if (had_a != had_b) {
		// Exactly one of the two positions is selected: move it to the other
		// index, keeping the set in position order. Both or neither selected
		// leaves the set unchanged.
		const uint32 from = had_a ? a : b;
		const uint32 to = had_a ? b : a;
		for (uint32 s = 0; s < selected_slots.get_count(); s++) {
			if (selected_slots[s] == from) {
				selected_slots.remove_at(s);
				break;
			}
		}
		uint32 pos = 0;
		while (pos < selected_slots.get_count() && selected_slots[pos] < to) {
			pos++;
		}
		selected_slots.insert_at(pos, to);
	}
	if (selection_anchor == (sint16)a) {
		selection_anchor = (sint16)b;
	}
	else if (selection_anchor == (sint16)b) {
		selection_anchor = (sint16)a;
	}
	selected_operation_slot = selected_slots.empty() ? -1 : (sint16)selected_slots[0];
	numimp_append_target.set_value(selected_operation_slot >= 0 ? selected_operation_slot + 1 : order.get_count() + 1);
	sync_picker_marker();
	cont_order_overview.mark_selection_dirty();
	update_operation_bar();
}


void consist_order_frame_t::select_operation_slot(uint32 index, uint8 key_mod)
{
	if (index >= order.get_count()) {
		return;
	}
	if ((key_mod & SIM_MOD_SHIFT) && selection_anchor >= 0 && (uint32)selection_anchor < order.get_count()) {
		// Shift-click: the contiguous range from the anchor to this position.
		const uint32 a = min((uint32)selection_anchor, index);
		const uint32 b = max((uint32)selection_anchor, index);
		selected_slots.clear();
		for (uint32 i = a; i <= b; i++) {
			selected_slots.append(i);
		}
	}
	else if (key_mod & SIM_MOD_CTRL) {
		// Ctrl-click: toggle this position in the set.
		if (selected_slots.is_contained(index)) {
			for (uint32 i = 0; i < selected_slots.get_count(); i++) {
				if (selected_slots[i] == index) {
					selected_slots.remove_at(i);
					break;
				}
			}
		}
		else {
			uint32 pos = 0;
			while (pos < selected_slots.get_count() && selected_slots[pos] < index) {
				pos++;
			}
			selected_slots.insert_at(pos, index);
		}
		selection_anchor = (sint16)index;
	}
	else {
		selected_slots.clear();
		selected_slots.append(index);
		selection_anchor = (sint16)index;
	}
	selected_operation_slot = selected_slots.empty() ? -1 : (sint16)selected_slots[0];
	numimp_append_target.set_value(selected_operation_slot >= 0 ? selected_operation_slot + 1 : order.get_count() + 1);
	sync_picker_marker();
	cont_order_overview.mark_selection_dirty();
	update_operation_bar();
}


void consist_order_frame_t::fill_from_representative()
{
	if (!representative_convoy.is_bound()) {
		return;
	}
	order.set_convoy_order(representative_convoy);
	order.touch();
	expanded_slots.clear();
	set_primary_slot(order.get_count() > 0 ? 0 : -1);
	init_input_value_range();
	// The picker's position box follows the selected position, not the end
	// of the list: after Fill an insert targets the selected slot.
	numimp_append_target.set_value(selected_operation_slot >= 0 ? selected_operation_slot + 1 : order.get_count() + 1);
	sync_picker_marker();
	cont_order_overview.mark_selection_dirty();
	update_operation_bar();
	update_order_check();
	reset_order_min_windowsize();
	resize(scr_size(0,0));
}


void consist_order_frame_t::toggle_replace_operation()
{
	if (selected_slots.empty()) {
		return;
	}
	// Set the flag on every selected position when any lacks it; clear all
	// when all already have it (design P3).
	bool any_lacks = false;
	for (uint32 i = 0; i < selected_slots.get_count(); i++) {
		if (!order.get_order(selected_slots[i]).is_replace()) {
			any_lacks = true;
			break;
		}
	}
	for (uint32 i = 0; i < selected_slots.get_count(); i++) {
		order.access_order(selected_slots[i]).set_replace(any_lacks);
	}
	order.touch();
	cont_order_overview.mark_selection_dirty();
	update_operation_bar();
	update_order_check();
}


void consist_order_frame_t::attach_operation()
{
	if (!selected_vehicle) {
		// Tab index 2 is the Vehicle picker, where a vehicle to attach is chosen.
		tabs.set_active_tab_index(2);
		create_win(new news_img("No vehicle selected!"), w_time_delete, magic_none);
		return;
	}
	// Fill first (authoring-usability.md's fill rule): adding into an empty
	// order would create a one-slot order holding only the added type and
	// silently drop the rest of the arriving formation.
	const bool filled = order.get_count() == 0 && representative_convoy.is_bound();
	if (filled) {
		fill_from_representative();
	}
	// The player's target on an empty order was the end of the empty list,
	// so the add appends after the filled list rather than using the
	// selection that the fill made.
	const uint32 insert_at = (!filled && selected_operation_slot >= 0) ? (uint32)selected_operation_slot : order.get_count();
	consist_order_element_t new_elem;
	new_elem.append_vehicle(selected_vehicle);
	order.insert_at(insert_at, new_elem);
	order.touch();
	if (insert_at < expanded_slots.get_count()) {
		expanded_slots.insert_at(insert_at, false);
	}
	set_primary_slot((sint16)insert_at);
	init_input_value_range();
	numimp_append_target.set_value(insert_at + 1);
	sync_picker_marker();
	cont_order_overview.mark_selection_dirty();
	update_operation_bar();
	update_order_check();
	reset_order_min_windowsize();
	resize(scr_size(0,0));
}


void consist_order_frame_t::detach_operation()
{
	if (selected_slots.empty()) {
		return;
	}
	// Remove every selected position, highest index first so the lower
	// indices stay valid while removing (design P3).
	for (uint32 i = selected_slots.get_count(); i-- > 0;) {
		order.remove_order(selected_slots[i]);
		remove_expanded(selected_slots[i]);
	}
	order.touch();
	// Clearing the selection makes the next Attach append, the natural way to
	// put a different vehicle at the end of the formation.
	set_primary_slot(-1);
	init_input_value_range();
	// The position box follows the selection: a cleared selection targets the
	// end of the list.
	numimp_append_target.set_value(order.get_count() + 1);
	sync_picker_marker();
	cont_order_overview.mark_selection_dirty();
	update_operation_bar();
	update_order_check();
	reset_order_min_windowsize();
	resize(scr_size(0,0));
}


void consist_order_frame_t::init(schedule_gui_t *owner_, uint16 entry_id)
{
	// Save unsaved edits to the previous target first: save_order() writes
	// through the member schedule pointer, so this must run before rebinding
	// (including a same-entry-id switch between two schedule windows).
	if (unique_entry_id != 65535 && (unique_entry_id != entry_id || owner != owner_)) {
		save_order();
	}
	owner = owner_;
	schedule = owner_->get_edit_schedule();
	unique_entry_id = entry_id;
	order = schedule->orders.get(unique_entry_id);
	checked_mod_count = UINT32_MAX_VALUE;
	checked_alternative_count = UINT32_MAX_VALUE;
}


void consist_order_frame_t::retarget(schedule_gui_t *owner_, uint16 entry_id)
{
	schedule_t *new_schedule = owner_->get_edit_schedule();
	// A waypoint entry has neither a halt nor a depot and cannot carry a
	// consist order: keep showing the current target instead of rebinding to
	// nothing. A depot entry has no halt but can carry a departure order.
	const koord3d &entry_pos = new_schedule->entries[new_schedule->get_current_stop()].pos;
	const grund_t *gr = welt->lookup(entry_pos);
	const bool can_carry_order = haltestelle_t::get_halt(entry_pos, player).is_bound()
		|| (gr != NULL && gr->get_depot() != NULL);
	if (!can_carry_order) {
		return;
	}
	init(owner_, entry_id);
	// A different entry means a different order: the previous selection and
	// expanded cards belong to the previous entry's positions.
	set_primary_slot(-1);
	expanded_slots.clear();
	cont_order_overview.set_waytype(schedule->get_waytype());
	destroy_win(magic_consist_rule_editor);
	update();
	cont_order_overview.set_selected_index(0);
	build_vehicle_list();
	init_input_value_range();
	reset_order_min_windowsize();
	resize(scr_size(0,0));
}


void consist_order_frame_t::rdwr(loadsave_t *file)
{
	// Window records of this window are only written at Extended 15 revision 5
	// or newer (see rdwr_all_win in simwin.cc), so the payload shape needs no
	// version gate of its own.
	scr_size size = get_windowsize();
	size.rdwr( file );

	uint8 player_nr = player ? player->get_player_nr() : 0;
	file->rdwr_byte( player_nr );

	// The owner window's target identity among live objects, matching the
	// magic that window is keyed by (schedule_gui_t::get_cnv/get_line).
	convoihandle_t cnv;
	linehandle_t line;
	if (file->is_saving()) {
		cnv = owner->get_cnv();
		line = owner->get_line();
	}
	convoi_t::rdwr_convoihandle_t(file, cnv);
	simline_t::rdwr_linehandle_t(file, line);

	file->rdwr_short( unique_entry_id );
	// The working copy of the consist order: it may hold edits not yet written
	// back into the owner's editing copy (that happens only on close/retarget).
	order.rdwr( file );

	if (file->is_loading()) {
		player = welt->get_player( player_nr );
		schedule_gui_t *new_owner = NULL;
		if (line.is_bound()) {
			new_owner = dynamic_cast<schedule_gui_t*>( win_get_magic( (ptrdiff_t)line.get_rep() ) );
		}
		else if (cnv.is_bound()) {
			new_owner = dynamic_cast<schedule_gui_t*>( win_get_magic( (ptrdiff_t)cnv->get_schedule() ) );
		}
		// The entry must still exist in the owner's editing copy, and must be
		// either a halt or a depot that can carry the order.
		bool entry_can_carry_order = false;
		if (player  &&  new_owner  &&  new_owner->get_edit_schedule()) {
			const schedule_t *sch = new_owner->get_edit_schedule();
			for (uint32 i = 0; i < sch->entries.get_count(); i++) {
				if (unique_entry_id == sch->entries[i].unique_entry_id) {
					const koord3d& pos = sch->entries[i].pos;
					entry_can_carry_order = haltestelle_t::get_halt(pos, player).is_bound();
					if (!entry_can_carry_order) {
						const grund_t *gr = welt->lookup(pos);
						entry_can_carry_order = gr != NULL && gr->get_depot() != NULL;
					}
					break;
				}
			}
		}
		if (!entry_can_carry_order) {
			dbg->error( "consist_order_frame_t::rdwr", "Could not restore consist order window for entry %d", unique_entry_id );
			// Leave nothing bound: destroy_win() sends WIN_CLOSE, which would
			// otherwise write the working copy back into the owner's schedule.
			player = NULL;
			owner = NULL;
			schedule = NULL;
			unique_entry_id = 65535;
			destroy_win( this );
			return;
		}
		owner = new_owner;
		schedule = owner->get_edit_schedule();
		set_owner( player );
		// The record id is only used to save/load; the window itself is keyed
		// as the singleton that the schedule windows look up.
		win_set_magic( this, magic_consist_order );
		cont_order_overview.set_waytype( schedule->get_waytype() );
		init_table();
		update();
		cont_order_overview.set_selected_index(0);
		build_vehicle_list();
		init_input_value_range();
		reset_order_min_windowsize();
		set_windowsize( size );
	}
}

void consist_order_frame_t::init_table()
{
	bt_filter_halt_convoy.pressed = false;
	bt_filter_line_convoy.pressed = halt.is_bound();
	bt_filter_single_vehicle.pressed = false;
	cont_convoy_filter.set_visible(false);
	update();

	set_table_layout(1, 0);
	set_alignment(ALIGN_TOP);

#ifdef DEBUG
	gui_label_buf_t *lb = new_component<gui_label_buf_t>(COL_DANGER);
	lb->buf().printf("(debug)entry-id: %u", unique_entry_id);
	lb->update();
#endif

	const waytype_t way_type = schedule->get_waytype();
	add_table(3,1);
	{
		new_component<gui_waytype_image_box_t>(way_type);
		add_component(&halt_number);
		add_component(&lb_halt);
	}
	end_table();

	// [OPERATIONS] One general set of authoring actions. Each action compiles
	// into the ordinary end-state order; no operation is stored.
	gui_aligned_container_t *body = add_table(2, 1);
	gui_aligned_container_t *left_pane = body->add_table(1, 0);
	left_pane->set_alignment(ALIGN_TOP);
	bt_fill_from_representative.init(button_t::roundbox, "Fill");
	bt_fill_from_representative.set_tooltip("Copy the vehicles in the arriving formation above into the order. You can then edit individual positions without changing the others.");
	bt_fill_from_representative.add_listener(this);
	bt_replace_operation.init(button_t::roundbox_state, "Replace");
	bt_replace_operation.set_tooltip("Do not keep the vehicle already in the selected position; fill it with another vehicle that fits the slot from the arriving consist or loose vehicles at this stop, preferring one that does not need replenishment. Press again to turn this off.");
	bt_replace_operation.add_listener(this);
	bt_attach_operation.init(button_t::roundbox, "Attach");
	bt_attach_operation.set_tooltip("Add the vehicle selected in the Vehicle picker to the order at the selected position, or at the end when no position is selected.");
	bt_attach_operation.add_listener(this);
	bt_detach_operation.init(button_t::roundbox, "Detach");
	bt_detach_operation.set_tooltip("Remove the selected position from the order. The vehicle it displaces is left at this stop under the Leftover vehicles setting.");
	bt_detach_operation.add_listener(this);
	bt_clear_selection.init(button_t::roundbox, "Clear");
	bt_clear_selection.set_tooltip("Clear the selected position.");
	bt_clear_selection.add_listener(this);
	left_pane->add_table(4,1);
	{
		left_pane->add_component(&lb_representative);
		// A line-bound schedule chooses its representative consist here;
		// update_representative hides the selector otherwise. Fixed width so
		// a long consist name cannot stretch the row.
		representative_selector.set_size(scr_size(D_BUTTON_WIDTH * 2, D_EDIT_HEIGHT));
		representative_selector.set_width_fixed(true);
		representative_selector.set_tooltip(translator::translate("The consist whose formation is shown below and copied by Fill. The line's consists are listed."));
		representative_selector.add_listener(this);
		left_pane->add_component(&representative_selector);
		left_pane->add_component(&bt_fill_from_representative);
		left_pane->add_component(&bt_replace_operation);
	}
	left_pane->end_table();
	// The arriving formation, front vehicle at the left as in the Consist
	// copier tab. A click selects that position for the operation bar.
	arriving_formation.add_listener(this);
	scrollx_arriving.set_maximize(true);
	scrollx_arriving.set_size_corner(false);
	left_pane->add_component(&scrollx_arriving);
	left_pane->add_table(4,1);
	{
		left_pane->add_component(&lb_selected_position);
		left_pane->add_component(&bt_attach_operation);
		left_pane->add_component(&bt_detach_operation);
		left_pane->add_component(&bt_clear_selection);
	}
	left_pane->end_table();

	// [OVERVIEW] (orders)
	cont_order_overview.init_table();
	left_pane->new_component<gui_label_t>("Front of train -> rear");
	cont_order.set_table_layout(2,0);
	cont_order.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_SCROLLBAR_WIDTH, 0));
	cont_order.set_alignment(ALIGN_TOP);
	{
		cont_order.add_component(&cont_order_overview);
		cont_order.new_component<gui_fill_t>();
		cont_order.new_component<gui_fill_t>(false, true);
	}
	const scr_coord grid = gui_convoy_assembler_t::get_grid(way_type);
	const scr_coord_val order_min_height = cont_order.get_min_size().h;
	// Keep room for the slot cards in the window minimum even when the
	// Departure Preview below claims space. The floor estimates one compact
	// card column (position header + shifter row + image grid + badges line
	// + Details button); expanded cards raise the cap in draw() once the
	// cards have measured themselves.
	// (gui_scrollpane_t::set_min_height stores a value nothing reads.)
	order_pane_min_floor = grid.y + LINESPACE*2 + D_BUTTON_HEIGHT*2 + D_V_SPACE*5;
	scroll_order.set_max_height(max(order_pane_min_floor, order_min_height));
	scroll_order.set_maximize(true);
	left_pane->add_component(&scroll_order);

	// [DEPARTURE PREVIEW] What leaves this stop after the order runs, under
	// the list it is read from. Types, not live vehicles: the order describes
	// an end state, so the arriving formation strip cannot serve here.
	lb_departure_preview.set_text("Departure preview");
	lb_departure_preview.set_tooltip(translator::translate("What leaves this stop after the order runs: each position is kept, exchanged, replaced or added."));
	left_pane->add_component(&lb_departure_preview);
	scrollx_departure.set_size_corner(false);
	left_pane->add_component(&scrollx_departure);
	left_pane->new_component<gui_textarea_t>(&departure_buf);

	// [ORDER CHECK] Directly under the list it judges: whether the vehicles
	// listed make a train that can run, and which part of a divided or joined
	// train this list describes. The second line only appears when there is
	// something to say; an unremarkable list stays quiet.
	left_pane->add_component(&lb_order_check);
	left_pane->new_component<gui_textarea_t>(&order_check_buf);
	left_pane->new_component<gui_margin_t>(540, 0); // room for two slot cards
	left_pane->new_component<gui_divider_t>();
	body->end_table();

	// [RIGHT PANE] The tabs and the recipient controls. Keeping them beside the
	// order rather than below it leaves the order pane tall enough for the slot
	// cards at the default window size.
	gui_aligned_container_t *right_pane = body->add_table(1, 0);
	right_pane->set_alignment(ALIGN_TOP);

	// [LEFTOVER VEHICLES] What happens to vehicles this order leaves at the
	// stop. Placed under the order list so it reads as a consequence of the
	// order, not as a separate task.
	right_pane->add_table(1, 0);
	{
		lb_leftover_vehicles.set_text("Leftover vehicles");
		lb_leftover_vehicles.set_tooltip(translator::translate("Vehicles that this order leaves at this stop can be taken by the same line or consist that left them, by any line or consist, or by a named line or consist chosen with Choose line or consist."));
		right_pane->add_component(&lb_leftover_vehicles);
		leftover_buf.clear();
		leftover_buf.append(translator::translate("If this order leaves vehicles at this stop,\nthey can be taken by:"));
		right_pane->new_component<gui_textarea_t>(&leftover_buf);
		right_pane->add_table(2, 1);
		{
			bt_leftover_same.init(button_t::roundbox_left_state, "Same line or consist");
			bt_leftover_same.set_tooltip("Vehicles left at this stop can be taken only by the line that released them, or by the same consist if it has no line.");
			bt_leftover_same.add_listener(this);
			right_pane->add_component(&bt_leftover_same);
			bt_leftover_any.init(button_t::roundbox_right_state, "Any line or consist");
			bt_leftover_any.set_tooltip("Vehicles left at this stop can be taken by any line or consist.");
			bt_leftover_any.add_listener(this);
			right_pane->add_component(&bt_leftover_any);
		}
		right_pane->end_table();
		right_pane->add_table(2, 1);
		{
			bt_leftover_pick.init(button_t::roundbox, "Choose line or consist...");
			bt_leftover_pick.set_tooltip("Choose a named line or consist at this stop to take the vehicles left here.");
			bt_leftover_pick.add_listener(this);
			right_pane->add_component(&bt_leftover_pick);
			lb_leftover_named.set_color(SYSCOL_TEXT_INACTIVE);
			right_pane->add_component(&lb_leftover_named);
		}
		right_pane->end_table();
	}
	right_pane->end_table();

	right_pane->new_component<gui_divider_t>();

	// filter, sort
	freight_type_c.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("--------------"), SYSCOL_TEXT);
	freight_type_c.set_selection(0);
	for (uint8 i = 0; i < goods_manager_t::get_max_catg_index(); i++) {
		if (i==goods_manager_t::INDEX_NONE) {
			continue;
		}

		const goods_desc_t* info = goods_manager_t::get_info_catg_index(i);
		freight_type_c.new_component<gui_scrolled_list_t::img_label_scrollitem_t>(translator::translate(info->get_catg_name()), SYSCOL_TEXT, info->get_catg_symbol());
	}
	freight_type_c.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("none"), SYSCOL_TEXT);
	freight_type_c.add_listener(this);
	freight_type_c.set_size(scr_size(D_BUTTON_WIDTH*2, D_EDIT_HEIGHT));
	freight_type_c.set_width_fixed(true);

	right_pane->add_table(3,1);
	{
		right_pane->new_component<gui_label_t>("clf_chk_waren")->set_tooltip(translator::translate("Show only vehicles carrying the selected type of goods"));
		right_pane->add_component(&freight_type_c);
		right_pane->new_component<gui_fill_t>();
	}
	right_pane->end_table();

	// [VEHICLE PICKER]
	old_vehicle_assets = player->get_finance()->get_history_veh_year(finance_t::translate_waytype_to_tt(schedule->get_waytype()), 0, ATV_NEW_VEHICLE);
	cont_picker_frame.set_table_layout(2,2);
	cont_picker_frame.set_alignment(ALIGN_TOP);
	{
		cont_picker_frame.new_component<gui_label_t>("Filter:");
		cont_picker_frame.add_table(5,1);
		{
			edit_action_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("add_elem_at"), SYSCOL_TEXT); // add consist_order_element_t at certain position
			edit_action_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("append_vde"), SYSCOL_TEXT); // append the vehicle as a vehicle description element
			edit_action_selector.set_selection(0);
			edit_action_selector.add_listener(this);
			cont_picker_frame.add_component(&edit_action_selector);

			init_input_value_range();
			numimp_append_target.set_value(1);
			numimp_append_target.add_listener(this);
			cont_picker_frame.add_component(&numimp_append_target);
			cont_order_overview.set_selected_index(1);

			bt_add_vehicle.init(button_t::roundbox, "Add vehicle");
			bt_add_vehicle.set_tooltip(translator::translate("Add the selected vehicle to the consist order"));
			bt_add_vehicle.enable( selected_vehicle!=NULL );
			bt_add_vehicle.add_listener(this);
			cont_picker_frame.add_component(&bt_add_vehicle);
			bt_add_rule_slot.init(button_t::roundbox, "Add rule slot");
			bt_add_rule_slot.set_tooltip(translator::translate("Add a new slot with a rule-based alternative"));
			bt_add_rule_slot.add_listener(this);
			cont_picker_frame.add_component(&bt_add_rule_slot);
			bt_change_to_type.init(button_t::roundbox, "Change to this type");
			bt_change_to_type.set_tooltip(translator::translate("Replace the selected position's vehicle types with this type. The position keeps its Replace, optional and load settings."));
			bt_change_to_type.enable(false);
			bt_change_to_type.add_listener(this);
			cont_picker_frame.add_component(&bt_change_to_type);
			cont_picker_frame.new_component<gui_fill_t>();
		}
		cont_picker_frame.end_table();


		cont_picker_frame.add_table(2,7);
		{
			bt_connectable_vehicle_filter.init(button_t::square_state, "show_only_appendable");
			bt_connectable_vehicle_filter.set_tooltip(translator::translate("Show only vehicles that can be added to the end of the selected order."));
			bt_connectable_vehicle_filter.pressed = true;
			bt_connectable_vehicle_filter.add_listener(this);
			cont_picker_frame.add_component(&bt_connectable_vehicle_filter, 2);

		cont_picker_frame.new_component<gui_label_t>("powered_filter")->set_tooltip(translator::translate("Show only powered or unpowered vehicles"));
		// Two inclusive checkboxes preserve the old three dropdown states
		// (both on = all, one on = only that class). square_automatic flips
		// pressed itself; the filter only rebuilds the list.
		cont_picker_frame.add_table(1,2);
		{
			bt_show_powered.init(button_t::square_automatic, "Show powered vehicles");
			bt_show_powered.set_tooltip(translator::translate("Include powered vehicles in the list."));
			bt_show_powered.pressed = true;
			bt_show_powered.add_listener(this);
			cont_picker_frame.add_component(&bt_show_powered);

			bt_show_unpowered.init(button_t::square_automatic, "Show unpowered vehicles");
			bt_show_unpowered.set_tooltip(translator::translate("Include unpowered vehicles in the list."));
			bt_show_unpowered.pressed = true;
			bt_show_unpowered.add_listener(this);
			cont_picker_frame.add_component(&bt_show_unpowered);
		}
		cont_picker_frame.end_table();

			cont_picker_frame.new_component<gui_label_t>("engine_type")->set_tooltip(translator::translate("Show only vehicles with the selected engine type"));
			engine_filter.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("All"), SYSCOL_TEXT);
			for (uint8 i = 1; i < 11; i++) {
				engine_filter.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(vehicle_builder_t::engine_type_names[(vehicle_desc_t::engine_t)i]), SYSCOL_TEXT);
			}
			engine_filter.set_selection(0);
			engine_filter.add_listener(this);
			cont_picker_frame.add_component(&engine_filter);

			if (world()->get_settings().get_allow_buying_obsolete_vehicles()) {
				bt_outdated.init(button_t::square_state, "Show outdated");
				bt_outdated.set_tooltip("Show also vehicles no longer in production.");
				bt_outdated.pressed = true;
				bt_outdated.add_listener(this);
				cont_picker_frame.add_component(&bt_outdated, 2);
			}
			if (world()->get_settings().get_allow_buying_obsolete_vehicles() == 1) {
				bt_obsolete.init(button_t::square_state, "Show obsolete");
				bt_obsolete.set_tooltip("Show also vehicles whose maintenance costs have increased due to obsolescence.");
				bt_obsolete.pressed = true;
				bt_obsolete.add_listener(this);
				cont_picker_frame.add_component(&bt_obsolete, 2);
			}

			bt_show_unidirectional.init(button_t::square_state, "Show unidirectional vehicle");
			bt_show_unidirectional.set_tooltip("Show also unidirectional vehicles.");
			bt_show_unidirectional.pressed = true;
			bt_show_unidirectional.add_listener(this);
			cont_picker_frame.add_component(&bt_show_unidirectional, 2);
		}
		cont_picker_frame.end_table();

		build_vehicle_list();

		cont_picker_frame.add_table(1,2)->set_alignment(ALIGN_TOP);
		{
			cont_picker_frame.add_table(3, 2);
			{
				cont_picker_frame.new_component<gui_label_t>("cl_txt_sort")->set_tooltip(translator::translate("Sort the vehicle list by the selected criterion"));
				for (uint8 i = 0; i < vehicle_scrollitem_t::SORT_MODES; i++) {
					vp_sortedby.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(vp_sort_text[i]), SYSCOL_TEXT);
				}
				vp_sortedby.set_selection(0);
				vp_sortedby.add_listener(this);
				cont_picker_frame.add_component(&vp_sortedby);
				bt_sort_order_veh.init(button_t::sortarrow_state, "");
				bt_sort_order_veh.set_tooltip(translator::translate("Toggle ascending/descending order"));
				bt_sort_order_veh.add_listener(this);
				bt_sort_order_veh.pressed = vehicle_scrollitem_t::sortreverse;
				cont_picker_frame.add_component(&bt_sort_order_veh);
			}
			cont_picker_frame.end_table();

			scl_vehicles.set_maximize(true);
			scl_vehicles.add_listener(this);
			cont_picker_frame.add_component(&scl_vehicles);
		}
		cont_picker_frame.end_table();
	}

	// [CONVOY COPIER]
	cont_convoy_copier.set_table_layout(2,1);
	cont_convoy_copier.set_alignment(ALIGN_TOP);
	{
		// selector (left)
		cont_convoy_copier.add_table(1,3);
		{
			cont_convoy_filter.set_table_layout(3,1);
			cont_convoy_filter.set_table_frame(true, true);
			{
				cont_convoy_filter.new_component<gui_empty_t>(); // left margin
				cont_convoy_filter.add_table(1,0);
				{
					cont_convoy_filter.new_component<gui_empty_t>(); // top margin
					bt_filter_halt_convoy.init(button_t::square_state, "filter_halt_consist");
					bt_filter_halt_convoy.set_tooltip(translator::translate("Narrow down to consists that use this stop"));
					bt_filter_halt_convoy.add_listener(this);
					bt_filter_halt_convoy.enable(halt.is_bound());
					cont_convoy_filter.add_component(&bt_filter_halt_convoy);

					bt_filter_line_convoy.init(button_t::square_state, "filter_line_consist");
					bt_filter_line_convoy.set_tooltip(translator::translate("Narrow down to only consists belonging to this line"));
					bt_filter_line_convoy.add_listener(this);
					bt_filter_line_convoy.enable(halt.is_bound());
					cont_convoy_filter.add_component(&bt_filter_line_convoy);

					bt_filter_single_vehicle.init(button_t::square_state, "filter_single_vehicle_consist");
					bt_filter_single_vehicle.set_tooltip(translator::translate("Exclude consists made up of one vehicle"));
					bt_filter_single_vehicle.add_listener(this);
					cont_convoy_filter.add_component(&bt_filter_single_vehicle);

					// electric / bidirectional
					// Name filter: case-insensitive substring of the consist name.
					cont_convoy_filter.add_table(2, 1);
					{
						cont_convoy_filter.new_component<gui_label_t>("Name")->set_tooltip(translator::translate("Show only consists whose name contains this text"));
						name_filter_input.set_text(name_filter, lengthof(name_filter));
						name_filter_input.set_search_box(true);
						name_filter_input.set_width(D_BUTTON_WIDTH);
						name_filter_input.add_listener(this);
						cont_convoy_filter.add_component(&name_filter_input);
					}
					cont_convoy_filter.end_table();

					// Home-depot filter: only consists homed at the selected depot.
					cont_convoy_filter.add_table(2, 1);
					{
						cont_convoy_filter.new_component<gui_label_t>("Home depot")->set_tooltip(translator::translate("Show only consists whose home depot is the selected depot"));
						depot_filter.new_component<depot_filter_scrollitem_t>();
						for (auto const dep : depot_t::get_depot_list()) {
							if (dep->get_owner() == player && dep->get_waytype() == schedule->get_waytype()) {
								depot_filter.new_component<depot_filter_scrollitem_t>(dep);
							}
						}
						depot_filter.set_selection(0);
						depot_filter.set_size(scr_size(D_BUTTON_WIDTH * 2, D_EDIT_HEIGHT));
						depot_filter.set_width_fixed(true);
						depot_filter.add_listener(this);
						cont_convoy_filter.add_component(&depot_filter);
					}
					cont_convoy_filter.end_table();

					cont_convoy_filter.new_component<gui_empty_t>(); // bottom margin
				}
				cont_convoy_filter.end_table();
				cont_convoy_filter.new_component<gui_empty_t>(); // right margin
			}
			cont_convoy_filter.set_size(cont_convoy_filter.get_min_size());
			cont_convoy_filter.set_rigid(false);

			cont_convoy_copier.add_table(2,1)->set_alignment(ALIGN_TOP);
			{
				bt_show_hide_convoy_filter.init(button_t::roundbox, "+");
				bt_show_hide_convoy_filter.set_tooltip(translator::translate("Show or hide the consist filter options"));
				bt_show_hide_convoy_filter.set_width(display_get_char_width('+') + D_BUTTON_PADDINGS_X);
				bt_show_hide_convoy_filter.add_listener(this);
				cont_convoy_copier.add_component(&bt_show_hide_convoy_filter);
				cont_convoy_copier.add_table(1,3)->set_spacing(scr_size(0,0));
				{
					lb_open_convoy_filter.init("open_consist_filter_option");
					lb_open_convoy_filter.set_rigid(false);
					cont_convoy_copier.add_component(&lb_open_convoy_filter);
					cont_convoy_copier.add_component(&cont_convoy_filter);
					cont_convoy_copier.new_component<gui_margin_t>(cont_convoy_filter.get_min_size().w);
				}
				cont_convoy_copier.end_table();
			}
			cont_convoy_copier.end_table();

			cont_convoy_copier.add_table(3,2);
			{
				cont_convoy_copier.new_component<gui_label_t>("cl_txt_sort")->set_tooltip(translator::translate("Sort the consist list by the selected criterion"));
				for (uint8 i = 0; i < convoi_frame_t::SORT_MODES; i++) {
					cc_sortedby.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(convoi_frame_t::sort_text[i]), SYSCOL_TEXT);
				}
				cc_sortedby.set_selection(consist_scrollitem_t::sort_mode);
				cc_sortedby.add_listener(this);
				cont_convoy_copier.add_component(&cc_sortedby);
				bt_sort_order_cnv.init(button_t::sortarrow_state, "");
				bt_sort_order_cnv.set_tooltip(translator::translate("Toggle ascending/descending order"));
				bt_sort_order_cnv.add_listener(this);
				bt_sort_order_cnv.pressed = consist_scrollitem_t::sortreverse;
				cont_convoy_copier.add_component(&bt_sort_order_cnv);
			}
			cont_convoy_copier.end_table();

			scl_convoys.set_maximize(true);
			scl_convoys.add_listener(this);
			cont_convoy_copier.add_component(&scl_convoys);
		}
		cont_convoy_copier.end_table();

		// details (right)
		cont_convoy_copier.add_table(1,0);
		{
			bt_copy_convoy.init(button_t::roundbox, "copy_consist_order");
			bt_copy_convoy.set_tooltip(translator::translate("Set the order of this consist to the selected order"));
			bt_copy_convoy.add_listener(this);
			cont_convoy_copier.add_component(&bt_copy_convoy);

			cont_convoy_copier.add_component(&line_label);
			cont_convoy_copier.add_component(&img_convoy);
			scrollx_formation.set_maximize(true);
			cont_convoy_copier.add_component(&scrollx_formation);
			cont_convoy_copier.add_component(&lb_vehicle_count);

			bt_convoy_detail.init(button_t::roundbox, "Details");
			if (skinverwaltung_t::open_window) {
				bt_convoy_detail.set_image(skinverwaltung_t::open_window->get_image_id(0));
				bt_convoy_detail.set_image_position_right(true);
			}
			bt_convoy_detail.set_tooltip("Vehicle details");
			bt_convoy_detail.add_listener(this);
			cont_convoy_copier.add_component(&bt_convoy_detail);

			cont_convoy_copier.new_component<gui_fill_t>();
		}
		cont_convoy_copier.end_table();
	}

	tabs.add_tab(&scroll_loose_stock, translator::translate("Loose stock"));
	tabs.add_tab(&cont_convoy_copier, translator::translate("Consist copier"));
	tabs.add_tab(&cont_picker_frame, translator::translate("Vehicle picker"));
	tabs.add_listener(this);
	right_pane->add_component(&tabs);
	body->end_table();
	end_table();

	update_representative();
	update_operation_bar();
	update_loose_stock();
	reset_order_min_windowsize();
	const scr_size min_size = get_min_windowsize();
	set_min_windowsize(scr_size(min_size.w, max(min_size.h, 520)));
	set_windowsize(get_min_windowsize());
	resize(scr_size(0,0));
	set_resizemode(diagonal_resize);
}


void consist_order_frame_t::update_convoy_info()
{
	line_label.set_line(linehandle_t());
	if( selected_convoy.is_bound() ) {
		lb_vehicle_count.buf().printf("%s %i", translator::translate("Fahrzeuge:"), selected_convoy->get_vehicle_count());
		if (selected_convoy->front()->get_waytype() != water_wt) {
			lb_vehicle_count.buf().printf(" (%s %i)", translator::translate("Station tiles:"), selected_convoy->get_tile_length());
		}
		if (selected_convoy->get_line().is_bound()) {
			line_label.set_line(selected_convoy->get_line());
		}
	}
	bt_copy_convoy.enable(selected_convoy.is_bound());
	bt_convoy_detail.enable(selected_convoy.is_bound());
	lb_vehicle_count.update();

	img_convoy.set_cnv(selected_convoy);
	formation.set_cnv(selected_convoy);
	cont_convoy_copier.set_size(cont_convoy_copier.get_min_size());
	// adjust the size if the tab is open
	if (tabs.get_active_tab_index() == 1) {
		reset_order_min_windowsize();
		resize(scr_size(0,0));
	}
}


// Rebuild the Loose stock tab. Ineligible vehicles stay visible, greyed with
// the reason as the tooltip; eligibility is the runtime's pool rule
// (convoi_t::pool_vehicle_ineligibility plus the cargo service rule), so the
// panel greys exactly the vehicles the runtime would not draw on. The player's
// own vehicles get an inline Recipient combobox; another player's vehicles
// show the owner's name and a read-only Recipient. The signature covers the
// pool membership, each vehicle's load, readiness, recipient and donor state,
// the collecting identity, the selected position and the working schedule's
// stops, so anything that changes eligibility or presentation rebuilds the
// rows; the readiness state also changes by itself when a vehicle's
// replenishment duration elapses.
void consist_order_frame_t::update_loose_stock()
{
	const sint64 now = welt->get_ticks();
	// The collecting identity mirrors the runtime rule: the acting consist
	// and its line. While authoring, the representative consist stands in for
	// the acting consist, and the edited line (or the representative's line)
	// for its line.
	const linehandle_t taker_line = owner && owner->get_line().is_bound() ? owner->get_line()
		: (representative_convoy.is_bound() ? representative_convoy->get_line() : linehandle_t());
	const uint16 taker_line_id = taker_line.is_bound() ? taker_line.get_id() : 0;
	const uint16 taker_convoy_id = representative_convoy.is_bound() ? representative_convoy.get_id() : 0;
	uint32 signature = halt.is_bound() ? (uint32)halt.get_id() * 33u + 1u : 0u;
	signature = signature * 33u + taker_convoy_id;
	signature = signature * 33u + taker_line_id;
	signature = signature * 33u + (uint32)(selected_operation_slot + 1);
	if (schedule) {
		signature = signature * 33u + schedule->entries.get_count();
		for (uint32 i = 0; i < schedule->entries.get_count(); i++) {
			signature = signature * 33u + (uint32)schedule->entries[i].pos.x + (uint32)schedule->entries[i].pos.y * 33u;
		}
	}
	if (halt.is_bound())
	{
		for (auto cnv : halt->get_laid_over())
		{
			if (!cnv.is_bound())
			{
				continue;
			}
			signature = signature * 33u + cnv.get_id();
			signature = signature * 33u + (uint32)cnv->get_state();
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				const vehicle_t *const v = cnv->get_vehicle(i);
				signature = signature * 33u + (uint32)(uintptr_t)v->get_desc();
				signature = signature * 33u + v->get_total_cargo();
				signature = signature * 33u + (halt->is_loose_vehicle_replenishment_due(v, now) ? 1u : 0u);
				signature = signature * 33u + v->get_loose_recipient_id();
				signature = signature * 33u + (uint32)v->is_loose_recipient_any()
					+ (v->get_loose_recipient_is_same() ? 2u : 0u) + (v->get_loose_recipient_is_convoy() ? 4u : 0u);
			}
		}
	}
	if (signature == loose_stock_signature)
	{
		return;
	}
	loose_stock_signature = signature;

	cont_loose_stock.remove_all();
	loose_stock_types.clear();
	loose_stock_use_buttons.clear();
	loose_stock_change_buttons.clear();
	loose_stock_rows.clear();
	for (auto tip : loose_stock_texts) {
		delete tip;
	}
	loose_stock_texts.clear();

	if (!halt.is_bound())
	{
		cont_loose_stock.set_table_layout(1, 0);
		cont_loose_stock.new_component<gui_label_t>("No stop at this entry.")->set_color(SYSCOL_TEXT_INACTIVE);
		cont_loose_stock.set_size(cont_loose_stock.get_min_size());
		return;
	}

	// The cargo rule runs against the working schedule from the edited entry,
	// in the representative consist's current travel direction (outbound when
	// there is no representative).
	convoi_t::cargo_service_context_t context;
	context.schedule = schedule;
	context.entry = 0;
	context.reverse = representative_convoy.is_bound() ? representative_convoy->is_reversed() : false;
	context.owner = player;
	context.halt = halt;
	if (schedule) {
		for (uint32 i = 0; i < schedule->entries.get_count(); i++) {
			if (schedule->entries[i].unique_entry_id == unique_entry_id) {
				context.entry = (uint8)i;
				break;
			}
		}
	}

	const waytype_t waytype = schedule ? schedule->get_waytype() : invalid_wt;
	const bool have_slot = selected_operation_slot >= 0 && (uint32)selected_operation_slot < order.get_count();

	cont_loose_stock.set_table_layout(6, 0);
	cont_loose_stock.set_spacing(scr_size(D_H_SPACE, 2));
	cont_loose_stock.new_component<gui_label_t>("Vehicle");
	cont_loose_stock.new_component<gui_label_t>("Load");
	cont_loose_stock.new_component<gui_label_t>("Readiness");
	cont_loose_stock.new_component<gui_label_t>("Recipient");
	cont_loose_stock.new_component<gui_label_t>("Use");
	cont_loose_stock.new_component<gui_label_t>("");

	bool have_vehicle = false;
	for (auto cnv : halt->get_laid_over())
	{
		if (!cnv.is_bound())
		{
			continue;
		}
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *const v = cnv->get_vehicle(i);
			if (v == NULL)
			{
				continue;
			}
			have_vehicle = true;

			const convoi_t::pool_ineligibility_t reason =
				convoi_t::pool_vehicle_ineligibility(v, cnv.get_rep(), waytype, taker_convoy_id, taker_line_id);
			const bool eligible = reason == convoi_t::pool_eligible && convoi_t::vehicle_cargo_is_served_by(v, context);
			const bool own_vehicle = v->get_owner() == player;
			// The row highlight: the vehicle would satisfy the selected
			// position under the matcher's own predicate, and the runtime
			// could actually take it.
			bool fits_slot = false;
			if (eligible && have_slot) {
				const consist_order_element_t &elem = order.get_order((uint32)selected_operation_slot);
				for (uint32 alt = 0; alt < elem.get_count(); alt++) {
					if (v->matches_consist_order_element(elem, alt)) {
						fits_slot = true;
						break;
					}
				}
			}

			// Recipient display text, shared by the label/combo and the
			// refusal tooltip.
			cbuffer_t recipient;
			const char *recipient_name = NULL;
			bool recipient_is_convoy = false;
			if (v->is_loose_recipient_any())
			{
				recipient.append(translator::translate("Any"));
			}
			else if (v->get_loose_recipient_is_same())
			{
				recipient.append(translator::translate("Same"));
			}
			else if (v->get_loose_recipient_is_convoy())
			{
				convoihandle_t c;
				c.set_id(v->get_loose_recipient_id());
				if (c.is_bound())
				{
					recipient_name = c->get_name();
					recipient_is_convoy = true;
					recipient.printf("%s: %s", translator::translate("Consist"), recipient_name);
				}
			}
			else
			{
				linehandle_t l;
				l.set_id(v->get_loose_recipient_id());
				if (l.is_bound())
				{
					recipient_name = l->get_name();
					recipient.printf("%s: %s", translator::translate("Line"), recipient_name);
				}
			}
			if (recipient.len() == 0)
			{
				recipient.append(translator::translate("None"));
			}

			// A fitting row is drawn as a selected list row (selected text on
			// the selected background): the pair stays legible in every theme,
			// where the selected text colour alone does not on a light panel.
			gui_label_buf_t *lb_name = fits_slot
				? cont_loose_stock.new_component<gui_colored_label_t>(SYSCOL_LIST_TEXT_SELECTED_FOCUS, gui_label_t::left, SYSCOL_LIST_BACKGROUND_SELECTED_F)
				: cont_loose_stock.new_component<gui_label_buf_t>();
			if (own_vehicle) {
				lb_name->buf().printf("%s", translator::translate(v->get_desc()->get_name()));
			}
			else {
				lb_name->buf().printf("%s (%s)", translator::translate(v->get_desc()->get_name()),
					v->get_owner() ? v->get_owner()->get_name() : translator::translate("Unowned"));
			}
			if (!eligible) {
				lb_name->set_color(SYSCOL_TEXT_INACTIVE);
			}
			// The reason (when ineligible) and the read-only note (for another
			// player's vehicle) go into one heap-allocated tooltip per row.
			cbuffer_t *tip = new cbuffer_t();
			if (!eligible) {
				switch (reason) {
					case convoi_t::pool_donor_working:
						tip->append(translator::translate("The consist holding this vehicle is being maintained, overhauled, replenished or shunted, so its vehicles cannot be taken."));
						break;
					case convoi_t::pool_mothballed:
						tip->append(translator::translate("This vehicle is mothballed and cannot be taken."));
						break;
					case convoi_t::pool_wrong_waytype:
						tip->append(translator::translate("This vehicle cannot run on this schedule's way type."));
						break;
					case convoi_t::pool_recipient_other:
						if (recipient_name != NULL) {
							tip->printf(translator::translate(recipient_is_convoy
								? "Only the consist %s may take this vehicle."
								: "Only the line %s may take this vehicle."), recipient_name);
						}
						else {
							tip->append(translator::translate("Only its named recipient may take this vehicle."));
						}
						break;
					default:
						// Eligibility failed with no donor-side reason: the
						// cargo rule refused the vehicle.
						tip->append(translator::translate("This vehicle carries cargo that this schedule cannot carry onwards from this stop."));
						break;
				}
			}
			if (!own_vehicle) {
				if (tip->len() > 0) {
					tip->append("\n");
				}
				tip->append(translator::translate("The Recipient of another player's vehicle can only be changed by its owner."));
			}
			if (tip->len() > 0) {
				lb_name->set_tooltip(tip->get_str());
			}
			loose_stock_texts.append(tip);
			lb_name->update();

			gui_label_t *lb_load = cont_loose_stock.new_component<gui_label_t>(v->get_total_cargo() > 0 ? "Loaded" : (v->get_is_mothballed() ? "Mothballed" : "Empty"));
			if (!eligible) {
				lb_load->set_color(SYSCOL_TEXT_INACTIVE);
			}

			cbuffer_t readiness;
			if (!v->needs_replenishment())
			{
				readiness.append(translator::translate("Ready"));
			}
			else if (halt->can_replenish(v->get_waytype(), v->get_desc()->get_traction_type()))
			{
				const sint64 remaining = halt->get_loose_vehicle_replenishment_remaining(v, now);
				if (remaining <= 0)
				{
					readiness.append(translator::translate("Ready"));
				}
				else
				{
					char clock[64];
					welt->sprintf_ticks(clock, sizeof(clock), remaining);
					readiness.printf(translator::translate("Replenishing (%s left)"), clock);
				}
			}
			else
			{
				readiness.printf(translator::translate("Needs replenishment (%u km left)"), v->get_remaining_range());
			}
			gui_label_buf_t *lb_readiness = cont_loose_stock.new_component<gui_label_buf_t>();
			lb_readiness->buf().append(readiness);
			if (!eligible) {
				lb_readiness->set_color(SYSCOL_TEXT_INACTIVE);
			}
			lb_readiness->update();

			loose_stock_row_t row;
			row.donor = cnv;
			row.index = i;
			if (own_vehicle) {
				// The same three choices as the Leftover vehicles block:
				// Same, Any, or the shared picker for a named line or consist.
				// A named recipient is shown as a fourth, current-state entry.
				gui_combobox_t *sel = cont_loose_stock.new_component<gui_combobox_t>();
				sel->clear_elements();
				sel->new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Same line or consist"), SYSCOL_TEXT);
				sel->new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Any line or consist"), SYSCOL_TEXT);
				sel->new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Choose line or consist..."), SYSCOL_TEXT);
				sint32 current;
				if (v->is_loose_recipient_any()) {
					current = 1;
				}
				else if (v->get_loose_recipient_is_same()) {
					current = 0;
				}
				else {
					cbuffer_t *entry_text = new cbuffer_t();
					entry_text->append(recipient);
					loose_stock_texts.append(entry_text);
					sel->new_component<gui_scrolled_list_t::const_text_scrollitem_t>(entry_text->get_str(), SYSCOL_TEXT);
					current = 3;
				}
				sel->set_selection(current);
				sel->set_tooltip(translator::translate("Who may take this vehicle when it stands here. The change is sent to the consist holding it."));
				sel->set_size(scr_size(D_BUTTON_WIDTH * 2, D_EDIT_HEIGHT));
				sel->set_width_fixed(true);
				sel->add_listener(this);
				if (!eligible) {
					// Ineligible for other reasons is no bar to fixing the
					// Recipient - that is the repair this edit exists for.
					sel->enable(reason != convoi_t::pool_donor_working);
				}
				row.recipient_selector = sel;
			}
			else {
				gui_label_buf_t *lb_recipient = cont_loose_stock.new_component<gui_label_buf_t>();
				lb_recipient->buf().append(recipient);
				lb_recipient->set_color(SYSCOL_TEXT_INACTIVE);
				lb_recipient->update();
			}
			loose_stock_rows.append(row);

			button_t *bt_use = cont_loose_stock.new_component<button_t>();
			bt_use->init(button_t::roundbox, have_slot ? "Add as alternative" : "Attach at end");
			bt_use->set_tooltip(translator::translate(have_slot
				? "Add this vehicle type as another alternative of the selected position."
				: "Add a new position with this vehicle type at the end of the order."));
			bt_use->add_listener(this);
			loose_stock_types.append(v->get_desc());
			loose_stock_use_buttons.append(bt_use);

			button_t *bt_change = cont_loose_stock.new_component<button_t>();
			bt_change->init(button_t::roundbox, "Change to this type");
			bt_change->set_tooltip(translator::translate("Replace the selected position's vehicle types with this type. The position keeps its Replace, optional and load settings."));
			bt_change->enable(have_slot);
			bt_change->add_listener(this);
			loose_stock_change_buttons.append(bt_change);
		}
	}
	if (!have_vehicle)
	{
		cont_loose_stock.new_component<gui_label_t>("No loose vehicles at this stop.")->set_color(SYSCOL_TEXT_INACTIVE);
		for (uint8 i = 0; i < 5; i++)
		{
			cont_loose_stock.new_component<gui_empty_t>();
		}
		cont_loose_stock.new_component<gui_label_t>("Vehicles left here by an order, or carried here by a consist that lays over at this stop, appear in this list.")->set_color(SYSCOL_TEXT_INACTIVE);
		for (uint8 i = 0; i < 5; i++)
		{
			cont_loose_stock.new_component<gui_empty_t>();
		}
	}
	bt_open_stop_vehicles = cont_loose_stock.new_component<button_t>();
	bt_open_stop_vehicles->init(button_t::roundbox, "Open stop vehicles tab");
	bt_open_stop_vehicles->set_tooltip(translator::translate("Open the stop's Vehicles tab in the station window, where the Recipient of several vehicles can be changed at once."));
	bt_open_stop_vehicles->add_listener(this);
	for (uint8 i = 0; i < 5; i++)
	{
		cont_loose_stock.new_component<gui_empty_t>();
	}
	cont_loose_stock.set_size(cont_loose_stock.get_min_size());
}


void consist_order_frame_t::set_loose_vehicle_recipient(convoihandle_t donor, uint8 index, uint16 recipient_id, uint8 flags)
{
	// The same validation as gui_halt_loose_vehicles_t::apply_recipient: the
	// tool command only applies to a laid-over consist, and only the player's
	// own vehicles may be edited here.
	if (!donor.is_bound() || index >= donor->get_vehicle_count()
		|| donor->get_state() != convoi_t::LAYOVER || donor->get_owner() != player)
	{
		return;
	}
	cbuffer_t extra;
	extra.printf("%u,%u,%u", (unsigned int)index, (unsigned int)recipient_id, (unsigned int)flags);
	donor->call_convoi_tool('r', extra);
	loose_stock_signature = 0xFFFFFFFF;
}


void consist_order_frame_t::use_loose_stock_type(const vehicle_desc_t *desc)
{
	if (desc == NULL)
	{
		return;
	}
	// Fill-first rule as in attach_operation: no add into an empty order
	// may silently drop the rest of the arriving formation. The pre-fill
	// selection governs: on an empty order there was no selected slot, so
	// the type becomes a new slot after the filled list, not an alternative
	// on the slot the fill selected.
	const bool filled = order.get_count() == 0 && representative_convoy.is_bound();
	if (filled)
	{
		fill_from_representative();
	}
	if (!filled && selected_operation_slot >= 0 && (uint32)selected_operation_slot < order.get_count())
	{
		if (order.append_vehicle_at((uint32)selected_operation_slot, desc))
		{
			order.touch();
		}
	}
	else
	{
		consist_order_element_t elem;
		elem.append_vehicle(desc);
		order.insert_at(order.get_count(), elem);
		order.touch();
		set_primary_slot((sint16)(order.get_count() - 1));
	}
	init_input_value_range();
	// The position box follows the selection, as in attach_operation.
	numimp_append_target.set_value(selected_operation_slot >= 0 ? selected_operation_slot + 1 : order.get_count() + 1);
	sync_picker_marker();
	cont_order_overview.mark_selection_dirty();
	update_operation_bar();
	update_order_check();
	reset_order_min_windowsize();
	resize(scr_size(0,0));
}


// Change to this type: the selected slot demands only the chosen type and
// keeps its Replace Flag, optional flag and load requirement (taken from the
// first alternative). The category is reset to the wildcard before appending
// so append_vehicle refixes it from the new type: a retype across goods
// categories works, and nothing about the verb is specific to locomotives.
void consist_order_frame_t::change_slot_to_type(const vehicle_desc_t *desc)
{
	if (desc == NULL || selected_operation_slot < 0 || (uint32)selected_operation_slot >= order.get_count()) {
		return;
	}
	consist_order_element_t &elem = order.access_order((uint32)selected_operation_slot);
	const uint8 load = elem.get_count() > 0 ? elem.get_vehicle_description(0).load_requirement : (uint8)vehicle_description_element::load_any;
	elem.clear_vehicles();
	elem.set_catg_index(consist_order_element_t::any_catg_index);
	elem.append_vehicle(desc);
	elem.access_vehicle_description(0).load_requirement = load;
	order.touch();
	cont_order_overview.mark_selection_dirty();
	update_operation_bar();
	update_order_check();
	init_input_value_range();
	reset_order_min_windowsize();
	resize(scr_size(0,0));
}


// gui_textarea_t sizes itself to its longest line and does not wrap, so a
// dynamic sentence (type names, recipient names) is wrapped here at a fixed
// width before it reaches the buffer the textarea draws.
static void append_wrapped(cbuffer_t &buf, const char *text, scr_coord_val max_width)
{
	cbuffer_t line;
	while (*text != '\0') {
		const char *space = strchr(text, ' ');
		const size_t len = space != NULL ? (size_t)(space - text) : strlen(text);
		cbuffer_t candidate;
		candidate.append(line.get_str());
		if (line.len() > 0) {
			candidate.append(" ");
		}
		candidate.append(text, len);
		if (line.len() > 0 && display_calc_proportional_string_len_width(candidate.get_str(), candidate.len()) > max_width) {
			buf.append(line.get_str());
			buf.append("\n");
			line.clear();
			line.append(text, len);
		}
		else {
			line.clear();
			line.append(candidate.get_str());
		}
		text += len + (space != NULL ? 1 : 0);
	}
	if (line.len() > 0) {
		buf.append(line.get_str());
	}
}


// The Departure Preview: each order position read against the arriving
// formation as kept (the arriving vehicle fits and Replace is off), replaced
// (Replace on), exchanged (the arriving vehicle does not fit) or added (no
// arriving vehicle there). The tooltip names the first candidate the
// runtime's priority order would find - alternatives in order, the consist's
// other positions before the stop's laid-over pool - or states that none is
// at the stop yet, in warning colour. Under the strip, one sentence states
// what the order leaves here and for whom, and one line per alternating
// Replace slot (Replace with two specific-type alternatives) states the
// alternation and its one-spare precondition.
bool consist_order_frame_t::update_departure_preview()
{
	uint32 signature = order.get_mod_count() * 33u + order.get_count();
	for (uint32 i = 0; i < order.get_count(); i++) {
		// Adding an alternative does not bump mod_count.
		signature = signature * 33u + order.get_order(i).get_count();
	}
	const uint8 arriving_count = representative_convoy.is_bound() ? representative_convoy->get_vehicle_count() : 0;
	signature = signature * 33u + (representative_convoy.is_bound() ? representative_convoy.get_id() : 0);
	for (uint8 i = 0; i < arriving_count; i++) {
		signature = signature * 33u + (uint32)(uintptr_t)representative_convoy->get_vehicle(i)->get_desc();
		signature = signature * 33u + representative_convoy->get_vehicle(i)->get_total_cargo();
	}
	signature = signature * 33u + (halt.is_bound() ? halt.get_id() : 0);
	if (halt.is_bound()) {
		for (auto cnv : halt->get_laid_over()) {
			if (!cnv.is_bound() || cnv == representative_convoy) {
				continue;
			}
			signature = signature * 33u + cnv.get_id();
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++) {
				signature = signature * 33u + (uint32)(uintptr_t)cnv->get_vehicle(i)->get_desc();
				signature = signature * 33u + cnv->get_vehicle(i)->get_total_cargo();
			}
		}
	}
	if (signature == departure_signature) {
		return false;
	}
	departure_signature = signature;

	for (auto tip : departure_tooltips) {
		delete tip;
	}
	departure_tooltips.clear();
	cont_departure_preview.remove_all();
	departure_buf.clear();

	const uint32 count = order.get_count();
	lb_departure_preview.set_visible(count > 0);
	scrollx_departure.set_visible(count > 0);
	if (count == 0) {
		cont_departure_preview.set_size(scr_size(0, 0));
		return true;
	}

	cont_departure_preview.set_table_layout(count, 2);
	cont_departure_preview.set_alignment(ALIGN_CENTER_H | ALIGN_TOP);
	cont_departure_preview.set_spacing(scr_size(2, 0));
	vector_tpl<char> letters;
	vector_tpl<PIXVAL> letter_colours;
	cbuffer_t left_types;
	uint32 left_count = 0;
	for (uint32 i = 0; i < count; i++) {
		const consist_order_element_t &elem = order.get_order(i);
		vehicle_t *arriving = i < arriving_count ? representative_convoy->get_vehicle(i) : NULL;
		bool fits = false;
		if (arriving != NULL) {
			for (uint32 alt = 0; alt < elem.get_count(); alt++) {
				if (arriving->matches_consist_order_element(elem, alt)) {
					fits = true;
					break;
				}
			}
		}
		const bool kept = arriving != NULL && fits && !elem.is_replace();
		char letter;
		const char *state_text;
		if (kept) {
			letter = 'K';
			state_text = "Kept: the arriving vehicle already fits this position.";
		}
		else if (elem.is_replace()) {
			letter = 'R';
			state_text = "Replaced: this position never keeps the arriving vehicle.";
		}
		else if (arriving == NULL) {
			letter = 'A';
			state_text = "Added: the arriving formation has no vehicle at this position.";
		}
		else {
			letter = 'E';
			state_text = "Exchanged: the arriving vehicle does not fit this position.";
		}
		PIXVAL letter_colour = SYSCOL_TEXT;
		const vehicle_desc_t *shown = kept ? arriving->get_desc() : NULL;
		cbuffer_t *tip = new cbuffer_t();
		tip->append(translator::translate(state_text));
		if (!kept) {
			const vehicle_t *candidate = NULL;
			convoihandle_t source;
			uint8 source_pos = 0;
			bool from_self = false;
			for (uint32 alt = 0; alt < elem.get_count() && candidate == NULL; alt++) {
				for (uint8 j = 0; j < arriving_count; j++) {
					if (j == i) {
						continue;
					}
					vehicle_t *v = representative_convoy->get_vehicle(j);
					if (v->matches_consist_order_element(elem, alt)) {
						candidate = v;
						from_self = true;
						source_pos = j;
						break;
					}
				}
				if (candidate == NULL && halt.is_bound()) {
					for (auto cnv : halt->get_laid_over()) {
						if (!cnv.is_bound() || cnv == representative_convoy) {
							continue;
						}
						for (uint8 j = 0; j < cnv->get_vehicle_count(); j++) {
							vehicle_t *v = cnv->get_vehicle(j);
							if (v->matches_consist_order_element(elem, alt)) {
								candidate = v;
								source = cnv;
								break;
							}
						}
						if (candidate != NULL) {
							break;
						}
					}
				}
			}
			tip->append(" ");
			if (candidate != NULL) {
				shown = candidate->get_desc();
				if (from_self) {
					tip->printf(translator::translate("First match for this position: position %u of this consist."), source_pos + 1);
				}
				else {
					tip->printf(translator::translate("First match for this position: %s at this stop."), source->get_name());
				}
			}
			else {
				// No candidate here: show the first alternative's type where
				// one is named (a rule-only slot has no type image yet).
				if (elem.get_count() > 0) {
					shown = elem.get_vehicle_description(0).specific_vehicle;
				}
				tip->append(translator::translate("Not at this stop yet."));
				letter_colour = COL_WARNING;
			}
		}
		if (shown != NULL) {
			tip->append(" ");
			tip->append(translator::translate(shown->get_name()));
		}
		gui_image_t *img = cont_departure_preview.new_component<gui_image_t>(shown != NULL ? shown->get_image_id(ribi_t::dir_southwest, goods_manager_t::none) : IMG_EMPTY, player->get_player_nr(), ALIGN_CENTER_H, true);
		img->set_tooltip(tip->get_str());
		departure_tooltips.append(tip);
		letters.append(letter);
		letter_colours.append(letter_colour);
		if (!kept && arriving != NULL) {
			if (left_count > 0) {
				left_types.append(", ");
			}
			left_types.append(translator::translate(arriving->get_desc()->get_name()));
			left_count++;
		}
	}
	// Arriving vehicles beyond the order's length are left here too.
	for (uint32 i = count; i < arriving_count; i++) {
		if (left_count > 0) {
			left_types.append(", ");
		}
		left_types.append(translator::translate(representative_convoy->get_vehicle(i)->get_desc()->get_name()));
		left_count++;
	}
	for (uint32 i = 0; i < count; i++) {
		gui_label_buf_t *lb = cont_departure_preview.new_component<gui_label_buf_t>(letter_colours[i], gui_label_t::centered);
		lb->buf().printf("%c", letters[i]);
		lb->set_tooltip(departure_tooltips[i]->get_str());
		lb->update();
	}
	cont_departure_preview.set_size(cont_departure_preview.get_min_size());

	if (left_count > 0) {
		cbuffer_t recipient;
		if (order.is_available_to_any()) {
			recipient.append(translator::translate("Any line or consist"));
		}
		else if (!order.is_available_to_same()) {
			if (order.get_available_to_is_convoy()) {
				convoihandle_t c;
				c.set_id(order.get_available_to_id());
				if (c.is_bound()) {
					recipient.printf("%s: %s", translator::translate("Consist"), c->get_name());
				}
			}
			else {
				linehandle_t l;
				l.set_id(order.get_available_to_id());
				if (l.is_bound()) {
					recipient.printf("%s: %s", translator::translate("Line"), l->get_name());
				}
			}
		}
		if (recipient.len() == 0) {
			// Same, or a stored named recipient that no longer exists:
			// update_leftover_selection reverts that to Same.
			recipient.append(translator::translate("Same line or consist"));
		}
		cbuffer_t sentence;
		sentence.printf(translator::translate("Leaves %s here for %s."), (const char *)left_types, (const char *)recipient);
		append_wrapped(departure_buf, sentence.get_str(), 480);
	}
	for (uint32 i = 0; i < count; i++) {
		const consist_order_element_t &elem = order.get_order(i);
		if (!elem.is_replace() || elem.get_count() != 2) {
			continue;
		}
		const vehicle_desc_t *a = elem.get_vehicle_description(0).specific_vehicle;
		const vehicle_desc_t *b = elem.get_vehicle_description(1).specific_vehicle;
		if (a == NULL || b == NULL) {
			continue;
		}
		if (departure_buf.len() > 0) {
			departure_buf.append("\n");
		}
		cbuffer_t sentence;
		sentence.printf(translator::translate("Position %u alternates between %s and %s: each visit takes the type the consist does not already have. This works only while exactly one spare waits here and only this consist uses this position."),
			i + 1, translator::translate(a->get_name()), translator::translate(b->get_name()));
		append_wrapped(departure_buf, sentence.get_str(), 480);
	}
	return true;
}

void consist_order_frame_t::init_input_value_range()
{
	numimp_append_target.enable(!(edit_action_selector.get_selection() == 1 && !order.get_count()));
	const bool is_append_mode = (edit_action_selector.get_selection() == 0);
	const uint32 max_vehicles = is_append_mode ? order.get_count() + 1 : max(1, order.get_count());
	if (numimp_append_target.get_value()>=max_vehicles) {
		cont_order_overview.set_selected_index(is_append_mode ? max_vehicles : -max_vehicles);
		numimp_append_target.set_value(max_vehicles);
	}
	numimp_append_target.set_limits(1, (sint32)max_vehicles);
}


void consist_order_frame_t::reset_order_min_windowsize()
{
	reset_min_windowsize();
	// The horizontal scrollbar takes its height out of the pane's viewport
	// (gui_scrollpane_t::set_size), but gui_scrollpane_t::get_min_size clamps
	// the pane minimum DOWN to the content minimum and never above it, so
	// the reservation must live in the window minimum: without it the cards'
	// bottom row sits one scrollbar height below the viewport and needs
	// vertical scrolling even on an unclamped screen.
	if (scroll_order.is_scroll_x_visible()) {
		set_min_windowsize(get_min_windowsize() + scr_size(0, D_SCROLLBAR_HEIGHT));
	}
}


void consist_order_frame_t::draw(scr_coord pos, scr_size size)
{
	if (player != welt->get_active_player() || !schedule->get_count()) { destroy_win(this); }
	// The cards finish sizing on their first draw, after init_table measured
	// them, so the order pane's minimum follows its content here; a
	// construction-time cap alone clips the cards' last row.
	const scr_coord_val order_cap = max(order_pane_min_floor, cont_order.get_min_size().h);
	const bool order_xbar = scroll_order.is_scroll_x_visible();
	if (order_cap != order_pane_cap || order_xbar != order_pane_xbar) {
		order_pane_cap = order_cap;
		order_pane_xbar = order_xbar;
		scroll_order.set_max_height(order_cap);
		reset_order_min_windowsize();
		resize(scr_size(0,0));
	}
	// Cheap when nothing changed; keeps the verdict in step with edits that do
	// not change the element count.
	if (update_order_check())
	{
		reset_order_min_windowsize();
		resize(scr_size(0,0));
	}
	if( schedule->get_count() != old_entry_count ) {
		init_input_value_range();
		update();
	}
	else if (order.get_count() != old_order_count || order.get_mod_count() != old_order_mod_count) {
		build_vehicle_list();
		init_input_value_range();
		// Rebuild the overview synchronously: it would otherwise rebuild inside
		// its own draw below, after this frame's resize, leaving grown content
		// permanently overflowing (overlapping rows/buttons).
		cont_order_overview.init_table();
		update_operation_bar();
		reset_order_min_windowsize();
		resize(scr_size(0,0));
	}
	update_representative();
	update_loose_stock();
	if (update_departure_preview())
	{
		reset_order_min_windowsize();
		resize(scr_size(0,0));
	}
	gui_frame_t::draw(pos, size);
}


bool consist_order_frame_t::infowin_event(const event_t *ev)
{
	if (ev->ev_class == INFOWIN && ev->ev_code == WIN_CLOSE) {
		// The editor edits this window's working copy; it must not outlive it.
		destroy_win(magic_consist_rule_editor);
		save_order();
		return false;
	}
	return gui_frame_t::infowin_event(ev);
}


bool consist_order_frame_t::action_triggered(gui_action_creator_t *comp, value_t v)
{
	// [OPERATIONS]
	if (comp == &bt_fill_from_representative) {
		fill_from_representative();
		return true;
	}
	else if (comp == &bt_replace_operation) {
		toggle_replace_operation();
		return true;
	}
	else if (comp == &bt_attach_operation) {
		attach_operation();
		return true;
	}
	else if (comp == &bt_detach_operation) {
		detach_operation();
		return true;
	}
	else if (comp == &bt_clear_selection) {
		set_primary_slot(-1);
		cont_order_overview.mark_selection_dirty();
		numimp_append_target.set_value(order.get_count() + 1);
		sync_picker_marker();
		update_operation_bar();
		update_order_check();
		return true;
	}
	else if (comp == &arriving_formation) {
		// Clicking a vehicle image is the edit gesture: an empty order is
		// filled from the arriving formation first, then the clicked
		// position is selected. A position beyond the order's length (the
		// order can differ from the arriving formation) is ignored by
		// select_operation_slot.
		if (order.get_count() == 0) {
			fill_from_representative();
		}
		select_operation_slot((uint32)v.i);
		return true;
	}
	else if (comp == &representative_selector) {
		update_representative();
		return true;
	}
	// [CONVOY COPIER]
	if( comp==&scl_convoys  &&  own_convoys.get_count() ) {
		scl_convoys.get_selection();
		convoy_scrollitem_t *item = (convoy_scrollitem_t*)scl_convoys.get_element(v.i);
		selected_convoy = item->get_convoy();
		update_convoy_info();
		update_operation_bar();
		update_order_check();
	}
	else if( comp==&bt_filter_halt_convoy ){
		bt_filter_halt_convoy.pressed ^= 1;
		if( bt_filter_halt_convoy.pressed ) {
			bt_filter_line_convoy.pressed = false;
		}
		build_vehicle_list();
	}
	else if( comp==&bt_filter_line_convoy){
		bt_filter_line_convoy.pressed ^= 1;
		if( bt_filter_line_convoy.pressed ) {
			bt_filter_halt_convoy.pressed = false;
		}
		build_vehicle_list();
	}
	else if( comp==&bt_filter_single_vehicle ){
		bt_filter_single_vehicle.pressed = !bt_filter_single_vehicle.pressed;
		build_vehicle_list();
	}
	else if( comp==&bt_show_hide_convoy_filter ) {
		lb_open_convoy_filter.set_visible(!lb_open_convoy_filter.is_visible());
		cont_convoy_filter.set_visible(!lb_open_convoy_filter.is_visible());
		bt_show_hide_convoy_filter.set_text(lb_open_convoy_filter.is_visible() ? "+" : "-");

	}
	else if( comp==&bt_sort_order_cnv ) {
		consist_scrollitem_t::sortreverse = !consist_scrollitem_t::sortreverse;
		bt_sort_order_cnv.pressed = consist_scrollitem_t::sortreverse;
		// refresh() re-sorts; the selection travels with its row.
		scl_convoys.refresh();
	}
	else if( comp==&cc_sortedby ) {
		consist_scrollitem_t::sort_mode = v.i;
		scl_convoys.refresh();
	}
	else if( comp==&name_filter_input ) {
		build_vehicle_list();
	}
	else if( comp==&depot_filter ) {
		const depot_filter_scrollitem_t *item = dynamic_cast<const depot_filter_scrollitem_t*>(depot_filter.get_element(v.i));
		filter_home_depot = item ? item->get_depot_pos() : koord3d::invalid;
		build_vehicle_list();
	}
	else if(  comp==&bt_copy_convoy  ) {
		if( !selected_convoy.is_bound() ) {
			create_win(new news_img("No valid convoy selected!"), w_time_delete, magic_none);
		}
		else {
			order.set_convoy_order(selected_convoy);
		}
		init_input_value_range();
		edit_action_selector.set_selection(0);
		numimp_append_target.set_value(order.get_count()+1);
		cont_order_overview.set_selected_index(order.get_count() + 1);
	}
	else if(  comp==&bt_convoy_detail  ) {
		if (selected_convoy.is_bound()) {
			create_win({ 20, 20 }, new convoi_detail_t(selected_convoy), w_info, magic_convoi_detail + selected_convoy.get_id());
		}
		return true;
	}
	else if( comp==&freight_type_c ) {
		const int selection_temp = freight_type_c.get_selection();
		if (selection_temp == freight_type_c.count_elements()-1) {
			filter_catg = goods_manager_t::INDEX_NONE;
		}
		else {
			switch( selection_temp )
			{
				case 0:
					filter_catg = 255; // all
					break;
				case 1:
					filter_catg = goods_manager_t::INDEX_PAS;
					break;
				case 2:
					filter_catg = goods_manager_t::INDEX_MAIL;
					break;
				default:
					filter_catg = freight_type_c.get_selection();
					break;
			}
		}
		build_vehicle_list();
	}
	// [VEHICLE PICKER]
	else if( comp==&scl_vehicles ) {
		scl_vehicles.get_selection();
		vehicle_scrollitem_t *item = (vehicle_scrollitem_t*)scl_vehicles.get_element(v.i);
		selected_vehicle = item->get_vehicle();
		if( selected_vehicle==NULL ) {
			bt_add_vehicle.disable();
			bt_change_to_type.disable();
		}
		else {
			open_vehicle_detail(selected_vehicle);
			bt_add_vehicle.enable();
			bt_change_to_type.enable(selected_operation_slot >= 0 && (uint32)selected_operation_slot < order.get_count());
		}
		cont_picker_frame.set_size(cont_picker_frame.get_min_size());
		// adjust the size if the tab is open
		if (tabs.get_active_tab_index() == 2) {
			reset_order_min_windowsize();
			resize(scr_size(0,0));
		}
	}
	else if( comp==&vp_sortedby ) {
		vehicle_scrollitem_t::sort_mode = v.i;
		scl_vehicles.refresh();
	}
	else if( comp==&bt_sort_order_veh ) {
		vehicle_scrollitem_t::sortreverse = !vehicle_scrollitem_t::sortreverse;
		scl_vehicles.refresh();
		bt_sort_order_veh.pressed = vehicle_scrollitem_t::sortreverse;
	}
	else if( comp==&bt_connectable_vehicle_filter ) {
		bt_connectable_vehicle_filter.pressed ^= 1;
		build_vehicle_list();
	}
	else if( comp==&bt_outdated ) {
		bt_outdated.pressed ^= 1;
		build_vehicle_list();
	}
	else if( comp==&bt_obsolete ) {
		bt_obsolete.pressed ^= 1;
		build_vehicle_list();
	}
	else if(comp==&bt_show_unidirectional ) {
		bt_show_unidirectional.pressed ^= 1;
		build_vehicle_list();
	}
	else if( comp==&bt_show_powered || comp==&bt_show_unpowered || comp==&engine_filter ) {
		// square_automatic buttons already flipped pressed; combos report selection.
		build_vehicle_list();
	}
	else if( comp==&numimp_append_target ) {
		build_vehicle_list();
		const sint32 value = numimp_append_target.get_value();
		cont_order_overview.set_selected_index((edit_action_selector.get_selection()==0) ? value : -value);
	}
	else if(  comp==&edit_action_selector  ) {
		init_input_value_range();
		// The append target decides the slot-category gate in the list.
		build_vehicle_list();
		const sint32 value = numimp_append_target.get_value();
		cont_order_overview.set_selected_index((edit_action_selector.get_selection()==0) ? value : -value);
	}
	else if( comp==&bt_add_vehicle ) {
		if (!selected_vehicle) {
			create_win(new news_img("No vehicle selected!"), w_time_delete, magic_none);
			return true;
		}
		uint32 append_target_index = (uint32)numimp_append_target.get_value();
		if (append_target_index<1 || append_target_index > order.get_count()+1) {
			append_target_index=order.get_count();
		}

		if (edit_action_selector.get_selection()==0 || !order.get_count()) {
			// add consist_order_element_t at certain position
			consist_order_element_t new_elem;
			new_elem.append_vehicle(selected_vehicle);
			order.insert_at(append_target_index-1, new_elem);
			const sint32 new_index = max(2, append_target_index + 1);
			numimp_append_target.set_value(new_index);
			cont_order_overview.set_selected_index((edit_action_selector.get_selection() == 0) ? new_index : -new_index);
		}
		else {
			// append the vehicle as a vehicle description element
			if (order.append_vehicle_at(append_target_index-1, selected_vehicle)) {
				order.touch();
			}
		}

		init_input_value_range();
	}
	else if( comp==&bt_add_rule_slot ) {
		uint32 append_target_index = (uint32)numimp_append_target.get_value();
		if (append_target_index<1 || append_target_index > order.get_count()+1) {
			append_target_index=order.get_count()+1;
		}
		consist_order_element_t new_elem;
		new_elem.append_rule();
		new_elem.set_catg_index(consist_order_element_t::any_catg_index);
		order.insert_at(append_target_index-1, new_elem);
		order.touch();
		init_input_value_range();
		open_rule_editor(&order, append_target_index-1, 0);
	}
	else if( comp==&bt_change_to_type ) {
		change_slot_to_type(selected_vehicle);
	}
	// [LEFTOVER VEHICLES]
	else if (comp == &bt_leftover_same) {
		order.set_available_to_same();
		order.touch();
		update_leftover_selection();
	}
	else if (comp == &bt_leftover_any) {
		order.set_available_to_any();
		order.touch();
		update_leftover_selection();
	}
	else if (comp == &bt_leftover_pick) {
		if (halt.is_bound()) {
			create_win(new fleet_picker_frame_t(
				new leftover_recipient_picker_model_t(this, player, halt, schedule->get_waytype(),
					order.get_available_to_id(), order.get_available_to_is_convoy()), false),
				w_info, magic_none);
		}
	}
	// [LOOSE STOCK]
	for (uint32 i = 0; i < loose_stock_use_buttons.get_count(); i++) {
		if (comp == loose_stock_use_buttons[i]) {
			use_loose_stock_type(loose_stock_types[i]);
			return true;
		}
	}
	for (uint32 i = 0; i < loose_stock_change_buttons.get_count(); i++) {
		if (comp == loose_stock_change_buttons[i]) {
			change_slot_to_type(loose_stock_types[i]);
			return true;
		}
	}
	for (uint32 i = 0; i < loose_stock_rows.get_count(); i++) {
		const loose_stock_row_t &row = loose_stock_rows[i];
		if (row.recipient_selector == NULL || comp != row.recipient_selector) {
			continue;
		}
		if (!row.donor.is_bound() || row.index >= row.donor->get_vehicle_count()) {
			return true;
		}
		vehicle_t *const v = row.donor->get_vehicle(row.index);
		const uint8 convoy_flag = v->get_loose_recipient_is_convoy() ? (uint8)vehicle_t::loose_recipient_is_convoy : 0;
		const sint32 sel = row.recipient_selector->get_selection();
		if (sel == 0) {
			set_loose_vehicle_recipient(row.donor, row.index, v->get_loose_recipient_id(), convoy_flag | (uint8)vehicle_t::loose_recipient_is_same);
		}
		else if (sel == 1) {
			set_loose_vehicle_recipient(row.donor, row.index, v->get_loose_recipient_id(), convoy_flag | (uint8)vehicle_t::loose_recipient_is_any);
		}
		else if (sel == 2 && schedule) {
			create_win(new fleet_picker_frame_t(
				new leftover_recipient_picker_model_t(this, player, halt, schedule->get_waytype(),
					v->get_loose_recipient_id(), v->get_loose_recipient_is_convoy(), row.donor, row.index), false),
				w_info, magic_none);
			// The combo returns to the entry showing the vehicle's current
			// recipient; a named pick arrives through the picker's report.
			const sint32 current = v->is_loose_recipient_any() ? 1 : (v->get_loose_recipient_is_same() ? 0 : 3);
			row.recipient_selector->set_selection(current);
		}
		return true;
	}
	if (comp == bt_open_stop_vehicles) {
		if (halt.is_bound()) {
			halt_detail_t *w = dynamic_cast<halt_detail_t*>(win_get_magic(magic_halt_detail + halt.get_id()));
			if (w == NULL) {
				w = new halt_detail_t(halt);
				create_win(w, w_info, magic_halt_detail + halt.get_id());
			}
			else {
				top_win(w);
			}
			w->show_vehicles_tab();
		}
		return true;
	}
	// others
	if (comp == &tabs) {
		if (tabs.get_active_tab_index() != 2) {
			cont_order_overview.set_selected_index(0);
		}
		else {
			const sint32 value = numimp_append_target.get_value();
			cont_order_overview.set_selected_index((edit_action_selector.get_selection() == 0) ? value : -value);
		}
	}
	resize(scr_size(0,0));
	return false;
}


// TODO: filter, consider connection
// v-shape filter, catg filter
// TODO: Consider vehicle reversal
// NOTE: The execution of consist orders entails, for reversed consists, de-reversing it, adding the new vehicle and then reversing it again.
void consist_order_frame_t::build_vehicle_list()
{
	// The halt filters list lines and consists registered at a halt. A depot
	// entry has no halt, so those filters cannot apply; the list then contains
	// the player's vehicles and consists without a halt filter.
	const bool search_only_halt_convoy = halt.is_bound() && bt_filter_halt_convoy.pressed;
	const bool search_only_line_convoy = halt.is_bound() && bt_filter_line_convoy.pressed;
	const bool search_only_appendable_vehicle = bt_connectable_vehicle_filter.pressed;

	own_vehicles.clear();
	scl_vehicles.clear_elements();
	const vehicle_desc_t *old_vehicle = selected_vehicle;
	selected_vehicle = NULL;
	scl_vehicles.set_selection(-1);

	own_convoys.clear();
	scl_convoys.clear_elements();
	scl_convoys.set_selection(-1);

	old_order_count = order.get_count();
	old_order_mod_count = order.get_mod_count();

	// Vehicles that have already been determined to be unconnectable
	slist_tpl<const vehicle_desc_t *>unconnectable_vehicles;
	uint32 append_target_index = min((uint32)numimp_append_target.get_value()-1, order.get_count());

	// list only own vehicles
	for (auto const cnv : world()->convoys()) {
		if((cnv->get_owner() == player || cnv->get_owner()->allows_access_to(player->get_player_nr()) && player->allows_access_to(cnv->get_owner()->get_player_nr())) && cnv->front()->get_waytype()==schedule->get_waytype())
		{
			// count own vehicle
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++) {
				const vehicle_desc_t *veh_type = cnv->get_vehicle(i)->get_desc();
				// filter
				if (is_filtered(veh_type)) continue;

				// serach for already own
				bool found = false;
				for (auto &own_veh : own_vehicles) {
					if (own_veh.veh_type == veh_type) {
						own_veh.count++;
						found = true;
						break;
					}
				}
				if (!found){
					// Exclude same vehicle
					if (edit_action_selector.get_selection() == 1 && order.get_count() && append_target_index < order.get_count()) {
						if(order.get_order(append_target_index).has_same_vehicle(veh_type)) {
							unconnectable_vehicles.append(veh_type);
							continue;
						}
					}

					if (search_only_appendable_vehicle) {
						// Check if appendable
						if (unconnectable_vehicles.is_contained(veh_type)) {
							continue;
						}
						// prev
						if (append_target_index==0 && edit_action_selector.get_selection() == 1) {
							if (!(veh_type->get_basic_constraint_prev()&vehicle_desc_t::can_be_head)) {
								unconnectable_vehicles.append(veh_type);
								continue;
							}
						}
						else if (append_target_index && !order.get_order(append_target_index-1).can_connect(veh_type, true)) {
							unconnectable_vehicles.append(veh_type);
							continue;
						}
						// next
						uint32 target_order = edit_action_selector.get_selection()==0 ? append_target_index : append_target_index+1;
						if (target_order<order.get_count()) {
							if (!order.get_order(target_order).can_connect(veh_type, false)) {
								unconnectable_vehicles.append(veh_type);
								continue;
							}
						}
						else if (edit_action_selector.get_selection() == 1) {
							if (!veh_type->can_lead(NULL)) {
								unconnectable_vehicles.append(veh_type);
								continue;
							}
						}
					}
					own_vehicle_t temp;
					temp.count = 1;
					temp.veh_type = veh_type;
					own_vehicles.append(temp);
				}
			}

			// append convoy
			if( bt_filter_single_vehicle.pressed  &&  cnv->get_vehicle_count()<2 ) {
				continue;
			}
			if (!search_only_halt_convoy && !search_only_line_convoy) {
				// filter
				if( filter_catg!=255  &&  filter_catg!=goods_manager_t::INDEX_NONE  &&  !cnv->get_goods_catg_index().is_contained(filter_catg) ) {
					continue;
				}
				if( is_convoy_filtered(cnv) ) {
					continue;
				}
				own_convoys.append(cnv);
			}
		}
	}

	// also count vehicles that stored at depots
	for( auto const depot : depot_t::get_depot_list() ) {
		if( depot->get_owner() == player ) {
			for( auto const veh : depot->get_vehicle_list() ) {
				const vehicle_desc_t *veh_type = veh->get_desc();
				// filter
				if (is_filtered(veh_type)) continue;

				// serach for already own
				bool found = false;
				for (auto &own_veh : own_vehicles) {
					if (own_veh.veh_type == veh_type) {
						own_veh.count++;
						found = true;
						break;
					}
				}
				if (!found){
					if (search_only_appendable_vehicle) {
						// Check if appendable
						if (unconnectable_vehicles.is_contained(veh_type)) {
							continue;
						}
						// prev
						if (append_target_index==1) {
							if (!veh_type->can_follow(NULL)) continue;
						}
						else if (append_target_index > 1 && append_target_index <= order.get_count()) {
							if (!order.get_order(append_target_index - 1).can_connect(veh_type, false)) {
								unconnectable_vehicles.append(veh_type);
								continue;
							}
						}
						// next
						if (edit_action_selector.get_selection() == 0) {
							if (append_target_index >= order.get_count()) {
								if (!veh_type->can_lead(NULL)) continue;
							}
							else if (!order.get_order(append_target_index-1).can_connect(veh_type)) {
								unconnectable_vehicles.append(veh_type);
								continue;
							}
						}
						else if (edit_action_selector.get_selection() == 1) {
							if (append_target_index >= order.get_count()-1) {
								if (!veh_type->can_lead(NULL)) continue;
							}
							else if (!order.get_order(append_target_index).can_connect(veh_type)) {
								unconnectable_vehicles.append(veh_type);
								continue;
							}
						}
					}
					own_vehicle_t temp;
					temp.count = 1;
					temp.veh_type = veh_type;
					own_vehicles.append(temp);
				}
			}
		}
	}

	if( search_only_halt_convoy || search_only_line_convoy ) {
		// halt line
		for (uint32 i=0; i < halt->registered_lines.get_count(); ++i) {
			const linehandle_t line = halt->registered_lines[i];
			if( line->get_owner()==player  &&  line->get_schedule()->get_waytype()==schedule->get_waytype() ) {
				if (search_only_line_convoy && !schedule->matches(world(),line->get_schedule())) {
					continue;
				}
				for( uint32 j=0; j < line->count_convoys(); ++j ) {
					convoihandle_t const cnv = line->get_convoy(j);
					if (cnv->in_depot()) {
						continue;
					}
					// filter
					if( filter_catg!=255  &&  filter_catg != goods_manager_t::INDEX_NONE && !cnv->get_goods_catg_index().is_contained(filter_catg)) {
						continue;
					}
					if( bt_filter_single_vehicle.pressed  &&  cnv->get_vehicle_count()<2 ) {
						continue;
					}
					if( is_convoy_filtered(cnv) ) {
						continue;
					}
					// Exclude convoys consisting of the same vehicle in the same line
					bool alredey_append = false;
					uint8 k = j;
					while (k > 0 && !alredey_append) {
						--k;
						if (cnv->has_same_vehicles(line->get_convoy(k))) {
							alredey_append=true;
						}
					}
					if (alredey_append) {
						continue;
					}
					own_convoys.append(cnv);
				}
			}
		}
	}
	if (search_only_halt_convoy) {
		// halt convoy
		for (uint32 i=0; i < halt->registered_convoys.get_count(); ++i) {
			const convoihandle_t cnv = halt->registered_convoys[i];
			if( cnv->get_owner()==player  &&cnv->front()->get_waytype()==schedule->get_waytype() ) {
				// filter
				if( filter_catg!=255  &&  filter_catg!=goods_manager_t::INDEX_NONE  &&  !cnv->get_goods_catg_index().is_contained(filter_catg) ) {
					continue;
				}
				if( is_convoy_filtered(cnv) ) {
					continue;
				}
				own_convoys.append(cnv);
			}
		}
	}

	// update selector
	for (auto &own_veh : own_vehicles) {
		if (own_veh.veh_type == old_vehicle) {
			selected_vehicle = old_vehicle;
		}
		scl_vehicles.new_component<vehicle_scrollitem_t>(own_veh);
		if (own_veh.veh_type == selected_vehicle) {
			// reselect
			scl_vehicles.set_selection(scl_vehicles.get_count()-1);
		}
	}
	if( !own_vehicles.get_count() ) {
		scl_vehicles.new_component<vehicle_scrollitem_t>(own_vehicle_t());
	}
	// NOTE: list refresh (sort + margins + scroll reset) happens once at the
	// end of this function via refresh(), after both lists are filled.
	if (!selected_vehicle) {
		// close vehicle details
		destroy_win(magic_vehicle_detail_for_consist_order);
	}

	bool found=false;
	for (auto &own_cnv : own_convoys) {
		scl_convoys.new_component<consist_scrollitem_t>(own_cnv, false);
		// select the same one again
		if (selected_convoy==own_cnv) {
			scl_convoys.set_selection(scl_convoys.get_count()-1);
			found = true;
		}
	}
	if (!own_convoys.get_count()) {
		scl_convoys.new_component<consist_scrollitem_t>(convoihandle_t(), false);
	}
	// Reset the containers to the current content and restart at the top;
	// without the reset the convoy container keeps a stale (taller) size after
	// filtering down, and without the scroll reset stale offsets push rows down.
	scl_vehicles.refresh();
	scl_convoys.refresh();
	if (!found) {
		// The selected one has been lost from the list. So turn off the display as well. Otherwise the execute button will cause confusion.
		selected_convoy = convoihandle_t();
	}
	update_convoy_info();
	reset_order_min_windowsize();
	resize(scr_size(0,0));
}


bool consist_order_frame_t::is_filtered(const vehicle_desc_t *veh_type)
{
	const int filter_engine_type = engine_filter.get_selection();
	// Appending an alternative to an existing slot (append_vde mode): the
	// slot's category is fixed by its first alternative, so only vehicles of
	// that category qualify (consist_order_element_t::append_vehicle refuses
	// the rest). The wildcard category and an empty slot accept anything.
	if (edit_action_selector.get_selection() == 1 && order.get_count()) {
		const uint32 target = min((uint32)numimp_append_target.get_value()-1, order.get_count());
		if (target < order.get_count()) {
			const consist_order_element_t &slot = order.get_order(target);
			if (slot.get_count() && slot.get_catg_index() != consist_order_element_t::any_catg_index
				&& veh_type->get_freight_type()->get_catg_index() != slot.get_catg_index()) {
				return true;
			}
		}
	}
	if (filter_catg != 255 && veh_type->get_freight_type()->get_catg_index() != filter_catg) {
		return true;
	}
	// Inclusive pair, consistent with the outdated/obsolete toggles below:
	// an unchecked class is hidden; both off shows nothing.
	if (!bt_show_powered.pressed && veh_type->get_power()) {
		return true;
	}
	else if (!bt_show_unpowered.pressed && !veh_type->get_power()) {
		return true;
	}
	if (filter_engine_type > 0 && (uint8)veh_type->get_engine_type() != filter_engine_type - 1) {
		return true;
	}
	if (!bt_outdated.pressed && veh_type->get_vehicle_status_color() == SYSCOL_OUT_OF_PRODUCTION) {
		return true;
	}
	if (!bt_obsolete.pressed && veh_type->get_vehicle_status_color() == SYSCOL_OBSOLETE) {
		return true;
	}
	if (!bt_show_unidirectional.pressed && !veh_type->is_bidirectional()) {
		return true;
	}

	return false;
}


// Consist-copier filters: the name substring and the home-depot dropdown.
// The stop/line/single-vehicle toggles are checked at their own append sites.
bool consist_order_frame_t::is_convoy_filtered(convoihandle_t cnv)
{
	if( name_filter[0] != 0  &&  !utf8caseutf8(cnv->get_name(), name_filter) ) {
		return true;
	}
	if( filter_home_depot != koord3d::invalid  &&  cnv->get_home_depot() != filter_home_depot ) {
		return true;
	}
	return false;
}

// Show the stored leftover-vehicle recipient. A named line or consist is
// checked against the halt and way type on first display and reverted to the
// default when it no longer calls at the stop. Called on open/retarget, after
// the entry changes, and after a recipient choice; never from draw().
void consist_order_frame_t::update_leftover_selection()
{
	bool named_valid = false;
	linehandle_t named_line;
	convoihandle_t named_convoy;
	if (!order.is_available_to_same() && !order.is_available_to_any()) {
		const uint16 recipient_id = order.get_available_to_id();
		const bool recipient_is_convoy = order.get_available_to_is_convoy();
		if (halt.is_bound()) {
			const waytype_t wt = schedule->get_waytype();
			if (recipient_id != 0) {
				if (recipient_is_convoy) {
					for (uint32 i = 0; i < halt->registered_convoys.get_count(); i++) {
						const convoihandle_t cnv = halt->registered_convoys[i];
						if (cnv.is_bound() && cnv->get_schedule() != NULL && cnv.get_id() == recipient_id && wt == cnv->get_schedule()->get_waytype()) {
							named_convoy = cnv;
							named_valid = true;
							break;
						}
					}
				}
				else {
					for (uint32 i = 0; i < halt->registered_lines.get_count(); i++) {
						const linehandle_t line = halt->registered_lines[i];
						if (line.is_bound() && line->get_schedule() != NULL && line.get_id() == recipient_id && wt == line->get_schedule()->get_waytype()) {
							named_line = line;
							named_valid = true;
							break;
						}
					}
				}
			}
		}
		else if (recipient_id != 0) {
			// A depot entry has no stop; keep a stored named recipient and
			// resolve its name for display.
			if (recipient_is_convoy) {
				named_convoy.set_id(recipient_id);
				named_valid = named_convoy.is_bound();
			}
			else {
				named_line.set_id(recipient_id);
				named_valid = named_line.is_bound();
			}
		}
		if (!named_valid) {
			// The stored recipient no longer calls at this halt (or no longer
			// exists): revert to the default so that the display and the
			// stored order agree.
			order.set_available_to_same();
			order.touch();
		}
	}
	bt_leftover_same.pressed = order.is_available_to_same();
	bt_leftover_any.pressed = order.is_available_to_any();
	bt_leftover_pick.enable(halt.is_bound());
	lb_leftover_named.buf().clear();
	leftover_named_tooltip.clear();
	if (named_valid && named_convoy.is_bound()) {
		lb_leftover_named.buf().printf("%s: %s", translator::translate("Consist"), named_convoy->get_name());
		lb_leftover_named.set_color(named_convoy->get_status_color());
		leftover_named_tooltip.append(lb_leftover_named.buf().get_str());
	}
	else if (named_valid && named_line.is_bound()) {
		lb_leftover_named.buf().printf("%s: %s", translator::translate("Line"), named_line->get_name());
		lb_leftover_named.set_color(named_line->get_state_color());
		leftover_named_tooltip.append(lb_leftover_named.buf().get_str());
	}
	else {
		lb_leftover_named.buf().append(translator::translate("No named recipient"));
		lb_leftover_named.set_color(SYSCOL_TEXT_INACTIVE);
		leftover_named_tooltip.append(translator::translate("No named line or consist is chosen."));
	}
	lb_leftover_named.set_tooltip(leftover_named_tooltip.get_str());
	lb_leftover_named.update();
}


void consist_order_frame_t::set_leftover_recipient(uint16 recipient_id, bool is_convoy)
{
	order.set_available_to(recipient_id, is_convoy);
	order.touch();
	update_leftover_selection();
	reset_order_min_windowsize();
	resize(scr_size(0, 0));
}


// Name of the line or consist that a couple or uncouple entry names. Returns
// false when the entry names nothing, or the line or consist no longer exists.
static bool recombination_target_name(uint16 id, bool is_convoy, cbuffer_t &out)
{
	if (id == 0)
	{
		return false;
	}
	if (is_convoy)
	{
		convoihandle_t cnv;
		cnv.set_id(id);
		if (cnv.is_bound())
		{
			out.append(cnv->get_name());
			return true;
		}
	}
	else
	{
		linehandle_t line;
		line.set_id(id);
		if (line.is_bound())
		{
			out.append(line->get_name());
			return true;
		}
	}
	return false;
}


// Explain the list to the player: whether it makes a train that can run, and,
// when the entry divides or joins a train, which part of the train the list
// describes. The wording avoids the internal vocabulary: the list is simply the
// train's vehicles, from the front to the rear, in the direction it travels.
bool consist_order_frame_t::update_order_check()
{
	// Adding an alternative to an existing slot does not bump mod_count (it
	// would clear the picker selection), so the number of alternatives is part
	// of the change test.
	uint32 alternative_count = 0;
	for (uint32 i = 0; i < order.get_count(); i++)
	{
		alternative_count += order.get_order(i).get_count();
	}
	if (order.get_mod_count() == checked_mod_count && alternative_count == checked_alternative_count)
	{
		return false;
	}
	checked_mod_count = order.get_mod_count();
	checked_alternative_count = alternative_count;

	vector_tpl<const vehicle_desc_t*> pool;
	collect_vehicle_pool(player, schedule->get_waytype(), consist_order_element_t::any_catg_index, pool);
	order_check = order.check(pool);

	lb_order_check.buf().clear();
	order_check_buf.clear();
	PIXVAL colour = SYSCOL_TEXT;

	switch (order_check.reason)
	{
		case consist_order_check_t::ok:
			if (order_check.unjudged)
			{
				lb_order_check.buf().append(translator::translate("The list cannot be checked: there are no vehicles to compare it with."));
			}
			else
			{
				colour = COL_SAFETY;
				lb_order_check.buf().append(translator::translate("The list makes a complete train."));
			}
			break;

		case consist_order_check_t::empty_list:
			colour = COL_WARNING;
			lb_order_check.buf().append(translator::translate("The list has no vehicles."));
			order_check_buf.append(translator::translate("Add the vehicles that the train\nshould have at this stop."));
			break;

		case consist_order_check_t::slot_without_vehicle:
			colour = COL_DANGER;
			lb_order_check.buf().printf(translator::translate("Position %u has no vehicle."), order_check.slot + 1);
			order_check_buf.printf(translator::translate("Add a vehicle to position %u,\nor remove that position."), order_check.slot + 1);
			break;

		case consist_order_check_t::slot_without_available_vehicle:
			colour = COL_DANGER;
			lb_order_check.buf().printf(translator::translate("No available vehicle fits position %u."), order_check.slot + 1);
			order_check_buf.printf(translator::translate("No vehicle that you own or can buy matches\nthe rules for position %u."), order_check.slot + 1);
			break;

		case consist_order_check_t::slot_does_not_connect:
			colour = COL_DANGER;
			lb_order_check.buf().printf(translator::translate("Positions %u and %u cannot be coupled together."), order_check.slot, order_check.slot + 1);
			order_check_buf.printf(translator::translate("Change one of those vehicles, or insert one\nthat couples to both between them."));
			break;

		case consist_order_check_t::front_cannot_lead:
			colour = COL_DANGER;
			lb_order_check.buf().append(translator::translate("The first vehicle cannot be at the front."));
			order_check_buf.append(translator::translate("Use a vehicle that can be at the front\nin position 1."));
			break;

		case consist_order_check_t::rear_cannot_be_last:
			colour = COL_DANGER;
			lb_order_check.buf().append(translator::translate("The last vehicle cannot be at the rear."));
			order_check_buf.append(translator::translate("Use a vehicle that can be at the rear\nin the last position."));
			break;

		case consist_order_check_t::no_power:
			colour = COL_DANGER;
			lb_order_check.buf().append(translator::translate("No vehicle in the list provides power."));
			order_check_buf.append(translator::translate("Add a vehicle that provides power."));
			break;
	}

	// Which part of a divided or joined train this list describes. Shown
	// whenever the entry names a counterpart, so the player can tell the two
	// lists apart before anything goes wrong.
	const uint8 entry_index = schedule->get_entry_from_unique_id(unique_entry_id);
	if (entry_index != 255)
	{
		const schedule_entry_t &entry = schedule->entries[entry_index];
		cbuffer_t target_name;
		if (entry.is_flag_set(schedule_entry_t::uncouple))
		{
			const bool named = recombination_target_name(entry.target_id_uncouple, entry.is_flag_set(schedule_entry_t::uncouple_target_is_line_or_cnv), target_name);
			if (order_check_buf.len() > 0)
			{
				order_check_buf.append("\n");
			}
			if (named)
			{
				order_check_buf.printf(translator::translate("This list is the part of the train that stays.\nThe rest goes to %s at this stop."), (const char *)target_name);
			}
			else if (entry.target_id_uncouple == 0)
			{
				order_check_buf.append(translator::translate("This list is the part of the train that stays.\nThe rest is left at this stop."));
			}
			else
			{
				order_check_buf.append(translator::translate("This list is the part of the train that stays.\nThe rest goes to another train at this stop."));
			}
		}
		else if (entry.is_flag_set(schedule_entry_t::couple))
		{
			const bool named = recombination_target_name(entry.target_id_couple, entry.is_flag_set(schedule_entry_t::couple_target_is_line_or_cnv), target_name);
			if (order_check_buf.len() > 0)
			{
				order_check_buf.append("\n");
			}
			if (named)
			{
				order_check_buf.printf(translator::translate("This list is the train after it has taken\nvehicles from %s at this stop."), (const char *)target_name);
			}
			else
			{
				order_check_buf.append(translator::translate("This list is the train after it has taken\nvehicles from another train at this stop."));
			}
		}

		if (entry.is_flag_set(schedule_entry_t::couple) || entry.is_flag_set(schedule_entry_t::uncouple))
		{
			if (order_check_buf.len() > 0)
			{
				order_check_buf.append("\n");
			}
			order_check_buf.append(translator::translate("Each side of a divided or joined train\nmust be able to run on its own."));
		}
	}

	// A Replace slot with no other matching vehicle cannot be carried out: the
	// runtime would keep the vehicle already in the position, or take a tired
	// one. The descriptor-based check cannot see this, so count the actual
	// vehicles of the representative consist and the stop's pool.
	if (representative_convoy.is_bound() && order.get_count() > 0)
	{
		for (uint32 i = 0; i < order.get_count(); i++)
		{
			const consist_order_element_t &element = order.get_order(i);
			if (!element.is_replace() || element.get_count() == 0)
			{
				continue;
			}
			bool other = false;
			for (uint8 j = 0; j < representative_convoy->get_vehicle_count() && !other; j++)
			{
				if (j == i)
				{
					continue;
				}
				const vehicle_t *const v = representative_convoy->get_vehicle(j);
				for (uint32 alt = 0; alt < element.get_count(); alt++)
				{
					if (v->matches_consist_order_element(element, alt))
					{
						other = true;
						break;
					}
				}
			}
			if (!other && halt.is_bound())
			{
				for (auto cnv : halt->get_laid_over())
				{
					if (other)
					{
						break;
					}
					if (!cnv.is_bound())
					{
						continue;
					}
					for (uint8 j = 0; j < cnv->get_vehicle_count() && !other; j++)
					{
						const vehicle_t *const v = cnv->get_vehicle(j);
						for (uint32 alt = 0; alt < element.get_count(); alt++)
						{
							if (v->matches_consist_order_element(element, alt))
							{
								other = true;
								break;
							}
						}
					}
				}
			}
			if (!other)
			{
				if (order_check_buf.len() > 0)
				{
					order_check_buf.append("\n");
				}
				order_check_buf.printf(translator::translate("Position %u carries Replace, but no other matching vehicle is in this consist or at this stop."), i + 1);
				if (colour == SYSCOL_TEXT)
				{
					colour = COL_WARNING;
				}
				break;
			}
		}
	}

	// The direction the list is written in is the one thing a player cannot see
	// from the window: a train that is running backwards is still listed from
	// its front. State it whenever there is a list at all.
	if (order.get_count() > 0)
	{
		if (order_check_buf.len() > 0)
		{
			order_check_buf.append("\n");
		}
		order_check_buf.append(translator::translate("The list runs from the front of the train\nto the rear, in the direction it travels."));
	}

	// Alternation guardrail: a Replace slot with two specific-type
	// alternatives takes whichever of the two types the consist does not
	// already have, but only while exactly one spare waits at the stop for
	// it. A second candidate of the first alternative's type defeats the
	// exclusion: the slot may then take the type the consist already has.
	// Candidates are counted over the same availability the Replace warning
	// above uses (the consist's other positions and the stop's pool).
	for (uint32 i = 0; i < order.get_count(); i++)
	{
		const consist_order_element_t &element = order.get_order(i);
		if (!element.is_replace() || element.get_count() != 2
			|| element.get_vehicle_description(0).specific_vehicle == NULL
			|| element.get_vehicle_description(1).specific_vehicle == NULL)
		{
			continue;
		}
		uint32 spares = 0;
		bool arriving_first = false;
		if (representative_convoy.is_bound())
		{
			for (uint8 j = 0; j < representative_convoy->get_vehicle_count(); j++)
			{
				if (!representative_convoy->get_vehicle(j)->matches_consist_order_element(element, 0))
				{
					continue;
				}
				if (j == i)
				{
					arriving_first = true;
				}
				else
				{
					spares++;
				}
			}
		}
		if (halt.is_bound())
		{
			for (auto cnv : halt->get_laid_over())
			{
				if (!cnv.is_bound() || cnv == representative_convoy)
				{
					continue;
				}
				for (uint8 j = 0; j < cnv->get_vehicle_count(); j++)
				{
					if (cnv->get_vehicle(j)->matches_consist_order_element(element, 0))
					{
						spares++;
					}
				}
			}
		}
		if (spares >= 2 || (spares >= 1 && arriving_first))
		{
			if (order_check_buf.len() > 0)
			{
				order_check_buf.append("\n");
			}
			// The none-goods category (vehicles with no capacity, such as
			// horses) has no player-meaningful name; say "vehicle" for it as
			// for the wildcard category.
			const char *catg_name = element.get_catg_index() == consist_order_element_t::any_catg_index
				|| element.get_catg_index() == goods_manager_t::none->get_catg_index()
				? translator::translate("vehicle")
				: translator::translate(goods_manager_t::get_info_catg_index(element.get_catg_index())->get_catg_name());
			cbuffer_t sentence;
			sentence.printf(translator::translate("More than one %s is available here; this position may take the type the consist already has. Keep exactly one spare at this stop."), catg_name);
			append_wrapped(order_check_buf, sentence.get_str(), 480);
			if (colour == SYSCOL_TEXT)
			{
				colour = COL_WARNING;
			}
			break;
		}
	}

	lb_order_check.set_color(colour);
	lb_order_check.update();
	return true;
}


// reflesh labels, call when entry changed
void consist_order_frame_t::update()
{
	halt = halthandle_t();
	departure_signature = UINT32_MAX_VALUE;
	old_entry_count = schedule->get_count();
	// serach entry and halt
	uint8 entry_idx = 255;
	if (old_entry_count) {
		for (uint i = 0; i < schedule->entries.get_count(); i++) {
			if( unique_entry_id==schedule->entries[i].unique_entry_id ) {
				entry_idx = i;
				halt = haltestelle_t::get_halt(schedule->entries[i].pos, player);
				if( halt.is_bound() ) {
					uint8 halt_symbol_style = 0;
					if ((halt->registered_lines.get_count() + halt->registered_convoys.get_count()) > 1) {
						halt_symbol_style = gui_schedule_entry_number_t::number_style::interchange;
					}
					halt_number.init(i, halt->get_owner()->get_player_color1(), halt_symbol_style, schedule->entries[i].pos);
				}
				break;
			}
		}
		if (entry_idx == 255) { destroy_win(this); return; }
		if( halt.is_bound() ) {
			lb_halt.buf().append(halt->get_name());
		}
		else {
			// A depot entry has no halt but can carry a departure consist
			// order. A waypoint has neither a halt nor a depot and cannot
			// carry an order.
			const grund_t *gr = welt->lookup(schedule->entries[entry_idx].pos);
			const depot_t *depot = gr ? gr->get_depot() : NULL;
			if (depot == NULL) { destroy_win(this); return; }
			halt_number.init(entry_idx, 0, gui_schedule_entry_number_t::number_style::depot, schedule->entries[entry_idx].pos);
			lb_halt.buf().append(depot->get_name());
		}
	}
	init_input_value_range();
	lb_halt.update();
	update_leftover_selection();
	update_representative();
	update_operation_bar();
	update_order_check();
	resize(scr_size(0,0));
}


void consist_order_frame_t::open_rule_editor(consist_order_t *edit_order, uint32 slot_index, uint32 alt_index)
{
	consist_rule_editor_t *win = dynamic_cast<consist_rule_editor_t*>(win_get_magic(magic_consist_rule_editor));
	if (!win) {
		create_win(new consist_rule_editor_t(player, edit_order, slot_index, alt_index, schedule->get_waytype()), w_info, magic_consist_rule_editor);
	}
	else {
		win->retarget(player, edit_order, slot_index, alt_index, schedule->get_waytype());
		top_win(win, false);
	}
}


void consist_order_frame_t::open_vehicle_detail(const vehicle_desc_t* veh_type) const
{
	if (veh_type) {
		vehicle_detail_t *win = dynamic_cast<vehicle_detail_t*>(win_get_magic(magic_vehicle_detail_for_consist_order));
		if (!win) {
			// try to open to the right
			scr_coord sc = win_get_pos(this);
			scr_coord lc = sc;
			lc.x += get_windowsize().w;
			if (lc.x > display_get_width()) {
				lc.x = max(0, display_get_width() - 100);
			}
			create_win(lc, new vehicle_detail_t(selected_vehicle), w_info, magic_vehicle_detail_for_consist_order, true);
			top_win(this, false); // Keyscroll should be enabled continuously. This window must remain on topmost.
		}
		else {
			win->set_vehicle(selected_vehicle);
			////top_win(win, false); // NOTE: Keyscroll should be enabled continuously. So don't bring the new window to topmost.
		}
	}
}
