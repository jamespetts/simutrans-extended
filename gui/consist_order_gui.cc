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
#include "depot_frame.h"
#include "vehicle_detail.h"
#include "../bauer/goods_manager.h"
#include "../bauer/vehikelbauer.h"
#include "../boden/grund.h"
#include "../boden/wege/weg.h"
#include "../dataobj/loadsave.h"
#include "../dataobj/route.h"
#include "../dataobj/schedule_entry.h"
#include "../ifc/simtestdriver.h"
#include "../simintr.h"
#include "../network/network_packet.h"
#include "../display/viewport.h"
#include "../descriptor/goods_desc.h"
#include "../simhalt.h"
#include "../simline.h"
#include "../simconvoi.h"
#include "../simdepot.h"
#include "../simskin.h"
#include "../simworld.h"
#include "../unicode.h"
#include "../vehicle/vehicle.h"
#include "components/gui_convoy_assembler.h"
#include "components/gui_divider.h"
#include "components/gui_fixedwidth_textarea.h"
#include "components/gui_table.h"
#include "components/gui_textarea.h"
#include "components/gui_waytype_image_box.h"
#include "../player/finance.h"


// Slot cards and departure-preview positions are laid out in fixed-width rows
// and wrap onto further rows, so a long consist does not stretch the window
// sideways. Both strips use the same count so the same position sits in the
// same column in each.
static const uint16 ORDER_CARDS_PER_ROW = 4;
// The order pane shows this many card rows before it scrolls vertically.
static const uint16 ORDER_VISIBLE_ROWS = 2;
// The departure preview shows this many position rows before it scrolls
// vertically.
static const uint16 DEPARTURE_VISIBLE_ROWS = 2;

static void analyse_traction_consist(const convoihandle_t &cnv, traction_change_analysis_t &out);
static bool traction_desc_matches_spec(const vehicle_desc_t *desc, const traction_replacement_spec_t &spec);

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

// Picker model for the representative consist of a line-bound schedule. It
// lists the consists that run on the edited line, with the same four columns
// as the fleet Consist picker, and reports the chosen consist to the
// consist-order window while that window is still open.
class representative_consist_picker_model_t : public fleet_picker_model_t
{
	consist_order_frame_t *frame;
	linehandle_t line;
	const char *title;
	vector_tpl<convoihandle_t> convoys;

	void collect_candidates(bool, waytype_t) OVERRIDE
	{
		convoys.clear();
		if (!line.is_bound()) {
			return;
		}
		for (uint32 i = 0; i < line->count_convoys(); i++) {
			const convoihandle_t cnv = line->get_convoy(i);
			if (cnv.is_bound()) {
				convoys.append(cnv);
			}
		}
		// Default order is by name; the picker's sort headers re-sort the list.
		sort_candidates(0, false);
	}

	void sort_candidates(uint8 column, bool reverse) OVERRIDE
	{
		if (column >= 4) {
			return;
		}
		std::sort(convoys.begin(), convoys.end(), [column](const convoihandle_t &a, const convoihandle_t &b) {
			int cmp = 0;
			switch (column) {
				case 0: cmp = strcmp(a->get_name(), b->get_name()); break;
				// Every listed consist runs on the same line, so the Line
				// column only falls through to the name tiebreak.
				case 2: cmp = (int)a->get_vehicle_count() - (int)b->get_vehicle_count(); break;
				case 3:
				{
					char a_depot[192], b_depot[192];
					fleet_consist_home_depot_text(a, a_depot, sizeof(a_depot));
					fleet_consist_home_depot_text(b, b_depot, sizeof(b_depot));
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

	void fill_rows(gui_scrolled_list_t &list, const scr_coord_val *widths) OVERRIDE
	{
		const convoihandle_t current = frame->get_representative_convoy();
		for (uint32 i = 0; i < convoys.get_count(); i++) {
			const convoihandle_t cnv = convoys[i];
			list.new_component<fleet_row_t>(4);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row == NULL) {
				continue;
			}
			row->set_column_widths(widths, 4);
			const image_id image = cnv->get_vehicle_count() > 0 ? cnv->front()->get_desc()->get_base_image() : IMG_EMPTY;
			row->set_name_cell(cnv->get_name(), image, get_player()->get_player_nr());
			row->set_cell(1, line->get_name());
			row->set_cell(2, (sint64)cnv->get_vehicle_count());
			char depot[192];
			fleet_consist_home_depot_text(cnv, depot, sizeof(depot));
			row->set_cell(3, depot);
			row->selected = cnv == current;
		}
		if (list.get_count() == 0) {
			list.new_component<fleet_row_t>(1);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row != NULL) {
				row->set_cell(0, translator::translate("No consist is available."));
				row->set_disabled(true);
			}
		}
	}

	void report(const vector_tpl<sint32> &selection) OVERRIDE
	{
		if (selection.empty() || selection[0] < 0 || (uint32)selection[0] >= convoys.get_count() || !is_host_live()) {
			return;
		}
		frame->set_representative_consist(convoys[selection[0]]);
	}

	void append_row_keys(vector_tpl<uint64> &keys) const OVERRIDE
	{
		for (const convoihandle_t cnv : convoys) {
			keys.append(1 + (uint64)cnv.get_id());
		}
	}

public:
	representative_consist_picker_model_t(consist_order_frame_t *frame_, linehandle_t line_) :
		frame(frame_), line(line_),
		title(translator::translate("Choose the arriving consist"))
	{
	}

	player_t *get_player() const OVERRIDE { return frame->get_edit_player(); }
	const char *get_title() const OVERRIDE { return title; }
	uint8 get_column_count() const OVERRIDE { return 4; }
	const char *get_column_title(uint8 column) const OVERRIDE
	{
		static const char *const titles[4] = { "Consist", "Line", "Vehicles", "Home depot" };
		return column < 4 ? titles[column] : "";
	}
	scr_coord_val get_column_width(uint8 column) const OVERRIDE
	{
		static const scr_coord_val widths[4] = { 240, 140, 75, 190 };
		return column < 4 ? widths[column] : 0;
	}
	scr_coord_val get_minimum_width() const OVERRIDE { return 700; }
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
	bt_select.set_tooltip(translator::translate("Select this position for the Copy existing, Replace, Attach and Detach operations."));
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

		// Captions under the image area, in the same top-to-bottom order as
		// the stacked images. The labels have a fixed width, so a long vehicle
		// name ellipsizes rather than widening the card.
		cont_captions.set_table_layout(1, 0);
		cont_captions.set_alignment(ALIGN_CENTER_H);
		cont_captions.set_spacing(scr_size(0, 0));
		add_component(&cont_captions);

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

		// Compact form (design P4): full-word status labels stand in for the
		// controls that apply_compact() hides, and the expander reveals them
		// again. update() fills the label container.
		badge_box = add_table(1, 0);
		badge_box->set_alignment(ALIGN_LEFT);
		end_table();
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
	badge_box->set_visible(compact);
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
		cont_captions.remove_all();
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

				// The name under the picture, translated once. The fixed width
				// keeps a long name from widening the card; the full name is
				// also the tooltip.
				const char *const name = translator::translate(veh_type->get_name());
				gui_label_buf_t *cap = cont_captions.new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::centered);
				cap->buf().append(name);
				cap->set_fixed_width(D_BUTTON_WIDTH);
				cap->set_tooltip(name);
				cap->update();
			}
			// Rule-based alternatives (specific_vehicle == nullptr) are listed below, not as images.
		}
		cont_captions.set_visible(specifics > 0);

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

		// Badge tooltip: the slot's named types, then what the labels mean.
		// Built first because every label stores the pointer to it.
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
		badge_tip.append(translator::translate("Replace: do not keep the vehicle already in this position. Optional: this slot may remain unfilled. Loaded only and Empty only: the slot accepts only loaded or only empty vehicles."));

		// Compact badges: one full-word label per active setting, in a
		// one-column container, so the compact card states the position's
		// configuration without the full control set. A single "-" when
		// nothing is active keeps a hover target for the tooltip.
		badge_box->remove_all();
		badge_box->set_table_layout(1, 0);
		badge_box->set_alignment(ALIGN_LEFT);
		bool badge_added = false;
		if (elem.is_replace()) {
			badge_box->new_component<gui_label_t>("Replace")->set_tooltip(badge_tip);
			badge_added = true;
		}
		if (elem.is_optional()) {
			badge_box->new_component<gui_label_t>("Optional")->set_tooltip(badge_tip);
			badge_added = true;
		}
		for (uint32 i = 0; i < old_count; i++) {
			const uint8 requirement = elem.get_vehicle_description(i).load_requirement;
			if (requirement != vehicle_description_element::load_any) {
				badge_box->new_component<gui_label_t>(requirement == vehicle_description_element::load_only_loaded ? "Loaded only" : "Empty only")->set_tooltip(badge_tip);
				badge_added = true;
				break;
			}
		}
		if (!badge_added) {
			badge_box->new_component<gui_label_t>("-")->set_tooltip(badge_tip);
		}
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
	// Keep the cards at their compact height when the pane gives this table
	// more height than it needs; the surplus goes to the fill cell instead of
	// stretching every card row.
	set_shrink_to_min(true);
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
		// Fixed four columns; rows are unlimited, so a long consist wraps onto
		// further rows instead of stretching the window sideways. The "+"
		// insertion marker consumes one cell at its own position, exactly as
		// it did in the former single-row table.
		add_table(ORDER_CARDS_PER_ROW, 0);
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
	set_margin(scr_size(D_H_SPACE,0), scr_size(D_H_SPACE,0));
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
	representative_selector(fleet_picker_consist, player != NULL ? player->get_player_nr() : 0,
		"No consist assigned", true, "Select consist..."),
	arriving_formation(convoihandle_t()),
	scrollx_arriving(&arriving_formation, true, false),
	picker_assembler(this),
	scl_convoys(gui_scrolled_list_t::listskin, consist_scrollitem_t::compare),
	// Vertical scroll keeps expanded cards reachable when the window minimum
	// is clamped to the screen and the pane cannot grow to fit them.
	scroll_order(&cont_order, true, true),
	scrollx_departure(&cont_departure_preview, false, true),
	img_convoy(),
	scrollx_convoy_image(&img_convoy, true, false),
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


// Choose the consist whose current formation the editor copies and shows in
// the arriving strip. A consist-bound schedule always uses its own consist; a
// line-bound schedule uses the consist chosen with the selector under the
// heading, defaulting to the line's first consist. draw() calls this every
// frame: it validates the stored choice against the line on every pass and
// rewrites the heading and the selector only when the schedule binding or the
// chosen consist changes. The arriving strip always receives the current
// choice, so it follows a change on the same pass.
void consist_order_frame_t::update_representative()
{
	const bool consist_bound = owner && owner->get_cnv().is_bound();
	const linehandle_t line = owner ? owner->get_line() : linehandle_t();
	const bool line_bound = !consist_bound && line.is_bound();

	// A stored consist that the line no longer runs cannot stay selected; use
	// the line's first consist instead, or no consist when the line has none.
	convoihandle_t selected = convoihandle_t();
	if (consist_bound) {
		selected = owner->get_cnv();
	}
	else if (line_bound) {
		for (uint32 i = 0; i < line->count_convoys(); i++) {
			if (line->get_convoy(i) == representative_convoy) {
				selected = representative_convoy;
				break;
			}
		}
		if (!selected.is_bound() && line->count_convoys() > 0) {
			selected = line->get_convoy(0);
		}
	}
	representative_convoy = selected;

	// The selector is written only when the binding or the chosen consist
	// changes, so a per-frame call does not reset its image or its text.
	uint32 signature = consist_bound ? 1u : (line_bound ? 2u : 3u);
	signature = signature * 33u + (consist_bound ? owner->get_cnv().get_id() : 0u);
	signature = signature * 33u + (line_bound ? line.get_id() : 0u);
	signature = signature * 33u + (representative_convoy.is_bound() ? representative_convoy.get_id() : 0u);
	if (signature != representative_signature) {
		representative_signature = signature;
		representative_selector.set_visible(line_bound);
		if (line_bound) {
			if (representative_convoy.is_bound()) {
				representative_selector.set_consist(representative_convoy);
			}
			else {
				representative_selector.set_empty("No consist assigned");
			}
		}

		lb_representative.buf().clear();
		representative_tooltip.clear();
		representative_tooltip.append(translator::translate("Click a vehicle in the arriving formation to select its position in the order. When the order is empty, this first copies the whole formation into the order."));
		if (line_bound) {
			lb_representative.buf().append(translator::translate("Arriving formation (representative):"));
			if (representative_convoy.is_bound()) {
				representative_tooltip.append("\n");
				representative_tooltip.append(translator::translate("The formation shown is this consist's formation now. Orders at earlier stops may change the formation that arrives at this stop."));
			}
		}
		else if (representative_convoy.is_bound()) {
			lb_representative.buf().printf("%s: %s", translator::translate("Arriving formation"), representative_convoy->get_name());
		}
		else {
			lb_representative.buf().append(translator::translate("Arriving formation: no consist assigned"));
		}
		lb_representative.set_tooltip(representative_tooltip.get_str());
		lb_representative.update();
	}

	arriving_formation.set_cnv(representative_convoy);
	bt_fill_from_representative.enable(representative_convoy.is_bound());
	update_change_traction_button();
}


void consist_order_frame_t::set_representative_consist(convoihandle_t cnv)
{
	// update_representative() validates the choice and refreshes the selector
	// and the arriving strip on the next draw.
	representative_convoy = cnv;
}


void consist_order_frame_t::open_representative_picker()
{
	if (!player || !owner) {
		return;
	}
	const linehandle_t line = owner->get_line();
	if (!line.is_bound()) {
		return;
	}
	// The shared fleet picker lists the line's consists through the model in
	// this file; the model reports the choice through set_representative_consist().
	create_win(new fleet_picker_frame_t(new representative_consist_picker_model_t(this, line), false),
		w_info, magic_none);
}


void consist_order_frame_t::update_change_traction_button()
{
	traction_change_analysis_t analysis;
	if (halt.is_bound() && representative_convoy.is_bound())
	{
		analyse_traction_consist(representative_convoy, analysis);
	}
	bt_change_traction.set_text(analysis.horses ? "Change horses here..." : "Change locomotive here...");
	if (analysis.eligible)
	{
		bt_change_traction.set_tooltip("Change the locomotive or horses for this stop using a simplified set of choices.");
		bt_change_traction.enable(true);
	}
	else
	{
		bt_change_traction.set_tooltip("Available when the arriving consist has powered locomotives or horses with no payload followed by unpowered vehicles with a payload.");
		bt_change_traction.enable(false);
	}
}


void consist_order_frame_t::open_change_traction()
{
	if (!player || !owner || !schedule || !halt.is_bound() || !representative_convoy.is_bound())
	{
		return;
	}
	change_traction_frame_t *win = dynamic_cast<change_traction_frame_t*>(win_get_magic(magic_change_traction));
	if (!win)
	{
		create_win({ -1, -1 }, new change_traction_frame_t(player, this), w_info, magic_change_traction);
		win = dynamic_cast<change_traction_frame_t*>(win_get_magic(magic_change_traction));
	}
	if (win)
	{
		top_win(win);
	}
}


void consist_order_frame_t::apply_traction_order(const consist_order_t &new_order, const vector_tpl<uint32> &selected)
{
	order = new_order;
	order.touch();
	expanded_slots.clear();
	selected_slots.clear();
	for (uint32 i = 0; i < selected.get_count(); i++)
	{
		if (selected[i] < order.get_count())
		{
			selected_slots.append(selected[i]);
		}
	}
	selected_operation_slot = selected_slots.empty() ? -1 : (sint16)selected_slots[0];
	selection_anchor = selected_operation_slot;
	init_input_value_range();
	numimp_append_target.set_value(selected_operation_slot >= 0 ? selected_operation_slot + 1 : order.get_count() + 1);
	sync_picker_marker();
	cont_order_overview.mark_selection_dirty();
	update_operation_bar();
	update_order_check();
	reset_order_min_windowsize();
	resize(scr_size(0, 0));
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
		? (is_alternative_mode() ? (sint16)-value : value)
		: 0);
}


// The picker's filters depend on the order and on the position chosen in the
// insertion controls. gui_convoy_assembler_t::build_vehicle_lists() calls
// update_data() at its end, so nothing here may call it again.
void consist_order_frame_t::update_data()
{
	if (!picker_controls_ready) {
		return;
	}
	// A type that the rebuilt filters reject can no longer be added, so the
	// choice does not survive it. Every accepted type keeps its mark.
	if (selected_vehicle != NULL && !single_type_accepts(selected_vehicle)) {
		selected_vehicle = NULL;
	}
	picker_assembler.set_selected_type(selected_vehicle);
	init_input_value_range();
	update_operation_bar();
	update_order_check();
	fit_picker_assembler_to_screen();
	reset_order_min_windowsize();
	resize(scr_size(0, 0));
}


uint16 consist_order_frame_t::get_traction_types() const
{
	if (representative_convoy.is_bound()) {
		return representative_convoy->get_traction_types();
	}
	// No consist has been chosen yet: offer every traction type, as the depot
	// window does for a depot that accepts several types.
	return vehicle_desc_t::get_all_traction_types_mask();
}


void consist_order_frame_t::single_type_selected(const vehicle_desc_t *desc)
{
	selected_vehicle = desc;
	picker_assembler.set_selected_type(desc);
	init_input_value_range();
	// The operations act on the selected position and the chosen type; the
	// specification pane already shows the type under the mouse.
	update_operation_bar();
}


bool consist_order_frame_t::single_type_accepts(const vehicle_desc_t *desc) const
{
	if (desc == NULL || is_filtered(desc)) {
		return false;
	}
	// Alternative mode cannot offer a type that the target slot already
	// lists: the slot would hold the same type twice.
	if (is_alternative_mode() && order.get_count() > 0) {
		const uint32 target = picker_target_slot();
		if (target < order.get_count() && order.get_order(target).has_same_vehicle(desc)) {
			return false;
		}
	}
	// The coupling filter is the tab's own "Only vehicles that fit" option.
	// The assembler's list of types has no composition to test against, so
	// this is the only place the order's connection rules apply.
	return !bt_connectable_vehicle_filter.pressed || picker_type_connects(desc);
}


uint32 consist_order_frame_t::picker_target_slot() const
{
	const uint32 count = order.get_count();
	const uint32 position = (uint32)max((sint32)1, picker_position());
	if (is_alternative_mode()) {
		return count == 0 ? 0 : min(position - 1, count - 1);
	}
	return min(position - 1, count);
}


sint32 consist_order_frame_t::picker_position() const
{
	// gui_numberinput_t::get_value() only clamps the stored value but is not
	// declared const. The assembler calls the type filter through a const
	// host pointer; the frame itself is never a const object.
	return const_cast<gui_numberinput_t &>(numimp_append_target).get_value();
}


int consist_order_frame_t::engine_filter_selection() const
{
	// The same non-const read accessor problem as picker_position().
	return const_cast<gui_combobox_t &>(engine_filter).get_selection();
}


bool consist_order_frame_t::picker_type_connects(const vehicle_desc_t *veh_type) const
{
	const uint32 count = order.get_count();
	const uint32 target = picker_target_slot();
	const bool alternative = is_alternative_mode();
	// The position before the vehicle. A new position at the front has no
	// position before it; an alternative for the first position would become
	// the head of the consist, so it must be able to lead.
	if (target == 0 && alternative) {
		if (!(veh_type->get_basic_constraint_prev() & vehicle_desc_t::can_be_head)) {
			return false;
		}
	}
	else if (target > 0 && !order.get_order(target - 1).can_connect(veh_type, true)) {
		return false;
	}
	// The position after the vehicle. An alternative added to the last
	// position would become the tail of the consist, so it must be able to
	// trail. A new position is checked against the position it displaces,
	// which becomes the position after it.
	const uint32 next = alternative ? target + 1 : target;
	if (next < count) {
		if (!order.get_order(next).can_connect(veh_type, false)) {
			return false;
		}
	}
	else if (alternative && !veh_type->can_lead(NULL)) {
		return false;
	}
	return true;
}


void consist_order_frame_t::refresh_picker_list()
{
	// The assembler is the depot window's vehicle list, which keeps its own
	// list filters. The tab's filters reach it through single_type_accepts().
	// update_data() refreshes the specification and the list heights at the
	// end of the rebuild.
	picker_assembler.build_vehicle_lists();
}


void consist_order_frame_t::fit_picker_assembler_to_screen()
{
	if (!picker_controls_ready) {
		return;
	}
	// Keep the three-column specification and the vehicle list inside the
	// usable screen height: the assembler gets the screen height left after
	// the window's other controls. The computation uses the window minimum,
	// which itself depends on the assembler heights, so it is applied twice
	// to settle.
	const scr_coord_val available = display_get_height() - env_t::iconsize.h - win_get_statusbar_height();
	for (uint8 pass = 0; pass < 2; pass++) {
		reset_min_windowsize();
		const scr_coord_val outside = max((scr_coord_val)0,
			get_min_windowsize().h - picker_assembler.get_min_size().h);
		picker_assembler.fit_spec_viewport(max(available - outside, (scr_coord_val)0));
	}
	reset_min_windowsize();
}


void consist_order_frame_t::set_windowsize(scr_size size)
{
	// The vehicle lists wrap at the width the window gives them.
	picker_assembler.set_panel_width();
	gui_frame_t::set_windowsize(size);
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
	// of the list: after Copy existing an insert targets the selected slot.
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
	// Copy existing first (authoring-usability.md's copy-first rule): adding into
	// an empty order would create a one-slot order holding only the added type
	// and silently drop the rest of the arriving formation.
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
		destroy_win(magic_change_traction);
		destroy_win(magic_traction_type_picker);
		destroy_win(magic_traction_rule_picker);
		destroy_win(magic_traction_spare_prompt);
		destroy_win(magic_traction_spares);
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
	bt_fill_from_representative.init(button_t::roundbox, "Copy existing");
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
	bt_change_traction.init(button_t::roundbox, "Change locomotive here...");
	bt_change_traction.set_tooltip("Change the locomotive or horses for this stop using a simplified set of choices.");
	bt_change_traction.add_listener(this);
	bt_change_traction.enable(false);
	// The heading names the consist whose formation the strip shows. A
	// line-bound schedule adds the stacked selector (image above name above
	// button) beneath the heading; update_representative() shows or hides the
	// selector and writes the heading.
	left_pane->add_component(&lb_representative);
	representative_selector.set_tooltip("The consist whose formation is shown below and copied by the Copy existing button. The line's consists are listed.");
	representative_selector.add_listener(this);
	left_pane->add_component(&representative_selector);
	left_pane->add_table(2,1);
	{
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
	left_pane->add_component(&bt_change_traction);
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
	left_pane->new_component<gui_label_t>("Front of consist -> rear");
	cont_order.set_table_layout(2,0);
	cont_order.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_SCROLLBAR_WIDTH, 0));
	cont_order.set_alignment(ALIGN_TOP);
	{
		cont_order.add_component(&cont_order_overview);
		cont_order.new_component<gui_fill_t>();
		cont_order.new_component<gui_fill_t>(false, true);
	}
	const scr_coord grid = gui_convoy_assembler_t::get_grid(way_type);
	// Keep room for a fixed number of compact card rows in the window
	// minimum even when the Departure Preview below claims space. The floor
	// estimates one compact card column (position header + shifter row + image
	// grid + captions + status labels + Details button); draw() keeps the pane
	// at ORDER_VISIBLE_ROWS of these and scrolls a longer or taller list.
	order_pane_min_floor = grid.y + LINESPACE*2 + D_BUTTON_HEIGHT*2 + D_V_SPACE*5;
	scroll_order.set_max_height(order_pane_min_floor * ORDER_VISIBLE_ROWS);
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
	// listed make a consist that can run, and which part of a divided or joined
	// consist this list describes. The second line only appears when there is
	// something to say; an unremarkable list stays quiet.
	left_pane->add_component(&lb_order_check);
	left_pane->new_component<gui_textarea_t>(&order_check_buf);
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
	// The type list is the depot window's assembler in single-type mode, so
	// the tab shows the same vehicle images, tabs, filters and specification
	// pane, and a click on a type chooses it. The tab's own filters are
	// applied on top through single_type_accepts().
	cont_picker_frame.set_table_layout(1, 0);
	cont_picker_frame.set_alignment(ALIGN_TOP);
	cont_picker_frame.set_spacing(scr_size(0, D_V_SPACE));

	cont_picker_frame.new_component<gui_label_t>("Add the chosen vehicle type:")->set_tooltip(translator::translate("Choose whether the chosen vehicle type starts a new position or becomes another type that may fill an existing position."));
	cont_picker_frame.add_table(2, 1);
	{
		bt_insert_new.init(button_t::roundbox_left_state, "Insert as new position");
		bt_insert_new.set_tooltip("Insert the chosen vehicle as a new position. Later positions move back one place.");
		bt_insert_new.pressed = true;
		bt_insert_new.add_listener(this);
		cont_picker_frame.add_component(&bt_insert_new);

		bt_insert_alternative.init(button_t::roundbox_right_state, "Add another type for position");
		bt_insert_alternative.set_tooltip("Add the chosen vehicle type as another allowed type for an existing position. The position may be filled by any type it lists. This needs at least one position in the order.");
		bt_insert_alternative.add_listener(this);
		cont_picker_frame.add_component(&bt_insert_alternative);
	}
	cont_picker_frame.end_table();

	cont_picker_frame.add_table(6, 1)->set_spacing(scr_size(D_H_SPACE, 0));
	{
		lb_position.set_text("Position");
		lb_position.set_tooltip(translator::translate("The position number the chosen vehicle type is added at. When inserting a new position, the end of the order is a valid choice."));
		cont_picker_frame.add_component(&lb_position);
		numimp_append_target.set_size(scr_size(D_BUTTON_WIDTH / 2, D_EDIT_HEIGHT));
		numimp_append_target.add_listener(this);
		cont_picker_frame.add_component(&numimp_append_target);

		bt_add_vehicle.init(button_t::roundbox, "Add vehicle");
		bt_add_vehicle.set_tooltip(translator::translate("Add the chosen vehicle to the consist order at the chosen position."));
		bt_add_vehicle.enable(selected_vehicle != NULL);
		bt_add_vehicle.add_listener(this);
		cont_picker_frame.add_component(&bt_add_vehicle);
		bt_add_rule_slot.init(button_t::roundbox, "Add rule slot");
		bt_add_rule_slot.set_tooltip(translator::translate("Add a new position with a rule-based alternative"));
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

	cont_picker_frame.add_component(&lb_insert_meaning);

	// [FILTERS] The tab's own filters. The assembler carries the depot's
	// filters as well (name, goods, new, outdated, obsolete, sort), and the
	// two sets intersect.
	cont_picker_frame.add_table(4, 0)->set_spacing(scr_size(D_H_SPACE, D_V_SPACE / 2));
	{
		bt_connectable_vehicle_filter.init(button_t::square_state, "Only vehicles that fit");
		bt_connectable_vehicle_filter.set_tooltip(translator::translate("Show only vehicle types that can be coupled at the chosen position."));
		bt_connectable_vehicle_filter.pressed = true;
		bt_connectable_vehicle_filter.add_listener(this);
		cont_picker_frame.add_component(&bt_connectable_vehicle_filter);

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

		bt_show_unidirectional.init(button_t::square_state, "Show unidirectional vehicles");
		bt_show_unidirectional.set_tooltip(translator::translate("Include vehicles that cannot be coupled either way round."));
		bt_show_unidirectional.pressed = true;
		bt_show_unidirectional.add_listener(this);
		cont_picker_frame.add_component(&bt_show_unidirectional);

		cont_picker_frame.new_component<gui_label_t>("engine_type")->set_tooltip(translator::translate("Show only vehicles with the selected engine type"));
		engine_filter.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("All"), SYSCOL_TEXT);
		for (uint8 i = 1; i < 11; i++) {
			engine_filter.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(vehicle_builder_t::engine_type_names[(vehicle_desc_t::engine_t)i]), SYSCOL_TEXT);
		}
		engine_filter.set_selection(0);
		engine_filter.add_listener(this);
		cont_picker_frame.add_component(&engine_filter);
		cont_picker_frame.new_component<gui_fill_t>();
		cont_picker_frame.new_component<gui_fill_t>();
	}
	cont_picker_frame.end_table();

	picker_assembler.set_single_type_mode(true);
	// The tab sits beside the order cards, so the specification omits the
	// depot's extra minimum-width margin.
	picker_assembler.set_compact_spec(true);
	picker_assembler.init(way_type, player->get_player_nr(), true);
	cont_picker_frame.add_component(&picker_assembler);

	// The assembler calls update_data() from build_vehicle_lists(), so the
	// controls it refreshes must exist before the first build.
	picker_controls_ready = true;
	numimp_append_target.set_value(1);
	init_input_value_range();
	build_vehicle_list();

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
					// No width reservation for the hidden filter: the window
					// minimum follows the active tab's content, and toggling
					// the filter re-reads it (see the show/hide handler).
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
			// A long selected consist scrolls sideways inside the pane instead
			// of widening the window.
			scrollx_convoy_image.set_size_corner(false);
			cont_convoy_copier.add_component(&scrollx_convoy_image);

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
	fit_picker_assembler_to_screen();
	const scr_size min_size = get_min_windowsize();
	// The specification's three columns set the real minimum width. The floor
	// keeps an empty filtered type list from collapsing the window below a
	// readable width.
	set_min_windowsize(scr_size(max(min_size.w, (scr_coord_val)(D_BUTTON_WIDTH * 4)), max(min_size.h, 520)));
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
		scroll_loose_stock.set_min_width(cont_loose_stock.get_min_size().w);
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
		// The explanation is wrapped at a fixed width and spans the row, so it
		// does not widen the table's first column past the window.
		loose_hint_buf.clear();
		loose_hint_buf.append(translator::translate("Vehicles left here by an order, or carried here by a consist that lays over at this stop, appear in this list."));
		gui_fixedwidth_textarea_t *hint = cont_loose_stock.new_component_span<gui_fixedwidth_textarea_t>(&loose_hint_buf, D_BUTTON_WIDTH*3, 6);
		hint->set_color(SYSCOL_TEXT_INACTIVE);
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
	// The Loose stock pane does not scroll horizontally, so its minimum width
	// follows the table content; otherwise the headers and the rightmost
	// control column are clipped at the window edge.
	scroll_loose_stock.set_min_width(cont_loose_stock.get_min_size().w);
	if (tabs.get_active_tab_index() == 0)
	{
		reset_order_min_windowsize();
		resize(scr_size(0, 0));
	}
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
	// Copy-existing-first rule as in attach_operation: no add into an empty
	// order may silently drop the rest of the arriving formation. The
	// pre-copy selection governs: on an empty order there was no selected slot,
	// so the type becomes a new slot after the copied list, not an alternative
	// on the slot the copy selected.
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

	// The same wrap as the slot cards: each position is a single column group
	// (picture, name and state) so a wrapped row keeps a position together.
	cont_departure_preview.set_table_layout(ORDER_CARDS_PER_ROW, 0);
	cont_departure_preview.set_alignment(ALIGN_CENTER_H | ALIGN_TOP);
	cont_departure_preview.set_spacing(scr_size(2, 2));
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
		const char *state_word;
		const char *state_text;
		if (kept) {
			state_word = "Kept";
			state_text = "Kept: the arriving vehicle already fits this position.";
		}
		else if (elem.is_replace()) {
			state_word = "Replaced";
			state_text = "Replaced: this position never keeps the arriving vehicle.";
		}
		else if (arriving == NULL) {
			state_word = "Added";
			state_text = "Added: the arriving formation has no vehicle at this position.";
		}
		else {
			state_word = "Exchanged";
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
		// One column group per position: picture, then its name, then the
		// full-word state. Every part carries the same tooltip.
		gui_aligned_container_t *cell = cont_departure_preview.add_table(1, 0);
		cell->set_alignment(ALIGN_TOP | ALIGN_CENTER_H);
		cell->set_spacing(scr_size(0, 0));
		gui_image_t *img = cell->new_component<gui_image_t>(shown != NULL ? shown->get_image_id(ribi_t::dir_southwest, goods_manager_t::none) : IMG_EMPTY, player->get_player_nr(), ALIGN_CENTER_H, true);
		img->set_tooltip(tip->get_str());
		gui_label_buf_t *lb_name = cell->new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::centered);
		lb_name->buf().append(shown != NULL ? translator::translate(shown->get_name()) : translator::translate("none"));
		lb_name->set_fixed_width(D_BUTTON_WIDTH);
		lb_name->set_tooltip(tip->get_str());
		lb_name->update();
		gui_label_buf_t *lb_state = cell->new_component<gui_label_buf_t>(letter_colour, gui_label_t::centered);
		lb_state->buf().append(translator::translate(state_word));
		lb_state->set_fixed_width(D_BUTTON_WIDTH);
		lb_state->set_tooltip(tip->get_str());
		lb_state->update();
		// Close the group cell on its parent, not on the cell: the cell's own
		// child pointer is NULL because its components were added directly.
		cont_departure_preview.end_table();
		departure_tooltips.append(tip);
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
	cont_departure_preview.set_size(cont_departure_preview.get_min_size());
	// The preview wraps like the slot cards, so a long consist scrolls
	// vertically inside two position rows instead of making the window taller
	// for every row. Its minimum width follows the wrapped row (plus the pane's
	// own vertical scrollbar), so a row is never clipped sideways.
	{
		const uint32 rows = (count + ORDER_CARDS_PER_ROW - 1u) / ORDER_CARDS_PER_ROW;
		const scr_coord_val preview_row_h = max((scr_coord_val)1, cont_departure_preview.get_min_size().h / (scr_coord_val)rows);
		scrollx_departure.set_max_height(preview_row_h * DEPARTURE_VISIBLE_ROWS);
		scrollx_departure.set_min_width(cont_departure_preview.get_min_size().w + D_SCROLLBAR_WIDTH);
	}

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
	// Another type can only be added to a position that exists.
	if (order.get_count() == 0) {
		insert_alternative = false;
	}
	bt_insert_new.pressed = !is_alternative_mode();
	bt_insert_alternative.pressed = is_alternative_mode();
	bt_insert_alternative.enable(order.get_count() > 0);
	bt_add_rule_slot.enable(!is_alternative_mode());
	bt_add_vehicle.enable(selected_vehicle != NULL);
	bt_change_to_type.enable(selected_vehicle != NULL && selected_operation_slot >= 0
		&& (uint32)selected_operation_slot < order.get_count());
	// A new position always has a valid range; adding another type to an
	// existing position keeps the same input with a smaller range.
	numimp_append_target.enable(true);

	const uint32 max_target = is_alternative_mode() ? max((uint32)1, order.get_count()) : order.get_count() + 1;
	// The stored value may be outside the new range (for example after the
	// range shrinks when another-type mode is chosen). set_value() also
	// refreshes the displayed text, which set_limits() alone does not.
	const sint32 target = min(numimp_append_target.get_value(), (sint32)max_target);
	numimp_append_target.set_limits(1, (sint32)max_target);
	numimp_append_target.set_value(max(target, (sint32)1));
	const uint32 position = (uint32)max((sint32)1, numimp_append_target.get_value());

	lb_insert_meaning.buf().clear();
	if (is_alternative_mode()) {
		lb_insert_meaning.buf().printf(translator::translate("The chosen vehicle type is added as another type that may fill position %u."), position);
	}
	else if (position <= order.get_count()) {
		lb_insert_meaning.buf().printf(translator::translate("The selected vehicle is inserted as new position %u; later positions move back one place."), position);
	}
	else {
		lb_insert_meaning.buf().printf(translator::translate("The selected vehicle is added at the end as position %u."), position);
	}
	lb_insert_meaning.update();

	sync_picker_marker();
}


void consist_order_frame_t::reset_order_min_windowsize()
{
	// The order pane's minimum width follows the wrapped card grid, so the
	// cards are readable without a horizontal scrollbar. gui_scrollpane_t::
	// get_min_size() clamps the content minimum down to max_width, so max_width
	// is set from the same content here. The width is re-read only while every
	// card is compact: a widened (expanded) card then scrolls sideways instead
	// of widening the window.
	bool any_expanded = false;
	for (uint32 i = 0; i < expanded_slots.get_count(); i++) {
		if (expanded_slots[i]) {
			any_expanded = true;
			break;
		}
	}
	if (!any_expanded) {
		order_pane_width = cont_order.get_min_size().w;
		// A stale horizontal offset would hide the left of the cards while the
		// bar is hidden.
		scroll_order.set_scroll_position(0, scroll_order.get_scroll_y());
	}
	// A horizontal scrollbar is only needed for a widened (expanded) card;
	// compact cards fit the wrapped grid.
	scroll_order.set_show_scroll_x(any_expanded);
	scroll_order.set_min_width(max(order_pane_width, (scr_coord_val)1) + D_SCROLLBAR_WIDTH);
	reset_min_windowsize();
	// The vertical scrollbar takes its width out of the pane's viewport, and
	// the pane minimum never exceeds the content minimum, so the reservation
	// lives in the window minimum; otherwise the rightmost card column loses
	// the scrollbar's width at the minimum window size.
	if (scroll_order.is_scroll_y_visible()) {
		set_min_windowsize(get_min_windowsize() + scr_size(D_SCROLLBAR_WIDTH, 0));
	}
	// The horizontal scrollbar takes its height out of the pane's viewport
	// (gui_scrollpane_t::set_size), but gui_scrollpane_t::get_min_size clamps
	// the pane minimum DOWN to the content minimum and never above it, so
	// the reservation must live in the window minimum: without it the cards'
	// bottom row sits one scrollbar height below the viewport and needs
	// vertical scrolling even on an unclamped screen. It is still needed for
	// expanded cards, which can be wider than the wrapped grid.
	if (scroll_order.is_scroll_x_visible()) {
		set_min_windowsize(get_min_windowsize() + scr_size(0, D_SCROLLBAR_HEIGHT));
	}
}


void consist_order_frame_t::draw(scr_coord pos, scr_size size)
{
	if (player != welt->get_active_player() || !schedule->get_count()) { destroy_win(this); }
	// The cards finish sizing on their first draw, after init_table measured
	// them, so the order pane's cap is measured here from the wrapped card
	// grid: ORDER_VISIBLE_ROWS complete rows, with any further row reachable by
	// vertical scrolling instead of making the window taller.
	const uint32 order_rows = max((uint32)1, (order.get_count() + ORDER_CARDS_PER_ROW - 1) / ORDER_CARDS_PER_ROW);
	const scr_coord_val order_content = cont_order.get_min_size().h;
	// Vertical chrome inside cont_order: its own top and bottom margins plus
	// the overview's bottom margin.
	const scr_coord_val order_chrome = D_V_SPACE + 2 * D_SCROLLBAR_HEIGHT;
	const scr_coord_val order_row_h = max(order_pane_min_floor, (order_content - order_chrome) / (scr_coord_val)order_rows);
	const scr_coord_val order_cap = max(order_pane_min_floor, min(order_content, order_row_h * ORDER_VISIBLE_ROWS + order_chrome));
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
		destroy_win(magic_change_traction);
		destroy_win(magic_traction_type_picker);
		destroy_win(magic_traction_rule_picker);
		destroy_win(magic_traction_spare_prompt);
		destroy_win(magic_traction_spares);
		save_order();
		return false;
	}
	return gui_frame_t::infowin_event(ev);
}


bool consist_order_frame_t::action_triggered(gui_action_creator_t *comp, value_t v)
{
	// [OPERATIONS]
	if (comp == &bt_change_traction) {
		open_change_traction();
		return true;
	}
	else if (comp == &bt_fill_from_representative) {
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
	else if (comp == representative_selector.get_choose_button()) {
		open_representative_picker();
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
		// The filter panel's width is part of the active tab's minimum only
		// while it is visible, so re-read the window minimum.
		reset_order_min_windowsize();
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
		// A copied list is a new target: the picker goes back to adding at
		// the end. init_input_value_range() must raise the input limit from
		// the new order length before set_value() clamps the target.
		insert_alternative = false;
		init_input_value_range();
		numimp_append_target.set_value(order.get_count() + 1);
		init_input_value_range();
		refresh_picker_list();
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
		refresh_picker_list();
	}
	// [VEHICLE PICKER]
	else if( comp==&bt_insert_new || comp==&bt_insert_alternative ) {
		// The two buttons are mutually exclusive; adding another type needs a
		// position to attach to, which init_input_value_range() enforces.
		insert_alternative = comp==&bt_insert_alternative && order.get_count() > 0;
		init_input_value_range();
		// The target slot decides the category and connection gates.
		refresh_picker_list();
	}
	else if( comp==&bt_connectable_vehicle_filter ) {
		bt_connectable_vehicle_filter.pressed ^= 1;
		refresh_picker_list();
	}
	else if(comp==&bt_show_unidirectional ) {
		bt_show_unidirectional.pressed ^= 1;
		refresh_picker_list();
	}
	else if( comp==&bt_show_powered || comp==&bt_show_unpowered || comp==&engine_filter ) {
		// square_automatic buttons already flipped pressed; combos report selection.
		refresh_picker_list();
	}
	else if( comp==&numimp_append_target ) {
		// The position decides the slot-category and connection gates, and
		// the sentence and marker follow it.
		init_input_value_range();
		refresh_picker_list();
	}
	else if( comp==&bt_add_vehicle ) {
		if (!selected_vehicle) {
			create_win(new news_img("No vehicle selected!"), w_time_delete, magic_none);
			return true;
		}
		const uint32 count = order.get_count();
		const uint32 position = (uint32)max((sint32)1, numimp_append_target.get_value());
		if (is_alternative_mode() && count > 0) {
			// Another acceptable type for the existing position.
			const uint32 target = min(position - 1, count - 1);
			if (order.append_vehicle_at(target, selected_vehicle)) {
				order.touch();
			}
		}
		else {
			// A new position: insert before the chosen position, or append
			// when the chosen position is one past the end.
			const uint32 insert_at = min(position - 1, count);
			consist_order_element_t new_elem;
			new_elem.append_vehicle(selected_vehicle);
			order.insert_at(insert_at, new_elem);
			// The next add targets the position after the one just filled.
			// set_value() clamps against the old limits, so the new limit from
			// the longer order must be applied first.
			init_input_value_range();
			numimp_append_target.set_value(max((sint32)2, (sint32)position + 1));
		}
		init_input_value_range();
		cont_order_overview.mark_selection_dirty();
	}
	else if( comp==&bt_add_rule_slot ) {
		if (is_alternative_mode()) {
			return true;
		}
		const uint32 count = order.get_count();
		const uint32 insert_at = min((uint32)max((sint32)1, numimp_append_target.get_value()) - 1, count);
		consist_order_element_t new_elem;
		new_elem.append_rule();
		new_elem.set_catg_index(consist_order_element_t::any_catg_index);
		order.insert_at(insert_at, new_elem);
		order.touch();
		init_input_value_range();
		open_rule_editor(&order, insert_at, 0);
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
		// The marker only exists on the Vehicle picker tab; sync_picker_marker
		// clears it on every other tab. A switch to the picker also refits the
		// specification pane and the list to the screen.
		if (tabs.get_active_tab_index() == 2) {
			fit_picker_assembler_to_screen();
		}
		sync_picker_marker();
		// The tabs panel reports the active page's minimum size, so a tab
		// change can grow or shrink the window; re-read the minimum before
		// the resize below.
		reset_order_min_windowsize();
	}
	resize(scr_size(0,0));
	return false;
}


// TODO: filter, consider connection
// v-shape filter, catg filter
// TODO: Consider vehicle reversal
// NOTE: The execution of consist orders entails, for reversed consists, de-reversing it, adding the new vehicle and then reversing it again.
// Rebuild the Consist copier list and the Vehicle picker's type list. The
// picker list is the depot window's assembler list, filtered through
// single_type_accepts(); the assembler calls update_data() at the end of the
// rebuild, so this function must not call build_vehicle_lists() again.
void consist_order_frame_t::build_vehicle_list()
{
	// The halt filters list lines and consists registered at a halt. A depot
	// entry has no halt, so those filters cannot apply; the list then contains
	// the player's vehicles and consists without a halt filter.
	const bool search_only_halt_convoy = halt.is_bound() && bt_filter_halt_convoy.pressed;
	const bool search_only_line_convoy = halt.is_bound() && bt_filter_line_convoy.pressed;

	own_convoys.clear();
	scl_convoys.clear_elements();
	scl_convoys.set_selection(-1);

	old_order_count = order.get_count();
	old_order_mod_count = order.get_mod_count();

	// list only own vehicles
	for (auto const cnv : world()->convoys()) {
		if((cnv->get_owner() == player || cnv->get_owner()->allows_access_to(player->get_player_nr()) && player->allows_access_to(cnv->get_owner()->get_player_nr())) && cnv->front()->get_waytype()==schedule->get_waytype())
		{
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
	scl_convoys.refresh();
	if (!found) {
		// The selected one has been lost from the list. So turn off the display as well. Otherwise the execute button will cause confusion.
		selected_convoy = convoihandle_t();
	}
	update_convoy_info();
	if (picker_controls_ready) {
		picker_assembler.build_vehicle_lists();
	}
	reset_order_min_windowsize();
	resize(scr_size(0,0));
}


// The tab's own type filters. The assembler applies the depot window's filters
// (name, goods, new, outdated, obsolete) to the same list, so the two sets
// intersect. The coupling gate is not a filter of this function: see
// picker_type_connects().
bool consist_order_frame_t::is_filtered(const vehicle_desc_t *veh_type) const
{
	const int filter_engine_type = engine_filter_selection();
	// Alternative mode: the slot's category is fixed by its first alternative,
	// so only vehicles of that category qualify (consist_order_element_t::
	// append_vehicle refuses the rest). The wildcard category and an empty
	// slot accept anything.
	if (is_alternative_mode() && order.get_count()) {
		const uint32 target = picker_target_slot();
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
	// Inclusive pair: an unchecked class is hidden; both off shows nothing.
	if (!bt_show_powered.pressed && veh_type->get_power()) {
		return true;
	}
	else if (!bt_show_unpowered.pressed && !veh_type->get_power()) {
		return true;
	}
	if (filter_engine_type > 0 && (uint8)veh_type->get_engine_type() != filter_engine_type - 1) {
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


// Explain the list to the player: whether it makes a consist that can run, and,
// when the entry divides or joins a consist, which part of the consist the list
// describes. The wording avoids the internal vocabulary: the list is simply the
// consist's vehicles, from the front to the rear, in the direction it travels.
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
				lb_order_check.buf().append(translator::translate("The list makes a complete consist."));
			}
			break;

		case consist_order_check_t::empty_list:
			colour = COL_WARNING;
			lb_order_check.buf().append(translator::translate("The list has no vehicles."));
			order_check_buf.append(translator::translate("Add the vehicles that the consist\nshould have at this stop."));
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

	// Which part of a divided or joined consist this list describes. Shown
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
				order_check_buf.printf(translator::translate("This list is the part of the consist that stays.\nThe rest goes to %s at this stop."), (const char *)target_name);
			}
			else if (entry.target_id_uncouple == 0)
			{
				order_check_buf.append(translator::translate("This list is the part of the consist that stays.\nThe rest is left at this stop."));
			}
			else
			{
				order_check_buf.append(translator::translate("This list is the part of the consist that stays.\nThe rest goes to another consist at this stop."));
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
				order_check_buf.printf(translator::translate("This list is the consist after it has taken\nvehicles from %s at this stop."), (const char *)target_name);
			}
			else
			{
				order_check_buf.append(translator::translate("This list is the consist after it has taken\nvehicles from another consist at this stop."));
			}
		}

		if (entry.is_flag_set(schedule_entry_t::couple) || entry.is_flag_set(schedule_entry_t::uncouple))
		{
			if (order_check_buf.len() > 0)
			{
				order_check_buf.append("\n");
			}
			order_check_buf.append(translator::translate("Each side of a divided or joined consist\nmust be able to run on its own."));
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
	// from the window: a consist that is running backwards is still listed from
	// its front. State it whenever there is a list at all.
	if (order.get_count() > 0)
	{
		if (order_check_buf.len() > 0)
		{
			order_check_buf.append("\n");
		}
		order_check_buf.append(translator::translate("The list runs from the front of the consist\nto the rear, in the direction it travels."));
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


// refresh labels, call when entry changed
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


// ---------------------------------------------------------------------------
// Locomotive and horses change shortcut
// ---------------------------------------------------------------------------

static bool traction_desc_is_powered_unit(const vehicle_desc_t *desc)
{
	return desc != NULL && desc->get_power() > 0 && desc->get_total_capacity() == 0;
}


static void analyse_traction_consist(const convoihandle_t &cnv, traction_change_analysis_t &out)
{
	out = traction_change_analysis_t();
	if (!cnv.is_bound() || cnv->get_vehicle_count() == 0)
	{
		return;
	}
	vector_tpl<vehicle_t*> forward;
	cnv->get_forward_consist(forward);
	const uint32 count = forward.get_count();
	for (uint32 i = 0; i < count; i++)
	{
		out.descs.append(forward[i]->get_desc());
	}
	out.in_group.set_count(count);
	for (uint32 i = 0; i < count; i++)
	{
		out.in_group[i] = false;
	}

	uint32 i = 0;
	while (i < count)
	{
		const vehicle_desc_t *desc = out.descs[i];
		if (traction_desc_is_powered_unit(desc))
		{
			slist_tpl<const vehicle_desc_t*> chain;
			get_compulsory_coupling_chain(desc, chain);
			const uint32 chain_count = chain.get_count();
			bool matches = chain_count > 0 && i + chain_count <= count;
			for (uint32 j = 0; matches && j < chain_count; j++)
			{
				if (out.descs[i + j] != chain.at(j) || out.descs[i + j]->get_total_capacity() != 0)
				{
					matches = false;
				}
			}
			if (matches)
			{
				traction_change_group_t group;
				group.start = i;
				group.count = chain_count;
				for (uint32 j = 0; j < chain_count; j++)
				{
					out.in_group[i + j] = true;
					if (out.descs[i + j]->get_power() > 0)
					{
						group.powered_units++;
					}
				}
				out.groups.append(group);
				out.powered_units += group.powered_units;
				i += chain_count;
				continue;
			}
			// A powered traction vehicle whose compulsory partner is absent
			// still stands alone as a replaceable traction unit.
			traction_change_group_t group;
			group.start = i;
			group.count = 1;
			group.powered_units = 1;
			out.groups.append(group);
			out.in_group[i] = true;
			out.powered_units++;
			i++;
			continue;
		}
		i++;
	}

	bool payload_follows = false;
	for (uint32 n = 0; n < count && !payload_follows; n++)
	{
		const vehicle_desc_t *desc = out.descs[n];
		if (out.in_group[n] || desc == NULL || desc->get_power() != 0 || desc->get_total_capacity() == 0)
		{
			continue;
		}
		for (uint32 g = 0; g < out.groups.get_count(); g++)
		{
			const traction_change_group_t &group = out.groups[g];
			if (n >= group.start + group.count)
			{
				payload_follows = true;
				break;
			}
		}
	}
	out.eligible = out.groups.get_count() > 0 && payload_follows;

	uint16 traction_mask = 0;
	for (uint32 g = 0; g < out.groups.get_count(); g++)
	{
		const traction_change_group_t &group = out.groups[g];
		for (uint32 j = 0; j < group.count; j++)
		{
			const vehicle_desc_t *desc = out.descs[group.start + j];
			if (desc->get_power() > 0)
			{
				traction_mask |= desc->get_traction_type();
			}
		}
	}
	out.horses = traction_mask != 0
		&& (traction_mask & (1u << vehicle_desc_t::bio)) != 0
		&& (traction_mask & ~(1u << vehicle_desc_t::bio)) == 0;
}


static bool traction_desc_matches_spec(const vehicle_desc_t *desc, const traction_replacement_spec_t &spec)
{
	if (!traction_desc_is_powered_unit(desc))
	{
		return false;
	}
	switch (spec.choice)
	{
		case traction_choice_same:
			return spec.same_types.is_contained(desc);
		case traction_choice_different:
			return spec.target_type != NULL && desc == spec.target_type;
		case traction_choice_flexible:
			return spec.has_rule && !spec.rule.empty
				&& vehicle_t::desc_matches_rule(desc, goods_manager_t::INDEX_NONE, spec.rule);
		default:
			return false;
	}
}


static void append_specific_traction_slot(consist_order_t &order, const vehicle_desc_t *desc, bool replace, bool optional)
{
	if (desc == NULL)
	{
		return;
	}
	consist_order_element_t elem;
	if (!elem.append_vehicle(desc))
	{
		return;
	}
	elem.set_replace(replace);
	elem.set_optional(optional);
	order.append(elem);
}


static void append_traction_slot(consist_order_t &order, const vehicle_desc_t *first, const vehicle_desc_t *second, bool replace, bool optional)
{
	consist_order_element_t elem;
	if (first != NULL && !elem.append_vehicle(first))
	{
		first = NULL;
	}
	if (second != NULL && second != first)
	{
		elem.append_vehicle(second);
	}
	if (elem.get_count() == 0)
	{
		return;
	}
	elem.set_replace(replace);
	elem.set_optional(optional);
	order.append(elem);
}


static void append_rule_traction_slot(consist_order_t &order, const vehicle_description_element &rule, bool replace, bool optional)
{
	consist_order_element_t elem;
	elem.append_rule();
	elem.access_vehicle_description(0) = rule;
	elem.set_replace(replace);
	elem.set_optional(optional);
	order.append(elem);
}


// Number of replacement chains that each analysed traction group receives for
// a requested total number of chains. Groups are weighted by their powered
// unit count. A request of zero, or one equal to the total weight, keeps one
// chain per powered unit, which is the default. Otherwise the chains are
// distributed proportionally by largest remainder: each group first receives
// floor(request * weight / total_weight) chains, and the remaining chains go
// one each to the groups with the largest remainder (request * weight) %
// total_weight, ties to the earlier group. A group can receive zero chains;
// the caller then leaves that group out of the order and the preview.
static void allocate_traction_copies(const traction_change_analysis_t &analysis, uint32 requested, vector_tpl<uint32> &copies)
{
	const uint32 group_count = analysis.groups.get_count();
	copies.clear();
	copies.set_count(group_count);
	uint32 total_weight = 0;
	for (uint32 g = 0; g < group_count; g++)
	{
		total_weight += max(1u, analysis.groups[g].powered_units);
	}
	if (requested == 0 || total_weight == 0 || requested == total_weight)
	{
		for (uint32 g = 0; g < group_count; g++)
		{
			copies[g] = max(1u, analysis.groups[g].powered_units);
		}
		return;
	}

	uint32 assigned = 0;
	for (uint32 g = 0; g < group_count; g++)
	{
		const uint32 weight = max(1u, analysis.groups[g].powered_units);
		copies[g] = (uint32)(((uint64)requested * weight) / total_weight);
		assigned += copies[g];
	}

	vector_tpl<bool> has_extra;
	has_extra.set_count(group_count);
	for (uint32 g = 0; g < group_count; g++)
	{
		has_extra[g] = false;
	}
	uint32 leftover = requested > assigned ? requested - assigned : 0;
	while (leftover > 0)
	{
		uint32 best = UINT32_MAX_VALUE;
		uint64 best_remainder = 0;
		for (uint32 g = 0; g < group_count; g++)
		{
			if (has_extra[g])
			{
				continue;
			}
			const uint32 weight = max(1u, analysis.groups[g].powered_units);
			const uint64 remainder = ((uint64)requested * weight) % total_weight;
			if (best == UINT32_MAX_VALUE || remainder > best_remainder)
			{
				best = g;
				best_remainder = remainder;
			}
		}
		if (best == UINT32_MAX_VALUE)
		{
			break;
		}
		copies[best]++;
		has_extra[best] = true;
		leftover--;
	}
}


// Build the end-state order from the analysed formation and the chosen change.
static void build_traction_order(const traction_change_analysis_t &analysis,
	const traction_replacement_spec_t &spec, bool alternating,
	consist_order_t &out, vector_tpl<uint32> &replaced_slots)
{
	out = consist_order_t();
	replaced_slots.clear();
	// One entry per analysed group: the number of replacement chains that the
	// group receives for a specific target type.
	vector_tpl<uint32> group_copies;
	if (spec.choice == traction_choice_different && spec.target_type != NULL)
	{
		allocate_traction_copies(analysis, spec.target_count, group_copies);
	}
	const uint32 count = analysis.descs.get_count();
	uint32 i = 0;
	while (i < count)
	{
		const bool in_group = i < analysis.in_group.get_count() && analysis.in_group[i];
		if (!in_group)
		{
			append_specific_traction_slot(out, analysis.descs[i], false, false);
			i++;
			continue;
		}
		uint32 group_index = UINT32_MAX_VALUE;
		for (uint32 g = 0; g < analysis.groups.get_count(); g++)
		{
			if (analysis.groups[g].start == i)
			{
				group_index = g;
				break;
			}
		}
		if (group_index == UINT32_MAX_VALUE)
		{
			i++;
			continue;
		}
		const traction_change_group_t &group = analysis.groups[group_index];
		const uint32 copies = max(1u, group.powered_units);
		if (spec.choice == traction_choice_same)
		{
			for (uint32 j = 0; j < group.count; j++)
			{
				replaced_slots.append(out.get_count());
				append_specific_traction_slot(out, analysis.descs[group.start + j], true, false);
			}
		}
		else if (spec.choice == traction_choice_different && spec.target_type != NULL)
		{
			slist_tpl<const vehicle_desc_t*> target_chain;
			get_compulsory_coupling_chain(spec.target_type, target_chain);
			const uint32 target_count = target_chain.get_count();
			const uint32 target_copies = group_index < group_copies.get_count() ? group_copies[group_index] : 0;
			if (target_count > 0 && target_copies > 0)
			{
				if (alternating && target_copies == 1 && group.powered_units == 1)
				{
					const uint32 slots = max(group.count, target_count);
					for (uint32 j = 0; j < slots; j++)
					{
						const vehicle_desc_t *target = j < target_count ? target_chain.at(j) : NULL;
						const vehicle_desc_t *source = j < group.count ? analysis.descs[group.start + j] : NULL;
						const bool optional = (target == NULL) != (source == NULL);
						replaced_slots.append(out.get_count());
						append_traction_slot(out, target, source, true, optional);
					}
				}
				else
				{
					for (uint32 copy = 0; copy < target_copies; copy++)
					{
						for (uint32 j = 0; j < target_count; j++)
						{
							replaced_slots.append(out.get_count());
							append_specific_traction_slot(out, target_chain.at(j), true, false);
						}
					}
				}
			}
		}
		else if (spec.choice == traction_choice_flexible && spec.has_rule)
		{
			for (uint32 copy = 0; copy < copies; copy++)
			{
				replaced_slots.append(out.get_count());
				append_rule_traction_slot(out, spec.rule, true, false);
				for (uint32 c = 0; c < spec.companion_slots; c++)
				{
					append_rule_traction_slot(out, spec.companion_rule, true, true);
				}
			}
		}
		i = group.start + group.count;
	}
}


static bool traction_order_valid(const traction_change_analysis_t &analysis, const traction_replacement_spec_t &spec, bool alternating)
{
	consist_order_t test_order;
	vector_tpl<uint32> slots;
	build_traction_order(analysis, spec, alternating, test_order, slots);
	vector_tpl<const vehicle_desc_t*> empty_pool;
	return test_order.check(empty_pool).reason == consist_order_check_t::ok;
}


// Whether the current entry is an automatic or forced range stop for the
// representative consist, using the same calculation as the schedule window.
static bool traction_entry_is_range_stop(schedule_t *schedule, uint8 index, player_t *player, convoi_t *cnv)
{
	if (schedule == NULL || cnv == NULL || index >= schedule->get_count())
	{
		return false;
	}
	if (world()->get_settings().get_simplified_maintenance())
	{
		return false;
	}
	if (schedule->entries[index].is_flag_set(schedule_entry_t::force_range_stop))
	{
		return true;
	}
	const uint16 full_range = cnv->get_min_range();
	if (full_range == 0)
	{
		return false;
	}
	const waytype_t wt = schedule->get_waytype();
	const uint16 traction_types = cnv->get_traction_types();
	uint8 start_index = 0;
	bool reversed = cnv->get_reverse_schedule();
	const schedule_t *live_schedule = cnv->get_schedule();
	if (live_schedule != NULL && live_schedule->get_count() > 0)
	{
		start_index = live_schedule->get_current_stop();
		if (start_index >= schedule->get_count())
		{
			start_index = 0;
		}
	}
	const uint64 steps_per_km = (uint64)world()->get_settings().get_steps_per_km();
	const uint64 full_steps = (uint64)full_range * steps_per_km;
	uint64 remaining_steps = cnv->get_min_remaining_range_steps();
	if (remaining_steps == UINT64_MAX_VALUE)
	{
		remaining_steps = full_steps;
	}
	else
	{
		remaining_steps = min(remaining_steps, full_steps);
	}
	const route_distance_cache_t &cache = cnv->get_route_distance_cache();
	bool automatic[256] = { false };
	const uint32 count = schedule->get_count();
	const uint32 steps = (schedule->is_mirrored() && count > 1) ? (count * 2 - 2) : count;
	uint8 walk_index = start_index;
	bool walk_reversed = reversed;
	for (uint32 step = 0; step < steps; step++)
	{
		if (schedule->is_replenishment_point(walk_index, player, wt, traction_types))
		{
			uint8 next_index;
			bool next_reversed;
			uint64 distance = 0;
			bool has_next = cache.sum_to_next_replenishment(schedule, player, wt, traction_types, walk_index, walk_reversed, distance);
			if (!has_next)
			{
				has_next = schedule->find_next_replenishment_point_steps(player, wt, traction_types, walk_index, walk_reversed, next_index, next_reversed, distance);
			}
			if (!has_next || distance > remaining_steps)
			{
				automatic[walk_index] = true;
				remaining_steps = full_steps;
			}
			else
			{
				remaining_steps -= distance;
			}
		}
		schedule->increment_index(&walk_index, &walk_reversed);
	}
	return automatic[index];
}


struct traction_route_driver_t : public test_driver_t
{
	vehicle_t *master;
	waytype_t waytype;
	bool require_electrified;
	traction_route_driver_t(vehicle_t *master_, waytype_t wt, bool require_electric)
		: master(master_), waytype(wt), require_electrified(require_electric) {}

	bool check_next_tile(const grund_t *gr) const OVERRIDE
	{
		return master->check_next_tile(gr);
	}
	bool check_next_tile_for_route(const grund_t *gr) const OVERRIDE
	{
		if (!master->check_next_tile_for_route(gr))
		{
			return false;
		}
		if (!require_electrified)
		{
			return true;
		}
		const weg_t *way = gr != NULL ? gr->get_weg(waytype) : NULL;
		return way != NULL && way->is_electrified();
	}
	ribi_t::ribi get_ribi(const grund_t *gr) const OVERRIDE
	{
		return master->get_ribi(gr);
	}
	waytype_t get_waytype() const OVERRIDE
	{
		return waytype;
	}
	int get_cost(const grund_t *gr, const sint32 max_speed, ribi_t::ribi from) OVERRIDE
	{
		return master->get_cost(gr, max_speed, from);
	}
	bool is_target(const grund_t *gr, const grund_t *start) OVERRIDE
	{
		return master->is_target(gr, start);
	}
};


static bool traction_waytype_is_rail_for_electrification(waytype_t wt)
{
	return wt == track_wt || wt == narrowgauge_wt || wt == monorail_wt || wt == maglev_wt;
}


// 0: no route, 1: a route exists but is not fully electrified, 2: a fully
// electrified route exists.
static int traction_leg_electrification(convoi_t *cnv, waytype_t wt, koord3d from, koord3d to)
{
	if (cnv == NULL || cnv->get_vehicle_count() == 0)
	{
		return 0;
	}
	vehicle_t *driver = cnv->front();
	if (driver == NULL)
	{
		return 0;
	}
	const sint32 max_speed_kmh = speed_to_kmh(cnv->get_min_top_speed());
	const uint32 axle_load = cnv->get_highest_axle_load();
	const bool tall = cnv->has_tall_vehicles();
	const sint32 tile_length = cnv->get_true_tile_length();
	const uint32 weight_tons = (uint32)(cnv->get_weight_summary().weight / 1000);
	route_t route;
	traction_route_driver_t electrified_driver(driver, wt, true);
	const bool intr_was_enabled = intr_is_enabled();
	intr_disable();
	route_t::route_result_t result = route.calc_route(world(), from, to, &electrified_driver,
		max_speed_kmh, axle_load, tall, tile_length, SINT64_MAX_VALUE, weight_tons);
	if (intr_was_enabled)
	{
		intr_enable();
	}
	if (result == route_t::valid_route || result == route_t::valid_route_halt_too_short)
	{
		return 2;
	}
	route.clear();
	traction_route_driver_t normal_driver(driver, wt, false);
	intr_disable();
	result = route.calc_route(world(), from, to, &normal_driver,
		max_speed_kmh, axle_load, tall, tile_length, SINT64_MAX_VALUE, weight_tons);
	if (intr_was_enabled)
	{
		intr_enable();
	}
	if (result == route_t::valid_route || result == route_t::valid_route_halt_too_short)
	{
		return 1;
	}
	return 0;
}


static bool traction_entry_is_electrification_boundary(schedule_t *schedule, uint8 index, convoi_t *cnv)
{
	if (schedule == NULL || cnv == NULL || index == 255 || schedule->get_count() < 2)
	{
		return false;
	}
	const waytype_t wt = schedule->get_waytype();
	if (!traction_waytype_is_rail_for_electrification(wt))
	{
		return false;
	}
	const uint32 count = schedule->get_count();
	// Prior legs are the consecutive legs from the first schedule entry to this
	// entry in schedule order. A boundary needs at least one preceding leg.
	if (index == 0 || index >= count)
	{
		return false;
	}
	bool all_prior_electrified = true;
	bool all_prior_non_electrified = true;
	for (uint8 i = 0; i < index; i++)
	{
		const int state = traction_leg_electrification(cnv, wt, schedule->entries[i].pos, schedule->entries[i + 1].pos);
		if (state != 2)
		{
			all_prior_electrified = false;
		}
		if (state != 1)
		{
			all_prior_non_electrified = false;
		}
		if (!all_prior_electrified && !all_prior_non_electrified)
		{
			return false;
		}
	}
	const uint8 next_index = (uint8)((index + 1) % count);
	if (next_index == index)
	{
		return false;
	}
	const int next_state = traction_leg_electrification(cnv, wt, schedule->entries[index].pos, schedule->entries[next_index].pos);
	if (next_state == 0)
	{
		// No route at all: the next leg is not connected, so it is not an
		// electrification boundary.
		return false;
	}
	if (all_prior_electrified && next_state == 1)
	{
		return true;
	}
	if (all_prior_non_electrified && next_state == 2)
	{
		return true;
	}
	return false;
}


static bool traction_stop_has_varied_line_consists(const consist_order_frame_t *owner)
{
	if (owner == NULL || owner->get_schedule_owner() == NULL)
	{
		return false;
	}
	schedule_gui_t *sg = owner->get_schedule_owner();
	if (sg->get_cnv().is_bound() || !sg->get_line().is_bound())
	{
		return false;
	}
	linehandle_t line = sg->get_line();
	if (line->count_convoys() < 2)
	{
		return false;
	}
	const vehicle_desc_t *first_type = NULL;
	for (uint32 i = 0; i < line->count_convoys(); i++)
	{
		const convoihandle_t cnv = line->get_convoy(i);
		if (!cnv.is_bound())
		{
			continue;
		}
		vector_tpl<vehicle_t*> forward;
		cnv->get_forward_consist(forward);
		const vehicle_desc_t *type = NULL;
		for (uint32 j = 0; j < forward.get_count(); j++)
		{
			const vehicle_desc_t *desc = forward[j]->get_desc();
			if (traction_desc_is_powered_unit(desc))
			{
				type = desc;
				break;
			}
		}
		if (type == NULL)
		{
			continue;
		}
		if (first_type == NULL)
		{
			first_type = type;
		}
		else if (first_type != type)
		{
			return true;
		}
	}
	return false;
}


static uint32 traction_count_stop_units(const traction_spare_context_t &context, convoihandle_t representative, uint16 taker_line_id)
{
	if (!context.halt.is_bound())
	{
		return 0;
	}
	const sint64 now = world()->get_ticks();
	vector_tpl<vehicle_t*> available;
	for (auto cnv : context.halt->get_laid_over())
	{
		if (!cnv.is_bound())
		{
			continue;
		}
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *v = cnv->get_vehicle(i);
			if (v == NULL)
			{
				continue;
			}
			if (convoi_t::pool_vehicle_ineligibility(v, cnv.get_rep(), context.waytype,
				representative.is_bound() ? representative.get_id() : 0, taker_line_id) != convoi_t::pool_eligible)
			{
				continue;
			}
			available.append(v);
		}
	}
	vector_tpl<bool> used;
	used.set_count(available.get_count());
	for (uint32 i = 0; i < available.get_count(); i++)
	{
		used[i] = false;
	}
	uint32 units = 0;
	for (uint32 i = 0; i < available.get_count(); i++)
	{
		if (used[i])
		{
			continue;
		}
		vehicle_t *v = available[i];
		const vehicle_desc_t *desc = v->get_desc();
		if (!traction_desc_matches_spec(desc, context.spec))
		{
			continue;
		}
		if (context.spec.choice == traction_choice_same
			&& v->needs_replenishment()
			&& !(context.halt->can_replenish(context.waytype, desc->get_traction_type())
				&& context.halt->is_loose_vehicle_replenishment_due(v, now)))
		{
			continue;
		}
		slist_tpl<const vehicle_desc_t*> chain;
		get_compulsory_coupling_chain(desc, chain);
		vector_tpl<uint32> chain_used;
		chain_used.append(i);
		bool complete = true;
		for (uint32 c = 0; c < chain.get_count(); c++)
		{
			if (chain.at(c) == desc)
			{
				continue;
			}
			bool found = false;
			for (uint32 j = 0; j < available.get_count(); j++)
			{
				if (used[j] || j == i || available[j]->get_desc() != chain.at(c))
				{
					continue;
				}
				used[j] = true;
				chain_used.append(j);
				found = true;
				break;
			}
			if (!found)
			{
				complete = false;
				break;
			}
		}
		if (!complete)
		{
			for (uint32 c = 0; c < chain_used.get_count(); c++)
			{
				if (chain_used[c] != i)
				{
					used[chain_used[c]] = false;
				}
			}
			continue;
		}
		used[i] = true;
		units++;
	}
	return units;
}


void gui_traction_strip_t::draw(scr_coord offset)
{
	if (descs.empty())
	{
		return;
	}
	scr_coord_val run = 0;
	scr_coord_val left = 0, top = 0, right = 0, bottom = 0;
	for (uint32 i = 0; i < descs.get_count(); i++)
	{
		const vehicle_desc_t *desc = descs[i];
		if (desc == NULL)
		{
			continue;
		}
		const image_id image = desc->get_image_id(ribi_t::dir_southwest, goods_manager_t::none);
		scr_coord_val x = 0, y = 0, w = 0, h = 0;
		display_get_base_image_offset(image, &x, &y, &w, &h);
		if (i == 0)
		{
			left = x;
			right = x + w;
			top = y;
			bottom = y + h;
		}
		else
		{
			left = min(left, run + x);
			top = min(top, y);
			right = max(right, run + x + w);
			bottom = max(bottom, y + h);
		}
		run += max(1, (w * 2) / 3);
	}
	const scr_coord_val content_w = right - left;
	const scr_coord_val content_h = bottom - top;
	scr_coord_val start_x = offset.x + pos.x + (size.w - content_w) / 2 - left;
	scr_coord_val start_y = offset.y + pos.y + (size.h - content_h) / 2 - top;
	run = 0;
	PUSH_CLIP(offset.x + pos.x, offset.y + pos.y, size.w, size.h);
	for (uint32 i = 0; i < descs.get_count(); i++)
	{
		const vehicle_desc_t *desc = descs[i];
		if (desc == NULL)
		{
			continue;
		}
		const image_id image = desc->get_image_id(ribi_t::dir_southwest, goods_manager_t::none);
		scr_coord_val x = 0, y = 0, w = 0, h = 0;
		display_get_base_image_offset(image, &x, &y, &w, &h);
		if (faded)
		{
			display_base_img_blend(image, start_x + run, start_y, player_nr, TRANSPARENT50_FLAG, false, true);
		}
		else
		{
			display_base_img(image, start_x + run, start_y, player_nr, false, true);
		}
		run += max(1, (w * 2) / 3);
	}
	POP_CLIP();
}


scr_size gui_traction_strip_t::get_min_size() const
{
	scr_coord_val run = 0;
	scr_coord_val left = 0, top = 0, right = 0, bottom = 0;
	uint32 shown = 0;
	for (uint32 i = 0; i < descs.get_count(); i++)
	{
		const vehicle_desc_t *desc = descs[i];
		if (desc == NULL)
		{
			continue;
		}
		const image_id image = desc->get_image_id(ribi_t::dir_southwest, goods_manager_t::none);
		scr_coord_val x = 0, y = 0, w = 0, h = 0;
		display_get_base_image_offset(image, &x, &y, &w, &h);
		if (shown == 0)
		{
			left = x;
			right = x + w;
			top = y;
			bottom = y + h;
		}
		else
		{
			left = min(left, run + x);
			top = min(top, y);
			right = max(right, run + x + w);
			bottom = max(bottom, y + h);
		}
		run += max(1, (w * 2) / 3);
		shown++;
	}
	scr_size result(right - left, bottom - top);
	if (min_reserved.w > 0)
	{
		result.w = max(result.w, min_reserved.w);
	}
	if (min_reserved.h > 0)
	{
		result.h = max(result.h, min_reserved.h);
	}
	return result;
}


// Fixed cells of the traction change wizard's choice table. The preview cell
// holds a 1 to 4 vehicle chain without clipping. The description column width
// is also the wrap width of init_help_texts, so every description line fits.
static const scr_coord_val TRACTION_PREVIEW_CELL_W = 160;
static const scr_coord_val TRACTION_PREVIEW_CELL_H = 44;
static const scr_coord_val TRACTION_DESCRIPTION_CELL_W = 360;


traction_choice_row_t::traction_choice_row_t(gui_traction_strip_t *preview_, button_t *button_, gui_label_buf_t *recommended_, gui_textarea_t *description_, bool alternate_)
	: preview(preview_), button(button_), recommended(recommended_), description(description_), alternate(alternate_)
{
	add_component(preview);
	add_component(button);
	add_component(recommended);
	add_component(description);
}


void traction_choice_row_t::init_cells(scr_size preview_cell, scr_coord_val button_cell_w, scr_coord_val description_cell_w, scr_coord_val description_cell_h)
{
	preview_w = preview_cell.w;
	preview_h = preview_cell.h;
	button_w = button_cell_w;
	button_h = max((scr_coord_val)D_BUTTON_HEIGHT, (scr_coord_val)LINESPACE);
	description_w = description_cell_w;
	// The button column holds the button with the Recommended label directly
	// under it. The label's line is reserved on every row, whether or not the
	// label is visible, so a recommendation never changes the row height or
	// moves a control.
	const scr_coord_val cells_h = max(max(preview_h, button_h + D_LABEL_HEIGHT), max(description_cell_h, (scr_coord_val)D_LABEL_HEIGHT));
	row_size = scr_size(D_H_SPACE + preview_w + D_H_SPACE + button_w + D_H_SPACE + description_w + D_H_SPACE,
		cells_h + 2 * D_V_SPACE);
}


void traction_choice_row_t::set_row_style(bool recommended_, bool selected_)
{
	recommended_row = recommended_;
	selected_row = selected_;
	recommended->set_visible(recommended_);
}


void traction_choice_row_t::set_size(scr_size new_size)
{
	gui_component_t::set_size(scr_size(new_size.w, row_size.h));
	scr_coord_val x = D_H_SPACE;
	preview->set_pos(scr_coord(x, (row_size.h - preview_h) / 2));
	preview->set_size(scr_size(preview_w, preview_h));
	x += preview_w + D_H_SPACE;
	// The button and its label stack keeps one vertical position on every row,
	// because every row has one height and one reserved label line. The label
	// is centred in the button column, directly under the button.
	const scr_coord_val stack_h = button_h + D_LABEL_HEIGHT;
	const scr_coord_val stack_y = (row_size.h - stack_h) / 2;
	button->set_pos(scr_coord(x, stack_y));
	button->set_size(scr_size(button_w, button_h));
	recommended->set_pos(scr_coord(x, stack_y + button_h));
	recommended->set_size(scr_size(button_w, D_LABEL_HEIGHT));
	x += button_w + D_H_SPACE;
	description->set_pos(scr_coord(x, D_V_SPACE));
	description->set_size(scr_size(description_w, row_size.h - 2 * D_V_SPACE));
}


void traction_choice_row_t::draw(scr_coord offset)
{
	const scr_coord screen_pos = pos + offset;
	const PIXVAL background = recommended_row ? SYSCOL_TD_BACKGROUND_HIGHLIGHT
		: (alternate ? SYSCOL_LIST_BACKGROUND_ODD : SYSCOL_LIST_BACKGROUND_EVEN);
	display_fillbox_wh_clip_rgb(screen_pos.x, screen_pos.y, size.w, size.h, background, false);
	gui_container_t::draw(offset);
	display_fillbox_wh_clip_rgb(screen_pos.x, screen_pos.y + size.h - 1, size.w, 1, SYSCOL_SHADOW, false);
	if (selected_row)
	{
		display_ddd_box_clip_rgb(screen_pos.x, screen_pos.y, size.w, size.h, SYSCOL_TEXT_STRONG, SYSCOL_TEXT_STRONG);
	}
}


void change_traction_frame_t::init_help_texts()
{
	same_help_buf.clear();
	append_wrapped(same_help_buf, translator::translate(horses
		? "Changes the horses for exactly the same type, but fully replenished."
		: "Changes the locomotive for exactly the same type, but a fully replenished replacement."), TRACTION_DESCRIPTION_CELL_W);
	same_help_buf.append("\n");
	append_wrapped(same_help_buf, translator::translate(horses
		? "This is useful where the horses in a stagecoach need to stop to replenish when hauling over a long distance."
		: "This is useful where a locomotive needs to stop to replenish when hauling over a long distance."), TRACTION_DESCRIPTION_CELL_W);

	different_help_buf.clear();
	append_wrapped(different_help_buf, translator::translate(horses
		? "Changes the horses to a different type."
		: "Changes the locomotive to a different type, such as between steam or diesel and electric."), TRACTION_DESCRIPTION_CELL_W);
	different_help_buf.append("\n");
	append_wrapped(different_help_buf, translator::translate(horses
		? "This is useful where a different type of horse is wanted."
		: "This is useful at an electrification boundary."), TRACTION_DESCRIPTION_CELL_W);

	flexible_help_buf.clear();
	append_wrapped(flexible_help_buf, translator::translate(horses
		? "Changes the horses to any type of horse that matches a rule you choose, rather than one exact type."
		: "Changes the locomotive to any locomotive that matches a rule you choose, rather than one exact type."), TRACTION_DESCRIPTION_CELL_W);
	flexible_help_buf.append("\n");
	append_wrapped(flexible_help_buf, translator::translate(horses
		? "Choose a rule to see an example of what might be chosen."
		: "Choose a rule to see an example of what might be chosen."), TRACTION_DESCRIPTION_CELL_W);
}


void change_traction_frame_t::compute_recommendations()
{
	rec_same = false;
	rec_different = false;
	rec_flexible = false;
	if (!representative.is_bound() || schedule == NULL || entry_index == 255)
	{
		return;
	}
	convoi_t *cnv = representative.get_rep();
	const uint16 traction_types = cnv->get_traction_types();
	const bool stop_replenishes = halt.is_bound()
		&& schedule->is_replenishment_point(entry_index, player, waytype, traction_types);
	const bool range_stop = traction_entry_is_range_stop(schedule, entry_index, player, cnv);
	bool limited_long = false;
	for (uint32 g = 0; g < analysis.groups.get_count(); g++)
	{
		const traction_change_group_t &group = analysis.groups[g];
		for (uint32 j = 0; j < group.count; j++)
		{
			const vehicle_desc_t *desc = analysis.descs[group.start + j];
			if (desc->get_power() > 0 && desc->get_range() > 0 && desc->get_replenishment_seconds() > 900)
			{
				limited_long = true;
			}
		}
	}
	rec_same = stop_replenishes && range_stop && limited_long;

	if (traction_waytype_is_rail_for_electrification(waytype))
	{
		welt->await_convoy_threads();
		rec_different = traction_entry_is_electrification_boundary(schedule, entry_index, cnv);
	}

	bool flexible_line = traction_stop_has_varied_line_consists(owner);
	bool flexible_pool = false;
	if (halt.is_bound() && analysis.powered_units > 0)
	{
		vector_tpl<const vehicle_desc_t*> types;
		vector_tpl<uint32> counts;
		for (auto pool_cnv : halt->get_laid_over())
		{
			if (!pool_cnv.is_bound())
			{
				continue;
			}
			for (uint8 i = 0; i < pool_cnv->get_vehicle_count(); i++)
			{
				vehicle_t *v = pool_cnv->get_vehicle(i);
				if (v == NULL)
				{
					continue;
				}
				const vehicle_desc_t *desc = v->get_desc();
				if (!traction_desc_is_powered_unit(desc))
				{
					continue;
				}
				const uint16 line_id = line_bound && owner && owner->get_schedule_owner() && owner->get_schedule_owner()->get_line().is_bound()
					? owner->get_schedule_owner()->get_line().get_id() : 0;
				if (convoi_t::pool_vehicle_ineligibility(v, pool_cnv.get_rep(), waytype, representative.get_id(), line_id) != convoi_t::pool_eligible)
				{
					continue;
				}
				const uint32 existing = types.index_of(desc);
				if (existing < counts.get_count())
				{
					counts[existing]++;
				}
				else
				{
					types.append(desc);
					counts.append(1);
				}
			}
		}
		uint32 compatible_types = 0;
		uint32 total = 0;
		uint32 max_count = 0;
		for (uint32 i = 0; i < types.get_count(); i++)
		{
			traction_replacement_spec_t test_spec;
			test_spec.choice = traction_choice_different;
			test_spec.target_type = types[i];
			test_spec.waytype = waytype;
			if (!traction_order_valid(analysis, test_spec, false))
			{
				continue;
			}
			compatible_types++;
			total += counts[i];
			if (counts[i] > max_count)
			{
				max_count = counts[i];
			}
		}
		flexible_pool = compatible_types >= 2 && total >= analysis.powered_units
			&& max_count < analysis.powered_units;
	}
	rec_flexible = flexible_line || flexible_pool;
}


void change_traction_frame_t::build_spec_for_choice(traction_replacement_spec_t &spec) const
{
	spec = traction_replacement_spec_t();
	spec.choice = choice;
	spec.waytype = waytype;
	if (choice == traction_choice_same)
	{
		for (uint32 g = 0; g < analysis.groups.get_count(); g++)
		{
			const traction_change_group_t &group = analysis.groups[g];
			for (uint32 j = 0; j < group.count; j++)
			{
				const vehicle_desc_t *desc = analysis.descs[group.start + j];
				if (traction_desc_is_powered_unit(desc) && !spec.same_types.is_contained(desc))
				{
					spec.same_types.append(desc);
				}
			}
		}
	}
	else if (choice == traction_choice_different)
	{
		spec.target_type = chosen_type;
		spec.target_count = chosen_count;
	}
	else if (choice == traction_choice_flexible && has_flexible_rule)
	{
		spec.rule = flexible_rule;
		spec.has_rule = true;
		vector_tpl<const vehicle_desc_t*> pool;
		collect_vehicle_pool(player, waytype, consist_order_element_t::any_catg_index, pool);
		uint32 max_companions = 0;
		for (uint32 i = 0; i < pool.get_count(); i++)
		{
			const vehicle_desc_t *desc = pool[i];
			if (!traction_desc_is_powered_unit(desc))
			{
				continue;
			}
			if (!vehicle_t::desc_matches_rule(desc, goods_manager_t::INDEX_NONE, flexible_rule))
			{
				continue;
			}
			slist_tpl<const vehicle_desc_t*> chain;
			get_compulsory_coupling_chain(desc, chain);
			if (chain.get_count() > 1 && chain.get_count() - 1 > max_companions)
			{
				max_companions = chain.get_count() - 1;
			}
		}
		spec.companion_slots = max_companions;
		if (max_companions > 0)
		{
			spec.companion_rule = vehicle_description_element();
			spec.companion_rule.specific_vehicle = nullptr;
			spec.companion_rule.empty = false;
			spec.companion_rule.engine_type = vehicle_desc_t::MAX_TRACTION_TYPE;
			spec.companion_rule.min_power = 0;
			spec.companion_rule.max_power = 0;
			spec.companion_rule.min_capacity = 0;
			spec.companion_rule.max_capacity = 0;
		}
	}
}


void change_traction_frame_t::build_replacement_preview(const traction_replacement_spec_t &spec, vector_tpl<const vehicle_desc_t*> &out) const
{
	out.clear();
	if (spec.choice == traction_choice_same)
	{
		for (uint32 g = 0; g < analysis.groups.get_count(); g++)
		{
			const traction_change_group_t &group = analysis.groups[g];
			for (uint32 j = 0; j < group.count; j++)
			{
				out.append(analysis.descs[group.start + j]);
			}
		}
	}
	else if (spec.choice == traction_choice_different && spec.target_type != NULL)
	{
		slist_tpl<const vehicle_desc_t*> chain;
		get_compulsory_coupling_chain(spec.target_type, chain);
		vector_tpl<uint32> group_copies;
		allocate_traction_copies(analysis, spec.target_count, group_copies);
		for (uint32 g = 0; g < analysis.groups.get_count(); g++)
		{
			const uint32 copies = g < group_copies.get_count() ? group_copies[g] : 0;
			for (uint32 copy = 0; copy < copies; copy++)
			{
				for (uint32 j = 0; j < chain.get_count(); j++)
				{
					out.append(chain.at(j));
				}
			}
		}
	}
	else if (spec.choice == traction_choice_flexible && spec.has_rule)
	{
		vector_tpl<const vehicle_desc_t*> pool;
		collect_vehicle_pool(player, waytype, consist_order_element_t::any_catg_index, pool);
		const vehicle_desc_t *example = NULL;
		for (uint32 i = 0; i < pool.get_count(); i++)
		{
			if (traction_desc_is_powered_unit(pool[i])
				&& vehicle_t::desc_matches_rule(pool[i], goods_manager_t::INDEX_NONE, spec.rule))
			{
				example = pool[i];
				break;
			}
		}
		if (example != NULL)
		{
			slist_tpl<const vehicle_desc_t*> chain;
			get_compulsory_coupling_chain(example, chain);
			for (uint32 g = 0; g < analysis.groups.get_count(); g++)
			{
				const uint32 copies = max(1u, analysis.groups[g].powered_units);
				for (uint32 copy = 0; copy < copies; copy++)
				{
					for (uint32 j = 0; j < chain.get_count(); j++)
					{
						out.append(chain.at(j));
					}
				}
			}
		}
	}
}


void change_traction_frame_t::refresh_choice()
{
	bt_same.pressed = (choice == traction_choice_same);
	bt_different.pressed = (choice == traction_choice_different);
	bt_flexible.pressed = (choice == traction_choice_flexible);
	bt_same.text_color = SYSCOL_BUTTON_TEXT;
	bt_different.text_color = SYSCOL_BUTTON_TEXT;
	bt_flexible.text_color = SYSCOL_BUTTON_TEXT;
	bt_same.set_tooltip(rec_same
		? "Recommended because this is a range stop for a limited-range consist with a long replenishment time."
		: "Change to a fully replenished replacement of exactly the same type.");
	bt_different.set_tooltip(rec_different
		? "Recommended because this stop is at an electrification boundary."
		: "Choose a different locomotive or horse type.");
	bt_flexible.set_tooltip(rec_flexible
		? "Recommended because several replacement types are available or the line's consists differ."
		: "Choose a rule for a flexible replacement.");

	row_same.set_row_style(rec_same, choice == traction_choice_same);
	row_different.set_row_style(rec_different, choice == traction_choice_different);
	row_flexible.set_row_style(rec_flexible, choice == traction_choice_flexible);

	traction_replacement_spec_t spec;
	spec.choice = traction_choice_same;
	spec.waytype = waytype;
	vector_tpl<const vehicle_desc_t*> preview_same;
	build_replacement_preview(spec, preview_same);
	strip_same.set_descs(preview_same);
	strip_same.set_faded(false);

	vector_tpl<const vehicle_desc_t*> preview_different;
	traction_replacement_spec_t different_spec;
	if (chosen_type != NULL)
	{
		different_spec = traction_replacement_spec_t();
		different_spec.choice = traction_choice_different;
		different_spec.target_type = chosen_type;
		different_spec.target_count = chosen_count;
		different_spec.waytype = waytype;
		build_replacement_preview(different_spec, preview_different);
	}
	strip_different.set_descs(preview_different);
	strip_different.set_faded(false);

	vector_tpl<const vehicle_desc_t*> preview_flexible;
	if (has_flexible_rule)
	{
		spec = traction_replacement_spec_t();
		spec.choice = traction_choice_flexible;
		spec.rule = flexible_rule;
		spec.has_rule = true;
		spec.waytype = waytype;
		build_replacement_preview(spec, preview_flexible);
	}
	strip_flexible.set_descs(preview_flexible);
	strip_flexible.set_faded(true);

	bool can_commit = false;
	if (choice == traction_choice_same)
	{
		can_commit = !preview_same.empty();
	}
	else if (choice == traction_choice_different)
	{
		can_commit = chosen_type != NULL && !preview_different.empty()
			&& traction_order_valid(analysis, different_spec, mirrored && different_spec.choice == traction_choice_different);
	}
	else if (choice == traction_choice_flexible)
	{
		can_commit = has_flexible_rule && !preview_flexible.empty();
	}
	bt_commit.enable(can_commit);
	bt_same.enable(true);
	bt_different.enable(true);
	bt_flexible.enable(true);
	set_dirty();
}


change_traction_frame_t::change_traction_frame_t(player_t *player_, consist_order_frame_t *owner_)
	: gui_frame_t(translator::translate("Change locomotive here")), player(player_), owner(owner_),
	same_help(&same_help_buf), different_help(&different_help_buf), flexible_help(&flexible_help_buf),
	row_same(&strip_same, &bt_same, &lb_rec_same, &same_help, false),
	row_different(&strip_different, &bt_different, &lb_rec_different, &different_help, true),
	row_flexible(&strip_flexible, &bt_flexible, &lb_rec_flexible, &flexible_help, false)
{
	if (player != NULL)
	{
		set_owner(player);
	}
	if (owner != NULL)
	{
		halt = owner->get_edit_halt();
		schedule = owner->get_edit_schedule();
		unique_entry_id = owner->get_edit_entry_id();
		representative = owner->get_representative_convoy();
	}
	if (schedule != NULL)
	{
		waytype = schedule->get_waytype();
		entry_index = schedule->get_entry_from_unique_id(unique_entry_id);
		if (entry_index != 255)
		{
			destination = schedule->entries[entry_index].pos;
		}
		mirrored = schedule->is_mirrored();
	}
	if (owner != NULL && owner->get_schedule_owner() != NULL)
	{
		schedule_gui_t *sg = owner->get_schedule_owner();
		line_bound = !sg->get_cnv().is_bound() && sg->get_line().is_bound();
		if (line_bound)
		{
			line_consist_count = max(1u, sg->get_line()->count_convoys());
		}
	}
	analyse_traction_consist(representative, analysis);
	horses = analysis.horses;
	chosen_count = max(1u, analysis.powered_units);
	if (horses)
	{
		set_name(translator::translate("Change horses here"));
	}
	init_help_texts();
	same_help.recalc_size();
	different_help.recalc_size();
	flexible_help.recalc_size();
	compute_recommendations();

	set_table_layout(1, 0);
	set_alignment(ALIGN_TOP);
	lb_replaced.buf().append(translator::translate("Vehicles that will be replaced:"));
	lb_replaced.update();
	add_component(&lb_replaced);
	vector_tpl<const vehicle_desc_t*> replaced;
	for (uint32 g = 0; g < analysis.groups.get_count(); g++)
	{
		const traction_change_group_t &group = analysis.groups[g];
		for (uint32 j = 0; j < group.count; j++)
		{
			replaced.append(analysis.descs[group.start + j]);
		}
	}
	const scr_size strip_min = scr_size(D_BUTTON_WIDTH * 3, TRACTION_PREVIEW_CELL_H);
	strip_source.set_min_reserved(strip_min);
	strip_source.set_player_nr(player != NULL ? (signed char)player->get_player_nr() : -1);
	strip_source.set_descs(replaced);
	add_component(&strip_source);
	add_component(new gui_divider_t());

	bt_same.init(button_t::roundbox_state, "Same type");
	bt_same.add_listener(this);
	bt_different.init(button_t::roundbox_state, "Different type...");
	bt_different.add_listener(this);
	bt_flexible.init(button_t::roundbox_state, "Flexible...");
	bt_flexible.add_listener(this);
	// One shared button width: wide enough for the longest label, so the three
	// buttons line up without the old double button width. The Recommended
	// label sits under its button, so its width also belongs to that column.
	const scr_coord_val button_w = max(bt_same.get_min_size().w, max(bt_different.get_min_size().w, bt_flexible.get_min_size().w));
	const scr_coord_val recommended_w = proportional_string_width(translator::translate("Recommended")) + D_H_SPACE;
	const scr_coord_val button_column_w = max(button_w, recommended_w);
	// Every row uses the tallest description, so the three rows keep one height.
	const scr_coord_val description_h = max(same_help.get_min_size().h, max(different_help.get_min_size().h, flexible_help.get_min_size().h));

	gui_traction_strip_t *const row_strips[3] = { &strip_same, &strip_different, &strip_flexible };
	gui_label_buf_t *const row_labels[3] = { &lb_rec_same, &lb_rec_different, &lb_rec_flexible };
	for (uint32 i = 0; i < 3; i++)
	{
		row_strips[i]->set_min_reserved(scr_size(TRACTION_PREVIEW_CELL_W, TRACTION_PREVIEW_CELL_H));
		row_strips[i]->set_player_nr(player != NULL ? (signed char)player->get_player_nr() : -1);
		row_labels[i]->buf().append(translator::translate("Recommended"));
		row_labels[i]->set_color(SYSCOL_TEXT_STRONG);
		row_labels[i]->set_align(gui_label_t::centered);
		row_labels[i]->update();
	}
	row_same.init_cells(scr_size(TRACTION_PREVIEW_CELL_W, TRACTION_PREVIEW_CELL_H), button_column_w, TRACTION_DESCRIPTION_CELL_W, description_h);
	row_different.init_cells(scr_size(TRACTION_PREVIEW_CELL_W, TRACTION_PREVIEW_CELL_H), button_column_w, TRACTION_DESCRIPTION_CELL_W, description_h);
	row_flexible.init_cells(scr_size(TRACTION_PREVIEW_CELL_W, TRACTION_PREVIEW_CELL_H), button_column_w, TRACTION_DESCRIPTION_CELL_W, description_h);
	add_component(&row_same);
	add_component(&row_different);
	add_component(&row_flexible);

	add_table(3, 1);
	{
		bt_cancel.init(button_t::roundbox, "Cancel");
		bt_cancel.set_tooltip("Close without changing the consist order.");
		bt_cancel.add_listener(this);
		add_component(&bt_cancel);
		new_component<gui_fill_t>();
		bt_commit.init(button_t::roundbox, "Commit");
		bt_commit.set_tooltip("Apply this change to the consist order.");
		bt_commit.add_listener(this);
		add_component(&bt_commit);
	}
	end_table();

	set_resizemode(diagonal_resize);
	choice = traction_choice_same;
	refresh_choice();
	reset_min_windowsize();
	set_windowsize(get_min_windowsize());
	resize(scr_size(0, 0));
}


void change_traction_frame_t::set_chosen_type(const vehicle_desc_t *desc, uint32 count)
{
	chosen_type = desc;
	chosen_count = max(1u, count);
	choice = traction_choice_different;
	has_flexible_rule = false;
	refresh_choice();
}


void change_traction_frame_t::set_flexible_rule(const vehicle_description_element &rule)
{
	flexible_rule = rule;
	has_flexible_rule = true;
	choice = traction_choice_flexible;
	chosen_type = NULL;
	refresh_choice();
}


void change_traction_frame_t::open_type_picker()
{
	destroy_win(magic_traction_rule_picker);
	traction_type_picker_t *win = dynamic_cast<traction_type_picker_t*>(win_get_magic(magic_traction_type_picker));
	if (!win)
	{
		scr_coord pos = win_get_pos(this);
		pos.x += get_windowsize().w + D_H_SPACE;
		if (pos.x + D_BUTTON_WIDTH * 4 > display_get_width())
		{
			pos.x = max(0, win_get_pos(this).x - D_BUTTON_WIDTH * 4);
		}
		create_win(pos, new traction_type_picker_t(player, this), w_info, magic_traction_type_picker);
		win = dynamic_cast<traction_type_picker_t*>(win_get_magic(magic_traction_type_picker));
		if (win)
		{
			// The depot-style picker is wide, so keep it fully on the screen.
			const scr_coord_val max_x = max((scr_coord_val)0, display_get_width() - win->get_windowsize().w);
			const scr_coord_val max_y = max((scr_coord_val)0,
				display_get_height() - win->get_windowsize().h - win_get_statusbar_height());
			const scr_coord wpos = win_get_pos(win);
			win_set_pos(win, scr_coord(min(wpos.x, max_x), min(wpos.y, max_y)));
		}
	}
	if (win)
	{
		top_win(win, false);
	}
}


void change_traction_frame_t::open_rule_picker()
{
	destroy_win(magic_traction_type_picker);
	traction_rule_picker_t *win = dynamic_cast<traction_rule_picker_t*>(win_get_magic(magic_traction_rule_picker));
	if (!win)
	{
		scr_coord pos = win_get_pos(this);
		pos.x += get_windowsize().w + D_H_SPACE;
		if (pos.x + D_BUTTON_WIDTH * 4 > display_get_width())
		{
			pos.x = max(0, win_get_pos(this).x - D_BUTTON_WIDTH * 4);
		}
		create_win(pos, new traction_rule_picker_t(player, this), w_info, magic_traction_rule_picker);
		win = dynamic_cast<traction_rule_picker_t*>(win_get_magic(magic_traction_rule_picker));
		if (win)
		{
			// The picker shows a grid and a specification, so keep it fully on
			// the screen.
			const scr_coord_val max_x = max((scr_coord_val)0, display_get_width() - win->get_windowsize().w);
			const scr_coord_val max_y = max((scr_coord_val)0,
				display_get_height() - win->get_windowsize().h - win_get_statusbar_height());
			const scr_coord wpos = win_get_pos(win);
			win_set_pos(win, scr_coord(min(wpos.x, max_x), min(wpos.y, max_y)));
		}
	}
	if (win)
	{
		top_win(win, false);
	}
}


void change_traction_frame_t::do_commit()
{
	if (owner == NULL || player == NULL || win_get_magic(magic_consist_order) != owner)
	{
		destroy_win(this);
		return;
	}
	traction_replacement_spec_t spec;
	build_spec_for_choice(spec);
	if (spec.choice == traction_choice_none)
	{
		return;
	}
	consist_order_t new_order;
	vector_tpl<uint32> replaced_slots;
	build_traction_order(analysis, spec, mirrored && spec.choice == traction_choice_different, new_order, replaced_slots);
	if (new_order.get_count() == 0)
	{
		return;
	}
	const consist_order_t &old_order = owner->get_edit_order_const();
	if (old_order.is_available_to_any())
	{
		new_order.set_available_to_any();
	}
	else if (old_order.is_available_to_same())
	{
		new_order.set_available_to_same();
	}
	else
	{
		new_order.set_available_to(old_order.get_available_to_id(), old_order.get_available_to_is_convoy());
	}
	owner->apply_traction_order(new_order, replaced_slots);

	traction_spare_context_t context;
	context.player = player;
	context.halt = halt;
	context.destination = destination;
	context.waytype = waytype;
	context.spec = spec;
	context.horses = horses;
	context.line_consist_count = line_consist_count;
	const uint32 replacement_units = (spec.choice == traction_choice_different && spec.target_count > 0)
		? spec.target_count : max(1u, analysis.powered_units);
	context.needed_units = replacement_units * line_consist_count;
	const uint16 line_id = line_bound && owner->get_schedule_owner() && owner->get_schedule_owner()->get_line().is_bound()
		? owner->get_schedule_owner()->get_line().get_id() : 0;
	const uint32 present = traction_count_stop_units(context, representative, line_id);
	const bool need_warning = present < context.needed_units;
	destroy_win(magic_traction_type_picker);
	destroy_win(magic_traction_rule_picker);
	if (need_warning && halt.is_bound())
	{
		create_win({ -1, -1 }, new traction_spare_prompt_t(context), w_info, magic_traction_spare_prompt);
	}
	destroy_win(this);
}


void change_traction_frame_t::draw(scr_coord pos, scr_size size)
{
	if (owner == NULL || win_get_magic(magic_consist_order) != owner)
	{
		destroy_win(this);
		return;
	}
	gui_frame_t::draw(pos, size);
}


bool change_traction_frame_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	if (comp == &bt_same)
	{
		destroy_win(magic_traction_type_picker);
		destroy_win(magic_traction_rule_picker);
		choice = traction_choice_same;
		chosen_type = NULL;
		has_flexible_rule = false;
		refresh_choice();
		return true;
	}
	if (comp == &bt_different)
	{
		open_type_picker();
		return true;
	}
	if (comp == &bt_flexible)
	{
		open_rule_picker();
		return true;
	}
	if (comp == &bt_commit)
	{
		do_commit();
		return true;
	}
	if (comp == &bt_cancel)
	{
		destroy_win(magic_traction_type_picker);
		destroy_win(magic_traction_rule_picker);
		destroy_win(this);
		return true;
	}
	return false;
}


// ---------------------------------------------------------------------------
// Specific-type picker
// ---------------------------------------------------------------------------

traction_type_picker_t::traction_type_picker_t(player_t *player_, change_traction_frame_t *host_)
	: gui_frame_t(translator::translate("Choose a type")),
	player(player_),
	host(host_),
	waytype(host_ != NULL ? host_->waytype : invalid_wt),
	assembler(this)
{
	set_owner(player);
	// One vehicle per powered unit in the host wizard's analysed formation,
	// which is the count that change_traction_frame_t uses by default.
	const uint32 default_count = host_ != NULL ? max(1u, host_->analysis.powered_units) : 1;
	const sint32 max_count = (sint32)max(default_count, max(8u, min(99u, default_count * 4)));
	num_count.init((sint32)default_count, 1, max_count, 1);

	set_table_layout(1, 0);
	set_alignment(ALIGN_TOP);

	// The depot window's vehicle list, filters and specification pane, in
	// single-type mode: a click on a vehicle chooses its type instead of
	// adding it to a composition.
	assembler.set_single_type_mode(true);
	assembler.set_compact_spec(true);
	assembler.init(waytype, get_player_nr(), true);
	add_component(&assembler);

	add_component(new gui_divider_t());
	lb_selected.set_color(SYSCOL_TEXT_INACTIVE);
	add_component(&lb_selected);
	lb_status.set_color(COL_WARNING);
	add_component(&lb_status);

	add_table(3, 1);
	{
		gui_label_t *const count_label = new_component<gui_label_t>("Number of vehicles:");
		count_label->set_tooltip("How many vehicles of the chosen type replace the powered units in the current formation. Two of one type can haul what one of another hauls; for horses, one vehicle is a pair as the pakset names it.");
		add_component(&num_count);
		new_component<gui_fill_t>();
	}
	end_table();

	add_table(3, 1);
	{
		new_component<gui_fill_t>();
		bt_choose.init(button_t::roundbox, "Choose");
		bt_choose.set_tooltip("Use this vehicle type and number for the change.");
		bt_choose.add_listener(this);
		bt_choose.enable(false);
		add_component(&bt_choose);
		bt_cancel.init(button_t::roundbox, "Cancel");
		bt_cancel.set_tooltip("Close without choosing a type.");
		bt_cancel.add_listener(this);
		add_component(&bt_cancel);
	}
	end_table();

	set_resizemode(diagonal_resize);
	layout_ready = true;
	reset_min_windowsize();
	fit_assembler_to_screen();
	// The same opening size rule as fleet_replace_frame_t: at least 940 pixels
	// wide when the screen allows it, never wider than the screen, and no
	// taller than the usable screen height.
	set_windowsize(scr_size(
		min(max(get_min_windowsize().w, (scr_coord_val)940), display_get_width() - 20),
		min(get_min_windowsize().h, display_get_height() - env_t::iconsize.h - win_get_statusbar_height())));
	resize(scr_size(0, 0));
	update_choice_state();
}


void traction_type_picker_t::fit_assembler_to_screen()
{
	// The window minimum covers the fixed controls plus the assembler at its
	// current specification viewport height. The difference is the height of
	// everything outside the assembler; the assembler gets the rest of the
	// usable screen height. The computation uses the window minimum, which
	// depends on the assembler heights, so it is applied twice to settle.
	const scr_coord_val available = display_get_height() - env_t::iconsize.h - win_get_statusbar_height();
	for (uint8 pass = 0; pass < 2; pass++)
	{
		reset_min_windowsize();
		const scr_coord_val outside = max((scr_coord_val)0,
			get_min_windowsize().h - assembler.get_min_size().h);
		assembler.fit_spec_viewport(max(available - outside, (scr_coord_val)0));
	}
	reset_min_windowsize();
}


void traction_type_picker_t::update_data()
{
	if (!layout_ready)
	{
		return;
	}
	// The vehicle list and the specification changed size; refit the
	// specification viewport and let the frame take the resulting height.
	// Nothing here may rebuild the lists: the assembler calls this method at
	// the end of its own rebuild.
	fit_assembler_to_screen();
	resize(scr_size(0, 0));
}


void traction_type_picker_t::set_windowsize(scr_size size)
{
	// The vehicle lists wrap at the width the window gives them.
	assembler.set_panel_width();
	gui_frame_t::set_windowsize(size);
}


void traction_type_picker_t::single_type_selected(const vehicle_desc_t *desc)
{
	selected_type = desc;
	assembler.set_selected_type(desc);
	update_choice_state();
}


bool traction_type_picker_t::single_type_accepts(const vehicle_desc_t *desc) const
{
	if (host == NULL || player == NULL || waytype == invalid_wt || !traction_desc_is_powered_unit(desc))
	{
		return false;
	}
	// The list offers only types that can replace every group of the host
	// wizard's analysed formation with one chain per powered unit.
	traction_replacement_spec_t spec;
	spec.choice = traction_choice_different;
	spec.target_type = desc;
	spec.target_count = 0;
	spec.waytype = waytype;
	return traction_order_valid(host->analysis, spec, false);
}


void traction_type_picker_t::update_choice_state()
{
	const uint32 count = (uint32)max(num_count.get_value(), 1);
	bool valid = false;
	if (selected_type != NULL && host != NULL && waytype != invalid_wt)
	{
		traction_replacement_spec_t spec;
		spec.choice = traction_choice_different;
		spec.target_type = selected_type;
		spec.target_count = count;
		spec.waytype = waytype;
		valid = traction_order_valid(host->analysis, spec, false);
	}

	lb_selected.buf().clear();
	status_buf.clear();
	if (selected_type == NULL)
	{
		lb_selected.buf().append(translator::translate("No vehicle type selected."));
		lb_selected.set_color(SYSCOL_TEXT_INACTIVE);
	}
	else
	{
		lb_selected.buf().append(translator::translate(selected_type->get_name()));
		lb_selected.set_color(valid ? SYSCOL_TEXT : COL_WARNING);
		if (!valid)
		{
			status_buf.append(translator::translate("This type and number cannot replace the selected vehicles."));
		}
	}
	lb_selected.update();
	lb_status.buf().clear();
	lb_status.buf().append(status_buf);
	lb_status.update();
	bt_choose.enable(valid);
	set_dirty();
}


bool traction_type_picker_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	if (comp == &num_count)
	{
		update_choice_state();
		return true;
	}
	if (comp == &bt_choose)
	{
		if (selected_type != NULL && host != NULL && bt_choose.enabled() && win_get_magic(magic_change_traction) == host)
		{
			host->set_chosen_type(selected_type, (uint32)max(num_count.get_value(), 1));
		}
		destroy_win(this);
		return true;
	}
	if (comp == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	return false;
}


// ---------------------------------------------------------------------------
// Compact rule picker for a flexible replacement
// ---------------------------------------------------------------------------

static const uint8 compact_rule_lines[traction_rule_picker_t::COMPACT_LINE_COUNT] =
{
	line_power, line_effort, line_speed, line_range, line_weight, line_axle
};


static bool compact_rule_line_bounds(player_t *player, waytype_t waytype, uint8 line, uint32 &mn, uint32 &mx)
{
	vector_tpl<const vehicle_desc_t*> pool;
	collect_vehicle_pool(player, waytype, consist_order_element_t::any_catg_index, pool);
	if (pool.empty())
	{
		return false;
	}
	mn = UINT32_MAX_VALUE;
	mx = 0;
	bool any = false;
	for (uint32 i = 0; i < pool.get_count(); i++)
	{
		const vehicle_desc_t *desc = pool[i];
		if (!traction_desc_is_powered_unit(desc))
		{
			continue;
		}
		uint32 v = 0;
		switch (line)
		{
			case line_power: v = desc->get_power(); break;
			case line_effort: v = desc->get_tractive_effort(); break;
			case line_speed: v = desc->get_topspeed(); break;
			case line_range: v = desc->get_range(); break;
			case line_weight: v = desc->get_weight(); break;
			case line_axle: v = desc->get_axle_load(); break;
			default: return false;
		}
		if (v < mn) mn = v;
		if (v > mx) mx = v;
		any = true;
	}
	return any && mn <= mx;
}


traction_rule_picker_t::traction_rule_picker_t(player_t *player_, change_traction_frame_t *host_)
	: gui_frame_t(translator::translate("Choose a replacement rule")),
	player(player_),
	host(host_),
	waytype(host_ != NULL ? host_->waytype : invalid_wt)
{
	set_owner(player);
	set_table_layout(1, 0);
	set_alignment(ALIGN_TOP);

	// Traction type: one mutually exclusive state button per type, plus Any.
	// A type whose fuel symbol the theme does not define uses its name, so no
	// control is blank.
	gui_label_t *const engine_label = new_component<gui_label_t>("Traction type");
	engine_label->set_tooltip("Allow only vehicles of the chosen traction type.");
	{
		gui_aligned_container_t *const engine_row = add_table(6, 0);
		engine_row->set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
		bt_any_engine.init(button_t::roundbox_state, "Any");
		bt_any_engine.set_tooltip("Allow every traction type.");
		bt_any_engine.add_listener(this);
		engine_row->add_component(&bt_any_engine);
		for (uint8 e = 0; e < 10; e++)
		{
			const skin_desc_t *const symbol = get_engine_fuel_symbol(e);
			const char *const name = vehicle_builder_t::engine_type_names[e + 1];
			if (symbol != NULL)
			{
				bt_engine[e].init(button_t::imagebox_state, "");
				bt_engine[e].set_image(symbol->get_image_id(0));
				bt_engine[e].set_size(bt_engine[e].get_min_size());
			}
			else
			{
				// No glyph in the theme: use the translated engine name.
				bt_engine[e].init(button_t::roundbox_state, name);
				bt_engine[e].set_size(bt_engine[e].get_min_size());
			}
			bt_engine[e].set_tooltip(name);
			bt_engine[e].add_listener(this);
			engine_row->add_component(&bt_engine[e]);
		}
	}
	end_table();
	new_component<gui_label_t>("The rule always requires a powered vehicle with no payload.");

	// One table for the six bounds, so the three columns have one width on
	// every row. The first column holds the tick box and its line name.
	add_table(3, COMPACT_LINE_COUNT + 1);
	{
		new_component<gui_label_t>("Constraint");
		new_component<gui_label_t>("Minimum");
		new_component<gui_label_t>("Maximum");
		for (uint8 i = 0; i < COMPACT_LINE_COUNT; i++)
		{
			const uint8 line = compact_rule_lines[i];
			bt_use[i].init(button_t::square_automatic, rule_line_defs[line].name);
			bt_use[i].set_tooltip("Constrain this line (unchecked means any value).");
			bt_use[i].add_listener(this);
			add_component(&bt_use[i]);
			num_min[i].init(0, 0, (sint32)min((uint32)rule_line_defs[line].edit_max, (uint32)SINT32_MAX_VALUE), 1);
			num_min[i].add_listener(this);
			add_component(&num_min[i]);
			num_max[i].init(0, 0, (sint32)min((uint32)rule_line_defs[line].edit_max, (uint32)SINT32_MAX_VALUE), 1);
			num_max[i].add_listener(this);
			add_component(&num_max[i]);
		}
	}
	end_table();
	lb_matches.set_color(SYSCOL_TEXT);
	add_component(&lb_matches);

	// The matching types as the depot's vehicle pictures, with the full
	// specification of the type under the mouse below them.
	type_grid.set_grid_width(D_BUTTON_WIDTH * 4);
	type_grid.set_spec_height(D_LABEL_HEIGHT * 18 + D_MARGIN_BOTTOM);
	add_component(&type_grid);

	add_table(3, 1);
	{
		new_component<gui_fill_t>();
		bt_ok.init(button_t::roundbox, "OK");
		bt_ok.set_tooltip("Use this rule for the replacement.");
		bt_ok.add_listener(this);
		add_component(&bt_ok);
		bt_cancel.init(button_t::roundbox, "Cancel");
		bt_cancel.set_tooltip("Close without choosing a rule.");
		bt_cancel.add_listener(this);
		add_component(&bt_cancel);
	}
	end_table();

	set_resizemode(diagonal_resize);
	init_controls();

	// Open at the content minimum with the specification pane reduced when
	// the screen is too short for the full height. The window remains
	// resizable in both directions.
	const scr_coord_val available = display_get_height() - env_t::iconsize.h - win_get_statusbar_height();
	const scr_coord_val spec_wanted = D_LABEL_HEIGHT * 18 + D_MARGIN_BOTTOM;
	reset_min_windowsize();
	const scr_coord_val outside = max((scr_coord_val)0, get_min_windowsize().h - spec_wanted);
	type_grid.set_spec_height(max((scr_coord_val)(D_LABEL_HEIGHT * 8), min(spec_wanted, available - outside)));
	reset_min_windowsize();
	set_windowsize(scr_size(
		min(max(get_min_windowsize().w, (scr_coord_val)940), display_get_width() - 20),
		min(get_min_windowsize().h, available)));
	resize(scr_size(0, 0));
	sized = true;
}


void traction_rule_picker_t::init_controls()
{
	for (uint8 i = 0; i < COMPACT_LINE_COUNT; i++)
	{
		line_used[i] = false;
		bt_use[i].pressed = false;
	}
	refresh_engine_buttons();
	refresh_lines();
	validate();
}


void traction_rule_picker_t::refresh_engine_buttons()
{
	bt_any_engine.pressed = engine_selection < 0;
	for (uint8 e = 0; e < 10; e++)
	{
		bt_engine[e].pressed = engine_selection == (sint16)e;
	}
}


bool traction_rule_picker_t::build_rule(vehicle_description_element &rule)
{
	rule = vehicle_description_element();
	rule.specific_vehicle = nullptr;
	rule.empty = false;
	rule.engine_type = engine_selection < 0 || engine_selection >= (sint16)vehicle_desc_t::MAX_TRACTION_TYPE
		? (uint8)vehicle_desc_t::MAX_TRACTION_TYPE : (uint8)engine_selection;
	rule.min_power = 1;
	rule.max_power = UINT32_MAX_VALUE;
	rule.min_capacity = 0;
	rule.max_capacity = 0;
	bool bounds_ok = true;
	for (uint8 i = 0; i < COMPACT_LINE_COUNT; i++)
	{
		if (!line_used[i])
		{
			continue;
		}
		const uint32 mn = (uint32)max(num_min[i].get_value(), 0);
		const uint32 mx = (uint32)max(num_max[i].get_value(), 0);
		if (mn > mx)
		{
			bounds_ok = false;
			continue;
		}
		switch (compact_rule_lines[i])
		{
			case line_power:
				rule.min_power = max(mn, 1u);
				rule.max_power = mx;
				break;
			case line_effort:
				rule.min_tractive_effort = mn;
				rule.max_tractive_effort = mx;
				break;
			case line_speed:
				rule.min_topspeed = mn;
				rule.max_topspeed = mx;
				break;
			case line_range:
				rule.min_range = mn;
				rule.max_range = mx;
				break;
			case line_weight:
				rule.min_weight = mn;
				rule.max_weight = mx;
				break;
			case line_axle:
				rule.min_axle_load = mn;
				rule.max_axle_load = mx;
				break;
		}
	}
	if (rule.min_power > rule.max_power)
	{
		return false;
	}
	(void)bounds_ok;
	return true;
}


uint32 traction_rule_picker_t::collect_matches(const vehicle_description_element &rule, vector_tpl<const vehicle_desc_t*> &out)
{
	out.clear();
	if (player == NULL || waytype == invalid_wt || rule.empty)
	{
		return 0;
	}
	vector_tpl<const vehicle_desc_t*> pool;
	collect_vehicle_pool(player, waytype, consist_order_element_t::any_catg_index, pool);
	for (uint32 i = 0; i < pool.get_count(); i++)
	{
		const vehicle_desc_t *desc = pool[i];
		if (traction_desc_is_powered_unit(desc)
			&& vehicle_t::desc_matches_rule(desc, goods_manager_t::INDEX_NONE, rule))
		{
			out.append(desc);
		}
	}
	return out.get_count();
}


void traction_rule_picker_t::refresh_lines()
{
	for (uint8 i = 0; i < COMPACT_LINE_COUNT; i++)
	{
		const uint8 line = compact_rule_lines[i];
		const bool on = line_used[i];
		bt_use[i].pressed = on;
		const uint32 cap_u = umax32((uint32)1, rule_line_defs[line].edit_max);
		const sint32 cap = (sint32)umin32(cap_u, (uint32)SINT32_MAX_VALUE);
		num_min[i].set_limits(0, cap);
		num_max[i].set_limits(0, cap);
		if (on)
		{
			uint32 cur_min = (uint32)max(num_min[i].get_value(), 0);
			uint32 cur_max = (uint32)max(num_max[i].get_value(), 0);
			if (cur_min > cap_u) cur_min = cap_u;
			if (cur_max > cap_u) cur_max = cap_u;
			num_min[i].set_value((sint32)cur_min);
			num_max[i].set_value((sint32)cur_max);
		}
		else
		{
			num_min[i].set_value(0);
			num_max[i].set_value(cap);
		}
		num_min[i].enable(on);
		num_max[i].enable(on);
	}
}


void traction_rule_picker_t::validate()
{
	vehicle_description_element rule;
	bool bounds_ok = build_rule(rule);
	for (uint8 i = 0; i < COMPACT_LINE_COUNT; i++)
	{
		if (line_used[i] && num_min[i].get_value() > num_max[i].get_value())
		{
			bounds_ok = false;
		}
	}
	matches.clear();
	if (bounds_ok)
	{
		collect_matches(rule, matches);
	}
	matches_buf.clear();
	if (!bounds_ok)
	{
		matches_buf.append(translator::translate("A minimum is greater than its maximum."));
	}
	else if (matches.empty())
	{
		matches_buf.append(translator::translate("No vehicle type matches this rule."));
	}
	else
	{
		matches_buf.printf(translator::translate("Matching vehicle types: %u"), matches.get_count());
	}
	lb_matches.buf().clear();
	lb_matches.buf().append(matches_buf);
	lb_matches.set_color(!matches.empty() ? SYSCOL_TEXT : COL_WARNING);
	lb_matches.update();
	type_grid.set_types(matches, waytype, player != NULL ? (sint8)player->get_player_nr() : 0);
	bt_ok.enable(bounds_ok && !matches.empty());
	if (sized)
	{
		// The specification pane's width follows the shown type and the grid's
		// height follows its match count, so follow the new window minimum.
		// The size is unchanged when the matches keep the same pane size.
		reset_min_windowsize();
	}
}


bool traction_rule_picker_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	if (comp == &bt_any_engine)
	{
		engine_selection = -1;
		refresh_engine_buttons();
		validate();
		return true;
	}
	for (uint8 e = 0; e < 10; e++)
	{
		if (comp == &bt_engine[e])
		{
			engine_selection = (sint16)e;
			refresh_engine_buttons();
			validate();
			return true;
		}
	}
	if (comp == &bt_ok)
	{
		vehicle_description_element rule;
		vector_tpl<const vehicle_desc_t*> found;
		if (!build_rule(rule) || collect_matches(rule, found) == 0)
		{
			return true;
		}
		if (host == NULL || win_get_magic(magic_change_traction) != host)
		{
			destroy_win(this);
			return true;
		}
		host->set_flexible_rule(rule);
		destroy_win(this);
		return true;
	}
	if (comp == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	for (uint8 i = 0; i < COMPACT_LINE_COUNT; i++)
	{
		if (comp == &bt_use[i])
		{
			line_used[i] = bt_use[i].pressed;
			const uint8 line = compact_rule_lines[i];
			if (line_used[i])
			{
				uint32 mn = 0, mx = 0;
				if (compact_rule_line_bounds(player, waytype, line, mn, mx) && (mx > 0 || mn > 0))
				{
					const uint32 cap_u = umax32((uint32)1, rule_line_defs[line].edit_max);
					mn = umin32(mn, cap_u);
					mx = umin32(mx, cap_u);
					num_min[i].set_value((sint32)mn);
					num_max[i].set_value((sint32)mx);
				}
				else
				{
					num_min[i].set_value((sint32)rule_line_defs[line].default_min);
					num_max[i].set_value((sint32)rule_line_defs[line].default_max);
				}
			}
			refresh_lines();
			validate();
			return true;
		}
		if (comp == &num_min[i] || comp == &num_max[i])
		{
			validate();
			return true;
		}
	}
	return false;
}


// ---------------------------------------------------------------------------
// Spare vehicle warning prompt
// ---------------------------------------------------------------------------

traction_spare_prompt_t::traction_spare_prompt_t(const traction_spare_context_t &context_)
	: gui_frame_t(translator::translate("No suitable spare vehicles")), context(context_)
{
	set_owner(context.player);
	message_buf.clear();
	if (context.horses)
	{
		message_buf.append(translator::translate("No suitable spare horses are present at this stop for the selected change."));
	}
	else
	{
		message_buf.append(translator::translate("No suitable spare locomotives are present at this stop for the selected change."));
	}
	message_buf.append("\n");
	message_buf.append(translator::translate("Do you want to set up spare vehicles at this stop?"));
	const bool can_setup = context.halt.is_bound() && context.halt->can_lay_over();
	if (!can_setup)
	{
		message_buf.append("\n");
		message_buf.append(translator::translate("This stop does not have a layover-enabled building, so spare vehicles cannot be held here."));
	}
	set_table_layout(1, 0);
	set_alignment(ALIGN_TOP);
	new_component<gui_textarea_t>(&message_buf);
	add_table(2, 1);
	{
		bt_setup.init(button_t::roundbox, "Set up spare vehicles...");
		bt_setup.set_tooltip("Choose suitable vehicles in connected depots to send to this stop.");
		bt_setup.enable(can_setup);
		bt_setup.add_listener(this);
		add_component(&bt_setup);
		bt_close.init(button_t::roundbox, "Close");
		bt_close.set_tooltip("Close this warning.");
		bt_close.add_listener(this);
		add_component(&bt_close);
	}
	end_table();
	set_resizemode(diagonal_resize);
	reset_min_windowsize();
	set_windowsize(get_min_windowsize());
	resize(scr_size(0, 0));
}


bool traction_spare_prompt_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	if (comp == &bt_setup)
	{
		if (!context.halt.is_bound() || !context.halt->can_lay_over())
		{
			return true;
		}
		destroy_win(magic_traction_spares);
		create_win({ -1, -1 }, new traction_spares_frame_t(context), w_info, magic_traction_spares);
		destroy_win(this);
		return true;
	}
	if (comp == &bt_close)
	{
		destroy_win(this);
		return true;
	}
	return false;
}


// ---------------------------------------------------------------------------
// Spare vehicle helper dialogue
// ---------------------------------------------------------------------------

static bool traction_route_exists_for_vehicle(vehicle_t *driver, convoi_t *cnv, koord3d from, koord3d to)
{
	if (driver == NULL || from == koord3d::invalid || to == koord3d::invalid)
	{
		return false;
	}
	sint32 max_speed_kmh = 0;
	uint32 axle_load = 0;
	bool tall = false;
	sint32 tile_length = 1;
	uint32 weight_tons = 0;
	if (cnv != NULL && cnv->get_vehicle_count() > 0)
	{
		max_speed_kmh = speed_to_kmh(cnv->get_min_top_speed());
		axle_load = cnv->get_highest_axle_load();
		tall = cnv->has_tall_vehicles();
		tile_length = cnv->get_true_tile_length();
		weight_tons = (uint32)(cnv->get_weight_summary().weight / 1000);
	}
	else
	{
		const vehicle_desc_t *desc = driver->get_desc();
		if (desc == NULL)
		{
			return false;
		}
		max_speed_kmh = desc->get_topspeed();
		axle_load = desc->get_axle_load();
		tile_length = 1;
		weight_tons = (uint32)(desc->get_weight() / 1000);
	}
	route_t route;
	const bool intr_was_enabled = intr_is_enabled();
	intr_disable();
	const route_t::route_result_t result = route.calc_route(world(), from, to, driver,
		max_speed_kmh, axle_load, tall, tile_length, SINT64_MAX_VALUE, weight_tons);
	if (intr_was_enabled)
	{
		intr_enable();
	}
	return result == route_t::valid_route || result == route_t::valid_route_halt_too_short;
}


traction_spares_frame_t::traction_spares_frame_t(const traction_spare_context_t &context_)
	: gui_frame_t(translator::translate("Set up spare vehicles")),
	context(context_),
	scroll_entries(&cont_entries, false, true)
{
	set_owner(context.player);
	set_table_layout(1, 0);
	set_alignment(ALIGN_TOP);
	if (context.halt.is_bound())
	{
		gui_label_buf_t *lb_need = new_component<gui_label_buf_t>();
		lb_need->buf().printf(translator::translate("Spare vehicles needed at %s: %u"), context.halt->get_name(), context.needed_units);
		lb_need->update();
	}
	append_wrapped(instruction_buf, translator::translate("Select vehicles from connected depots to send to this stop. Each depot sends one special consist."), 500);
	new_component<gui_textarea_t>(&instruction_buf);
	cont_entries.set_table_layout(1, 0);
	cont_entries.set_alignment(ALIGN_TOP);
	scroll_entries.set_maximize(true);
	scroll_entries.set_size_corner(false);
	add_component(&scroll_entries);
	lb_status.set_color(SYSCOL_TEXT);
	add_component(&lb_status);
	add_table(3, 1);
	{
		bt_send.init(button_t::roundbox, "Send");
		bt_send.set_tooltip("Send the selected vehicles from each connected depot to this stop.");
		bt_send.add_listener(this);
		add_component(&bt_send);
		new_component<gui_fill_t>();
		bt_cancel.init(button_t::roundbox, "Close");
		bt_cancel.set_tooltip("Close this dialogue.");
		bt_cancel.add_listener(this);
		add_component(&bt_cancel);
	}
	end_table();
	set_resizemode(diagonal_resize);
	update_entries();
	update_status();
	set_min_windowsize(scr_size(max(560, get_min_windowsize().w), max(260, get_min_windowsize().h)));
	set_windowsize(get_min_windowsize());
	resize(scr_size(0, 0));
}


traction_spares_frame_t::~traction_spares_frame_t()
{
	for (uint32 i = 0; i < units.get_count(); i++)
	{
		delete units[i];
	}
}


bool traction_spares_frame_t::selected_entry(const spare_unit_t *unit) const
{
	return unit != NULL && selected_keys.is_contained(unit->key);
}


uint32 traction_spares_frame_t::selected_units() const
{
	uint32 result = 0;
	for (uint32 i = 0; i < units.get_count(); i++)
	{
		if (selected_entry(units[i]))
		{
			result += units[i]->powered_units;
		}
	}
	return result;
}


void traction_spares_frame_t::update_status()
{
	const uint32 sel = selected_units();
	status_buf.clear();
	status_buf.printf(translator::translate("Selected %u of %u likely needed."), sel, context.needed_units);
	if (context.line_consist_count > 1)
	{
		status_buf.append(" ");
		status_buf.printf(translator::translate("The line has %u consists."), context.line_consist_count);
	}
	lb_status.buf().clear();
	lb_status.buf().append(status_buf);
	lb_status.set_color(sel >= context.needed_units ? COL_SAFETY : SYSCOL_TEXT);
	lb_status.update();
	bt_send.enable(sel > 0);
}


void traction_spares_frame_t::update_entries()
{
	cont_entries.remove_all();
	unit_buttons.clear();
	depot_button_depots.clear();
	depot_buttons.clear();
	for (uint32 i = 0; i < units.get_count(); i++)
	{
		delete units[i];
	}
	units.clear();
	if (context.player == NULL || !context.halt.is_bound() || context.waytype == invalid_wt)
	{
		return;
	}
	const sint64 now = welt->get_ticks();
	welt->await_convoy_threads();
	const koord3d destination = context.destination != koord3d::invalid
		? context.destination : context.halt->get_basis_pos3d();

	for (auto const dep : depot_t::get_depot_list())
	{
		if (dep == NULL || dep->get_owner() != context.player || dep->get_wegtyp() != context.waytype)
		{
			continue;
		}
		vector_tpl<spare_unit_t*> depot_units;
		// Stored light-engine/horse-only consists.
		for (auto const cnv : dep->get_convoy_list())
		{
			if (!cnv.is_bound() || cnv->get_state() != convoi_t::INITIAL || cnv->get_vehicle_count() == 0)
			{
				continue;
			}
			bool all_available = true;
			bool all_traction = true;
			bool all_match = true;
			bool any_power = false;
			uint32 powered_units = 0;
			vector_tpl<vehicle_t*> veh;
			vector_tpl<const vehicle_desc_t*> descs;
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				vehicle_t *v = cnv->get_vehicle(i);
				if (v == NULL || !depot_t::vehicle_is_available_for_depot_assembly(v, now))
				{
					all_available = false;
					break;
				}
				const vehicle_desc_t *desc = v->get_desc();
				if (desc->get_total_capacity() != 0)
				{
					all_traction = false;
					break;
				}
				if (desc->get_power() > 0)
				{
					any_power = true;
					powered_units++;
					if (!traction_desc_matches_spec(desc, context.spec))
					{
						all_match = false;
					}
				}
				veh.append(v);
				descs.append(desc);
			}
			if (!all_available || !all_traction || !any_power || !all_match)
			{
				continue;
			}
			if (!traction_route_exists_for_vehicle(cnv->front(), cnv.get_rep(), dep->get_pos(), destination))
			{
				continue;
			}
			spare_unit_t *unit = new spare_unit_t();
			unit->depot = dep;
			unit->is_convoy = true;
			unit->convoy_id = cnv.get_id();
			unit->key = (uintptr_t)cnv.get_rep();
			unit->powered_units = powered_units;
			unit->vehicles = veh;
			unit->descs = descs;
			unit->label.printf("%s: %s (%u)", translator::translate("Consist"), cnv->get_name(), powered_units);
			depot_units.append(unit);
		}
		// Loose vehicles in the depot, grouped with their compulsory partners.
		vector_tpl<vehicle_t*> loose_available;
		vector_tpl<bool> loose_used;
		for (auto const v : dep->get_vehicle_list())
		{
			if (v != NULL && v->get_convoi() == NULL && depot_t::vehicle_is_available_for_depot_assembly(v, now))
			{
				loose_available.append(v);
				loose_used.append(false);
			}
		}
		for (uint32 i = 0; i < loose_available.get_count(); i++)
		{
			if (loose_used[i])
			{
				continue;
			}
			vehicle_t *v = loose_available[i];
			const vehicle_desc_t *desc = v->get_desc();
			if (!traction_desc_matches_spec(desc, context.spec))
			{
				continue;
			}
			slist_tpl<const vehicle_desc_t*> chain;
			get_compulsory_coupling_chain(desc, chain);
			vector_tpl<uint32> chain_indices;
			bool complete = true;
			for (uint32 c = 0; c < chain.get_count(); c++)
			{
				const vehicle_desc_t *wanted = chain.at(c);
				sint32 found = -1;
				if (wanted == desc && !loose_used[i])
				{
					found = (sint32)i;
				}
				else
				{
					for (uint32 j = 0; j < loose_available.get_count(); j++)
					{
						if (loose_used[j])
						{
							continue;
						}
						if (loose_available[j]->get_desc() == wanted && !chain_indices.is_contained(j))
						{
							found = (sint32)j;
							break;
						}
					}
				}
				if (found < 0)
				{
					complete = false;
					break;
				}
				chain_indices.append((uint32)found);
			}
			if (!complete)
			{
				continue;
			}
			if (!traction_route_exists_for_vehicle(v, NULL, dep->get_pos(), destination))
			{
				continue;
			}
			spare_unit_t *unit = new spare_unit_t();
			unit->depot = dep;
			unit->is_convoy = false;
			unit->key = (uintptr_t)v;
			unit->powered_units = 0;
			for (uint32 c = 0; c < chain_indices.get_count(); c++)
			{
				loose_used[chain_indices[c]] = true;
				vehicle_t *w = loose_available[chain_indices[c]];
				unit->vehicles.append(w);
				unit->descs.append(w->get_desc());
				if (w->get_desc()->get_power() > 0)
				{
					unit->powered_units++;
				}
			}
			unit->label.append(translator::translate("Loose stock"));
			unit->label.append(": ");
			for (uint32 c = 0; c < unit->descs.get_count(); c++)
			{
				if (c > 0)
				{
					unit->label.append(" + ");
				}
				unit->label.append(translator::translate(unit->descs[c]->get_name()));
			}
			depot_units.append(unit);
		}
		bool connected = !depot_units.empty();
		if (!connected)
		{
			// An empty or unsuitable depot may still be connected for buying a
			// matching vehicle type. Test the first allowed matching type.
			vector_tpl<const vehicle_desc_t*> pool;
			collect_vehicle_pool(context.player, context.waytype, consist_order_element_t::any_catg_index, pool);
			const uint16 depot_traction = dep->get_traction_types();
			for (uint32 i = 0; i < pool.get_count(); i++)
			{
				const vehicle_desc_t *desc = pool[i];
				if (!traction_desc_is_powered_unit(desc) || !traction_desc_matches_spec(desc, context.spec))
				{
					continue;
				}
				if (desc->get_waytype() != dep->get_wegtyp() || (desc->get_traction_type() & depot_traction) == 0)
				{
					continue;
				}
				vehicle_t *test = vehicle_builder_t::build(dep->get_pos(), context.player, NULL, desc);
				if (test == NULL)
				{
					continue;
				}
				test->set_flag(obj_t::not_on_map);
				test->set_owner(context.player);
				const bool reachable = traction_route_exists_for_vehicle(test, NULL, dep->get_pos(), destination);
				delete test;
				if (reachable)
				{
					connected = true;
					break;
				}
			}
		}
		if (!connected)
		{
			for (uint32 i = 0; i < depot_units.get_count(); i++)
			{
				delete depot_units[i];
			}
			continue;
		}
		cont_entries.add_table(2, 0);
		{
			gui_label_buf_t *lb_depot = cont_entries.new_component<gui_label_buf_t>();
			lb_depot->buf().printf("%s: %s", translator::translate("Depot"), dep->get_name());
			lb_depot->set_fixed_width(400);
			lb_depot->set_tooltip(dep->get_name());
			lb_depot->update();
			button_t *bt_open = cont_entries.new_component<button_t>();
			bt_open->init(button_t::roundbox, "Open depot", scr_coord(0, 0), scr_size(D_BUTTON_WIDTH, D_BUTTON_HEIGHT));
			bt_open->set_tooltip("Open this depot beside this dialogue to buy suitable vehicles.");
			bt_open->add_listener(this);
			depot_button_depots.append(dep);
			depot_buttons.append(bt_open);
		}
		cont_entries.end_table();
		if (depot_units.empty())
		{
			gui_label_buf_t *lb_empty = cont_entries.new_component<gui_label_buf_t>();
			lb_empty->buf().append(translator::translate("No suitable vehicles in this depot. Open the depot to buy some."));
			lb_empty->set_fixed_width(500);
			lb_empty->set_color(SYSCOL_TEXT_INACTIVE);
			lb_empty->update();
		}
		else
		{
			for (uint32 i = 0; i < depot_units.get_count(); i++)
			{
				spare_unit_t *unit = depot_units[i];
				const bool selected = selected_keys.is_contained(unit->key);
				cont_entries.add_table(2, 0);
				{
					button_t *bt = cont_entries.new_component<button_t>();
					bt->init(button_t::roundbox_state, selected ? "Selected" : "Select", scr_coord(0, 0), scr_size(D_BUTTON_WIDTH, D_BUTTON_HEIGHT));
					bt->set_tooltip("Select this vehicle or consist for sending.");
					bt->pressed = selected;
					bt->add_listener(this);
					gui_label_buf_t *lb_unit = cont_entries.new_component<gui_label_buf_t>();
					lb_unit->buf().append(unit->label);
					lb_unit->set_fixed_width(400);
					lb_unit->set_tooltip(unit->label);
					lb_unit->update();
					units.append(unit);
					unit_buttons.append(bt);
				}
				cont_entries.end_table();
			}
		}
	}
	for (uint32 i = selected_keys.get_count(); i-- > 0;)
	{
		bool found = false;
		for (uint32 u = 0; u < units.get_count(); u++)
		{
			if (units[u]->key == selected_keys[i])
			{
				found = true;
				break;
			}
		}
		if (!found)
		{
			selected_keys.remove_at(i);
		}
	}
	cont_entries.set_size(cont_entries.get_min_size());
}


void traction_spares_frame_t::open_depot_beside(depot_t *depot)
{
	if (depot == NULL)
	{
		return;
	}
	gui_frame_t *existing = win_get_magic((ptrdiff_t)depot);
	if (existing != NULL)
	{
		top_win(existing, false);
		return;
	}
	depot_frame_t *win = new depot_frame_t(depot);
	const scr_size depot_size = win->get_min_windowsize();
	const scr_coord hpos = win_get_pos(this);
	const scr_size hsize = get_windowsize();
	scr_coord dpos = hpos;
	if (hpos.x + hsize.w + D_H_SPACE + depot_size.w <= display_get_width())
	{
		dpos.x = hpos.x + hsize.w + D_H_SPACE;
		dpos.y = hpos.y;
	}
	else if (hpos.x - D_H_SPACE - depot_size.w >= 0)
	{
		dpos.x = hpos.x - D_H_SPACE - depot_size.w;
		dpos.y = hpos.y;
	}
	else
	{
		dpos.x = max(0, min(hpos.x, (scr_coord_val)(display_get_width() - depot_size.w)));
		dpos.y = hpos.y + hsize.h + D_V_SPACE;
		if (dpos.y + depot_size.h > display_get_height())
		{
			dpos.y = max(0, hpos.y - D_V_SPACE - depot_size.h);
		}
	}
	create_win(dpos, win, w_info, (ptrdiff_t)depot);
}


bool traction_spares_frame_t::dispatch()
{
	if (context.player == NULL || !context.halt.is_bound() || !context.halt->can_lay_over())
	{
		status_buf.clear();
		status_buf.append(translator::translate("This stop cannot hold spare vehicles."));
		lb_status.buf().clear();
		lb_status.buf().append(status_buf);
		lb_status.set_color(COL_WARNING);
		lb_status.update();
		return false;
	}
	const koord3d destination = context.destination != koord3d::invalid
		? context.destination : context.halt->get_basis_pos3d();
	vector_tpl<depot_t*> send_depots;
	vector_tpl<cbuffer_t*> extras;
	auto sequence_valid = [](const vector_tpl<spare_unit_t*> &seq) -> bool
	{
		if (seq.empty())
		{
			return false;
		}
		if (seq[0]->descs.empty() || seq[0]->descs[0] == NULL || !seq[0]->descs[0]->can_follow(nullptr))
		{
			return false;
		}
		for (uint32 i = 0; i + 1 < seq.get_count(); i++)
		{
			if (seq[i]->descs.empty() || seq[i + 1]->descs.empty())
			{
				return false;
			}
			const vehicle_desc_t *prev = seq[i]->descs.back();
			const vehicle_desc_t *next = seq[i + 1]->descs[0];
			if (prev == NULL || next == NULL || !prev->can_lead(next) || !next->can_follow(prev))
			{
				return false;
			}
		}
		const vehicle_desc_t *last = seq.back()->descs.back();
		return last != NULL && last->can_lead(nullptr);
	};

	bool failed = false;
	for (auto const dep : depot_t::get_depot_list())
	{
		if (dep == NULL || dep->get_owner() != context.player || dep->get_wegtyp() != context.waytype)
		{
			continue;
		}
		vector_tpl<spare_unit_t*> chosen;
		for (uint32 i = 0; i < units.get_count(); i++)
		{
			if (units[i]->depot == dep && selected_entry(units[i]))
			{
				chosen.append(units[i]);
			}
		}
		if (chosen.empty())
		{
			continue;
		}
		if (!sequence_valid(chosen))
		{
			vector_tpl<spare_unit_t*> reversed;
			for (uint32 i = chosen.get_count(); i-- > 0;)
			{
				reversed.append(chosen[i]);
			}
			if (!sequence_valid(reversed))
			{
				status_buf.clear();
				status_buf.append(translator::translate("The selected vehicles cannot be coupled into one consist."));
				lb_status.buf().clear();
				lb_status.buf().append(status_buf);
				lb_status.set_color(COL_WARNING);
				lb_status.update();
				failed = true;
				break;
			}
			chosen = reversed;
		}
		cbuffer_t *extra = new cbuffer_t();
		extra->printf("%d,%d,%d", destination.x, destination.y, destination.z);
		for (uint32 i = 0; i < chosen.get_count() && !failed; i++)
		{
			spare_unit_t *unit = chosen[i];
			if (unit->is_convoy)
			{
				bool found = false;
				for (auto const c : dep->get_convoy_list())
				{
					if (c.is_bound() && c.get_id() == unit->convoy_id)
					{
						found = true;
						break;
					}
				}
				if (!found)
				{
					failed = true;
					break;
				}
				extra->printf(";C%u", (unsigned int)unit->convoy_id);
			}
			else
			{
				for (uint32 v = 0; v < unit->vehicles.get_count(); v++)
				{
					sint32 index = 0;
					bool found = false;
					for (auto const loose : dep->get_vehicle_list())
					{
						if (loose == unit->vehicles[v])
						{
							found = true;
							break;
						}
						index++;
					}
					if (!found)
					{
						failed = true;
						break;
					}
					extra->printf(";L%d", index);
				}
			}
		}
		if (failed || extra->len() > MAX_TOOL_PARAM_LEN - 256)
		{
			delete extra;
			failed = true;
			break;
		}
		send_depots.append(dep);
		extras.append(extra);
	}
	if (failed)
	{
		for (uint32 i = 0; i < extras.get_count(); i++)
		{
			delete extras[i];
		}
		return false;
	}
	if (send_depots.empty())
	{
		return false;
	}
	for (uint32 i = 0; i < send_depots.get_count(); i++)
	{
		send_depots[i]->call_depot_tool('T', convoihandle_t(), extras[i]->get_str());
		delete extras[i];
	}
	destroy_win(this);
	return true;
}


void traction_spares_frame_t::draw(scr_coord pos, scr_size size)
{
	if (!context.halt.is_bound())
	{
		destroy_win(this);
		return;
	}
	uint32 sig = 17u;
	sig = sig * 33u + (uint32)context.destination.x;
	sig = sig * 33u + (uint32)context.destination.y;
	sig = sig * 33u + (uint32)context.destination.z;
	for (auto const dep : depot_t::get_depot_list())
	{
		if (dep == NULL || dep->get_owner() != context.player || dep->get_wegtyp() != context.waytype)
		{
			continue;
		}
		sig = sig * 33u + (uint32)dep->get_pos().x;
		sig = sig * 33u + (uint32)dep->get_pos().y;
		for (auto const v : dep->get_vehicle_list())
		{
			sig = sig * 33u + (uint32)(uintptr_t)v;
			sig = sig * 33u + (uint32)(uintptr_t)(v != NULL ? v->get_desc() : NULL);
		}
		for (auto const c : dep->get_convoy_list())
		{
			sig = sig * 33u + c.get_id();
			if (c.is_bound())
			{
				for (uint8 i = 0; i < c->get_vehicle_count(); i++)
				{
					sig = sig * 33u + (uint32)(uintptr_t)c->get_vehicle(i)->get_desc();
				}
			}
		}
	}
	if (sig != stock_signature || rebuild_requested)
	{
		stock_signature = sig;
		rebuild_requested = false;
		update_entries();
		update_status();
	}
	gui_frame_t::draw(pos, size);
}


bool traction_spares_frame_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	if (comp == &bt_send)
	{
		return dispatch();
	}
	if (comp == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	for (uint32 i = 0; i < unit_buttons.get_count(); i++)
	{
		if (comp == unit_buttons[i])
		{
			spare_unit_t *unit = units[i];
			if (selected_keys.is_contained(unit->key))
			{
				for (uint32 k = 0; k < selected_keys.get_count(); k++)
				{
					if (selected_keys[k] == unit->key)
					{
						selected_keys.remove_at(k);
						break;
					}
				}
			}
			else
			{
				selected_keys.append(unit->key);
			}
			const bool selected = selected_keys.is_contained(unit->key);
			unit_buttons[i]->pressed = selected;
			unit_buttons[i]->set_text(selected ? "Selected" : "Select");
			update_status();
			return true;
		}
	}
	for (uint32 i = 0; i < depot_buttons.get_count(); i++)
	{
		if (comp == depot_buttons[i])
		{
			open_depot_beside(depot_button_depots[i]);
			return true;
		}
	}
	return false;
}
