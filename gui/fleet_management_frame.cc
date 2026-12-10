/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "fleet_management_frame.h"

#include "../simworld.h"
#include "../simdepot.h"
#include "../simconvoi.h"
#include "../simline.h"
#include "../simmenu.h"
#include "../simtool.h"
#include "../simskin.h"
#include "../simunits.h"
#include "../display/simgraph.h"
#include "../bauer/vehikelbauer.h"
#include "../vehicle/vehicle.h"
#include "../descriptor/vehicle_desc.h"
#include "../descriptor/building_desc.h"
#include "../dataobj/translator.h"
#include "../dataobj/environment.h"
#include "../dataobj/loadsave.h"
#include "../dataobj/replace_data.h"
#include "../dataobj/consist_order_t.h"
#include "../dataobj/settings.h"
#include "../tpl/array_tpl.h"
#include "../utils/cbuffer_t.h"
#include "../utils/simstring.h"

#include "components/gui_scrolled_list.h"
#include "components/gui_image.h"

#define LABEL_COLUMNS 5
// Each table header cell adds 3 pixels of padding on each side. The row cells
// add the same amount to their fixed widths so that the two tables share one
// column geometry.
#define FLEET_HEADER_PADDING 6


/** A plain message box used for policy validation warnings. */
class fleet_policy_warning_t : public news_window
{
public:
	fleet_policy_warning_t(const char *text) : news_window(text, env_t::default_window_title_color) {}
};

// Column widths of the selected type's Fleet Item table: Where, Status, Age,
// Odometer, Since overhaul, Job.
static const scr_coord_val fleet_item_widths[6] = { 170, 90, 45, 75, 75, 65 };

// Column widths of the Lines tab summary table and its detail table.
static const scr_coord_val line_column_widths[5] = { 145, 55, 65, 55, 165 };
static const scr_coord_val line_detail_widths[8] = { 70, 160, 60, 80, 55, 55, 55, 60 };
static const scr_coord_val for_sale_widths[4] = { 60, 220, 100, 150 };
static const scr_coord_val recent_disposal_widths[7] = { 60, 180, 50, 90, 90, 140, 120 };

// Column titles of the Fleet tab type table, in column order. The order is the
// order used by fleet_row_t::set_cell for a Fleet Type row.
static const char *const fleet_column_titles[LABEL_COLUMNS] = {
	"Type", "Owned", "In service", "Attention", "Cost/month"
};

// Full names of the abbreviated Fleet tab column titles, used as tooltips.
static const char *const fleet_column_tooltips[LABEL_COLUMNS] = {
	"Type", "Owned", "In service", "Vehicles due for maintenance or an overhaul", "Monthly fixed cost"
};

// One width per count column of the Fleet tab type table, so that the header
// row and the type rows line up. Column zero is the flexible type name column.
// The widths are fixed rather than measured from the translated titles so that
// the table fits a normal game window in every language; the titles are short
// and each header carries its full name as a tooltip.
static scr_coord_val fleet_column_width(uint8 column)
{
	switch (column)
	{
		case 1: return 60; // Owned
		case 2: return 70; // In service
		case 3: return 90; // Needs attention
		case 4: return 90; // Cost/month
		default: return 44;
	}
}

// Add one left-aligned or right-aligned column header to a header row. The
// header keeps its text height and may take extra horizontal space.
static void add_fleet_header_cell(gui_aligned_container_t *row, const char *text, gui_label_t::align_t align)
{
	row->new_component<gui_table_header_t>(translator::translate(text), SYSCOL_TH_BACKGROUND_LEFT, align)->set_flexible(true, false);
}


static const waytype_t fleet_waytypes[] = {
	road_wt, track_wt, water_wt, monorail_wt, maglev_wt, tram_wt, narrowgauge_wt, air_wt
};

static const char *fleet_action_names[fleet_management_frame_t::max_actions] = {
	"Replace type...", "Cascade...", "Withdraw all", "Scrap all", "List all for sale",
	"Retire all", "Release to pool", "Mothball stored", "Overhaul due", "Send to depot",
	"Upgrade where possible"
};

// The actions that the Fleet tab places in its "More actions" selector. The
// three common actions are buttons; these are the rest of the eleven.
static const uint8 fleet_more_action_indices[] = { 1, 2, 4, 5, 6, 7, 8, 10 };

// One sentence for each policy, so that the Policies tab explains what the
// rule does instead of showing only its name.
static const char *const fleet_policy_descriptions[player_t::fleet_policy_count] = {
	"Sets the home depot of a due Consist to the least-busy suitable depot on its line.",
	"Chooses whether replacements use depot stock or new vehicles.",
	"Retires or replaces vehicles that pass the chosen age, mileage or availability limits.",
	"Chooses between an overhaul, an in-place upgrade and a replacement."
};

static const char *fleet_plan_action_names[5] = {
	"Replace", "Cascade", "Release to pool", "Retire to depot", "Keep"
};

static void add_fleet_type_options(gui_combobox_t &combo, const vehicle_desc_t *source, vector_tpl<const vehicle_desc_t*> &store,
	bool current_only = false, const char *keep_name = NULL, const char *first_item = "Nothing", const char *last_item = NULL)
{
	combo.clear_elements();
	store.clear();
	combo.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(first_item), SYSCOL_TEXT);
	const sint32 month = world()->get_current_month();
	const uint8 count = source != NULL ? 1 : (uint8)lengthof(fleet_waytypes);
	for (uint8 w = 0; w < count; w++)
	{
		const waytype_t wt = source != NULL ? source->get_waytype() : fleet_waytypes[w];
		for (const vehicle_desc_t *desc : vehicle_builder_t::get_info(wt))
		{
			if (desc == NULL  ||  desc->is_future(month))
			{
				continue;
			}
			// A policy chooses a type for future replacements, so an obsolete
			// type is useful only when it is already the saved choice.
			if (current_only  &&  desc->is_obsolete(month)
				&&  (keep_name == NULL  ||  strcmp(desc->get_name(), keep_name) != 0))
			{
				continue;
			}
			combo.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(desc->get_name()), SYSCOL_TEXT);
			store.append(desc);
		}
	}
	if (last_item != NULL)
	{
		combo.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(last_item), SYSCOL_TEXT);
	}
	combo.set_selection(0);
}

/** Width that shows every item of a fixed-content combo box without clipping. */
static scr_coord_val fleet_combo_width(const char *const *items, uint32 count, scr_coord_val minimum)
{
	scr_coord_val width = minimum;
	for (uint32 i = 0; i < count; i++)
	{
		width = max(width, (scr_coord_val)proportional_string_width(translator::translate(items[i]))
			+ 2 * D_ARROW_LEFT_WIDTH + 3 * D_H_SPACE);
	}
	return width;
}

static void add_fleet_line_options(gui_combobox_t &combo, vector_tpl<linehandle_t> &store, player_t *player, bool include_all, const char *first_item = NULL)
{
	combo.clear_elements();
	store.clear();
	if (first_item != NULL)
	{
		combo.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(first_item), SYSCOL_TEXT);
	}
	if (include_all)
	{
		combo.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("All lines"), SYSCOL_TEXT);
	}
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (cnv.is_bound()  &&  cnv->get_owner() == player  &&  cnv->get_line().is_bound()
			&&  !store.is_contained(cnv->get_line()))
		{
			store.append(cnv->get_line());
			combo.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(cnv->get_line()->get_name(), SYSCOL_TEXT);
		}
	}
	combo.set_selection(0);
}

static void add_depot_options_from(gui_combobox_t &combo, vector_tpl<depot_t*> &store, const vector_tpl<depot_t*> &candidates, bool include_none)
{
	combo.clear_elements();
	store.clear();
	if (include_none)
	{
		combo.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("No depot"), SYSCOL_TEXT);
	}
	for (depot_t *const dep : candidates)
	{
		store.append(dep);
		combo.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(dep->get_name(), SYSCOL_TEXT);
	}
	combo.set_selection(0);
}

static void add_fleet_depot_options(gui_combobox_t &combo, vector_tpl<depot_t*> &store, player_t *player, bool include_none)
{
	vector_tpl<depot_t*> candidates;
	for (depot_t *const dep : depot_t::get_depot_list())
	{
		if (dep->get_owner_nr() == player->get_player_nr())
		{
			candidates.append(dep);
		}
	}
	add_depot_options_from(combo, store, candidates, include_none);
}

fleet_row_t::fleet_row_t(uint8 columns) : column_count(min(columns, max_columns))
{
	set_table_layout(column_count, 1);
	set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE, 0));
}

void fleet_row_t::set_cell(uint8 column, const char *value, PIXVAL color)
{
	if (column >= column_count)
	{
		return;
	}
	labels[column].init(color);
	if (custom_widths != NULL  &&  column < custom_count)
	{
		labels[column].set_align(column >= 2  &&  column <= 4 ? gui_label_t::right : gui_label_t::left);
		labels[column].set_fixed_width(custom_widths[column] + FLEET_HEADER_PADDING);
	}
	else if (fleet_columns  &&  column > 0)
	{
		labels[column].set_align(gui_label_t::right);
		labels[column].set_fixed_width(fleet_column_width(column) + FLEET_HEADER_PADDING);
	}
	labels[column].buf().append(value);
	labels[column].update();
	add_component(&labels[column]);
	if (column == 0)
	{
		sort_text.append(value);
		sort_text.append("|");
	}
}

void fleet_row_t::set_name_cell(const char *name, image_id img, uint8 owner)
{
	labels[0].init(SYSCOL_TEXT);
	labels[0].buf().append(name);
	labels[0].update();
	labels[0].set_tooltip(name);
	if (fleet_columns)
	{
		scr_coord_val image_width = 0;
		if (img != IMG_EMPTY)
		{
			scr_coord_val x = 0, y = 0, w = 0, h = 0;
			display_get_base_image_offset(img, &x, &y, &w, &h);
			image_width = w + D_H_SPACE / 2;
		}
		labels[0].set_fixed_width(max((scr_coord_val)D_BUTTON_WIDTH, type_width + FLEET_HEADER_PADDING - image_width));
	}
	sort_text.append(name);
	sort_text.append("|");
	if (img != IMG_EMPTY)
	{
		gui_aligned_container_t *cell = add_table(2, 1);
		cell->set_spacing(scr_size(D_H_SPACE / 2, 0));
		cell->new_component<gui_image_t>(img, owner, ALIGN_CENTER_V, true);
		cell->add_component(&labels[0]);
		end_table();
	}
	else
	{
		add_component(&labels[0]);
	}
}

void fleet_row_t::set_cell(uint8 column, sint64 value, PIXVAL color)
{
	char number[64];
	if (value == 0)
	{
		strcpy(number, "-");
	}
	else
	{
		number_to_string(number, (double)value, 0);
	}
	set_cell(column, number, color);
}

// The ordering of the Fleet Status values follows the Fleet Status model:
// for sale, mothballed, under overhaul, in maintenance, replenishing,
// stored, laid over, in service.
static uint8 fleet_status_of(const vehicle_t *v)
{
	if (world()->get_second_hand_market() != NULL)
	{
		for (const second_hand_listing_t *listing : world()->get_second_hand_market()->get_listings())
		{
			if (listing->vehicle == v  &&  listing->seller_nr == v->get_owner_nr())
			{
				return 0;
			}
		}
	}
	if (v->get_is_mothballed())
	{
		return 1;
	}
	if (v->get_depot_job_type() == vehicle_t::depot_job_type_overhaul)
	{
		return 2;
	}
	if (v->get_depot_job_type() == vehicle_t::depot_job_type_maintenance  ||  v->get_depot_job_type() == vehicle_t::depot_job_type_unknown)
	{
		if (v->has_depot_job())
		{
			return 3;
		}
	}
	if (!v->has_depot_job()  &&  v->get_depot_release_time() > world()->get_ticks())
	{
		return 4;
	}
	const convoi_t *cnv = v->get_convoi();
	if (cnv != NULL)
	{
		switch (cnv->get_state())
		{
			case convoi_t::OVERHAUL: return 2;
			case convoi_t::MAINTENANCE: return 3;
			case convoi_t::REPLENISHING: return 4;
			case convoi_t::INITIAL: return 5;
			case convoi_t::LAYOVER:
			case convoi_t::AWAITING_TRIGGER:
			case convoi_t::AWAITING_RECOMBINATION: return 6;
			default: break;
		}
	}
	else
	{
		return 5;
	}
	return 7;
}

static const char *fleet_status_name(uint8 status)
{
	static const char *const names[fleet_management_frame_t::fleet_status_count] = {
		"For sale", "Mothballed", "Under overhaul", "In maintenance",
		"Replenishing", "Stored", "Laid over", "In service"
	};
	return translator::translate(names[status < fleet_management_frame_t::fleet_status_count ? status : 7]);
}

struct fleet_type_data_t
{
	const vehicle_desc_t *desc = NULL;
	uint16 count = 0;
	uint16 status[fleet_management_frame_t::fleet_status_count] = { 0 };
	uint16 due_maintenance = 0, due_overhaul = 0;
	sint64 fixed_cost = 0, value = 0;
	sint32 age_sum = 0;
	vector_tpl<vehicle_t *> vehicles;
	vector_tpl<linehandle_t> lines;
	vector_tpl<depot_t *> depots;
};

static void count_fleet_item(fleet_type_data_t &data, vehicle_t *v)
{
	data.count++;
	data.status[fleet_status_of(v)]++;
	data.fixed_cost += v->get_fixed_cost(world());
	data.value += v->get_desc()->get_value();
	data.age_sum += world()->get_current_month() - v->get_purchase_time();
	if (v->is_maintenance_needed()) data.due_maintenance++;
	if (v->is_overhaul_due()) data.due_overhaul++;
	data.vehicles.append(v);
}

// Collect every vehicle that the player owns, in the three places where the
// game keeps them.
static void collect_owned_vehicles(player_t *player, vector_tpl<vehicle_t*> &owned)
{
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (cnv.is_bound()  &&  cnv->get_owner() == player)
		{
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				owned.append(cnv->get_vehicle(i));
			}
		}
	}
	for (depot_t *const dep : depot_t::get_depot_list())
	{
		if (dep->get_owner_nr() == player->get_player_nr())
		{
			for (vehicle_t *const v : dep->get_vehicle_list())
			{
				owned.append(v);
			}
		}
	}
	if (world()->get_second_hand_market() != NULL)
	{
		for (const second_hand_listing_t *listing : world()->get_second_hand_market()->get_listings())
		{
			if (listing->seller_nr == player->get_player_nr()  &&  listing->vehicle != NULL)
			{
				owned.append(listing->vehicle);
			}
		}
	}
}

static fleet_type_data_t *find_fleet_type(vector_tpl<fleet_type_data_t> &types, const vehicle_desc_t *desc)
{
	for (uint32 t = 0; t < types.get_count(); t++)
	{
		if (types[t].desc == desc)
		{
			return &types[t];
		}
	}
	types.append(fleet_type_data_t());
	fleet_type_data_t *data = &types.back();
	data->desc = desc;
	return data;
}

// Collect every vehicle that the player owns, wherever it is, and group the
// vehicles by descriptor. The three sources are exclusive.
static void collect_fleet_types(player_t *player, vector_tpl<fleet_type_data_t> &types)
{
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player)
		{
			continue;
		}
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *v = cnv->get_vehicle(i);
			fleet_type_data_t *data = find_fleet_type(types, v->get_desc());
			count_fleet_item(*data, v);
			if (cnv->get_line().is_bound()  &&  !data->lines.is_contained(cnv->get_line()))
			{
				data->lines.append(cnv->get_line());
			}
		}
	}

	for (depot_t *const dep : depot_t::get_depot_list())
	{
		if (dep->get_owner_nr() != player->get_player_nr())
		{
			continue;
		}
		for (vehicle_t *const v : dep->get_vehicle_list())
		{
			fleet_type_data_t *data = find_fleet_type(types, v->get_desc());
			count_fleet_item(*data, v);
			if (!data->depots.is_contained(dep))
			{
				data->depots.append(dep);
			}
		}
	}

	if (world()->get_second_hand_market() != NULL)
	{
		for (const second_hand_listing_t *listing : world()->get_second_hand_market()->get_listings())
		{
			if (listing->seller_nr != player->get_player_nr()  ||  listing->vehicle == NULL)
			{
				continue;
			}
			vehicle_t *v = listing->vehicle;
			fleet_type_data_t *data = find_fleet_type(types, v->get_desc());
			count_fleet_item(*data, v);
			const grund_t *gr = world()->lookup(listing->origin_depot);
			if (gr != NULL  &&  gr->get_depot() != NULL  &&  !data->depots.is_contained(gr->get_depot()))
			{
				data->depots.append(gr->get_depot());
			}
		}
	}
}

struct fleet_cost_estimate_t
{
	sint64 purchase = 0;
	sint64 upgrade = 0;
	sint64 proceeds = 0;
	sint64 delivery = 0;
	sint64 fixed_delta = 0;

	sint64 net() const { return purchase + upgrade + delivery - proceeds; }
};

static fleet_cost_estimate_t estimate_recipe(player_t *player, const convoihandle_t &cnv,
	const vector_tpl<const vehicle_desc_t*> &recipe, bool retain, bool force_new, const koord3d &receiving)
{
	fleet_cost_estimate_t result;
	vector_tpl<bool> consumed;
	for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
	{
		consumed.append(false);
	}
	for (const vehicle_desc_t *target : recipe)
	{
		if (target == NULL)
		{
			continue;
		}
		bool matched = false;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			if (!consumed[i]  &&  cnv->get_vehicle(i)->get_desc() == target)
			{
				consumed[i] = true;
				matched = true;
				break;
			}
		}
		if (matched)
		{
			continue;
		}
		if (!retain)
		{
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				if (consumed[i])
				{
					continue;
				}
				const vehicle_desc_t *old = cnv->get_vehicle(i)->get_desc();
				for (uint8 u = 0; u < old->get_upgrades_count(); u++)
				{
					if (old->get_upgrades(u) == target)
					{
						const sint64 price = target->get_upgrade_price();
						result.upgrade += price;
						result.fixed_delta += target->get_fixed_cost(world()) - old->get_fixed_cost(world());
						consumed[i] = true;
						matched = true;
						break;
					}
				}
				if (matched)
				{
					break;
				}
			}
		}
		if (matched)
		{
			continue;
		}
		if (!force_new)
		{
			for (depot_t *const dep : depot_t::get_depot_list())
			{
				if (dep->get_owner_nr() == player->get_player_nr()  &&  dep->find_oldest_newest(target, true) != NULL)
				{
					matched = true;
					break;
				}
			}
		}
		if (matched)
		{
			continue;
		}
		result.purchase += target->get_value();
		result.fixed_delta += target->get_fixed_cost(world());
	}

	koord3d release = cnv->get_home_depot();
	if (release == koord3d::invalid  &&  cnv->get_schedule() != NULL)
	{
		for (const schedule_entry_t &entry : cnv->get_schedule()->entries)
		{
			const grund_t *gr = world()->lookup(entry.pos);
			if (gr != NULL  &&  gr->get_depot() != NULL)
			{
				release = entry.pos;
				break;
			}
		}
	}
	depot_t *receiving_depot = NULL;
	if (receiving != koord3d::invalid)
	{
		const grund_t *gr = world()->lookup(receiving);
		receiving_depot = gr != NULL ? gr->get_depot() : NULL;
	}
	for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
	{
		if (consumed[i])
		{
			continue;
		}
		vehicle_t *const old = cnv->get_vehicle(i);
		if (retain)
		{
			if (receiving_depot != NULL  &&  receiving_depot->get_owner_nr() == player->get_player_nr()
				&&  receiving_depot->is_suitable_for(old)  &&  receiving != release
				&&  player->can_afford(old->calc_delivery_cost(release, receiving)))
			{
				result.delivery += old->calc_delivery_cost(release, receiving);
			}
		}
		else
		{
			result.proceeds += old->calc_scrap_value();
			result.fixed_delta -= old->get_fixed_cost(world());
		}
	}
	return result;
}

static vector_tpl<const vehicle_desc_t*> build_type_recipe(const convoihandle_t &cnv,
	const vehicle_desc_t *source, const vehicle_desc_t *target)
{
	vector_tpl<const vehicle_desc_t*> recipe;
	for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
	{
		const vehicle_desc_t *desc = cnv->get_vehicle(i)->get_desc();
		if (source == NULL  ||  desc == source)
		{
			if (target != NULL)
			{
				recipe.append(target);
			}
		}
		else
		{
			recipe.append(desc);
		}
	}
	return recipe;
}

// The sum of the raw vehicle lengths of a descriptor list, the same total that
// convoi_t::get_length() reports for a running consist of those vehicles.
static uint32 desc_list_length(const vector_tpl<const vehicle_desc_t*> &descs)
{
	uint32 length = 0;
	for (const vehicle_desc_t *desc : descs)
	{
		length += desc->get_length();
	}
	return length;
}

// The station tiles a descriptor list occupies, by the same rule as
// convoi_t::get_tile_length(): every vehicle but the last counts its full
// length, and the last counts at least half a tile of margin.
static uint16 desc_list_tile_length(const vector_tpl<const vehicle_desc_t*> &descs)
{
	if (descs.empty())
	{
		return 0;
	}
	uint32 carunits = 0;
	for (uint32 i = 0; i < descs.get_count() - 1; i++)
	{
		carunits += descs[i]->get_length();
	}
	carunits += max(CARUNITS_PER_TILE / 2, descs[descs.get_count() - 1]->get_length());
	return (uint16)((carunits + CARUNITS_PER_TILE - 1) / CARUNITS_PER_TILE);
}

void send_fleet_action(player_t *player, uint8 action, const fleet_action_settings_t &settings)
{
	tool_t *tool = create_tool(TOOL_FLEET_ACTION | SIMPLE_TOOL);
	cbuffer_t param;
	param.printf("%u|%u|%s|%s|%u|%i,%i,%i|%u|%u|%u|%s|%s|%u|%s",
		action, player->get_player_nr(),
		settings.source != NULL ? settings.source->get_name() : "",
		settings.target != NULL ? settings.target->get_name() : "",
		settings.line_id,
		settings.depot_pos.x, settings.depot_pos.y, settings.depot_pos.z,
		settings.flags, settings.timing, settings.recipient_line, settings.extra,
		settings.target != NULL ? settings.target->get_name() : "", settings.convoy_id,
		settings.composition);
	tool->set_default_param(param);
	world()->set_tool(tool, player);
	delete tool;
}

/** Sends one policy definition, used by both the editor and the policy rows. */
static void send_policy_action(player_t *player, uint8 policy_nr, const player_t::fleet_policy_t &policy, const vehicle_desc_t *target)
{
	fleet_action_settings_t settings;
	settings.target = target;
	snprintf(settings.extra, lengthof(settings.extra),
		"%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
		policy_nr, policy.mode, policy.least_busy_depot, policy.prefer_new_stock,
		policy.retirement_type_months_enabled, policy.retirement_type_months,
		policy.service_maintenance, policy.service_overhaul, policy.service_any,
		policy.condition_availability, policy.availability_threshold,
		policy.condition_mileage, policy.mileage_threshold, policy.condition_any,
		policy.retirement_action, policy.overhaul_option, policy.automatic_confirmed);
	send_fleet_action(player, 11, settings);
}

fleet_policy_advice_t::fleet_policy_advice_t(const char *text, const fleet_plan_draft_t &draft) :
	news_window(text, env_t::default_window_title_color), draft(draft)
{
	set_table_layout(1, 0);
	if (!draft.convoys.empty())
	{
		bt_review.init(button_t::roundbox, "Review plan");
		bt_review.add_listener(this);
		add_component(&bt_review);
	}
	reset_min_windowsize();
}

bool fleet_policy_advice_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component != &bt_review)
	{
		return false;
	}
	create_win(new fleet_plan_frame_t(welt->get_active_player(), draft), w_info, magic_none);
	destroy_win(this);
	return true;
}

static fleet_plan_draft_t evaluate_policy(player_t *player, const player_t::fleet_policy_t &policy, uint8 policy_nr)
{
	fleet_plan_draft_t draft;
	draft.source = vehicle_builder_t::get_info(policy.target_type_name);
	draft.target = draft.source;
	const sint32 month = world()->get_current_month();
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player  ||  cnv->get_vehicle_count() == 0
			||  cnv->get_state() == convoi_t::INITIAL)
		{
			continue;
		}
		bool matched = false;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *const v = cnv->get_vehicle(i);
			if (v->has_depot_job())
			{
				continue;
			}
			bool type_group = true;
			if (policy.retirement_type_months_enabled)
			{
				const sint32 retire = v->get_desc()->get_retire_year_month();
				type_group = retire > 0  &&  retire - month <= policy.retirement_type_months;
			}
			const bool maintenance = v->is_maintenance_needed();
			const bool overhaul = v->is_overhaul_due();
			bool service_group = true;
			if (policy.service_maintenance  ||  policy.service_overhaul)
			{
				service_group = policy.service_any
					? (policy.service_maintenance && maintenance) || (policy.service_overhaul && overhaul)
					: (!policy.service_maintenance || maintenance) && (!policy.service_overhaul || overhaul);
			}
			const bool availability = v->get_availability() < policy.availability_threshold;
			const bool mileage = v->get_km_since_new() > policy.mileage_threshold;
			bool condition_group = true;
			if (policy.condition_availability  ||  policy.condition_mileage)
			{
				condition_group = policy.condition_any
					? (policy.condition_availability && availability) || (policy.condition_mileage && mileage)
					: (!policy.condition_availability || availability) && (!policy.condition_mileage || mileage);
			}
			if (type_group  &&  service_group  &&  condition_group)
			{
				matched = true;
				break;
			}
		}
		if (matched)
		{
			draft.convoys.append(cnv);
		}
	}
	draft.row_action = policy.retirement_action == player_t::fleet_policy_t::action_retire ? 3 : 0;
	snprintf(draft.reason, lengthof(draft.reason), "%s: %u Consists matched",
		translator::translate(player_t::fleet_policy_names[policy_nr]), draft.convoys.get_count());
	return draft;
}

void open_fleet_substitution(player_t *player, const vehicle_desc_t *source, uint32 convoy_id, uint16 line_id)
{
	if (player == NULL)
	{
		return;
	}
	fleet_action_settings_t settings;
	settings.source = source;
	settings.target = source;
	settings.convoy_id = convoy_id;
	settings.line_id = line_id;
	// The old replacement window coerced every new replacement to the manual
	// timing, so a Consist or line preset keeps that default: the replacement
	// waits for the next manual depot visit unless the player chooses another
	// timing.
	settings.timing = replace_data_t::manual;
	// The graphical substitution dialogue is the action window. It carries the
	// source Consist or line preset, so no Fleet Management window is opened.
	// A Consist or line preset opens the composition tab, which is the old
	// replacement window's whole-composition editing. The Fleet tab's
	// Replace type... action opens the type tab instead.
	create_win(scr_coord(0, 0), new fleet_replace_frame_t(player, 1, settings), w_info, magic_none, true);
}

void fleet_action_frame_t::init_traction_types()
{
	traction_types = 0;
	const waytype_t wt = source_cnv.is_bound()  &&  source_cnv->get_vehicle_count() > 0
		? source_cnv->front()->get_desc()->get_waytype()
		: settings.source != NULL ? settings.source->get_waytype() : road_wt;
	for (depot_t *const depot : depot_t::get_depot_list())
	{
		if (depot->get_owner_nr() == player->get_player_nr()  &&  depot->get_waytype() == wt)
		{
			traction_types |= depot->get_traction_types();
		}
	}
}

void fleet_action_frame_t::set_current_convoy()
{
	clear_ptr_vector(current_convoi_pics);
	if (!source_cnv.is_bound()  ||  source_cnv->get_vehicle_count() == 0)
	{
		return;
	}
	const uint8 vehicle_count = source_cnv->get_vehicle_count();
	array_tpl<vehicle_t*> veh_tmp_list;
	veh_tmp_list.resize(vehicle_count, NULL);
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		vehicle_t *dummy = vehicle_builder_t::build(koord3d(), world()->get_public_player(), NULL, source_cnv->get_vehicle(i)->get_desc());
		dummy->set_flag(obj_t::not_on_map);
		dummy->set_current_livery(source_cnv->get_vehicle(i)->get_current_livery());
		dummy->set_reversed(source_cnv->get_vehicle(i)->is_reversed());
		veh_tmp_list[i] = dummy;
	}
	if (source_cnv->is_reversed())
	{
		const bool reversable = convoi_t::get_terminal_shunt_mode(veh_tmp_list, vehicle_count) == convoi_t::change_direction;
		convoi_t::execute_reverse_order(veh_tmp_list, vehicle_count, reversable);
	}

	const uint16 month_now = world()->get_timeline_year_month();
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		const vehicle_desc_t *desc = veh_tmp_list[i]->get_desc();
		gui_image_list_t::image_data_t *img_data = new gui_image_list_t::image_data_t(desc->get_name(), veh_tmp_list[i]->get_base_image());
		current_convoi_pics.append(img_data);
		const PIXVAL base_col = (!desc->is_future(month_now)  &&  !desc->is_retired(month_now)) ? COL_SAFETY :
			(desc->is_obsolete(month_now) ? SYSCOL_OBSOLETE : SYSCOL_OUT_OF_PRODUCTION);
		if (i > 0)
		{
			const vehicle_desc_t *prev = veh_tmp_list[i - 1]->get_desc();
			current_convoi_pics[i - 1]->rcolor = prev->can_lead(desc) ? base_col : COL_DANGER;
			img_data->lcolor = desc->can_follow(prev) ? base_col : COL_DANGER;
		}
		else
		{
			img_data->lcolor = desc->can_follow(NULL) ? base_col : COL_CAUTION;
		}
		if (i == vehicle_count - 1)
		{
			img_data->rcolor = desc->can_lead(NULL) ? base_col : COL_CAUTION;
		}
		img_data->basic_coupling_constraint_prev = desc->get_basic_constraint_prev();
		img_data->basic_coupling_constraint_next = desc->get_basic_constraint_next();
		img_data->interactivity = desc->get_interactivity();
		if (desc->has_available_upgrade(month_now))
		{
			img_data->has_upgrade = 2;
		}
	}
	lb_vehicle_count.buf().printf("%s %u", translator::translate("Fahrzeuge:"), vehicle_count);
	lb_vehicle_count.update();
	lb_station_tiles.buf().printf("%s %u", translator::translate("Station tiles:"), source_cnv->get_tile_length());
	lb_station_tiles.update();
	for (uint32 i = 0; i < veh_tmp_list.get_count(); i++)
	{
		vehicle_t *const dummy = veh_tmp_list[i];
		world()->get_public_player()->book_vehicle_number(-1, dummy->get_desc()->get_waytype());
		world()->get_public_player()->book_new_vehicle(dummy->get_desc()->get_value(), koord::invalid, dummy->get_desc()->get_waytype());
		delete dummy;
	}
}

void fleet_action_frame_t::update_mode_visibility()
{
	const bool composition = cb_mode.get_selection() > 0;
	convoy_assembler.set_visible(composition);
	convoy_assembler_scroll.set_visible(composition);
	scrollx_convoi.set_visible(composition  &&  source_cnv.is_bound());
	lb_vehicle_count.set_visible(composition  &&  source_cnv.is_bound());
	lb_station_tiles.set_visible(composition  &&  source_cnv.is_bound());
	if (current_tile_bar != NULL)
	{
		current_tile_bar->set_visible(composition  &&  source_cnv.is_bound());
	}
	// The receiving depot and recipient line belong to a cascade step and to
	// release to pool. A plain substitution and the disposal, movement and
	// maintenance actions do not use them.
	const bool transfer = action == 1  ||  action == 6;
	if (lb_receiving_option != NULL)
	{
		lb_receiving_option->set_visible(transfer);
		cb_receiving.set_visible(transfer);
	}
	if (lb_recipient_option != NULL)
	{
		lb_recipient_option->set_visible(transfer);
		cb_recipient.set_visible(transfer);
	}
}

fleet_action_frame_t::~fleet_action_frame_t()
{
	clear_ptr_vector(current_convoi_pics);
}

fleet_action_frame_t::fleet_action_frame_t(player_t *player, uint8 action, const fleet_action_settings_t &settings) :
	gui_frame_t(translator::translate("Confirm fleet action"), player),
	player(player), action(action), settings(settings),
	convoy_assembler(this), convoy_assembler_scroll(&convoy_assembler, false, true), current_convoi(&current_convoi_pics), scrollx_convoi(&current_convoi)
{
	// The composition arranger needs one concrete source Consist for its
	// livery, coupling and upgrade displays.
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player
			||  (settings.convoy_id != 0 && cnv.get_id() != settings.convoy_id)
			||  (settings.line_id != 0 && (!cnv->get_line().is_bound() || cnv->get_line().get_id() != settings.line_id)))
		{
			continue;
		}
		bool matches = settings.source == NULL;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			if (cnv->get_vehicle(i)->get_desc() == settings.source)
			{
				matches = true;
				break;
			}
		}
		if (matches)
		{
			source_cnv = cnv;
			break;
		}
	}

	set_table_layout(1, 0);

	add_component(&lb_summary);
	lb_summary.buf().printf(translator::translate("%s on %s."),
		translator::translate(fleet_action_names[action < fleet_management_frame_t::max_actions ? action : 0]),
		settings.source != NULL ? translator::translate(settings.source->get_name()) : translator::translate("the whole Fleet"));
	lb_summary.update();

	gui_aligned_container_t *options = add_table(2, 0);
	options->set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	options->new_component<gui_label_t>(translator::translate("Mode"));
	options->add_component(&cb_mode);
	lb_target_option = options->new_component<gui_label_t>(translator::translate("Target type"));
	options->add_component(&cb_target);
	options->new_component<gui_label_t>(translator::translate("Line"));
	options->add_component(&cb_line);
	options->new_component<gui_label_t>(translator::translate("Depot"));
	options->add_component(&cb_depot);
	options->new_component<gui_label_t>(translator::translate("Timing"));
	options->add_component(&cb_timing);
	if (action == 1  ||  action == 6)
	{
		lb_receiving_option = options->new_component<gui_label_t>(translator::translate("Receiving depot"));
		options->add_component(&cb_receiving);
		lb_recipient_option = options->new_component<gui_label_t>(translator::translate("Recipient line"));
		options->add_component(&cb_recipient);
	}
	end_table();

	// One width for every selector keeps the option table compact and stops
	// the combo boxes from stretching the window.
	gui_combobox_t *const selectors[] = { &cb_mode, &cb_target, &cb_line, &cb_depot, &cb_timing, &cb_receiving, &cb_recipient };
	for (gui_combobox_t *const selector : selectors)
	{
		selector->set_width_fixed(true);
		selector->set_size(scr_size(D_BUTTON_WIDTH * 2, D_EDIT_HEIGHT));
	}

	static const char *const mode_names[3] = { "By type", "By composition", "Line composition" };
	for (uint8 i = 0; i < 3; i++)
	{
		cb_mode.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(mode_names[i]), SYSCOL_TEXT);
	}
	cb_mode.set_selection(0);

	add_fleet_type_options(cb_target, settings.source, target_types);
	if (settings.target != NULL)
	{
		for (uint32 i = 0; i < target_types.get_count(); i++)
		{
			if (target_types[i] == settings.target)
			{
				cb_target.set_selection(i + 1);
				break;
			}
		}
	}
	add_fleet_line_options(cb_line, lines, player, true);
	if (settings.line_id != 0)
	{
		for (uint32 i = 0; i < lines.get_count(); i++)
		{
			if (lines[i].get_id() == settings.line_id)
			{
				cb_line.set_selection(i + 1);
				break;
			}
		}
	}
	add_fleet_depot_options(cb_depot, depots, player, true);
	if (settings.depot_pos != koord3d::invalid)
	{
		for (uint32 i = 0; i < depots.get_count(); i++)
		{
			if (depots[i]->get_pos() == settings.depot_pos)
			{
				cb_depot.set_selection(i + 1);
				break;
			}
		}
	}
	add_fleet_depot_options(cb_receiving, depots, player, true);
	add_fleet_line_options(cb_recipient, lines, player, false);

	cb_timing.clear_elements();
	static const char *const timing_names[5] = {
		"Immediately", "Manual (at next depot visit)", "On maintenance", "On overhaul", "On replenishment"
	};
	for (uint8 i = 0; i < 5; i++)
	{
		cb_timing.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(timing_names[i]), SYSCOL_TEXT);
	}
	cb_timing.set_selection(settings.timing == replace_data_t::immediate ? 0
		: settings.timing == replace_data_t::manual ? 1
		: settings.timing == replace_data_t::on_overhaul ? 3
		: settings.timing == replace_data_t::on_replenish ? 4 : 2);
	if (world()->get_settings().get_simplified_maintenance())
	{
		cb_timing.disable();
		cb_timing.set_tooltip(translator::translate("Disabled in simplified maintenance mode."));
	}

	bt_retain.init(button_t::square_automatic, translator::translate("Retain in depot"), scr_coord(0, 0), scr_size(200, D_BUTTON_HEIGHT));
	bt_retain.pressed = (settings.flags & fleet_flag_retain) != 0;
	bt_retain.set_tooltip(translator::translate("Keep removed vehicles in the depot for a later step"));
	bt_force_new.init(button_t::square_automatic, translator::translate("Buy new instead of using stock"));
	bt_force_new.pressed = (settings.flags & fleet_flag_force_new) != 0;
	bt_force_new.set_tooltip(translator::translate("Leave matching loose vehicles unused"));
	bt_home_depot.init(button_t::square_automatic, translator::translate("Use home depot"));
	bt_home_depot.pressed = (settings.flags & fleet_flag_home_depot) != 0;

	// The current Consist is drawn above the composition arranger.
	if (source_cnv.is_bound()  &&  source_cnv->get_vehicle_count() > 0)
	{
		current_convoi.set_max_rows(1);
		scr_coord grid = gui_convoy_assembler_t::get_grid(source_cnv->front()->get_waytype());
		grid.x = grid.x >> 1;
		grid.y = (grid.y * 3) >> 2;
		current_convoi.set_grid(grid);
		current_convoi.set_player_nr(player->get_player_nr());
		scrollx_convoi.set_maximize(true);
		scrollx_convoi.set_component(&current_convoi);
		add_component(&scrollx_convoi);
		set_current_convoy();
		gui_aligned_container_t *current_info = add_table(3, 1);
		current_info->add_component(&lb_vehicle_count);
		current_info->add_component(&lb_station_tiles);
		current_tile_bar = current_info->new_component<gui_tile_occupancybar_t>();
		current_tile_bar->set_base_convoy_length(source_cnv->get_length(), source_cnv->back()->get_desc()->get_length());
		end_table();
	}

	init_traction_types();
	waytype_t waytype = source_cnv.is_bound()  &&  source_cnv->get_vehicle_count() > 0
		? source_cnv->front()->get_waytype() : settings.source != NULL ? settings.source->get_waytype() : road_wt;
	bool electrified = true;
	if (source_cnv.is_bound())
	{
		const grund_t *gr = world()->lookup(source_cnv->get_pos());
		const weg_t *weg = gr != NULL ? gr->get_weg(waytype) : NULL;
		electrified = weg == NULL || weg->is_electrified();
	}
	convoy_assembler.init(waytype, player->get_player_nr(), electrified);
	if (settings.composition[0] != 0)
	{
		vector_tpl<const vehicle_desc_t*> preset;
		const char *cursor = settings.composition;
		while (*cursor != 0)
		{
			const char *separator = strchr(cursor, ';');
			const size_t length = separator != NULL ? (size_t)(separator - cursor) : strlen(cursor);
			char name[256];
			const size_t copied = min(length, sizeof(name) - 1);
			memcpy(name, cursor, copied);
			name[copied] = 0;
			if (const vehicle_desc_t *desc = vehicle_builder_t::get_info(name))
			{
				preset.append(desc);
			}
			if (separator == NULL)
			{
				break;
			}
			cursor = separator + 1;
		}
		convoy_assembler.set_vehicles(&preset);
	}
	add_component(&convoy_assembler_scroll);

	gui_aligned_container_t *flags = add_table(3, 1);
	flags->add_component(&bt_retain);
	flags->add_component(&bt_force_new);
	flags->add_component(&bt_home_depot);
	end_table();

	add_component(&lb_cost);
	add_component(&lb_warnings);

	gui_aligned_container_t *buttons = add_table(2, 1);
	bt_confirm.init(button_t::roundbox, translator::translate("Confirm"));
	bt_confirm.add_listener(this);
	buttons->add_component(&bt_confirm);
	bt_cancel.init(button_t::roundbox, translator::translate("Cancel"));
	bt_cancel.add_listener(this);
	buttons->add_component(&bt_cancel);
	end_table();

	cb_mode.add_listener(this);
	convoy_assembler.add_listener(this);
	cb_target.add_listener(this);
	cb_line.add_listener(this);
	cb_depot.add_listener(this);
	cb_timing.add_listener(this);
	cb_receiving.add_listener(this);
	cb_recipient.add_listener(this);
	bt_retain.add_listener(this);
	bt_force_new.add_listener(this);
	bt_home_depot.add_listener(this);

	update_mode_visibility();
	update_preview();
	reset_min_windowsize();
}

uint8 fleet_action_frame_t::selected_timing()
{
	const int selection = cb_timing.get_selection();
	if (selection == 0) return replace_data_t::immediate;
	if (selection == 1) return replace_data_t::manual;
	if (selection == 3) return replace_data_t::on_overhaul;
	if (selection == 4) return replace_data_t::on_replenish;
	return replace_data_t::on_maintenance;
}

uint8 fleet_action_frame_t::selected_flags()
{
	uint8 flags = 0;
	if (bt_retain.pressed) flags |= fleet_flag_retain;
	if (bt_force_new.pressed) flags |= fleet_flag_force_new;
	if (bt_home_depot.pressed) flags |= fleet_flag_home_depot;
	return flags;
}

koord3d fleet_action_frame_t::selected_depot()
{
	const int selection = cb_depot.get_selection();
	return selection > 0 && selection <= (int)depots.get_count() ? depots[selection - 1]->get_pos() : koord3d::invalid;
}

uint16 fleet_action_frame_t::selected_line()
{
	const int selection = cb_line.get_selection();
	return selection > 0 && selection <= (int)lines.get_count() ? lines[selection - 1].get_id() : 0;
}

uint16 fleet_action_frame_t::selected_recipient()
{
	const int selection = cb_recipient.get_selection();
	return selection >= 0 && selection < (int)lines.get_count() ? lines[selection].get_id() : 0;
}

void fleet_action_frame_t::update_preview()
{
	const int target_selection = cb_target.get_selection();
	const vehicle_desc_t *target = target_selection > 0 && target_selection <= (int)target_types.get_count()
		? target_types[target_selection - 1] : NULL;
	const uint16 line_id = selected_line();

	const uint8 preview_flags = selected_flags();
	uint32 affected_convoys = 0, affected_vehicles = 0, depot_slots = 0;
	fleet_cost_estimate_t totals;
	uint32 invalid_consists = 0, affordability = 0;
	const int mode = cb_mode.get_selection();
	vector_tpl<const vehicle_desc_t*> composition;
	if (mode > 0)
	{
		for (const vehicle_desc_t *desc : *convoy_assembler.get_vehicles())
		{
			if (desc != NULL)
			{
				composition.append(desc);
			}
		}
	}
	koord3d receiving = selected_depot();
	if (action == 1)
	{
		const int selection = cb_receiving.get_selection();
		if (selection > 0  &&  selection <= (int)depots.get_count())
		{
			receiving = depots[selection - 1]->get_pos();
		}
	}
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player  ||  (line_id != 0 && (!cnv->get_line().is_bound() || cnv->get_line().get_id() != line_id)))
		{
			continue;
		}
		uint32 source_count = 0;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			if (settings.source == NULL  ||  cnv->get_vehicle(i)->get_desc() == settings.source)
			{
				source_count++;
			}
		}
		if ((settings.source != NULL && source_count == 0)  ||  source_count == 0)
		{
			continue;
		}
		affected_convoys++;
		affected_vehicles += cnv->get_vehicle_count();
		if (action == 1 || action == 10 || (action == 12 && mode > 0))
		{
			vector_tpl<const vehicle_desc_t*> recipe;
			if (mode > 0)
			{
				recipe = composition;
			}
			else if (action == 10)
			{
				const vehicle_desc_t *upgrade = settings.source != NULL  &&  settings.source->get_upgrades_count() > 0
					? settings.source->get_upgrades(0) : NULL;
				for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
				{
					const vehicle_desc_t *desc = cnv->get_vehicle(i)->get_desc();
					recipe.append(upgrade != NULL  &&  desc->get_upgrades_count() > 0 ? upgrade : desc);
				}
			}
			else
			{
				recipe = build_type_recipe(cnv, settings.source, target);
			}
			if (recipe.empty())
			{
				continue;
			}
			const bool retain = (preview_flags & fleet_flag_retain) != 0  ||  action == 1;
			const fleet_cost_estimate_t estimate = estimate_recipe(player, cnv, recipe, retain,
				(preview_flags & fleet_flag_force_new) != 0, action == 1 ? receiving : koord3d::invalid);
			totals.purchase += estimate.purchase;
			totals.upgrade += estimate.upgrade;
			totals.proceeds += estimate.proceeds;
			totals.delivery += estimate.delivery;
			totals.fixed_delta += estimate.fixed_delta;
		}
	}

	for (depot_t *const dep : depot_t::get_depot_list())
	{
		if (dep->get_owner_nr() != player->get_player_nr())
		{
			continue;
		}
		if (selected_depot() != koord3d::invalid  &&  dep->get_pos() != selected_depot())
		{
			continue;
		}
		for (vehicle_t *const v : dep->get_vehicle_list())
		{
			if (settings.source == NULL  ||  v->get_desc() == settings.source)
			{
				affected_vehicles++;
				if (action == 3)
				{
					totals.proceeds += v->calc_scrap_value();
					totals.fixed_delta -= v->get_fixed_cost(world());
				}
			}
		}
	}
	if (action == 1)
	{
		for (const convoihandle_t cnv : world()->convoys())
		{
			if (!cnv.is_bound()  ||  cnv->get_owner() != player)
			{
				continue;
			}
			schedule_t *schedule = cnv->get_schedule();
			if (schedule == NULL)
			{
				continue;
			}
			for (schedule_entry_t &entry : schedule->entries)
			{
				consist_order_t *order = schedule->get_consist_order_for_edit(entry.unique_entry_id);
				if (order != NULL)
				{
					depot_slots += order->get_count();
				}
			}
		}
	}

	char cost[128], upgrade_cost[128], proceeds[128], delivery_cost[128], fixed[128], net[128];
	money_to_string(cost, (double)totals.purchase / 100.0, false);
	money_to_string(upgrade_cost, (double)totals.upgrade / 100.0, false);
	money_to_string(proceeds, (double)totals.proceeds / 100.0, false);
	money_to_string(delivery_cost, (double)totals.delivery / 100.0, false);
	money_to_string(fixed, (double)world()->calc_adjusted_monthly_figure(totals.fixed_delta) / 100.0, false);
	money_to_string(net, (double)totals.net() / 100.0, false);
	lb_cost.buf().printf(translator::translate("Affected: %u Consists, %u vehicles, %u order slots. Buy: %s; upgrades: %s; delivery: %s; scrap/listing: %s; monthly fixed change: %s; net: %s."),
		affected_convoys, affected_vehicles, depot_slots, cost, upgrade_cost, delivery_cost, proceeds, fixed, net);
	lb_cost.update();

	cbuffer_t warnings;
	if (settings.source != NULL  &&  settings.source->get_upgrades_count() > 0  &&  (preview_flags & fleet_flag_retain) != 0)
	{
		warnings.append(translator::translate("Retaining vehicles prevents in-place upgrades."));
		warnings.append("\n");
	}
	if (action == 1)
	{
		if (target == NULL)
		{
			warnings.append(translator::translate("Removing the type can leave a Consist invalid."));
			warnings.append("\n");
			invalid_consists++;
		}
		else if (!world()->get_player(player->get_player_nr())->can_afford(totals.net()))
		{
			warnings.append(translator::translate("The company cannot afford the purchases."));
			warnings.append("\n");
			affordability++;
		}
	}
	if (action == 6  &&  selected_depot() == koord3d::invalid)
	{
		warnings.append(translator::translate("Choose a receiving depot before releasing vehicles."));
		warnings.append("\n");
	}
	bt_confirm.enable(invalid_consists + affordability == 0);
	lb_warnings.buf().append(warnings);
	lb_warnings.update();
}

bool fleet_action_frame_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	if (component == &bt_confirm)
	{
		settings.target = cb_target.get_selection() > 0 && cb_target.get_selection() <= (int)target_types.get_count()
			? target_types[cb_target.get_selection() - 1] : NULL;
		settings.line_id = selected_line();
		settings.depot_pos = selected_depot();
		settings.flags = selected_flags();
		settings.timing = selected_timing();
		settings.recipient_line = selected_recipient();
		uint8 action_to_send = action;
		const int mode = cb_mode.get_selection();
		if (action == 10 && mode > 0)
		{
			// A composition plan replaces one Consist or every Consist of a
			// line with an ordered list of vehicle types.
			action_to_send = 12;
			settings.composition[0] = 0;
			for (const vehicle_desc_t *desc : *convoy_assembler.get_vehicles())
			{
				if (desc == NULL)
				{
					continue;
				}
				if (settings.composition[0] != 0)
				{
					strncat(settings.composition, ";", lengthof(settings.composition) - strlen(settings.composition) - 1);
				}
				strncat(settings.composition, desc->get_name(), lengthof(settings.composition) - strlen(settings.composition) - 1);
			}
			if (mode == 2)
			{
				settings.convoy_id = 0;
			}
		}
		if (action == 1)
		{
			const int receiving = cb_receiving.get_selection();
			if (receiving > 0 && receiving <= (int)depots.get_count())
			{
				settings.depot_pos = depots[receiving - 1]->get_pos();
			}
		}
		send_fleet_action(player, action_to_send, settings);
		destroy_win(this);
		return true;
	}
	if (component == &cb_mode)
	{
		if (cb_mode.get_selection() > 0  &&  source_cnv.is_bound())
		{
			// Preset the assembler from the source Consist so that the player
			// only changes the vehicles that need changing.
			vector_tpl<const vehicle_desc_t*> preset;
			for (uint8 i = 0; i < source_cnv->get_vehicle_count(); i++)
			{
				preset.append(source_cnv->get_vehicle(i)->get_desc());
			}
			convoy_assembler.set_vehicles(&preset);
		}
		update_mode_visibility();
		reset_min_windowsize();
		set_windowsize(scr_size(max(get_windowsize().w, get_min_windowsize().w),
			min(display_get_height() - 100, max(get_windowsize().h, get_min_windowsize().h))));
		return true;
	}
	update_preview();
	return true;
}

fleet_replace_frame_t::fleet_replace_frame_t(player_t *player, uint8 initial_mode, const fleet_action_settings_t &settings) :
	gui_frame_t(translator::translate("Replace"), player),
	player(player), settings(settings), convoy_assembler(this), type_spec_scroll(&type_spec),
	current_convoi(&current_convoi_pics), scrollx_convoi(&current_convoi),
	replace_convoi(&replace_convoi_pics), scrollx_replace(&replace_convoi)
{
	// One representative Consist provides the current images and the arranger
	// preset. The replacement itself still applies to every Consist in scope.
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player
			||  (settings.convoy_id != 0 && cnv.get_id() != settings.convoy_id)
			||  (settings.line_id != 0 && (!cnv->get_line().is_bound() || cnv->get_line().get_id() != settings.line_id)))
		{
			continue;
		}
		bool matches = settings.source == NULL;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			if (cnv->get_vehicle(i)->get_desc() == settings.source)
			{
				matches = true;
				break;
			}
		}
		if (matches)
		{
			source_cnv = cnv;
			break;
		}
	}

	// Maintenance and overhaul visits cannot happen while simplified
	// maintenance mode suppresses them, so a default that names either one
	// falls back to the manual timing. The window then opens with a usable
	// choice instead of a disabled one.
	if (world()->get_settings().get_simplified_maintenance()
		&& (this->settings.timing == replace_data_t::on_maintenance
			|| this->settings.timing == replace_data_t::on_overhaul))
	{
		this->settings.timing = replace_data_t::manual;
	}

	set_table_layout(1, 0);
	set_resizemode(diagonal_resize);

	title_buf.printf(translator::translate("Replace %s"),
		settings.source != NULL ? translator::translate(settings.source->get_name()) : translator::translate("the whole Fleet"));
	set_name(title_buf);

	waytype = source_cnv.is_bound()  &&  source_cnv->get_vehicle_count() > 0
		? source_cnv->front()->get_waytype()
		: settings.source != NULL ? settings.source->get_waytype() : road_wt;
	if (source_cnv.is_bound())
	{
		const grund_t *gr = world()->lookup(source_cnv->get_pos());
		const weg_t *weg = gr != NULL ? gr->get_weg(waytype) : NULL;
		way_electrified = weg == NULL || weg->is_electrified();
	}
	init_traction_types();

	// [PREVIEW] The current consist and the replacement consist side by side.
	// Each column carries its own heading, images, counts and tile bar, so
	// every number sits under the images it describes and appears once in the
	// window. While no replacement is chosen the replacement column's
	// contents are hidden, so it collapses to zero width and its note spans
	// the full width below the current strip, giving the current consist the
	// whole window width. A consist longer than its strip scrolls horizontally
	// inside the strip. On the Replace composition tab a click on a vehicle in
	// the replacement strip removes it from the composition.
	const bool have_current = source_cnv.is_bound()  &&  source_cnv->get_vehicle_count() > 0;
	scr_coord preview_grid = gui_convoy_assembler_t::get_grid(waytype);
	preview_grid.x = preview_grid.x >> 1;
	preview_grid.y = (preview_grid.y * 3) >> 2;
	if (have_current)
	{
		current_convoi.set_max_rows(1);
		current_convoi.set_grid(preview_grid);
		current_convoi.set_player_nr(player->get_player_nr());
		scrollx_convoi.set_maximize(true);
		scrollx_convoi.set_component(&current_convoi);
	}
	replace_convoi.set_max_rows(1);
	replace_convoi.set_grid(preview_grid);
	replace_convoi.set_player_nr(player->get_player_nr());
	replace_convoi.add_listener(this);
	scrollx_replace.set_maximize(true);
	scrollx_replace.set_component(&replace_convoi);

	preview_table = add_table(2, 0);
	preview_table->set_spacing(scr_size(D_MARGIN_LEFT, 0));
	preview_table->set_force_equal_columns(true);
	{
		current_column = preview_table->add_table(1, 0);
		current_column->set_alignment(ALIGN_TOP);
		current_column->set_spacing(scr_size(0, D_V_SPACE));
		current_column->new_component<gui_label_t>("Current consist:");
		if (have_current)
		{
			current_column->add_component(&scrollx_convoi);
			gui_aligned_container_t *counts = current_column->add_table(3, 1);
			counts->set_spacing(scr_size(D_H_SPACE, 0));
			counts->add_component(&lb_vehicle_count);
			counts->add_component(&lb_station_tiles);
			counts->add_component(&current_tile_bar);
			current_column->end_table();
		}
		else
		{
			current_column->new_component<gui_label_t>("No consist in scope to preview.");
		}
		preview_table->end_table();

		replace_column = preview_table->add_table(1, 0);
		replace_column->set_alignment(ALIGN_TOP);
		replace_column->set_spacing(scr_size(0, D_V_SPACE));
		lb_replace_heading = replace_column->new_component<gui_label_t>("Replacement consist:");
		replace_column->add_component(&scrollx_replace);
		gui_aligned_container_t *replace_counts = replace_column->add_table(3, 1);
		replace_counts->set_spacing(scr_size(D_H_SPACE, 0));
		replace_counts->add_component(&lb_replace_count);
		replace_counts->add_component(&lb_replace_tiles);
		replace_counts->add_component(&replace_tile_bar);
		replace_column->end_table();
		preview_table->end_table();
		// While no replacement is shown the replacement column's contents are
		// hidden, so it collapses to zero width and this note spans both
		// columns on its own row, giving the current strip the full window
		// width instead of half of it.
		preview_table->add_component(&lb_replace_note, 2);
	}
	end_table();
	if (have_current)
	{
		set_current_convoy();
	}

	// [REPLACE TYPE] one source type to one target type, keeping the rest.
	page_type.set_table_layout(1, 0);
	page_type.set_spacing(scr_size(0, D_V_SPACE));
	page_type.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	add_fleet_type_options(cb_target, settings.source, target_types, false, NULL, "Choose a type");
	// Preselect the source type's first in-place upgrade when one is available.
	// Otherwise the player chooses a type explicitly; "Remove this type" is a
	// deliberate choice at the end of the list.
	int default_target = 0;
	if (settings.source != NULL)
	{
		for (uint8 u = 0; u < settings.source->get_upgrades_count(); u++)
		{
			const vehicle_desc_t *const upgrade = settings.source->get_upgrades(u);
			for (uint32 i = 0; i < target_types.get_count(); i++)
			{
				if (target_types[i] == upgrade)
				{
					default_target = (int)i + 1;
					break;
				}
			}
			if (default_target != 0)
			{
				break;
			}
		}
	}
	// An entry point that names a target overrides the upgrade default, as in
	// the fleet action confirmation dialogue.
	if (settings.target != NULL  &&  settings.target != settings.source)
	{
		for (uint32 i = 0; i < target_types.get_count(); i++)
		{
			if (target_types[i] == settings.target)
			{
				default_target = (int)i + 1;
				break;
			}
		}
	}
	cb_target.set_selection(default_target);
	cb_target.set_width_fixed(true);
	cb_target.set_size(scr_size(D_BUTTON_WIDTH * 3, D_EDIT_HEIGHT));

	bt_remove_type.init(button_t::square_automatic, "Remove this type", scr_coord(0, 0), scr_size(200, D_BUTTON_HEIGHT));
	bt_remove_type.set_tooltip("Remove the source type from each selected consist. The other vehicles stay.");
	bt_remove_type.add_listener(this);

	gui_aligned_container_t *type_row = page_type.add_table(3, 1);
	type_row->set_spacing(scr_size(D_H_SPACE, 0));
	type_row->new_component<gui_label_t>("Replace this type with:");
	type_row->add_component(&cb_target);
	type_row->add_component(&bt_remove_type);
	page_type.end_table();
	page_type.new_component<gui_label_t>("The other vehicles in each consist stay as they are.");
	// The type page carries the same specification pane class as the
	// composition page. It shows the source type until the mouse points at a
	// vehicle in either preview strip, then that vehicle's specification.
	page_type.add_component(&type_spec_scroll);

	// [REPLACE COMPOSITION] the whole target consist. The page hosts the
	// vehicle purchase list directly; the list is the window's only unbounded
	// scrolling region and takes the spare height. The formation itself
	// appears once, in the Replacement consist column above, and a click on a
	// vehicle there removes it.
	page_composition.set_table_layout(1, 0);
	page_composition.set_spacing(scr_size(0, D_V_SPACE));
	page_composition.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE, 0));
	convoy_assembler.init(waytype, player->get_player_nr(), way_electrified);
	page_composition.add_component(&convoy_assembler);

	// Preset the replacement composition from the entry point: an explicit
	// composition string, or the representative consist.
	vector_tpl<const vehicle_desc_t*> preset;
	if (settings.composition[0] != 0)
	{
		const char *cursor = settings.composition;
		while (*cursor != 0)
		{
			const char *separator = strchr(cursor, ';');
			const size_t length = separator != NULL ? (size_t)(separator - cursor) : strlen(cursor);
			char name[256];
			const size_t copied = min(length, sizeof(name) - 1);
			memcpy(name, cursor, copied);
			name[copied] = 0;
			if (const vehicle_desc_t *desc = vehicle_builder_t::get_info(name))
			{
				preset.append(desc);
			}
			if (separator == NULL)
			{
				break;
			}
			cursor = separator + 1;
		}
	}
	else if (have_current)
	{
		for (uint8 i = 0; i < source_cnv->get_vehicle_count(); i++)
		{
			preset.append(source_cnv->get_vehicle(i)->get_desc());
		}
	}

	replace_tabs.add_tab(&page_type, translator::translate("Replace type"));
	replace_tabs.add_tab(&page_composition, translator::translate("Replace composition"));
	replace_tabs.add_listener(this);
	replace_tabs.set_active_tab_index(initial_mode == 1 ? 1 : 0);
	add_component(&replace_tabs);

	// [SCOPE] This consist (when the window was opened from one), All lines or
	// a named line.
	gui_aligned_container_t *scope = add_table(3, 1);
	scope->set_spacing(scr_size(D_H_SPACE, 0));
	scope->new_component<gui_label_t>("Apply to:");
	add_fleet_line_options(cb_scope, lines, player, true, settings.convoy_id != 0 ? "This consist" : NULL);
	if (settings.convoy_id != 0)
	{
		cb_scope.set_selection(0);
	}
	else if (settings.line_id != 0)
	{
		for (uint32 i = 0; i < lines.get_count(); i++)
		{
			if (lines[i].get_id() == settings.line_id)
			{
				cb_scope.set_selection((int)i + 1);
				break;
			}
		}
	}
	cb_scope.set_width_fixed(true);
	cb_scope.set_size(scr_size(D_BUTTON_WIDTH * 2, D_EDIT_HEIGHT));
	scope->add_component(&cb_scope);
	scope->new_component<gui_fill_t>();
	end_table();

	// [WHEN] The five mutually exclusive timings in one row.
	gui_aligned_container_t *when = add_table(6, 1);
	when->set_spacing(scr_size(D_H_SPACE, 0));
	when->new_component<gui_label_t>("When:");
	{
		bt_when_immediate.init(button_t::square_state, "Immediately");
		bt_when_immediate.set_tooltip("Send the selected consists to a depot now and replace them there.");
		bt_when_immediate.add_listener(this);
		when->add_component(&bt_when_immediate);

		bt_when_manual.init(button_t::square_state, "Manually");
		bt_when_manual.set_tooltip("Replace when each selected consist is next manually sent to a depot.");
		bt_when_manual.add_listener(this);
		when->add_component(&bt_when_manual);

		bt_when_maintenance.init(button_t::square_state, "On maintenance");
		bt_when_maintenance.set_tooltip("Replace when each selected consist next visits a depot for maintenance.");
		bt_when_maintenance.add_listener(this);
		when->add_component(&bt_when_maintenance);

		bt_when_overhaul.init(button_t::square_state, "On overhaul");
		bt_when_overhaul.set_tooltip("Replace when each selected consist next visits a depot for an overhaul.");
		bt_when_overhaul.add_listener(this);
		when->add_component(&bt_when_overhaul);

		bt_when_replenish.init(button_t::square_state, "On replenishment");
		bt_when_replenish.set_tooltip("Replace at the next replenishment point. At a stop, the consist continues to the next depot.");
		bt_when_replenish.add_listener(this);
		when->add_component(&bt_when_replenish);
	}
	end_table();

	// [OPTIONS] The three transport options in one row.
	gui_aligned_container_t *options = add_table(4, 1);
	options->set_spacing(scr_size(D_H_SPACE, 0));
	options->new_component<gui_label_t>("Options:");
	{
		bt_retain.init(button_t::square_automatic, "Retain in depot", scr_coord(0, 0), scr_size(200, D_BUTTON_HEIGHT));
		bt_retain.pressed = (settings.flags & fleet_flag_retain) != 0;
		bt_retain.set_tooltip("Keep the removed vehicles in the depot for future use.");
		bt_retain.add_listener(this);
		options->add_component(&bt_retain);

		bt_force_new.init(button_t::square_automatic, "Buy new instead of using stock", scr_coord(0, 0), scr_size(200, D_BUTTON_HEIGHT));
		bt_force_new.pressed = (settings.flags & fleet_flag_force_new) != 0;
		bt_force_new.set_tooltip("Leave matching loose vehicles unused.");
		bt_force_new.add_listener(this);
		options->add_component(&bt_force_new);

		bt_home_depot.init(button_t::square_automatic, "Use home depot", scr_coord(0, 0), scr_size(200, D_BUTTON_HEIGHT));
		bt_home_depot.pressed = (settings.flags & fleet_flag_home_depot) != 0;
		bt_home_depot.set_tooltip("Replace at the home depot rather than the nearest depot.");
		bt_home_depot.add_listener(this);
		options->add_component(&bt_home_depot);
	}
	end_table();

	add_component(&lb_cost);
	add_component(&lb_warnings);

	gui_aligned_container_t *buttons = add_table(2, 1);
	bt_confirm.init(button_t::roundbox, translator::translate("Replace"));
	bt_confirm.add_listener(this);
	buttons->add_component(&bt_confirm);
	bt_cancel.init(button_t::roundbox, translator::translate("Cancel"));
	bt_cancel.add_listener(this);
	buttons->add_component(&bt_cancel);
	end_table();

	cb_target.add_listener(this);
	cb_scope.add_listener(this);

	// set_vehicles refreshes the arranger and, through update_data(), this
	// window's replacement column.
	convoy_assembler.set_vehicles(&preset);
	update_timing_buttons();
	update_scope_hint();
	update_replace_preview();
	update_preview();
	type_spec.set_vehicle(settings.source);
	// Both pages open at their fitted height: each fits its specification
	// viewport to the screen height its controls leave, and the composition
	// page gives the purchase list the spare height on top. The frame remains
	// resizable in both directions.
	reset_min_windowsize();
	if (!type_mode()) {
		fit_arranger_to_screen();
	}
	else {
		fit_type_spec_to_screen();
	}
	set_windowsize(scr_size(
		min(max(get_min_windowsize().w, 940), display_get_width() - 20),
		fitted_tab_height()));
	fitted_height = get_windowsize().h;
}

fleet_replace_frame_t::~fleet_replace_frame_t()
{
	clear_ptr_vector(current_convoi_pics);
	clear_ptr_vector(replace_convoi_pics);
}

void fleet_replace_frame_t::set_windowsize(scr_size size)
{
	convoy_assembler.set_panel_width();
	gui_frame_t::set_windowsize(size);
}

void fleet_replace_frame_t::update_data()
{
	set_replacement_composition(convoy_assembler.get_vehicles(), convoy_assembler.get_convoi_pics());
	update_preview();
}

void fleet_replace_frame_t::init_traction_types()
{
	traction_types = 0;
	for (depot_t *const depot : depot_t::get_depot_list())
	{
		if (depot->get_owner_nr() == player->get_player_nr()  &&  depot->get_waytype() == waytype)
		{
			traction_types |= depot->get_traction_types();
		}
	}
}

void fleet_replace_frame_t::set_current_convoy()
{
	vector_tpl<const vehicle_desc_t*> descs;
	for (uint8 i = 0; i < source_cnv->get_vehicle_count(); i++)
	{
		descs.append(source_cnv->get_vehicle(i)->get_desc());
	}
	build_convoi_pics(current_convoi_pics, descs, source_cnv);
	lb_vehicle_count.buf().printf("%s %u", translator::translate("Fahrzeuge:"), source_cnv->get_vehicle_count());
	lb_vehicle_count.update();
	lb_station_tiles.buf().printf("%s %u", translator::translate("Station tiles:"), source_cnv->get_tile_length());
	lb_station_tiles.update();
	current_tile_bar.set_base_convoy_length(source_cnv->get_length(), source_cnv->back()->get_desc()->get_length());
}

void fleet_replace_frame_t::build_convoi_pics(vector_tpl<gui_image_list_t::image_data_t*> &pics,
	const vector_tpl<const vehicle_desc_t*> &descs, convoihandle_t livery_source)
{
	clear_ptr_vector(pics);
	if (descs.empty())
	{
		return;
	}
	const uint8 vehicle_count = (uint8)descs.get_count();
	array_tpl<vehicle_t*> veh_tmp_list;
	veh_tmp_list.resize(vehicle_count, NULL);
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		vehicle_t *dummy = vehicle_builder_t::build(koord3d(), world()->get_public_player(), NULL, descs[i]);
		dummy->set_flag(obj_t::not_on_map);
		// A vehicle that keeps its slot and its type keeps the livery and the
		// orientation of the vehicle it replaces; a new type shows its default.
		if (livery_source.is_bound()  &&  i < livery_source->get_vehicle_count()
			&&  livery_source->get_vehicle(i)->get_desc() == descs[i])
		{
			dummy->set_current_livery(livery_source->get_vehicle(i)->get_current_livery());
			dummy->set_reversed(livery_source->get_vehicle(i)->is_reversed());
		}
		veh_tmp_list[i] = dummy;
	}
	if (livery_source.is_bound()  &&  livery_source->is_reversed())
	{
		const bool reversable = convoi_t::get_terminal_shunt_mode(veh_tmp_list, vehicle_count) == convoi_t::change_direction;
		convoi_t::execute_reverse_order(veh_tmp_list, vehicle_count, reversable);
	}
	const uint16 month_now = world()->get_timeline_year_month();
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		const vehicle_desc_t *desc = veh_tmp_list[i]->get_desc();
		gui_image_list_t::image_data_t *img_data = new gui_image_list_t::image_data_t(desc->get_name(), veh_tmp_list[i]->get_base_image());
		pics.append(img_data);
		const PIXVAL base_col = (!desc->is_future(month_now)  &&  !desc->is_retired(month_now)) ? COL_SAFETY :
			(desc->is_obsolete(month_now) ? SYSCOL_OBSOLETE : SYSCOL_OUT_OF_PRODUCTION);
		if (i > 0)
		{
			const vehicle_desc_t *prev = veh_tmp_list[i - 1]->get_desc();
			pics[i - 1]->rcolor = prev->can_lead(desc) ? base_col : COL_DANGER;
			img_data->lcolor = desc->can_follow(prev) ? base_col : COL_DANGER;
		}
		else
		{
			img_data->lcolor = desc->can_follow(NULL) ? base_col : COL_CAUTION;
		}
		if (i == vehicle_count - 1)
		{
			img_data->rcolor = desc->can_lead(NULL) ? base_col : COL_CAUTION;
		}
		img_data->basic_coupling_constraint_prev = desc->get_basic_constraint_prev();
		img_data->basic_coupling_constraint_next = desc->get_basic_constraint_next();
		img_data->interactivity = desc->get_interactivity();
		if (desc->has_available_upgrade(month_now))
		{
			img_data->has_upgrade = 2;
		}
	}
	for (uint32 i = 0; i < veh_tmp_list.get_count(); i++)
	{
		vehicle_t *const dummy = veh_tmp_list[i];
		world()->get_public_player()->book_vehicle_number(-1, dummy->get_desc()->get_waytype());
		world()->get_public_player()->book_new_vehicle(dummy->get_desc()->get_value(), koord::invalid, dummy->get_desc()->get_waytype());
		delete dummy;
	}
}

void fleet_replace_frame_t::set_replace_counts(const vector_tpl<const vehicle_desc_t*> &descs)
{
	lb_replace_count.buf().printf("%s %u", translator::translate("Fahrzeuge:"), descs.get_count());
	lb_replace_count.update();
	lb_replace_tiles.buf().printf("%s %u", translator::translate("Station tiles:"), desc_list_tile_length(descs));
	lb_replace_tiles.update();
	if (!descs.empty())
	{
		replace_tile_bar.set_base_convoy_length(desc_list_length(descs), descs[descs.get_count() - 1]->get_length());
	}
	scrollx_replace.set_visible(true);
	lb_replace_count.set_visible(true);
	lb_replace_tiles.set_visible(true);
	replace_tile_bar.set_visible(true);
	lb_replace_note.set_visible(false);
	lb_replace_heading->set_visible(true);
	// Two image strips compare side by side, each in half the window width.
	preview_table->set_force_equal_columns(true);
}

void fleet_replace_frame_t::update_replace_preview()
{
	if (!type_mode())
	{
		set_replacement_composition(convoy_assembler.get_vehicles(), convoy_assembler.get_convoi_pics());
		return;
	}
	vector_tpl<const vehicle_desc_t*> descs;
	const char *note = NULL;
	if (source_cnv.is_bound()  &&  source_cnv->get_vehicle_count() > 0)
	{
		const int selection = cb_target.get_selection();
		if (bt_remove_type.pressed  ||  selection > 0)
		{
			const vehicle_desc_t *target = NULL;
			if (!bt_remove_type.pressed  &&  selection <= (int)target_types.get_count())
			{
				target = target_types[selection - 1];
			}
			descs = build_type_recipe(source_cnv, settings.source, target);
		}
		else
		{
			note = "Choose a target type to see the replacement consist.";
		}
	}
	else
	{
		note = "No consist in scope to preview.";
	}
	if (note != NULL)
	{
		show_replace_note(note);
	}
	else
	{
		replacement_type_mapping = descs;
		build_convoi_pics(replace_convoi_pics, descs, source_cnv);
		set_replace_counts(descs);
	}
}

void fleet_replace_frame_t::show_replace_note(const char *note)
{
	clear_ptr_vector(replace_convoi_pics);
	replacement_type_mapping.clear();
	scrollx_replace.set_visible(false);
	lb_replace_count.set_visible(false);
	lb_replace_tiles.set_visible(false);
	replace_tile_bar.set_visible(false);
	lb_replace_note.buf().printf("%s", translator::translate(note));
	lb_replace_note.update();
	lb_replace_note.set_visible(true);
	// Nothing to compare yet: hide the replacement column's contents so the
	// column collapses to zero width and the current strip takes the full
	// window width, with the note spanning it below.
	lb_replace_heading->set_visible(false);
	preview_table->set_force_equal_columns(false);
}

void fleet_replace_frame_t::set_replacement_composition(const vector_tpl<const vehicle_desc_t*> *order,
	const vector_tpl<gui_image_list_t::image_data_t*> *pics)
{
	replacement_composition.clear();
	for (const vehicle_desc_t *desc : *order)
	{
		if (desc != NULL)
		{
			replacement_composition.append(desc);
		}
	}
	if (type_mode())
	{
		return;
	}
	if (replacement_composition.empty())
	{
		show_replace_note("The composition is empty. Click a vehicle below to add it.");
		return;
	}
	// The arranger's own composition preview carries the liveries and the
	// coupling colours of the edited consist; copy it entry by entry rather
	// than rebuild the images from the descriptors. The entry text points at
	// descriptor name strings, which outlive this window.
	clear_ptr_vector(replace_convoi_pics);
	for (gui_image_list_t::image_data_t *const src : *pics)
	{
		gui_image_list_t::image_data_t *copy = new gui_image_list_t::image_data_t(src->text, src->image, src->count,
			src->lcolor, src->rcolor, src->basic_coupling_constraint_prev, src->basic_coupling_constraint_next,
			src->interactivity, src->has_upgrade);
		copy->second_hand = src->second_hand;
		replace_convoi_pics.append(copy);
	}
	set_replace_counts(replacement_composition);
}

scr_coord_val fleet_replace_frame_t::fitted_tab_height()
{
	// The same usable screen height that gui_frame_t::get_limited_min_windowsize
	// and create_win enforce, so the height requested here is the height the
	// window actually gets and the fitted-height bookkeeping stays exact.
	const scr_coord_val available = display_get_height() - env_t::iconsize.h - win_get_statusbar_height();
	if (!type_mode())
	{
		// The purchase list is the only unbounded scrolling region on the
		// composition page, so give it the spare screen height. The frame
		// still enforces its content minimum on a very short screen.
		return available;
	}
	return min(get_min_windowsize().h, available);
}

void fleet_replace_frame_t::fit_arranger_to_screen()
{
	// The window minimum covers all fixed controls plus the arranger at its
	// current specification viewport height. The difference is the height of
	// everything outside the arranger; the arranger gets the rest of the
	// usable screen height.
	const scr_coord_val available = display_get_height() - env_t::iconsize.h - win_get_statusbar_height();
	convoy_assembler.fit_spec_viewport(available - (get_min_windowsize().h - convoy_assembler.get_min_size().h));
	reset_min_windowsize();
}

void fleet_replace_frame_t::fit_type_spec_to_screen()
{
	// The same rule as fit_arranger_to_screen(): everything except the
	// specification viewport keeps its minimum height, and the viewport takes
	// the rest of the usable screen height up to its full reserve.
	const scr_coord_val available = display_get_height() - env_t::iconsize.h - win_get_statusbar_height();
	type_spec_scroll.fit_height(available - (get_min_windowsize().h - type_spec_scroll.get_min_size().h));
	reset_min_windowsize();
}

void fleet_replace_frame_t::draw(scr_coord pos, scr_size size)
{
	// Resolve the hovered preview vehicle before the pages draw, so the
	// specification pane of the active page shows it in this same frame.
	update_hover_spec(pos);
	gui_frame_t::draw(pos, size);
}

void fleet_replace_frame_t::update_hover_spec(scr_coord offset)
{
	const scr_coord mouse = get_mouse_pos();
	// The frame container's own position is the titlebar offset; the draw
	// chain adds it before the preview table's position.
	const scr_coord preview_origin = offset + get_pos() + preview_table->get_pos();
	const scr_coord current_origin = preview_origin + current_column->get_pos() + scrollx_convoi.get_pos()
		- scr_coord(scrollx_convoi.get_scroll_x(), 0);
	const scr_coord replace_origin = preview_origin + replace_column->get_pos() + scrollx_replace.get_pos()
		- scr_coord(scrollx_replace.get_scroll_x(), 0);
	const vehicle_desc_t *desc = NULL;
	const vehicle_t *veh = NULL;
	uint8 availability = 255;
	uint16 livery = 65535;
	sint8 current_focus = -1;
	sint8 replace_focus = -1;
	int index = current_convoi.index_at(current_origin, mouse.x, mouse.y);
	if (index >= 0  &&  source_cnv.is_bound()  &&  index < source_cnv->get_vehicle_count()) {
		// An existing vehicle: its instance supplies the condition rows.
		veh = source_cnv->get_vehicle(index);
		desc = veh->get_desc();
		availability = veh->get_availability();
		livery = source_cnv->get_livery_scheme_index();
		current_focus = (sint8)index;
	}
	else {
		index = replace_convoi.index_at(replace_origin, mouse.x, mouse.y);
		const vector_tpl<const vehicle_desc_t*> &mapped = type_mode() ? replacement_type_mapping : replacement_composition;
		if (index >= 0  &&  index < (int)mapped.get_count()) {
			desc = mapped[index];
			replace_focus = (sint8)index;
		}
	}
	current_convoi.set_focus(current_focus);
	replace_convoi.set_focus(replace_focus);
	convoy_assembler.set_host_strip_hover(desc, veh, availability, livery);
	if (type_mode()  &&  (desc != type_hover_desc  ||  veh != type_hover_veh)) {
		type_hover_desc = desc;
		type_hover_veh = veh;
		// No hover: fall back to the source type the window replaces.
		type_spec.set_vehicle(desc != NULL ? desc : settings.source, 0, desc != NULL ? livery : 65535, 0,
			desc != NULL ? availability : 255, veh);
		type_spec_scroll.set_size(type_spec_scroll.get_size());
	}
}

void fleet_replace_frame_t::refit_height()
{
	reset_min_windowsize();
	if (!type_mode()) {
		fit_arranger_to_screen();
	}
	else {
		fit_type_spec_to_screen();
	}
	// A window the player has resized keeps the chosen height; only a window
	// still at its fitted height follows its content, so a change in the
	// warning line count neither leaves empty space nor clips the buttons.
	if (fitted_height == 0  ||  get_windowsize().h == fitted_height)
	{
		set_windowsize(scr_size(get_windowsize().w, fitted_tab_height()));
		// Record the height the frame actually took: it may raise a requested
		// height to its content minimum.
		fitted_height = get_windowsize().h;
	}
	else
	{
		// A window the player made shorter than the active page needs grows to
		// that page's minimum, so switching from the Replace type tab to the
		// taller Replace composition tab never clips its content. The player's
		// height is otherwise kept.
		const scr_size min_size = get_limited_min_windowsize();
		if (get_windowsize().h < min_size.h)
		{
			set_windowsize(scr_size(get_windowsize().w, min_size.h));
		}
	}
}

void fleet_replace_frame_t::update_timing_buttons()
{
	bt_when_immediate.pressed = settings.timing == replace_data_t::immediate;
	bt_when_manual.pressed = settings.timing == replace_data_t::manual;
	bt_when_maintenance.pressed = settings.timing == replace_data_t::on_maintenance;
	bt_when_overhaul.pressed = settings.timing == replace_data_t::on_overhaul;
	bt_when_replenish.pressed = settings.timing == replace_data_t::on_replenish;

	const bool simplified_maintenance = world()->get_settings().get_simplified_maintenance();
	bt_when_maintenance.enable(!simplified_maintenance);
	bt_when_overhaul.enable(!simplified_maintenance);
	if (simplified_maintenance)
	{
		bt_when_maintenance.set_tooltip("Disabled in simplified maintenance mode.");
		bt_when_overhaul.set_tooltip("Disabled in simplified maintenance mode.");
	}
	else
	{
		bt_when_maintenance.set_tooltip("Replace when each selected consist next visits a depot for maintenance.");
		bt_when_overhaul.set_tooltip("Replace when each selected consist next visits a depot for an overhaul.");
	}
}

void fleet_replace_frame_t::update_scope_hint()
{
	cb_scope.set_tooltip(translator::translate(type_mode()
		? "Every consist containing the source type on the selected scope."
		: "Every consist on the selected scope."));
}

uint8 fleet_replace_frame_t::selected_timing()
{
	if (bt_when_immediate.pressed) return replace_data_t::immediate;
	if (bt_when_manual.pressed) return replace_data_t::manual;
	if (bt_when_overhaul.pressed) return replace_data_t::on_overhaul;
	if (bt_when_replenish.pressed) return replace_data_t::on_replenish;
	return replace_data_t::on_maintenance;
}

uint8 fleet_replace_frame_t::selected_flags()
{
	uint8 flags = 0;
	if (bt_retain.pressed) flags |= fleet_flag_retain;
	if (bt_force_new.pressed) flags |= fleet_flag_force_new;
	if (bt_home_depot.pressed) flags |= fleet_flag_home_depot;
	return flags;
}

uint16 fleet_replace_frame_t::selected_line()
{
	const int selection = cb_scope.get_selection();
	if (settings.convoy_id != 0)
	{
		// 0 = This consist, 1 = All lines, 2... = the line list.
		return selection >= 2  &&  selection <= (int)lines.get_count() + 1
			? lines[selection - 2].get_id() : 0;
	}
	// 0 = All lines, 1... = the line list.
	return selection > 0  &&  selection <= (int)lines.get_count() ? lines[selection - 1].get_id() : 0;
}

uint32 fleet_replace_frame_t::selected_convoy()
{
	if (settings.convoy_id == 0)
	{
		return 0;
	}
	return cb_scope.get_selection() == 0 ? settings.convoy_id : 0;
}

void fleet_replace_frame_t::update_preview()
{
	const bool type_tab = type_mode();
	const bool remove_type = type_tab  &&  bt_remove_type.pressed;
	const int target_selection = type_tab ? cb_target.get_selection() : 0;
	const vehicle_desc_t *target = NULL;
	if (type_tab  &&  !remove_type  &&  target_selection > 0  &&  target_selection <= (int)target_types.get_count())
	{
		target = target_types[target_selection - 1];
	}
	if (type_tab)
	{
		cb_target.enable(!remove_type);
	}
	const uint16 line_id = selected_line();
	const uint32 scope_convoy = selected_convoy();
	const uint8 flags = selected_flags();
	const bool retain = (flags & fleet_flag_retain) != 0;
	const bool force_new = (flags & fleet_flag_force_new) != 0;

	// The composition tab prices the composition the arranger holds; the
	// type tab prices the type mapping instead.
	const vector_tpl<const vehicle_desc_t*> &composition = replacement_composition;

	fleet_cost_estimate_t totals;
	uint32 affected_convoys = 0, affected_vehicles = 0, invalid_consists = 0, empty_recipes = 0, affordability = 0;
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player  ||  cnv->in_depot()
			||  (line_id != 0 && (!cnv->get_line().is_bound() || cnv->get_line().get_id() != line_id))
			||  (scope_convoy != 0 && cnv.get_id() != scope_convoy))
		{
			continue;
		}
		vector_tpl<const vehicle_desc_t*> recipe;
		uint32 changed = 0;
		if (type_tab)
		{
			if (settings.source == NULL  ||  (!remove_type  &&  target_selection == 0))
			{
				continue;
			}
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				if (cnv->get_vehicle(i)->get_desc() == settings.source)
				{
					changed++;
				}
			}
			if (changed == 0)
			{
				continue;
			}
			recipe = build_type_recipe(cnv, settings.source, target);
			if (recipe.empty())
			{
				invalid_consists++;
				empty_recipes++;
				continue;
			}
		}
		else
		{
			if (composition.empty())
			{
				continue;
			}
			recipe = composition;
			changed = cnv->get_vehicle_count();
		}
		affected_convoys++;
		affected_vehicles += changed;
		const fleet_cost_estimate_t estimate = estimate_recipe(player, cnv, recipe, retain, force_new, koord3d::invalid);
		totals.purchase += estimate.purchase;
		totals.upgrade += estimate.upgrade;
		totals.proceeds += estimate.proceeds;
		totals.delivery += estimate.delivery;
		totals.fixed_delta += estimate.fixed_delta;
	}

	char cost[128], upgrade_cost[128], proceeds[128], fixed[128], net[128];
	money_to_string(cost, (double)totals.purchase / 100.0, false);
	money_to_string(upgrade_cost, (double)totals.upgrade / 100.0, false);
	money_to_string(proceeds, (double)totals.proceeds / 100.0, false);
	money_to_string(fixed, (double)world()->calc_adjusted_monthly_figure(totals.fixed_delta) / 100.0, false);
	money_to_string(net, (double)totals.net() / 100.0, false);
	if (type_tab  &&  !remove_type  &&  target_selection == 0)
	{
		// The warning below names the missing choice; repeating it in the cost
		// line would show the same sentence twice.
		lb_cost.buf().clear();
	}
	else if (type_tab  &&  remove_type)
	{
		lb_cost.buf().printf(translator::translate("Remove %u vehicles from %u Consists. Sales: %s; monthly fixed change: %s; net: %s."),
			affected_vehicles, affected_convoys, proceeds, fixed, net);
	}
	else
	{
		lb_cost.buf().printf(translator::translate("Replace %u vehicles in %u Consists. Purchase: %s; upgrades: %s; sales: %s; monthly fixed change: %s; net: %s."),
			affected_vehicles, affected_convoys, cost, upgrade_cost, proceeds, fixed, net);
	}
	lb_cost.update();

	cbuffer_t warnings;
	if (type_tab  &&  !remove_type  &&  target_selection == 0)
	{
		warnings.append(translator::translate("Choose a replacement type."));
		warnings.append("\n");
		invalid_consists++;
	}
	else if (type_tab  &&  remove_type)
	{
		warnings.append(translator::translate("The selected type is removed from every selected consist."));
		warnings.append("\n");
	}
	if (type_tab  &&  !remove_type  &&  target != NULL  &&  target == settings.source)
	{
		warnings.append(translator::translate("The target type is the same as the source type."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (type_tab  &&  affected_convoys == 0  &&  invalid_consists == 0)
	{
		warnings.append(translator::translate("No selected consist contains this type."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (!type_tab  &&  composition.empty())
	{
		warnings.append(translator::translate("Choose a replacement composition."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (!type_tab  &&  affected_convoys == 0  &&  !composition.empty())
	{
		warnings.append(translator::translate("No consist matches the selected scope."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (empty_recipes != 0  &&  type_tab  &&  remove_type)
	{
		warnings.append(translator::translate("Removing the type would leave a consist with no vehicles."));
		warnings.append("\n");
	}
	if (settings.source != NULL  &&  settings.source->get_upgrades_count() > 0  &&  retain)
	{
		warnings.append(translator::translate("Retaining vehicles prevents in-place upgrades."));
		warnings.append("\n");
	}
	if (world()->get_settings().get_simplified_maintenance()
		&& (settings.timing == replace_data_t::on_maintenance
			|| settings.timing == replace_data_t::on_overhaul))
	{
		warnings.append(translator::translate("Choose a timing other than maintenance or overhaul."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (!player->can_afford(totals.net()))
	{
		warnings.append(translator::translate("The company cannot afford the purchases."));
		warnings.append("\n");
		affordability++;
	}
	bt_confirm.enable(invalid_consists + affordability == 0);
	lb_warnings.buf().append(warnings);
	lb_warnings.update();
	refit_height();
}

bool fleet_replace_frame_t::action_triggered(gui_action_creator_t *component, value_t extra)
{
	if (component == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	if (component == &bt_confirm)
	{
		settings.line_id = selected_line();
		settings.convoy_id = selected_convoy();
		settings.timing = selected_timing();
		settings.flags = selected_flags();
		if (type_mode())
		{
			if (bt_remove_type.pressed)
			{
				settings.target = NULL;
			}
			else
			{
				const int selection = cb_target.get_selection();
				if (selection == 0)
				{
					return true;
				}
				settings.target = target_types[selection - 1];
			}
			send_fleet_action(player, 0, settings);
		}
		else
		{
			settings.target = NULL;
			settings.composition[0] = 0;
			for (const vehicle_desc_t *desc : replacement_composition)
			{
				if (desc == NULL)
				{
					continue;
				}
				if (settings.composition[0] != 0)
				{
					strncat(settings.composition, ";", lengthof(settings.composition) - strlen(settings.composition) - 1);
				}
				strncat(settings.composition, desc->get_name(), lengthof(settings.composition) - strlen(settings.composition) - 1);
			}
			send_fleet_action(player, 12, settings);
		}
		destroy_win(this);
		return true;
	}
	if (component == &replace_tabs)
	{
		update_scope_hint();
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == &replace_convoi)
	{
		// A click on the replacement strip removes that vehicle, exactly as a
		// click on the depot window's formation strip does. In type mode the
		// strip is a computed preview, so the click does nothing.
		if (!type_mode())
		{
			convoy_assembler.image_from_convoi_list(extra.i);
		}
		return true;
	}
	if (component == &cb_target)
	{
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == &bt_remove_type)
	{
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == &bt_when_immediate)
	{
		settings.timing = replace_data_t::immediate;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_when_manual)
	{
		settings.timing = replace_data_t::manual;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_when_maintenance)
	{
		settings.timing = replace_data_t::on_maintenance;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_when_overhaul)
	{
		settings.timing = replace_data_t::on_overhaul;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_when_replenish)
	{
		settings.timing = replace_data_t::on_replenish;
		update_timing_buttons();
		update_preview();
		return true;
	}
	update_preview();
	return true;
}

fleet_management_frame_t::fleet_management_frame_t() : fleet_management_frame_t(welt->get_active_player())
{
}

fleet_management_frame_t::fleet_management_frame_t(player_t *player) :
	gui_frame_t(translator::translate("Fleet Management"), player),
	player(player),
	type_detail_scroll(&type_detail, false, true),
	line_detail_scroll(&line_detail, false, true)
{
	// The frame's root container needs a layout before components are added;
	// without it the tab panel keeps zero size and the window draws blank.
	set_table_layout(1, 0);

	type_list.set_skin_type(gui_scrolled_list_t::listskin);
	maintenance_list.set_skin_type(gui_scrolled_list_t::listskin);
	lines_list.set_skin_type(gui_scrolled_list_t::listskin);
	for_sale_list.set_skin_type(gui_scrolled_list_t::listskin);
	recent_disposals_list.set_skin_type(gui_scrolled_list_t::listskin);
	policy_log_list.set_skin_type(gui_scrolled_list_t::listskin);

	// gui_textinput_t holds a pointer to the caller's buffer and starts with a
	// null pointer. Give the name filter its buffer before any refresh reads it.
	name_filter.set_text(name_filter_buffer, lengthof(name_filter_buffer));

	// Fleet page.
	page_fleet.set_table_layout(1, 0);
	page_fleet.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	gui_aligned_container_t *filter_row = page_fleet.add_table(3, 1);
	filter_row->set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	filter_row->add_component(&name_filter);
	bt_filter.init(button_t::roundbox, translator::translate("Apply filter"));
	bt_filter.set_tooltip(translator::translate("Apply the name and status filters"));
	bt_filter.add_listener(this);
	filter_row->add_component(&bt_filter);
	for (uint8 i = 0; i <= fleet_status_count; i++)
	{
		status_filter.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(
			i == fleet_status_count ? translator::translate("All statuses") : fleet_status_name(i), SYSCOL_TEXT);
	}
	status_filter.set_selection(fleet_status_count);
	status_filter.set_tooltip(translator::translate("Filter by Fleet Status"));
	status_filter.add_listener(this);
	filter_row->add_component(&status_filter);
	page_fleet.end_table();
	page_fleet.add_component(&lb_fleet_summary);

	// The type list and the selected type's detail sit side by side. The left
	// side is the waytype tab strip and the type table; the right side is the
	// detail pane, which scrolls independently.
	fleet_split.set_table_layout(2, 0);
	fleet_split.set_spacing(scr_size(D_H_SPACE, 0));

	fleet_list_page.set_table_layout(1, 0);
	fleet_list_page.set_spacing(scr_size(0, 0));
	fleet_list_page.add_component(&fleet_header);
	type_list.set_maximize(true);
	type_list.set_checkered(true);
	type_list.add_listener(this);
	fleet_list_page.add_component(&type_list);
	build_fleet_header();
	waytype_tabs.init_tabs(&fleet_list_page);
	waytype_tabs.add_listener(this);
	fleet_left.set_table_layout(1, 0);
	fleet_left.add_component(&waytype_tabs);

	// The common actions are buttons under the list. The remaining actions sit
	// in one selector so that the window does not present eleven controls.
	gui_aligned_container_t *primary_actions = fleet_left.add_table(3, 1);
	primary_actions->set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	bt_replace.init(button_t::roundbox | button_t::flexible, translator::translate("Replace..."));
	bt_replace.set_tooltip(translator::translate("Replace the selected type, or remove it from the fleet"));
	bt_replace.add_listener(this);
	primary_actions->add_component(&bt_replace);
	bt_send_depot.init(button_t::roundbox | button_t::flexible, translator::translate("Send to depot"));
	bt_send_depot.set_tooltip(translator::translate("Send every Consist that contains the type to a depot"));
	bt_send_depot.add_listener(this);
	primary_actions->add_component(&bt_send_depot);
	bt_scrap.init(button_t::roundbox | button_t::flexible, translator::translate("Scrap..."));
	bt_scrap.set_tooltip(translator::translate("Send Consists that contain the type to a depot and scrap the type on arrival"));
	bt_scrap.add_listener(this);
	primary_actions->add_component(&bt_scrap);
	fleet_left.end_table();

	gui_aligned_container_t *more_actions_row = fleet_left.add_table(3, 1);
	more_actions_row->set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	more_actions_row->new_component<gui_label_t>(translator::translate("More actions:"));
	for (const uint8 action : fleet_more_action_indices)
	{
		more_actions.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(
			translator::translate(fleet_action_names[action]), SYSCOL_TEXT);
	}
	more_actions.set_selection(0);
	more_actions.set_width_fixed(true);
	more_actions.set_size(scr_size(D_BUTTON_WIDTH * 2, D_EDIT_HEIGHT));
	more_actions.add_listener(this);
	more_actions_row->add_component(&more_actions);
	bt_more_go.init(button_t::roundbox, translator::translate("Go"));
	bt_more_go.set_tooltip(translator::translate("Open the selected additional action"));
	bt_more_go.add_listener(this);
	more_actions_row->add_component(&bt_more_go);
	fleet_left.end_table();

	fleet_split.add_component(&fleet_left);
	type_detail.set_table_layout(1, 0);
	type_detail.set_alignment(ALIGN_TOP | ALIGN_LEFT);
	type_detail.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	type_detail.new_component<gui_label_t>(translator::translate("Select a vehicle type to see its details."));
	type_detail.new_component<gui_fill_t>(true, true);
	type_detail_scroll.set_component(&type_detail);
	fleet_split.add_component(&type_detail_scroll);
	page_fleet.add_component(&fleet_split);

	bt_replace.enable(false);
	bt_send_depot.enable(false);
	bt_scrap.enable(false);
	bt_more_go.enable(false);
	bt_spec_toggle.init(button_t::roundbox, translator::translate("Show specification"));
	bt_spec_toggle.set_tooltip(translator::translate("Show or hide the technical specification of the selected type"));
	bt_spec_toggle.add_listener(this);

	// Maintenance tab: summary, job list and the two queue-order controls.
	page_maintenance.set_table_layout(1, 0);
	page_maintenance.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	gui_aligned_container_t *maintenance_head = page_maintenance.add_table(1, 1);
	maintenance_head->add_component(&lb_maintenance_summary);
	page_maintenance.end_table();
	maintenance_list.set_maximize(true);
	maintenance_list.set_checkered(true);
	maintenance_list.add_listener(this);
	maintenance_header.set_table_layout(6, 1);
	maintenance_header.set_spacing(scr_size(D_H_SPACE, 0));
	maintenance_header.set_shrink_to_min(true);
	add_fleet_header_cell(&maintenance_header, "Type", gui_label_t::left);
	add_fleet_header_cell(&maintenance_header, "Depot", gui_label_t::left);
	add_fleet_header_cell(&maintenance_header, "Job", gui_label_t::left);
	add_fleet_header_cell(&maintenance_header, "Queue", gui_label_t::right);
	add_fleet_header_cell(&maintenance_header, "Remaining", gui_label_t::right);
	add_fleet_header_cell(&maintenance_header, "Consist", gui_label_t::left);
	page_maintenance.add_component(&maintenance_header);
	page_maintenance.add_component(&maintenance_list);
	gui_aligned_container_t *maintenance_buttons = page_maintenance.add_table(2, 1);
	bt_prioritise.init(button_t::roundbox, translator::translate("Prioritise"));
	bt_prioritise.set_tooltip(translator::translate("Move the selected Consist's job to the front of its depot queue"));
	bt_prioritise.add_listener(this);
	maintenance_buttons->add_component(&bt_prioritise);
	bt_deprioritise.init(button_t::roundbox, translator::translate("Deprioritise"));
	bt_deprioritise.set_tooltip(translator::translate("Move the selected Consist's job to the back of its depot queue"));
	bt_deprioritise.add_listener(this);
	maintenance_buttons->add_component(&bt_deprioritise);
	page_maintenance.end_table();

	page_lines.set_table_layout(1, 0);
	page_lines.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	page_lines.add_component(&lb_lines_summary);

	lines_split.set_table_layout(2, 0);
	lines_split.set_spacing(scr_size(D_H_SPACE, 0));
	lines_left.set_table_layout(1, 0);
	lines_list.set_maximize(true);
	lines_list.set_checkered(true);
	lines_list.add_listener(this);
	lines_header.set_table_layout(5, 1);
	lines_header.set_spacing(scr_size(0, 0));
	lines_header.set_shrink_to_min(true);
	static const char *const line_titles[5] = { "Line", "Consists", "Required", "Shortfall", "Note" };
	for (uint8 i = 0; i < 5; i++)
	{
		gui_table_header_t *header = lines_header.new_component<gui_table_header_t>(
			translator::translate(line_titles[i]), SYSCOL_TH_BACKGROUND_LEFT,
			i == 4 ? gui_label_t::left : (i == 0 ? gui_label_t::left : gui_label_t::right));
		header->set_flexible(false, false);
		header->set_fixed_width(line_column_widths[i]);
	}
	lines_left.add_component(&lines_header);
	lines_left.add_component(&lines_list);
	// Reserve the width that the five columns need, so the line list does not
	// need a horizontal scrollbar.
	lines_left.new_component<gui_margin_t>(620, 1);
	lines_split.add_component(&lines_left);

	line_detail.set_table_layout(1, 0);
	line_detail.set_alignment(ALIGN_TOP | ALIGN_LEFT);
	line_detail.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	line_detail.new_component<gui_label_t>(translator::translate("Select a line to see its Depot Consist Orders."));
	line_detail.new_component<gui_fill_t>(true, true);
	line_detail_scroll.set_component(&line_detail);
	lines_split.add_component(&line_detail_scroll);
	page_lines.add_component(&lines_split);

	page_disposals.set_table_layout(1, 0);
	page_disposals.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	page_disposals.add_component(&lb_disposals_summary);
	page_disposals.new_component<gui_label_t>("For sale", SYSCOL_TEXT_TITLE);
	for_sale_list.set_maximize(true);
	for_sale_list.set_checkered(true);
	for_sale_header.set_table_layout(4, 1);
	for_sale_header.set_spacing(scr_size(0, 0));
	for_sale_header.set_shrink_to_min(true);
	static const char *const for_sale_titles[4] = { "Month", "Type", "Asking price", "Depot" };
	for (uint8 i = 0; i < 4; i++)
	{
		gui_table_header_t *header = for_sale_header.new_component<gui_table_header_t>(
			translator::translate(for_sale_titles[i]), SYSCOL_TH_BACKGROUND_LEFT,
			i == 0 || i == 2 ? gui_label_t::right : gui_label_t::left);
		header->set_flexible(false, false);
		header->set_fixed_width(for_sale_widths[i]);
	}
	page_disposals.add_component(&for_sale_header);
	page_disposals.add_component(&for_sale_list);
	page_disposals.new_component<gui_divider_t>();
	page_disposals.new_component<gui_label_t>("Recent disposals", SYSCOL_TEXT_TITLE);
	recent_disposals_list.set_maximize(true);
	recent_disposals_list.set_checkered(true);
	recent_disposals_header.set_table_layout(7, 1);
	recent_disposals_header.set_spacing(scr_size(0, 0));
	recent_disposals_header.set_shrink_to_min(true);
	static const char *const recent_disposal_titles[7] = { "Month", "Type", "Count", "Outcome", "Amount", "Depot", "Buyer" };
	for (uint8 i = 0; i < 7; i++)
	{
		gui_table_header_t *header = recent_disposals_header.new_component<gui_table_header_t>(
			translator::translate(recent_disposal_titles[i]), SYSCOL_TH_BACKGROUND_LEFT,
			i == 0 || i == 2 || i == 4 ? gui_label_t::right : gui_label_t::left);
		header->set_flexible(false, false);
		header->set_fixed_width(recent_disposal_widths[i]);
	}
	page_disposals.add_component(&recent_disposals_header);
	page_disposals.add_component(&recent_disposals_list);

	page_policies.set_table_layout(1, 0);
	page_policies.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	page_policies.add_component(&lb_policies_summary);
	policies_table.set_table_layout(4, 0);
	policies_table.set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	for (uint8 i = 0; i < player_t::fleet_policy_count; i++)
	{
		gui_label_t *name = policies_table.new_component<gui_label_t>(player_t::fleet_policy_names[i]);
		name->set_fixed_width(220);
		gui_label_t *description = policies_table.new_component<gui_label_t>(fleet_policy_descriptions[i]);
		description->set_fixed_width(660);
		policy_mode_labels[i].init(SYSCOL_TEXT);
		policy_mode_labels[i].set_fixed_width(80);
		policies_table.add_component(&policy_mode_labels[i]);
		if (i < toggled_policy_count)
		{
			policy_toggle[i].init(button_t::square_automatic, i == 0 ? "Run automatically" : "Buy new first");
			policy_toggle[i].set_tooltip(i == 0
				? "Set the home depot of a due Consist to the depot on its line with the shortest maintenance queue."
				: "Buy new vehicles first. Clear this box to use matching depot stock first.");
			policy_toggle[i].add_listener(this);
			policies_table.add_component(&policy_toggle[i]);
		}
		else
		{
			policy_config[i].init(button_t::roundbox, "Configure");
			policy_config[i].add_listener(this);
			policies_table.add_component(&policy_config[i]);
		}
	}
	page_policies.add_component(&policies_table);
	page_policies.new_component<gui_divider_t>();
	page_policies.new_component<gui_label_t>("Policy log", SYSCOL_TEXT_TITLE);
	policy_log_list.set_maximize(true);
	policy_log_list.set_checkered(true);
	policy_log_header.set_table_layout(5, 1);
	policy_log_header.set_spacing(scr_size(D_H_SPACE, 0));
	policy_log_header.set_shrink_to_min(true);
	add_fleet_header_cell(&policy_log_header, "Month", gui_label_t::right);
	add_fleet_header_cell(&policy_log_header, "Policy", gui_label_t::left);
	add_fleet_header_cell(&policy_log_header, "Reason", gui_label_t::left);
	add_fleet_header_cell(&policy_log_header, "Result", gui_label_t::left);
	add_fleet_header_cell(&policy_log_header, "Affected", gui_label_t::right);
	page_policies.add_component(&policy_log_header);
	page_policies.add_component(&policy_log_list);

	tabs.add_tab(&page_fleet, translator::translate("Fleet"));
	tabs.add_tab(&page_maintenance, translator::translate("Maintenance"));
	tabs.add_tab(&page_lines, translator::translate("Lines"));
	tabs.add_tab(&page_disposals, translator::translate("Disposals"));
	tabs.add_tab(&page_policies, translator::translate("Policies"));
	tabs.add_listener(this);
	add_component(&tabs);

	set_resizemode(diagonal_resize);
	fill_all();
	reset_min_windowsize();
	const scr_size min_size = get_min_windowsize();
	// The list and the detail pane are side by side, so open wide enough for
	// both. The display bounds keep the window on screen.
	set_windowsize(scr_size(
		min(display_get_width() - 40, max(min_size.w, (scr_coord_val)1300)),
		min(display_get_height() - 100, max(min_size.h, (scr_coord_val)900))));
}

void fleet_management_frame_t::build_fleet_header()
{
	// The type name column has a fixed width so that the count columns always
	// fit inside the window. A wider window leaves blank space to the right of
	// the table rather than stretching the name column.
	fleet_type_width = 220;

	fleet_header.remove_all();
	fleet_header.set_table_layout(LABEL_COLUMNS, 1);
	fleet_header.set_spacing(scr_size(0, 0));
	fleet_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE + 2 * D_SCROLLBAR_WIDTH, 0));
	fleet_header.set_shrink_to_min(true);
	for (uint8 i = 0; i < LABEL_COLUMNS; i++)
	{
		gui_table_header_t *header = fleet_header.new_component<gui_table_header_t>(
			translator::translate(fleet_column_titles[i]), SYSCOL_TH_BACKGROUND_LEFT,
			i == 0 ? gui_label_t::left : gui_label_t::right);
		// set_flexible() writes the fixed-width flag, so set it before the
		// numeric width, which must be the last write.
		header->set_flexible(false, false);
		header->set_fixed_width(i == 0 ? fleet_type_width : fleet_column_width(i));
		header->set_tooltip(translator::translate(fleet_column_tooltips[i]));
	}
	// Lay the rebuilt header out now. The page is not resized when the header
	// is rebuilt, so without this the new cells keep their construction
	// positions and all draw at the left edge.
	fleet_header.set_size(fleet_header.get_min_size());
}

void fleet_management_frame_t::fill_fleet()
{
	build_fleet_header();
	type_list.clear_elements();

	vector_tpl<fleet_type_data_t> types;
	collect_fleet_types(player, types);

	const waytype_t active_waytype = waytype_tabs.get_active_tab_index() == 0 ? ignore_wt : waytype_tabs.get_active_tab_waytype();
	const int status_selection = status_filter.get_selection();
	const uint8 status_limit = status_selection < 0 || status_selection >= fleet_status_count ? (uint8)fleet_status_count : (uint8)status_selection;
	char name_filter_text[256];
	name_filter_text[0] = 0;
	if (name_filter.get_text()[0] != 0)
	{
		strncpy(name_filter_text, name_filter.get_text(), lengthof(name_filter_text) - 1);
		name_filter_text[lengthof(name_filter_text) - 1] = 0;
	}

	sint64 total_fixed = 0;
	uint32 total_vehicles = 0;
	for (uint32 t = 0; t < types.get_count(); t++)
	{
		fleet_type_data_t &data = types[t];
		if (active_waytype != ignore_wt  &&  data.desc->get_waytype() != active_waytype)
		{
			continue;
		}
		if (status_limit < fleet_status_count  &&  data.status[status_limit] == 0)
		{
			continue;
		}
		if (name_filter_text[0] != 0  &&  strstr(translator::translate(data.desc->get_name()), name_filter_text) == NULL)
		{
			continue;
		}
		total_fixed += data.fixed_cost;
		total_vehicles += data.count;

		fleet_row_t *row = new fleet_row_t(LABEL_COLUMNS);
		row->desc = data.desc;
		row->set_fleet_columns(fleet_type_width);
		row->set_name_cell(translator::translate(data.desc->get_name()), data.desc->get_base_image(), player->get_player_nr());
		row->set_cell(1, data.count);
		row->set_cell(2, data.status[7], data.status[7] == 0 ? SYSCOL_TEXT_INACTIVE : SYSCOL_TEXT);
		const uint16 attention = data.due_maintenance + data.due_overhaul;
		row->set_cell(3, attention, attention == 0 ? SYSCOL_TEXT_INACTIVE : COL_DANGER);
		char fixed_text[64];
		money_to_string(fixed_text, (double)welt->calc_adjusted_monthly_figure(data.fixed_cost) / 100.0, false);
		row->set_cell(4, fixed_text);
		type_list.take_component(row);
	}

	char cost_text[64];
	money_to_string(cost_text, (double)welt->calc_adjusted_monthly_figure(total_fixed) / 100.0, false);
	lb_fleet_summary.buf().printf(translator::translate("Owned vehicles: %u; monthly fixed cost: %s"),
		total_vehicles, cost_text);
	lb_fleet_summary.update();
	// Refresh the selected type's detail pane.
	if (selected_type != NULL)
	{
		fill_type_detail();
	}
	// Lay the new rows out before the next draw. The list only resizes its
	// container when the container's minimum size changes during a draw, so a
	// list that is refilled between draws must recalculate the container itself.
	type_list.sort(0);
}

void fleet_management_frame_t::fill_type_detail()
{
	type_detail.remove_all();
	type_detail.set_table_layout(1, 0);
	type_detail.set_alignment(ALIGN_TOP | ALIGN_LEFT);
	type_detail.set_spacing(scr_size(0, D_V_SPACE));
	type_detail.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));

	if (selected_type == NULL  ||  player == NULL)
	{
		type_detail.new_component<gui_label_t>(translator::translate("Select a vehicle type to see its details."));
		type_detail.new_component<gui_fill_t>(true, true);
		bt_replace.enable(false);
		bt_send_depot.enable(false);
		bt_scrap.enable(false);
		bt_more_go.enable(false);
		return;
	}

	vector_tpl<fleet_type_data_t> types;
	collect_fleet_types(player, types);
	fleet_type_data_t *data = NULL;
	for (uint32 t = 0; t < types.get_count(); t++)
	{
		if (types[t].desc == selected_type)
		{
			data = &types[t];
			break;
		}
	}
	if (data == NULL)
	{
		selected_type = NULL;
		type_detail.new_component<gui_label_t>(translator::translate("The selected type is no longer in the fleet."));
		bt_replace.enable(false);
		bt_send_depot.enable(false);
		bt_scrap.enable(false);
		bt_more_go.enable(false);
		return;
	}

	bt_replace.enable(true);
	bt_send_depot.enable(true);
	bt_scrap.enable(true);
	bt_more_go.enable(true);

	// The type name and a plain-language count of where its vehicles are.
	gui_label_t *title = type_detail.new_component<gui_label_t>(translator::translate(data->desc->get_name()));
	title->set_color(SYSCOL_TEXT_TITLE);
	title->set_tooltip(translator::translate(data->desc->get_name()));

	gui_label_buf_t *summary = type_detail.new_component<gui_label_buf_t>();
	summary->buf().printf(translator::translate("%u owned:"), data->count);
	bool first_status = true;
	for (uint8 s = 0; s < fleet_status_count; s++)
	{
		if (data->status[s] == 0)
		{
			continue;
		}
		summary->buf().append(first_status ? " " : ", ");
		summary->buf().printf("%u %s", data->status[s], fleet_status_name(s));
		first_status = false;
	}
	summary->update();

	// The complete status breakdown. A zero count is shown in the inactive
	// colour so that the row is present but visibly empty.
	type_detail.new_component<gui_label_t>("Fleet status", SYSCOL_TEXT_TITLE);
	gui_aligned_container_t *status_table = type_detail.add_table(2, 0);
	status_table->set_spacing(scr_size(D_H_SPACE, 1));
	status_table->set_shrink_to_min(true);
	for (uint8 s = 0; s < fleet_status_count; s++)
	{
		gui_label_buf_t *name = status_table->new_component<gui_label_buf_t>(
			data->status[s] == 0 ? SYSCOL_TEXT_INACTIVE : SYSCOL_TEXT);
		name->buf().append(fleet_status_name(s));
		name->update();
		gui_label_buf_t *count = status_table->new_component<gui_label_buf_t>(
			data->status[s] == 0 ? SYSCOL_TEXT_INACTIVE : SYSCOL_TEXT, gui_label_t::right);
		count->set_fixed_width(40);
		count->buf().printf("%u", data->status[s]);
		count->update();
	}
	type_detail.end_table();

	// The lines and depots that use the type.
	gui_label_buf_t *lines_label = type_detail.new_component<gui_label_buf_t>();
	lines_label->buf().append(translator::translate("Lines: "));
	if (data->lines.empty())
	{
		lines_label->buf().append(translator::translate("none"));
	}
	else
	{
		for (uint32 i = 0; i < data->lines.get_count(); i++)
		{
			lines_label->buf().append(i == 0 ? "" : ", ");
			lines_label->buf().append(data->lines[i]->get_name());
		}
	}
	lines_label->update();

	gui_label_buf_t *depots_label = type_detail.new_component<gui_label_buf_t>();
	depots_label->buf().append(translator::translate("Depots: "));
	if (data->depots.empty())
	{
		depots_label->buf().append(translator::translate("none"));
	}
	else
	{
		for (uint32 i = 0; i < data->depots.get_count(); i++)
		{
			depots_label->buf().append(i == 0 ? "" : ", ");
			depots_label->buf().append(data->depots[i]->get_name());
		}
	}
	depots_label->update();

	// The four fleet-level values.
	gui_aligned_container_t *values = type_detail.add_table(2, 0);
	values->set_spacing(scr_size(D_H_SPACE, 1));
	const auto add_value = [&](const char *name, const char *value) {
		values->new_component<gui_label_t>(translator::translate(name));
		gui_label_buf_t *label = values->new_component<gui_label_buf_t>();
		label->buf().append(value);
		label->update();
	};
	char value_text[64], fixed_text[64], age_text[64], upgrade_text[256];
	money_to_string(value_text, (double)data->value / 100.0, false);
	money_to_string(fixed_text, (double)welt->calc_adjusted_monthly_figure(data->fixed_cost) / 100.0, false);
	snprintf(age_text, lengthof(age_text), "%.1f", data->count > 0 ? (double)data->age_sum / data->count : 0.0);
	if (data->desc->get_upgrades_count() > 0)
	{
		const vehicle_desc_t *upgrade = data->desc->get_upgrades(0);
		snprintf(upgrade_text, lengthof(upgrade_text),
			data->count == 1 ? translator::translate("%s (1 vehicle)") : translator::translate("%s (%u vehicles)"),
			upgrade != NULL ? translator::translate(upgrade->get_name()) : translator::translate("None"),
			data->count);
	}
	else
	{
		strcpy(upgrade_text, translator::translate("None"));
	}
	add_value("Owned value", value_text);
	add_value("Monthly fixed cost", fixed_text);
	add_value("Average age", age_text);
	add_value("Upgrade", upgrade_text);
	type_detail.end_table();

	// The individual vehicles of the type.
	type_detail.new_component<gui_label_t>(translator::translate("Vehicles"), SYSCOL_TEXT_TITLE);
	gui_aligned_container_t *item_head = type_detail.add_table(6, 1);
	item_head->set_spacing(scr_size(0, 0));
	item_head->set_shrink_to_min(true);
	static const char *const item_titles[6] = { "Where", "Fleet status", "Age", "Odometer", "Since o/haul", "Job" };
	for (uint8 i = 0; i < 6; i++)
	{
		gui_table_header_t *header = item_head->new_component<gui_table_header_t>(
			translator::translate(item_titles[i]), SYSCOL_TH_BACKGROUND_LEFT,
			i >= 2  &&  i <= 4 ? gui_label_t::right : gui_label_t::left);
		header->set_flexible(false, false);
		header->set_fixed_width(fleet_item_widths[i]);
	}
	type_detail.end_table();
	if (data->vehicles.empty())
	{
		type_detail.new_component<gui_label_t>(translator::translate("No vehicles of this type."));
	}
	for (vehicle_t *const v : data->vehicles)
	{
		fleet_row_t *row = new fleet_row_t(6);
		row->set_column_widths(fleet_item_widths, 6);
		char where[256], age[32], odometer[64], since[64], job[128];
		const convoi_t *cnv = v->get_convoi();
		if (cnv != NULL)
		{
			snprintf(where, lengthof(where), "%s", cnv->get_name());
		}
		else
		{
			snprintf(where, lengthof(where), "%s", translator::translate("Loose"));
		}
		snprintf(age, lengthof(age), "%i", welt->get_current_month() - v->get_purchase_time());
		snprintf(odometer, lengthof(odometer), "%i", v->get_km_since_new());
		uint32 used = 0;
		if (v->get_desc()->get_max_distance_between_overhauls() > 0)
		{
			used = v->get_km_since_last_overhaul();
		}
		else if (v->get_desc()->get_max_months_between_overhauls() > 0)
		{
			used = v->get_months_since_last_overhaul();
		}
		snprintf(since, lengthof(since), "%u", used);
		if (v->has_depot_job())
		{
			snprintf(job, lengthof(job), "%s %u %i", translator::translate("Depot job"),
				v->get_depot_queue_index(), (sint32)(v->get_depot_release_time() - welt->get_ticks()));
		}
		else
		{
			job[0] = 0;
		}
		row->set_cell(0, where);
		row->set_cell(1, fleet_status_name(fleet_status_of(v)));
		row->set_cell(2, age);
		row->set_cell(3, odometer);
		row->set_cell(4, since);
		row->set_cell(5, job);
		type_detail.take_component(row);
	}

	// The specification is behind a toggle so that the common case is the
	// summary and the vehicles, not a wall of technical data.
	type_detail.new_component<gui_divider_t>();
	bt_spec_toggle.set_text(show_spec ? "Hide specification" : "Show specification");
	type_detail.add_component(&bt_spec_toggle);
	fill_type_spec(data->desc);
	type_spec.set_visible(show_spec);
	type_detail.add_component(&type_spec);
	type_detail.new_component<gui_fill_t>(true, true);

	// The detail is rebuilt between draws, so lay it out now. The scrollpane
	// supplies the available client width.
	scr_size detail_size = type_detail_scroll.get_client().get_size();
	if (detail_size.w <= 0)
	{
		detail_size = type_detail.get_min_size();
	}
	detail_size.w = max(detail_size.w, type_detail.get_min_size().w);
	detail_size.h = type_detail.get_min_size().h;
	type_detail.set_size(detail_size);
}

void fleet_management_frame_t::fill_type_spec(const vehicle_desc_t *desc)
{
	type_spec.remove_all();
	type_spec.set_table_layout(2, 0);
	type_spec.set_spacing(scr_size(D_H_SPACE, 1));
	type_spec.set_margin(scr_size(0, D_V_SPACE), scr_size(0, 0));
	type_spec.set_shrink_to_min(true);
	if (desc == NULL)
	{
		return;
	}

	char text[256], money[64];
	const auto add_row = [&](const char *key, const char *value, PIXVAL color = SYSCOL_TEXT, const char *tooltip = NULL) {
		gui_table_header_t *header = type_spec.new_component<gui_table_header_t>(key, SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
		if (tooltip != NULL)
		{
			header->set_tooltip(tooltip);
		}
		gui_table_cell_buf_t *cell = type_spec.new_component<gui_table_cell_buf_t>();
		cell->set_color(color);
		cell->buf().append(value);
		cell->update();
	};

	money_to_string(money, desc->get_value() / 100.0, false);
	add_row("Price", money);

	money_to_string(money, desc->get_running_cost() / 100.0, false);
	snprintf(text, lengthof(text), "%s/km", money);
	add_row("Maintenance per km", desc->get_running_cost() > 0 ? text : "-", desc->get_running_cost() > 0 ? SYSCOL_TEXT : SYSCOL_TEXT_WEAK);

	money_to_string(money, desc->get_adjusted_monthly_fixed_cost() / 100.0, false);
	text[0] = 0;
	strcat(text, money);
	strcat(text, "/month");
	add_row("Fixed maintenance per month", desc->get_adjusted_monthly_fixed_cost() > 0 ? text : "-", desc->get_adjusted_monthly_fixed_cost() > 0 ? SYSCOL_TEXT : SYSCOL_TEXT_WEAK);

	const bool multi_mode = desc->get_traction_mode_count() > 1;
	if (!multi_mode)
	{
		const vehicle_desc_t::engine_t mode_type = desc->get_engine_type((uint8)0);
		const char *fuel_unit = vehicle_desc_t::get_fuel_unit_name(mode_type);
		if (desc->get_reference_fuel_per_km() > 0)
		{
			snprintf(text, lengthof(text), "%u %s/km", desc->get_reference_fuel_per_km(), fuel_unit);
			add_row("Fuel rate", text);
			const sint64 fuel_cost_per_km = (desc->get_fuel_cost_per_unit() * desc->get_reference_fuel_per_km()) / world()->get_settings().get_fuel_unit_cost_divider();
			const sint64 fuel_duty_per_km = (desc->get_fuel_duty_per_unit() * desc->get_reference_fuel_per_km()) / world()->get_settings().get_fuel_unit_cost_divider();
			money_to_string(money, (double)(fuel_cost_per_km + fuel_duty_per_km) / 100.0, false);
			snprintf(text, lengthof(text), "%s/km", money);
			add_row("Fuel cost per km", text);
			if (fuel_duty_per_km != 0)
			{
				money_to_string(money, (double)fuel_duty_per_km / 100.0, false);
				snprintf(text, lengthof(text), "%s/km", money);
				add_row("of which fuel duty", text);
			}
			else
			{
				add_row("of which fuel duty", "-", SYSCOL_TEXT_WEAK);
			}
		}
		const sint64 aux_cost_per_hour = ((desc->get_fuel_cost_per_unit() + desc->get_fuel_duty_per_unit()) * (sint64)desc->get_aux_fuel_per_hour()) / world()->get_settings().get_fuel_unit_cost_divider();
		if (aux_cost_per_hour > 0)
		{
			money_to_string(money, (double)aux_cost_per_hour / 100.0, false);
			snprintf(text, lengthof(text), "%s/h", money);
			add_row("Auxiliary fuel cost per hour", text, SYSCOL_TEXT, translator::translate("Fuel drawn per hour for idling and standing loads, costed at the mode's fuel price including fuel duty."));
		}
		else
		{
			add_row("Auxiliary fuel cost per hour", "-", SYSCOL_TEXT_WEAK, translator::translate("Fuel drawn per hour for idling and standing loads, costed at the mode's fuel price including fuel duty."));
		}
		if (desc->get_regen_braking_percent() > 0)
		{
			snprintf(text, lengthof(text), "%u %%", desc->get_regen_braking_percent());
			add_row("Regenerative braking", text);
		}
		else
		{
			add_row("Regenerative braking", "-", SYSCOL_TEXT_WEAK);
		}
	}

	// Staff wages are rounded up per staff type, matching convoi_t::get_salaries().
	sint64 total_staff_cost = 0;
	const sint32 monthyear = world()->get_timeline_year_month();
	for (uint16 i = 0; i < MAX_STAFF_TYPES; i++)
	{
		const uint32 staff_hundredths = desc->get_staff_hundredths((uint8)i);
		const uint32 drivers = desc->get_drivers((uint8)i);
		if (staff_hundredths == 0  &&  drivers == 0)
		{
			continue;
		}
		const uint32 staff = ((staff_hundredths + 99) / 100) + drivers;
		total_staff_cost += ((sint64)world()->get_staff_salary(monthyear, (uint8)i) * staff);
	}
	total_staff_cost = world()->calc_adjusted_monthly_figure(total_staff_cost);
	money_to_string(money, (double)total_staff_cost / 100.0, false);
	snprintf(text, lengthof(text), "%s/month", money);
	add_row("Staff cost per month", text);

	if (desc->get_initial_overhaul_cost() > 0)
	{
		money_to_string(money, desc->get_initial_overhaul_cost() / 100.0, false);
		add_row("Initial overhaul cost", money);
	}

	char interval_value[64];
	if (desc->get_max_distance_between_overhauls() > 0)
	{
		char grouped_km[32];
		number_to_string(grouped_km, desc->get_max_distance_between_overhauls(), 0);
		snprintf(interval_value, lengthof(interval_value), "%s km", grouped_km);
		add_row("Overhaul interval (distance)", interval_value);
	}
	if (desc->get_max_months_between_overhauls() > 0)
	{
		const uint16 months = desc->get_max_months_between_overhauls();
		snprintf(interval_value, lengthof(interval_value), translator::translate(months < 2 ? "%i month" : "%i months"), (int)months);
		add_row("Overhaul interval (time)", interval_value);
	}
	if (desc->get_waytype() == air_wt  &&  desc->get_max_takeoffs() > 0)
	{
		const uint32 flight_cycles = desc->get_max_takeoffs();
		snprintf(interval_value, lengthof(interval_value), translator::translate(flight_cycles < 2 ? "%u flight cycle" : "%u flight cycles"), flight_cycles);
		add_row("Overhaul interval (flight cycles)", interval_value);
	}
	if (desc->get_maintenance_interval_km() > 0)
	{
		char grouped_km[32];
		number_to_string(grouped_km, desc->get_maintenance_interval_km(), 0);
		snprintf(interval_value, lengthof(interval_value), "%s km", grouped_km);
		add_row("Maintenance interval", interval_value);
	}
	if (desc->get_range() > 0)
	{
		char time_as_clock[32];
		world()->sprintf_time_secs(time_as_clock, sizeof(time_as_clock), desc->get_replenishment_seconds());
		add_row("Replenishment time", time_as_clock);
	}

	snprintf(text, lengthof(text), "%u %%", desc->get_starting_availability());
	add_row("Availability", text);

	if (desc->get_range() == 0)
	{
		add_row("Range", translator::translate("unlimited"));
	}
	else
	{
		snprintf(text, lengthof(text), "%i km", desc->get_range());
		add_row("Range", text);
	}

	snprintf(text, lengthof(text), "%i km/h", desc->get_topspeed());
	add_row("Max. speed", text);

	snprintf(text, lengthof(text), "%.1f t", desc->get_weight() / 1000.0);
	add_row("Weight", text);

	if (desc->get_power() > 0)
	{
		snprintf(text, lengthof(text), "%u kW / %u kN", desc->get_power(), desc->get_tractive_effort());
		add_row("Power", text);
	}
	else
	{
		add_row("Power", translator::translate("unpowered"));
	}

	if (multi_mode)
	{
		type_spec.new_component_span<gui_table_header_t>(translator::translate("Traction modes"), SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
		for (uint8 mode = 0; mode < desc->get_traction_mode_count(); mode++)
		{
			char key[64];
			snprintf(key, lengthof(key), "%u. %s", mode + 1,
				translator::translate(vehicle_builder_t::engine_type_names[(uint8)desc->get_engine_type(mode) + 1]));
			type_spec.new_component<gui_table_cell_t>(key, SYSCOL_TD_BACKGROUND, gui_label_t::left);

			// One row per mode in the specification table. Its value cell stacks
			// the mode's performance, fuel consumption and fuel cost on separate
			// lines so that the labelled text stays within the detail pane,
			// which does not scroll horizontally.
			gui_aligned_container_t *mode_cell = type_spec.add_table(1, 0);
			{
				gui_table_cell_buf_t *performance = mode_cell->new_component<gui_table_cell_buf_t>();
				if (desc->get_range(mode) > 0)
				{
					performance->buf().printf("%u kW, %u km/h, %u km", desc->get_power(mode), desc->get_topspeed(mode), desc->get_range(mode));
				}
				else
				{
					performance->buf().printf("%u kW, %u km/h, %s", desc->get_power(mode), desc->get_topspeed(mode), translator::translate("unlimited"));
				}
				performance->update();

				const char *const fuel_unit = vehicle_desc_t::get_fuel_unit_name(desc->get_engine_type(mode));
				gui_table_cell_buf_t *consumption = mode_cell->new_component<gui_table_cell_buf_t>();
				consumption->buf().printf("%s %u %s/km, ", translator::translate("Fuel rate"), desc->get_reference_fuel_per_km(mode), fuel_unit);
				consumption->buf().printf("%s ", translator::translate("Auxiliary fuel cost"));
				const sint64 aux_cost_per_hour = ((desc->get_fuel_cost_per_unit(mode) + desc->get_fuel_duty_per_unit(mode)) * (sint64)desc->get_aux_fuel_per_hour(mode)) / world()->get_settings().get_fuel_unit_cost_divider();
				consumption->buf().append_money((double)aux_cost_per_hour / 100.0, "/h");
				consumption->buf().printf(", %s %u %%", translator::translate("Regenerative braking"), desc->get_regen_braking_percent(mode));
				consumption->set_tooltip(translator::translate("Fuel drawn per hour for idling and standing loads, costed at the mode's fuel price including fuel duty."));
				consumption->update();

				const sint64 fuel_cost_per_km = (desc->get_fuel_cost_per_unit(mode) * desc->get_reference_fuel_per_km(mode)) / world()->get_settings().get_fuel_unit_cost_divider();
				const sint64 fuel_duty_per_km = (desc->get_fuel_duty_per_unit(mode) * desc->get_reference_fuel_per_km(mode)) / world()->get_settings().get_fuel_unit_cost_divider();
				gui_table_cell_buf_t *cost = mode_cell->new_component<gui_table_cell_buf_t>();
				cost->buf().printf("%s ", translator::translate("Fuel cost"));
				cost->buf().append_money((double)(fuel_cost_per_km + fuel_duty_per_km) / 100.0, "/km");
				cost->buf().printf(", %s ", translator::translate("of which fuel duty"));
				cost->buf().append_money((double)fuel_duty_per_km / 100.0, "/km");
				cost->update();
			}
			type_spec.end_table();
		}
	}
}

void fleet_management_frame_t::fill_maintenance()
{
	maintenance_list.clear_elements();
	job_refs.clear();
	uint32 waiting = 0, in_progress = 0, complete = 0;
	if (welt->get_settings().get_simplified_maintenance())
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("Maintenance queue disabled in simplified maintenance mode."));
		maintenance_list.take_component(row);
	}
	for (depot_t *const dep : depot_t::get_depot_list())
	{
		if (dep->get_owner_nr() != player->get_player_nr())
		{
			continue;
		}
		if (!welt->get_settings().get_simplified_maintenance())
		{
			fleet_row_t *summary = new fleet_row_t(6);
			char places[64], queued[32], loose[32];
			snprintf(places, lengthof(places), "%u/%u", dep->count_in_progress_depot_jobs(),
				dep->get_tile()->get_desc()->get_max_vehicles_under_maintenance());
			snprintf(queued, lengthof(queued), "%u", dep->get_maintenance_queue().get_count());
			snprintf(loose, lengthof(loose), "%u", dep->get_vehicle_list().get_count());
			summary->set_cell(0, dep->get_name());
			summary->set_cell(1, translator::translate("Depot summary"));
			summary->set_cell(2, places);
			summary->set_cell(3, queued);
			summary->set_cell(4, loose);
			summary->set_cell(5, "");
			maintenance_list.take_component(summary);
			job_refs.append(job_ref_t{ dep, convoihandle_t() });
		}
		for (vehicle_t *const v : dep->get_maintenance_queue())
		{
			fleet_row_t *row = new fleet_row_t(6);
			char state[64], queue[32], remaining[64];
			snprintf(state, lengthof(state), "%s",
				v->get_depot_job_type() == vehicle_t::depot_job_type_overhaul ? translator::translate("Under overhaul") : translator::translate("In maintenance"));
			snprintf(queue, lengthof(queue), "%u", v->get_depot_queue_index());
			snprintf(remaining, lengthof(remaining), "%i", (sint32)(v->get_depot_release_time() - welt->get_ticks()));
			row->set_cell(0, translator::translate(v->get_desc()->get_name()));
			row->set_cell(1, dep->get_name());
			row->set_cell(2, state);
			row->set_cell(3, queue);
			row->set_cell(4, remaining);
			row->set_cell(5, v->get_convoi() != NULL ? v->get_convoi()->get_name() : translator::translate("Loose"));
			maintenance_list.take_component(row);
			job_ref_t ref;
			ref.depot = dep;
			for (const convoihandle_t cnv : welt->convoys())
			{
				if (cnv.is_bound()  &&  &*cnv == v->get_convoi())
				{
					ref.cnv = cnv;
					break;
				}
			}
			job_refs.append(ref);
			switch (v->get_depot_job_state())
			{
				case vehicle_t::depot_job_waiting: waiting++; break;
				case vehicle_t::depot_job_in_progress: in_progress++; break;
				case vehicle_t::depot_job_complete: complete++; break;
				default: break;
			}
		}
	}
	lb_maintenance_summary.buf().printf(translator::translate("Waiting: %u; in progress: %u; completed: %u"), waiting, in_progress, complete);
	lb_maintenance_summary.update();
	bt_prioritise.enable(!job_refs.empty());
	bt_deprioritise.enable(!job_refs.empty());
	if (maintenance_list.get_count() == 0)
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("No depot jobs."));
		maintenance_list.take_component(row);
	}
	maintenance_list.sort(0);
}

static bool fleet_slot_matches(const vehicle_t *v, const consist_order_element_t &element)
{
	for (uint32 a = 0; a < element.get_count(); a++)
	{
		const vehicle_description_element &description = element.get_vehicle_description(a);
		if (description.specific_vehicle != NULL)
		{
			if (v->get_desc() == description.specific_vehicle)
			{
				return true;
			}
		}
		else if (v->matches_consist_order_element(element, 0))
		{
			return true;
		}
	}
	return false;
}

void fleet_management_frame_t::fill_lines()
{
	lines_list.clear_elements();
	line_refs.clear();

	vector_tpl<vehicle_t*> owned;
	collect_owned_vehicles(player, owned);

	vector_tpl<linehandle_t> lines;
	player->simlinemgmt.get_lines(simline_t::line, &lines, 0, true);
	for (const linehandle_t line : lines)
	{
		const uint32 consists = line->get_target_convoy_count() != 0 ? line->get_target_convoy_count() : line->count_convoys();
		schedule_t *schedule = line->get_schedule();
		uint32 mandatory_slots = 0, all_slots = 0, order_entries = 0;
		vector_tpl<vehicle_t*> matches;
		if (schedule != NULL)
		{
			for (const schedule_entry_t &entry : schedule->entries)
			{
				if (!schedule->entry_has_consist_order(entry.unique_entry_id))
				{
					continue;
				}
				const consist_order_t &order = schedule->get_consist_order(entry.unique_entry_id);
				order_entries++;
				for (uint32 s = 0; s < order.get_count(); s++)
				{
					const consist_order_element_t &element = order.get_order(s);
					if (!element.is_optional())
					{
						mandatory_slots++;
					}
					all_slots++;
					for (vehicle_t *const v : owned)
					{
						if (!matches.is_contained(v)  &&  fleet_slot_matches(v, element))
						{
							matches.append(v);
						}
					}
				}
			}
		}

		fleet_row_t *row = new fleet_row_t(5);
		row->set_column_widths(line_column_widths, 5);
		row->set_cell(0, line->get_name(), line->get_line_color());
		row->set_cell(1, consists);
		char requirement[64];
		if (mandatory_slots == all_slots)
		{
			snprintf(requirement, lengthof(requirement), "%u", mandatory_slots * consists);
		}
		else
		{
			snprintf(requirement, lengthof(requirement), "%u-%u", mandatory_slots * consists, all_slots * consists);
		}
		row->set_cell(2, requirement);
		const uint32 required_min = mandatory_slots * consists;
		const uint32 shortfall = matches.get_count() < required_min ? required_min - matches.get_count() : 0;
		row->set_cell(3, shortfall, shortfall == 0 ? SYSCOL_TEXT_INACTIVE : COL_DANGER);
		row->set_cell(4, order_entries > 0
			? translator::translate("Depot order")
			: translator::translate("Uses its existing consists"));
		lines_list.take_component(row);
		line_refs.append(line);
	}

	lb_lines_summary.buf().printf(translator::translate("Lines: %u"), lines.get_count());
	lb_lines_summary.update();
	if (lines.get_count() == 0)
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("No lines."));
		lines_list.take_component(row);
	}
	lines_list.sort(0);
	fill_line_detail();
}

void fleet_management_frame_t::fill_line_detail()
{
	line_detail.remove_all();
	line_detail.set_table_layout(1, 0);
	line_detail.set_spacing(scr_size(0, D_V_SPACE));
	line_detail.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));

	const auto layout_detail = [&]() {
		line_detail.new_component<gui_fill_t>(true, true);
		scr_size detail_size = line_detail_scroll.get_client().get_size();
		if (detail_size.w <= 0)
		{
			detail_size = line_detail.get_min_size();
		}
		detail_size.w = max(detail_size.w, line_detail.get_min_size().w);
		detail_size.h = line_detail.get_min_size().h;
		line_detail.set_size(detail_size);
	};

	if (!selected_line.is_bound()  ||  !line_refs.is_contained(selected_line))
	{
		line_detail.new_component<gui_label_t>(translator::translate("Select a line to see its Depot Consist Orders."));
		layout_detail();
		return;
	}

	const linehandle_t line = selected_line;
	schedule_t *schedule = line->get_schedule();
	uint32 order_entries = 0;
	if (schedule != NULL)
	{
		for (const schedule_entry_t &entry : schedule->entries)
		{
			if (schedule->entry_has_consist_order(entry.unique_entry_id))
			{
				order_entries++;
			}
		}
	}

	gui_label_t *title = line_detail.new_component<gui_label_t>(line->get_name());
	title->set_color(line->get_line_color());
	if (order_entries == 0)
	{
		line_detail.new_component<gui_label_t>(translator::translate("This line has no Depot Consist Order. It re-uses its existing consists."));
		layout_detail();
		return;
	}

	line_detail.new_component<gui_label_t>(translator::translate("Depot Consist Orders"), SYSCOL_TEXT_TITLE);
	gui_aligned_container_t *head = line_detail.add_table(8, 1);
	head->set_spacing(scr_size(0, 0));
	head->set_shrink_to_min(true);
	static const char *const detail_titles[8] = { "Slot", "Required", "Per Consist", "Required total", "Owned", "In service", "In depots", "Shortfall" };
	for (uint8 i = 0; i < 8; i++)
	{
		gui_table_header_t *header = head->new_component<gui_table_header_t>(
			translator::translate(detail_titles[i]), SYSCOL_TH_BACKGROUND_LEFT,
			i == 1 ? gui_label_t::left : (i == 0 ? gui_label_t::left : gui_label_t::right));
		header->set_flexible(false, false);
		header->set_fixed_width(line_detail_widths[i]);
	}
	line_detail.end_table();

	vector_tpl<vehicle_t*> owned;
	collect_owned_vehicles(player, owned);
	const uint32 consists = line->get_target_convoy_count() != 0 ? line->get_target_convoy_count() : line->count_convoys();

	if (schedule != NULL)
	{
		for (const schedule_entry_t &entry : schedule->entries)
		{
			if (!schedule->entry_has_consist_order(entry.unique_entry_id))
			{
				continue;
			}
			const consist_order_t &order = schedule->get_consist_order(entry.unique_entry_id);
			if (order.get_count() == 0)
			{
				continue;
			}
			const grund_t *gr = welt->lookup(entry.pos);
			depot_t *dep = gr != NULL ? gr->get_depot() : NULL;
			gui_label_buf_t *depot_label = line_detail.new_component<gui_label_buf_t>(SYSCOL_TEXT_TITLE);
			depot_label->buf().printf("%s: %s", translator::translate("Depot"),
				dep != NULL ? dep->get_name() : entry.pos.get_str());
			depot_label->update();

			for (uint32 s = 0; s < order.get_count(); s++)
			{
				const consist_order_element_t &element = order.get_order(s);
				cbuffer_t required;
				bool any_rule = false;
				for (uint32 a = 0; a < element.get_count(); a++)
				{
					const vehicle_desc_t *desc = element.get_vehicle_description(a).specific_vehicle;
					if (desc == NULL)
					{
						any_rule = true;
					}
					else
					{
						if (a > 0)
						{
							required.append(", ");
						}
						required.append(translator::translate(desc->get_name()));
					}
				}
				if (any_rule)
				{
					if (required.get_str()[0] != 0)
					{
						required.append(", ");
					}
					required.append(translator::translate("Any vehicle matching the rule"));
				}

				uint32 slot_owned = 0, slot_in_service = 0, slot_in_depots = 0;
				for (vehicle_t *const v : owned)
				{
					if (!fleet_slot_matches(v, element))
					{
						continue;
					}
					slot_owned++;
					if (v->get_convoi() != NULL)
					{
						if (v->get_convoi()->get_line().is_bound()  &&  v->get_convoi()->get_line() == line)
						{
							slot_in_service++;
						}
					}
					else if (v->get_depot_release_time() <= welt->get_ticks()
						&&  (!v->has_depot_job() || v->is_depot_job_complete()))
					{
						slot_in_depots++;
					}
				}

				fleet_row_t *row = new fleet_row_t(8);
				row->set_column_widths(line_detail_widths, 8);
				char slot[32], per_consist[16], total[32];
				snprintf(slot, lengthof(slot), element.is_optional() ? translator::translate("Optional slot") : "%u", s + 1);
				strcpy(per_consist, element.is_optional() ? "0-1" : "1");
				snprintf(total, lengthof(total), element.is_optional() ? "0-%u" : "%u", consists);
				row->set_cell(0, slot);
				row->set_cell(1, required.get_str());
				row->set_cell(2, per_consist);
				row->set_cell(3, total);
				row->set_cell(4, slot_owned, slot_owned == 0 ? COL_DANGER : SYSCOL_TEXT);
				row->set_cell(5, slot_in_service);
				row->set_cell(6, slot_in_depots);
				const uint32 required_count = element.is_optional() ? 0 : consists;
				row->set_cell(7, slot_owned < required_count ? required_count - slot_owned : 0,
					slot_owned < required_count ? COL_DANGER : SYSCOL_TEXT);
				line_detail.take_component(row);
			}
			line_detail.new_component<gui_divider_t>();
		}
	}

	layout_detail();
}

void fleet_management_frame_t::fill_disposals()
{
	for_sale_list.clear_elements();
	recent_disposals_list.clear_elements();
	uint32 listing_count = 0;
	if (welt->get_second_hand_market() != NULL)
	{
		for (const second_hand_listing_t *listing : welt->get_second_hand_market()->get_listings())
		{
			if (listing->seller_nr != player->get_player_nr()  ||  listing->vehicle == NULL)
			{
				continue;
			}
			fleet_row_t *row = new fleet_row_t(4);
			row->set_column_widths(for_sale_widths, 4);
			char price[64], month[32], depot[128];
			money_to_string(price, (double)listing->price / 100.0);
			snprintf(month, lengthof(month), "%i", listing->start_month);
			snprintf(depot, lengthof(depot), "%s", listing->origin_depot.get_str());
			row->set_cell(0, month);
			row->set_cell(1, translator::translate(listing->vehicle->get_desc()->get_name()));
			row->set_cell(2, price);
			row->set_cell(3, depot);
			for_sale_list.take_component(row);
			listing_count++;
		}
	}
	if (for_sale_list.get_count() == 0)
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("No vehicles are offered for sale."));
		for_sale_list.take_component(row);
	}
	for_sale_list.sort(0);

	for (const player_t::disposal_record_t &record : player->get_disposal_records())
	{
		fleet_row_t *row = new fleet_row_t(7);
		row->set_column_widths(recent_disposal_widths, 7);
		char amount[64], depot[128], month[32];
		money_to_string(amount, (double)record.amount / 100.0);
		snprintf(depot, lengthof(depot), "%s", record.depot_pos.get_str());
		snprintf(month, lengthof(month), "%i", record.month);
		row->set_cell(0, month);
		row->set_cell(1, record.desc_name);
		row->set_cell(2, record.count);
		row->set_cell(3, record.outcome == player_t::disposal_record_t::outcome_sold ? translator::translate("Sold") :
			(record.outcome == player_t::disposal_record_t::outcome_refunded ? translator::translate("Refunded") : translator::translate("Scrapped")));
		row->set_cell(4, amount);
		row->set_cell(5, depot);
		row->set_cell(6, record.buyer_nr == 0 ? "" : welt->get_player(record.buyer_nr)->get_name());
		recent_disposals_list.take_component(row);
	}
	if (recent_disposals_list.get_count() == 0)
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("No vehicles have been disposed of recently."));
		recent_disposals_list.take_component(row);
	}
	recent_disposals_list.sort(0);

	lb_disposals_summary.buf().printf(translator::translate("For sale: %u; recent disposals: %u"),
		listing_count, player->get_disposal_records().get_count());
	lb_disposals_summary.update();
}

void fleet_management_frame_t::fill_policies()
{
	policy_log_list.clear_elements();
	static const char *const modes[] = { "Off", "Advise", "Draft", "Automatic" };
	for (uint8 i = 0; i < player_t::fleet_policy_count  &&  i < player->get_fleet_policies().get_count(); i++)
	{
		const player_t::fleet_policy_t &policy = player->get_fleet_policies()[i];
		const uint8 mode = policy.mode;
		if (i < toggled_policy_count)
		{
			const bool active = mode != player_t::fleet_policy_t::mode_off
				&&  (i == 0 ? policy.least_busy_depot != 0 : policy.prefer_new_stock != 0);
			policy_toggle[i].pressed = active;
			// Stock first is the default replacement behaviour, so it is not
			// shown as an inactive mode.
			policy_mode_labels[i].init((i == 1 || active) ? SYSCOL_TEXT : SYSCOL_TEXT_INACTIVE);
			policy_mode_labels[i].buf().append(translator::translate(i == 0
				? (active ? "Automatic" : "Off")
				: (active ? "New first" : "Stock first")));
		}
		else
		{
			policy_mode_labels[i].init(mode == 0 ? SYSCOL_TEXT_INACTIVE : SYSCOL_TEXT);
			policy_mode_labels[i].buf().printf("%s", translator::translate(modes[mode < 4 ? mode : 0]));
		}
		policy_mode_labels[i].update();
	}
	for (const player_t::policy_log_t &entry : player->get_policy_log())
	{
		fleet_row_t *row = new fleet_row_t(5);
		char affected[32], month[32];
		snprintf(affected, lengthof(affected), "%u", entry.affected);
		snprintf(month, lengthof(month), "%i", entry.month);
		row->set_cell(0, month);
		row->set_cell(1, entry.policy_nr < player_t::fleet_policy_count ? translator::translate(player_t::fleet_policy_names[entry.policy_nr]) : "");
		row->set_cell(2, entry.reason);
		row->set_cell(3, entry.result);
		row->set_cell(4, affected);
		policy_log_list.take_component(row);
	}
	if (policy_log_list.get_count() == 0)
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("No policy runs recorded."));
		policy_log_list.take_component(row);
	}
	lb_policies_summary.buf().printf(translator::translate("Policies: %u; log entries: %u"),
		player->get_fleet_policies().get_count(), player->get_policy_log().get_count());
	lb_policies_summary.update();
	policy_log_list.sort(0);
}

void fleet_management_frame_t::fill_all()
{
	fill_fleet();
	fill_maintenance();
	fill_lines();
	fill_disposals();
	fill_policies();
}

void fleet_management_frame_t::select_type(const vehicle_desc_t *desc)
{
	selected_type = desc;
	fill_fleet();
	if (desc == NULL)
	{
		fill_type_detail();
	}
	reset_min_windowsize();
	set_windowsize(scr_size(max(get_windowsize().w, get_min_windowsize().w),
		min(display_get_height() - 100, max(get_windowsize().h, get_min_windowsize().h))));
}

void fleet_management_frame_t::open_plan(const vehicle_desc_t *source)
{
	create_win(new fleet_plan_frame_t(player, source, 0), w_info, magic_none);
}

void fleet_management_frame_t::open_policy_editor(uint8 policy_nr)
{
	create_win(new fleet_policy_frame_t(player, policy_nr), w_info, magic_none);
}

void fleet_management_frame_t::prioritise(bool up)
{
	const int selection = maintenance_list.get_selection();
	if (selection < 0  ||  selection >= (int)job_refs.get_count())
	{
		return;
	}
	const job_ref_t &ref = job_refs[selection];
	if (ref.depot == NULL  ||  !ref.cnv.is_bound())
	{
		return;
	}
	ref.depot->call_depot_tool(up ? 'p' : 'P', ref.cnv, NULL);
	fill_maintenance();
}

void fleet_management_frame_t::send_action(uint8 action)
{
	fleet_action_settings_t settings;
	settings.source = selected_type;
	if (action == 1)
	{
		open_plan(selected_type);
		return;
	}
	// The action window is separate from the Fleet Management window. The
	// Fleet Management window stays open if the player already has it open.
	if (action == 0)
	{
		create_win(scr_coord(0, 0), new fleet_replace_frame_t(player, 0, settings), w_info, magic_none, true);
	}
	else
	{
		create_win(new fleet_action_frame_t(player, action, settings), w_info, magic_none);
	}
}

bool fleet_management_frame_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component == &bt_filter  ||  component == &status_filter  ||  component == &waytype_tabs)
	{
		fill_fleet();
		return true;
	}
	if (component == &type_list)
	{
		const fleet_row_t *row = dynamic_cast<const fleet_row_t *>(type_list.get_selected_item());
		if (row != NULL)
		{
			select_type(row->desc);
		}
		return true;
	}
	if (component == &bt_prioritise)
	{
		prioritise(true);
		return true;
	}
	if (component == &bt_deprioritise)
	{
		prioritise(false);
		return true;
	}
	if (component == &lines_list)
	{
		const int selection = lines_list.get_selection();
		if (selection >= 0  &&  selection < (int)line_refs.get_count())
		{
			selected_line = line_refs[selection];
			fill_line_detail();
		}
		return true;
	}
	for (uint8 i = 0; i < toggled_policy_count; i++)
	{
		if (component == &policy_toggle[i])
		{
			if (i >= player->get_fleet_policies().get_count())
			{
				return true;
			}
			player_t::fleet_policy_t policy = player->get_fleet_policies()[i];
			const bool active = policy_toggle[i].pressed;
			policy.mode = active ? player_t::fleet_policy_t::mode_automatic : player_t::fleet_policy_t::mode_off;
			if (i == 0)
			{
				policy.least_busy_depot = active ? 1 : 0;
			}
			else
			{
				policy.prefer_new_stock = active ? 1 : 0;
			}
			policy.automatic_confirmed = active ? 1 : 0;
			send_policy_action(player, i, policy, NULL);
			return true;
		}
	}
	for (uint8 i = toggled_policy_count; i < player_t::fleet_policy_count; i++)
	{
		if (component == &policy_config[i])
		{
			open_policy_editor(i);
			return true;
		}
	}
	if (component == &bt_replace)
	{
		send_action(0);
		return true;
	}
	if (component == &bt_send_depot)
	{
		send_action(9);
		return true;
	}
	if (component == &bt_scrap)
	{
		send_action(3);
		return true;
	}
	if (component == &bt_more_go)
	{
		const int selection = more_actions.get_selection();
		if (selection >= 0  &&  selection < (int)lengthof(fleet_more_action_indices))
		{
			send_action(fleet_more_action_indices[selection]);
		}
		return true;
	}
	if (component == &bt_spec_toggle)
	{
		show_spec = !show_spec;
		fill_type_detail();
		return true;
	}
	return false;
}

void fleet_management_frame_t::draw(scr_coord pos, scr_size size)
{
	if (last_refresh < 0  ||  welt->get_ticks() / 1000 > last_refresh)
	{
		last_refresh = welt->get_ticks() / 1000;
		fill_all();
	}
	gui_frame_t::draw(pos, size);
}

void fleet_management_frame_t::resize(scr_coord delta)
{
	gui_frame_t::resize(delta);
}

void fleet_management_frame_t::rdwr(loadsave_t *file)
{
	scr_size size = get_windowsize();
	uint8 tab = tabs.get_active_tab_index();
	uint8 waytype_tab = waytype_tabs.get_active_tab_index();
	uint8 status = status_filter.get_selection() < 0 ? (uint8)fleet_status_count : (uint8)status_filter.get_selection();
	char filter[256];
	strncpy(filter, name_filter.get_text(), lengthof(filter) - 1);
	filter[lengthof(filter) - 1] = 0;

	size.rdwr(file);
	file->rdwr_byte(tab);
	file->rdwr_byte(waytype_tab);
	file->rdwr_byte(status);
	file->rdwr_str(filter, (sint32)lengthof(filter));
	type_list.rdwr(file);

	if (file->is_loading())
	{
		tabs.set_active_tab_index(tab < tabs.get_count() ? tab : 0);
		waytype_tabs.set_active_tab_index(waytype_tab);
		status_filter.set_selection(status);
		strncpy(name_filter_buffer, filter, lengthof(name_filter_buffer) - 1);
		name_filter_buffer[lengthof(name_filter_buffer) - 1] = 0;
		set_windowsize(size);
		fill_all();
		resize(scr_coord(0, 0));
	}
}

fleet_plan_frame_t::fleet_plan_frame_t(player_t *player, const vehicle_desc_t *source, uint16 line_id) :
	gui_frame_t(translator::translate("Consist plan"), player), player(player)
{
	set_table_layout(1, 0);

	// The flow summary and the flow warning share one row above the lists.
	gui_aligned_container_t *flow_row = add_table(2, 1);
	flow_row->add_component(&lb_flow);
	flow_row->add_component(&lb_flow_warning);
	end_table();

	// The two lists share the space that the window has above the fixed
	// controls. fleet_plan_lists_t accepts any height, so the extra height of a
	// resized window goes to the lists rather than to the controls below them.
	fleet_plan_lists_t *lists = new_component<fleet_plan_lists_t>();
	lists->set_table_layout(2, 1);
	lists->set_margin(scr_size(0, 0), scr_size(0, 0));
	lists->set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	step_list.set_skin_type(gui_scrolled_list_t::listskin);
	step_list.set_maximize(true);
	step_list.add_listener(this);
	lists->add_component(&step_list);
	row_list.set_skin_type(gui_scrolled_list_t::listskin);
	row_list.set_maximize(true);
	row_list.add_listener(this);
	lists->add_component(&row_list);

	gui_aligned_container_t *step_options = add_table(2, 1);
	step_options->new_component<gui_label_t>(translator::translate("Source line"));
	step_options->add_component(&cb_step_line);
	step_options->new_component<gui_label_t>(translator::translate("Source type"));
	step_options->add_component(&cb_step_source);
	step_options->new_component<gui_label_t>(translator::translate("Target type"));
	step_options->add_component(&cb_step_target);
	step_options->new_component<gui_label_t>(translator::translate("Timing"));
	step_options->add_component(&cb_step_timing);
	step_options->new_component<gui_label_t>(translator::translate("Receiving depot"));
	step_options->add_component(&cb_receiving);
	step_options->new_component<gui_label_t>(translator::translate("Recipient line"));
	step_options->add_component(&cb_recipient);
	step_options->new_component<gui_label_t>(translator::translate("Row action"));
	step_options->add_component(&cb_row_action);
	end_table();

	gui_aligned_container_t *step_buttons = add_table(4, 1);
	bt_add_step.init(button_t::roundbox, translator::translate("Add step"));
	bt_add_step.add_listener(this);
	step_buttons->add_component(&bt_add_step);
	bt_remove_step.init(button_t::roundbox, translator::translate("Remove step"));
	bt_remove_step.add_listener(this);
	step_buttons->add_component(&bt_remove_step);
	bt_move_up.init(button_t::roundbox, translator::translate("Move up"));
	bt_move_up.add_listener(this);
	step_buttons->add_component(&bt_move_up);
	bt_move_down.init(button_t::roundbox, translator::translate("Move down"));
	bt_move_down.add_listener(this);
	step_buttons->add_component(&bt_move_down);
	end_table();

	gui_aligned_container_t *all_buttons = add_table(5, 1);
	bt_all_replace.init(button_t::roundbox, translator::translate("All Replace"));
	bt_all_replace.add_listener(this);
	all_buttons->add_component(&bt_all_replace);
	bt_all_cascade.init(button_t::roundbox, translator::translate("All Cascade"));
	bt_all_cascade.add_listener(this);
	all_buttons->add_component(&bt_all_cascade);
	bt_all_release.init(button_t::roundbox, translator::translate("All Release to pool"));
	bt_all_release.add_listener(this);
	all_buttons->add_component(&bt_all_release);
	bt_all_retire.init(button_t::roundbox, translator::translate("All Retire to depot"));
	bt_all_retire.add_listener(this);
	all_buttons->add_component(&bt_all_retire);
	bt_all_keep.init(button_t::roundbox, translator::translate("All Keep"));
	bt_all_keep.add_listener(this);
	all_buttons->add_component(&bt_all_keep);
	end_table();

	add_component(&lb_cost);
	gui_aligned_container_t *buttons = add_table(2, 1);
	bt_confirm.init(button_t::roundbox, translator::translate("Confirm plan"));
	bt_confirm.add_listener(this);
	buttons->add_component(&bt_confirm);
	bt_cancel.init(button_t::roundbox, translator::translate("Cancel"));
	bt_cancel.add_listener(this);
	buttons->add_component(&bt_cancel);
	end_table();

	add_fleet_line_options(cb_step_line, lines, player, false);
	vector_tpl<depot_t*> all_player_depots;
	for (depot_t *const dep : depot_t::get_depot_list())
	{
		if (dep->get_owner_nr() == player->get_player_nr())
		{
			all_player_depots.append(dep);
		}
	}
	add_depot_options_from(cb_receiving, receiving_depots, all_player_depots, true);
	add_fleet_line_options(cb_recipient, lines, player, false);
	for (uint8 i = 0; i < 5; i++)
	{
		cb_row_action.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(fleet_plan_action_names[i]), SYSCOL_TEXT);
	}
	cb_row_action.set_selection(0);
	cb_step_timing.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("Manual (at next depot visit)"), SYSCOL_TEXT);
	cb_step_timing.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("On maintenance"), SYSCOL_TEXT);
	cb_step_timing.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate("On overhaul"), SYSCOL_TEXT);
	cb_step_timing.set_selection(1);

	cb_step_line.add_listener(this);
	cb_step_source.add_listener(this);
	cb_step_target.add_listener(this);
	cb_step_timing.add_listener(this);
	cb_receiving.add_listener(this);
	cb_recipient.add_listener(this);
	cb_row_action.add_listener(this);

	// The first step is the Consist or line that the player started from.
	plan_step_t step;
	step.source = source;
	step.timing = replace_data_t::on_maintenance;
	if (line_id != 0)
	{
		for (uint32 i = 0; i < lines.get_count(); i++)
		{
			if (lines[i].get_id() == line_id)
			{
				step.line = lines[i];
				cb_step_line.set_selection(i);
				break;
			}
		}
	}
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player
			||  (line_id != 0 && (!cnv->get_line().is_bound() || cnv->get_line().get_id() != line_id)))
		{
			continue;
		}
		bool has_source = source == NULL;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			if (cnv->get_vehicle(i)->get_desc() == source)
			{
				has_source = true;
				break;
			}
		}
		if (has_source)
		{
			plan_row_t row;
			row.cnv = cnv;
			step.rows.append(row);
		}
	}
	steps.append(step);
	selected_step = 0;
	rebuild_lists();
	update_step_fields();
	set_resizemode(diagonal_resize);
	reset_min_windowsize();
	const scr_size min_size = get_min_windowsize();
	// Open wide enough for both lists and the step options, and tall enough to
	// show several rows in each list.
	set_windowsize(scr_size(
		min(display_get_width() - 40, max(min_size.w, (scr_coord_val)1100)),
		min(display_get_height() - 100, max(min_size.h, (scr_coord_val)600))));
}

fleet_plan_frame_t::fleet_plan_frame_t(player_t *player, const fleet_plan_draft_t &draft) :
	fleet_plan_frame_t(player, draft.source, 0)
{
	steps.clear();
	plan_step_t step;
	step.source = draft.source;
	step.target = draft.target;
	step.timing = replace_data_t::on_maintenance;
	for (const convoihandle_t cnv : draft.convoys)
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player)
		{
			continue;
		}
		plan_row_t row;
		row.cnv = cnv;
		row.action = draft.row_action;
		step.rows.append(row);
	}
	steps.append(step);
	selected_step = 0;
	rebuild_lists();
	update_step_fields();
	lb_cost.buf().append("\n");
	lb_cost.buf().append(draft.reason);
	lb_cost.update();
}

void fleet_plan_frame_t::collect_depots(const plan_step_t &step, vector_tpl<depot_t*> &out) const
{
	out.clear();
	if (step.line.is_bound()  &&  step.line->get_schedule() != NULL)
	{
		for (const schedule_entry_t &entry : step.line->get_schedule()->entries)
		{
			const grund_t *gr = world()->lookup(entry.pos);
			depot_t *dep = gr != NULL ? gr->get_depot() : NULL;
			if (dep != NULL  &&  !out.is_contained(dep))
			{
				out.append(dep);
			}
		}
	}
	for (const plan_row_t &row : step.rows)
	{
		if (!row.cnv.is_bound()  ||  row.cnv->get_home_depot() == koord3d::invalid)
		{
			continue;
		}
		const grund_t *gr = world()->lookup(row.cnv->get_home_depot());
		depot_t *dep = gr != NULL ? gr->get_depot() : NULL;
		if (dep != NULL  &&  !out.is_contained(dep))
		{
			out.append(dep);
		}
	}
}

void fleet_plan_frame_t::check_flows()
{
	cbuffer_t warning;
	for (uint8 i = 0; i + 1 < steps.get_count(); i++)
	{
		vector_tpl<depot_t*> release, use;
		collect_depots(steps[i], release);
		collect_depots(steps[i + 1], use);
		bool direct = false;
		for (depot_t *const dep : release)
		{
			direct = direct || use.is_contained(dep);
		}
		steps[i].detached = !direct;
		if (direct)
		{
			continue;
		}
		warning.printf(translator::translate("Step %u has a detached flow: its release depots and the next step's use depots do not share a depot."), i + 1);
		warning.append("\n");
		warning.append(translator::translate("Choose a receiving depot from the next step's depots, or leave the vehicles in place."));
		warning.append("\n");
	}
	lb_flow_warning.init(warning.get_str()[0] == 0 ? SYSCOL_TEXT : COL_DANGER, gui_label_t::left);
	lb_flow_warning.buf().append(warning);
	if (warning.get_str()[0] == 0)
	{
		lb_flow_warning.buf().append(translator::translate("All cascade flows share a depot."));
	}
	lb_flow_warning.update();
}

void fleet_plan_frame_t::rebuild_lists()
{
	step_list.clear_elements();
	for (uint8 i = 0; i < steps.get_count(); i++)
	{
		fleet_row_t *row = new fleet_row_t(4);
		char number[32];
		snprintf(number, lengthof(number), "%u", i + 1);
		row->set_cell(0, number);
		row->set_cell(1, steps[i].line.is_bound() ? steps[i].line->get_name() : translator::translate("All lines"));
		row->set_cell(2, steps[i].source != NULL ? translator::translate(steps[i].source->get_name()) : translator::translate("Any type"));
		row->set_cell(3, steps[i].target != NULL ? translator::translate(steps[i].target->get_name()) : translator::translate("Nothing"));
		step_list.take_component(row);
	}
	row_list.clear_elements();
	if (selected_step >= 0  &&  selected_step < (sint8)steps.get_count())
	{
		for (uint32 i = 0; i < steps[selected_step].rows.get_count(); i++)
		{
			const plan_row_t &row = steps[selected_step].rows[i];
			fleet_row_t *item = new fleet_row_t(4);
			char number[32], vehicles[32];
			snprintf(number, lengthof(number), "%u", i + 1);
			snprintf(vehicles, lengthof(vehicles), "%u", row.cnv.is_bound() ? row.cnv->get_vehicle_count() : 0);
			item->set_cell(0, number);
			item->set_cell(1, row.cnv.is_bound() ? row.cnv->get_name() : translator::translate("Consist no longer exists"));
			item->set_cell(2, vehicles);
			item->set_cell(3, translator::translate(fleet_plan_action_names[row.action]));
			row_list.take_component(item);
		}
	}
	check_flows();
	update_preview();
}

void fleet_plan_frame_t::update_step_fields()
{
	if (selected_step < 0  ||  selected_step >= (sint8)steps.get_count())
	{
		return;
	}
	const plan_step_t &step = steps[selected_step];
	for (uint32 i = 0; i < lines.get_count(); i++)
	{
		if (step.line.is_bound()  &&  lines[i] == step.line)
		{
			cb_step_line.set_selection(i);
		}
	}
	add_fleet_type_options(cb_step_source, NULL, target_types);
	if (step.source != NULL)
	{
		for (uint32 i = 0; i < target_types.get_count(); i++)
		{
			if (target_types[i] == step.source)
			{
				cb_step_source.set_selection(i + 1);
			}
		}
	}
	add_fleet_type_options(cb_step_target, step.source, step_target_types);
	for (uint32 i = 0; i < step_target_types.get_count(); i++)
	{
		if (step.target != NULL  &&  step_target_types[i] == step.target)
		{
			cb_step_target.set_selection(i + 1);
		}
	}
	cb_step_timing.set_selection(step.timing == replace_data_t::immediate ? 0
		: step.timing == replace_data_t::manual ? 0
		: step.timing == replace_data_t::on_overhaul ? 2 : 1);

	// The receiving depot of a Cascade step must be a depot that the next
	// step searches for retained vehicles.
	vector_tpl<depot_t*> allowed;
	if (selected_step + 1 < (sint8)steps.get_count())
	{
		vector_tpl<depot_t*> use_depots;
		collect_depots(steps[selected_step + 1], use_depots);
		for (depot_t *const dep : use_depots)
		{
			if (dep->get_owner_nr() == player->get_player_nr())
			{
				allowed.append(dep);
			}
		}
	}
	else
	{
		for (depot_t *const dep : depot_t::get_depot_list())
		{
			if (dep->get_owner_nr() == player->get_player_nr())
			{
				allowed.append(dep);
			}
		}
	}
	add_depot_options_from(cb_receiving, receiving_depots, allowed, true);
	if (step.receiving_depot != koord3d::invalid)
	{
		for (uint32 i = 0; i < receiving_depots.get_count(); i++)
		{
			if (receiving_depots[i]->get_pos() == step.receiving_depot)
			{
				cb_receiving.set_selection(i + 1);
				break;
			}
		}
	}
	bt_all_cascade.enable(selected_step + 1 < (sint8)steps.get_count());
}

void fleet_plan_frame_t::set_all_rows(uint8 action)
{
	if (selected_step < 0  ||  selected_step >= (sint8)steps.get_count())
	{
		return;
	}
	for (uint32 i = 0; i < steps[selected_step].rows.get_count(); i++)
	{
		steps[selected_step].rows[i].action = action;
	}
	rebuild_lists();
}

void fleet_plan_frame_t::update_preview()
{
	uint32 counts[5] = { 0, 0, 0, 0, 0 };
	fleet_cost_estimate_t totals;
	cbuffer_t step_costs;
	for (uint8 s = 0; s < steps.get_count(); s++)
	{
		const plan_step_t &step = steps[s];
		fleet_cost_estimate_t step_total;
		for (const plan_row_t &row : step.rows)
		{
			counts[row.action < 5 ? row.action : 4]++;
			if (row.action > 1  ||  !row.cnv.is_bound())
			{
				continue;
			}
			const vector_tpl<const vehicle_desc_t*> recipe = build_type_recipe(row.cnv, step.source, step.target);
			if (recipe.empty())
			{
				continue;
			}
			const fleet_cost_estimate_t estimate = estimate_recipe(player, row.cnv, recipe,
				row.action == 1, false, row.action == 1 ? step.receiving_depot : koord3d::invalid);
			step_total.purchase += estimate.purchase;
			step_total.upgrade += estimate.upgrade;
			step_total.proceeds += estimate.proceeds;
			step_total.delivery += estimate.delivery;
			step_total.fixed_delta += estimate.fixed_delta;
		}
		totals.purchase += step_total.purchase;
		totals.upgrade += step_total.upgrade;
		totals.proceeds += step_total.proceeds;
		totals.delivery += step_total.delivery;
		totals.fixed_delta += step_total.fixed_delta;
		char step_text[128];
		money_to_string(step_text, (double)step_total.net() / 100.0, false);
		step_costs.printf(translator::translate("Step %u net: %s."), s + 1, step_text);
		step_costs.append("\n");
	}

	char net_text[64], delivery_text[64], fixed_text[64];
	money_to_string(net_text, (double)totals.net() / 100.0, false);
	money_to_string(delivery_text, (double)totals.delivery / 100.0, false);
	money_to_string(fixed_text, (double)world()->calc_adjusted_monthly_figure(totals.fixed_delta) / 100.0, false);
	cbuffer_t flow;
	flow.append(step_costs);
	for (uint8 i = 0; i < steps.get_count(); i++)
	{
		flow.printf(translator::translate("Step %u: %s -> %s -> %s (%u rows; %s)."), i + 1,
			steps[i].line.is_bound() ? steps[i].line->get_name() : translator::translate("All lines"),
			steps[i].receiving_depot != koord3d::invalid ? steps[i].receiving_depot.get_str() : translator::translate("no receiving depot"),
			steps[i].recipient_line != 0 ? "line" : translator::translate("no recipient"),
			steps[i].rows.get_count(), steps[i].detached ? translator::translate("detached") : translator::translate("direct"));
		flow.append("\n");
	}
	lb_flow.buf().clear();
	lb_flow.buf().append(flow);
	lb_flow.update();
	lb_cost.buf().printf(translator::translate("Steps: %u; Replace %u, Cascade %u, Release %u, Retire %u, Keep %u. Delivery: %s; monthly fixed change: %s; total net: %s."),
		steps.get_count(), counts[0], counts[1], counts[2], counts[3], counts[4], delivery_text, fixed_text, net_text);
	lb_cost.update();
}

void fleet_plan_frame_t::confirm_plan()
{
	for (const plan_step_t &step : steps)
	{
		for (const plan_row_t &row : step.rows)
		{
			if (!row.cnv.is_bound()  ||  row.action == 4)
			{
				continue;
			}
			fleet_action_settings_t settings;
			settings.source = step.source;
			settings.target = step.target;
			settings.line_id = step.line.is_bound() ? step.line.get_id() : 0;
			settings.depot_pos = step.receiving_depot;
			settings.recipient_line = step.recipient_line;
			settings.timing = step.timing;
			settings.flags = row.action == 1 ? fleet_flag_retain : 0;
			settings.line_id = 0;
			settings.convoy_id = row.cnv.get_id();
			static const uint8 plan_actions[4] = { 0, 1, 6, 5 };
			send_fleet_action(player, plan_actions[row.action < 4 ? row.action : 3], settings);
		}
	}
	destroy_win(this);
}

bool fleet_plan_frame_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	if (component == &bt_confirm)
	{
		confirm_plan();
		return true;
	}
	if (component == &bt_add_step)
	{
		plan_step_t step;
		step.timing = replace_data_t::on_maintenance;
		steps.append(step);
		selected_step = steps.get_count() - 1;
		update_step_fields();
		rebuild_lists();
		return true;
	}
	if (component == &bt_remove_step  &&  steps.get_count() > 1)
	{
		steps.remove_at(selected_step);
		selected_step = max(0, min(selected_step, (sint8)steps.get_count() - 1));
		rebuild_lists();
		update_step_fields();
		return true;
	}
	if ((component == &bt_move_up || component == &bt_move_down)  &&  steps.get_count() > 1)
	{
		const sint8 other = component == &bt_move_up ? selected_step - 1 : selected_step + 1;
		if (other >= 0  &&  other < (sint8)steps.get_count())
		{
			const plan_step_t moved = steps[selected_step];
			steps[selected_step] = steps[other];
			steps[other] = moved;
			selected_step = other;
			rebuild_lists();
		}
		return true;
	}
	if (component == &bt_all_replace) { set_all_rows(0); return true; }
	if (component == &bt_all_cascade) { set_all_rows(1); return true; }
	if (component == &bt_all_release) { set_all_rows(2); return true; }
	if (component == &bt_all_retire) { set_all_rows(3); return true; }
	if (component == &bt_all_keep) { set_all_rows(4); return true; }
	if (component == &step_list)
	{
		selected_step = step_list.get_selection();
		update_step_fields();
		rebuild_lists();
		return true;
	}
	if (component == &row_list)
	{
		selected_row = row_list.get_selection();
		return true;
	}
	if (selected_step >= 0  &&  selected_step < (sint8)steps.get_count())
	{
		plan_step_t &step = steps[selected_step];
		if (component == &cb_step_line)
		{
			const int selection = cb_step_line.get_selection();
			step.line = selection >= 0 && selection < (int)lines.get_count() ? lines[selection] : linehandle_t();
		}
		else if (component == &cb_step_source)
		{
			const int selection = cb_step_source.get_selection();
			step.source = selection > 0 && selection <= (int)target_types.get_count() ? target_types[selection - 1] : NULL;
			add_fleet_type_options(cb_step_target, step.source, step_target_types);
		}
		else if (component == &cb_step_target)
		{
			const int selection = cb_step_target.get_selection();
			step.target = selection > 0 && selection <= (int)step_target_types.get_count() ? step_target_types[selection - 1] : NULL;
		}
		else if (component == &cb_step_timing)
		{
			step.timing = cb_step_timing.get_selection() == 2 ? replace_data_t::on_overhaul : replace_data_t::on_maintenance;
		}
		else if (component == &cb_receiving)
		{
			const int selection = cb_receiving.get_selection();
			step.receiving_depot = selection > 0 && selection <= (int)receiving_depots.get_count()
				? receiving_depots[selection - 1]->get_pos() : koord3d::invalid;
		}
		else if (component == &cb_recipient)
		{
			const int selection = cb_recipient.get_selection();
			step.recipient_line = selection >= 0 && selection < (int)lines.get_count() ? lines[selection].get_id() : 0;
		}
		else if (component == &cb_row_action  &&  selected_row >= 0  &&  selected_row < (sint8)step.rows.get_count())
		{
			step.rows[selected_row].action = cb_row_action.get_selection() < 5 ? (uint8)cb_row_action.get_selection() : 4;
		}
		else
		{
			return false;
		}
		rebuild_lists();
		return true;
	}
	return false;
}

fleet_policy_frame_t::fleet_policy_frame_t(player_t *player, uint8 policy_nr) :
	gui_frame_t(translator::translate("Edit fleet policy"), player),
	player(player), policy_nr(policy_nr),
	description_text(&description_buf), summary_text(&summary_buf), mode_hint_text(&mode_hint_buf)
{
	set_table_layout(1, 0);

	// All controls are created here. Each policy adds only the controls that
	// its rule uses to the window below.
	bt_type_months.init(button_t::square_automatic, "Type is near its retirement date");
	bt_type_months.set_tooltip("Uses the retirement date stored in the vehicle type.");
	bt_maintenance.init(button_t::square_automatic, "Routine maintenance due");
	bt_maintenance.set_tooltip("Matches a vehicle that is due for routine maintenance.");
	bt_overhaul.init(button_t::square_automatic, "Overhaul due");
	bt_overhaul.set_tooltip("Matches a vehicle that is due for an overhaul.");
	bt_availability.init(button_t::square_automatic, "Availability below");
	bt_availability.set_tooltip("Matches a vehicle whose current availability is below the percentage shown.");
	bt_mileage.init(button_t::square_automatic, "Mileage above");
	bt_mileage.set_tooltip("Matches a vehicle whose total distance since new is above the figure shown.");
	bt_apply_automatic.init(button_t::square_automatic, "Apply this rule automatically");
	bt_apply_automatic.set_tooltip("The policy will change the world during the simulation without asking.");
	bt_confirm_automatic.init(button_t::square_automatic, "I understand that Automatic mode changes the world without asking");
	bt_confirm_automatic.set_tooltip("Automatic policies act during the simulation; tick this box to confirm that you want that.");
	bt_preview.init(button_t::roundbox, "Preview now");
	bt_preview.set_tooltip("Evaluate the current settings against the world and show the matching Consists. Nothing is changed.");
	bt_save.init(button_t::roundbox, "Save");
	bt_save.set_tooltip("Save this policy. The change is sent to every player in the game.");
	bt_cancel.init(button_t::roundbox, "Cancel");
	bt_cancel.set_tooltip("Close this window without saving the policy.");

	ni_type_months.init(0, 0, 2400, gui_numberinput_t::PLAIN, false, 6, true);
	ni_availability.init(0, 0, 100, gui_numberinput_t::PLAIN, false, 3, true);
	ni_mileage.init(0, 0, 2000000, gui_numberinput_t::PLAIN, false, 8, true);

	static const char *const modes[] = { "Off", "Advise", "Draft", "Automatic" };
	for (const char *const mode : modes)
	{
		cb_mode.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(mode), SYSCOL_TEXT);
	}
	cb_mode.set_width_fixed(true);
	cb_mode.set_size(scr_size(fleet_combo_width(modes, lengthof(modes), 180), D_EDIT_HEIGHT));

	static const char *const retirement_actions[] = {
		"Replace the Consist's vehicles",
		"Send the Consist to a depot and stop it loading"
	};
	for (const char *const action : retirement_actions)
	{
		cb_retirement_action.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(action), SYSCOL_TEXT);
	}
	cb_retirement_action.set_width_fixed(true);
	cb_retirement_action.set_size(scr_size(
		fleet_combo_width(retirement_actions, lengthof(retirement_actions), 390), D_EDIT_HEIGHT));

	static const char *const match_options[] = { "Any one condition", "All conditions" };
	for (const char *const option : match_options)
	{
		cb_service_match.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(option), SYSCOL_TEXT);
		cb_condition_match.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(option), SYSCOL_TEXT);
	}
	cb_service_match.set_width_fixed(true);
	cb_service_match.set_size(scr_size(
		fleet_combo_width(match_options, lengthof(match_options), 160), D_EDIT_HEIGHT));
	cb_condition_match.set_width_fixed(true);
	cb_condition_match.set_size(scr_size(
		fleet_combo_width(match_options, lengthof(match_options), 160), D_EDIT_HEIGHT));

	static const char *const overhaul_options[] = {
		"Always overhaul",
		"Upgrade in place if available",
		"Replace if the overhaul costs more than the vehicle's value",
		"Choose the cheapest option"
	};
	for (const char *const option : overhaul_options)
	{
		cb_overhaul_option.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(option), SYSCOL_TEXT);
	}
	cb_overhaul_option.set_width_fixed(true);
	cb_overhaul_option.set_size(scr_size(
		fleet_combo_width(overhaul_options, lengthof(overhaul_options), 430), D_EDIT_HEIGHT));

	const player_t::fleet_policy_t &saved_policy = player->get_fleet_policies()[policy_nr];
	add_fleet_type_options(cb_target, NULL, target_types, true, saved_policy.target_type_name, "No type selected");
	scr_coord_val target_width = 280;
	for (const vehicle_desc_t *desc : target_types)
	{
		target_width = max(target_width,
			(scr_coord_val)proportional_string_width(translator::translate(desc->get_name())) + 2 * D_ARROW_LEFT_WIDTH + 4 * D_H_SPACE);
	}
	cb_target.set_width_fixed(true);
	cb_target.set_size(scr_size(target_width, D_EDIT_HEIGHT));

	// Header: the policy's name and a plain-language statement of its rule.
	new_component<gui_label_t>(player_t::fleet_policy_names[policy_nr], SYSCOL_TEXT_TITLE);
	switch (policy_nr)
	{
	case 2:
		description_buf.append(translator::translate(
			"Finds Consists that contain a vehicle meeting every enabled condition group.\n"
			"Within a group, choose whether one condition or all conditions must match.\n"
			"Availability is the vehicle's condition percentage; mileage is its total\n"
			"distance since new. The action applies to the whole Consist."));
		break;
	case 3:
		description_buf.append(translator::translate(
			"When a vehicle is due for an overhaul, the policy can set a replacement\n"
			"or in-place upgrade recipe for its Consist. The recipe is applied when\n"
			"the vehicle next enters a depot."));
		break;
	}
	description_text.recalc_size();
	add_component(&description_text);
	new_component<gui_divider_t>();

	// Policy-specific settings.
	switch (policy_nr)
	{
	case 2:
	{
		new_component<gui_label_t>("Type age");
		gui_aligned_container_t *type_row = add_table(3, 1);
		bt_type_months.add_listener(this);
		type_row->add_component(&bt_type_months);
		type_row->add_component(&ni_type_months);
		type_row->new_component<gui_label_t>("months before the retirement date");
		end_table();

		new_component<gui_label_t>("Service due");
		bt_maintenance.add_listener(this);
		add_component(&bt_maintenance);
		bt_overhaul.add_listener(this);
		add_component(&bt_overhaul);
		service_match_row = add_table(2, 1);
		service_match_row->new_component<gui_label_t>("Service due: match");
		cb_service_match.add_listener(this);
		service_match_row->add_component(&cb_service_match);
		end_table();

		new_component<gui_label_t>("Vehicle condition");
		gui_aligned_container_t *availability_row = add_table(3, 1);
		bt_availability.add_listener(this);
		availability_row->add_component(&bt_availability);
		availability_row->add_component(&ni_availability);
		availability_row->new_component<gui_label_t>("% availability");
		end_table();
		gui_aligned_container_t *mileage_row = add_table(3, 1);
		bt_mileage.add_listener(this);
		mileage_row->add_component(&bt_mileage);
		mileage_row->add_component(&ni_mileage);
		mileage_row->new_component<gui_label_t>("km since new");
		end_table();
		condition_match_row = add_table(2, 1);
		condition_match_row->new_component<gui_label_t>("Vehicle condition: match");
		cb_condition_match.add_listener(this);
		condition_match_row->add_component(&cb_condition_match);
		end_table();

		new_component<gui_label_t>("Action for a matching Consist", SYSCOL_TEXT_TITLE);
		cb_retirement_action.add_listener(this);
		add_component(&cb_retirement_action);
		replacement_row = add_table(2, 1);
		replacement_row->new_component<gui_label_t>("Replacement vehicle type");
		cb_target.add_listener(this);
		replacement_row->add_component(&cb_target);
		end_table();

		gui_aligned_container_t *mode_row = add_table(2, 1);
		mode_row->new_component<gui_label_t>("Mode");
		cb_mode.add_listener(this);
		mode_row->add_component(&cb_mode);
		end_table();
		automatic_row = add_table(1, 1);
		bt_confirm_automatic.add_listener(this);
		automatic_row->add_component(&bt_confirm_automatic);
		end_table();
		break;
	}
	case 3:
		new_component<gui_label_t>("When a vehicle is due for an overhaul", SYSCOL_TEXT_TITLE);
		cb_overhaul_option.add_listener(this);
		add_component(&cb_overhaul_option);
		replacement_row = add_table(2, 1);
		replacement_row->new_component<gui_label_t>("Replacement vehicle type");
		cb_target.add_listener(this);
		replacement_row->add_component(&cb_target);
		end_table();
		bt_apply_automatic.add_listener(this);
		add_component(&bt_apply_automatic);
		break;
	}

	add_component(&mode_hint_text);

	// The live summary restates the rule with the current values filled in.
	new_component<gui_label_t>("Policy summary", SYSCOL_TEXT_TITLE);
	gui_aligned_container_t *summary_box = add_table(1, 0);
	summary_box->set_table_frame(true, true);
	summary_box->set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	summary_box->add_component(&summary_text);
	end_table();

	gui_aligned_container_t *buttons = add_table(policy_nr == 2 ? 3 : 2, 1);
	if (policy_nr == 2)
	{
		bt_preview.add_listener(this);
		buttons->add_component(&bt_preview);
	}
	bt_save.add_listener(this);
	buttons->add_component(&bt_save);
	bt_cancel.add_listener(this);
	buttons->add_component(&bt_cancel);
	end_table();

	load_policy();
	refresh_ui();
	reset_min_windowsize();
}

void fleet_policy_frame_t::load_policy()
{
	const player_t::fleet_policy_t &policy = player->get_fleet_policies()[policy_nr];
	switch (policy_nr)
	{
	case 2:
	{
		const uint8 mode = policy.mode <= (uint8)player_t::fleet_policy_t::mode_automatic
			? policy.mode : (uint8)player_t::fleet_policy_t::mode_off;
		cb_mode.set_selection(mode);
		bt_type_months.pressed = policy.retirement_type_months_enabled != 0;
		ni_type_months.set_value(policy.retirement_type_months);
		bt_maintenance.pressed = policy.service_maintenance != 0;
		bt_overhaul.pressed = policy.service_overhaul != 0;
		cb_service_match.set_selection(policy.service_any ? 0 : 1);
		bt_availability.pressed = policy.condition_availability != 0;
		ni_availability.set_value(policy.availability_threshold);
		bt_mileage.pressed = policy.condition_mileage != 0;
		ni_mileage.set_value(policy.mileage_threshold);
		cb_condition_match.set_selection(policy.condition_any ? 0 : 1);
		cb_retirement_action.set_selection(policy.retirement_action == player_t::fleet_policy_t::action_replace ? 0 : 1);
		bt_confirm_automatic.pressed = policy.automatic_confirmed != 0;
		break;
	}
	case 3:
	{
		const uint8 option = policy.overhaul_option <= (uint8)player_t::fleet_policy_t::overhaul_best_value
			? policy.overhaul_option : (uint8)player_t::fleet_policy_t::overhaul_prefer;
		cb_overhaul_option.set_selection(option);
		bt_apply_automatic.pressed = policy.mode == player_t::fleet_policy_t::mode_automatic;
		break;
	}
	}
	for (uint32 i = 0; i < target_types.get_count(); i++)
	{
		if (policy.target_type_name[0] != 0  &&  strcmp(target_types[i]->get_name(), policy.target_type_name) == 0)
		{
			cb_target.set_selection(i + 1);
			break;
		}
	}
}

uint8 fleet_policy_frame_t::selected_mode()
{
	switch (policy_nr)
	{
	case 3:
		return bt_apply_automatic.pressed ? player_t::fleet_policy_t::mode_automatic : player_t::fleet_policy_t::mode_off;
	case 2:
	default:
	{
		const int selection = cb_mode.get_selection();
		return selection >= 0  &&  selection <= (int)player_t::fleet_policy_t::mode_automatic
			? (uint8)selection : (uint8)player_t::fleet_policy_t::mode_off;
	}
	}
}

uint8 fleet_policy_frame_t::selected_retirement_action()
{
	return cb_retirement_action.get_selection() == 1
		? player_t::fleet_policy_t::action_retire : player_t::fleet_policy_t::action_replace;
}

uint8 fleet_policy_frame_t::selected_overhaul_option()
{
	const int selection = cb_overhaul_option.get_selection();
	return selection >= 0  &&  selection <= (int)player_t::fleet_policy_t::overhaul_best_value
		? (uint8)selection : (uint8)player_t::fleet_policy_t::overhaul_prefer;
}

bool fleet_policy_frame_t::has_condition()
{
	return bt_type_months.pressed  ||  bt_maintenance.pressed  ||  bt_overhaul.pressed
		||  bt_availability.pressed  ||  bt_mileage.pressed;
}

bool fleet_policy_frame_t::needs_replacement_type()
{
	if (policy_nr == 2)
	{
		return selected_retirement_action() == player_t::fleet_policy_t::action_replace;
	}
	if (policy_nr == 3)
	{
		const uint8 option = selected_overhaul_option();
		return option == player_t::fleet_policy_t::overhaul_replace_if_costly
			||  option == player_t::fleet_policy_t::overhaul_best_value;
	}
	return false;
}

void fleet_policy_frame_t::collect_policy(player_t::fleet_policy_t &policy)
{
	policy.mode = selected_mode();
	switch (policy_nr)
	{
	case 2:
		policy.retirement_type_months_enabled = bt_type_months.pressed;
		policy.retirement_type_months = ni_type_months.get_value();
		policy.service_maintenance = bt_maintenance.pressed;
		policy.service_overhaul = bt_overhaul.pressed;
		policy.service_any = cb_service_match.get_selection() == 0;
		policy.condition_availability = bt_availability.pressed;
		policy.availability_threshold = ni_availability.get_value();
		policy.condition_mileage = bt_mileage.pressed;
		policy.mileage_threshold = ni_mileage.get_value();
		policy.condition_any = cb_condition_match.get_selection() == 0;
		policy.retirement_action = selected_retirement_action();
		policy.automatic_confirmed = bt_confirm_automatic.pressed;
		break;
	case 3:
		policy.overhaul_option = selected_overhaul_option();
		policy.automatic_confirmed = bt_apply_automatic.pressed;
		break;
	}

	if (needs_replacement_type())
	{
		const int target = cb_target.get_selection();
		if (target > 0  &&  target <= (int)target_types.get_count())
		{
			strncpy(policy.target_type_name, target_types[target - 1]->get_name(), lengthof(policy.target_type_name) - 1);
			policy.target_type_name[lengthof(policy.target_type_name) - 1] = 0;
		}
	}
}

bool fleet_policy_frame_t::set_row_visible(gui_aligned_container_t *row, bool visible)
{
	if (row != NULL  &&  row->is_visible() != visible)
	{
		row->set_visible(visible);
		return true;
	}
	return false;
}

void fleet_policy_frame_t::refresh_ui()
{
	if (policy_nr == 2)
	{
		set_row_visible(replacement_row, selected_retirement_action() == player_t::fleet_policy_t::action_replace);
		set_row_visible(automatic_row, selected_mode() == player_t::fleet_policy_t::mode_automatic);
		set_row_visible(service_match_row, bt_maintenance.pressed  &&  bt_overhaul.pressed);
		set_row_visible(condition_match_row, bt_availability.pressed  &&  bt_mileage.pressed);
	}
	else if (policy_nr == 3)
	{
		const uint8 option = selected_overhaul_option();
		set_row_visible(replacement_row, option == player_t::fleet_policy_t::overhaul_replace_if_costly
			||  option == player_t::fleet_policy_t::overhaul_best_value);
	}
	update_summary();
	reset_min_windowsize();
}

void fleet_policy_frame_t::update_summary()
{
	summary_buf.clear();
	mode_hint_buf.clear();

	switch (policy_nr)
	{
	case 2:
	{
		if (!has_condition())
		{
			summary_buf.append(translator::translate(
				"No condition is enabled. Enable at least one condition before\n"
				"saving this policy.\n"));
		}
		else
		{
			summary_buf.append(translator::translate("A Consist is affected when one of its vehicles matches:\n"));
			if (bt_type_months.pressed)
			{
				summary_buf.printf(translator::translate("  - the type is within %u months of its retirement date\n"),
					ni_type_months.get_value());
			}
			if (bt_maintenance.pressed  ||  bt_overhaul.pressed)
			{
				if (bt_maintenance.pressed  &&  bt_overhaul.pressed)
				{
					summary_buf.append(cb_service_match.get_selection() == 0
						? translator::translate("  - routine maintenance or an overhaul is due\n")
						: translator::translate("  - routine maintenance and an overhaul are both due\n"));
				}
				else
				{
					summary_buf.append(bt_maintenance.pressed
						? translator::translate("  - routine maintenance is due\n")
						: translator::translate("  - an overhaul is due\n"));
				}
			}
			if (bt_availability.pressed  &&  bt_mileage.pressed)
			{
				if (cb_condition_match.get_selection() == 0)
				{
					summary_buf.printf(translator::translate("  - availability is below %u%% or mileage is above %u km\n"),
						ni_availability.get_value(), ni_mileage.get_value());
				}
				else
				{
					summary_buf.printf(translator::translate("  - availability is below %u%% and mileage is above %u km\n"),
						ni_availability.get_value(), ni_mileage.get_value());
				}
			}
			else if (bt_availability.pressed)
			{
				summary_buf.printf(translator::translate("  - availability is below %u%%\n"), ni_availability.get_value());
			}
			else if (bt_mileage.pressed)
			{
				summary_buf.printf(translator::translate("  - mileage is above %u km\n"), ni_mileage.get_value());
			}
		}

		if (selected_retirement_action() == player_t::fleet_policy_t::action_replace)
		{
			const int target = cb_target.get_selection();
			if (target > 0  &&  target <= (int)target_types.get_count())
			{
				summary_buf.printf(translator::translate(
					"Action: replace the Consist's vehicles with %s when it next\n"
					"enters a depot for maintenance.\n"),
					translator::translate(target_types[target - 1]->get_name()));
			}
			else
			{
				summary_buf.append(translator::translate(
					"Action: choose a replacement vehicle type before saving.\n"));
			}
		}
		else
		{
			summary_buf.append(translator::translate(
				"Action: send the Consist to a depot and stop it loading so that\n"
				"its vehicles can be retired, scrapped or sold.\n"));
		}

		switch (selected_mode())
		{
		case player_t::fleet_policy_t::mode_advise:
			mode_hint_buf.append(translator::translate(
				"Advise: Preview now reports the matching Consists. Nothing changes\n"
				"until you act on the report."));
			break;
		case player_t::fleet_policy_t::mode_draft:
			mode_hint_buf.append(translator::translate(
				"Draft: Preview now opens a plan of the matching Consists. Nothing\n"
				"changes until you confirm the plan."));
			break;
		case player_t::fleet_policy_t::mode_automatic:
			mode_hint_buf.append(translator::translate(
				"Automatic: the policy acts during the simulation without asking.\n"
				"Tick the confirmation below."));
			break;
		default:
			mode_hint_buf.append(translator::translate("Off: the policy does nothing."));
			break;
		}
		break;
	}

	case 3:
	{
		if (!bt_apply_automatic.pressed)
		{
			summary_buf.append(translator::translate("The policy is off. No recipe will be set.\n"));
			mode_hint_buf.append(translator::translate("The rule is off."));
		}
		else
		{
			mode_hint_buf.append(translator::translate("The rule runs automatically during the simulation."));
		}

		switch (selected_overhaul_option())
		{
		case player_t::fleet_policy_t::overhaul_upgrade:
			summary_buf.append(translator::translate(
				"When a vehicle is due for an overhaul, it is upgraded in place if\n"
				"its type has an upgrade. Otherwise it is overhauled normally."));
			break;
		case player_t::fleet_policy_t::overhaul_replace_if_costly:
		{
			const int target = cb_target.get_selection();
			if (target > 0  &&  target <= (int)target_types.get_count())
			{
				summary_buf.printf(translator::translate(
					"When a vehicle is due for an overhaul, its overhaul cost is compared\n"
					"with its value. If the overhaul costs more, a replacement recipe for\n"
					"%s is set.\n"),
					translator::translate(target_types[target - 1]->get_name()));
			}
			else
			{
				summary_buf.append(translator::translate(
					"When a vehicle is due for an overhaul, its overhaul cost is compared\n"
					"with its value. Choose a replacement vehicle type before saving."));
			}
			break;
		}
		case player_t::fleet_policy_t::overhaul_best_value:
		{
			const int target = cb_target.get_selection();
			if (target > 0  &&  target <= (int)target_types.get_count())
			{
				summary_buf.printf(translator::translate(
					"When a vehicle is due for an overhaul, the overhaul cost, upgrade\n"
					"price and replacement cost for %s are compared. The cheapest\n"
					"recipe is set; if overhauling is cheapest, no recipe is set.\n"),
					translator::translate(target_types[target - 1]->get_name()));
			}
			else
			{
				summary_buf.append(translator::translate(
					"When a vehicle is due for an overhaul, the overhaul cost, upgrade\n"
					"price and replacement cost are compared. Choose a replacement\n"
					"vehicle type before saving."));
			}
			break;
		}
		default:
			summary_buf.append(translator::translate(
				"When a vehicle is due for an overhaul, it is overhauled normally.\n"
				"No upgrade or replacement recipe is set."));
			break;
		}
		break;
	}
	}

	summary_text.recalc_size();
	mode_hint_text.recalc_size();
}

void fleet_policy_frame_t::show_warning(const char *text)
{
	create_win(new fleet_policy_warning_t(text), w_info, magic_none);
}

void fleet_policy_frame_t::evaluate()
{
	if (policy_nr != 2)
	{
		return;
	}
	if (!has_condition())
	{
		show_warning("Choose at least one condition before previewing this policy.");
		return;
	}
	if (selected_retirement_action() == player_t::fleet_policy_t::action_replace  &&  cb_target.get_selection() <= 0)
	{
		show_warning("Choose a replacement vehicle type before previewing this policy.");
		return;
	}
	player_t::fleet_policy_t preview = player->get_fleet_policies()[policy_nr];
	collect_policy(preview);
	const fleet_plan_draft_t draft = evaluate_policy(player, preview, policy_nr);
	if (draft.convoys.empty())
	{
		cbuffer_t message;
		message.printf(translator::translate("%s matches no Consists."),
			translator::translate(player_t::fleet_policy_names[policy_nr]));
		create_win(new fleet_policy_advice_t(message, draft), w_info, magic_none);
		return;
	}
	if (preview.mode == player_t::fleet_policy_t::mode_draft)
	{
		create_win(new fleet_plan_frame_t(player, draft), w_info, magic_none);
		destroy_win(this);
		return;
	}
	cbuffer_t message;
	message.append(draft.reason);
	create_win(new fleet_policy_advice_t(message, draft), w_info, magic_none);
}

void fleet_policy_frame_t::apply()
{
	if (policy_nr == 2)
	{
		if (!has_condition())
		{
			show_warning("Choose at least one condition before saving this policy.");
			return;
		}
		if (selected_retirement_action() == player_t::fleet_policy_t::action_replace  &&  cb_target.get_selection() <= 0)
		{
			show_warning("Choose a replacement vehicle type before saving this policy.");
			return;
		}
		if (selected_mode() == player_t::fleet_policy_t::mode_automatic  &&  !bt_confirm_automatic.pressed)
		{
			show_warning("Automatic mode changes the world without asking. Tick the confirmation box, or choose another mode.");
			return;
		}
	}
	if (policy_nr == 3  &&  needs_replacement_type()  &&  cb_target.get_selection() <= 0)
	{
		show_warning("Choose a replacement vehicle type before saving this policy.");
		return;
	}

	player_t::fleet_policy_t edited = player->get_fleet_policies()[policy_nr];
	collect_policy(edited);

	const int target = cb_target.get_selection();
	send_policy_action(player, policy_nr, edited,
		target > 0  &&  target <= (int)target_types.get_count() ? target_types[target - 1] : NULL);
	destroy_win(this);
}

bool fleet_policy_frame_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	if (component == &bt_save)
	{
		apply();
		return true;
	}
	if (component == &bt_preview)
	{
		evaluate();
		return true;
	}
	if (component == &bt_type_months  ||  component == &bt_maintenance  ||  component == &bt_overhaul
		||  component == &bt_availability  ||  component == &bt_mileage
		||  component == &bt_apply_automatic  ||  component == &bt_confirm_automatic
		||  component == &cb_mode  ||  component == &cb_target
		||  component == &cb_retirement_action  ||  component == &cb_overhaul_option
		||  component == &cb_service_match  ||  component == &cb_condition_match)
	{
		refresh_ui();
		return true;
	}
	return false;
}
