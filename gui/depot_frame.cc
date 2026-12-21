/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

/*
 * The depot window, where to buy convois
 */

#include <stdio.h>
#include <algorithm>

#include "../simunits.h"
#include "../simworld.h"
#include "../vehicle/vehicle.h"
#include "../simconvoi.h"
#include "../simdepot.h"
#include "simwin.h"
#include "../simcolor.h"
#include "../simdebug.h"
#include "../display/simgraph.h"
#include "../display/viewport.h"
#include "../simline.h"
#include "../simlinemgmt.h"
#include "../simmenu.h"
#include "../simtool.h"
#include "../simskin.h"

#include "../descriptor/building_desc.h"


#include "schedule_gui.h"
#include "line_management_gui.h"
#include "line_item.h"
#include "convoy_item.h"
#include "messagebox.h"
#include "schedule_list.h"

#include "../dataobj/schedule.h"
#include "../dataobj/translator.h"
#include "../dataobj/environment.h"

#include "../player/simplay.h"

#include "../utils/simstring.h"
#include "../utils/cbuffer_t.h"
#include "../utils/simrandom.h"

#include "../bauer/vehikelbauer.h"

#include "../boden/wege/weg.h"

#include "depot_frame.h"
#include "convoi_detail_t.h"
#include "components/gui_colorbox.h"
#include "components/gui_numberinput.h"
#include "components/gui_table.h"


// A scroll pane with a minimum viewport height for the depot stock and queue
// lists. The pane takes any extra height the window gives it, so enlarging the
// window enlarges the list.
class gui_depot_stock_scrollpane_t : public gui_scrollpane_t
{
	scr_coord_val min_viewport_height;
public:
	gui_depot_stock_scrollpane_t(gui_component_t *comp, scr_coord_val height) : gui_scrollpane_t(comp, false, true), min_viewport_height(height) {}

	scr_size get_min_size() const OVERRIDE
	{
		// Use the table's natural width so the frame grows to fit every column,
		// and reserve the vertical scrollbar so it cannot cover the last one.
		return scr_size(comp->get_min_size().w + D_SCROLLBAR_WIDTH, min_viewport_height);
	}
	scr_size get_max_size() const OVERRIDE { return scr_size(gui_scrollpane_t::get_max_size().w, scr_size::inf.h); }
};


// Identifies the overhaul counter that the Depot stock window shows. The window
// has one compact column for the counter, so it shows the counter with the
// greatest fraction of its own limit.
enum overhaul_counter_unit_t
{
	OVERHAUL_COUNTER_NONE,
	OVERHAUL_COUNTER_KM,
	OVERHAUL_COUNTER_MONTHS,
	OVERHAUL_COUNTER_FLIGHT_CYCLES
};

static overhaul_counter_unit_t get_closest_overhaul_counter(const vehicle_t *v, uint32 &used)
{
	const vehicle_desc_t *desc = v->get_desc();
	used = 0;
	uint32 limit = 0;
	overhaul_counter_unit_t unit = OVERHAUL_COUNTER_NONE;
	const auto consider = [&](const uint32 candidate_used, const uint32 candidate_limit, const overhaul_counter_unit_t candidate_unit) {
		if (candidate_limit == 0) {
			return;
		}
		if (limit == 0 || (uint64)candidate_used * limit > (uint64)used * candidate_limit) {
			used = candidate_used;
			limit = candidate_limit;
			unit = candidate_unit;
		}
	};
	consider(v->get_km_since_last_overhaul(), desc->get_max_distance_between_overhauls(), OVERHAUL_COUNTER_KM);
	consider(v->get_months_since_last_overhaul(), desc->get_max_months_between_overhauls(), OVERHAUL_COUNTER_MONTHS);
	consider(v->get_takeoffs_since_last_overhaul(), desc->get_waytype() == air_wt ? desc->get_max_takeoffs() : 0, OVERHAUL_COUNTER_FLIGHT_CYCLES);
	return unit;
}


/**
 * Shows the loose vehicles stored in a depot and the depot maintenance queue.
 * Loose vehicles can be mothballed here; a consist's queue position can be
 * changed here. Both actions commit through TOOL_CHANGE_DEPOT so every peer
 * applies them.
 */
// A table that keeps its natural row heights but takes any extra width the
// window gives it. gui_aligned_container_t::set_shrink_to_min() constrains both
// axes, which would stop the name column from expanding horizontally.
//
// Header cells are pinned to their minimum width while the column widths are
// distributed, so they cannot ratchet wider and absorb the space that belongs to
// the expanding name column. They are stretched to their columns after layout.
class gui_stock_table_t : public gui_aligned_container_t
{
	vector_tpl<gui_table_header_t*> headers;

public:
	void clear_headers() { headers.clear(); }
	void add_header(gui_table_header_t *header) { headers.append(header); }

	void set_size(scr_size size) OVERRIDE
	{
		for (gui_table_header_t *const header : headers) {
			header->set_size(header->get_min_size());
		}

		gui_aligned_container_t::set_size(size);

		for (uint32 i = 0; i < headers.get_count(); i++) {
			gui_table_header_t *const header = headers[i];
			const scr_coord_val right = i + 1 < headers.get_count() ? headers[i + 1]->get_pos().x - D_H_SPACE : get_size().w - D_H_SPACE;
			const scr_coord_val width = max(header->get_min_size().w, right - header->get_pos().x);
			header->set_size(scr_size(width, header->get_size().h));
		}
	}

	scr_size get_max_size() const OVERRIDE { return scr_size(scr_size::inf.w, get_min_size().h); }
};


// A name cell with a small minimum width but no maximum width. The table gives
// the spare horizontal space to this cell when the window is widened, so the
// vehicle name grows instead of staying clipped at a fixed width.
class gui_expanding_label_t : public gui_label_buf_t
{
	scr_coord_val min_width;
public:
	gui_expanding_label_t(scr_coord_val min_width_) : gui_label_buf_t(SYSCOL_TEXT, gui_label_t::left), min_width(min_width_) {}

	scr_size get_min_size() const OVERRIDE { return scr_size(min_width, D_LABEL_HEIGHT); }
	scr_size get_max_size() const OVERRIDE { return scr_size(scr_size::inf.w, D_LABEL_HEIGHT); }
};


static gui_table_header_t *add_stock_header(gui_stock_table_t *table, const char *text, const char *tooltip, gui_label_t::align_t align = gui_label_t::left)
{
	gui_table_header_t *header = table->new_component<gui_table_header_t>(text, SYSCOL_TH_BACKGROUND_LEFT, align);
	header->set_tooltip(translator::translate(tooltip));
	header->set_fixed_width(proportional_string_width(translator::translate(text)) + 2);
	table->add_header(header);
	return header;
}


class depot_stock_frame_t : public gui_frame_t, private action_listener_t
{
	depot_t *depot;
	gui_stock_table_t cont_stock, cont_queue;
	gui_depot_stock_scrollpane_t scroll_stock, scroll_queue;
	gui_label_buf_t lb_capacity;
	vector_tpl<button_t*> stock_buttons;
	vector_tpl<button_t*> stock_sale_buttons;
	vector_tpl<button_t*> stock_price_reset_buttons;
	vector_tpl<gui_numberinput_t*> stock_price_inputs;
	vector_tpl<vehicle_t*> stock_vehicles;
	vector_tpl<uint32> stock_indices;
	vector_tpl<uint32> stock_listing_ids;
	vector_tpl<button_t*> queue_up_buttons;
	vector_tpl<button_t*> queue_down_buttons;
	vector_tpl<convoihandle_t> queue_consists;
	vector_tpl<gui_label_buf_t*> consist_remaining_labels;
	vector_tpl<uint32> loose_job_queue_indices;
	vector_tpl<gui_label_buf_t*> loose_remaining_labels;
	uint32 cached_signature = 0xFFFFFFFFu;

	uint32 calc_signature() const;
	void rebuild();
	void update_remaining_labels();

public:
	depot_stock_frame_t(depot_t *d);

	uint32 get_geometry_id() const OVERRIDE { return gui_geom_depot_stock; }
	void draw(scr_coord pos, scr_size size) OVERRIDE;
	bool action_triggered(gui_action_creator_t *comp, value_t) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "depot.txt"; }
};


// One percent of the suggested price, rounded down to 1, 2 or 5 times a power
// of ten so that the arrow buttons stay useful across the price range.
static sint32 get_price_step(sint64 suggested)
{
	sint64 step = suggested / 100;
	if (step < 1)
	{
		return 1;
	}
	sint64 magnitude = 1;
	while (magnitude * 10 <= step)
	{
		magnitude *= 10;
	}
	const sint64 leading = step / magnitude;
	if (leading >= 5)
	{
		return (sint32)(5 * magnitude);
	}
	if (leading >= 2)
	{
		return (sint32)(2 * magnitude);
	}
	return (sint32)magnitude;
}


uint32 depot_stock_frame_t::calc_signature() const
{
	uint32 signature = 2166136261u;
	const auto mix = [&signature](uint32 value) {
		signature = (signature ^ value) * 16777619u;
	};

	mix(depot->get_vehicle_list().get_count());
	for (vehicle_t *v : depot->get_vehicle_list()) {
		mix((uint32)v->get_is_mothballed());
		mix(v->get_availability());
		mix(v->get_km_since_last_overhaul());
		mix(v->get_months_since_last_overhaul());
		mix(v->get_takeoffs_since_last_overhaul());
		mix(v->has_depot_job() ? (uint32)v->get_depot_job_state() + 1 : 0u);
		mix(v->get_depot_queue_index());
	}

	mix(depot->get_maintenance_queue().get_count());
	for (vehicle_t *v : depot->get_maintenance_queue()) {
		mix(v->get_depot_job_state());
		mix(v->get_depot_queue_index());
	}

	mix(depot->get_under_maintenance().get_count());
	for (convoihandle_t cnv : depot->get_under_maintenance()) {
		mix(cnv.get_id());
	}

	if (world()->get_second_hand_market() != NULL) {
		for (second_hand_listing_t *const listing : world()->get_second_hand_market()->get_listings()) {
			if (listing->seller_nr == depot->get_owner_nr() && listing->origin_depot == depot->get_pos() && listing->vehicle != NULL) {
				mix(listing->id);
				mix(listing->vehicle->get_availability());
			}
		}
	}

	mix((uint32)world()->get_active_player_nr());

	return signature;
}


depot_stock_frame_t::depot_stock_frame_t(depot_t *d) :
	gui_frame_t("Depot stock"),
	depot(d),
	scroll_stock(&cont_stock, D_LABEL_HEIGHT * 6),
	scroll_queue(&cont_queue, D_LABEL_HEIGHT * 7)
{
	// The compact rows are narrower than the default scroll-pane cap; allow the
	// pane to take the table's natural width instead of clipping its right edge.
	scroll_stock.set_min_width(1024);
	scroll_queue.set_min_width(1024);
	set_table_layout(1,0);
	set_margin(scr_size(D_MARGIN_LEFT, D_MARGIN_TOP), scr_size(D_MARGIN_RIGHT, D_MARGIN_BOTTOM));
	set_spacing(scr_size(D_H_SPACE, D_V_SPACE));

	gui_label_t *stock_heading = new_component<gui_label_t>("Loose vehicles", SYSCOL_TEXT_STRONG);
	stock_heading->set_tooltip(translator::translate("Vehicles stored loose in this depot, available for consist assembly."));
	add_component(&scroll_stock);

	add_table(3,1);
	{
		gui_label_t *queue_heading = new_component<gui_label_t>("Maintenance queue", SYSCOL_TEXT_STRONG);
		queue_heading->set_tooltip(translator::translate("Vehicles and consists waiting for or receiving maintenance in this depot."));
		if (skinverwaltung_t::vehicle_maintenance != NULL) {
			new_component<gui_image_t>(skinverwaltung_t::vehicle_maintenance->get_image_id(0), 0, ALIGN_CENTER_V, true)->set_tooltip(translator::translate("Maintenance places in use / total places"));
		}
		else {
			new_component<gui_empty_t>();
		}
		add_component(&lb_capacity);
	}
	end_table();
	add_component(&scroll_queue);

	rebuild();

	scr_size min_size = get_min_size();
	min_size.w = max(min_size.w, D_DEFAULT_WIDTH) + D_SCROLLBAR_WIDTH + D_H_SPACE;
	set_min_windowsize(min_size);
	set_windowsize(scr_size(min_size.w, max(min_size.h, D_DEFAULT_HEIGHT + 10 * D_LABEL_HEIGHT)));
	set_resizemode(diagonal_resize);
}


void depot_stock_frame_t::rebuild()
{
	cached_signature = calc_signature();

	const bool can_edit = player_t::check_owner(depot->get_owner(), world()->get_active_player());
	const sint64 now = world()->get_ticks();
	const bool simplified_maintenance = world()->get_settings().get_simplified_maintenance();
	const char *const simplified_tooltip = translator::translate("Disabled in simplified maintenance mode.");
	const uint16 capacity = (uint16)max(1, (int)depot->get_tile()->get_desc()->get_max_vehicles_under_maintenance());

	if (simplified_maintenance) {
		lb_capacity.buf().append("n/a");
		lb_capacity.set_color(SYSCOL_TEXT_INACTIVE);
		lb_capacity.set_tooltip(simplified_tooltip);
	}
	else {
		lb_capacity.buf().printf("%u/%u", (uint32)depot->count_in_progress_depot_jobs(), (uint32)capacity);
		lb_capacity.set_color(SYSCOL_TEXT);
		lb_capacity.set_tooltip(translator::translate("Maintenance places in use / total places"));
	}
	lb_capacity.update();

	// Loose vehicles and vehicles for sale: compact rows led by the waytype
	// icon. The name is clipped to a fixed width and the full name is available
	// as a mouseover.
	cont_stock.clear_headers();
	cont_stock.remove_all();
	cont_stock.set_table_layout(8,0);
	cont_stock.set_spacing(scr_size(D_H_SPACE, 2));
	stock_buttons.clear();
	stock_sale_buttons.clear();
	stock_price_reset_buttons.clear();
	stock_price_inputs.clear();
	stock_vehicles.clear();
	stock_indices.clear();
	stock_listing_ids.clear();

	cont_stock.new_component<gui_empty_t>();
	gui_table_header_t *vehicle_header = cont_stock.new_component<gui_table_header_t>("Vehicle", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
	vehicle_header->set_fixed_width(proportional_string_width(translator::translate("Vehicle")) + 2);
	cont_stock.add_header(vehicle_header);
	gui_table_header_t *availability_header = add_stock_header(&cont_stock, "Availability", "Availability of the vehicle; lower availability means longer maintenance.");
	gui_table_header_t *since_overhaul_header = add_stock_header(&cont_stock, "Since overhaul", "The overhaul counter closest to its limit: distance, months or flight cycles.");
	if (simplified_maintenance) {
		availability_header->set_color(SYSCOL_TEXT_INACTIVE);
		availability_header->set_tooltip(simplified_tooltip);
		since_overhaul_header->set_color(SYSCOL_TEXT_INACTIVE);
		since_overhaul_header->set_tooltip(simplified_tooltip);
	}
	add_stock_header(&cont_stock, "State", "Available, waiting for a maintenance place, maintenance in progress, complete, mothballed or for sale.");
	add_stock_header(&cont_stock, "Mothball", "Mothball or return this vehicle to service. Each transition charges one month's fixed maintenance.");
	add_stock_header(&cont_stock, "For sale", "Offer this vehicle for sale to other companies, or withdraw an existing offer.");
	add_stock_header(&cont_stock, "Price", "The asking price. The suggested price is the current second-hand value. The arrows change it by a fraction of that value; Reset restores it.");

	bool any_vehicle = false;
	const auto add_stock_row = [&](vehicle_t *v, uint32 depot_index, second_hand_listing_t *listing) {
		any_vehicle = true;
		stock_vehicles.append(v);
		stock_indices.append(depot_index);
		stock_listing_ids.append(listing != NULL ? listing->id : 0);

		const image_id vehicle_image = v->get_desc()->get_image_id(ribi_t::dir_southwest, goods_manager_t::none, v->get_current_livery());
		if (vehicle_image != IMG_EMPTY) {
			cont_stock.new_component<gui_image_t>(vehicle_image, depot->get_owner_nr(), ALIGN_CENTER_V, true);
		}
		else {
			cont_stock.new_component<gui_empty_t>();
		}

		gui_expanding_label_t *name = cont_stock.new_component<gui_expanding_label_t>(D_BUTTON_WIDTH * 2);
		name->buf().append(translator::translate(v->get_desc()->get_name()));
		name->set_tooltip(translator::translate(v->get_desc()->get_name()));
		name->set_color(listing != NULL ? SYSCOL_OUT_OF_PRODUCTION : (v->get_is_mothballed() ? SYSCOL_TEXT_INACTIVE : SYSCOL_TEXT));
		name->update();

		if (simplified_maintenance) {
			gui_label_t *disabled = cont_stock.new_component<gui_label_t>("n/a", SYSCOL_TEXT_INACTIVE);
			disabled->set_tooltip(simplified_tooltip);
		}
		else {
			gui_aligned_container_t *availability = cont_stock.add_table(2,1);
			availability->set_spacing(scr_size(2,1));
			{
				gui_availability_bar_t *bar = availability->new_component<gui_availability_bar_t>();
				bar->set_size(scr_size(D_BUTTON_WIDTH / 2, max(4, LINEASCENT / 2 + 2)));
				bar->set_availability(v->get_availability());
				gui_label_buf_t *percent = availability->new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
				percent->set_fixed_width(proportional_string_width("100%") + 2);
				percent->buf().printf("%u%%", (uint32)v->get_availability());
				percent->set_tooltip(translator::translate("Availability"));
				percent->update();
			}
			cont_stock.end_table();
		}

		uint32 overhaul_used = 0;
		const overhaul_counter_unit_t overhaul_counter = get_closest_overhaul_counter(v, overhaul_used);
		PIXVAL overhaul_color = SYSCOL_TEXT;
		if (simplified_maintenance) {
			overhaul_color = SYSCOL_TEXT_INACTIVE;
		}
		else if (overhaul_counter == OVERHAUL_COUNTER_NONE) {
			overhaul_color = SYSCOL_TEXT_WEAK;
		}
		else if (v->is_overhaul_due()) {
			overhaul_color = COL_DANGER;
		}
		gui_label_buf_t *since_overhaul = cont_stock.new_component<gui_label_buf_t>(overhaul_color, gui_label_t::right);
		since_overhaul->set_fixed_width(max(proportional_string_width("88888 flight cycles"), proportional_string_width(translator::translate("no overhauls required"))) + 2);
		switch (overhaul_counter) {
			case OVERHAUL_COUNTER_KM:
				since_overhaul->buf().printf("%u km", overhaul_used);
				break;
			case OVERHAUL_COUNTER_MONTHS:
				since_overhaul->buf().printf(overhaul_used < 2 ? translator::translate("%i month") : translator::translate("%i months"), (int)overhaul_used);
				break;
			case OVERHAUL_COUNTER_FLIGHT_CYCLES:
				since_overhaul->buf().printf(overhaul_used < 2 ? translator::translate("%u flight cycle") : translator::translate("%u flight cycles"), overhaul_used);
				break;
			default:
				since_overhaul->buf().append(translator::translate("no overhauls required"));
				break;
		}
		const char *since_overhaul_tooltip;
		if (simplified_maintenance) {
			since_overhaul_tooltip = simplified_tooltip;
		}
		else if (overhaul_counter == OVERHAUL_COUNTER_NONE) {
			since_overhaul_tooltip = translator::translate("No overhaul limit applies to this vehicle.");
		}
		else if (v->is_overhaul_due()) {
			since_overhaul_tooltip = translator::translate("This vehicle is due for overhaul. The column shows the counter closest to its limit: distance, months or flight cycles.");
		}
		else {
			since_overhaul_tooltip = translator::translate("The overhaul counter closest to its limit: distance, months or flight cycles.");
		}
		since_overhaul->set_tooltip(since_overhaul_tooltip);
		since_overhaul->update();

		PIXVAL state_color = COL_SAFETY;
		const char *state_tooltip = "Available";
		if (listing != NULL) {
			state_color = SYSCOL_OUT_OF_PRODUCTION;
			state_tooltip = "For sale";
		}
		else if (v->has_depot_job()) {
			switch (v->get_depot_job_state()) {
				case vehicle_t::depot_job_waiting:
					state_color = COL_CAUTION;
					state_tooltip = "Waiting for a maintenance place";
					break;
				case vehicle_t::depot_job_in_progress:
					state_color = COL_WARNING;
					state_tooltip = "Maintenance in progress";
					break;
				case vehicle_t::depot_job_complete:
					state_tooltip = "Maintenance complete";
					break;
				default:
					break;
			}
		}
		else if (v->get_is_mothballed()) {
			state_color = COL_INACTIVE;
			state_tooltip = "Mothballed";
		}
		else if (v->get_depot_release_time() > now) {
			state_color = COL_CAUTION;
			state_tooltip = "Replenishing range";
		}
		gui_colorbox_t *state = cont_stock.new_component<gui_colorbox_t>();
		state->init(state_color, scr_size(10, 10), true, false);
		state->set_tooltip(translator::translate(state_tooltip));

		cont_stock.add_table(2,1)->set_spacing(scr_size(2,1));
		{
			button_t *bt = cont_stock.new_component<button_t>();
			bt->init(button_t::square_state, "");
			bt->pressed = listing == NULL && v->get_is_mothballed();
			bt->set_tooltip(listing != NULL ? "Withdraw the vehicle from sale before mothballing it." : (v->get_is_mothballed() ? "Return this vehicle to service and charge one month of fixed maintenance." : "Take this vehicle out of service and charge one month of fixed maintenance."));
			bt->add_listener(this);
			if (listing != NULL || !can_edit || v->get_convoi() != NULL || v->has_depot_job() || v->get_desc()->get_engine_type() == vehicle_desc_t::engine_t::bio) {
				bt->disable();
			}
			stock_buttons.append(bt);

			if (listing != NULL) {
				gui_label_buf_t *cost = cont_stock.new_component<gui_label_buf_t>(SYSCOL_TEXT_WEAK, gui_label_t::right);
				cost->buf().append("-");
				cost->update();
			}
			else {
				char cost_text[128];
				// book_vehicle_maintenance() applies calc_adjusted_monthly_figure, so
				// show the same adjusted amount that the mothball transition books.
				const sint64 mothball_cost = world()->calc_adjusted_monthly_figure(v->get_fixed_cost(welt));
				money_to_string(cost_text, (double)mothball_cost / 100.0, true);
				gui_label_buf_t *cost = cont_stock.new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
				cost->buf().append(cost_text);
				cost->set_tooltip(translator::translate("One month's fixed maintenance, charged when the vehicle is mothballed or returned to service."));
				cost->update();
				cost->set_fixed_width(proportional_string_width(cost_text) + 2);
			}
		}
		cont_stock.end_table();

		const bool is_listed = listing != NULL;
		vector_tpl<vehicle_t *> sale_group;
		const bool can_list = can_edit && !is_listed && depot->get_vehicle_group_for_sale(v, sale_group);

		button_t *sale = cont_stock.new_component<button_t>();
		sale->init(button_t::square_state, "");
		sale->pressed = is_listed;
		if (is_listed) {
			sale->set_tooltip("Withdraw this vehicle and the vehicles that must run with it from sale and return them to the depot.");
		}
		else if (sale_group.get_count() > 1) {
			sale->set_tooltip("Put this vehicle and the vehicles that must run with it up for sale at the prices shown.");
		}
		else if (!can_list && depot->is_vehicle_listable(v)) {
			sale->set_tooltip("This vehicle and the vehicles that must run with it cannot all be listed from this depot.");
		}
		else if (!can_list) {
			sale->set_tooltip("This vehicle cannot be listed while it is in works, mothballed or coupled to a Consist.");
		}
		else {
			sale->set_tooltip("Put this vehicle up for sale at the price shown.");
		}
		sale->add_listener(this);
		if (!can_list && !is_listed) {
			sale->disable();
		}
		stock_sale_buttons.append(sale);

		sint64 asking = is_listed ? listing->price : v->calc_sale_value();
		asking /= 100;
		if (asking < 0) {
			asking = 0;
		}
		if (asking > 20000000) {
			asking = 20000000;
		}
		sint64 suggested = v->calc_sale_value() / 100;
		if (suggested < 0) {
			suggested = 0;
		}
		if (suggested > 20000000) {
			suggested = 20000000;
		}

		cont_stock.add_table(2,1)->set_spacing(scr_size(2,1));
		{
			gui_numberinput_t *price = cont_stock.new_component<gui_numberinput_t>();
			price->init((sint32)asking, 0, 20000000, gui_numberinput_t::AUTOLINEAR, false, 8, true);
			price->set_formatted(true);
			price->set_increment_mode(get_price_step(suggested));
			price->add_listener(this);
			if (!can_edit || (!can_list && !is_listed)) {
				price->disable();
			}
			stock_price_inputs.append(price);

			button_t *reset = cont_stock.new_component<button_t>();
			reset->init(button_t::roundbox, "Reset");
			reset->set_tooltip("Reset the asking price to the suggested price.");
			reset->add_listener(this);
			if (!can_edit || (!can_list && !is_listed)) {
				reset->disable();
			}
			stock_price_reset_buttons.append(reset);
		}
		cont_stock.end_table();
	};

	uint32 vehicle_index = 0;
	for (vehicle_t *v : depot->get_vehicle_list()) {
		add_stock_row(v, vehicle_index++, NULL);
	}
	if (world()->get_second_hand_market() != NULL) {
		for (second_hand_listing_t *const listing : world()->get_second_hand_market()->get_listings()) {
			if (listing->seller_nr == depot->get_owner_nr() && listing->origin_depot == depot->get_pos() && listing->vehicle != NULL) {
				add_stock_row(listing->vehicle, 0, listing);
			}
		}
	}

	if (!any_vehicle) {
		cont_stock.new_component_span<gui_label_t>("No loose vehicles in this depot", 8);
	}

	// Maintenance queue: one row per Consist, then one row per loose job.
	cont_queue.clear_headers();
	cont_queue.remove_all();
	cont_queue.set_table_layout(7,0);
	cont_queue.set_spacing(scr_size(D_H_SPACE, 2));
	queue_up_buttons.clear();
	queue_down_buttons.clear();
	queue_consists.clear();
	consist_remaining_labels.clear();
	loose_job_queue_indices.clear();
	loose_remaining_labels.clear();

	cont_queue.new_component<gui_empty_t>();
	gui_table_header_t *job_header = add_stock_header(&cont_queue, "Job", "Consist or loose vehicle in the maintenance queue.");
	gui_table_header_t *state_header = add_stock_header(&cont_queue, "State", "Waiting for a maintenance place, maintenance in progress, or complete.");
	gui_table_header_t *order_header = add_stock_header(&cont_queue, "Order", "Position in the maintenance queue.", gui_label_t::right);
	gui_table_header_t *remaining_header = add_stock_header(&cont_queue, "Remaining", "Time until this job is released.", gui_label_t::right);
	gui_table_header_t *priority_header = cont_queue.new_component_span<gui_table_header_t>("Priority", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
	priority_header->set_tooltip(translator::translate("Move this consist or vehicle to the front or back of the maintenance queue."));
	priority_header->set_fixed_width(max(proportional_string_width(translator::translate("Priority")), D_BUTTON_HEIGHT * 2 + D_H_SPACE) + 2);
	cont_queue.add_header(priority_header);
	if (simplified_maintenance) {
		job_header->set_color(SYSCOL_TEXT_INACTIVE);
		job_header->set_tooltip(simplified_tooltip);
		state_header->set_color(SYSCOL_TEXT_INACTIVE);
		state_header->set_tooltip(simplified_tooltip);
		order_header->set_color(SYSCOL_TEXT_INACTIVE);
		order_header->set_tooltip(simplified_tooltip);
		remaining_header->set_color(SYSCOL_TEXT_INACTIVE);
		remaining_header->set_tooltip(simplified_tooltip);
		priority_header->set_color(SYSCOL_TEXT_INACTIVE);
		priority_header->set_tooltip(simplified_tooltip);
	}

	bool any_job = false;
	for (convoihandle_t cnv : depot->get_under_maintenance()) {
		if (!cnv.is_bound()) {
			continue;
		}
		any_job = true;

		uint16 working = 0;
		uint16 waiting = 0;
		uint32 consist_queue_order = UINT32_MAX;
		for (vehicle_t *v : depot->get_maintenance_queue()) {
			if (v->get_convoi() == cnv.get_rep()) {
				if (v->get_depot_queue_index() < consist_queue_order) {
					consist_queue_order = v->get_depot_queue_index();
				}
				if (v->get_depot_job_state() == vehicle_t::depot_job_in_progress) {
					working++;
				}
				else if (v->get_depot_job_state() == vehicle_t::depot_job_waiting) {
					waiting++;
				}
			}
		}

		image_id consist_image = IMG_EMPTY;
		if (cnv->get_vehicle_count() > 0) {
			vehicle_t *const front = cnv->get_vehicle(0);
			consist_image = front->get_desc()->get_image_id(ribi_t::dir_southwest, goods_manager_t::none, front->get_current_livery());
		}
		if (consist_image != IMG_EMPTY) {
			cont_queue.new_component<gui_image_t>(consist_image, depot->get_owner_nr(), ALIGN_CENTER_V, true);
		}
		else {
			cont_queue.new_component<gui_empty_t>();
		}

		gui_expanding_label_t *name = cont_queue.new_component<gui_expanding_label_t>(D_BUTTON_WIDTH * 2);
		name->buf().append(cnv->get_name());
		name->set_tooltip(cnv->get_name());
		name->update();

		const PIXVAL state_color = working > 0 ? COL_WARNING : (waiting > 0 ? COL_CAUTION : COL_SAFETY);
		const char *state_tooltip = working > 0 ? "At least one vehicle is being maintained" : (waiting > 0 ? "Waiting for a maintenance place" : "Maintenance complete");
		gui_colorbox_t *state = cont_queue.new_component<gui_colorbox_t>();
		state->init(state_color, scr_size(10, 10), true, false);
		state->set_tooltip(translator::translate(state_tooltip));

		const sint64 remaining = depot->convoy_maintenance_remaining(cnv);
		gui_label_buf_t *order_label = cont_queue.new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
		order_label->set_fixed_width(proportional_string_width("888") + 2);
		if (consist_queue_order != UINT32_MAX) {
			order_label->buf().printf("%u", consist_queue_order + 1);
		}
		else {
			order_label->buf().append("-");
			order_label->set_color(SYSCOL_TEXT_WEAK);
		}
		order_label->set_tooltip(translator::translate("Queue position"));
		order_label->update();

		gui_label_buf_t *remaining_label = cont_queue.new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
		remaining_label->set_fixed_width(proportional_string_width("00:00:00") + 2);
		if (remaining > 0) {
			char time_as_clock[32];
			world()->sprintf_ticks(time_as_clock, sizeof(time_as_clock), remaining);
			remaining_label->buf().append(time_as_clock);
		}
		else {
			remaining_label->buf().append("-");
			remaining_label->set_color(SYSCOL_TEXT_WEAK);
		}
		remaining_label->set_tooltip(translator::translate("Time until released"));
		remaining_label->update();
		consist_remaining_labels.append(remaining_label);

		button_t *up = cont_queue.new_component<button_t>();
		up->init(button_t::arrowup, NULL);
		up->set_tooltip("Move this consist to the front of the maintenance queue.");
		up->add_listener(this);
		if (!can_edit) {
			up->disable();
		}
		queue_up_buttons.append(up);

		button_t *down = cont_queue.new_component<button_t>();
		down->init(button_t::arrowdown, NULL);
		down->set_tooltip("Move this consist to the back of the maintenance queue.");
		down->add_listener(this);
		if (!can_edit) {
			down->disable();
		}
		queue_down_buttons.append(down);
		queue_consists.append(cnv);
	}

	for (vehicle_t *v : depot->get_maintenance_queue()) {
		if (v->get_convoi() != NULL) {
			continue;
		}
		any_job = true;

		const image_id vehicle_image = v->get_desc()->get_image_id(ribi_t::dir_southwest, goods_manager_t::none, v->get_current_livery());
		if (vehicle_image != IMG_EMPTY) {
			cont_queue.new_component<gui_image_t>(vehicle_image, depot->get_owner_nr(), ALIGN_CENTER_V, true);
		}
		else {
			cont_queue.new_component<gui_empty_t>();
		}

		gui_expanding_label_t *name = cont_queue.new_component<gui_expanding_label_t>(D_BUTTON_WIDTH * 2);
		name->buf().append(translator::translate(v->get_desc()->get_name()));
		name->set_tooltip(translator::translate(v->get_desc()->get_name()));
		name->update();

		PIXVAL state_color = COL_CAUTION;
		const char *state_tooltip = "Waiting for a maintenance place";
		if (v->get_depot_job_state() == vehicle_t::depot_job_in_progress) {
			state_color = COL_WARNING;
			state_tooltip = "Maintenance in progress";
		}
		else if (v->get_depot_job_state() == vehicle_t::depot_job_complete) {
			state_color = COL_SAFETY;
			state_tooltip = "Maintenance complete";
		}
		gui_colorbox_t *state = cont_queue.new_component<gui_colorbox_t>();
		state->init(state_color, scr_size(10, 10), true, false);
		state->set_tooltip(translator::translate(state_tooltip));

		gui_label_buf_t *order_label = cont_queue.new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
		order_label->set_fixed_width(proportional_string_width("888") + 2);
		order_label->buf().printf("%u", v->get_depot_queue_index() + 1);
		order_label->set_tooltip(translator::translate("Queue position"));
		order_label->update();

		sint64 remaining = 0;
		if (v->get_depot_job_state() == vehicle_t::depot_job_in_progress) {
			remaining = v->get_depot_release_time() > now ? v->get_depot_release_time() - now : 0;
		}
		else if (v->get_depot_job_state() == vehicle_t::depot_job_waiting) {
			const sint64 release = v->get_depot_release_time();
			remaining = release > now ? release - now : v->get_depot_job_duration();
		}
		gui_label_buf_t *remaining_label = cont_queue.new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
		remaining_label->set_fixed_width(proportional_string_width("00:00:00") + 2);
		if (remaining > 0) {
			char time_as_clock[32];
			world()->sprintf_ticks(time_as_clock, sizeof(time_as_clock), remaining);
			remaining_label->buf().append(time_as_clock);
		}
		else {
			remaining_label->buf().append("-");
			remaining_label->set_color(SYSCOL_TEXT_WEAK);
		}
		remaining_label->set_tooltip(translator::translate("Time until released"));
		remaining_label->update();
		loose_job_queue_indices.append(v->get_depot_queue_index());
		loose_remaining_labels.append(remaining_label);

		cont_queue.new_component<gui_empty_t>();
		cont_queue.new_component<gui_empty_t>();
	}

	if (!any_job) {
		gui_label_t *note = cont_queue.new_component_span<gui_label_t>(simplified_maintenance
			? "Maintenance queue disabled in simplified maintenance mode."
			: "No maintenance jobs", 7);
		if (simplified_maintenance) {
			note->set_color(SYSCOL_TEXT_INACTIVE);
			note->set_tooltip(simplified_tooltip);
		}
	}

	// Recalculate the tables and their scroll panes after the rebuild. Without
	// this, changing a row (for example, clicking the mothball checkbox) leaves
	// the scroll pane with the old content size and it can draw a stale or
	// partially scrolled list until the window is resized.
	if (scroll_stock.get_size().w > 0) {
		scroll_stock.set_size(scroll_stock.get_size());
	}
	if (scroll_queue.get_size().w > 0) {
		scroll_queue.set_size(scroll_queue.get_size());
	}
}


void depot_stock_frame_t::update_remaining_labels()
{
	const sint64 now = world()->get_ticks();

	for (uint32 i = 0; i < consist_remaining_labels.get_count() && i < queue_consists.get_count(); i++) {
		if (!queue_consists[i].is_bound()) {
			continue;
		}
		const sint64 remaining = depot->convoy_maintenance_remaining(queue_consists[i]);
		if (remaining > 0) {
			char time_as_clock[32];
			world()->sprintf_ticks(time_as_clock, sizeof(time_as_clock), remaining);
			consist_remaining_labels[i]->buf().append(time_as_clock);
			consist_remaining_labels[i]->set_color(SYSCOL_TEXT);
		}
		else {
			consist_remaining_labels[i]->buf().append("-");
			consist_remaining_labels[i]->set_color(SYSCOL_TEXT_WEAK);
		}
		consist_remaining_labels[i]->update();
	}

	for (uint32 i = 0; i < loose_remaining_labels.get_count() && i < loose_job_queue_indices.get_count(); i++) {
		vehicle_t *v = NULL;
		const uint32 queue_index = loose_job_queue_indices[i];
		for (vehicle_t *candidate : depot->get_maintenance_queue()) {
			if (candidate->get_depot_queue_index() == queue_index && candidate->get_convoi() == NULL) {
				v = candidate;
				break;
			}
		}
		if (v == NULL) {
			continue;
		}
		sint64 remaining = 0;
		if (v->get_depot_job_state() == vehicle_t::depot_job_in_progress) {
			remaining = v->get_depot_release_time() > now ? v->get_depot_release_time() - now : 0;
		}
		else if (v->get_depot_job_state() == vehicle_t::depot_job_waiting) {
			const sint64 release = v->get_depot_release_time();
			remaining = release > now ? release - now : v->get_depot_job_duration();
		}
		if (remaining > 0) {
			char time_as_clock[32];
			world()->sprintf_ticks(time_as_clock, sizeof(time_as_clock), remaining);
			loose_remaining_labels[i]->buf().append(time_as_clock);
			loose_remaining_labels[i]->set_color(SYSCOL_TEXT);
		}
		else {
			loose_remaining_labels[i]->buf().append("-");
			loose_remaining_labels[i]->set_color(SYSCOL_TEXT_WEAK);
		}
		loose_remaining_labels[i]->update();
	}
}


void depot_stock_frame_t::draw(scr_coord pos, scr_size size)
{
	if (calc_signature() != cached_signature) {
		rebuild();
	}
	else {
		update_remaining_labels();
	}
	gui_frame_t::draw(pos, size);
}


bool depot_stock_frame_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	if (!player_t::check_owner(depot->get_owner(), world()->get_active_player())) {
		return true;
	}

	for (uint32 i = 0; i < stock_buttons.get_count(); i++) {
		if (comp == stock_buttons[i]) {
			cbuffer_t extra;
			extra.printf("%u", stock_indices[i]);
			depot->call_depot_tool('m', convoihandle_t(), extra);
			cached_signature = 0xFFFFFFFFu;
			return true;
		}
	}

	for (uint32 i = 0; i < stock_sale_buttons.get_count() && i < stock_listing_ids.get_count(); i++) {
		if (comp == stock_sale_buttons[i]) {
			cbuffer_t extra;
			if (stock_listing_ids[i] != 0) {
				extra.printf("%u", stock_listing_ids[i]);
				depot->call_depot_tool('j', convoihandle_t(), extra);
			}
			else if (i < stock_price_inputs.get_count()) {
				const sint64 price = (sint64)stock_price_inputs[i]->get_value() * 100;
				extra.printf("%u,%lld", stock_indices[i], price);
				depot->call_depot_tool('h', convoihandle_t(), extra);
			}
			cached_signature = 0xFFFFFFFFu;
			return true;
		}
	}

	for (uint32 i = 0; i < stock_price_reset_buttons.get_count() && i < stock_price_inputs.get_count(); i++) {
		if (comp == stock_price_reset_buttons[i]) {
			vehicle_t *const v = i < stock_vehicles.get_count() ? stock_vehicles[i] : NULL;
			if (v == NULL) {
				return true;
			}
			sint64 suggested = v->calc_sale_value() / 100;
			if (suggested < 0) {
				suggested = 0;
			}
			if (suggested > 20000000) {
				suggested = 20000000;
			}
			stock_price_inputs[i]->set_value((sint32)suggested);
			if (i < stock_listing_ids.get_count() && stock_listing_ids[i] != 0) {
				cbuffer_t extra;
				extra.printf("%u,%lld", stock_listing_ids[i], suggested * 100);
				depot->call_depot_tool('k', convoihandle_t(), extra);
			}
			return true;
		}
	}

	for (uint32 i = 0; i < stock_price_inputs.get_count() && i < stock_listing_ids.get_count(); i++) {
		if (comp == stock_price_inputs[i] && stock_listing_ids[i] != 0) {
			cbuffer_t extra;
			const sint64 price = (sint64)stock_price_inputs[i]->get_value() * 100;
			extra.printf("%u,%lld", stock_listing_ids[i], price);
			depot->call_depot_tool('k', convoihandle_t(), extra);
			return true;
		}
	}

	for (uint32 i = 0; i < queue_consists.get_count(); i++) {
		if (comp == queue_up_buttons[i] || comp == queue_down_buttons[i]) {
			if (queue_consists[i].is_bound()) {
				depot->call_depot_tool(comp == queue_up_buttons[i] ? 'p' : 'P', queue_consists[i], NULL);
				cached_signature = 0xFFFFFFFFu;
			}
			return true;
		}
	}

	return false;
}


void open_depot_stock_window(depot_t *depot)
{
	create_win({ 40, 40 }, new depot_stock_frame_t(depot), w_info, magic_depot_stock + (ptrdiff_t)depot);
}


bool depot_frame_t::compare_line(linehandle_t const& a, linehandle_t const& b)
{
	// first: try to sort by line letter code
	const char *alcl = a->get_linecode_l();
	const char *blcl = b->get_linecode_l();
	if (strcmp(alcl, blcl)) {
		return strcmp(alcl, blcl) < 0;
	}
	const char *alcr = a->get_linecode_r();
	const char *blcr = b->get_linecode_r();
	if (strcmp(alcr, blcr)) {
		return strcmp(alcr, blcr) < 0;
	}

	// second: try to sort by number
	const char *atxt = a->get_name();
	int aint = 0;
	// isdigit produces with UTF8 assertions ...
	if (atxt[0] >= '0'  &&  atxt[0] <= '9') {
		aint = atoi(atxt);
	}
	else if (atxt[0] == '('  &&  atxt[1] >= '0'  &&  atxt[1] <= '9') {
		aint = atoi(atxt + 1);
	}
	const char *btxt = b->get_name();
	int bint = 0;
	if (btxt[0] >= '0'  &&  btxt[0] <= '9') {
		bint = atoi(btxt);
	}
	else if (btxt[0] == '('  &&  btxt[1] >= '0'  &&  btxt[1] <= '9') {
		bint = atoi(btxt + 1);
	}
	if (aint != bint) {
		return aint < bint;
	}
	// otherwise: sort by name
	return strcmp(atxt, btxt) < 0;
}

depot_frame_t::depot_frame_t(depot_t* depot) :
	gui_frame_t("", NULL),
	depot(depot),
	icnv(-1),
	convoy_assembler(this)
{
	old_vehicle_count = 0;

	if (depot) {
		old_vehicle_count = depot->get_vehicle_list().get_count()+1;
		init(depot);
	}
}

void depot_frame_t::init(depot_t *dep)
{
	depot = dep;
	reset_depot_name();
	set_owner(depot->get_owner());
	icnv = depot->convoi_count()-1;

DBG_DEBUG("depot_frame_t::depot_frame_t()","get_max_convoi_length()=%i",depot->get_max_convoi_length());
	last_selected_line = depot->get_last_selected_line();
	no_schedule_text     = translator::translate("<no schedule set>");
	clear_schedule_text  = translator::translate("<clear schedule>");
	unique_schedule_text = translator::translate("<individual schedule>");
	new_line_text        = translator::translate("<create new line>");
	line_separator       = translator::translate("--------------------------------");
	new_convoy_text      = translator::translate("new convoi");
	promote_to_line_text = translator::translate("<promote to line>");

	line_type_flags = 0;

	convoy_assembler.init(depot->get_wegtyp(), depot->get_owner_nr(), check_way_electrified(true));
	init_table();
	set_convoy();

	if(depot->get_traction_types() == 0)
	{
		lb_traction_types.buf().printf("%s", translator::translate("Unpowered vehicles only"));
	}
	else if(depot->get_traction_types() == 65535)
	{
		lb_traction_types.buf().printf("%s", translator::translate("All traction types"));
	}
	else
	{
		uint16 shifter;
		bool first = true;
		for(uint16 i = 0; i < (vehicle_desc_t::MAX_TRACTION_TYPE); i ++)
		{
			shifter = 1 << i;
			if((shifter & depot->get_traction_types()))
			{
				if(first)
				{
					first = false;
					lb_traction_types.buf().clear();
				}
				else
				{
					lb_traction_types.buf().printf(", ");
				}
				lb_traction_types.buf().printf("%s", translator::translate(vehicle_builder_t::engine_type_names[(vehicle_desc_t::engine_t)(i+1)]));
			}
		}
	}
	lb_traction_types.update();

	// Show the fuel symbol of the depot's traction type next to its name. A
	// depot that accepts several traction types uses the generic fuel symbol.
	const uint16 traction_types = depot->get_traction_types();
	const skin_desc_t *traction_fuel = NULL;
	if (traction_types == 65535) {
		traction_fuel = skinverwaltung_t::vehicle_fuel;
	}
	else if (traction_types != 0) {
		int first_type = -1;
		uint8 type_count = 0;
		for (uint16 i = 0; i < vehicle_desc_t::MAX_TRACTION_TYPE; i++) {
			if (traction_types & (1 << i)) {
				if (first_type < 0) {
					first_type = i;
				}
				type_count++;
			}
		}
		if (type_count == 1 && first_type == vehicle_desc_t::electric && skinverwaltung_t::electricity != NULL) {
			// The table-size electric fuel glyph is 21x27; the small Electricity
			// bolt keeps the depot header at text height.
			traction_fuel = skinverwaltung_t::electricity;
		}
		else {
			traction_fuel = (type_count > 1 || first_type < 0) ? skinverwaltung_t::vehicle_fuel : get_engine_fuel_symbol((uint8)first_type);
		}
	}
	if (traction_fuel != NULL) {
		img_traction_fuel.set_image(traction_fuel->get_image_id(0), true);
		img_traction_fuel.set_visible(true);
	}
	else {
		img_traction_fuel.set_visible(false);
	}

	convoy_assembler.update_convoi();

	line_selector.set_width(convoy_selector.get_size().w);
	line_selector.set_width_fixed(true);
	set_resizemode( diagonal_resize );
	// The minimum size follows the current content, which includes the consist
	// summary and the specification of the first listed vehicle.
	reset_min_windowsize();
	// A depot window carries a lot of text; never open narrower than the theme's
	// default dialogue width, which grows with the font.
	scr_size min_size = get_min_windowsize();
	min_size.w = max(min_size.w, D_DEFAULT_WIDTH);
	set_min_windowsize(min_size);
	// The specification pane keeps its fixed reserve height and the vehicle list
	// takes the height that remains above it, down to one row. Open with three
	// rows of vehicles, so the specification does not leave the list too short.
	// The list's minimum height already holds one row, so two more rows are added
	// to it, and never less than the height that a scroll pane reserves by
	// default (half the theme's default window height). The window never opens
	// taller than the space between the toolbar and the status bar, because a
	// window that is taller than that cannot be moved fully into view.
	const scr_coord_val one_row = gui_convoy_assembler_t::get_grid(depot->get_wegtyp()).y + gui_image_list_t::BORDER * 2;
	const scr_coord_val default_list_height = D_DEFAULT_HEIGHT / 2 - D_MARGIN_TOP - D_MARGIN_BOTTOM;
	const scr_coord_val usable_height = max((scr_coord_val)0, display_get_height() - env_t::iconsize.h - win_get_statusbar_height());
	const scr_coord_val wanted_height = min_size.h + max(2 * one_row, default_list_height);
	set_windowsize(scr_size(min_size.w, min(wanted_height, max(min_size.h, usable_height))));
	resize(scr_size(0,0));

	depot->clear_command_pending();
}

void depot_frame_t::init_table()
{
	/*
	 * [SELECT]:
	 */
	set_table_layout(1,0);
	set_margin(scr_size(0,0), scr_size(0,0));

	add_table(1,0)->set_margin(scr_size(D_MARGIN_LEFT, D_MARGIN_TOP), scr_size(D_MARGIN_RIGHT, 0));
		add_table(1,1)->set_spacing(scr_size(0, D_V_SPACE));
		{
			new_component<gui_label_t>(translator::translate(depot->get_type_name()), SYSCOL_TEXT_STRONG);
		}
		end_table();
		add_table(4,1);
		{
			name_input.set_text(name, sizeof(name));
			name_input.add_listener(this);
			add_component(&name_input);

			// Bolt image for electrified depots:
			img_bolt.set_image(skinverwaltung_t::electricity->get_image_id(0), true);
			img_bolt.set_rigid(true);
			add_component(&img_bolt);

			// Fuel symbol for the depot's traction type.
			img_traction_fuel.set_rigid(true);
			add_component(&img_traction_fuel);
			lb_traction_types.set_color(SYSCOL_TRACTION_TYPE);
			add_component(&lb_traction_types);
		}
		end_table();
		add_table(3,2);
		{
			// text will be translated by ourselves (after update data)!
			add_component(&lb_convois);

			convoy_selector.set_highlight_color(color_idx_to_rgb(depot->get_owner()->get_player_color1() + 1));
			convoy_selector.add_listener(this);
			add_component(&convoy_selector);
			lb_vehicle_count.init(SYSCOL_TEXT,gui_label_t::right);
			add_component(&lb_vehicle_count);

			/*
			 * [SELECT ROUTE]:
			 */
			add_table(2,1);
			{
				// goto line button
				if (skinverwaltung_t::open_window) {
					line_button.init(button_t::imagebox, NULL);
					line_button.set_image(skinverwaltung_t::open_window->get_image_id(0));
				}
				else {
					line_button.set_typ(button_t::arrowright);
				}
				line_button.add_listener(this);
				add_component(&line_button);
				new_component<gui_label_t>("Serves Line:");
			}
			end_table();

			line_selector.add_listener(this);
			line_selector.set_highlight_color( color_idx_to_rgb(depot->get_owner()->get_player_color1() + 1));
			line_selector.set_wrapping(false);
			line_selector.set_focusable(true);
			add_component(&line_selector);

			add_table(3,1)->set_spacing(scr_size(0,0));
			{
				// [freight type filter buttons]
				filter_btn_all_pas.init(button_t::roundbox_state, NULL, scr_coord(0,0), scr_size(D_BUTTON_HEIGHT, D_BUTTON_HEIGHT));
				filter_btn_all_pas.set_image(skinverwaltung_t::passengers->get_image_id(0));
				filter_btn_all_pas.set_tooltip("filter_pas_line");
				filter_btn_all_pas.add_listener(this);
				add_component(&filter_btn_all_pas);

				filter_btn_all_mails.init(button_t::roundbox_state, NULL, scr_coord(0,0), scr_size(D_BUTTON_HEIGHT, D_BUTTON_HEIGHT));
				filter_btn_all_mails.set_image(skinverwaltung_t::mail->get_image_id(0));
				filter_btn_all_mails.set_tooltip("filter_mail_line");
				filter_btn_all_mails.add_listener(this);
				add_component(&filter_btn_all_mails);

				filter_btn_all_freights.init(button_t::roundbox_state, NULL, scr_coord(0,0), scr_size(D_BUTTON_HEIGHT, D_BUTTON_HEIGHT));
				filter_btn_all_freights.set_image(skinverwaltung_t::goods->get_image_id(0));
				filter_btn_all_freights.set_tooltip("filter_freight_line");
				filter_btn_all_freights.add_listener(this);
				add_component(&filter_btn_all_freights);
			}
			end_table();
		}
		end_table();

		/*
		* [ACTIONS]
		*/
		add_table(6,1)->set_force_equal_columns(true);
			bt_start.init(button_t::roundbox | button_t::flexible, "Start");
			bt_start.add_listener(this);
			bt_start.set_tooltip("Start the selected vehicle(s)");
			add_component(&bt_start);

			bt_schedule.init(button_t::roundbox | button_t::flexible, "Fahrplan");
			bt_schedule.add_listener(this);
			bt_schedule.set_tooltip("Give the selected vehicle(s) an individual schedule"); // translated to "Edit the selected vehicle(s) individual schedule or assigned line"
			add_component(&bt_schedule);

			bt_copy_convoi.init(button_t::roundbox | button_t::flexible, "Copy Convoi");
			bt_copy_convoi.add_listener(this);
			bt_copy_convoi.set_tooltip("Copy the selected convoi and its schedule or line");
			add_component(&bt_copy_convoi);

			bt_sell.init(button_t::roundbox | button_t::flexible, "verkaufen");
			bt_sell.add_listener(this);
			bt_sell.set_tooltip("Sell the selected vehicle(s)");
			add_component(&bt_sell);

			bt_details.init(button_t::roundbox_state | button_t::flexible, "Details");
			if (skinverwaltung_t::open_window) {
				bt_details.set_image(skinverwaltung_t::open_window->get_image_id(0));
				bt_details.set_image_position_right(true);
			}
			bt_details.add_listener(this);
			bt_details.set_tooltip("Open the convoy detail window");
			bt_details.disable();
			add_component(&bt_details);

			bt_stock.init(button_t::roundbox | button_t::flexible, "Depot stock");
			bt_stock.add_listener(this);
			bt_stock.set_tooltip("Show the loose vehicles and the maintenance queue in this depot");
			add_component(&bt_stock);
		end_table();
	end_table();

	// assembler
	add_component(&convoy_assembler);
}


// returns position of depot on the map
koord3d depot_frame_t::get_weltpos(bool)
{
	return depot->get_pos();
}


bool depot_frame_t::is_weltpos()
{
	return ( welt->get_viewport()->is_on_center( get_weltpos(false) ) );
}


void depot_frame_t::set_windowsize( scr_size size )
{
	convoy_assembler.set_panel_width();
	gui_frame_t::set_windowsize(size);
}


void depot_frame_t::grow_width(scr_coord_val extra)
{
	if (extra <= 0)
	{
		return;
	}
	const scr_size size = get_windowsize();
	const sint32 width = min((sint32)size.w + (sint32)extra, (sint32)display_get_width());
	if (width > size.w)
	{
		// The minimum width follows, so that the window keeps the width that the
		// content needs when it is reduced to its minimum size.
		const scr_size min_size = get_min_windowsize();
		if (min_size.w < width)
		{
			set_min_windowsize(scr_size((scr_coord_val)width, min_size.h));
		}
		set_windowsize(scr_size((scr_coord_val)width, size.h));
	}
}


void depot_frame_t::activate_convoi( convoihandle_t c )
{
	icnv = -1;	// deselect
	for(  uint i = 0;  i < depot->convoi_count();  i++  ) {
		if(  c == depot->get_convoi(i)  ) {
			icnv = i;
			break;
		}
	}
	set_convoy();
}

/*
static void get_line_list(const depot_t* depot, vector_tpl<linehandle_t>* lines)
{
	depot->get_owner()->simlinemgmt.get_lines(depot->get_line_type(), lines, line_type_flags, true);
}
*/

/*
* Reset convoy count
*/
void depot_frame_t::update_data()
{
	bool has_stock = !depot->get_vehicle_list().empty()
		|| !depot->get_maintenance_queue().empty()
		|| depot->convoi_count() > 0
		|| !depot->get_under_maintenance().empty();
	if (welt->get_second_hand_market() != NULL)
	{
		for (second_hand_listing_t *const listing : welt->get_second_hand_market()->get_listings())
		{
			if (listing->origin_depot == depot->get_pos())
			{
				has_stock = true;
				break;
			}
		}
	}
	bt_stock.enable(has_stock);
	bt_stock.set_tooltip(has_stock
		? translator::translate("Show the loose vehicles and the maintenance queue in this depot")
		: translator::translate("This depot has no loose vehicles, jobs, Consists or listings to show"));

	cbuffer_t &txt_convois = lb_convois.buf();
	switch(depot->convoi_count()) {
		case 0: {
			txt_convois.printf( translator::translate("no convois") );
			break;
		}

		case 1: {
			if(  icnv == -1  ) {
				txt_convois.append( translator::translate("1 convoi") );
			}
			else {
				txt_convois.printf( translator::translate("convoi %d of %d"), icnv + 1, depot->convoi_count() );
			}
			break;
		}

		default: {
			if(  icnv == -1  ) {
				txt_convois.printf( translator::translate("%d convois"), depot->convoi_count() );
			}
			else {
				txt_convois.printf( translator::translate("convoi %d of %d"), icnv + 1, depot->convoi_count() );
			}
			break;
		}
	}
	lb_convois.update();

	/*
	* Reset counts and check for valid vehicles
	*/
	convoihandle_t cnv = depot->get_convoi( icnv );

	// update convoy selector
	convoy_selector.clear_elements();
	convoy_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( new_convoy_text, SYSCOL_TEXT ) ;
	convoy_selector.set_selection(0);

	// check all matching convoys
	for(convoihandle_t const c : depot->get_convoy_list()) {
		convoy_selector.new_component<convoy_scrollitem_t>(c) ;
		if(  cnv.is_bound()  &&  c == cnv  ) {
			convoy_selector.set_selection( convoy_selector.count_elements() - 1 );
		}
	}

	// update the line selector
	build_line_list();
	set_resale_value();

	reset_min_windowsize();
	set_windowsize(scr_size(max(get_min_windowsize().w, get_windowsize().w), max(get_min_windowsize().h, get_windowsize().h)));
	resize(scr_size(0,0));
}

void depot_frame_t::build_line_list()
{
	convoihandle_t cnv = depot->get_convoi(icnv);
	line_selector.clear_elements();
	int extra_option = 0;
	// check all matching lines
	if (cnv.is_bound()) {
		selected_line = cnv->get_line();
	}
	if(  !last_selected_line.is_bound()  ) {
		// new line may have a valid line now
		last_selected_line = selected_line;
		// if still nothing, resort to line management dialoge
		if(  !last_selected_line.is_bound()  ) {
			// try last specific line
			last_selected_line = schedule_list_gui_t::selected_line[ depot->get_owner()->get_player_nr() ][ depot->get_line_type() ];
		}
		if(  !last_selected_line.is_bound()  ) {
			// try last general line
			last_selected_line = schedule_list_gui_t::selected_line[ depot->get_owner()->get_player_nr() ][ 0 ];
			if(  last_selected_line.is_bound()  &&  last_selected_line->get_linetype() != depot->get_line_type()  ) {
				last_selected_line = linehandle_t();
			}
		}
	}
	if(  cnv.is_bound()  &&  cnv->get_schedule()  &&  !cnv->get_schedule()->empty()  ) {
		if (cnv->get_line().is_bound()) {
			line_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( clear_schedule_text, SYSCOL_TEXT ) ;
			line_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( new_line_text, SYSCOL_TEXT ) ;
			extra_option += 2;
		}
		else {
			line_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( unique_schedule_text, SYSCOL_TEXT ) ;
			line_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( promote_to_line_text, SYSCOL_TEXT ) ;
			extra_option += 2;
		}
	}
	else {
		line_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( no_schedule_text, SYSCOL_TEXT ) ;
		line_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( new_line_text, SYSCOL_TEXT ) ;
		extra_option += 2;
	}
	// select "create new schedule" for default
	line_selector.set_selection( 0 );
	if( last_selected_line.is_bound() ) {
		line_selector.new_component<line_scrollitem_t>( last_selected_line ) ;
		extra_option++;
		if (selected_line == last_selected_line) {
			line_selector.set_selection(line_selector.count_elements() - 1);
		}
	}
	if (selected_line.is_bound() && (selected_line != last_selected_line)) {
		// Places the currently selected line for safety.
		line_selector.new_component<line_scrollitem_t>(selected_line);
		line_selector.set_selection(line_selector.count_elements() - 1);
		extra_option++;
	}
	line_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( line_separator, SYSCOL_TEXT ) ;
	extra_option++;

	vector_tpl<linehandle_t> lines;
	depot->get_owner()->simlinemgmt.get_lines(depot->get_line_type(), &lines, line_type_flags, true);
	std::sort(lines.begin(), lines.end(), compare_line);
	for(linehandle_t const line : lines ) {
		line_selector.new_component<line_scrollitem_t>(line) ;
		if(  selected_line.is_bound()  &&  selected_line == line  ) {
			line_selector.set_selection( line_selector.count_elements() - 1 );
		}
	}
	if(  line_selector.get_selection() == 0  ) {
		// no line selected
		selected_line = linehandle_t();
	}
}


void depot_frame_t::rename_depot()
{
	const char *t = name_input.get_text();
	// only change if old name and current name are the same
	// otherwise some unintended undo if renaming would occur
	if(  t  &&  t[0]  &&  strcmp(t, depot->get_name())  &&  strcmp(old_name, depot->get_name())==0) {
		// text changed => call tool
		cbuffer_t buf;
		buf.printf("d%s,%s", depot->get_pos().get_str(), t);
		tool_t *tool = create_tool(TOOL_RENAME | SIMPLE_TOOL);
		tool->set_default_param(buf);
		welt->set_tool(tool, depot->get_owner());
		// since init always returns false, it is safe to delete immediately
		delete tool;
		// do not trigger this command again
		tstrncpy(old_name, depot->get_name(), sizeof(old_name));
	}
}

void depot_frame_t::reset_depot_name()
{
	tstrncpy(old_name, depot->get_name(), sizeof(old_name));
	tstrncpy(name, depot->get_name(), sizeof(name));
	set_name(translator::translate(depot->get_name()));
}



sint64 depot_frame_t::calc_sale_value(const vehicle_desc_t *veh_type)
{
	sint64 wert = 0;
	for(vehicle_t* const v : depot->get_vehicle_list()) {
		if(  v->get_desc() == veh_type  ) {
			bool refund = false;
			wert += depot->get_disposal_value(v, refund);
		}
	}
	return wert;
}


void depot_frame_t::set_resale_value(sint64 nominal_cost, sint64 resale_value, bool refund)
{
	txt_convoi_cost.clear();
	char buf[128];
	money_to_string(buf, resale_value / 100.0);
	if (refund) {
		bt_sell.set_text(translator::translate("Refund"));
		txt_convoi_cost.printf(translator::translate("Return the vehicle(s) for a refund of %s."), buf);
		bt_sell.set_tooltip(txt_convoi_cost);
	}
	else {
		bt_sell.set_text(translator::translate("Scrap"));
		txt_convoi_cost.printf(translator::translate("Scrap the convoy for %s."), buf);
		bt_sell.set_tooltip(txt_convoi_cost);
	}
	(void)nominal_cost;
	return;
}


bool depot_frame_t::action_triggered( gui_action_creator_t *comp, value_t p)
{
	convoihandle_t cnv = depot->get_convoi( icnv );

	if(  depot->is_command_pending()  ) {
		// block new commands until last command is executed
		return true;
	}

	if(  comp != NULL  ) {	// message from outside!
		if(  comp == &bt_start  ) {
			if(  cnv.is_bound()  ) {
				//first: close schedule (will update schedule on clients)
				destroy_win( (ptrdiff_t)cnv->get_schedule() );
				// only then call the tool to start
				char tool = (event_get_last_control_shift() ^ tool_t::control_invert)==2 ? 'B' : 'b'; // start all with CTRL-click
				depot->call_depot_tool( tool, cnv, NULL);
				set_convoy();
			}
			return true;
		} else if(comp == &bt_schedule) {
			if(  line_selector.get_selection() == 1  &&  !line_selector.is_dropped()  ) { // create new line
				// promote existing individual schedule to line
				cbuffer_t buf;
				if(  cnv.is_bound()  &&  !selected_line.is_bound()  ) {
					schedule_t* schedule = cnv->get_schedule();
					if(  schedule  ) {
						schedule->sprintf_schedule( buf );
					}
				}
				if(  tool_param_fits_network( buf )  ) {
					depot->call_depot_tool('l', convoihandle_t(), buf);
				}
				else {
					show_tool_param_too_large_msg();
				}
				return true;
			}
			else {
				open_schedule_editor();
				return true;
			}
		} else if(comp == &bt_sell) {
			if(  cnv.is_bound()  ) {
				depot->call_depot_tool( 'v', cnv, NULL );
				icnv = min(icnv, depot->convoi_count()-2);
			}
			return true;
		}
		else if(  comp == &line_button  ) {
			if(  cnv.is_bound()  ) {
				cnv->get_owner()->simlinemgmt.show_lineinfo( cnv->get_owner(), cnv->get_line() );
				welt->set_dirty();
			}
			return true;
		}
		else if (comp == &bt_details) {
			create_win({ 20, 20 }, new convoi_detail_t(cnv), w_info, magic_convoi_detail + cnv.get_id());
			return true;
		}
		else if (comp == &bt_stock) {
			open_depot_stock_window(depot);
			return true;
		}
		else if(  comp == &bt_copy_convoi  )
		{
			if(  cnv.is_bound() && cnv->all_vehicles_are_buildable())
			{
				if (cnv->get_schedule() && (!cnv->get_schedule()->is_editing_finished()))
				{
					create_win(new news_img("Schedule is incomplete/not finished"), w_time_delete, magic_none);
				}
				else if(  !welt->use_timeline()  ||  welt->get_settings().get_allow_buying_obsolete_vehicles()  ||  depot->check_obsolete_inventory( cnv )  )
				{
					depot->call_depot_tool('c', cnv, NULL, cnv->get_livery_scheme_index());
					update_data();
				}
				else
				{
					create_win( new news_img("Can't buy obsolete vehicles!"), w_time_delete, magic_none );
				}
			}
			return true;
		}
		else if(  comp == &convoy_selector  ) {
			icnv = p.i - 1;
			convoy_assembler.set_vehicles(depot->get_convoi(icnv));
			convoy_assembler.update_convoi();
			update_data();
			return true;
		}
		else if(  comp == &line_selector  ) {
			int selection = p.i;
			if(  selection == 0  ) { // unique
				if(  selected_line.is_bound()  ) {
					selected_line = linehandle_t();
					apply_line();
				}
				// HACK mark line_selector temporarily un-focusable.
				// We call set_focus(NULL) later if we can.
				// Calling set_focus(NULL) now would have no effect due to logic in gui_container_t::infowin_event.
				line_selector.set_focusable( false );
				return true;
			}
			else if(  selection == 1  ) { // create new line
				if(  line_selector.is_dropped()  ) { // but not from next/prev buttons
					// promote existing individual schedule to line
					cbuffer_t buf;
					if(  cnv.is_bound()  &&  !selected_line.is_bound()  ) {
						schedule_t* schedule = cnv->get_schedule();
						if(  schedule  ) {
							schedule->sprintf_schedule( buf );
						}
					}
					line_selector.set_focusable( false );
					last_selected_line = linehandle_t();	// clear last selected line so we can get a new one ...
					if(  tool_param_fits_network( buf )  ) {
						depot->call_depot_tool('l', cnv, buf);
					}
					else {
						show_tool_param_too_large_msg();
					}

				}
				return true;
			}
			if(  last_selected_line.is_bound()  ) {
				if(  selection == 2  ) { // last selected line
					selected_line = last_selected_line;
					apply_line();
					convoy_assembler.check_livery_scheme_index(last_selected_line->get_livery_scheme_index());
					return true;
				}
			}

			// access the selected element to get selected line
			line_scrollitem_t *item = dynamic_cast<line_scrollitem_t*>(line_selector.get_element(selection));
			if(  item  ) {
				selected_line = item->get_line();
				depot->set_last_selected_line( selected_line );
				last_selected_line = selected_line;
				apply_line();
				convoy_assembler.check_livery_scheme_index(last_selected_line->get_livery_scheme_index());
				return true;
			}
			line_selector.set_focusable( false );
		}
		else if (comp == &filter_btn_all_pas) {
			line_type_flags ^= (1 << simline_t::all_pas);
			filter_btn_all_pas.pressed = line_type_flags & (1 << simline_t::all_pas);
			build_line_list();
			return true;
		}
		else if (comp == &filter_btn_all_mails) {
			line_type_flags ^= (1 << simline_t::all_mail);
			filter_btn_all_mails.pressed = line_type_flags & (1 << simline_t::all_mail);
			build_line_list();
			return true;
		}
		else if (comp == &filter_btn_all_freights) {
			line_type_flags ^= (1 << simline_t::all_freight);
			filter_btn_all_freights.pressed = line_type_flags & (1 << simline_t::all_freight);
			build_line_list();
			return true;
		}
		else if (comp == &name_input) {
			// send rename command if necessary
			rename_depot();
		}
		else {
			return false;
		}
	}
	return true;
}


bool depot_frame_t::infowin_event(const event_t *ev)
{
	// enable disable button actions
	if(  depot == NULL  ||  (ev->ev_class < INFOWIN  &&  welt->get_active_player() != depot->get_owner()) ) {
		return false;
	}

	const bool swallowed = gui_frame_t::infowin_event(ev);

	// HACK make line_selector focusable again
	// now we can release focus
	if(  !line_selector.is_focusable( ) ) {
		line_selector.set_focusable( true );
		set_focus(NULL);
	}

	if(IS_WINDOW_CHOOSE_NEXT(ev)) {

		bool dir = (ev->ev_code==NEXT_WINDOW);
		depot_t *next_dep = depot_t::find_depot( depot->get_pos(), depot->get_typ(), depot->get_owner(), dir == NEXT_WINDOW );
		if(next_dep == NULL) {
			if(dir == NEXT_WINDOW) {
				// check the next from start of map
				next_dep = depot_t::find_depot( koord3d(-1,-1,0), depot->get_typ(), depot->get_owner(), true );
			}
			else {
				// respective end of map
				next_dep = depot_t::find_depot( koord3d(8192,8192,127), depot->get_typ(), depot->get_owner(), false );
			}
		}

		if(next_dep  &&  next_dep!=this->depot) {
			//  Replace our depot_frame_t with a new at the same position.
			const scr_coord pos = win_get_pos(this);
			destroy_win( this );

			next_dep->show_info();
			win_set_pos(win_get_magic((ptrdiff_t)next_dep), pos);
			welt->get_viewport()->change_world_position(next_dep->get_pos());
		}
		else {
			// recenter on current depot
			welt->get_viewport()->change_world_position(depot->get_pos());
		}

		return true;
	} else if(ev->ev_class == INFOWIN && ev->ev_code == WIN_OPEN) {
		convoy_assembler.update_convoi();
	}
	if(0) {
		if(IS_LEFTCLICK(ev)  ) {
			if(  !convoy_selector.getroffen( ev->click_pos-scr_coord(0,D_TITLEBAR_HEIGHT) )  &&  convoy_selector.is_dropped()  ) {
				// close combo box; we must do it ourselves, since the box does not receive outside events ...
				convoy_selector.close_box();
			}
			if(  line_selector.is_dropped()  &&  !line_selector.getroffen( ev->click_pos-scr_coord(0,D_TITLEBAR_HEIGHT) )  ) {
				// close combo box; we must do it ourselves, since the box does not receive outside events ...
				line_selector.close_box();
				if(  line_selector.get_selection() < last_selected_line.is_bound()+3  &&  get_focus() == &line_selector  ) {
					set_focus( NULL );
				}
			}
			//if(  !vehicle_filter.is_hit(ev->click_pos.x, ev->click_pos.y-D_TITLEBAR_HEIGHT)  &&  vehicle_filter.is_dropped()  ) {
			//	// close combo box; we must do it ourselves, since the box does not receive outside events ...
			//	vehicle_filter.close_box();
			//}
		}
	}

	//if(  get_focus() == &vehicle_filter  &&  !vehicle_filter.is_dropped()  ) {
	//	set_focus( NULL );
	//}

	return swallowed;
}


void depot_frame_t::draw(scr_coord pos, scr_size size)
{
	const bool action_allowed = welt->get_active_player() == depot->get_owner();

	// enable disable button actions
	bt_copy_convoi.enable( action_allowed );
	bt_start.enable( action_allowed );
	bt_schedule.enable( action_allowed );
	bt_sell.enable( action_allowed );

	convoihandle_t cnv = depot->get_convoi(icnv);
	line_button.enable( action_allowed && cnv.is_bound() && cnv->get_line().is_bound() );
	bt_details.enable( action_allowed && cnv.is_bound() );
	if( cnv.is_bound() ) {
		bt_details.pressed = win_get_magic(magic_convoi_detail + cnv.get_id());
	}

	// number of convoys
	if (old_vehicle_count != depot->get_vehicle_list().get_count()) {
		const uint32 count = depot->get_vehicle_list().get_count();
		switch (count) {
			case 0: {
				lb_vehicle_count.buf().append(translator::translate("Keine Einzelfahrzeuge im Depot"));
				break;
			}
			case 1: {
				lb_vehicle_count.buf().append(translator::translate("1 Einzelfahrzeug im Depot"));
				break;
			}
			default: {
				lb_vehicle_count.buf().printf(translator::translate("%d Einzelfahrzeuge im Depot"), count);
				break;
			}
		}
		old_vehicle_count = count;
		lb_vehicle_count.update();
	}

	// check for data inconsistencies (can happen with withdraw-all and vehicle in depot)
	const vector_tpl<gui_image_list_t::image_data_t*>* convoi_pics = convoy_assembler.get_convoi_pics();
	if(  !cnv.is_bound()  &&  !convoi_pics->empty()  ) {
		icnv=0;
		convoy_assembler.update_convoi();
		cnv = depot->get_convoi(icnv);
	}

	gui_frame_t::draw(pos, size);
}

void depot_frame_t::apply_line()
{
	if(  icnv > -1  ) {
		convoihandle_t cnv = depot->get_convoi( icnv );
		// if no convoi is selected, do nothing
		if(  !cnv.is_bound()  ) {
			return;
		}

		if(  selected_line.is_bound()  ) {
			// set new route only, a valid route is selected:
			char id[16];
			sprintf( id, "%i", selected_line.get_id() );
			cnv->call_convoi_tool('l', id );
		}
		else {
			// sometimes the user might wish to remove convoy from line
			// => we clear the schedule completely
			schedule_t *dummy = cnv->create_schedule()->copy();
			dummy->entries.clear();

			cbuffer_t buf;
			dummy->sprintf_schedule(buf);
			if(  tool_param_fits_network( buf )  ) {
				cnv->call_convoi_tool('g', (const char*)buf );
			}
			else {
				show_tool_param_too_large_msg();
			}

			delete dummy;
		}
	}
}


void depot_frame_t::set_convoy()
{
	convoy_assembler.set_vehicles(depot->get_convoi(icnv));
	update_data();
}


void depot_frame_t::open_schedule_editor()
{
	convoihandle_t cnv = depot->get_convoi( icnv );

	if(  cnv.is_bound()  &&  cnv->get_vehicle_count() > 0  ) {
		if( selected_line.is_bound() && (event_get_last_control_shift() ^ tool_t::control_invert)==2 ) { // update line with CTRL-click
			create_win( new line_management_gui_t( selected_line, depot->get_owner() ), w_info, (ptrdiff_t)selected_line.get_rep() );
		}
		else { // edit individual schedule
			cnv->call_convoi_tool( 'f', NULL );
		}
	}
	else {
		create_win( new news_img("Please choose vehicles first\n"), w_time_delete, magic_none );
	}
}

bool depot_frame_t::check_way_electrified(bool init)
{
	const waytype_t wt = depot->get_wegtyp();
	const weg_t *w = welt->lookup(depot->get_pos())->get_weg(wt!=tram_wt ? wt : track_wt);
	const bool way_electrified = w ? w->is_electrified() : false;
	if(!init)
	{
		convoy_assembler.set_electrified( way_electrified );
	}
	img_bolt.set_visible(way_electrified);

	return way_electrified;
}


uint32 depot_frame_t::get_rdwr_id()
{
	return magic_depot;
}

void depot_frame_t::rdwr(loadsave_t *file)
{
	// depot position
	koord3d pos;
	if(  file->is_saving()  ) {
		pos = depot->get_pos();
	}
	pos.rdwr( file );
	// window size
	scr_size size = get_windowsize();
	size.rdwr( file );

	file->rdwr_byte(convoy_assembler.veh_action);
	file->rdwr_short(convoy_assembler.sort_by_action);
	//file->rdwr_long(convoy_assembler.selected_filter); // not working
	file->rdwr_bool(convoy_assembler.show_all);
	if (file->is_version_ex_atleast(15, 26)) {
		file->rdwr_bool(convoy_assembler.show_new);
		file->rdwr_bool(convoy_assembler.show_second_hand);
	}
	else if (file->is_loading()) {
		convoy_assembler.show_new = true;
		convoy_assembler.show_second_hand = true;
	}
	file->rdwr_bool(convoy_assembler.show_outdated_vehicles);
	file->rdwr_bool(convoy_assembler.show_obsolete_vehicles);
	file->rdwr_bool(convoy_assembler.sort_reverse);

	int current_tab_index = convoy_assembler.get_current_tab_index();
	file->rdwr_long(current_tab_index);

	if(  file->is_loading()  ) {
		depot_t *dep = welt->lookup(pos)->get_depot();
		if (dep) {
			init(dep);
		}
	}
	file->rdwr_long(icnv);
	simline_t::rdwr_linehandle_t(file, selected_line);

	if(  depot  &&  file->is_loading()  ) {
		reset_min_windowsize();
		set_windowsize(size);

		win_set_magic(this, (ptrdiff_t)depot);
		convoy_assembler.set_current_tab_index(current_tab_index);
	}

	if (depot == NULL) {
		destroy_win(this);
	}
}
