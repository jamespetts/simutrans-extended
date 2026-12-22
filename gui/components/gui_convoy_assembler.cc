/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <iostream>
#include <string>

#include "gui_convoy_assembler.h"
#include "gui_colorbox.h"

#include "../depot_frame.h"
#include "../replace_frame.h"
#include "../vehicle_detail.h"

#include "../../simskin.h"
#include "../../simworld.h"
#include "../../display/simgraph.h"
#include "../../simconvoi.h"
#include "../../convoy.h"
#include "../simwin.h"
#include "../messagebox.h"


#include "../../bauer/goods_manager.h"
#include "../../bauer/vehikelbauer.h"
#include "../../descriptor/intro_dates.h"
#include "../../dataobj/replace_data.h"
#include "../../dataobj/translator.h"
#include "../../dataobj/environment.h"
#include "../../dataobj/livery_scheme.h"
#include "../../utils/simstring.h"
#include "../../vehicle/vehicle.h"
#include "../../descriptor/building_desc.h"
#include "../../descriptor/vehicle_desc.h"
#include "../../player/simplay.h"

#include "../../utils/cbuffer_t.h"
#include "../../unicode.h"
#include "../../utils/for.h"

#include "../../dataobj/settings.h"



#define COL_LACK_OF_MONEY color_idx_to_rgb(COL_DARK_ORANGE)
#define COL_EXCEED_AXLE_LOAD_LIMIT color_idx_to_rgb(COL_GREY3)
#define COL_UPGRADE_RESTRICTION color_idx_to_rgb(COL_DARK_PURPLE)

// Single-mode fuel glyph used by the price table. Electric traction uses the
// same small electricity bolt as the depot header; the large table symbol is
// not loaded in every theme.
static const skin_desc_t *get_spec_fuel_symbol(const vehicle_desc_t *veh)
{
	if (veh == NULL  ||  veh->get_power() == 0) {
		return NULL;
	}
	if (veh->get_engine_type() == vehicle_desc_t::electric) {
		return skinverwaltung_t::electricity;
	}
	return get_engine_fuel_symbol((uint8)veh->get_engine_type());
}

// Adds one icon column cell holding the given image to a specification table.
// Rows without a symbol still get an empty cell so the following columns stay
// aligned.
static void add_vehicle_spec_symbol_image(gui_aligned_container_t *table, image_id image)
{
	if (image != IMG_EMPTY) {
		gui_image_t *const icon = table->new_component<gui_image_t>(image, 0, ALIGN_CENTER_V, true);
		scr_coord_val bx = 0, by = 0, bw = 0, bh = 0;
		scr_coord_val x = 0, y = 0, w = 0, h = 0;
		display_get_base_image_offset(image, &bx, &by, &bw, &bh);
		display_get_image_offset(image, &x, &y, &w, &h);
		// Reserve a common icon slot. Table-size symbols (for example the large
		// electric fuel symbol) report a zero base size; use their drawn size and
		// add vertical padding so the row is tall enough to show them.
		const scr_coord_val slot = 28;
		if (bw == 0  ||  bh == 0) {
			icon->set_padding(scr_size(slot / 2, h / 2));
		}
		else {
			icon->set_padding(scr_size(max((scr_coord_val)0, (slot - bw) / 2), 0));
		}
	}
	else {
		table->new_component<gui_empty_t>();
	}
}
static void add_vehicle_spec_symbol(gui_aligned_container_t *table, const skin_desc_t *desc)
{
	add_vehicle_spec_symbol_image(table, desc != NULL ? desc->get_image_id(0) : IMG_EMPTY);
}

// True when a second-hand listing's compulsory coupled set can be placed at the
// free end of the current convoy. `veh` is the existing first vehicle for an
// insert or the existing last vehicle for an append, or NULL when the convoy is
// empty. `group_front` and `group_rear` are the set's ends.
static bool second_hand_group_fits(const vehicle_desc_t *group_front, const vehicle_desc_t *group_rear, const vehicle_desc_t *veh, bool insert)
{
	if (veh == NULL) {
		// The front of the set becomes the front of the convoy.
		return group_front != NULL && group_front->can_follow(NULL);
	}
	if (insert) {
		return group_rear->can_lead(veh) && veh->can_follow(group_rear);
	}
	return group_rear->can_follow(veh) && veh->can_lead(group_rear);
}

// Fill the cost of the companions in a second-hand listing's compulsory coupled
// set. `delivery` is the selected listing's delivery cost. Leaves the outputs
// at zero when the set is incomplete or has no companions.
static void get_second_hand_coupled_cost(const second_hand_listing_t *listing, const koord3d &buying_depot, sint64 delivery, sint64 &coupled_cost, uint8 &coupled_count)
{
	coupled_cost = 0;
	coupled_count = 0;
	if (listing == NULL || listing->vehicle == NULL || world()->get_second_hand_market() == NULL) {
		return;
	}
	second_hand_market_t *const market = world()->get_second_hand_market();
	vector_tpl<second_hand_listing_t *> coupled;
	if (!market->get_coupled_listings(listing, coupled) || coupled.get_count() < 2) {
		return;
	}
	const sint64 activation = listing->vehicle->get_is_mothballed()
		? world()->calc_adjusted_monthly_figure(listing->vehicle->get_fixed_cost(world()))
		: 0;
	bool complete = false;
	const sint64 total = market->get_coupled_purchase_cost(listing, buying_depot, complete);
	if (complete) {
		coupled_cost = total - (listing->price + delivery + activation);
		coupled_count = (uint8)(coupled.get_count() - 1);
	}
}

bool gui_convoy_assembler_t::show_all = false;
bool gui_convoy_assembler_t::show_new = true;
bool gui_convoy_assembler_t::show_second_hand = true;
bool gui_convoy_assembler_t::show_outdated_vehicles = false;
bool gui_convoy_assembler_t::show_obsolete_vehicles = false;

int gui_convoy_assembler_t::selected_filter = VEHICLE_FILTER_RELEVANT;
char gui_convoy_assembler_t::name_filter_value[64] = "";

sint16 gui_convoy_assembler_t::sort_by_action=0;
bool gui_convoy_assembler_t::sort_reverse = false;


gui_vehicle_spec_t::gui_vehicle_spec_t(const vehicle_desc_t* desc)
{
	veh_type = desc;
	bt_main_view.init(button_t::roundbox_left_state, "basic_spec");
	bt_main_view.add_listener(this);
	bt_secondary_view.init(button_t::roundbox_right_state, "secondary_spec");
	bt_secondary_view.add_listener(this);

	update(0,0);
}



void gui_vehicle_spec_t::apply_margins()
{
	if (compact_width) {
		set_margin(scr_size(0, 0), scr_size(0, D_MARGIN_BOTTOM));
	}
	else {
		set_margin(scr_size(D_MARGIN_LEFT, 0), scr_size(D_MARGIN_RIGHT + D_H_SPACE, D_MARGIN_BOTTOM));
	}
}

void gui_vehicle_spec_t::update(uint8 action, sint64 resale_value, uint16 current_livery, uint8 availability_override)
{
	remove_all();
	set_table_layout(1,0);
	apply_margins();
	set_spacing(scr_size(D_H_SPACE, 1));
	if (veh_type != NULL) {
		const bool simplified_maintenance = world()->get_settings().get_simplified_maintenance();
		const char *const simplified_tooltip = translator::translate("Disabled in simplified maintenance mode.");
		const bool multi_mode = veh_type->get_traction_mode_count() > 1;
		vehicle_as_potential_convoy_t convoy(*veh_type);

		// Name and traction type
		add_table(2,1);
		{
			new_component<gui_label_t>(translator::translate(veh_type->get_name(), world()->get_settings().get_name_language_id()));
			if (veh_type->get_power() > 0) {
				gui_label_buf_t *lb = new_component<gui_label_buf_t>(SYSCOL_TRACTION_TYPE);
				lb->buf().append("(");
				for (uint8 mode = 0; mode < veh_type->get_traction_mode_count(); mode++) {
					if (mode > 0) {
						lb->buf().append(" / ");
					}
					lb->buf().append(translator::translate(vehicle_builder_t::engine_type_names[(uint8)veh_type->get_engine_type(mode) + 1]));
				}
				lb->buf().append(")");
				lb->update();
			}
		}
		end_table();

		// State plainly whether the specification describes a new vehicle or a
		// second-hand listing. A vehicle already in a Consist is neither.
		if (stock_vehicle) {
			new_component<gui_label_t>("Already owned stock", SYSCOL_TEXT);
		}
		else if (second_hand_listing != NULL) {
			new_component<gui_label_t>("Second-hand vehicle", SYSCOL_OUT_OF_PRODUCTION);
		}
		else if (vehicle == NULL && (action == gui_convoy_assembler_t::va_append || action == gui_convoy_assembler_t::va_insert)) {
			new_component<gui_label_t>("New vehicle", SYSCOL_TEXT);
		}

		if (second_hand_listing != NULL) {
			player_t *const seller = world()->get_player(second_hand_listing->seller_nr);
			add_table(4,1)->set_spacing(scr_size(D_H_SPACE, 1));
			{
				gui_label_buf_t *seller_label = new_component<gui_label_buf_t>(SYSCOL_OUT_OF_PRODUCTION);
				seller_label->buf().printf("%s:", translator::translate("Seller"));
				seller_label->update();
				gui_label_t *seller_name = new_component<gui_label_t>(seller != NULL ? seller->get_name() : "unknown");
				if (seller != NULL) {
					seller_name->set_color(color_idx_to_rgb(seller->get_player_color1() + env_t::gui_player_color_dark));
				}
				else {
					seller_name->set_color(SYSCOL_OUT_OF_PRODUCTION);
				}
				gui_label_buf_t *listed_label = new_component<gui_label_buf_t>(SYSCOL_OUT_OF_PRODUCTION);
				listed_label->buf().printf("%s:", translator::translate("Listed"));
				listed_label->update();
				gui_label_buf_t *listed = new_component<gui_label_buf_t>(SYSCOL_OUT_OF_PRODUCTION);
				listed->buf().append(translator::get_year_month(second_hand_listing->start_month));
				listed->update();
			}
			end_table();

			uint32 available = 0;
			if (world()->get_second_hand_market() != NULL) {
				for (second_hand_listing_t *const other : world()->get_second_hand_market()->get_listings()) {
					if (other->vehicle != NULL && other->vehicle->get_desc() == veh_type
						&& other->seller_nr != world()->get_active_player_nr()) {
						available++;
					}
				}
			}
			gui_label_buf_t *availability = new_component<gui_label_buf_t>(SYSCOL_TEXT_WEAK);
			availability->buf().printf("%s: %u", translator::translate("Available"), available);
			availability->set_tooltip(translator::translate("Vehicles of this type offered for sale by other companies."));
			availability->update();
		}

		new_component<gui_margin_t>(0, D_V_SPACE);



		if( is_secondary_view ) {
			// secondary display, livery, upgrade, author
			build_secondary_view( current_livery );
		}
		else {
			// Three columns: technical data, prices, and operational data.
			const auto build_right_column = [&]() {
					// right: operational data
					gui_aligned_container_t *right_table = add_table(1,0);
					right_table->set_spacing(scr_size(D_H_SPACE,1));
					right_table->set_alignment(ALIGN_TOP | ALIGN_LEFT);
					right_table->set_shrink_to_min(true);
					// Same frame and inner margin as the technical-data and
					// price columns, so all three columns are boxed alike.
					right_table->set_table_frame(true, true);
					right_table->set_margin(scr_size(compact_width ? 1 : 2, 1), scr_size(compact_width ? 1 : 2, 1));
					{
						gui_table_cell_buf_t *td = NULL;
						gui_aligned_container_t *intro_table = add_table(3,0);
						intro_table->set_spacing(scr_size(D_H_SPACE,1));
						intro_table->set_alignment(ALIGN_TOP | ALIGN_LEFT);
						{
							// Vehicle intro and retire information. The rows use the
							// same three columns as the tables below: a 28-pixel
							// symbol slot, a heading cell and a value cell.
							new_component<gui_margin_t>(28, D_LABEL_HEIGHT);
							new_component<gui_table_header_t>("Intro. date:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
							td = new_component<gui_table_cell_buf_t>();
							td->buf().printf("%s", translator::get_short_date(veh_type->get_intro_year_month()/12, veh_type->get_intro_year_month()%12));
							td->update();

							if (veh_type->get_retire_year_month() != DEFAULT_RETIRE_DATE * 12 &&
								(((!world()->get_settings().get_show_future_vehicle_info() && veh_type->will_end_prodection_soon(world()->get_timeline_year_month()))
									|| world()->get_settings().get_show_future_vehicle_info()
									|| veh_type->is_retired(world()->get_timeline_year_month()))))
							{
								new_component<gui_margin_t>(28, D_LABEL_HEIGHT);
								new_component<gui_table_header_t>("Retire. date:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								td = new_component<gui_table_cell_buf_t>();
								td->buf().printf("%s", translator::get_short_date(veh_type->get_retire_year_month()/12, veh_type->get_retire_year_month()%12));
								td->update();
							}
							else {
								// Reserve the retire row's cells, so the value
								// column of the intro row keeps the same position
								// for every vehicle.
								new_component<gui_margin_t>(28, D_LABEL_HEIGHT);
								new_component<gui_margin_t>(proportional_string_width(translator::translate("Retire. date:")) + 6, D_LABEL_HEIGHT);
								new_component<gui_empty_t>();
							}
						}
						end_table();

						new_component<gui_border_t>();



						// Availability, showing the current value against the four colour bands.
						const uint8 current_availability = availability_override <= 100 ? availability_override : veh_type->get_starting_availability();
						gui_aligned_container_t *availability_table = add_table(5,1);
						availability_table->set_spacing(scr_size(D_H_SPACE,1));
						availability_table->set_alignment(ALIGN_TOP | ALIGN_LEFT);
						availability_table->set_shrink_to_min(true);
						{
							add_vehicle_spec_symbol(availability_table, skinverwaltung_t::vehicle_availability);
							gui_table_header_t *availability_header = new_component<gui_table_header_t>("availability", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
							if (simplified_maintenance) {
								availability_header->set_color(SYSCOL_TEXT_INACTIVE);
								availability_header->set_tooltip(simplified_tooltip);
								gui_label_t *disabled = new_component_span<gui_label_t>(compact_width ? "-" : "Disabled", SYSCOL_TEXT_INACTIVE, gui_label_t::left, 1);
								disabled->set_tooltip(simplified_tooltip);
							}
							else {
								gui_availability_bar_t *bar = new_component<gui_availability_bar_t>();
								bar->set_size(scr_size(D_BUTTON_WIDTH - D_H_SPACE, max(4, LINEASCENT/2+2)));
								bar->set_availability(current_availability);
								td = new_component<gui_table_cell_buf_t>();
								td->set_align(gui_label_t::right);
								td->set_fixed_width(proportional_string_width("100%") + D_H_SPACE);
								td->buf().printf("%3u%%", current_availability);
								td->update();
								new_component<gui_margin_t>(D_H_SPACE, 0);
							}
						}
						end_table();

						// Overhaul, maintenance and replenishment intervals.
						const bool is_aircraft = (veh_type->get_waytype() == air_wt);
						const bool has_overhaul_limits = veh_type->get_max_distance_between_overhauls() > 0
							|| veh_type->get_max_months_between_overhauls() > 0
							|| (is_aircraft && veh_type->get_max_takeoffs() > 0);
						gui_aligned_container_t *interval_table = add_table(3,0);
						interval_table->set_spacing(scr_size(compact_width ? 2 : D_H_SPACE,1));
						interval_table->set_alignment(ALIGN_TOP | ALIGN_LEFT);
						interval_table->set_shrink_to_min(true);
						const auto add_interval_symbol = [&](const skin_desc_t *symbol) {
							add_vehicle_spec_symbol(interval_table, symbol);
						};
						{
							const auto add_overhaul_interval_row = [&](const char *header_text, const char *value_text) {
								add_interval_symbol(skinverwaltung_t::vehicle_overhaul);
								gui_table_header_t *header = new_component<gui_table_header_t>(header_text, SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								if (compact_width) {
									header->set_fixed_width(150);
								}
								td = new_component<gui_table_cell_buf_t>();
								if (compact_width) {
									td->set_fixed_width(70);
								}
								td->buf().append(value_text);
								if (simplified_maintenance) {
									header->set_color(SYSCOL_TEXT_INACTIVE);
									header->set_tooltip(simplified_tooltip);
									td->set_color(SYSCOL_TEXT_INACTIVE);
									td->set_tooltip(simplified_tooltip);
								}
								td->update();
							};
							char interval_value[64];
							if (veh_type->get_max_distance_between_overhauls() > 0) {
								char grouped_km[32];
								number_to_string(grouped_km, veh_type->get_max_distance_between_overhauls(), 0);
								snprintf(interval_value, sizeof(interval_value), "%s km", grouped_km);
								add_overhaul_interval_row(compact_width ? "Overhaul" : "Overhaul interval (distance)", interval_value);
							}
							if (veh_type->get_max_months_between_overhauls() > 0) {
								const uint16 months = veh_type->get_max_months_between_overhauls();
								snprintf(interval_value, sizeof(interval_value), translator::translate(months < 2 ? "%i month" : "%i months"), (int)months);
								add_overhaul_interval_row(compact_width ? "Overhaul" : "Overhaul interval (time)", interval_value);
							}
							if (is_aircraft && veh_type->get_max_takeoffs() > 0) {
								const uint32 flight_cycles = veh_type->get_max_takeoffs();
								snprintf(interval_value, sizeof(interval_value), translator::translate(flight_cycles < 2 ? "%u flight cycle" : "%u flight cycles"), flight_cycles);
								add_overhaul_interval_row(compact_width ? "Overhaul" : "Overhaul interval (flight cycles)", interval_value);
							}

							const sint64 overhaul_cost = vehicle != NULL ? vehicle->get_overhaul_cost() : veh_type->get_initial_overhaul_cost();
							if (has_overhaul_limits && overhaul_cost > 0) {
								add_interval_symbol(skinverwaltung_t::vehicle_overhaul);
								gui_table_header_t *overhaul_cost_header = new_component<gui_table_header_t>("Overhaul cost", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								if (compact_width) {
									overhaul_cost_header->set_fixed_width(150);
								}
								td = new_component<gui_table_cell_buf_t>();
								td->buf().append_money((double)overhaul_cost / 100.0);
								if (simplified_maintenance) {
									overhaul_cost_header->set_color(SYSCOL_TEXT_INACTIVE);
									overhaul_cost_header->set_tooltip(simplified_tooltip);
									td->set_color(SYSCOL_TEXT_INACTIVE);
									td->set_tooltip(simplified_tooltip);
								}
								td->update();
							}

							if (veh_type->get_maintenance_interval_km() > 0) {
								add_interval_symbol(skinverwaltung_t::vehicle_maintenance);
								gui_table_header_t *header = new_component<gui_table_header_t>("maintenance_interval", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								td = new_component<gui_table_cell_buf_t>();
								char grouped_km[32];
								number_to_string(grouped_km, veh_type->get_maintenance_interval_km(), 0);
								td->buf().printf("%s km", grouped_km);
								if (simplified_maintenance) {
									header->set_color(SYSCOL_TEXT_INACTIVE);
									header->set_tooltip(simplified_tooltip);
									td->set_color(SYSCOL_TEXT_INACTIVE);
									td->set_tooltip(simplified_tooltip);
								}
								td->update();
							}

							if (veh_type->get_range() > 0) {
								add_interval_symbol(skinverwaltung_t::vehicle_replenishment);
								gui_table_header_t *replenishment_header = new_component<gui_table_header_t>(compact_width ? "Replenish:" : "replenishment_seconds", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								td = new_component<gui_table_cell_buf_t>();
								char time_as_clock[32];
								world()->sprintf_time_secs(time_as_clock, sizeof(time_as_clock), veh_type->get_replenishment_seconds());
								td->buf().printf("%s", time_as_clock);
								if (simplified_maintenance) {
									replenishment_header->set_color(SYSCOL_TEXT_INACTIVE);
									replenishment_header->set_tooltip(simplified_tooltip);
									td->set_color(SYSCOL_TEXT_INACTIVE);
									td->set_tooltip(simplified_tooltip);
								}
								td->update();
							}

							if (veh_type->get_minimum_availability() < veh_type->get_starting_availability()) {
								add_interval_symbol(skinverwaltung_t::vehicle_availability);
								gui_table_header_t *header = new_component<gui_table_header_t>(compact_width ? "Min. avail.:" : "Minimum availability:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								td = new_component<gui_table_cell_buf_t>();
								td->buf().printf("%u %%", veh_type->get_minimum_availability());
								if (simplified_maintenance) {
									header->set_color(SYSCOL_TEXT_INACTIVE);
									header->set_tooltip(simplified_tooltip);
									td->set_color(SYSCOL_TEXT_INACTIVE);
									td->set_tooltip(simplified_tooltip);
								}
								td->update();
							}
						}
						end_table();

						// Condition of an existing vehicle. A purchase-list vehicle has
						// no instance yet and keeps the descriptor-level values above.
						if (vehicle != NULL) {
							gui_aligned_container_t *condition_table = add_table(3,0);
							condition_table->set_spacing(scr_size(compact_width ? 2 : D_H_SPACE,1));
							condition_table->set_alignment(ALIGN_TOP | ALIGN_LEFT);
							condition_table->set_shrink_to_min(true);
							const auto add_condition_symbol = [&](const skin_desc_t *symbol) {
								add_vehicle_spec_symbol(condition_table, symbol);
							};
							{
								const auto disable_maintenance_row = [&](gui_table_header_t *header, gui_table_cell_buf_t *value) {
									if (simplified_maintenance) {
										header->set_color(SYSCOL_TEXT_INACTIVE);
										header->set_tooltip(simplified_tooltip);
										value->set_color(SYSCOL_TEXT_INACTIVE);
										value->set_tooltip(simplified_tooltip);
									}
								};
								const char *const next_overhaul_tooltip = translator::translate("The current count against the limit at which the next overhaul becomes due. The vehicle is due when any one of its overhaul limits is exceeded.");

								// Date manufactured and odometer.
								add_condition_symbol(skinverwaltung_t::vehicle_overhaul);
								gui_table_header_t *date_header = new_component<gui_table_header_t>(compact_width ? "Manufactured:" : "Date manufactured:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								if (compact_width) {
									date_header->set_fixed_width(150);
								}
								td = new_component<gui_table_cell_buf_t>();
								if (compact_width) {
									td->set_fixed_width(70);
								}
								if (compact_width) {
									const uint16 purchase_month = vehicle->get_purchase_time();
									td->buf().printf("%s %04u", translator::get_short_month_name(purchase_month % 12), purchase_month / 12);
								}
								else {
									td->buf().append(translator::get_year_month(vehicle->get_purchase_time()));
								}
								td->update();

								add_condition_symbol(skinverwaltung_t::vehicle_maintenance);
								new_component<gui_table_header_t>("Odometer:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								td = new_component<gui_table_cell_buf_t>();
								char odometer[32];
								number_to_string(odometer, vehicle->get_km_since_new(), 0);
								td->buf().printf("%s km", odometer);
								td->update();

								// Current wear-adjusted running cost.
								add_condition_symbol(skinverwaltung_t::vehicle_maintenance);
								new_component<gui_table_header_t>(compact_width ? "Running cost:" : "Current running cost:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								td = new_component<gui_table_cell_buf_t>();
								td->buf().append_money((double)vehicle->get_running_cost(world()) / 100.0, "/km");
								td->update();

								// Last overhaul date and count.
								add_condition_symbol(skinverwaltung_t::vehicle_overhaul);
								gui_table_header_t *header = new_component<gui_table_header_t>(compact_width ? "Overhauled:" : "Last overhauled:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								td = new_component<gui_table_cell_buf_t>();
								if (!has_overhaul_limits) {
									td->buf().append(translator::translate("no overhauls required"));
									td->set_color(SYSCOL_TEXT_WEAK);
								}
								else if (vehicle->get_overhaul_count() > 0) {
									td->buf().printf("%s (%u)", translator::get_year_month(vehicle->get_overhaul_time()), vehicle->get_overhaul_count());
								}
								else {
									td->buf().append(translator::translate("never"));
								}
								disable_maintenance_row(header, td);
								td->update();

								// Distance, months and flight cycles since the last overhaul,
								// each against its own limit.
								if (veh_type->get_max_distance_between_overhauls() > 0) {
									add_condition_symbol(skinverwaltung_t::vehicle_overhaul);
									header = new_component<gui_table_header_t>(compact_width ? "Next overhaul" : "Next overhaul (distance)", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
									header->set_tooltip(next_overhaul_tooltip);
									td = new_component<gui_table_cell_buf_t>();
									char used_km[32];
									char limit_km[32];
									number_to_string(used_km, vehicle->get_km_since_last_overhaul(), 0);
									number_to_string(limit_km, veh_type->get_max_distance_between_overhauls(), 0);
									td->buf().printf("%s / %s km", used_km, limit_km);
									disable_maintenance_row(header, td);
									td->update();
								}
								if (veh_type->get_max_months_between_overhauls() > 0) {
									add_condition_symbol(skinverwaltung_t::vehicle_overhaul);
									header = new_component<gui_table_header_t>(compact_width ? "Next overhaul" : "Next overhaul (time)", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
									header->set_tooltip(next_overhaul_tooltip);
									td = new_component<gui_table_cell_buf_t>();
									td->buf().printf("%u / %u months", vehicle->get_months_since_last_overhaul(), (uint32)veh_type->get_max_months_between_overhauls());
									disable_maintenance_row(header, td);
									td->update();
								}
								if (is_aircraft && veh_type->get_max_takeoffs() > 0) {
									add_condition_symbol(skinverwaltung_t::vehicle_overhaul);
									header = new_component<gui_table_header_t>(compact_width ? "Next overhaul" : "Next overhaul (flight cycles)", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
									header->set_tooltip(next_overhaul_tooltip);
									td = new_component<gui_table_cell_buf_t>();
									td->buf().printf(translator::translate("%u / %u flight cycles"), vehicle->get_takeoffs_since_last_overhaul(), veh_type->get_max_takeoffs());
									disable_maintenance_row(header, td);
									td->update();
								}

								// Distance since routine maintenance.
								add_condition_symbol(skinverwaltung_t::vehicle_maintenance);
								header = new_component<gui_table_header_t>(compact_width ? "Since maint." : "since_last_maintenance", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								td = new_component<gui_table_cell_buf_t>();
								td->buf().printf("%u km", vehicle->get_km_since_last_maintenance());
								disable_maintenance_row(header, td);
								td->update();

								if (veh_type->get_range() > 0) {
									const uint32 range = veh_type->get_range();
									const uint32 remaining = vehicle->get_remaining_range();
									// Distance since replenishment.
									add_condition_symbol(skinverwaltung_t::vehicle_replenishment);
									new_component<gui_table_header_t>(compact_width ? "Since replen." : "since_last_replenishment", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
									td = new_component<gui_table_cell_buf_t>();
									td->buf().printf("%u km", range > remaining ? range - remaining : 0u);
									td->update();

									// Remaining range from the replenishment counters.
									add_condition_symbol(skinverwaltung_t::vehicle_range);
									new_component<gui_table_header_t>(compact_width ? "Range" : "Remaining range", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
									td = new_component<gui_table_cell_buf_t>();
									td->buf().printf("%u km", remaining);
									td->update();
								}

								// Whether the vehicle is due for an overhaul now.
								const bool overhaul_due = vehicle->is_overhaul_due();
								add_condition_symbol(skinverwaltung_t::vehicle_overhaul);
								header = new_component<gui_table_header_t>("Overhaul due", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								td = new_component<gui_table_cell_buf_t>();
								td->buf().append(translator::translate(overhaul_due ? "YES" : "no"));
								td->set_color(overhaul_due ? COL_DANGER : SYSCOL_TEXT_WEAK);
								disable_maintenance_row(header, td);
								td->update();

								if (vehicle->get_is_mothballed()) {
									add_condition_symbol(NULL);
									new_component<gui_table_header_t>("Mothballed", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
									td = new_component<gui_table_cell_buf_t>();
									td->buf().append(translator::translate("YES"));
									td->set_color(SYSCOL_TEXT_WEAK);
									td->update();
								}
							}
							end_table();
						}

						gui_aligned_container_t *constraint_table = add_table(3,0);
						constraint_table->set_spacing(scr_size(D_H_SPACE, 1));
						constraint_table->set_alignment(ALIGN_TOP | ALIGN_LEFT);
						constraint_table->set_shrink_to_min(true);
						{
							const auto add_constraint_symbol = [&](const skin_desc_t *symbol) {
								add_vehicle_spec_symbol(constraint_table, symbol);
							};
							const auto add_constraint_symbol_image = [&](image_id image) {
								add_vehicle_spec_symbol_image(constraint_table, image);
							};
							const auto add_constraint_item_row = [&](const skin_desc_t *glyph, const char *text) {
								add_constraint_symbol(glyph);
								gui_table_cell_buf_t *cell = constraint_table->new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, 2);
								cell->set_padding(scr_size(22, 2));
								cell->buf().append(text);
								cell->update();
							};
							const way_constraints_t &way_constraints = veh_type->get_way_constraints();
							bool any_permissive = false;
							for (uint8 i = 0; i < way_constraints.get_count(); i++) {
								if (way_constraints.get_permissive(i)) {
									any_permissive = true;
								}
							}
							if (any_permissive || veh_type->get_is_tall()) {
								add_constraint_symbol_image(skinverwaltung_t::alerts ? skinverwaltung_t::alerts->get_image_id(4) : IMG_EMPTY);
								constraint_table->new_component_span<gui_table_header_t>("MUST USE:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
								for (uint8 i = 0; i < way_constraints.get_count(); i++) {
									if (!way_constraints.get_permissive(i)) {
										continue;
									}
									char key[48];
									karte_t::get_way_constraint_name_key(veh_type->get_waytype(), false, i, key, sizeof(key));
									add_constraint_item_row(get_way_constraint_symbol(veh_type->get_waytype(), false, i), translator::translate(key));
								}
								if (veh_type->get_is_tall()) {
									add_constraint_symbol_image(skinverwaltung_t::alerts ? skinverwaltung_t::alerts->get_image_id(2) : IMG_EMPTY);
									gui_table_cell_buf_t *cell = constraint_table->new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, 2);
									cell->set_padding(scr_size(22, 2));
									cell->buf().append(translator::translate("high_clearance_under_bridges_(no_low_bridges)"));
									cell->update();
								}
							}
							bool any_prohibitive = false;
							for (uint8 i = 0; i < way_constraints.get_count(); i++) {
								if (way_constraints.get_prohibitive(i)) {
									any_prohibitive = true;
								}
							}
							if (any_prohibitive) {
								add_constraint_symbol_image(skinverwaltung_t::alerts ? skinverwaltung_t::alerts->get_image_id(0) : IMG_EMPTY);
								constraint_table->new_component_span<gui_table_header_t>("MAY USE:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
								for (uint8 i = 0; i < way_constraints.get_count(); i++) {
									if (!way_constraints.get_prohibitive(i)) {
										continue;
									}
									char key[48];
									karte_t::get_way_constraint_name_key(veh_type->get_waytype(), true, i, key, sizeof(key));
									add_constraint_item_row(get_way_constraint_symbol(veh_type->get_waytype(), true, i), translator::translate(key));
								}
							}
							bool any_mode_constraints = false;
							for (uint8 mode = 0; mode < veh_type->get_traction_mode_count(); mode++) {
								if (!veh_type->has_mode_way_constraints(mode)) {
									continue;
								}
								const way_constraints_t &mode_constraints_mask = veh_type->get_mode_way_constraints(mode);
								for (uint8 bit = 0; bit < mode_constraints_mask.get_count(); bit++) {
									if (mode_constraints_mask.get_permissive(bit) || mode_constraints_mask.get_prohibitive(bit)) {
										any_mode_constraints = true;
									}
								}
							}
							if (any_mode_constraints) {
								add_constraint_symbol_image(skinverwaltung_t::alerts ? skinverwaltung_t::alerts->get_image_id(4) : IMG_EMPTY);
								constraint_table->new_component_span<gui_table_header_t>("Mode constraints:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
								for (uint8 mode = 0; mode < veh_type->get_traction_mode_count(); mode++) {
									if (!veh_type->has_mode_way_constraints(mode)) {
										continue;
									}
									const way_constraints_t &mode_constraints_mask = veh_type->get_mode_way_constraints(mode);
									for (uint8 bit = 0; bit < mode_constraints_mask.get_count(); bit++) {
										if (!mode_constraints_mask.get_permissive(bit) && !mode_constraints_mask.get_prohibitive(bit)) {
											continue;
										}
										const bool prohibitive = !mode_constraints_mask.get_permissive(bit);
										char key[48];
										karte_t::get_way_constraint_name_key(veh_type->get_waytype(), prohibitive, bit, key, sizeof(key));
										cbuffer_t mode_name;
										mode_name.append(translator::translate(vehicle_builder_t::engine_type_names[(uint8)veh_type->get_engine_type(mode) + 1]));
										mode_name.append(": ");
										mode_name.append(translator::translate(key));
										add_constraint_item_row(get_way_constraint_symbol(veh_type->get_waytype(), prohibitive, bit), mode_name.get_str());
									}
								}
							}
						}
						end_table();

						if (veh_type->get_tilting())
						{
							gui_label_buf_t *lb = new_component<gui_label_buf_t>();
							lb->buf().printf("%s: %s", translator::translate("equipped_with"), translator::translate("tilting_vehicle_equipment"));
							lb->update();
							new_component<gui_margin_t>(1, D_V_SPACE << 1);
						}

						// Keep a small minimum width, but let the three columns share
						// the window rather than forcing it wider than the rest of
						// the depot interface.
						new_component<gui_margin_t>(D_BUTTON_WIDTH, 1);
					}
					end_table();
			};
			gui_aligned_container_t *spec_columns = add_table(compact_width ? 3 : 5, 0);
			spec_columns->set_alignment(ALIGN_TOP);
			spec_columns->set_spacing(scr_size(compact_width ? 2 : D_H_SPACE, 1));
			const scr_coord_val table_margin = compact_width ? 1 : 2;
			{
				// left: technical data
				gui_aligned_container_t *tbl = add_table(2,0);
				tbl->set_spacing(scr_size(1,1));
				tbl->set_table_frame(true, true);
				tbl->set_margin(scr_size(table_margin,1), scr_size(table_margin,1));
				tbl->set_shrink_to_min(true);
				{
					gui_table_cell_buf_t *td = NULL;
					const auto add_physics_header = [&](const char *text, const skin_desc_t *symbol) -> gui_table_header_t * {
						gui_table_header_t *header;
						if (symbol != NULL && symbol->get_image_id(0) != IMG_EMPTY) {
							header = new_component<gui_table_header_with_symbol_t>(text, symbol->get_image_id(0), SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
						}
						else {
							header = new_component<gui_table_header_t>(text, SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
						}
						header->set_padding(scr_size(22, 2));
						return header;
					};
					if (!multi_mode) {
						add_physics_header("Max. speed:", skinverwaltung_t::tooltip_speed);
						gui_table_cell_buf_t *speed_td = new_component<gui_table_cell_buf_t>();
						speed_td->buf().printf("%3d %s", veh_type->get_topspeed(), "km/h");
						speed_td->update();
					}
					add_physics_header("Weight:", skinverwaltung_t::tooltip_weight);
					td = new_component<gui_table_cell_buf_t>();
					td->buf().printf("%4.1ft", veh_type->get_weight() / 1000.0);
					td->update();
					if (veh_type->get_waytype() != water_wt) {
						add_physics_header("Axle load:", skinverwaltung_t::tooltip_weight);
						td = new_component<gui_table_cell_buf_t>();
						td->buf().printf("%it", veh_type->get_axle_load());
						td->update();
						add_physics_header("Way wear factor", skinverwaltung_t::tooltip_durability);
						td = new_component<gui_table_cell_buf_t>();
						td->buf().append(veh_type->get_way_wear_factor() / 10000.0, 4);
						td->update();
						add_physics_header("Max. brake force:", skinverwaltung_t::tooltip_distance);
						td = new_component<gui_table_cell_buf_t>();
						td->set_color(veh_type->get_brake_force() > 0 ? SYSCOL_TEXT : SYSCOL_TEXT_WEAK);
						td->buf().printf("%4.1fkN", convoy.get_braking_force().to_double() / 1000.0);
						td->update();
						add_physics_header("Rolling resistance:", skinverwaltung_t::tooltip_speed);
						td = new_component<gui_table_cell_buf_t>();
						td->buf().printf("%4.3fkN", veh_type->get_rolling_resistance().to_double() * (double)veh_type->get_weight() / 1000.0);
						td->update();
					}
					if (!multi_mode) {
						add_physics_header("Range", skinverwaltung_t::vehicle_range);
						if (veh_type->get_range() == 0) {
							new_component<gui_table_cell_t>("unlimited");
						}
						else {
							gui_table_cell_buf_t *range_td = new_component<gui_table_cell_buf_t>();
							range_td->buf().printf("%i km", veh_type->get_range());
							range_td->update();
						}
					}
					if (veh_type->get_waytype() == air_wt) {
						add_physics_header("Minimum runway length", skinverwaltung_t::tooltip_length);
						td = new_component<gui_table_cell_buf_t>();
						td->buf().printf("%i m", veh_type->get_minimum_runway_length());
						td->update();
					}
					// Engine information:
					if (!multi_mode) {
						if (veh_type->get_power() > 0) {
							add_physics_header("Power:", skinverwaltung_t::vehicle_fuel_electric);
							td = new_component<gui_table_cell_buf_t>();
							td->buf().printf("%4d kW / %d kN", veh_type->get_power(), veh_type->get_tractive_effort());
							td->update();
							if (veh_type->get_gear() != 64) {
								add_physics_header("Gear:", NULL);
								td = new_component<gui_table_cell_buf_t>();
								td->buf().printf("%0.2f : 1", veh_type->get_gear() / 64.0);
								td->update();
							}
						}
						else {
							gui_table_cell_buf_t *unpowered = new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, 2);
							unpowered->buf().append(translator::translate("unpowered"));
							unpowered->update();
						}
						add_physics_header("Regenerative braking", skinverwaltung_t::vehicle_fuel);
						td = new_component<gui_table_cell_buf_t>();
						if (veh_type->get_regen_braking_percent() > 0) {
							td->buf().printf("%u %%", veh_type->get_regen_braking_percent());
						}
						else {
							td->buf().append("-");
							td->set_color(SYSCOL_TEXT_WEAK);
						}
						td->update();
					}
					if (veh_type->get_power() > 0) {
						const sint32 friction = convoy.get_current_friction();
						const sint32 max_weight = convoy.calc_max_starting_weight(0);
						const sint32 min_speed = convoy.calc_max_speed(weight_summary_t(max_weight, friction));
						sint32 min_weight = convoy.calc_max_weight(0);
						sint32 max_speed = convoy.get_vehicle_summary().max_speed;
						if (min_weight < convoy.get_vehicle_summary().weight) {
							min_weight = convoy.get_vehicle_summary().weight;
							max_speed = convoy.calc_max_speed(weight_summary_t(min_weight, friction));
						}
						add_physics_header("Pulls:", skinverwaltung_t::tooltip_weight);
						new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
						const auto add_pull_row = [&](sint32 speed, sint32 weight) {
							gui_table_cell_buf_t *label = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
							label->set_padding(scr_size(22, 2));
							char label_text[64];
							snprintf(label_text, sizeof(label_text), translator::translate("At %d km/h:"), (sint32)speed);
							label->buf().append(label_text);
							label->update();
							gui_table_cell_buf_t *value = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
							char value_text[64];
							snprintf(value_text, sizeof(value_text), "%g t", (double)weight / 1000.0);
							value->buf().append(value_text);
							value->update();
						};
						if (min_speed == max_speed) {
							add_pull_row(max_speed, min_weight);
						}
						else {
							add_pull_row(max_speed, min_weight);
							add_pull_row(min_speed, max_weight);
						}
					}

					// Keep a small minimum width, but let the three columns share
					// the window rather than forcing it wider than the rest of
					// the depot interface. A compact host omits this margin so
					// that the same three columns fit in a narrower pane.
					if (!compact_width) {
						new_component_span<gui_margin_t>(D_BUTTON_WIDTH, 1, 2);
					}
				}
				end_table();
				if (!compact_width) {
					new_component<gui_fill_t>();
				}

				// middle: prices
				gui_aligned_container_t *price_table = add_table(4,0);
				price_table->set_spacing(scr_size(1,1));
				price_table->set_table_frame(true, true);
				price_table->set_margin(scr_size(table_margin,1), scr_size(table_margin,1));
				price_table->set_shrink_to_min(true);
				const auto add_price_symbol = [&](const skin_desc_t *symbol) {
					add_vehicle_spec_symbol(price_table, symbol);
				};
				{
					const goods_desc_t *const freight_type = veh_type->get_freight_type();
					if (veh_type->get_total_capacity() > 0 || veh_type->get_overcrowded_capacity() > 0) {
						add_vehicle_spec_symbol_image(price_table, freight_type->get_catg_symbol());
						new_component<gui_table_header_t>("Capacity:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
						gui_table_cell_buf_t *capacity_td = new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, 2);
						capacity_td->buf().printf("%3d", veh_type->get_total_capacity());
						capacity_td->buf().printf("%s %s", translator::translate(freight_type->get_mass()), translator::translate(freight_type->get_catg_name()));
						capacity_td->update();
						const uint8 catg_index = freight_type->get_catg_index();
						if (catg_index == goods_manager_t::INDEX_PAS || goods_manager_t::get_classes_catg_index(catg_index) > 1) {
							for (uint8 ac = 0; ac < goods_manager_t::get_classes_catg_index(catg_index); ac++) {
								if (veh_type->get_capacity(ac) > 0) {
									add_price_symbol(NULL);
									gui_table_cell_buf_t *label_td = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
									label_td->buf().append(translator::translate(veh_type->get_accommodation_name(ac)));
									label_td->update();
									gui_table_cell_buf_t *places_td = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::right);
									places_td->buf().printf("%3u", (uint32)veh_type->get_capacity(ac));
									places_td->update();
									new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
								}
							}
							if (veh_type->get_overcrowded_capacity()) {
								add_vehicle_spec_symbol_image(price_table, SYMBOL_OVERCROWDING);
								gui_table_cell_buf_t *label_td = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
								label_td->buf().append(translator::translate("overcrowded_capacity"));
								label_td->update();
								gui_table_cell_buf_t *places_td = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::right);
								places_td->buf().printf("%3u", (uint32)veh_type->get_overcrowded_capacity());
								places_td->update();
								new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
							}
							bool has_passenger_class = false;
							if (catg_index == goods_manager_t::INDEX_PAS) {
								for (uint8 ac = 0; ac < goods_manager_t::get_classes_catg_index(catg_index); ac++) {
									if (veh_type->get_capacity(ac) > 0) {
										has_passenger_class = true;
										break;
									}
								}
							}
							if (has_passenger_class) {
								add_price_symbol(skinverwaltung_t::comfort);
								new_component<gui_table_header_t>("Comfort:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								gui_table_header_t *comfortable_header = new_component<gui_table_header_t>("Max. comfortable", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								comfortable_header->set_tooltip(translator::translate("Max. comfortable journey time"));
								gui_table_header_t *tolerable_header = new_component<gui_table_header_t>("Max. tolerable", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
								tolerable_header->set_tooltip(translator::translate("Max. tolerable journey time"));
								for (uint8 ac = 0; ac < goods_manager_t::get_classes_catg_index(catg_index); ac++) {
									if (veh_type->get_capacity(ac) > 0) {
										add_price_symbol(NULL);
										gui_table_cell_buf_t *label_td = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
										label_td->buf().append(translator::translate(veh_type->get_accommodation_name(ac)));
										label_td->update();
										char comfortable_time_str[32];
										char tolerable_time_str[32];
										world()->sprintf_time_tenths(comfortable_time_str, 32, veh_type->get_maximum_comfortable_journey(ac));
										world()->sprintf_time_tenths(tolerable_time_str, 32, veh_type->get_maximum_tolerable_journey(ac));
										gui_table_cell_buf_t *comfortable_td = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
										comfortable_td->buf().append(comfortable_time_str);
										comfortable_td->update();
										gui_table_cell_buf_t *tolerable_td = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
										tolerable_td->buf().append(tolerable_time_str);
										tolerable_td->update();
									}
								}
							}
						}
						else if (veh_type->get_mixed_load_prohibition()) {
							add_vehicle_spec_symbol_image(price_table, skinverwaltung_t::alerts ? skinverwaltung_t::alerts->get_image_id(1) : IMG_EMPTY);
							gui_table_cell_buf_t *mixed = new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, 3);
							mixed->buf().append(translator::translate("(mixed_load_prohibition)"));
							mixed->set_color(SYSCOL_MIXLOAD_PROHIBITION);
							mixed->update();
						}
					}
					else {
						add_price_symbol(skinverwaltung_t::goods);
						gui_table_cell_buf_t *none = new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, 3);
						none->buf().append(translator::translate("this_vehicle_carries_no_good"));
						none->set_color(SYSCOL_TEXT_WEAK);
						none->update();
					}
					if (veh_type->get_max_loading_time()) {
						add_price_symbol(skinverwaltung_t::waiting_time);
						new_component<gui_table_header_t>("Loading time:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
						char min_loading_time_as_clock[32];
						char max_loading_time_as_clock[32];
						world()->sprintf_ticks(min_loading_time_as_clock, sizeof(min_loading_time_as_clock), veh_type->get_min_loading_time());
						world()->sprintf_ticks(max_loading_time_as_clock, sizeof(max_loading_time_as_clock), veh_type->get_max_loading_time());
						gui_table_cell_buf_t *loading_td = new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, 2);
						loading_td->buf().printf("%s - %s", min_loading_time_as_clock, max_loading_time_as_clock);
						loading_td->update();
					}
					if (veh_type->get_catering_level() > 0) {
						if (freight_type == goods_manager_t::mail) {
							add_price_symbol(skinverwaltung_t::mail);
							gui_table_cell_buf_t *tpo = new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, 3);
							tpo->buf().append(translator::translate("This is a travelling post office"));
							tpo->update();
						}
						else {
							add_price_symbol(skinverwaltung_t::passengers);
							new_component<gui_table_header_t>("Catering level:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
							gui_table_cell_buf_t *catering = new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, 2);
							catering->buf().printf("%u", (uint32)veh_type->get_catering_level());
							catering->update();
						}
					}
					char tmp[128];
					if (stock_vehicle)
					{
						add_price_symbol(skinverwaltung_t::vehicle_price);
						new_component_span<gui_table_header_t>("Sale value:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
						gui_table_cell_buf_t *td = new_component<gui_table_cell_buf_t>();
						money_to_string(tmp, resale_value / 100.0, false);
						td->buf().append(tmp);
						td->update();
					}
					else if (second_hand_listing != NULL)
					{
						add_price_symbol(skinverwaltung_t::vehicle_price);
						new_component_span<gui_table_header_t>("Sale price:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
						gui_table_cell_buf_t *td = new_component<gui_table_cell_buf_t>();
						money_to_string(tmp, resale_value / 100.0, false);
						td->buf().append(tmp);
						td->set_color(SYSCOL_OUT_OF_PRODUCTION);
						td->set_border_color(COL_DANGER);
						td->update();

						add_price_symbol(skinverwaltung_t::vehicle_maintenance);
						new_component_span<gui_table_header_t>("Delivery:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
						td = new_component<gui_table_cell_buf_t>();
						money_to_string(tmp, second_hand_delivery_cost / 100.0, false);
						td->buf().append(tmp);
						td->update();

						const sint64 activation_cost = vehicle != NULL && vehicle->get_is_mothballed()
							? world()->calc_adjusted_monthly_figure(vehicle->get_fixed_cost(world()))
							: 0;
						if (activation_cost > 0) {
							add_price_symbol(skinverwaltung_t::vehicle_maintenance);
							new_component_span<gui_table_header_t>("Return to service:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
							td = new_component<gui_table_cell_buf_t>();
							money_to_string(tmp, activation_cost / 100.0, false);
							td->buf().append(tmp);
							td->update();
						}

						if (second_hand_coupled_count > 0) {
							add_price_symbol(skinverwaltung_t::vehicle_price);
							gui_table_header_buf_t *coupled_header = new_component_span<gui_table_header_buf_t>("", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
							coupled_header->buf().printf("%s (%u):", translator::translate("Coupled vehicles"), second_hand_coupled_count);
							coupled_header->update();
							td = new_component<gui_table_cell_buf_t>();
							money_to_string(tmp, second_hand_coupled_cost / 100.0, false);
							td->buf().append(tmp);
							td->update();
						}

						add_price_symbol(skinverwaltung_t::vehicle_price);
						gui_table_header_t *total_header = new_component_span<gui_table_header_t>("Total:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
						total_header->set_padding(scr_size(3 + D_H_SPACE * 2, 2));
						td = new_component<gui_table_cell_buf_t>();
						money_to_string(tmp, (resale_value + second_hand_delivery_cost + activation_cost + second_hand_coupled_cost) / 100.0, false);
						td->buf().append(tmp);
						td->set_color(SYSCOL_TEXT);
						td->update();
					}
					else
					switch (action)
					{
						case gui_convoy_assembler_t::va_sell:
						{
							add_price_symbol(skinverwaltung_t::vehicle_price);
							const bool refund = vehicle != NULL && vehicle->get_refund_value() > 0;
							new_component_span<gui_table_header_t>(refund ? "Refund value:" : "Scrap value:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
							gui_table_cell_buf_t *td = new_component<gui_table_cell_buf_t>();
							money_to_string(tmp, resale_value / 100.0, false);
							td->buf().append(tmp);
							td->set_color(SYSCOL_OUT_OF_PRODUCTION);
							td->set_border_color(COL_DANGER);
							td->update();
							break;
						}
						case gui_convoy_assembler_t::va_upgrade:
						{
							add_price_symbol(skinverwaltung_t::vehicle_price);
							new_component_span<gui_table_header_t>("Upgrade price:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
							gui_table_cell_buf_t *td = new_component<gui_table_cell_buf_t>();
							td->set_color(SYSCOL_UPGRADEABLE);
							money_to_string(tmp, ((veh_type->is_available_only_as_upgrade() && !veh_type->get_upgrade_price()) ? veh_type->get_value() : veh_type->get_upgrade_price()) / 100.0, false);
							td->buf().append(tmp);
							td->update();
							break;
						}
						case gui_convoy_assembler_t::va_append:
						case gui_convoy_assembler_t::va_insert:
						default:
						{
							add_price_symbol(skinverwaltung_t::vehicle_price);
							gui_table_header_buf_t *th = new_component_span<gui_table_header_buf_t>("", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
							th->buf().printf("%s:", translator::translate("Price"));
							th->update();
							gui_table_cell_buf_t *td = new_component<gui_table_cell_buf_t>();
							money_to_string(tmp, veh_type->get_value() / 100.0, false);
							td->buf().append(tmp);
							td->update();
							break;
						}
					}

					add_price_symbol(skinverwaltung_t::vehicle_maintenance);
					new_component<gui_table_header_t>(compact_width ? "Maint.:" : "Maintenance:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
					gui_table_cell_buf_t *td = new_component<gui_table_cell_buf_t>();
					td->set_color(veh_type->get_running_cost() > 0 ? SYSCOL_TEXT : SYSCOL_TEXT_WEAK);
					td->buf().append_money(veh_type->get_running_cost() / 100.0, "/km");
					td->update();
					td = new_component<gui_table_cell_buf_t>();
					td->set_color(veh_type->get_adjusted_monthly_fixed_cost() > 0 ? SYSCOL_TEXT : SYSCOL_TEXT_WEAK);
					td->buf().append_money(veh_type->get_adjusted_monthly_fixed_cost() / 100.0, "/month");
					td->update();

					if (!multi_mode) {
						const sint64 fuel_cost_per_unit = veh_type->get_fuel_cost_per_unit();
						const sint64 fuel_cost_per_km = (fuel_cost_per_unit * veh_type->get_reference_fuel_per_km()) / world()->get_settings().get_fuel_unit_cost_divider();
						const sint64 fuel_duty_per_km = (veh_type->get_fuel_duty_per_unit() * veh_type->get_reference_fuel_per_km()) / world()->get_settings().get_fuel_unit_cost_divider();

						// The reference fuel consumption per kilometre is
						// measured at the mode's design speed and at the fuel
						// model's reference mass, so the tooltip names both
						// conditions.
						fuel_rate_tooltip.clear();
						fuel_rate_tooltip.printf(translator::translate("Fuel or electricity consumption per kilometre at the design speed of %i km/h and at a reference mass of %.1f t."), (sint32)veh_type->get_mode_topspeed(0), veh_type->get_fuel_ref_weight_kg() / 1000.0);
						add_price_symbol(get_spec_fuel_symbol(veh_type));
						gui_table_header_t *fuel_rate_header = new_component<gui_table_header_t>("Fuel rate", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
						fuel_rate_header->set_tooltip(fuel_rate_tooltip);
						td = new_component<gui_table_cell_buf_t>();
						if (veh_type->get_reference_fuel_per_km() > 0) {
							td->buf().printf("%u %s/km", veh_type->get_reference_fuel_per_km(), vehicle_desc_t::get_fuel_unit_name(veh_type->get_engine_type()));
						}
						else {
							td->buf().append("-");
							td->set_color(SYSCOL_TEXT_WEAK);
						}
						td->update();
						new_component<gui_empty_t>();

						add_price_symbol(get_spec_fuel_symbol(veh_type));
						new_component<gui_table_header_t>("fuel_cost", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
						td = new_component<gui_table_cell_buf_t>();
						td->set_color(veh_type->get_reference_fuel_per_km() > 0 ? SYSCOL_TEXT : SYSCOL_TEXT_WEAK);
						td->buf().append_money((double)(fuel_cost_per_km + fuel_duty_per_km) / 100.0, "/km");
						td->update();
						td = new_component<gui_table_cell_buf_t>();
						td->set_color(veh_type->get_mode_topspeed(0) > 0 ? SYSCOL_TEXT : SYSCOL_TEXT_WEAK);
						td->buf().printf("%s %3d %s", "@", veh_type->get_mode_topspeed(0), "km/h");
						td->update();
						if (fuel_duty_per_km != 0) {
							add_price_symbol(get_spec_fuel_symbol(veh_type));
							new_component<gui_table_header_t>("of which fuel duty:", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
							td = new_component<gui_table_cell_buf_t>();
							td->set_color(SYSCOL_TEXT);
							td->buf().append_money((double)fuel_duty_per_km / 100.0, "/km");
							td->update();
							new_component<gui_empty_t>();
						}
						if (veh_type->get_aux_fuel_per_hour() > 0) {
							const sint64 aux_fuel_cost_per_hour = ((veh_type->get_fuel_cost_per_unit() + veh_type->get_fuel_duty_per_unit()) * (sint64)veh_type->get_aux_fuel_per_hour()) / world()->get_settings().get_fuel_unit_cost_divider();
							add_price_symbol(get_spec_fuel_symbol(veh_type));
							gui_table_header_t *aux_cost_header = new_component<gui_table_header_t>(compact_width ? "Aux. fuel cost" : "Auxiliary fuel cost per hour", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
							aux_cost_header->set_tooltip(translator::translate("Fuel drawn per hour for idling and standing loads, costed at the mode's fuel price including fuel duty."));
							td = new_component<gui_table_cell_buf_t>();
							td->buf().append_money((double)aux_fuel_cost_per_hour / 100.0, "/h");
							td->update();
							new_component<gui_empty_t>();
						}
					}

					// Staff wages are rounded up per staff type, matching convoi_t::get_salaries().
					add_price_symbol(skinverwaltung_t::vehicle_staff);
					new_component<gui_table_header_t>("staff_cost", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
					const sint32 monthyear = world()->get_timeline_year_month();
					const sint64 total_staff_cost = veh_type->get_staff_cost(world(), monthyear);
					gui_table_cell_buf_t *staff_td = new_component_span<gui_table_cell_buf_t>(2);
					staff_td->buf().append_money((double)total_staff_cost / 100.0, "/month");
					staff_td->update();

					// One row per grade: type, paid headcount, monthly wage. The
					// compact form keeps only the total so that the Fleet detail
					// fits without pushing its third column past the window edge.
					if (!compact_width) {
						for (uint16 i = 0; i < MAX_STAFF_TYPES; i++) {
							const uint32 staff_hundredths_this_type = veh_type->get_staff_hundredths((uint8)i);
							const uint32 drivers_this_type = veh_type->get_drivers((uint8)i);
							if (staff_hundredths_this_type == 0 && drivers_this_type == 0 && veh_type->get_consist_staff((uint8)i) == 0) {
								continue;
							}
							const bool per_consist = veh_type->get_consist_staff((uint8)i) > 0;
							const uint32 staff_this_type = ((staff_hundredths_this_type + 99) / 100) + drivers_this_type;
							add_price_symbol(NULL);
							char key[32];
							snprintf(key, sizeof(key), "Staff type %i", (sint32)i);
							gui_table_cell_buf_t *name_td = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
							name_td->buf().append(translator::translate(key));
							if (per_consist)
							{
								name_td->buf().append(" ");
								name_td->buf().append(translator::translate("(per consist)"));
								name_td->set_tooltip(translator::translate("Paid once for the whole consist, not once per vehicle, so it is not part of this vehicle's monthly staff cost."));
							}
							name_td->update();

							gui_table_cell_buf_t *count = new_component<gui_table_cell_buf_t>();
							count->set_align(gui_label_t::right);
							count->buf().printf("%u", per_consist ? veh_type->get_consist_staff((uint8)i) : staff_this_type);
							count->update();

							gui_table_cell_buf_t *wage = new_component<gui_table_cell_buf_t>();
							wage->set_align(gui_label_t::right);
							if (per_consist)
							{
								// A per-consist grade is paid once for the whole consist, so a
								// per-vehicle wage would be wrong and would not add up to the
								// staff_cost row.
								wage->buf().append("-");
								wage->set_color(SYSCOL_TEXT_WEAK);
							}
							else
							{
								const sint64 raw_this_type = (sint64)world()->get_staff_salary(monthyear, (uint8)i) * staff_this_type;
								const sint64 adjusted_this_type = world()->calc_adjusted_monthly_figure(raw_this_type);
								wage->buf().append_money((double)adjusted_this_type / 100.0, "/month");
							}
							wage->update();
						}
					}

					if (veh_type->get_initial_overhaul_cost() > 0) {
						add_price_symbol(skinverwaltung_t::vehicle_overhaul);
						gui_table_header_t *overhaul_header = new_component<gui_table_header_t>(compact_width ? "Initial overhaul" : "initial_overhaul_cost", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
						gui_table_cell_buf_t *overhaul_td = new_component_span<gui_table_cell_buf_t>(2);
						money_to_string(tmp, veh_type->get_initial_overhaul_cost() / 100.0, false);
						overhaul_td->buf().append(tmp);
						if (simplified_maintenance) {
							overhaul_header->set_color(SYSCOL_TEXT_INACTIVE);
							overhaul_header->set_tooltip(simplified_tooltip);
							overhaul_td->set_color(SYSCOL_TEXT_INACTIVE);
							overhaul_td->set_tooltip(simplified_tooltip);
						}
						overhaul_td->update();
					}

					// Keep a small minimum width, but let the three columns share
					// the window rather than forcing it wider than the rest of
					// the depot interface. A compact host omits this margin so
					// that the three columns fit in the Fleet detail pane.
					if (!compact_width) {
						new_component_span<gui_margin_t>(D_BUTTON_WIDTH, 1, 4);
					}
				}
				end_table();
				if (!compact_width) {
					new_component<gui_fill_t>();
				}
				build_right_column();
			}
			end_table();

			if (multi_mode) {
				gui_aligned_container_t *mode_table = add_table(10,0);
				mode_table->set_spacing(scr_size(6,1));
				mode_table->set_table_frame(true, true);
				mode_table->set_margin(scr_size(2,1), scr_size(2,1));
				mode_table->set_shrink_to_min(true);

				// Electric mode uses the small electricity bolt rather than the
				// large vehicle_fuel_electric table symbol.
				const auto mode_fuel_symbol = [](vehicle_desc_t::engine_t type) -> const skin_desc_t * {
					return type == vehicle_desc_t::electric ? skinverwaltung_t::electricity : get_engine_fuel_symbol((uint8)type);
				};

				// Reserve one wide icon column for every row. The minimum keeps
				// the theme's fuel symbols clear of the Mode text even where the
				// symbol's own reported size is smaller than its drawn area.
				scr_coord_val fuel_icon_column_width = 40;
				for (uint8 mode = 0; mode < veh_type->get_traction_mode_count(); mode++) {
					const skin_desc_t *symbol = mode_fuel_symbol(veh_type->get_engine_type(mode));
					if (symbol != NULL) {
						scr_coord_val x = 0, y = 0, w = 0, h = 0;
						display_get_base_image_offset(symbol->get_image_id(0), &x, &y, &w, &h);
						fuel_icon_column_width = max(fuel_icon_column_width, w + 8);
					}
				}

				gui_table_header_t *icon_header = new_component<gui_table_header_t>("", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
				icon_header->set_fixed_width(fuel_icon_column_width);
				new_component<gui_table_header_t>("Mode", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
				new_component<gui_table_header_t>("Power / tractive effort", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
				new_component<gui_table_header_t>("Max. speed", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
				new_component<gui_table_header_t>("Range", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
				new_component<gui_table_header_t>("Fuel rate", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
				new_component<gui_table_header_t>("Fuel cost", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
				new_component<gui_table_header_t>("Fuel duty", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
				new_component<gui_table_header_t>("Auxiliary fuel cost", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
				new_component<gui_table_header_t>("Regenerative braking", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);

				for (uint8 mode = 0; mode < veh_type->get_traction_mode_count(); mode++) {
					const vehicle_desc_t::engine_t mode_type = veh_type->get_engine_type(mode);

					const skin_desc_t *fuel_symbol = mode_fuel_symbol(mode_type);
					if (fuel_symbol != NULL) {
						gui_image_t *fuel_icon = mode_table->new_component<gui_image_t>(fuel_symbol->get_image_id(0), 0, ALIGN_CENTER_V, true);
						scr_coord_val x = 0, y = 0, w = 0, h = 0;
						display_get_base_image_offset(fuel_symbol->get_image_id(0), &x, &y, &w, &h);
						const scr_coord_val icon_padding = max((scr_coord_val)0, (fuel_icon_column_width - w) / 2);
						fuel_icon->set_padding(scr_size(icon_padding, 0));
					}
					else {
						mode_table->new_component<gui_margin_t>(fuel_icon_column_width, 1);
					}
					gui_table_cell_buf_t *mode_cell = new_component<gui_table_cell_buf_t>();
					mode_cell->buf().printf("%u. %s", mode + 1, translator::translate(vehicle_builder_t::engine_type_names[(uint8)mode_type + 1]));
					mode_cell->update();

					gui_table_cell_buf_t *power_cell = new_component<gui_table_cell_buf_t>();
					power_cell->buf().printf("%u kW / %u kN", veh_type->get_power(mode), veh_type->get_tractive_effort(mode));
					power_cell->update();

					gui_table_cell_buf_t *speed_cell = new_component<gui_table_cell_buf_t>();
					speed_cell->buf().printf("%u km/h", veh_type->get_topspeed(mode));
					speed_cell->update();

					gui_table_cell_buf_t *range_cell = new_component<gui_table_cell_buf_t>();
					if (veh_type->get_range(mode) == 0) {
						range_cell->buf().append(translator::translate("unlimited"));
						if (mode_type == vehicle_desc_t::electric) {
							range_cell->set_tooltip(translator::translate("Electric mode draws from the electrified way, so its range is unlimited while the way is electrified."));
						}
					}
					else {
						range_cell->buf().printf("%u km", veh_type->get_range(mode));
					}
					range_cell->update();

					gui_table_cell_buf_t *fuel_rate_cell = new_component<gui_table_cell_buf_t>();
					const uint32 reference_fuel = veh_type->get_reference_fuel_per_km(mode);
					if (reference_fuel > 0) {
						fuel_rate_cell->buf().printf("%u %s/km", reference_fuel, vehicle_desc_t::get_fuel_unit_name(mode_type));
					}
					else {
						fuel_rate_cell->buf().append("-");
					}
					fuel_rate_cell->set_color(reference_fuel > 0 ? SYSCOL_TEXT : SYSCOL_TEXT_WEAK);
					fuel_rate_cell->update();

					const sint64 fuel_cost_per_unit = veh_type->get_fuel_cost_per_unit(mode);
					const sint64 fuel_cost_per_km = (fuel_cost_per_unit * veh_type->get_reference_fuel_per_km(mode)) / world()->get_settings().get_fuel_unit_cost_divider();
					const sint64 fuel_duty_per_km = (veh_type->get_fuel_duty_per_unit(mode) * veh_type->get_reference_fuel_per_km(mode)) / world()->get_settings().get_fuel_unit_cost_divider();
					gui_table_cell_buf_t *fuel_cost_cell = new_component<gui_table_cell_buf_t>();
					fuel_cost_cell->buf().append_money((double)(fuel_cost_per_km + fuel_duty_per_km) / 100.0, "/km");
					fuel_cost_cell->set_color(veh_type->get_reference_fuel_per_km(mode) > 0 ? SYSCOL_TEXT : SYSCOL_TEXT_WEAK);
					fuel_cost_cell->update();

					gui_table_cell_buf_t *fuel_duty_cell = new_component<gui_table_cell_buf_t>();
					if (fuel_duty_per_km != 0) {
						fuel_duty_cell->buf().append_money((double)fuel_duty_per_km / 100.0, "/km");
					}
					else {
						fuel_duty_cell->buf().append("-");
						fuel_duty_cell->set_color(SYSCOL_TEXT_WEAK);
					}
					fuel_duty_cell->update();

					gui_table_cell_buf_t *aux_fuel_cell = new_component<gui_table_cell_buf_t>();
					const sint64 aux_cost_per_hour = ((veh_type->get_fuel_cost_per_unit(mode) + veh_type->get_fuel_duty_per_unit(mode)) * (sint64)veh_type->get_aux_fuel_per_hour(mode)) / world()->get_settings().get_fuel_unit_cost_divider();
					if (aux_cost_per_hour > 0) {
						aux_fuel_cell->buf().append_money((double)aux_cost_per_hour / 100.0, "/h");
					}
					else {
						aux_fuel_cell->buf().append("-");
						aux_fuel_cell->set_color(SYSCOL_TEXT_WEAK);
					}
					aux_fuel_cell->set_tooltip(translator::translate("Fuel drawn per hour for idling and standing loads, costed at the mode's fuel price including fuel duty."));
					aux_fuel_cell->update();

					gui_table_cell_buf_t *regen_cell = new_component<gui_table_cell_buf_t>();
					if (veh_type->get_regen_braking_percent(mode) > 0) {
						regen_cell->buf().printf("%u %%", veh_type->get_regen_braking_percent(mode));
					}
					else {
						regen_cell->buf().append("-");
						regen_cell->set_color(SYSCOL_TEXT_WEAK);
					}
					regen_cell->update();
				}
				end_table();
			}
			// The coupling conditions fill the window width below the three
			// columns, so a type with many categories does not make one column
			// of the specification very tall.
			if (veh_type->has_coupling_constraints()) {
				add_coupling_constraint_columns(this, veh_type);
			}
		}
	}
	else {
		add_table(4,1)->set_spacing(scr_size(0,0));
		{
			bt_main_view.pressed      = !is_secondary_view;
			bt_secondary_view.pressed =  is_secondary_view;
			new_component<gui_margin_t>(D_MARGIN_RIGHT);
			new_component<gui_label_t>("switch_spec_display_mode");
			add_component(&bt_main_view);
			add_component(&bt_secondary_view);
		}
		end_table();
		new_component<gui_vehicle_bar_legends_t>();
	}
	set_size(get_min_size());
}

void gui_vehicle_spec_t::build_secondary_view(uint16 current_livery)
{
	const uint16 month_now = world()->get_timeline_year_month();

	add_table(5,1)->set_alignment(ALIGN_TOP);
	{
		new_component<gui_margin_t>(1, 12*(D_LABEL_HEIGHT+4));
		if( veh_type->get_livery_count()>1 ) {
			add_table(1,0);
			{
				new_component<gui_heading_t>("Selectable livery schemes", SYSCOL_LIVERY_SCHEME, SYSCOL_LIVERY_SCHEME, 0)->set_width(proportional_string_width(translator::translate("Selectable livery schemes")) + LINESPACE + D_MARGINS_X + D_BUTTON_PADDINGS_X);

				const uint8 max_rows = 13*D_LABEL_HEIGHT/((gui_convoy_assembler_t::get_grid(veh_type->get_waytype()).y-VEHICLE_BAR_HEIGHT)/2);
				vector_tpl<livery_scheme_t*>* schemes = world()->get_settings().get_livery_schemes();
				uint8 available_liveries=0;
				bool too_many_liveries=false;
				add_table(3,1)->set_alignment(ALIGN_TOP); // livery preview table
				{
					for (uint32 i = 0; i < schemes->get_count(); i++)
					{
						livery_scheme_t* scheme = schemes->get_element(i);
						if( !scheme->is_available(month_now) ) {
							continue;
						}
						if( const char* livery = scheme->get_latest_available_livery(month_now, veh_type) ) {
							available_liveries++;
							if( available_liveries==max_rows+1 ) {
								end_table();
							}
							if( available_liveries==1 || available_liveries==max_rows+1 ) {
								add_table(2,max_rows);
							}

							if (available_liveries > max_rows*2) {
								if (!too_many_liveries) {
									too_many_liveries=true;
									end_table();
									end_table();
									add_table(2,1)->set_alignment(ALIGN_TOP); // extra table
									new_component<gui_label_t>("...");
									add_table(5,0); // name table
								}
							}
							if (!too_many_liveries) {
								new_component<gui_image_t>(veh_type->get_image_id(ribi_t::dir_southwest, goods_manager_t::none, livery), 1, 0, true);
							}
							// UI TODO: draw underline for selected
							new_component<gui_label_t>(scheme->get_name(), (i == current_livery) ? SYSCOL_LIVERY_SCHEME : SYSCOL_TEXT);
						}
					}
					if( available_liveries ) {
						end_table();
					}
				}
				end_table();

				if (!available_liveries) {
					// has livery, but cannot selected
					new_component<gui_label_t>("not available", SYSCOL_TEXT_WEAK);
				}
			}
			end_table();
		}

		new_component<gui_margin_t>(LINEASCENT);



		// UI TODO:
		//if( veh_type->has_available_upgrade(month_now) ) {
		//
		//}

		new_component<gui_fill_t>();
	}
	end_table();

	new_component<gui_margin_t>(1, LINESPACE);



	// Copyright information:
	if (char const* const maker = veh_type->get_copyright()) {
		gui_label_buf_t *lb = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
		lb->buf().printf(translator::translate("Constructed by %s"), maker);
		lb->update();
	}

}



bool gui_vehicle_spec_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	bool switch_button = false;
	if( comp==&bt_main_view  &&  is_secondary_view ) {
		is_secondary_view = false;
		switch_button = true;
	}
	else if( comp==&bt_secondary_view  &&  !is_secondary_view ) {
		is_secondary_view = true;
		switch_button = true;
	}
	if( switch_button ) {
		bt_main_view.pressed      = !is_secondary_view;
		bt_secondary_view.pressed =  is_secondary_view;
	}

	return true;
}

scr_size gui_vehicle_spec_t::get_max_size() const
{
	return scr_size(scr_size::inf.w, size.h);
}


gui_vehicles_capacity_info_t::gui_vehicles_capacity_info_t(vector_tpl<const vehicle_desc_t *> *vehs)
{
	vehicles = vehs;
	if (vehicles->get_count()) {
		update_accommodations();
	}
}

void gui_vehicles_capacity_info_t::update_accommodations()
{
	accommodations.clear();
	old_vehicle_count = vehicles->get_count();
	for( uint8 i=0; i < vehicles->get_count(); ++i ) {
		accommodations.add_vehicle_desc(vehicles->get_element(i));
	}
	init_table();
}

void gui_vehicles_capacity_info_t::init_table()
{
	remove_all();
	set_table_layout(3,0);
	if (vehicles->get_count()) {
		accommodations.sort();
		for (auto &acm : accommodations.get_accommodations()) {
			const uint8 g_classes = goods_manager_t::get_classes_catg_index(acm.accommodation.catg_index);
			const goods_desc_t* ware_type = goods_manager_t::get_info_catg_index(acm.accommodation.catg_index);

			// 1: goods category symbol
			new_component<gui_image_t>(ware_type->get_catg_symbol(), 0, ALIGN_CENTER_V, true);

			// 2: fare class name / category name
			if (g_classes>1) {
				// "accommodation" class name
				gui_label_buf_t *lb = new_component<gui_label_buf_t>();
				lb->buf().printf("[%u] %s", acm.assingned_class+1, translator::translate(acm.accommodation.name) );
				lb->update();
			}
			else {
				// no classes => show the category name
				new_component<gui_label_t>(ware_type->get_catg_name());
			}

			// 3: capacity text
			gui_label_buf_t *lb = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
			lb->buf().append(acm.capacity, 0);
			lb->set_fixed_width(proportional_string_width("88,888"));
			lb->update();
		}
	}
}

void gui_vehicles_capacity_info_t::draw(scr_coord offset)
{
	if (old_vehicle_count!=vehicles->get_count()) {
		update_accommodations();
		set_size(get_min_size());
	}

	gui_aligned_container_t::draw(offset);
}


gui_convoy_assembler_t::gui_convoy_assembler_t(depot_frame_t *frame) :
	convoi(&convoi_pics),
	scrollx_convoi(&cont_convoi, true, false),
	scrolly_convoi_capacity(&cont_convoi_capacity, false, true),
	capacity_info(linehandle_t(), convoihandle_t(), false),
	pas(&pas_vec),
	pas2(&pas2_vec),
	electrics(&electrics_vec),
	locos(&locos_vec),
	waggons(&waggons_vec),
	scrolly_pas(&pas),
	scrolly_pas2(&pas2),
	scrolly_electrics(&electrics),
	scrolly_locos(&locos),
	scrolly_waggons(&waggons),
	scroll_vspec(&cont_vspec)
{
	depot_frame = frame;
	replace_frame = NULL;
}

gui_convoy_assembler_t::gui_convoy_assembler_t(gui_convoy_assembler_host_t *frame) :
	convoi(&convoi_pics),
	scrollx_convoi(&cont_convoi, true, false),
	scrolly_convoi_capacity(&cont_convoi_capacity, false, true),
	capacity_info(linehandle_t(), convoihandle_t(), false),
	pas(&pas_vec),
	pas2(&pas2_vec),
	electrics(&electrics_vec),
	locos(&locos_vec),
	waggons(&waggons_vec),
	scrolly_pas(&pas),
	scrolly_pas2(&pas2),
	scrolly_electrics(&electrics),
	scrolly_locos(&locos),
	scrolly_waggons(&waggons),
	scroll_vspec(&cont_vspec)
{
	replace_frame = frame;
	depot_frame = NULL;
}


// Append the names of the categories in a coupling-constraint set, separated
// by ", ". Use the short name from karte_t::get_coupling_constraint_name()
// where the pakset defines one, and the category number otherwise.
void append_coupling_category_names(cbuffer_t &buf, coupling_constraints_mask set)
{
	bool first = true;
	for (uint8 i = 0; i < coupling_constraints_t::get_count(); i++)
	{
		const coupling_constraints_mask bit = (coupling_constraints_mask)1 << i;
		if ((set & bit) == 0)
		{
			continue;
		}
		if (!first)
		{
			buf.append(", ");
		}
				const char *const name = karte_t::get_coupling_constraint_name(i);
				if (name != NULL)
				{
					buf.append(name);
				}
				else
				{
					buf.printf("%u", (uint32)i);
				}
				first = false;
	}
}

// Append one coupling category to a specification table: the pakset glyph in
// the icon column and the short name in a cell that spans label_span columns,
// with the pakset description as the row tooltip. Callers pass label_span 2 in
// a three-column table (icon column plus a wide label area) and 1 in a
// two-column table (icon column plus one label column).
static void add_coupling_constraint_item(gui_aligned_container_t *table, uint8 i, uint16 label_span)
{
	const skin_desc_t *const glyph = get_coupling_constraint_symbol(i);
	const image_id glyph_image = glyph != NULL ? glyph->get_image_id(0) : IMG_EMPTY;
	if (glyph_image != IMG_EMPTY)
	{
		// Reserve the icon slot across the row only. Table-size symbols need
		// vertical padding where a specification has a few rows; a coupling block
		// can have many, and that padding would double the height of every row.
		gui_image_t *const icon = table->new_component<gui_image_t>(glyph_image, 0, ALIGN_CENTER_V, true);
		scr_coord_val xoff = 0, yoff = 0, image_w = 0, image_h = 0;
		display_get_image_offset(glyph_image, &xoff, &yoff, &image_w, &image_h);
		icon->set_padding(scr_size(max((scr_coord_val)0, (28 - image_w) / 2), 0));
	}
	else
	{
		table->new_component<gui_empty_t>();
	}
	gui_table_cell_buf_t *const cell = table->new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, label_span);
	cell->set_padding(scr_size(22, 2));
	const char *const name = karte_t::get_coupling_constraint_name(i);
	const char *const description = karte_t::get_coupling_constraint_description(i);
	if (name != NULL)
	{
		cell->buf().append(name);
	}
	else
	{
		cell->buf().printf("%u", (uint32)i);
	}
	if (description != NULL && (name == NULL || strcmp(description, name) != 0))
	{
		cell->set_tooltip(description);
	}
	cell->update();
}

void add_coupling_constraint_rows(gui_aligned_container_t *table, const vehicle_desc_t *veh_type)
{
	static const char *const face_headings[2] = { "Front coupling:", "Rear coupling:" };
	static const char *const group_headings[3] = { "Requires:", "Requires one of:", "Provides:" };
	const image_id heading_glyph = skinverwaltung_t::reverse_arrows != NULL
		? skinverwaltung_t::reverse_arrows->get_image_id(0)
		: IMG_EMPTY;
	for (uint8 face = 0; face < 2; face++)
	{
		const coupling_constraints_t &constraints = face == 0
			? veh_type->get_front_coupling_constraints()
			: veh_type->get_rear_coupling_constraints();
		if (!constraints.has_any())
		{
			continue;
		}
		add_vehicle_spec_symbol_image(table, heading_glyph);
		table->new_component_span<gui_table_header_t>(face_headings[face], SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
		const coupling_constraints_mask sets[3] = { constraints.get_requires(), constraints.get_requires_any(), constraints.get_provides() };
		for (uint8 g = 0; g < 3; g++)
		{
			if (sets[g] == 0)
			{
				continue;
			}
			add_vehicle_spec_symbol_image(table, IMG_EMPTY);
			gui_table_header_t *const group_header = table->new_component_span<gui_table_header_t>(group_headings[g], SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
			group_header->set_padding(scr_size(22, 2));
			for (uint8 i = 0; i < coupling_constraints_t::get_count(); i++)
			{
				if ((sets[g] & ((coupling_constraints_mask)1 << i)) == 0)
				{
					continue;
				}
				add_coupling_constraint_item(table, i, 2);
			}
		}
	}
}

void add_coupling_constraint_columns(gui_aligned_container_t *spec, const vehicle_desc_t *veh_type)
{
	static const char *const face_headings[2] = { "Front coupling:", "Rear coupling:" };
	static const char *const group_headings[3] = { "Requires:", "Requires one of:", "Provides:" };
	const image_id heading_glyph = skinverwaltung_t::reverse_arrows != NULL
		? skinverwaltung_t::reverse_arrows->get_image_id(0)
		: IMG_EMPTY;
	// Two columns: the face heading and the face's groups table beside it, so a
	// face costs its groups' rows rather than an extra heading row above them.
	// The groups table has a label column and three item columns, each an icon
	// cell and a name cell. A group heading sits in the label column of its first
	// row and its categories follow along the row; a group with more than three
	// categories continues in the next row. The item columns share the window
	// width, so a type with many categories costs a row per three categories
	// rather than a row per category.
	const uint8 items_per_row = 3;
	const uint16 group_columns = 1 + items_per_row * 2;
	gui_aligned_container_t *const block = spec->add_table(2, 0);
	block->set_spacing(scr_size(D_H_SPACE, 1));
	block->set_alignment(ALIGN_TOP | ALIGN_LEFT);
	block->set_table_frame(true, true);
	block->set_margin(scr_size(2, 1), scr_size(2, 1));
	{
		for (uint8 face = 0; face < 2; face++)
		{
			const coupling_constraints_t &constraints = face == 0
				? veh_type->get_front_coupling_constraints()
				: veh_type->get_rear_coupling_constraints();
			if (!constraints.has_any())
			{
				continue;
			}
			gui_table_header_with_symbol_t *const face_header = block->new_component<gui_table_header_with_symbol_t>(face_headings[face], heading_glyph, SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
			face_header->set_padding(scr_size(22, 2));
			// The face heading keeps the width of its text, so the three item
			// columns receive the remaining width.
			face_header->set_fixed_width(proportional_string_width(translator::translate(face_headings[face])));
			gui_aligned_container_t *const groups = block->add_table(group_columns, 0);
			groups->set_spacing(scr_size(D_H_SPACE, 1));
			groups->set_alignment(ALIGN_TOP | ALIGN_LEFT);
			{
				const coupling_constraints_mask sets[3] = { constraints.get_requires(), constraints.get_requires_any(), constraints.get_provides() };
				for (uint8 g = 0; g < 3; g++)
				{
					if (sets[g] == 0)
					{
						continue;
					}
					// The group heading keeps the width of its text, so the three
					// item columns receive the remaining width.
					gui_table_header_t *const group_header = groups->new_component<gui_table_header_t>(group_headings[g], SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
					group_header->set_fixed_width(proportional_string_width(translator::translate(group_headings[g])));
					uint8 items_in_row = 0;
					for (uint8 i = 0; i < coupling_constraints_t::get_count(); i++)
					{
						if ((sets[g] & ((coupling_constraints_mask)1 << i)) == 0)
						{
							continue;
						}
						if (items_in_row == items_per_row)
						{
							// Continue in a new row, whose label cell stays empty.
							groups->new_component<gui_empty_t>();
							items_in_row = 0;
						}
						add_coupling_constraint_item(groups, i, 1);
						items_in_row++;
					}
					// Fill the rest of the last row, so the next heading starts a row.
					while (items_in_row > 0 && items_in_row < items_per_row)
					{
						groups->new_component<gui_empty_t>();
						groups->new_component<gui_empty_t>();
						items_in_row++;
					}
				}
			}
			block->end_table();
		}
	}
	spec->end_table();
}
gui_table_header_t *gui_convoy_assembler_t::add_consist_spec_header(const char *text, const skin_desc_t *symbol)
{
	// The consist summary is a compact table. Some theme symbols (the tooltip
	// symbols in particular) are drawn for a full tooltip and are taller than a
	// text line; using them here makes the summary rows oversized. Keep only
	// symbols that fit the line height.
	bool use_symbol = false;
	if (symbol != NULL) {
		const image_id image = symbol->get_image_id(0);
		if (image != IMG_EMPTY) {
			scr_coord_val xoff, yoff, width, height;
			display_get_image_offset(image, &xoff, &yoff, &width, &height);
			use_symbol = width <= LINEASCENT + 2 && height <= LINEASCENT + 2;
		}
	}

	gui_table_header_t *header;
	if (use_symbol) {
		header = convoi_spec_table->new_component<gui_table_header_with_symbol_t>(text, symbol->get_image_id(0), SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
	}
	else {
		header = convoi_spec_table->new_component<gui_table_header_t>(text, SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
	}
	// Reserve the symbol column so all label text starts at the same x.
	header->set_padding(scr_size(22, 2));
	return header;
}


void gui_convoy_assembler_t::init(waytype_t wt, signed char player_nr, bool electrified)
{
	way_type = wt;
	way_electrified = electrified;
	new_vehicle_length = 0;
	old_veh_type = NULL;
	tile_occupancy.set_new_veh_length(new_vehicle_length);
	livery_scheme_index = world()->get_player(player_nr)->get_favorite_livery_scheme_index((uint8)simline_t::waytype_to_linetype(way_type));
	if (depot_frame != NULL) {
		// The depot's specification pane keeps its fixed reserve height, so
		// hovering a vehicle never changes the layout. The vehicle list gives up
		// height for the pane and keeps a one-row minimum.
		const scr_coord_val one_row = get_grid(wt).y + gui_image_list_t::BORDER * 2;
		scrolly_pas.set_max_height(one_row);
		scrolly_pas2.set_max_height(one_row);
		scrolly_electrics.set_max_height(one_row);
		scrolly_locos.set_max_height(one_row);
		scrolly_waggons.set_max_height(one_row);
	}
	if (depot_frame || replace_frame) {
		// assemble the UI table basic structure here
		set_table_layout(1,0);
		gui_aligned_container_t *formation_section = add_table(1,2);
		formation_section->set_alignment(ALIGN_TOP);
		if (replace_frame != NULL  &&  !replace_frame->show_composition_preview()) {
			// The host shows the composition in its own image strip with its own counts
			// and cost, so the arranger's formation strip, counts, summary and capacity
			// pane would only duplicate it.
			formation_section->set_visible(false);
		}
		{
			// Top row: formation strip and counts on the left, class controls on the right.
			add_table(2,1)->set_alignment(ALIGN_TOP);
			{
				// top left
				add_table(1,2)->set_margin(scr_size(D_MARGIN_LEFT,0), scr_size(0,0));
				{
					add_table(2,1);
					{
						cont_convoi.set_table_layout(2,1);
						cont_convoi.set_margin(scr_size(0,0), scr_size(get_grid(wt).x/2,0));
						cont_convoi.set_spacing(scr_size(0,0));
						cont_convoi.add_component(&convoi);
						lb_makeup.init("Select vehicles to make up a convoy", scr_coord(0,0), SYSCOL_TEXT_INACTIVE, gui_label_t::centered);
						cont_convoi.add_component(&lb_makeup);
						convoi.set_max_rows(1);
						scrollx_convoi.set_maximize(true);
						add_component(&scrollx_convoi);
						new_component<gui_margin_t>(0, get_grid(wt).y+8);
					}
					end_table();
					// convoy length
					add_table(5,1);
					{
						new_component<gui_label_t>("Fahrzeuge:");
						lb_convoi_count.set_fixed_width(proportional_string_width("888"));
						add_component(&lb_convoi_count);
						lb_convoi_count_fluctuation.set_fixed_width(proportional_string_width("888"));
						lb_convoi_count_fluctuation.set_rigid(true);
						add_component(&lb_convoi_count_fluctuation);
						if (wt != water_wt && wt != air_wt) {
							add_component(&lb_convoi_tiles);
							add_component(&tile_occupancy);
						}
					}
					end_table();
				}
				end_table();
				// top right
				add_table(1,3)->set_margin(scr_size(0,0), scr_size(D_V_SPACE, 0));
				{
					if (depot_frame) {
						bt_class_management.init(button_t::roundbox | button_t::flexible, "class_manager");
						bt_class_management.set_tooltip("see_and_change_the_class_assignments");
						if (skinverwaltung_t::open_window) {
							bt_class_management.set_image(skinverwaltung_t::open_window->get_image_id(0));
							bt_class_management.set_image_position_right(true);
						}
						bt_class_management.add_listener(this);
						add_component(&bt_class_management);
					}
					cont_convoi_capacity.set_table_layout(1,0);
					cont_convoi_capacity.set_margin(scr_size(0, D_V_SPACE), scr_size(0, D_V_SPACE));
					{
						if (depot_frame) {
							// "Fare" capacity
							cont_convoi_capacity.add_component(&capacity_info);
							cont_convoi_capacity.new_component<gui_fill_t>(false,true);
						}
						else {
							// "Accommodation" capacity
							cont_convoi_capacity.new_component<gui_vehicles_capacity_info_t>(&vehicles);
						}
					}
					scrolly_convoi_capacity.set_maximize(true);
					add_component(&scrolly_convoi_capacity);
					new_component<gui_margin_t>(D_WIDE_BUTTON_WIDTH,1);
				}
				end_table();
			}
			end_table();
			// Full-width consist summary, used across all three column pairs.
			cont_convoi_spec.set_table_layout(1,2);
			gui_aligned_container_t *tbl = cont_convoi_spec.add_table(6,0);
			convoi_spec_table = tbl;
			tbl->set_table_frame(true, true);
			tbl->set_spacing(scr_size(1,1));
			tbl->set_margin(scr_size(2,2), scr_size(2,2));
			{
				// Row 1: Cost | Maintenance | Max. speed
				add_consist_spec_header("Cost:", skinverwaltung_t::vehicle_price);
				cont_convoi_spec.add_component(&lb_convoi_cost);
				add_consist_spec_header("maintenance", skinverwaltung_t::vehicle_maintenance);
				cont_convoi_spec.add_component(&lb_convoi_maintenance);
				add_consist_spec_header("Max. speed:", skinverwaltung_t::tooltip_speed);
				cont_convoi_spec.add_table(2,1);
				{
					cont_convoi_spec.add_component(&img_alert_speed);
					lb_convoi_speed.set_tooltip(translator::translate("The maximum speed the consist can hold fully laden, and the highest speed it can reach on the flat where that is higher."));
					cont_convoi_spec.add_component(&lb_convoi_speed);
				}
				cont_convoi_spec.end_table();
				// Row 2: Time to max. speed | Weight | Power
				gui_table_header_t *const accel_header = add_consist_spec_header("Time to max. speed:", skinverwaltung_t::tooltip_speed);
				accel_header->set_tooltip(translator::translate("The time to reach the maximum speed on the flat, from tare weight to fully laden."));
				cont_convoi_spec.add_component(&lb_convoi_accel_time);
				add_consist_spec_header("Weight:", skinverwaltung_t::tooltip_weight);
				cont_convoi_spec.add_component(&lb_convoi_weight);
				add_consist_spec_header("Power:", skinverwaltung_t::vehicle_fuel_electric);
				cont_convoi_spec.add_table(2,1);
				{
					img_alert_power.set_image(skinverwaltung_t::alerts ? skinverwaltung_t::alerts->get_image_id(4) : IMG_EMPTY, true);
					cont_convoi_spec.add_component(&img_alert_power);
					cont_convoi_spec.add_component(&lb_convoi_power);
				}
				cont_convoi_spec.end_table();
				// Row 3: Max. axle load | Max. brake force | Way wear factor
				add_consist_spec_header("Max. axle load:", skinverwaltung_t::tooltip_weight);
				cont_convoi_spec.add_component(&lb_convoi_axle_load);
				add_consist_spec_header("Max. brake force:", skinverwaltung_t::tooltip_distance);
				cont_convoi_spec.add_component(&lb_convoi_brake_force);
				add_consist_spec_header("Way wear factor", skinverwaltung_t::tooltip_durability);
				cont_convoi_spec.add_component(&lb_convoi_way_wear);
				// Row 4: Braking distance (two cells) | Rolling resistance | Range
				cont_convoi_spec.add_component(&lb_convoi_brake_distance, 2);
				add_consist_spec_header("Rolling resistance:", skinverwaltung_t::tooltip_speed);
				cont_convoi_spec.add_component(&lb_convoi_rolling_resistance);
				add_consist_spec_header("Range", skinverwaltung_t::vehicle_range);
				lb_convoi_range.set_tooltip(translator::translate("The remaining range the consist has now, and its full range."));
				cont_convoi_spec.add_component(&lb_convoi_range);
				// Row 5: Staff | headcount | staff cost | total cost | Time to replenish | value
				add_consist_spec_header("Staff:", skinverwaltung_t::vehicle_staff);
				convoi_staff_total = convoi_spec_table->new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
				add_consist_spec_header("staff_cost", NULL);
				convoi_staff_cost_total = convoi_spec_table->new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
				gui_table_header_t *replenishment_header = add_consist_spec_header("replenishment_seconds", skinverwaltung_t::vehicle_replenishment);
				const bool simplified_maintenance = world()->get_settings().get_simplified_maintenance();
				if (simplified_maintenance) {
					replenishment_header->set_color(SYSCOL_TEXT_INACTIVE);
					replenishment_header->set_tooltip(translator::translate("Disabled in simplified maintenance mode."));
					lb_convoi_replenishment.set_color(SYSCOL_TEXT_INACTIVE);
					lb_convoi_replenishment.set_tooltip(translator::translate("Disabled in simplified maintenance mode."));
				}
				else {
					lb_convoi_replenishment.set_tooltip(translator::translate("The time the consist must remain in the depot after arrival before its range is restored, and the time remaining. It also sets the minimum duration of a maintenance or overhaul visit."));
				}
				cont_convoi_spec.add_component(&lb_convoi_replenishment);
			}
			cont_convoi_spec.end_table();
			cont_convoi_spec.set_rigid(true);
			add_component(&cont_convoi_spec);
			// add_component clears the margins of a child aligned container. The
			// summary spans the window width, so restore side margins to keep its
			// frame clear of the window border.
			cont_convoi_spec.set_margin(scr_size(D_MARGIN_LEFT, 0), scr_size(D_MARGIN_RIGHT, 0));
		}
		end_table();
		new_component<gui_border_t>();



		add_table(3,1)->set_margin(scr_size(D_MARGIN_LEFT,0), scr_size(D_MARGIN_RIGHT,0));
		{
			add_table(3,2);
			{
				// mode
				lb_action.init("Fahrzeuge:");
				add_component(&lb_action);
				static const char *txt_veh_action[4] = { "anhaengen", "voranstellen", "verkaufen", "Upgrade" };
				action_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(txt_veh_action[0]), SYSCOL_TEXT);
				action_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(txt_veh_action[1]), SYSCOL_TEXT);
				if (depot_frame) {
					action_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(txt_veh_action[2]), SYSCOL_TEXT);
				}
				action_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(txt_veh_action[3]), SYSCOL_TEXT);
				action_selector.set_selection(veh_action);
				action_selector.add_listener(this);
				add_component(&action_selector);
				if (single_type_mode) {
					// A click chooses the type; Append, Insert and Upgrade do not
					// apply to a single chosen type.
					lb_action.set_visible(false);
					action_selector.set_visible(false);
				}
				new_component<gui_empty_t>();

				// sort
				new_component<gui_label_t>("hl_txt_sort");
				for (int i = 0; i < vehicle_builder_t::sb_length; i++) {
					sort_by.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(vehicle_builder_t::vehicle_sort_by[i]), SYSCOL_TEXT);
				}
				sort_by.add_listener(this);
				sort_by.set_selection(sort_by_action);
				add_component(&sort_by);

				sort_order.init(button_t::sortarrow_state, "");
				sort_order.set_tooltip(translator::translate("hl_btn_sort_order"));
				sort_order.pressed = sort_reverse;
				sort_order.add_listener(this);
				add_component(&sort_order);
			}
			end_table();
			new_component<gui_margin_t>(D_H_SPACE);

			// filters
			add_table(1,2);
			{
				add_table(5,1);
				{
					if( skinverwaltung_t::search ) {
						new_component<gui_image_t>(skinverwaltung_t::search->get_image_id(0), 0, ALIGN_NONE, true)->set_tooltip(translator::translate("Filter:"));
					}
					name_filter_input.set_text(name_filter_value, 32);
					name_filter_input.set_search_box(true);
					add_component(&name_filter_input);
					name_filter_input.add_listener(this);
					new_component<gui_margin_t>(D_H_SPACE);

					// goods filter => category?
					new_component<gui_image_t>(skinverwaltung_t::goods->get_image_id(0), 0, ALIGN_NONE, true)->set_tooltip(translator::translate("clf_chk_waren"));
					vehicle_filter.add_listener(this);
					add_component(&vehicle_filter);
				}
				end_table();

				// checkboxes
				add_table(5, 1);
				{
					bt_show_all.init(button_t::square_state, "Show all");
					bt_show_all.set_tooltip("Show also vehicles that do not match for current action.");
					bt_show_all.pressed = show_all;
					bt_show_all.add_listener(this);
					add_component(&bt_show_all);

					bt_show_new.init(button_t::square_state, "New");
					bt_show_new.set_tooltip("Show new vehicles in the purchase list.");
					bt_show_new.pressed = show_new;
					bt_show_new.add_listener(this);
					add_component(&bt_show_new);

					if (depot_frame) {
						bt_show_second_hand.init(button_t::square_state, "Secondhand");
						bt_show_second_hand.set_tooltip("Show vehicles offered for sale by other companies.");
						bt_show_second_hand.pressed = show_second_hand;
						bt_show_second_hand.add_listener(this);
						add_component(&bt_show_second_hand);
					}

					if( world()->use_timeline() ) {
						if( world()->get_settings().get_allow_buying_obsolete_vehicles() ) {
							bt_outdated.init(button_t::square_state, "Show outdated");
							bt_outdated.set_tooltip("Show also vehicles no longer in production.");
							bt_outdated.pressed = show_outdated_vehicles;
							bt_outdated.add_listener(this);
							add_component(&bt_outdated);
						}
						if( world()->get_settings().get_allow_buying_obsolete_vehicles() == 1 ) {
							bt_obsolete.init(button_t::square_state, "Show obsolete");
							bt_obsolete.set_tooltip("Show also vehicles whose maintenance costs have increased due to obsolescence.");
							bt_obsolete.pressed = show_obsolete_vehicles;
							bt_obsolete.add_listener(this);
							add_component(&bt_obsolete);
						}
					}
				}
				end_table();
			}
			end_table();
		}
		end_table();

		// tab
		add_component(&tabs);
		tabs.add_listener(this);
		new_component<gui_divider_t>();

		// A refused candidate is explained on its own full-width line above the
		// livery selector, so a long coupling explanation is not cut short by
		// the controls beside it.
		add_table(1,1)->set_margin(scr_size(D_MARGIN_LEFT,0), scr_size(D_MARGIN_RIGHT,0));
		if (depot_frame) {
			lb_candidate_notice.set_visible(false);
			lb_candidate_notice.init(SYSCOL_TEXT_STRONG, gui_label_t::left);
			lb_candidate_notice.set_rigid(true);
			add_component(&lb_candidate_notice);
		}
		end_table();
		// livery selector
		add_table(2,1)->set_margin(scr_size(D_MARGIN_LEFT,0), scr_size(D_MARGIN_RIGHT,0));
		if (depot_frame) {
			new_component<gui_fill_t>();
			// The three controls share one container so that they can all be
			// hidden together when no livery scheme is available: an empty
			// combobox draws its two arrows on top of each other.
			cont_livery.set_table_layout(3,1);
			cont_livery.set_margin(scr_size(0,0), scr_size(0,0));
			cont_livery.new_component<gui_label_t>("Livery scheme:");
			livery_selector.add_listener(this);
			cont_livery.add_component(&livery_selector);
			lb_livery_counter.set_rigid(true);
			lb_livery_counter.set_color(SYSCOL_LIVERY_SCHEME);
			lb_livery_counter.set_fixed_width(proportional_string_width("(888)"));
			cont_livery.add_component(&lb_livery_counter);
			add_component(&cont_livery);
		}
		end_table();

		add_component(&scroll_vspec);



		if (replace_frame != NULL) {
			// A replacement host supplies its own current Consist, cost preview
			// and warnings, so the arranger starts without its composition
			// summary and capacity pane. That keeps the vehicle list visible.
			// The summary is rigid in the depot layout; release that here so
			// its row does not keep the height while hidden.
			cont_convoi_spec.set_rigid(false);
			scrolly_convoi_capacity.set_rigid(false);
			cont_convoi_spec.set_visible(false);
			scrolly_convoi_capacity.set_visible(false);
		}

		const scr_coord     grid    = get_grid(way_type);
		const scr_coord_val grid_dx = grid.x>>1;

		scr_coord     placement    = get_placement(way_type);
		scr_coord_val placement_dx = grid.x>>2;
		placement.x = placement.x* get_base_tile_raster_width() / 64 + 2;
		placement.y = placement.y* get_base_tile_raster_width() / 64 + 2;

		const scr_coord_val scr_min_h = grid.y + gui_image_list_t::BORDER*2;
		scrolly_pas.set_min_height(scr_min_h);
		scrolly_pas2.set_min_height(scr_min_h);
		scrolly_electrics.set_min_height(scr_min_h);
		scrolly_locos.set_min_height(scr_min_h);
		scrolly_waggons.set_min_height(scr_min_h);
		set_size(get_min_size());
		gui_image_list_t* ilists[] = { &convoi, &pas, &pas2, &electrics, &locos, &waggons };
		for (uint32 i = 0; i < lengthof(ilists); i++) {
			gui_image_list_t* il = ilists[i];
			il->set_grid(scr_coord(i==0 ? grid.x - grid_dx:grid.x, grid.y));
			il->set_placement(scr_coord(placement.x - placement_dx, placement.y));
			il->set_player_nr(player_nr);
			il->add_listener(this);
			// only convoi list gets overlapping images
			placement_dx = 0;
			if (i>0) {
				il->set_max_width(size.w);
			}
		}
	}
}

void gui_convoy_assembler_t::update_tabs()
{
	gui_component_t *old_tab = tabs.get_aktives_tab();
	tabs.clear();

	bool one = false;



	// add only if there are any
	if(  !pas_vec.empty()  ) {
		tabs.add_tab(&scrolly_pas, translator::translate( get_passenger_name(way_type) ) );
		one = true;
	}
	if(  !pas2_vec.empty()  ) {
		tabs.add_tab(&scrolly_pas2, translator::translate( get_passenger2_name(way_type) ) );
		one = true;
	}

	// add only if there are any trolleybuses
	const uint16 shifter = 1 << vehicle_desc_t::electric;
	const bool correct_traction_type = (veh_action==va_sell) || !depot_frame || (shifter & depot_frame->get_depot()->get_traction_types());
	if(  !electrics_vec.empty() && correct_traction_type  ) {
		tabs.add_tab(&scrolly_electrics, translator::translate( get_electrics_name(way_type) ) );
		one = true;
	}

	// add, if waggons are there ...
	if(  !locos_vec.empty() || !waggons_vec.empty()  ) {
		tabs.add_tab(&scrolly_locos, translator::translate( get_zieher_name(way_type) ) );
		one = true;
	}

	// only add, if there are waggons
	if(  !waggons_vec.empty()  ) {
		tabs.add_tab(&scrolly_waggons, translator::translate( get_haenger_name(way_type) ) );
		one = true;
	}

	if(  !one  ) {
		// add passenger as default
		tabs.add_tab(&scrolly_pas, translator::translate( get_passenger_name(way_type) ) );
 	}

	// Look, if there is our old tab present again (otherwise it will be 0 by tabs.clear()).
	for(  uint8 i = 0;  i < tabs.get_count();  i++  ) {
		if(  old_tab == tabs.get_tab(i)  ) {
			// Found it!
			tabs.set_active_tab_index(i);
			break;
		}
	}

	// Update vehicle filter
	vehicle_filter.clear_elements();
	vehicle_filter.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("All"), SYSCOL_TEXT);
	vehicle_filter.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Relevant"), SYSCOL_TEXT);

	for(goods_desc_t const* const i : world()->get_goods_list()) {
		vehicle_filter.new_component<gui_scrolled_list_t::img_label_scrollitem_t>(translator::translate(i->get_name()), SYSCOL_TEXT, i->get_catg_symbol());
	}
	if (selected_filter > vehicle_filter.count_elements()) {
		selected_filter = VEHICLE_FILTER_RELEVANT;
	}
	vehicle_filter.set_selection(selected_filter);
}

// free memory: all the image_data_t



gui_convoy_assembler_t::~gui_convoy_assembler_t()
{
	clear_vectors();
}

void gui_convoy_assembler_t::clear_vectors()
{
	vehicle_map.clear();
	second_hand_map.clear();
	stock_map.clear();
	stock_signature = 0xFFFFFFFFu;
	// The rebuilt entries replace the vehicles behind the old selection, so
	// forget the cached selection as well.
	old_veh_type = NULL;
	old_vehicle = NULL;
	old_second_hand_listing = NULL;
	old_availability = 255;
	// `livery_scheme_indices` holds the schemes found for the vehicles in the
	// vehicle list; discard them with the vehicle vectors.
	livery_scheme_indices.clear();
	clear_ptr_vector(pas_vec);
	clear_ptr_vector(pas2_vec);
	clear_ptr_vector(electrics_vec);
	clear_ptr_vector(locos_vec);
	clear_ptr_vector(waggons_vec);
}


scr_coord gui_convoy_assembler_t::get_placement(waytype_t wt)
{
	if (wt==road_wt) {
		return scr_coord(-20,-25);
	}
	if (wt==water_wt) {
		return scr_coord(-1,-11);
	}
	if (wt==air_wt) {
		return scr_coord(-10,-23);
	}
	return scr_coord(-25,-28);
}

scr_coord gui_convoy_assembler_t::get_grid(waytype_t wt)
{
	scr_coord_val base = (wt == water_wt || wt == air_wt) ? 32 : 24;
	base = base * get_base_tile_raster_width() / 64;
	return scr_coord(base+4, base+4+VEHICLE_BAR_HEIGHT);
}

// Names for the tabs for different depot types, defaults to railway depots
const char * gui_convoy_assembler_t::get_passenger_name(waytype_t wt)
{
	if (wt==road_wt) {
		return "Bus_tab";
	}
	if (wt==water_wt) {
		return "Ferry_tab";
	}
	if (wt==air_wt) {
		return "Flug_tab";
	}
	return "Pas_tab";
}

const char * gui_convoy_assembler_t::get_passenger2_name(waytype_t wt)
{
	if (wt==track_wt || wt==tram_wt || wt==narrowgauge_wt) {
		return "Railcar_tab";
	}
	//if (wt==road_wt) {
	//	return "Bus_tab";
	//}
	return "Pas_tab"; // dummy
}

const char * gui_convoy_assembler_t::get_electrics_name(waytype_t wt)
{
	if (wt==road_wt) {
		return "TrolleyBus_tab";
	}
	return "Electrics_tab";
}

const char * gui_convoy_assembler_t::get_zieher_name(waytype_t wt)
{
	if (wt==road_wt) {
		return "LKW_tab";
	}
	if (wt==water_wt) {
		return "Schiff_tab";
	}
	if (wt==air_wt) {
		return "aircraft_tab";
	}
	return "Lokomotive_tab";
}

const char * gui_convoy_assembler_t::get_haenger_name(waytype_t wt)
{
	if (wt==road_wt) {
		return "Anhaenger_tab";
	}
	if (wt==water_wt) {
		return "Schleppkahn_tab";
	}
	return "Waggon_tab";
}


bool gui_convoy_assembler_t::action_triggered( gui_action_creator_t *comp,value_t p)
{
	if(comp != NULL) {	// message from outside!
		// image list selection here ...
		if (  comp == &convoi  ) {
			image_from_convoi_list( p.i );
		}
		else if(  comp == &pas  ) {
			image_from_storage_list(pas_vec[p.i]);
		}
		else if(  comp == &pas2  ) {
			image_from_storage_list(pas2_vec[p.i]);
		}
		else if(  comp == &electrics  ) {
			image_from_storage_list(electrics_vec[p.i]);
		}
		else if(  comp == &locos  ) {
			image_from_storage_list(locos_vec[p.i]);
		}
		else if(  comp == &waggons  ) {
			image_from_storage_list(waggons_vec[p.i]);
		}
		else if(  comp == &tabs  ) {
			// The active vehicle tab changed. Show the new tab's first
			// specification and let the host refit the list and specification
			// heights to the new content.
			set_default_spec();
			if (replace_frame != NULL) {
				replace_frame->update_data();
			}
		}
		// convoi filters
		else if(  comp == &bt_outdated  ) {
			show_outdated_vehicles = (show_outdated_vehicles == 0);
			bt_outdated.pressed = show_outdated_vehicles;
			build_vehicle_lists();
		}
		else if(  comp == &bt_obsolete  ) {
			show_obsolete_vehicles = (show_obsolete_vehicles == 0);
			bt_obsolete.pressed = show_obsolete_vehicles;
			build_vehicle_lists();
		}
		else if(  comp == &bt_show_all  ) {
			show_all = (show_all == 0);
			bt_show_all.pressed = show_all;
			build_vehicle_lists();
		}
		else if( comp == &bt_show_new ) {
			show_new = !show_new;
			bt_show_new.pressed = show_new;
			build_vehicle_lists();
		}
		else if( comp == &bt_show_second_hand ) {
			show_second_hand = !show_second_hand;
			bt_show_second_hand.pressed = show_second_hand;
			build_vehicle_lists();
		}
		else if(  comp == &name_filter_input  ) {
			build_vehicle_lists();
		}
		else if(comp == &action_selector) {
			sint32 selection = replace_frame&&(p.i == va_sell) ? va_upgrade : p.i;
			if ( selection < 0 ) {
				action_selector.set_selection(0);
				selection=0;
			}
			if(  (unsigned)(selection)<= va_upgrade) {
				veh_action=(unsigned)(selection);
				build_vehicle_lists();
			}
		}
		else if( comp==&vehicle_filter ) {
			selected_filter = vehicle_filter.get_selection();
			build_vehicle_lists();
		}
		else if( comp==&sort_by ) {
			build_vehicle_lists();
		}
		else if(  comp==&sort_order  ) {
			sort_reverse = !sort_reverse;
			sort_order.pressed = sort_reverse;
			build_vehicle_lists();
		}
		else if (comp == &bt_class_management)
		{
			convoihandle_t cnv;
			if (depot_frame)
			{
				cnv = depot_frame->get_convoy();
			}
			else if (replace_frame)
			{
				cnv = replace_frame->get_convoy();
			}
			if( cnv.is_bound() ){
				create_win({ 20, 20 }, new vehicle_class_manager_t(cnv), w_info, magic_class_manager + cnv.get_id());
				return true;
			}
			return false;

		}
		else if (comp == &livery_selector)
		{
			sint32 livery_selection = p.i;
			if (livery_selection < 0 || (uint32)livery_selection >= livery_scheme_indices.get_count())
			{
				livery_selector.set_selection(0);
				livery_selection = 0;
			}
			livery_scheme_index = livery_scheme_indices.empty() ? 0 : livery_scheme_indices[livery_selection];
			update_livery();
		}
		else
		{
			return false;
		}
	}
	return true;
}


image_id gui_convoy_assembler_t::get_latest_available_livery_image_id(const vehicle_desc_t *info)
{
	const uint16 month_now = world()->get_timeline_year_month();
	const livery_scheme_t* const scheme = world()->get_settings().get_livery_scheme(livery_scheme_index);
	if(scheme)
	{
		const char* livery = scheme->get_latest_available_livery(month_now, info);
		if(livery)
		{
			return info->get_base_image(livery);
		}
		else
		{
			for(uint32 j = 0; j < world()->get_settings().get_livery_schemes()->get_count(); j ++)
			{
				const livery_scheme_t* const new_scheme = world()->get_settings().get_livery_scheme(j);
				const char* new_livery = new_scheme->get_latest_available_livery(month_now, info);
				if(new_livery)
				{
					return info->get_base_image(new_livery);
				}
			}
			return info->get_base_image();
		}
	}
	return info->get_base_image();
}


int gui_convoy_assembler_t::remove_vehicle_at(uint8 nr, bool execute)
{
	if (!vehicles.get_count() || nr >= vehicles.get_count()) {
		dbg->fatal("gui_convoy_assembler_t::remove_vehicle_at()", "Invalid vehicle index");
	}

	int removed_count = 0;
	// Check backward connections first.
	const vehicle_desc_t *removed_veh = vehicles[nr];
	const vehicle_desc_t *last_veh = nr == 0 ? NULL : vehicles[nr-1];
	uint8 chk_nr = nr;
	uint32 removed_len = 0;
	uint32 removed_end = nr + 1;

	do {
		removed_veh = vehicles[chk_nr];
		if (execute) {
			vehicles.remove_at(chk_nr);
		}
		else {
			chk_nr++;
		}
		removed_count++;
		removed_len += removed_veh->get_length();
	}
	while (chk_nr < vehicles.get_count()
		&& removed_veh->get_basic_constraint_next()&vehicle_desc_t::intermediate_unique
		&& !vehicles[chk_nr]->can_follow(last_veh)
	);

	if (!execute) {
		removed_end = chk_nr;
	}

	// Check frontward connections
	if (nr > 0) {
		chk_nr = nr;
		while (chk_nr > 0 && vehicles[chk_nr - 1]->get_basic_constraint_next()&vehicle_desc_t::intermediate_unique) {
			const vehicle_desc_t *front_veh = vehicles[chk_nr - 1];
			chk_nr--;
			if (execute) {
				vehicles.remove_at(chk_nr);
			}
			removed_count++;
			removed_len += front_veh->get_length();
		}
	}

	if (!execute) {
		// update tile occupancy bar
		const uint32 total_vehicles = vehicles.get_count();
		uint8 new_last_veh_length = vehicles[total_vehicles - 1]->get_length();
		if (removed_end == total_vehicles) {
			new_last_veh_length = chk_nr > 0 ? vehicles[chk_nr - 1]->get_length() : 0;
		}
		tile_occupancy.set_new_veh_length(-(sint32)removed_len, false, new_last_veh_length);
	}

	return removed_count;
}


// add a single vehicle (helper function)
void gui_convoy_assembler_t::add_to_vehicle_list(const vehicle_desc_t *info)
{
	// Check if vehicle should be filtered
	const goods_desc_t *freight = info->get_freight_type();
	// Only filter when required and never filter engines
	if (selected_filter > 0 && info->get_total_capacity() > 0) {
		if (selected_filter == VEHICLE_FILTER_RELEVANT) {
			if(freight->get_catg_index() >= 3) {
				bool found = false;
				for(goods_desc_t const* const i : world()->get_goods_list()) {
					if (freight->get_catg_index() == i->get_catg_index()) {
						found = true;
						break;
					}
				}
				// If no current goods can be transported by this vehicle, don't display it
				if (!found) return;
			}

		}
		else if (selected_filter > VEHICLE_FILTER_RELEVANT) {
			// Filter on specific selected good
			uint32 goods_index = selected_filter - VEHICLE_FILTER_GOODS_OFFSET;
			if (goods_index < world()->get_goods_list().get_count()) {
				const goods_desc_t *selected_good = world()->get_goods_list()[goods_index];
				if (freight->get_catg_index() != selected_good->get_catg_index()) {
					return; // This vehicle can't transport the selected good
				}
			}
		}
	}

	if (livery_scheme_index >= world()->get_settings().get_livery_schemes()->get_count())
	{
		// To prevent errors when loading a game with fewer livery schemes than that just played.
		livery_scheme_index = 0;
	}

	gui_image_list_t::image_data_t* img_data = new gui_image_list_t::image_data_t(info->get_name(), get_latest_available_livery_image_id(info));



	// add reference to map
	vehicle_map.set(info, img_data);
	append_to_vehicle_tab(info, img_data);
}


vector_tpl<gui_image_list_t::image_data_t*> *gui_convoy_assembler_t::get_vehicle_tab(const vehicle_desc_t *info)
{
	// since they come "pre-sorted" for the vehiclebauer, we have to do nothing to keep them sorted
	if (info->get_freight_type() == goods_manager_t::passengers || info->get_freight_type() == goods_manager_t::mail) {
		// Distributing passenger and mail cars to three types of tabs.
		// A multi-mode vehicle goes to the general powered tab because it can
		// leave a non-electrified depot.
		if (info->get_traction_mode_count() > 1) {
			return &pas2_vec;
		}
		else if(info->get_engine_type() == vehicle_desc_t::electric) {
			return &electrics_vec;
		}
		else if ((info->get_waytype() == track_wt || info->get_waytype() == tram_wt || info->get_waytype() == narrowgauge_wt)
				&& (info->get_engine_type() != vehicle_desc_t::unknown && info->get_engine_type() != 255))
		{
			return &pas2_vec;
		}
		else {
			return &pas_vec;
		}
	}
	else if(info->get_power() > 0  || (info->get_total_capacity()==0  && (info->get_leader_count() > 0 || info->get_trailer_count() > 0)))
	{
		return &locos_vec;
	}
	else {
		return &waggons_vec;
	}
}


void gui_convoy_assembler_t::append_to_vehicle_tab(const vehicle_desc_t *info, gui_image_list_t::image_data_t *img_data)
{
	get_vehicle_tab(info)->append(img_data);
}


void gui_convoy_assembler_t::insert_vehicle_tab_entry(const vehicle_desc_t *info, gui_image_list_t::image_data_t *img_data)
{
	vector_tpl<gui_image_list_t::image_data_t*> *const tab = get_vehicle_tab(info);
	// Keep the second-hand listings next to the new entry of the same type. If
	// the new entry is not shown, append the listing to the end of the tab.
	for (uint32 i = tab->get_count(); i > 0; i--) {
		gui_image_list_t::image_data_t *const entry = (*tab)[i - 1];
		if (entry != img_data && entry->text != NULL && strcmp(entry->text, info->get_name()) == 0) {
			tab->insert_at(i, img_data);
			return;
		}
	}
	tab->append(img_data);
}


uint32 gui_convoy_assembler_t::calc_stock_signature() const
{
	uint32 signature = 2166136261u;
	const auto mix = [&signature](uint32 value) {
		signature = (signature ^ value) * 16777619u;
	};
	if (depot_frame != NULL) {
		for (vehicle_t *const v : depot_frame->get_depot()->get_vehicle_list()) {
			mix((uint32)(ptrdiff_t)v);
		}
	}
	return signature;
}


void gui_convoy_assembler_t::add_stock_to_vehicle_list()
{
	if (!show_new || depot_frame == NULL || (veh_action != va_append && veh_action != va_insert)) {
		return;
	}

	const vehicle_desc_t *veh = NULL;
	if (vehicles.get_count() > 0) {
		veh = (veh_action == va_insert) ? vehicles[0] : vehicles[vehicles.get_count() - 1];
	}

	vehicle_image_map stock_entries;
	for (vehicle_t *const v : depot_frame->get_depot()->get_vehicle_list()) {
		const vehicle_desc_t *const info = v->get_desc();
		if (info == NULL || !vehicle_matches_list_filter(info)) {
			continue;
		}
		if (!show_all) {
			if (veh_action == va_insert && (!info->can_lead(veh, v->is_reversed(), is_vehicle_reversed(0)) || (veh != NULL && !veh->can_follow(info, is_vehicle_reversed(0), v->is_reversed())))) {
				continue;
			}
			if (veh_action == va_append && (!info->can_follow(veh, v->is_reversed(), is_vehicle_reversed(last_index())) || (veh != NULL && !veh->can_lead(info, is_vehicle_reversed(last_index()), v->is_reversed())))) {
				continue;
			}
		}
		gui_image_list_t::image_data_t *img = stock_entries.get(info);
		if (img == NULL) {
			img = new gui_image_list_t::image_data_t(info->get_name(), v->get_base_image());
			img->count = 1;
			stock_entries.set(info, img);
			stock_map.set(img, v);
			insert_vehicle_tab_entry(info, img);
		}
		else {
			img->count++;
			vehicle_t *const representative = stock_map.get(img);
			if (representative == NULL || v->get_purchase_time() < representative->get_purchase_time()) {
				stock_map.set(img, v);
				img->image = v->get_base_image();
			}
		}
	}
}


bool gui_convoy_assembler_t::vehicle_matches_list_filter(const vehicle_desc_t *info) const
{
	if (info == NULL) {
		return false;
	}
	if (selected_filter > 0 && info->get_total_capacity() > 0) {
		const goods_desc_t *const freight = info->get_freight_type();
		if (selected_filter == VEHICLE_FILTER_RELEVANT) {
			if (freight->get_catg_index() >= 3) {
				bool found = false;
				for (goods_desc_t const* const i : world()->get_goods_list()) {
					if (freight->get_catg_index() == i->get_catg_index()) {
						found = true;
						break;
					}
				}
				if (!found) {
					return false;
				}
			}
		}
		else if (selected_filter > VEHICLE_FILTER_RELEVANT) {
			const uint32 goods_index = selected_filter - VEHICLE_FILTER_GOODS_OFFSET;
			if (goods_index < world()->get_goods_list().get_count()) {
				const goods_desc_t *const selected_good = world()->get_goods_list()[goods_index];
				if (freight->get_catg_index() != selected_good->get_catg_index()) {
					return false;
				}
			}
		}
	}

	return name_filter_value[0] == 0
		|| utf8caseutf8(info->get_name(), name_filter_value)
		|| utf8caseutf8(translator::translate(info->get_name()), name_filter_value);
}


void gui_convoy_assembler_t::add_second_hand_to_vehicle_list(second_hand_listing_t *listing)
{
	if (listing == NULL || listing->vehicle == NULL) {
		return;
	}
	const vehicle_desc_t *info = listing->vehicle->get_desc();
	if (info == NULL || !vehicle_matches_list_filter(info)) {
		return;
	}

	const vehicle_desc_t *veh = NULL;
	if (vehicles.get_count() > 0) {
		veh = (veh_action == va_insert) ? vehicles[0] : vehicles[vehicles.get_count() - 1];
	}
	// Use the selected vehicle for visibility, as the new-vehicle list does.
	// A tender listing therefore stays hidden where a new tender would be
	// hidden; the locomotive listing carries the coupled set.
	bool compatible = true;
	if (!show_all) {
		if (veh_action == va_insert) {
			compatible = info->can_lead(veh, listing->vehicle->is_reversed(), is_vehicle_reversed(0)) && (veh == NULL || veh->can_follow(info, is_vehicle_reversed(0), listing->vehicle->is_reversed()));
		}
		else if (veh_action == va_append) {
			compatible = info->can_follow(veh, listing->vehicle->is_reversed(), is_vehicle_reversed(last_index())) && (veh == NULL || veh->can_lead(info, is_vehicle_reversed(last_index()), listing->vehicle->is_reversed()));
		}
		else {
			return;
		}
	}
	if (!compatible) {
		return;
	}

	gui_image_list_t::image_data_t *img_data = new gui_image_list_t::image_data_t(info->get_name(), listing->vehicle->get_base_image());
	img_data->second_hand = true;
	second_hand_map.set(img_data, listing);
	insert_vehicle_tab_entry(info, img_data);
}



// add all current vehicles
void gui_convoy_assembler_t::build_vehicle_lists()
{
	if (vehicle_builder_t::get_info(way_type).empty()
		&& (!depot_frame || !show_second_hand || world()->get_second_hand_market() == NULL)) {
		// there are tracks etc. but now vehicles => do nothing
		// at least initialize some data
		stock_signature = calc_stock_signature();
		update_tabs();
		set_default_spec();
		// With no vehicle types to list, no livery scheme can supply a livery.
		cont_livery.set_visible(false);
		if (replace_frame != NULL)
		{
			replace_frame->update_data();
		}
		return;
	}
	clear_vectors();

	// we do not allow to built electric vehicle in a depot without electrification (way_electrified)



	const uint16 month_now = world()->get_timeline_year_month();
	vector_tpl<livery_scheme_t*>* schemes = world()->get_settings().get_livery_schemes();

	sort_by_action = sort_by.get_selection();
	vector_tpl<const vehicle_desc_t*> typ_list;

	if (!show_new && veh_action != va_sell) {
		// The New filter is off. Second-hand vehicles are added below.
	}
	else if(!show_all  &&  veh_action==va_sell && depot_frame) {
		// show only sellable vehicles
		for(vehicle_t* const v : depot_frame->get_depot()->get_vehicle_list()) {
			vehicle_desc_t const* const d = v->get_desc();
			typ_list.append(d);
		}
	}
	else {
		slist_tpl<vehicle_desc_t*> const& tmp_list = vehicle_builder_t::get_info(way_type, sort_by_action);
		for(slist_tpl<vehicle_desc_t*>::const_iterator itr = tmp_list.begin(); itr != tmp_list.end(); ++itr) {
			if( sort_reverse ) {
				typ_list.insert_at(0, *itr);
			}
			else {
				typ_list.append(*itr);
			}
		}
	}

	// use this to show only sellable vehicles
	if (!show_new && veh_action != va_sell) {
		// The New filter is off. Second-hand vehicles are added below.
	}
	else if(!show_all  &&  veh_action==va_sell && depot_frame) {
		// just list the one to sell
		for(vehicle_desc_t const* const info : typ_list) {
			if (vehicle_map.get(info)) continue;
			add_to_vehicle_list(info);
		}
	}
	else {
		// list only matching ones
		for(vehicle_desc_t const* const info : typ_list) {
			const vehicle_desc_t *veh = NULL;
			if(vehicles.get_count()>0) {
				veh = (veh_action == va_insert) ? vehicles[0] : vehicles[vehicles.get_count()-1];
			}

			// current vehicle
			if ((depot_frame && depot_frame->get_depot()->is_contained(info)) ||
				((way_electrified || info->has_non_electric_mode() || info->get_engine_type() != vehicle_desc_t::electric) &&
				(((!info->is_future(month_now)) && (!info->is_retired(month_now))) ||
					(info->is_retired(month_now) && (((show_obsolete_vehicles && info->is_obsolete(month_now)) ||
					(show_outdated_vehicles && (!info->is_obsolete(month_now)))))))))
			{
				// check if allowed
				bool append = true;
				bool upgradeable = true;
				// In single-type mode the assembler chooses one type, not a
				// position in a composition, so coupling compatibility with an
				// empty composition must not filter the list. Without this,
				// only head-capable types (those that can follow nothing) are
				// offered as replacement types.
				if(!show_all  &&  !single_type_mode)
				{
					if(veh_action == va_insert)
					{
						append = info->can_lead(veh)  &&  (veh==NULL  ||  veh->can_follow(info));
					}
					else if(veh_action == va_append)
					{
						append = info->can_follow(veh)  &&  (veh==NULL  ||  veh->can_lead(info));
					}
					if(veh_action == va_upgrade)
					{
						vector_tpl<const vehicle_desc_t*> vehicle_list;
						upgradeable = false;

						FOR(vector_tpl<const vehicle_desc_t*>, vehicle, vehicles)
						{
							vehicle_list.append(vehicle);
						}

						if(vehicle_list.get_count() < 1)
						{
							break;
						}

						FOR(vector_tpl<const vehicle_desc_t*>, vehicle, vehicle_list)
						{
							for(uint16 c = 0; c < vehicle->get_upgrades_count(); c++)
							{
								if(vehicle->get_upgrades(c) && (info == vehicle->get_upgrades(c)))
								{
									upgradeable = true;
								}
							}
						}
					}
					else
					{
						if(info->is_available_only_as_upgrade())
						{
							if(depot_frame && !depot_frame->get_depot()->find_oldest_newest(info, false))
							{
								append = false;
							}
							else if(replace_frame)
							{
								append = false;
								convoihandle_t cnv = replace_frame->get_convoy();
								if( cnv.is_bound() ) {
									const uint8 count = cnv->get_vehicle_count();
									for(uint8 i = 0; i < count; i++)
									{
										if(cnv->get_vehicle(i)->get_desc() == info)
										{
											append = true;
											break;
										}
									}
								}
							}
						}
					}
				}
				const bool correct_traction_type = veh_action == va_sell || (replace_frame && info->get_traction_type() & replace_frame->get_traction_types() ) || (depot_frame && (info->get_traction_type() & depot_frame->get_depot()->get_traction_types()));
				const weg_t* way = depot_frame ? world()->lookup(depot_frame->get_depot()->get_pos())->get_weg(depot_frame->get_depot()->get_waytype()) : NULL;
				const bool correct_way_constraint = !way || missing_way_constraints_t(info->get_way_constraints(), way->get_way_constraints()).check_next_tile();
				// A replacement host can reject types that it cannot use as the
				// single chosen type. This filters only the list of types to
				// choose from; a vehicle already in a composition is not
				// filtered here.
				const bool accepted_single_type = !(single_type_mode && replace_frame != NULL) || replace_frame->single_type_accepts(info);
				if(!correct_way_constraint || !accepted_single_type || (!correct_traction_type && (info->get_power() > 0 || (veh_action == va_insert && info->get_leader_count() == 1 && info->get_leader(0) && info->get_leader(0)->get_power() > 0))))
				{
					append = false;
				}
				if((append && (veh_action == va_append || veh_action == va_insert)) || (upgradeable &&  veh_action == va_upgrade) || (show_all && veh_action == va_sell))
				{
					if(  name_filter_value[0]==0  ||  (utf8caseutf8(info->get_name(), name_filter_value)  ||  utf8caseutf8(translator::translate(info->get_name()), name_filter_value))  ) {
						add_to_vehicle_list( info );
					}
				}
			}

			// check livery scheme and build the available livery scheme list
			if (info->get_livery_count()>0)
			{
				for (uint32 i = 0; i < schemes->get_count(); i++)
				{
					livery_scheme_t* scheme = schemes->get_element(i);
					if (scheme->is_available(month_now))
					{
						if(livery_scheme_indices.is_contained(i)){
							continue;
						}
						if (scheme->get_latest_available_livery(month_now, info)) {
							livery_scheme_indices.append(i);
							continue;
						}
					}
				}
			}
		}
		if (depot_frame) {
			livery_selector.clear_elements();
			std::sort(livery_scheme_indices.begin(), livery_scheme_indices.end()); // This function is acting very sluggish
			uint8 j=0;
			FORX(vector_tpl<uint16>, const& i, livery_scheme_indices, ++j) {
				livery_scheme_t* scheme = schemes->get_element(i);
				livery_selector.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(scheme->get_name()), SYSCOL_TEXT);
				if (i==livery_scheme_index) {
					livery_selector.set_selection(j);
				}
			}
			// An empty combobox draws its two arrows over one another, so hide
			// the whole row when there is no livery scheme to select.
			cont_livery.set_visible(!livery_scheme_indices.empty());
		}
	}
	// Loose vehicles already in the depot are shown as separate stock entries
	// beside the new entry of the same type. They are alternatives to buying
	// new, so they follow the New filter.
	add_stock_to_vehicle_list();

	// Second-hand vehicles are individual listings, so they are added after
	// the new and stock entries. They are only relevant while buying.
	if (show_second_hand && depot_frame && world()->get_second_hand_market() != NULL
		&& (veh_action == va_append || veh_action == va_insert))
	{
		const depot_t *const depot = depot_frame->get_depot();
		for (second_hand_listing_t *const listing : world()->get_second_hand_market()->get_listings())
		{
			if (listing->vehicle == NULL || listing->seller_nr == depot->get_owner_nr()
				|| world()->get_player(listing->seller_nr) == NULL)
			{
				continue;
			}
			const vehicle_desc_t *const info = listing->vehicle->get_desc();
			if (info == NULL || info->get_waytype() != depot->get_wegtyp())
			{
				continue;
			}
			if (!way_electrified && info->get_engine_type() == vehicle_desc_t::electric && !info->has_non_electric_mode())
			{
				continue;
			}
			if (info->get_power() > 0 && (info->get_traction_type() & depot->get_traction_types()) == 0)
			{
				continue;
			}
			const weg_t *const way = world()->lookup(depot->get_pos())->get_weg(depot->get_waytype());
			if (way != NULL && !missing_way_constraints_t(info->get_way_constraints(), way->get_way_constraints()).check_next_tile())
			{
				continue;
			}
			add_second_hand_to_vehicle_list(listing);
		}
	}

DBG_DEBUG("gui_convoy_assembler_t::build_vehicle_lists()", "finally %i passenger vehicle, %i  engines, %i good wagons", pas_vec.get_count(), locos_vec.get_count(), waggons_vec.get_count());



	stock_signature = calc_stock_signature();
	update_data();
	update_tabs();
	set_default_spec();
	if (replace_frame != NULL)
	{
		// The number of listed vehicles and the specification height may have
		// changed, so let the host refit its layout.
		replace_frame->update_data();
	}
}


void gui_convoy_assembler_t::set_default_spec()
{
	const vector_tpl<gui_image_list_t::image_data_t*> *veh_list = NULL;
	gui_component_t *const tab = tabs.get_aktives_tab();
	if (tab == &scrolly_pas) {
		veh_list = &pas_vec;
	}
	else if (tab == &scrolly_pas2) {
		veh_list = &pas2_vec;
	}
	else if (tab == &scrolly_electrics) {
		veh_list = &electrics_vec;
	}
	else if (tab == &scrolly_locos) {
		veh_list = &locos_vec;
	}
	else {
		veh_list = &waggons_vec;
	}

	if (veh_list != NULL && !veh_list->empty()) {
		gui_image_list_t::image_data_t *const first = (*veh_list)[0];
		second_hand_listing_t *const listing = second_hand_map.get(first);
		if (listing != NULL) {
			sint64 delivery = 0;
			sint64 coupled_cost = 0;
			uint8 coupled_count = 0;
			if (depot_frame != NULL) {
				delivery = listing->vehicle->calc_delivery_cost(listing->origin_depot, depot_frame->get_depot()->get_pos());
				get_second_hand_coupled_cost(listing, depot_frame->get_depot()->get_pos(), delivery, coupled_cost, coupled_count);
			}
			cont_vspec.set_vehicle(listing->vehicle->get_desc(), va_append, livery_scheme_index, listing->price, listing->vehicle->get_availability(), listing->vehicle, listing, delivery, coupled_cost, coupled_count);
		}
		else {
			vehicle_t *const stock = stock_map.get(first);
			if (stock != NULL) {
				cont_vspec.set_vehicle(stock->get_desc(), va_append, livery_scheme_index, stock->calc_sale_value(), stock->get_availability(), stock, NULL, 0, 0, 0, true);
			}
			else {
				cont_vspec.set_vehicle(vehicle_builder_t::get_info(first->text), va_append, livery_scheme_index);
			}
		}
	}
	else {
		cont_vspec.set_vehicle(NULL);
	}

	if (scroll_vspec.get_size().w > 0) {
		scroll_vspec.set_size(scroll_vspec.get_size());
	}
}


// Whether the vehicle at index in the composition being assembled is turned round. The composition
// is a list of descriptors, so the orientation is read from the depot's consist when the two lists
// agree; anything else is taken as not turned round.
bool gui_convoy_assembler_t::is_vehicle_reversed(uint8 index) const
{
	if (depot_frame == NULL)
	{
		return false;
	}
	const convoihandle_t cnv = depot_frame->get_convoy();
	if (!cnv.is_bound() || cnv->get_vehicle_count() != vehicles.get_count() || index >= cnv->get_vehicle_count())
	{
		return false;
	}
	return cnv->get_vehicle(index)->is_reversed();
}
void gui_convoy_assembler_t::update_convoi_staff()
{
	convoihandle_t cnv = depot_frame != NULL ? depot_frame->get_convoy() : convoihandle_t();
	uint32 totals[MAX_STAFF_TYPES] = {};
	bool per_consist[MAX_STAFF_TYPES] = {};
	uint32 headcount_total = 0;
	const sint32 monthyear = world()->get_timeline_year_month();
	cbuffer_t signature;
	if (cnv.is_bound())
	{
		signature.printf("%i,", (sint32)monthyear);
		for (uint16 k = 0; k < MAX_STAFF_TYPES; k++)
		{
			totals[k] = cnv->get_staff_count((uint8)k);
			per_consist[k] = totals[k] > 0 && cnv->get_consist_staff_count((uint8)k) == totals[k];
			headcount_total += totals[k];
			signature.printf("%u/%u,", totals[k], per_consist[k] ? 1 : 0);
		}
	}
	if (strcmp(signature.get_str(), staff_summary_signature.get_str()) == 0)
	{
		return;
	}
	staff_summary_signature.clear();
	staff_summary_signature.append(signature);
	if (convoi_spec_table != NULL)
	{
		for (gui_component_t *const comp : convoi_staff_components)
		{
			convoi_spec_table->remove_component(comp);
		}
	}
	convoi_staff_components.clear();
	if (convoi_spec_table == NULL)
	{
		return;
	}
	if (convoi_staff_total != NULL)
	{
		convoi_staff_total->buf().printf("%u", headcount_total);
		convoi_staff_total->update();
	}
	if (convoi_staff_cost_total != NULL)
	{
		const sint64 salaries = cnv.is_bound() ? cnv->get_salaries(100) : 0;
		convoi_staff_cost_total->buf().append_money((double)salaries / 100.0, translator::translate("/mon"));
		convoi_staff_cost_total->update();
	}
	if (!cnv.is_bound() || headcount_total == 0)
	{
		return;
	}
	const auto add_staff_component = [this](gui_component_t *const comp) {
		convoi_staff_components.append(comp);
	};
	for (uint16 k = 0; k < MAX_STAFF_TYPES; k++)
	{
		if (totals[k] == 0)
		{
			continue;
		}
		char key[32];
		snprintf(key, sizeof(key), "Staff type %i", (sint32)k);
		const char *const description = karte_t::get_staff_type_description((uint8)k);
		gui_table_cell_buf_t *const name = convoi_spec_table->new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
		add_staff_component(name);
		name->buf().append(translator::translate(key));
		if (description != NULL)
		{
			name->set_tooltip(description);
		}
		name->set_padding(scr_size(22, 2));
		name->update();
		gui_table_cell_buf_t *const count = convoi_spec_table->new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
		add_staff_component(count);
		count->buf().printf("%u", totals[k]);
		count->update();
		gui_table_cell_buf_t *const mark = convoi_spec_table->new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
		add_staff_component(mark);
		if (per_consist[k])
		{
			mark->buf().append(translator::translate("(per consist)"));
			mark->set_color(SYSCOL_TEXT_WEAK);
			mark->set_padding(scr_size(22, 2));
		}
		mark->update();
		const sint64 raw_this_type = (sint64)world()->get_staff_salary(monthyear, (uint8)k) * (sint64)totals[k];
		gui_table_cell_buf_t *const cost = convoi_spec_table->new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
		add_staff_component(cost);
		cost->buf().append_money((double)world()->calc_adjusted_monthly_figure(raw_this_type) / 100.0, translator::translate("/mon"));
		cost->update();
		// Fill the remaining two columns of the six-column summary row.
		for (uint8 empty_col = 0; empty_col < 2; empty_col++)
		{
			gui_table_cell_buf_t *const empty = convoi_spec_table->new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left);
			add_staff_component(empty);
		}
	}
}
void gui_convoy_assembler_t::update_convoi()
{
	uint16 highest_axle_load=0;
	uint32 total_power  = 0;
	uint32 total_force  = 0;
	sint64 total_cost   = 0;
	uint32 maint_per_km = 0;
	sint64 maint_per_month = 0;
	double way_wear_factor = 0.0;
	uint16 min_range = 0;
	uint32 max_replenishment_time = 0;
	bool has_ranged_vehicle = false;

	clear_ptr_vector( convoi_pics );
	if (depot_frame) {
		// convoy vehicles should reflect the currently applied livery scheme
		convoihandle_t cnv = depot_frame->get_convoy();
		if(  cnv.is_bound()  &&  cnv->get_vehicle_count() > 0  ) {
			for(  unsigned i=0;  i < cnv->get_vehicle_count();  i++  ) {
				vehicle_t& v = *cnv->get_vehicle(i);
				// UI TODO for v15: Since we can collect data on the degree of deterioration of the vehicle here, we may be able to utilize it.

				gui_image_list_t::image_data_t* img_data = new gui_image_list_t::image_data_t(v.get_desc()->get_name(), v.get_base_image() );
				convoi_pics.append(img_data);
			}
		}
	}

	const uint32 number_of_vehicles = vehicles.get_count();
	if (number_of_vehicles) {
		for(  unsigned i=0;  i < number_of_vehicles;  i++  ) {
			// just make sure, there is this vehicle also here!
			const vehicle_desc_t *info=vehicles[i];
			if(  vehicle_map.get( info ) == NULL  ) {
				add_to_vehicle_list( info );
			}

			if( replace_frame ) {
				bool vehicle_available = false;
				image_id image;
				convoihandle_t cnv = replace_frame->get_convoy();
				if( cnv.is_bound() ) {
					for(uint8 n = 0; n < cnv->get_vehicle_count(); n++)
					{
						if(cnv->get_vehicle(n)->get_desc() == info)
						{
							vehicle_available = true;
							image = info->get_base_image(cnv->get_vehicle(n)->get_current_livery());
							break;
						}
					}
				}
				if( !vehicle_available ) {
					const uint16 date = world()->get_timeline_year_month();
					image = vehicles[i]->get_base_image();
					if( const livery_scheme_t* const scheme = world()->get_settings().get_livery_scheme(livery_scheme_index) )
					{
						if( const char* livery = scheme->get_latest_available_livery(date, vehicles[i]) )
						{
							image = vehicles[i]->get_base_image(livery);
						}
						else
						{
							for(uint32 j = 0; j < world()->get_settings().get_livery_schemes()->get_count(); j++)
							{
								const livery_scheme_t* const new_scheme = world()->get_settings().get_livery_scheme(j);
								if( const char* new_livery = new_scheme->get_latest_available_livery(date, vehicles[i]) )
								{
									image = vehicles[i]->get_base_image(new_livery);
									break;
								}
							}
						}
					}
				}

				gui_image_list_t::image_data_t* img_data = new gui_image_list_t::image_data_t(info->get_name(), image);
				convoi_pics.append(img_data);
			}

			highest_axle_load = max(highest_axle_load, info->get_axle_load());
			total_cost      += info->get_value();
			total_power     += info->get_power();
			total_force     += info->get_tractive_effort();
			maint_per_km    += info->get_running_cost();
			maint_per_month += info->get_adjusted_monthly_fixed_cost();
			way_wear_factor += (double)info->get_way_wear_factor();

			const uint16 range = info->get_range();
			if (range > 0) {
				if (!has_ranged_vehicle || range < min_range) {
					min_range = range;
				}
				has_ranged_vehicle = true;
				max_replenishment_time = max(max_replenishment_time, info->get_replenishment_seconds());
			}
		}

		/* color bars for current convoi: */
		init_convoy_color_bars(&vehicles);

		// update cont_convoi_spec table
		potential_convoy_t convoy(vehicles);
		const vehicle_summary_t &vsum = convoy.get_vehicle_summary();
		const sint32 friction = convoy.get_current_friction();

		sint32 allowed_speed = vsum.max_speed;
		sint32 min_weight = vsum.weight;
		sint32 max_weight = vsum.weight + convoy.get_freight_summary().max_freight_weight;
		sint32 min_speed = convoy.calc_max_speed(weight_summary_t(max_weight, friction));
		sint32 max_speed = min_speed;

		if (way_type != water_wt && way_type != air_wt) {
			tile_occupancy.set_assembling_incomplete((convoi_pics[0]->lcolor == COL_YELLOW || convoi_pics[number_of_vehicles-1]->rcolor == COL_YELLOW) ? true : false);
			tile_occupancy.set_base_convoy_length( vsum.length, vehicles.get_element(number_of_vehicles-1)->get_length() );
		}

		lb_convoi_count.buf().append(number_of_vehicles,0);
		lb_convoi_count.set_color(number_of_vehicles==depot_t::get_max_convoy_length(way_type) ? COL_DANGER : SYSCOL_TEXT);
		lb_convoi_count.update();
		lb_convoi_tiles.buf().printf("%s %i",
			translator::translate("Station tiles:"), vsum.tiles);
		lb_convoi_tiles.update();

		if (depot_frame) {
			convoihandle_t cnv = depot_frame->get_convoy();
			if (cnv.is_bound())
			{
				sint64 disposal_value = 0;
				bool all_refund = true;
				for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
				{
					bool refund = false;
					disposal_value += depot_frame->get_depot()->get_disposal_value(cnv->get_vehicle(i), refund);
					if (!refund)
					{
						all_refund = false;
					}
				}
				depot_frame->set_resale_value(total_cost, disposal_value, all_refund);
			}
			else {
				depot_frame->set_resale_value();
			}
		}
		lb_convoi_cost.set_color(SYSCOL_TEXT);
		lb_convoi_cost.buf().append_money(total_cost / 100.0);
		lb_convoi_cost.update();

		lb_convoi_maintenance.buf().append_money((double)maint_per_km / 100.0, "/km, "); lb_convoi_maintenance.buf().append_money((double)maint_per_month / 100.0, translator::translate("/mon"));
		lb_convoi_maintenance.update();

		// speed
		//tooltip_convoi_speed.clear();
		PIXVAL col_convoi_speed = min_speed == 0 ? SYSCOL_TEXT_STRONG : SYSCOL_TEXT;
		img_alert_speed.set_visible(false);
		if (min_speed < allowed_speed && min_weight < max_weight && min_speed != 0) {
			uint8 steam_convoy = vehicles.get_element(0)->get_engine_type() == vehicle_desc_t::steam ? 1 : 0;
			if (min_speed < allowed_speed / 2) {
				if (skinverwaltung_t::alerts) {
					img_alert_speed.set_image(skinverwaltung_t::alerts->get_image_id(2 + steam_convoy));
					img_alert_speed.set_visible(true);
				}
				else {
					lb_convoi_speed.set_color(COL_LACK_OF_MONEY);
				}
			}
			else if (min_speed < allowed_speed && !steam_convoy) {
				if (skinverwaltung_t::alerts) {
					img_alert_speed.set_image(skinverwaltung_t::alerts->get_image_id(2));
					img_alert_speed.set_visible(true);
				}
				else {
					lb_convoi_speed.set_color(COL_INTEREST);
				}
			}
		}
		if (min_speed == 0)
		{
			if (convoy.get_starting_force() > 0)
			{
				lb_convoi_speed.buf().printf(" %d -", min_speed);
				//tooltip_convoi_speed.printf(" %d km/h @ %g t: ", min_speed, max_weight * 0.001f);
				//
				max_weight = convoy.calc_max_starting_weight(0);
				min_speed = convoy.calc_max_speed(weight_summary_t(max_weight, friction));
				//
				max_speed = allowed_speed;
				min_weight = convoy.calc_max_weight(0);
			}
		}
		else if (min_speed < allowed_speed && min_weight < max_weight)
		{
			max_speed = convoy.calc_max_speed(weight_summary_t(min_weight, friction));
			if (min_speed < max_speed)
			{
				if (max_speed == allowed_speed)
				{
					// Show max. weight that can be pulled with max. allowed speed
					min_weight = convoy.calc_max_weight(0);
				}
			}
		}
		if (min_speed == max_speed) {
			lb_convoi_speed.buf().printf(" %d km/h", min_speed);
		}
		else {
			lb_convoi_speed.buf().printf(translator::translate(" %d km/h (max. %d km/h)"), min_speed, max_speed);
		}
		lb_convoi_speed.set_color(col_convoi_speed);
		lb_convoi_speed.update();
		const sint32 tare_weight = vsum.weight;
		const sint32 laden_weight = vsum.weight + convoy.get_freight_summary().max_freight_weight;
		const double tare_time = convoy.calc_acceleration_time(weight_summary_t(tare_weight, friction), min_speed);
		const double laden_time = convoy.calc_acceleration_time(weight_summary_t(laden_weight, friction), min_speed);
		lb_convoi_accel_time.set_color(SYSCOL_TEXT);
		if (tare_time == 0.0) {
			lb_convoi_accel_time.buf().append(translator::translate("Unreachable"));
			lb_convoi_accel_time.set_color(COL_DANGER);
		}
		else if (tare_time == laden_time) {
			lb_convoi_accel_time.buf().printf(translator::translate("%.2f sec"), tare_time);
		}
		else {
			char tare_text[32];
			char laden_text[32];
			snprintf(tare_text, sizeof(tare_text), translator::translate("%.2f sec"), tare_time);
			if (laden_time == 0.0) {
				snprintf(laden_text, sizeof(laden_text), "%s", translator::translate("Unreachable"));
			}
			else {
				snprintf(laden_text, sizeof(laden_text), translator::translate("%.2f sec"), laden_time);
			}
			lb_convoi_accel_time.buf().printf("%s - %s", tare_text, laden_text);
		}
		lb_convoi_accel_time.update();

		// power
		img_alert_power.set_visible(false);
		if (!total_power) {
			if (skinverwaltung_t::alerts) {
				img_alert_power.set_visible(true);
			}
			else {
				lb_convoi_power.set_color(col_convoi_speed);
			}
		}
		else {
			lb_convoi_power.set_color(SYSCOL_TEXT);
		}
		lb_convoi_power.buf().printf("%4d kW, %d kN", total_power, total_force);
		lb_convoi_power.update();

		lb_convoi_brake_force.buf().printf("%4.2f kN", convoy.get_braking_force().to_double() / 1000.0);
		lb_convoi_brake_force.update();

		const sint32 brake_distance_min = convoy.calc_min_braking_distance(weight_summary_t(min_weight, friction), kmh2ms * max_speed).to_sint32();
		const sint32 brake_distance_max = convoy.calc_min_braking_distance(weight_summary_t(max_weight, friction), kmh2ms * max_speed).to_sint32();
		lb_convoi_brake_distance.buf().printf(
			brake_distance_min == brake_distance_max ? translator::translate("brakes from max. speed in %i m") : translator::translate("brakes from max. speed in %i - %i m"),
			brake_distance_min, brake_distance_max);
		lb_convoi_brake_distance.update();

		// weight
		sint32 total_min_weight = vsum.weight + convoy.get_freight_summary().min_freight_weight;
		sint32 total_max_weight = vsum.weight + convoy.get_freight_summary().max_freight_weight;

		// Adjust the number of digits for weight. High precision is required for early small convoys
		int digit = std::to_string(vsum.weight / 1000).length();
		int decimal_digit = 4 - digit > 0 ? 4 - digit : 0;
		lb_convoi_weight.buf().printf("%.*ft", decimal_digit, vsum.weight / 1000.0);
		lb_convoi_weight.buf().append(" ");
		if(  convoy.get_freight_summary().max_freight_weight>0  ) {
			if(convoy.get_freight_summary().min_freight_weight != convoy.get_freight_summary().max_freight_weight) {
				lb_convoi_weight.buf().printf(translator::translate("(%.*f-%.*ft laden)"), decimal_digit, total_min_weight / 1000.0, decimal_digit, total_max_weight / 1000.0 );
				lb_convoi_rolling_resistance.buf().printf("%.3fkN, %.3fkN, %.3fkN",
					convoy.calc_rolling_and_slope_force(weight_summary_t(vsum.weight, 0)).to_double() / 1000.0,
					convoy.calc_rolling_and_slope_force(weight_summary_t(total_min_weight, 0)).to_double() / 1000.0,
					convoy.calc_rolling_and_slope_force(weight_summary_t(total_max_weight, 0)).to_double() / 1000.0);
			}
			else {
				lb_convoi_weight.buf().printf(translator::translate("(%.*ft laden)"), decimal_digit, total_max_weight / 1000.0 );
				lb_convoi_rolling_resistance.buf().printf("%.3fkN, %.3fkN",
					convoy.calc_rolling_and_slope_force(weight_summary_t(vsum.weight, 0)).to_double() / 1000.0,
					convoy.calc_rolling_and_slope_force(weight_summary_t(total_max_weight, 0)).to_double() / 1000.0);
			}
		}
		else {
				lb_convoi_rolling_resistance.buf().printf("%.3fkN",
					convoy.calc_rolling_and_slope_force(weight_summary_t(vsum.weight, 0)).to_double() / 1000.0);
		}
		lb_convoi_weight.update();
		lb_convoi_rolling_resistance.update();

		if (has_ranged_vehicle) {
			const bool simplified_maintenance = world()->get_settings().get_simplified_maintenance();
			uint16 remaining_range = min_range;
			bool stored = false;
			sint64 replenishment_remaining = 0;
			if (depot_frame) {
				convoihandle_t cnv = depot_frame->get_convoy();
				if (cnv.is_bound()) {
					remaining_range = cnv->get_min_remaining_range();
					const uint32 replenishment_seconds = cnv->get_limiting_replenishment_time();
					if (cnv->get_state() == convoi_t::INITIAL && cnv->get_arrival_time() != WAIT_INFINITE && replenishment_seconds > 0) {
						stored = true;
						const sint64 required = world()->get_seconds_to_ticks(replenishment_seconds);
						const sint64 elapsed = world()->get_ticks() - cnv->get_arrival_time();
						replenishment_remaining = required > elapsed ? required - elapsed : 0;
					}
				}
			}
			lb_convoi_range.buf().printf("%u / %u km", remaining_range, min_range);
			if (simplified_maintenance) {
				lb_convoi_replenishment.buf().append("-");
			}
			else {
				char max_replenishment_text[32];
				world()->sprintf_time_secs(max_replenishment_text, sizeof(max_replenishment_text), max_replenishment_time);
				if (stored && replenishment_remaining > 0) {
					char remaining_text[64];
					world()->sprintf_ticks(remaining_text, sizeof(remaining_text), replenishment_remaining);
					lb_convoi_replenishment.buf().printf("%s (%s left)", max_replenishment_text, remaining_text);
				}
				else if (stored) {
					lb_convoi_replenishment.buf().printf("%s (%s)", max_replenishment_text, translator::translate("Ready"));
				}
				else {
					lb_convoi_replenishment.buf().printf("%s", max_replenishment_text);
				}
			}
		}
		else {
			lb_convoi_range.buf().append(translator::translate("unlimited"));
			lb_convoi_replenishment.buf().append("-");
		}
		lb_convoi_range.update();
		lb_convoi_replenishment.update();

		lb_convoi_axle_load.buf().printf("%d t", highest_axle_load);
		lb_convoi_axle_load.update();

		lb_convoi_way_wear.buf().printf("%.4f", way_wear_factor/10000.0);
		lb_convoi_way_wear.update();
		update_convoi_staff();
		cont_convoi.set_size(cont_convoi.get_min_size()); // Update the size when the number of vehicles changes
	}

	cont_convoi_capacity.set_size(cont_convoi_capacity.get_min_size());



	build_vehicle_lists();
}


void gui_convoy_assembler_t::update_data()
{
	const vehicle_desc_t *veh = NULL;

	if (vehicles.get_count()) {
		if(veh_action == va_insert) {
			veh = vehicles[0];
		} else if(veh_action == va_append) {
			veh = vehicles[vehicles.get_count()-1];
		}
	}

	const player_t *player = world()->get_active_player();
	const uint16 month_now = world()->get_timeline_year_month();

	for(auto const& i : vehicle_map) {
		vehicle_desc_t const* const    info = i.key;
		gui_image_list_t::image_data_t& img  = *i.value;

		PIXVAL ok_color = info->get_vehicle_status_color();



		img.count = 0;
		img.lcolor = ok_color;
		img.rcolor = ok_color;
		set_vehicle_bar_shape(&img, info);
		if (info->get_upgrades_count()) {
			img.has_upgrade = info->has_available_upgrade(month_now);
		}

		/*
		* color bars for current convoi:
		*  green/green	okay to append/insert
		*  red/red		cannot be appended/inserted
		*  green/yellow	append okay, cannot be end of train
		*  yellow/green	insert okay, cannot be start of train
		*  orange/orange - too expensive
		*  purple/purple available only as upgrade
		*  dark purple/dark purple cannot upgrade to this vehicle
		*/
		// In single-type mode a click chooses a type rather than a position,
		// so a type is not invalid merely because it cannot couple to the
		// (empty) composition. Marking it red here would also make it
		// unselectable in image_from_storage_list().
		if (!single_type_mode)
		{
			if(veh_action == va_insert) {
				if(!info->can_lead(veh, false, is_vehicle_reversed(0))  ||  (veh  &&  !veh->can_follow(info, is_vehicle_reversed(0), false))) {
					img.lcolor = COL_DANGER;
					img.rcolor = COL_DANGER;
				}
				else if(!info->can_follow(NULL)) {
					img.lcolor = COL_CAUTION;
				}
			}
			else if(veh_action == va_append) {
				if(!info->can_follow(veh, false, is_vehicle_reversed(last_index()))  ||  (veh  &&  !veh->can_lead(info, is_vehicle_reversed(last_index()), false))) {
					img.lcolor = COL_DANGER;
					img.rcolor = COL_DANGER;
				}
				else if(!info->can_lead(NULL)) {
					img.rcolor = COL_CAUTION;
				}
			}
		}
		if (veh_action != va_sell)
		{
			// Check whether too expensive
			// @author: jamespetts
			if(img.lcolor == ok_color || img.lcolor == COL_CAUTION)
			{
				// Only flag as too expensive that which could be purchased but for its price.
				if(veh_action != va_upgrade)
				{
					if(!player->can_afford(info->get_value()))
					{
						img.lcolor = COL_LACK_OF_MONEY;
						img.rcolor = COL_LACK_OF_MONEY;
					}
				}
				else
				{
					if(!player->can_afford(info->get_upgrade_price()))
					{
						img.lcolor = COL_LACK_OF_MONEY;
						img.rcolor = COL_LACK_OF_MONEY;
					}
				}
				if(depot_frame && (i.key->get_power() > 0 || (veh_action == va_insert && i.key->get_leader_count() == 1 && i.key->get_leader(0) && i.key->get_leader(0)->get_power() > 0)))
				{
					if(!(i.key->get_traction_type() & depot_frame->get_depot()->get_traction_types()))
					{
						// Do not allow purchasing of vehicle if depot is of the wrong type.
						img.lcolor = COL_DANGER;
						img.rcolor = COL_DANGER;
					}
				}
				const weg_t* way = depot_frame ? world()->lookup(depot_frame->get_depot()->get_pos())->get_weg(depot_frame->get_depot()->get_waytype()) : NULL;
				if (!way && depot_frame)
				{
					// Might be tram depot, using way no. 2.
					const grund_t* gr_depot = world()->lookup(depot_frame->get_depot()->get_pos());
					if (gr_depot)
					{
						way = gr_depot->get_weg_nr(0);
					}
				}
				if(way && !missing_way_constraints_t(i.key->get_way_constraints(), way->get_way_constraints()).check_next_tile())
				{
					// Do not allow purchasing of vehicle if depot is on an incompatible way.
					img.lcolor = COL_DANGER;
					img.rcolor = COL_DANGER;
				} //(highest_axle_load * 100) / weight_limit > 110)

				if(depot_frame &&
					(way &&
					((world()->get_settings().get_enforce_weight_limits() == 2
						&& world()->lookup(depot_frame->get_depot()->get_pos())->get_weg(depot_frame->get_depot()->get_waytype())
						&& i.key->get_axle_load() > world()->lookup(depot_frame->get_depot()->get_pos())->get_weg(depot_frame->get_depot()->get_waytype())->get_max_axle_load())
					|| (world()->get_settings().get_enforce_weight_limits() == 3
						&& (way->get_max_axle_load() > 0 && (i.key->get_axle_load() * 100) / way->get_max_axle_load() > 110)))))

				{
					// Indicate if vehicles are too heavy
					img.lcolor = COL_EXCEED_AXLE_LOAD_LIMIT;
					img.rcolor = COL_EXCEED_AXLE_LOAD_LIMIT;
				}
			}
		}
		else
		{
			// If selling, one cannot buy - mark all purchasable vehicles red.
			img.lcolor = COL_DANGER;
			img.rcolor = COL_DANGER;
		}

		if(veh_action == va_upgrade)
		{
			//Check whether there are any vehicles to upgrade
			img.lcolor = color_idx_to_rgb(COL_DARK_PURPLE);
			img.rcolor = color_idx_to_rgb(COL_DARK_PURPLE);
			vector_tpl<const vehicle_desc_t*> vehicle_list;

			for (auto vehicle : vehicles)
			{
				vehicle_list.append(vehicle);
			}

			for(auto vehicle : vehicles)
			{
				for(uint16 c = 0; c < vehicle->get_upgrades_count(); c++)
				{
					if(vehicle->get_upgrades(c) && (info == vehicle->get_upgrades(c)))
					{
						if(!player->can_afford(info->get_upgrade_price()))
						{
							img.lcolor = COL_LACK_OF_MONEY;
							img.rcolor = COL_LACK_OF_MONEY;
						}
						else
						{
							img.lcolor = COL_SAFETY;
							img.rcolor = COL_SAFETY;
						}
						if(replace_frame != NULL)
						{
							// If we are using the replacing window,
							// vehicle_list is the list of all vehicles in the current convoy.
							// vehicles is the list of the vehicles to replace them with.
							int upgradable_count = 0;

							for(auto vehicle_2 : vehicles)
							{
								for(uint16 k = 0; k < vehicle_2->get_upgrades_count(); k++)
								{
									if(vehicle_2->get_upgrades(k) && (vehicle_2->get_upgrades(k) == info))
									{
										// Counts the number of vehicles in the current convoy that can
										// upgrade to the currently selected vehicle.
										upgradable_count ++;
									}
								}
							}

							if(upgradable_count == 0)
							{
								//There are not enough vehicles left to upgrade.
								img.lcolor = color_idx_to_rgb(COL_DARK_PURPLE);
								img.rcolor = color_idx_to_rgb(COL_DARK_PURPLE);
							}
						}
					}
				}
			}
		}
		else
		{
			if(info->is_available_only_as_upgrade())
			{
				bool purple = false;
				if(depot_frame && !depot_frame->get_depot()->find_oldest_newest(info, false))
				{
						purple = true;
				}
				else if(replace_frame)
				{
					purple = true;
					convoihandle_t cnv = replace_frame->get_convoy();
					if( cnv.is_bound() ) {
						const uint8 count = cnv->get_vehicle_count();
						for(uint8 i = 0; i < count; i++)
						{
							if(cnv->get_vehicle(i)->get_desc() == info)
							{
								purple = false;
								break;
							}
						}
					}
				}
				if(purple)
				{
					img.lcolor = SYSCOL_UPGRADEABLE;
					img.rcolor = SYSCOL_UPGRADEABLE;
				}
			}
		}

DBG_DEBUG("gui_convoy_assembler_t::update_data()","current %s with colors %i,%i",info->get_name(),img.lcolor,img.rcolor);
	}

	for (auto const& i : stock_map) {
		gui_image_list_t::image_data_t& img = *i.key;
		vehicle_t *const v = i.value;
		if (v == NULL || v->get_desc() == NULL) {
			continue;
		}
		const vehicle_desc_t *const info = v->get_desc();
		img.lcolor = COL_SAFETY;
		img.rcolor = COL_SAFETY;
		set_vehicle_bar_shape(&img, info);

		const vehicle_desc_t *veh = NULL;
		if (vehicles.get_count() > 0) {
			veh = (veh_action == va_insert) ? vehicles[0] : vehicles[vehicles.get_count() - 1];
		}
		if (veh_action == va_insert && (!info->can_lead(veh, v->is_reversed(), is_vehicle_reversed(0)) || (veh != NULL && !veh->can_follow(info, is_vehicle_reversed(0), v->is_reversed())))) {
			img.lcolor = COL_DANGER;
			img.rcolor = COL_DANGER;
		}
		else if (veh_action == va_append && (!info->can_follow(veh, v->is_reversed(), is_vehicle_reversed(last_index())) || (veh != NULL && !veh->can_lead(info, is_vehicle_reversed(last_index()), v->is_reversed())))) {
			img.lcolor = COL_DANGER;
			img.rcolor = COL_DANGER;
		}

		if (depot_frame != NULL) {
			const weg_t *way = world()->lookup(depot_frame->get_depot()->get_pos())->get_weg(depot_frame->get_depot()->get_waytype());
			if (way != NULL && way->get_max_axle_load() > 0
				&& (info->get_axle_load() * 100) / way->get_max_axle_load()
					> (world()->get_settings().get_enforce_weight_limits() == 2 ? 100 : 110)
				&& world()->get_settings().get_enforce_weight_limits() >= 2) {
				img.lcolor = COL_EXCEED_AXLE_LOAD_LIMIT;
				img.rcolor = COL_EXCEED_AXLE_LOAD_LIMIT;
			}
		}
	}

	for (auto const& i : second_hand_map) {
		gui_image_list_t::image_data_t& img = *i.key;
		const second_hand_listing_t *const listing = i.value;
		if (listing == NULL || listing->vehicle == NULL) {
			continue;
		}
		const vehicle_desc_t *const info = listing->vehicle->get_desc();
		img.count = 0;
		img.lcolor = info->get_vehicle_status_color();
		img.rcolor = info->get_vehicle_status_color();
		set_vehicle_bar_shape(&img, info);

		slist_tpl<const vehicle_desc_t *> chain;
		get_compulsory_coupling_chain(info, chain);
		const vehicle_desc_t *const group_front = chain.get_count() > 0 ? chain.front() : info;
		const vehicle_desc_t *const group_rear = chain.get_count() > 0 ? chain.back() : info;

		const vehicle_desc_t *veh = NULL;
		if (vehicles.get_count() > 0) {
			veh = (veh_action == va_insert) ? vehicles[0] : vehicles[vehicles.get_count() - 1];
		}
		if ((veh_action == va_insert || veh_action == va_append)
			&& !second_hand_group_fits(group_front, group_rear, veh, veh_action == va_insert)) {
			img.lcolor = COL_DANGER;
			img.rcolor = COL_DANGER;
		}

		if (depot_frame != NULL && world()->get_second_hand_market() != NULL) {
			bool complete = false;
			const sint64 total = world()->get_second_hand_market()->get_coupled_purchase_cost(listing, depot_frame->get_depot()->get_pos(), complete);
			if (!complete) {
				img.lcolor = COL_DANGER;
				img.rcolor = COL_DANGER;
			}
			else if (!player->can_afford(total)) {
				img.lcolor = COL_LACK_OF_MONEY;
				img.rcolor = COL_LACK_OF_MONEY;
			}
		}

		if (depot_frame != NULL) {
			const weg_t *way = world()->lookup(depot_frame->get_depot()->get_pos())->get_weg(depot_frame->get_depot()->get_waytype());
			if (way != NULL && way->get_max_axle_load() > 0
				&& (info->get_axle_load() * 100) / way->get_max_axle_load()
					> (world()->get_settings().get_enforce_weight_limits() == 2 ? 100 : 110)
				&& world()->get_settings().get_enforce_weight_limits() >= 2) {
				img.lcolor = COL_EXCEED_AXLE_LOAD_LIMIT;
				img.rcolor = COL_EXCEED_AXLE_LOAD_LIMIT;
			}
		}
	}

	if (depot_frame)
	{
		if (veh_action == va_sell) {
			// The sell list has one entry per type; its count is the number of
			// that type in the depot.
			for (vehicle_t *const v : depot_frame->get_depot()->get_vehicle_list()) {
				gui_image_list_t::image_data_t *const imgdat = vehicle_map.get(v->get_desc());
				if (imgdat != NULL) {
					imgdat->count++;
					imgdat->lcolor = COL_SAFETY;
					imgdat->rcolor = COL_SAFETY;
				}
			}
		}
		capacity_info.set_convoy(depot_frame->get_depot()->get_convoi(depot_frame->get_icnv()));
	}
}


void gui_convoy_assembler_t::update_livery()
{
	for (auto const& i : vehicle_map) {
		vehicle_desc_t const* const info = i.key;
		if (info->get_livery_count()>1) {
			gui_image_list_t::image_data_t& img = *i.value;
			img.image = get_latest_available_livery_image_id(info);
		}
	}
}



void gui_convoy_assembler_t::set_selected_type(const vehicle_desc_t *desc)
{
	// Only the entries for newly purchasable types are in vehicle_map; the
	// stock and second-hand entries of the same type are separate list entries.
	for (auto const& i : vehicle_map) {
		i.value->selected = i.key == desc;
	}
}


void gui_convoy_assembler_t::image_from_storage_list(gui_image_list_t::image_data_t* image_data)
{
	if(  image_data->lcolor != COL_DANGER  &&  image_data->rcolor != COL_DANGER  ) {
		const convoihandle_t cnv = depot_frame ? depot_frame->get_depot()->get_convoi(depot_frame->get_icnv()) : replace_frame->get_convoy();

		uint32 added_count = 1;
		if (depot_frame != NULL) {
			const second_hand_listing_t *const listing = second_hand_map.get(image_data);
			const vehicle_t *const stock = stock_map.get(image_data);
			const vehicle_desc_t *const selected = listing != NULL && listing->vehicle != NULL
				? listing->vehicle->get_desc()
				: stock != NULL ? stock->get_desc() : NULL;
			if (selected != NULL) {
				slist_tpl<const vehicle_desc_t *> chain;
				get_compulsory_coupling_chain(selected, chain);
				added_count = chain.get_count() > 0 ? chain.get_count() : 1;
			}
		}

		if(  (veh_action==va_insert||veh_action==va_append) &&  cnv.is_bound()  ) {
			const uint32 length = vehicles.get_count() + added_count;
			if( length > depot_t::get_max_convoy_length(way_type) ) {
				// Do not add vehicles over maximum length.
				create_win(new news_img("Do not add vehicles over maximum length!"), w_time_delete, magic_none);
				return;
			}
		}

		// Can the action be executed?
		//   Dark orange = too expensive
		//   Purple = available only as upgrade
		//   Grey = too heavy
		if( image_data->rcolor == COL_EXCEED_AXLE_LOAD_LIMIT ||
			image_data->lcolor == COL_EXCEED_AXLE_LOAD_LIMIT ||
			image_data->rcolor == color_idx_to_rgb(COL_DARK_PURPLE) ||
			image_data->lcolor == color_idx_to_rgb(COL_DARK_PURPLE) ||
			image_data->rcolor == SYSCOL_UPGRADEABLE ||
			image_data->lcolor == SYSCOL_UPGRADEABLE )
		{
			return;
		}

		if (single_type_mode  &&  replace_frame != NULL) {
			// The host chooses one type rather than adding a vehicle. The same
			// depot list, filters, categories and specification pane are used.
			const vehicle_desc_t *const chosen = vehicle_builder_t::get_info(image_data->text);
			// A stale list entry can survive a host filter change; the host
			// must still accept the type before it becomes the chosen type.
			if (chosen != NULL && replace_frame->single_type_accepts(chosen)) {
				replace_frame->single_type_selected(chosen);
			}
			return;
		}

		if (depot_frame != NULL) {
			second_hand_listing_t *const listing = second_hand_map.get(image_data);
			if (listing != NULL) {
				if (image_data->lcolor == COL_LACK_OF_MONEY || image_data->rcolor == COL_LACK_OF_MONEY) {
					return;
				}
				cbuffer_t extra;
				extra.printf("%u,%c", listing->id, veh_action == va_insert ? 'i' : 'a');
				if (!cnv.is_bound()) {
					depot_frame->get_depot()->set_command_pending();
				}
				depot_frame->get_depot()->call_depot_tool('H', cnv, extra, livery_scheme_index);
				return;
			}

			vehicle_t *const stock = stock_map.get(image_data);
			if (stock != NULL) {
				if (image_data->lcolor == COL_LACK_OF_MONEY || image_data->rcolor == COL_LACK_OF_MONEY) {
					return;
				}
				if (!cnv.is_bound()) {
					depot_frame->get_depot()->set_command_pending();
				}
				// 'a' and 'i' reuse the oldest matching loose vehicle.
				depot_frame->get_depot()->call_depot_tool(veh_action == va_insert ? 'i' : 'a', cnv, image_data->text, livery_scheme_index);
				return;
			}
		}

		const vehicle_desc_t *info = vehicle_builder_t::get_info(image_data->text);



		if (depot_frame)
		{
			depot_t *depot = depot_frame->get_depot();
			if( !((image_data->lcolor == COL_LACK_OF_MONEY || image_data->rcolor == COL_LACK_OF_MONEY)
				&& veh_action != va_sell) )
			{
				if(  veh_action == va_sell  ) {
					depot->call_depot_tool( 's', convoihandle_t(), image_data->text, livery_scheme_index );
				}
				else {
					if(  !cnv.is_bound()  &&   !depot->get_owner()->is_locked()  ) {
						// adding new convoi, block depot actions until command executed
						// otherwise in multiplayer it's likely multiple convois get created
						// rather than one new convoi with multiple vehicles
						depot->set_command_pending();
					}
					if(veh_action != va_upgrade)
					{
						// The new-vehicle entry always buys new; the stock entry
						// uses 'a'/'i' to reuse an existing loose vehicle.
						depot->call_depot_tool( veh_action == va_insert ? 'I' : 'A', cnv, image_data->text, livery_scheme_index );
					}
					else
					{
						depot->call_depot_tool( 'u', cnv, image_data->text, livery_scheme_index );
					}
				}


			}
		}
		else {
			if (!((image_data->lcolor == COL_LACK_OF_MONEY || image_data->rcolor == COL_LACK_OF_MONEY)
				&& veh_action != va_sell))
			{
				if(veh_action == va_upgrade)
				{
					uint8 count;
					uint32 n = 0;
					for (const vehicle_desc_t *vehicle : vehicles)
					{
						(void)vehicle;
						count = vehicles[n]->get_upgrades_count();
						for(int i = 0; i < count; i++)
						{
							if(vehicles[n]->get_upgrades(i) == info)
							{
								vehicles.insert_at(n, info);
								vehicles.remove_at(n+1);
								update_convoi();
								return;
							}
						}
						n++;
					}
				}
				else
				{
					if(veh_action == va_insert)
					{
						vehicles.insert_at(0, info);
						slist_tpl<const vehicle_desc_t *>new_vehicle_info;
						const vehicle_desc_t *prev_veh = info;
						while (((prev_veh->get_leader_count() == 1 && prev_veh->get_leader(0) != NULL))
							&& !new_vehicle_info.is_contained(prev_veh->get_leader(0))) {
							prev_veh = prev_veh->get_leader(0);
							new_vehicle_info.insert(prev_veh);
							vehicles.insert_at(0, prev_veh);
						}
					}
					else if(veh_action == va_append)
					{
						vehicles.append(info);
						slist_tpl<const vehicle_desc_t *>new_vehicle_info;
						const vehicle_desc_t *next_veh = info;
						while (((next_veh->get_basic_constraint_next()&vehicle_desc_t::intermediate_unique))
							&& !new_vehicle_info.is_contained(next_veh->get_trailer(0))) {
							next_veh = next_veh->get_trailer(0);
							new_vehicle_info.insert(next_veh);
							vehicles.append(next_veh);
						}
					}
				}
				// No action for sell - not available in the replacer window.
			}
			update_convoi();
		}
	}
}


void gui_convoy_assembler_t::image_from_convoi_list(uint nr)
{
	if(depot_frame)
	{
		// We're in an actual depot.
		depot_t* depot;
		depot = depot_frame->get_depot();

		const convoihandle_t cnv = depot->get_convoi(depot_frame->get_icnv());
		if(  cnv.is_bound()  &&   nr < cnv->get_vehicle_count()  ) {
			// we remove all connected vehicles together!
			// find start
			unsigned start_nr = nr;
			while(  start_nr > 0  ) {
				start_nr--;
				const vehicle_desc_t *info = cnv->get_vehicle(start_nr)->get_desc();
				if(  info->get_trailer_count() != 1  ) {
					start_nr++;
					break;
				}
			}

			cbuffer_t start;
			start.append( start_nr );

			depot->call_depot_tool( 'r', cnv, start, livery_scheme_index );
		}
	}
	else
	{
		// We're in a replacer.
		remove_vehicle_at(nr);
		update_convoi();
	}
}



void gui_convoy_assembler_t::set_vehicle_bar_shape(gui_image_list_t::image_data_t *pic, const vehicle_desc_t *v)
{
	if (!v || !pic) {
		dbg->error("void gui_convoy_assembler_t::set_vehicle_bar_shape()", "pass the invalid parameter)");
		return;
	}
	pic->basic_coupling_constraint_prev = v->get_basic_constraint_prev();
	pic->basic_coupling_constraint_next = v->get_basic_constraint_next();
	pic->interactivity = v->get_interactivity();
}

/* color bars for current or upgraded convoi: */
void gui_convoy_assembler_t::init_convoy_color_bars(vector_tpl<const vehicle_desc_t *> *vehs)
{
	if (!vehs->get_count()) {
		dbg->error("void gui_convoy_assembler_t::init_convoy_color_bars()", "Convoy trying to initialize colorbar was null)");
		return;
	}

	const uint16 month_now = world()->get_timeline_year_month();
	uint32 i=0;
	// change green into blue for retired vehicles
	PIXVAL base_col = vehs->get_element(i)->get_vehicle_status_color();
	uint32 end = vehs->get_count();
	set_vehicle_bar_shape(convoi_pics[0], vehs->get_element(0));
	convoi_pics[0]->lcolor = vehs->get_element(0)->can_follow(NULL, is_vehicle_reversed(0)) ? base_col : COL_CAUTION;
	for (i = 1; i < end; i++) {
		base_col = vehs->get_element(i)->get_vehicle_status_color();
		convoi_pics[i-1]->rcolor = vehs->get_element(i-1)->can_lead(vehs->get_element(i), is_vehicle_reversed(i - 1), is_vehicle_reversed(i)) ?   base_col : COL_DANGER;
		convoi_pics[i]->lcolor   = vehs->get_element(i)->can_follow(vehs->get_element(i-1), is_vehicle_reversed(i), is_vehicle_reversed(i - 1)) ? base_col : COL_DANGER;
		set_vehicle_bar_shape(convoi_pics[i], vehs->get_element(i));
	}
	convoi_pics[i-1]->rcolor = vehs->get_element(i-1)->can_lead(NULL, is_vehicle_reversed(i - 1)) ? base_col : COL_CAUTION;
}


void gui_convoy_assembler_t::set_vehicles(convoihandle_t cnv)
{
	vehicles.clear();
	if (cnv.is_bound()) {
		for (uint8 i=0; i<cnv->get_vehicle_count(); i++) {
			vehicles.append(cnv->get_vehicle(i)->get_desc());
		}
		capacity_info.set_convoy(cnv);

		// check convoy livery
		if (depot_frame) {
			check_livery_scheme_index(cnv->get_livery_scheme_index());
		}
	}
	else {
		capacity_info.set_convoy(convoihandle_t());
	}
	update_convoi();
}


void gui_convoy_assembler_t::set_vehicles(const vector_tpl<const vehicle_desc_t *>* vv)
{
	vehicles.clear();
	vehicles.resize(vv->get_count());  // To save some memory
	for (uint16 i=0; i<vv->get_count(); ++i) {
		vehicles.append((*vv)[i]);
	}
	update_convoi();
}



bool gui_convoy_assembler_t::infowin_event(const event_t *ev)
{
	bool swallowed = gui_aligned_container_t::infowin_event(ev);

	//if(IS_LEFTCLICK(ev) &&  !action_selector.getroffen( ev->click_pos-16)) {
	//	// close combo box; we must do it ourselves, since the box does not recieve outside events ...
	//	action_selector.close_box();
	//	return true;
	//}

	if(  get_focus()==&name_filter_input  &&  (ev->ev_class == EVENT_KEYBOARD  ||  ev->ev_class == EVENT_STRING)  ) {
		build_vehicle_lists();
		return true;
	}

	return swallowed;
}

void gui_convoy_assembler_t::set_panel_width()
{
	// set width of image-lists
	gui_image_list_t* ilists[] = { &pas, &electrics, &locos, &waggons };
	for (uint32 i = 0; i < lengthof(ilists); i++) {
		gui_image_list_t* il = ilists[i];
		il->set_max_width(size.w);
	}
}


void gui_convoy_assembler_t::fit_spec_viewport(scr_coord_val available_height)
{
	// The specification pane takes the height of its current content plus a
	// modest margin. Everything else in the arranger except the vehicle list
	// keeps its minimum height. The vehicle list then takes the space that
	// remains, up to its full content height; when the content is taller than
	// the available space, the list keeps a one-row minimum height and scrolls
	// inside it.
	const scr_coord_val spec_current = scroll_vspec.get_min_size().h;
	const scr_coord_val tabs_current = tabs.get_min_size().h;
	const scr_coord_val fixed = max((scr_coord_val)0, get_min_size().h - spec_current - tabs_current);
	// The tab titles occupy one line above the list; the rest of the tab panel
	// height belongs to the vehicle list page.
	const scr_coord_val tab_row = LINESPACE + D_V_SPACE;
	const scr_coord_val one_row = get_grid(way_type).y + gui_image_list_t::BORDER * 2;
	const scr_coord_val spec_wanted = scroll_vspec.get_content_height() + D_MARGIN_BOTTOM;
	const scr_coord_val spec_available = max(available_height - fixed - tab_row - one_row,
		(scr_coord_val)(D_LABEL_HEIGHT * 4));
	const scr_coord_val spec_height = max(min(spec_wanted, spec_available),
		(scr_coord_val)(D_LABEL_HEIGHT * 4));
	scroll_vspec.set_fixed_height(spec_height);

	const scr_coord_val list_height = max(available_height - fixed - tab_row - spec_height, one_row);
	scrolly_pas.set_max_height(list_height);
	scrolly_pas2.set_max_height(list_height);
	scrolly_electrics.set_max_height(list_height);
	scrolly_locos.set_max_height(list_height);
	scrolly_waggons.set_max_height(list_height);
}


void gui_convoy_assembler_t::fit_spec_width()
{
	if (depot_frame == NULL)
	{
		return;
	}
	// The specification viewport does not scroll sideways, so a specification
	// wider than its client would be cut off at the window's edge.
	const scr_coord_val needed = scroll_vspec.get_min_size().w;
	const scr_coord_val client = scroll_vspec.get_client().get_size().w;
	if (client > 0 && needed > client)
	{
		depot_frame->grow_width(needed - client);
	}
}

void gui_convoy_assembler_t::draw(scr_coord offset)
{
	if (depot_frame==NULL && replace_frame==NULL) return;

	// A purchase or disposal changes the loose vehicle list. Rebuild the stock
	// entries before reading the hovered vehicle so the specification cannot
	// keep referring to a vehicle that has just left the depot.
	if (calc_stock_signature() != stock_signature) {
		build_vehicle_lists();
	}

	update_vehicle_info_text(pos+offset);



	const uint8 player_nr = depot_frame ? depot_frame->get_depot()->get_owner_nr() : replace_frame->get_player_nr();
	// show/hide [CONVOI]
	lb_makeup.set_visible(!vehicles.get_count() && (world()->get_active_player_nr()==player_nr));
	// A replacement host shows its own current Consist, cost preview and
	// warnings, and the vehicle list needs the space. The arranger's
	// composition summary and capacity pane duplicate that information and
	// push the vehicle list below the visible area, so only the depot window
	// shows them.
	const bool show_composition_summary = depot_frame != NULL && vehicles.get_count() > 0;
	cont_convoi_spec.set_visible(show_composition_summary);
	scrolly_convoi_capacity.set_visible(show_composition_summary);

	gui_aligned_container_t::draw(offset);
}


// Show, in the one notice row, why the hovered candidate cannot be added.
// Coupling refusal is reported before the axle-load limit because an
// incompatible entry keeps the danger colour that the axle-load test skips.
void gui_convoy_assembler_t::update_candidate_notice(const vehicle_desc_t *candidate, const vehicle_t *candidate_instance, bool axle_load_limited)
{
	cbuffer_t text;
	const bool insert = veh_action == va_insert;
	const vehicle_desc_t *neighbour = NULL;
	bool neighbour_reversed = false;
	if (!vehicles.empty())
	{
		const uint8 neighbour_index = insert ? 0 : (uint8)(vehicles.get_count() - 1);
		neighbour = vehicles[neighbour_index];
		neighbour_reversed = is_vehicle_reversed(neighbour_index);
	}
	const bool candidate_reversed = candidate_instance != NULL && candidate_instance->is_reversed();
	const bool refused = candidate != NULL
		&& (veh_action == va_insert || veh_action == va_append)
		&& (insert
			? !candidate->can_lead(neighbour, candidate_reversed, neighbour_reversed) || (neighbour != NULL && !neighbour->can_follow(candidate, neighbour_reversed, candidate_reversed))
			: !candidate->can_follow(neighbour, candidate_reversed, neighbour_reversed) || (neighbour != NULL && !neighbour->can_lead(candidate, neighbour_reversed, candidate_reversed)));
	if (refused && neighbour == NULL)
	{
		text.append(translator::translate(insert ? "Cannot be at the front of a consist" : "Cannot be at the rear of a consist"));
	}
	else if (refused)
	{
		// The faces in contact: an inserted candidate meets the first vehicle
		// with its rear face; an appended candidate meets the last vehicle
		// with its front face.
		const coupling_constraints_t &candidate_face = insert
			? candidate->get_rear_coupling_constraints()
			: candidate->get_front_coupling_constraints();
		const coupling_constraints_t &neighbour_face = insert
			? neighbour->get_front_coupling_constraints()
			: neighbour->get_rear_coupling_constraints();
		coupling_constraints_mask unmet = candidate_face.get_unmet_requires(neighbour_face);
		if (unmet == 0 && candidate_face.get_requires_any() != 0 && candidate_face.get_unmet_requires_any(neighbour_face) != 0)
		{
			unmet = candidate_face.get_requires_any();
		}
		if (unmet != 0)
		{
			cbuffer_t names;
			append_coupling_category_names(names, unmet);
			text.printf(translator::translate("Cannot couple: needs %s"), names.get_str());
		}
		else
		{
			coupling_constraints_mask unmet_neighbour = neighbour_face.get_unmet_requires(candidate_face);
			if (unmet_neighbour == 0 && neighbour_face.get_requires_any() != 0 && neighbour_face.get_unmet_requires_any(candidate_face) != 0)
			{
				unmet_neighbour = neighbour_face.get_requires_any();
			}
			if (unmet_neighbour != 0)
			{
				cbuffer_t names;
				append_coupling_category_names(names, unmet_neighbour);
				text.printf(translator::translate("Cannot couple: the adjacent vehicle needs %s"), names.get_str());
			}
			else
			{
				text.append(translator::translate("Cannot couple to this vehicle"));
			}
		}
	}
	else if (axle_load_limited)
	{
		text.append(translator::translate("too heavy"));
	}
	lb_candidate_notice.buf().clear();
	lb_candidate_notice.buf().append(text);
	lb_candidate_notice.update();
	lb_candidate_notice.set_visible(text.len() > 0);
	// The row was laid out while the message was empty, so the label keeps the
	// width of an empty label until the next layout. Widen it now, or the
	// message is drawn with an ellipsis.
	lb_candidate_notice.set_size(lb_candidate_notice.get_min_size());
	// The notice has a full window-width row, but a small window can still be
	// narrower than a long explanation, so the tooltip repeats the whole message.
	// The member buffer outlives the label until the next notice.
	candidate_notice_tooltip.clear();
	candidate_notice_tooltip.append(text);
	lb_candidate_notice.set_tooltip(text.len() > 0 ? candidate_notice_tooltip.get_str() : NULL);
}
void gui_convoy_assembler_t::update_vehicle_info_text(scr_coord pos)
{
	// unmark vehicle
	for(gui_image_list_t::image_data_t* const& iptr : convoi_pics) {
		iptr->count = 0;
	}

	// Find vehicle under mouse cursor
	gui_component_t const* const tab = tabs.get_aktives_tab();
	gui_image_list_t const* const lst =
		tab == &scrolly_pas       ? &pas       :
		tab == &scrolly_pas2      ? &pas2      :
		tab == &scrolly_electrics ? &electrics :
		tab == &scrolly_locos     ? &locos     :
		&waggons;
	const scr_coord mouse_pos = get_mouse_pos();

	//double resale_value = -1.0;
	const vehicle_desc_t *veh_type = NULL;
	bool new_vehicle_length_sb_force_zero = false;
	sint16 convoi_number = -1;
	uint16 selected_livery_index= livery_scheme_index;
	sint64 resale_value = SINT64_MAX_VALUE;
	uint8 availability = 255;
	const vehicle_t *vehicle = NULL;
	const second_hand_listing_t *second_hand_listing = NULL;
	bool is_stock = false;
	scr_coord relpos = scr_coord( 0, ((gui_scrollpane_t *)tabs.get_aktives_tab())->get_scroll_y() );
	int sel_index = lst->index_at(pos + tabs.get_pos() - relpos, mouse_pos.x, mouse_pos.y - tabs.get_required_size().h);

	int vehicle_fluctuation = 0;
	// init convoy/station tile count
	if (!vehicles.get_count()) {
		lb_convoi_count.update();
		lb_convoi_tiles.buf().printf("%s", translator::translate("Station tiles:"));
		lb_convoi_tiles.update();
		tile_occupancy.set_base_convoy_length(0,0);
	}

	if(  (sel_index != -1)  &&  (tabs.getroffen(get_mouse_pos() - pos)) ) {
		// cursor over a vehicle in the selection list
		const vector_tpl<gui_image_list_t::image_data_t*>& vec = (lst == &electrics ? electrics_vec : (lst == &pas ? pas_vec : (lst == &pas2 ? pas2_vec : (lst == &locos ? locos_vec : waggons_vec))));
		second_hand_listing = second_hand_map.get(vec[sel_index]);
		if (second_hand_listing != NULL) {
			veh_type = second_hand_listing->vehicle->get_desc();
			vehicle = second_hand_listing->vehicle;
			availability = vehicle->get_availability();
			resale_value = second_hand_listing->price;
		}
		else {
			vehicle_t *const stock = stock_map.get(vec[sel_index]);
			if (stock != NULL) {
				veh_type = stock->get_desc();
				vehicle = stock;
				availability = stock->get_availability();
				resale_value = stock->calc_sale_value();
				is_stock = true;
			}
			else {
				veh_type = vehicle_builder_t::get_info(vec[sel_index]->text);
			}
		}

		// Updated only if the selected vehicle changes
		if (veh_type != old_veh_type || second_hand_listing != old_second_hand_listing || vehicle != old_vehicle) {
			if(  vec[sel_index]->lcolor == COL_DANGER ||  veh_action == va_sell || veh_action == va_upgrade) {
				// don't show new_vehicle_length_sb when can't actually add the highlighted vehicle, or selling from inventory
				new_vehicle_length_sb_force_zero = true;
			}
			if (!is_stock && second_hand_listing == NULL && depot_frame && vec[sel_index]->count > 0) {
				resale_value = depot_frame->calc_sale_value(veh_type);
			}
			update_candidate_notice(veh_type, vehicle, vec[sel_index]->lcolor == COL_EXCEED_AXLE_LOAD_LIMIT);

			// update tile occupancy bar
			if (way_type != water_wt && way_type != air_wt) {
				new_vehicle_length = new_vehicle_length_sb_force_zero ? 0 : veh_type->get_length();
				uint8 auto_addition_length = 0;
				if (!new_vehicle_length_sb_force_zero) {
					if (second_hand_listing == NULL && !is_stock) {
						auto_addition_length = veh_type->calc_auto_connection_length(!(veh_action == va_insert));
						vehicle_fluctuation += veh_type->get_auto_connection_vehicle_count(!(veh_action == va_insert));
					}
					else {
						slist_tpl<const vehicle_desc_t *> chain;
						get_compulsory_coupling_chain(veh_type, chain);
						for (const vehicle_desc_t *const desc : chain) {
							if (desc != veh_type) {
								auto_addition_length += desc->get_length();
								vehicle_fluctuation++;
							}
						}
					}
					vehicle_fluctuation++;
					lb_convoi_count.set_visible(true);
				}

				if (vehicle_fluctuation + vehicles.get_count() <= depot_t::get_max_convoy_length(way_type)) {
					tile_occupancy.set_new_veh_length(new_vehicle_length + auto_addition_length, (veh_action == va_insert), new_vehicle_length_sb_force_zero ? 0xFFu : new_vehicle_length);
					if (!new_vehicle_length_sb_force_zero) {
						if (veh_action == va_append && auto_addition_length == 0) {
							tile_occupancy.set_assembling_incomplete(vec[sel_index]->rcolor == COL_YELLOW);
						}
						else if (veh_action == va_insert && auto_addition_length == 0) {
							tile_occupancy.set_assembling_incomplete(vec[sel_index]->lcolor == COL_YELLOW);
						}
						else {
							tile_occupancy.set_assembling_incomplete(false);
						}
					}
					else if(convoi_pics.get_count()){
						tile_occupancy.set_assembling_incomplete((convoi_pics[0]->lcolor == COL_YELLOW || convoi_pics[convoi_pics.get_count() - 1]->rcolor == COL_YELLOW));
					}
				}
			}

			// Search and focus on upgrade targets in convoy
			if (veh_action == va_upgrade && vec[sel_index]->lcolor == COL_SAFETY) {
				convoihandle_t cnv;
				if (depot_frame)
				{
					cnv = depot_frame->get_convoy();
				}
				else if (replace_frame)
				{
					cnv = replace_frame->get_convoy();
				}
				if (cnv.is_bound()) {
					vector_tpl<const vehicle_desc_t*> dummy_vehicles;
					bool found = false;
					for (uint8 i = 0; i < cnv->get_vehicle_count(); i++) {
						for (uint16 c = 0; c < cnv->get_vehicle(i)->get_desc()->get_upgrades_count(); c++)
						{
							if (veh_type == cnv->get_vehicle(i)->get_desc()->get_upgrades(c)) {
								convoi.set_focus(i);
								found = true;
								break;
							}
						}
						if (found) {
							// Forecast after upgrade.
							dummy_vehicles.clear();
							dummy_vehicles.append(veh_type);
							// forward
							bool continuous_upgrade=true;
							for (int j=i-1; j >= 0; j--) {
								bool found_auto_upgrade = false;
								if (dummy_vehicles[i-j-1]->get_leader_count() != 1 || dummy_vehicles[i-j-1]->get_leader(0) == NULL) {
									continuous_upgrade = false;
								}

								if(dummy_vehicles[i-j-1]->get_leader_count() == 1 && dummy_vehicles[i-j-1]->get_leader(0) != NULL && continuous_upgrade == true)
								{
									for (uint16 c = 0; c < cnv->get_vehicle(j)->get_desc()->get_upgrades_count(); c++)
									{
										if (dummy_vehicles[i-j-1]->get_leader(0) == cnv->get_vehicle(j)->get_desc()->get_upgrades(c)) {
											dummy_vehicles.insert_at(0, (dummy_vehicles[i-j-1]->get_leader(0)));
											found_auto_upgrade = true;
											break;
										}
									}
								}
								if( !found_auto_upgrade ) {
									dummy_vehicles.insert_at(0, (cnv->get_vehicle(j)->get_desc()));
								}
							}
							// backward
							continuous_upgrade = true;
							for (uint8 j = i+1; j < cnv->get_vehicle_count(); j++)
							{
								bool found_auto_upgrade = false;
								if (dummy_vehicles[j-1]->get_trailer_count() != 1 || dummy_vehicles[j-1]->get_trailer(0) == NULL) {
									continuous_upgrade = false;
								}
								if (dummy_vehicles[j-1]->get_trailer_count() == 1 && dummy_vehicles[j-1]->get_trailer(0) != NULL && continuous_upgrade == true)
								{
									for (uint16 c = 0; c < cnv->get_vehicle(j)->get_desc()->get_upgrades_count(); c++)
									{
										if (dummy_vehicles[j-1]->get_trailer(0) == cnv->get_vehicle(j)->get_desc()->get_upgrades(c)) {
											dummy_vehicles.append((dummy_vehicles[j-1]->get_trailer(0)));
											found_auto_upgrade = true;
											break;
										}
									}
								}
								if( !found_auto_upgrade ) {
									dummy_vehicles.append((cnv->get_vehicle(j)->get_desc()));
								}
							}
							break;
						}
					}
					if (found) {
						// Update color bars
						init_convoy_color_bars(&dummy_vehicles);

						uint8 upgrade_count = 0;
						for (uint8 i = 0; i < dummy_vehicles.get_count(); i++) {
							if(cnv->get_vehicle(i)->get_desc() != dummy_vehicles[i])
							{
								//convoi.set_focus(i);
								if (convoi_pics[i]->lcolor == COL_SAFETY) { convoi_pics[i]->lcolor = SYSCOL_UPGRADEABLE; }
								if (convoi_pics[i]->rcolor == COL_SAFETY) { convoi_pics[i]->rcolor = SYSCOL_UPGRADEABLE; }
								upgrade_count++;
							}
						}
						// display upgrade counter
						lb_convoi_count_fluctuation.buf().printf("(%hu)", (uint16)upgrade_count);
						lb_convoi_count_fluctuation.set_visible(true);
						lb_convoi_count_fluctuation.set_color(SYSCOL_UPGRADEABLE);
						lb_convoi_count_fluctuation.update();
					}
				}
			}
			else {
				convoi.set_focus(-1);
				if (vehicles.get_count()) {
					init_convoy_color_bars(&vehicles);
				}
			}
		}
	}
	else if (host_strip_hover_desc != NULL) {
		// cursor over a vehicle in the host's own preview strip
		lb_candidate_notice.set_visible(false);
		veh_type = host_strip_hover_desc;
		vehicle = host_strip_hover_vehicle;
		availability = host_strip_hover_availability;
		selected_livery_index = host_strip_hover_livery;
		resale_value = 0;
	}
	else {
		lb_candidate_notice.set_visible(false);
		// cursor over a vehicle in the convoi
		relpos = scr_coord(scrollx_convoi.get_scroll_x(), 0);

		//sel_index = convoi.index_at(pos, x, y);
		convoi_number = sel_index = convoi.index_at(pos - relpos + scrollx_convoi.get_pos(), mouse_pos.x, mouse_pos.y);
		if(  sel_index != -1  ) {
			if (depot_frame)
			{
				convoihandle_t cnv = depot_frame->get_convoy();
				if(cnv.is_bound())
				{
					veh_type = cnv->get_vehicle( sel_index )->get_desc();
					availability = cnv->get_vehicle( sel_index )->get_availability();
					vehicle = cnv->get_vehicle( sel_index );
					selected_livery_index = cnv->get_livery_scheme_index();

					// mark selected vehicle in convoi
					convoi_pics[convoi_number]->count = cnv->get_car_numbering(sel_index);

					// Updated only if the selected vehicle changes
					if (veh_type != old_veh_type) {
						bool refund = false;
						resale_value = depot_frame->get_depot()->get_disposal_value(cnv->get_vehicle(sel_index), refund);

						if (way_type != water_wt && way_type != air_wt) {
							if (cnv->get_vehicle_count() == 1) {
								// "Extra margin" needs to be removed
								tile_occupancy.set_new_veh_length(-(sint32)cnv->get_length(), false, 0);
								vehicle_fluctuation = -1;
							}
							else {
								// update tile occupancy bar
								const uint8 new_last_veh_length = (sel_index == cnv->get_vehicle_count()-1 && cnv->get_vehicle_count() > 1) ?
									cnv->get_vehicle(cnv->get_vehicle_count() - 2)->get_desc()->get_length() :
									cnv->get_vehicle(cnv->get_vehicle_count() - 1)->get_desc()->get_length();
								// check auto removal
								const uint8 removal_len = cnv->calc_auto_removal_length(sel_index) ? cnv->calc_auto_removal_length(sel_index) : veh_type->get_length();
								vehicle_fluctuation = 0 - cnv->get_auto_removal_vehicle_count(sel_index);
								// TODO: Auto continuous removal may have incorrect last vehicle length

								tile_occupancy.set_new_veh_length(-(sint32)removal_len, false, new_last_veh_length);
							}
							tile_occupancy.set_assembling_incomplete(false);
						}
					}
				}
				else {
					//resale_value = 0;
					vehicle_fluctuation = 0;
					veh_type = NULL;
					tile_occupancy.set_new_veh_length(0);
				}
			}
			else {
				veh_type =vehicles[sel_index];
				// update station tiles info
				if (way_type != water_wt && way_type != air_wt) {
					vehicle_fluctuation = -remove_vehicle_at(sel_index, false);
				}
			}

		}
	}

	if (veh_type == NULL && old_veh_type != NULL && (scroll_vspec.getroffen(mouse_pos - pos) || scroll_vspec.is_dragging())) {
		// Keep the shown specification while the pointer is over the
		// specification pane or its scrollbar, so the player can read it after
		// leaving the vehicle list.
		return;
	}
	if (veh_type != old_veh_type || availability != old_availability || vehicle != old_vehicle || second_hand_listing != old_second_hand_listing) {
		old_veh_type = veh_type;
		old_availability = availability;
		old_vehicle = vehicle;
		old_second_hand_listing = second_hand_listing;

		if( veh_type==NULL ) {
			// nothing select, initialize
			old_veh_type = NULL;
			new_vehicle_length = 0;
			lb_candidate_notice.set_visible(false);
			lb_livery_counter.set_visible(false);
			if (way_type != water_wt && way_type != air_wt) {
				tile_occupancy.set_new_veh_length(0);
				vehicle_fluctuation = 0;
				if (depot_frame || replace_frame)
				{
					if (convoi_pics.get_count())
					{
						tile_occupancy.set_assembling_incomplete((convoi_pics[0]->lcolor == COL_YELLOW || convoi_pics[convoi_pics.get_count()-1]->rcolor == COL_YELLOW) ? true : false);
					}
				}
			}
			convoi.set_focus(-1);
			if(  veh_action==va_upgrade  && vehicles.get_count() ) {
				init_convoy_color_bars(&vehicles);
			}
			cont_vspec.set_vehicle(NULL);
			// The specification is empty; shrink the pane to the legend and the
			// display-mode buttons.
			scroll_vspec.update_content_size();
		}
		else {
			// update vehicle text
			if (convoi_number!=-1 && (veh_action!=va_upgrade)) {
				const uint16 month_now = world()->get_timeline_year_month();
				if (veh_action == va_upgrade && veh_type->has_available_upgrade(month_now)) {
					cont_vspec.set_vehicle(veh_type, veh_action, selected_livery_index, 0, availability, vehicle); // upgrade mode
				}
				else {
					// show disposal or second-hand value
					cont_vspec.set_vehicle(veh_type, veh_action, selected_livery_index, resale_value, availability, vehicle);
				}
			}
			else {
				sint64 delivery = 0;
				sint64 coupled_cost = 0;
				uint8 coupled_count = 0;
				if (second_hand_listing != NULL && depot_frame != NULL) {
					delivery = second_hand_listing->vehicle->calc_delivery_cost(second_hand_listing->origin_depot, depot_frame->get_depot()->get_pos());
					get_second_hand_coupled_cost(second_hand_listing, depot_frame->get_depot()->get_pos(), delivery, coupled_cost, coupled_count);
				}
				cont_vspec.set_vehicle(veh_type, (veh_type->is_available_only_as_upgrade()&& veh_action!=va_sell) ? va_upgrade : veh_action, selected_livery_index, resale_value, availability, vehicle, second_hand_listing, delivery, coupled_cost, coupled_count, is_stock);
			}

			if (depot_frame) {
				if (veh_type->get_livery_count() > 0) {
					lb_livery_counter.buf().printf("(%i)", veh_type->get_available_livery_count(world()));
					lb_livery_counter.set_visible(true);
				}
				else {
					lb_livery_counter.set_visible(false);
				}
				lb_livery_counter.update();
			}
			// Recompute the pane's child size after the specification content
			// has been rebuilt, and widen the window when the specification is
			// wider than the pane.
			scroll_vspec.update_content_size();
			fit_spec_width();
		}
		if (way_type != water_wt && way_type != air_wt) {
			lb_convoi_count_fluctuation.set_visible(false);
			if(  vehicle_fluctuation!=0  &&  (vehicle_fluctuation+vehicles.get_count() <= depot_t::get_max_convoy_length(way_type))  ) {
				// vehicle number fluctuation counter
				lb_convoi_count_fluctuation.buf().printf("%s%i", vehicle_fluctuation > 0 ? "+" : "", vehicle_fluctuation);
				lb_convoi_count_fluctuation.set_color(vehicle_fluctuation > 0 ? SYSCOL_UP_TRIANGLE : SYSCOL_DOWN_TRIANGLE);
				lb_convoi_count_fluctuation.update();
				lb_convoi_count_fluctuation.set_visible(true);
			}
		}
	}
}


void gui_convoy_assembler_t::set_electrified( bool ele )
{
	if( way_electrified != ele )
	{
		way_electrified = ele;
		build_vehicle_lists();
	}
}


void gui_convoy_assembler_t::check_livery_scheme_index(uint16 test_index)
{
	bool found = false;
	if (test_index != UINT16_MAX && test_index != livery_scheme_index && livery_scheme_indices.is_contained(test_index)) {
		const uint32 sel = livery_scheme_indices.index_of(test_index);
		if( sel!=0xFFFFFFFFu ) {
			livery_scheme_index = test_index;
			livery_selector.set_selection(sel);
			update_livery();
			found = true;
		}
	}
	if (!found && depot_frame) {
		const uint32 fav_index = depot_frame->get_depot()->get_owner()->get_favorite_livery_scheme_index((uint8)simline_t::waytype_to_linetype(way_type));
		if (livery_scheme_index!=fav_index) {
			const uint32 sel = livery_scheme_indices.index_of(fav_index);
			if( sel!=0xFFFFFFFFu ) {
				livery_scheme_index = fav_index;
				livery_selector.set_selection(sel);
				update_livery();
			}
		}
	}
}


//#define VEHICLE_BAR_COLORS 9
/*
static const PIXVAL bar_colors[] =
{
	COL_SAFETY,
	COL_CAUTION,
	SYSCOL_OUT_OF_PRODUCTION,
	SYSCOL_OBSOLETE,
	COL_DANGER,
	COL_LACK_OF_MONEY,
	COL_EXCEED_AXLE_LOAD_LIMIT,
	SYSCOL_UPGRADEABLE,
	COL_UPGRADE_RESTRICTION
};*/

static const char bar_color_helptexts[][64] =
{
	"hlptxt_vh_normal_state",
	"need to connect vehicle",
	"out of production",
	"become obsolete",
	"cannot select",
	"lack of money",
	"axle weight is excessive",
	"appears only in upgrades",
	"cannot upgrade"
};

gui_vehicle_bar_legends_t::gui_vehicle_bar_legends_t()
{
	set_table_layout(1,0);
	set_spacing( scr_size(D_H_SPACE,2) );
	new_component<gui_margin_t>(0,LINESPACE);

	new_component<gui_label_t>("Vehicle bar shape legend:");
	add_table(6,0)->set_spacing( scr_size(D_H_SPACE,1) );
	{
		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_SAFETY)->set_flags(vehicle_desc_t::can_be_head, vehicle_desc_t::can_be_tail, 0);
		new_component<gui_label_t>("helptxt_one_direction", SYSCOL_TEXT_WEAK);
		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_SAFETY, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 2/*has_power*/);
		new_component<gui_label_t>("helptxt_powered_vehicle", SYSCOL_TEXT_WEAK);

		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_SAFETY)->set_flags(vehicle_desc_t::can_be_head, vehicle_desc_t::can_be_head|vehicle_desc_t::can_be_tail, 1);
		new_component<gui_label_t>("helptxt_cab_head", SYSCOL_TEXT_WEAK);
		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_SAFETY, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 0);
		new_component<gui_label_t>("helptxt_unpowered_vehicle", SYSCOL_TEXT_WEAK);

		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_SAFETY)->set_flags(vehicle_desc_t::can_be_tail, vehicle_desc_t::can_be_tail, 1);
		new_component<gui_label_t>("helptxt_can_be_at_rear", SYSCOL_TEXT_WEAK);
		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_image_t>(skinverwaltung_t::upgradable ? skinverwaltung_t::upgradable->get_image_id(1):IMG_EMPTY, 0, ALIGN_NONE, true);
		new_component<gui_label_t>("Upgrade available", skinverwaltung_t::upgradable ? SYSCOL_TEXT_WEAK : SYSCOL_UPGRADEABLE);

		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_SAFETY)->set_flags(0, 0, 0);
		new_component<gui_label_t>("helptxt_intermediate", SYSCOL_TEXT_WEAK);
		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_image_t>(skinverwaltung_t::upgradable ? skinverwaltung_t::upgradable->get_image_id(0):IMG_EMPTY, 0, ALIGN_NONE, true);
		new_component<gui_label_t>(world()->get_settings().get_show_future_vehicle_info() ? "Upgrade is not available yet" : "Upgrade will be available in the near future", SYSCOL_TEXT_WEAK)->set_visible(skinverwaltung_t::upgradable);
	}
	end_table();

	new_component<gui_divider_t>();



	add_table(6,0)->set_spacing( scr_size(D_H_SPACE,1) );
	{
		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_SAFETY, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 2/*has_power*/);
		new_component<gui_label_t>(bar_color_helptexts[0], SYSCOL_TEXT_WEAK);
		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_LACK_OF_MONEY, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 2/*has_power*/);
		new_component<gui_label_t>(bar_color_helptexts[5], SYSCOL_TEXT_WEAK);

		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_CAUTION, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 2/*has_power*/);
		new_component<gui_label_t>(bar_color_helptexts[1], SYSCOL_TEXT_WEAK);
		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_EXCEED_AXLE_LOAD_LIMIT, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 2/*has_power*/);
		new_component<gui_label_t>(bar_color_helptexts[6], SYSCOL_TEXT_WEAK);

		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(SYSCOL_OUT_OF_PRODUCTION, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 2/*has_power*/);
		new_component<gui_label_t>(bar_color_helptexts[2], SYSCOL_TEXT_WEAK);
		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(SYSCOL_UPGRADEABLE, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 2/*has_power*/);
		new_component<gui_label_t>(bar_color_helptexts[7], SYSCOL_TEXT_WEAK);

		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(SYSCOL_OBSOLETE, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 2/*has_power*/);
		new_component<gui_label_t>(bar_color_helptexts[3], SYSCOL_TEXT_WEAK);
		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_UPGRADE_RESTRICTION, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 2/*has_power*/);
		new_component<gui_label_t>(bar_color_helptexts[8], SYSCOL_TEXT_WEAK);

		new_component<gui_margin_t>(D_MARGIN_LEFT);
		new_component<gui_vehicle_bar_t>(COL_DANGER, scr_size(VEHICLE_BAR_HEIGHT*2-2, VEHICLE_BAR_HEIGHT))->set_flags(vehicle_desc_t::unknown_constraint, vehicle_desc_t::unknown_constraint, 2/*has_power*/);
		new_component<gui_label_t>(bar_color_helptexts[4], SYSCOL_TEXT_WEAK);
	}
	end_table();

	set_size(get_min_size());
}



gui_vehicle_type_grid_t::gui_vehicle_type_grid_t() :
	list(&pics),
	scroll(&list, false, true),
	scroll_spec(&spec)
{
	set_table_layout(1, 0);
	spec.set_compact_width(true);
	// Until the host sets a width, wrap the grid at half the default dialog
	// width so a long list does not form one very wide row.
	list.set_max_width(D_DEFAULT_WIDTH / 2);
	add_component(&scroll);
	add_component(&scroll_spec);
}


gui_vehicle_type_grid_t::~gui_vehicle_type_grid_t()
{
	clear_types();
}


void gui_vehicle_type_grid_t::clear_types()
{
	for (gui_image_list_t::image_data_t *const pic : pics) {
		delete pic;
	}
	pics.clear();
	types.clear();
	shown = NULL;
	spec.set_vehicle(NULL);
	scroll_spec.set_size(scroll_spec.get_size());
}


void gui_vehicle_type_grid_t::set_types(const vector_tpl<const vehicle_desc_t*> &new_types, waytype_t wt, sint8 player_nr)
{
	clear_types();

	const scr_coord grid = gui_convoy_assembler_t::get_grid(wt);
	scr_coord placement = gui_convoy_assembler_t::get_placement(wt);
	// Place the picture in its cell as the depot's vehicle lists do: scale the
	// placement to the raster width and move it half a cell to the left.
	placement.x = placement.x * get_base_tile_raster_width() / 64 + 2 - (grid.x >> 1);
	placement.y = placement.y * get_base_tile_raster_width() / 64 + 2;

	list.set_grid(grid);
	list.set_placement(placement);
	list.set_player_nr(player_nr);
	// The grid's minimum height is at most three rows; a longer list scrolls
	// inside the grid instead of making the host window taller.
	scroll.set_max_height(grid.y * 3 + gui_image_list_t::BORDER * 2);

	for (const vehicle_desc_t *const desc : new_types) {
		gui_image_list_t::image_data_t *const pic = new gui_image_list_t::image_data_t(desc->get_name(), desc->get_image_id(ribi_t::dir_southwest, goods_manager_t::none));
		const PIXVAL status_color = desc->get_vehicle_status_color();
		pic->lcolor = status_color;
		pic->rcolor = status_color;
		pics.append(pic);
		types.append(desc);
	}

	if (types.get_count() > 0) {
		shown = types[0];
		spec.set_vehicle(shown, gui_convoy_assembler_t::va_append, 0);
	}

	// The specification pane lives in a scroll pane; recompute its child size
	// and scrollbar visibility after the specification content has been rebuilt.
	scroll_spec.set_size(scroll_spec.get_size());
}


void gui_vehicle_type_grid_t::draw(scr_coord offset)
{
	// get_mouse_pos() returns screen coordinates. The offset and this
	// component's position give this component's screen position, and the
	// scroll pane reports the state of its viewport. index_at() expects the
	// screen position of the scroll pane less its scroll offsets, so that a
	// scrolled row maps to the picture drawn at that place.
	const scr_coord screen_pos = offset + pos;
	const scr_coord mouse_pos = get_mouse_pos();
	int index = -1;
	if (scroll.getroffen(mouse_pos - screen_pos)) {
		index = list.index_at(screen_pos + scroll.get_pos() - scr_coord(scroll.get_scroll_x(), scroll.get_scroll_y()), mouse_pos.x, mouse_pos.y);
	}

	// Keep the last shown type when the mouse leaves the grid, so moving to
	// the specification pane does not clear it.
	const vehicle_desc_t *const hovered = index >= 0 ? types[index] : shown;
	if (hovered != shown) {
		shown = hovered;
		spec.set_vehicle(shown, gui_convoy_assembler_t::va_append, 0);
		scroll_spec.set_size(scroll_spec.get_size());
	}

	gui_aligned_container_t::draw(offset);
}
