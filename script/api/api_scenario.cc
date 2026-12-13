/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "api.h"

/** @file api_scenario.cc exports scenario related functions. */

#include "../api_class.h"
#include "../api_function.h"
#include "../../dataobj/environment.h"
#include "../../dataobj/koord.h"
#include "../../dataobj/koord3d.h"
#include "../../dataobj/scenario.h"
#include "../../dataobj/settings.h"
#include "../../dataobj/translator.h"
#include "../../bauer/pier_builder.h"
#include "../../bauer/tunnelbauer.h"
#include "../../bauer/vehikelbauer.h"
#include "../../descriptor/pier_desc.h"
#include "../../descriptor/tunnel_desc.h"
#include "../../descriptor/vehicle_desc.h"
#include "../../network/network_socket_list.h"
#include "../../utils/simstring.h"

#include "../../simintr.h"
#include "../../simworld.h"

using namespace script_api;

static char buf[40];


// Scenario-only test hook. Simplified maintenance suppresses every
// convoi_t::is_maintenance_needed() result, so a case that exercises the
// conditional-depot decision must be able to turn it off. The setting is saved
// world state; each scenario runs in its own process, and the hook is not
// exposed in normal play.
static bool set_simplified_maintenance_for_testing(bool value)
{
	// The setting is saved world state. A scenario runs on the server only, but
	// a connected client would not receive this direct mutation as a command.
	if (env_t::networkmode
		&& (socket_list_t::get_connected_clients() != 0 || socket_list_t::get_playing_clients() != 0))
	{
		return false;
	}
	welt->get_settings().set_simplified_maintenance(value);
	return true;
}


// Scenario-only test hook. Changes the live world's distance scale through the
// normal settings setter, which must re-derive the process-global object
// descriptors. Refused while a network client is connected because the change
// would not travel as a command.
static bool set_meters_per_tile_for_testing(uint16 meters_per_tile)
{
	if (env_t::networkmode
		&& (socket_list_t::get_connected_clients() != 0 || socket_list_t::get_playing_clients() != 0))
	{
		return false;
	}
	if (meters_per_tile == 0)
	{
		return false;
	}
	welt->get_settings().set_meters_per_tile(meters_per_tile);
	return true;
}


// Scenario-only test hook. Piers have no Squirrel descriptor class, so a test
// that checks the pier descriptor's scaled price cannot look it up through the
// descriptor API. Returns zero when no pier with @p name is registered.
static sint64 get_pier_price_for_testing(const char *name)
{
	const pier_desc_t *desc = pier_builder_t::get_desc(name);
	return desc ? desc->get_value() : 0;
}

// Scenario-only test hook. Returns the pier descriptor's exact scaled monthly
// maintenance in thousandths of a Simucent, or zero when the pier is not
// registered.
static sint64 get_pier_maintenance_milli_for_testing(const char *name)
{
	const pier_desc_t *desc = pier_builder_t::get_desc(name);
	return desc ? desc->get_maintenance_milli() : 0;
}


// Scenario-only test hook. Tunnels have no Squirrel descriptor class, so a
// test that checks a tunnel descriptor's scaled sub-cost cannot look it up
// through the descriptor API. Returns the subsea construction cost per tile at
// the live world's distance scale, or zero when no tunnel with @p name is
// registered or the tunnel forbids subsea construction.
static sint64 get_tunnel_subsea_cost_for_testing(const char *name)
{
	const tunnel_desc_t *desc = tunnel_builder_t::get_desc(name);
	return desc && desc->get_subsea_allowed()
		? desc->get_scaled_subsea_cost(welt->get_settings().get_meters_per_tile()) : 0;
}

// Scenario-only test hook. Returns the subsea construction cost per tile that
// tunnel_builder_t::get_total_cost books: the distance-scaled sub-cost adjusted
// by the infrastructure price index through the same helper that construction
// uses. Returns zero when no tunnel with @p name is registered or the tunnel
// forbids subsea construction.
static sint64 get_tunnel_subsea_cost_inflated_for_testing(const char *name)
{
	const tunnel_desc_t *desc = tunnel_builder_t::get_desc(name);
	return desc && desc->get_subsea_allowed()
		? tunnel_builder_t::get_inflation_adjusted_amount(
			desc->get_scaled_subsea_cost(welt->get_settings().get_meters_per_tile())) : 0;
}

// Scenario-only test hook. Returns the tunnel descriptor's subsea monthly
// maintenance per tile at the live world's distance scale, in thousandths of a
// Simucent, or zero when no tunnel with @p name is registered.
static sint64 get_tunnel_subsea_maintenance_milli_for_testing(const char *name)
{
	const tunnel_desc_t *desc = tunnel_builder_t::get_desc(name);
	return desc
		? desc->get_subsea_maintenance_milli(welt->get_settings().get_meters_per_tile()) : 0;
}

// Scenario-only test hook. Returns the sub-waterline construction cost per tile
// at the live world's distance scale, or zero when no tunnel with @p name is
// registered or the tunnel forbids sub-waterline construction.
static sint64 get_tunnel_subwaterline_cost_for_testing(const char *name)
{
	const tunnel_desc_t *desc = tunnel_builder_t::get_desc(name);
	return desc && desc->get_subwaterline_allowed()
		? desc->get_scaled_subwaterline_cost(welt->get_settings().get_meters_per_tile()) : 0;
}

// Scenario-only test hook. Returns the tunnel descriptor's sub-waterline
// monthly maintenance per tile at the live world's distance scale, in
// thousandths of a Simucent, or zero when no tunnel with @p name is registered.
static sint64 get_tunnel_subwaterline_maintenance_milli_for_testing(const char *name)
{
	const tunnel_desc_t *desc = tunnel_builder_t::get_desc(name);
	return desc
		? desc->get_subwaterline_maintenance_milli(welt->get_settings().get_meters_per_tile()) : 0;
}


// Scenario-only test hook. Returns the named vehicle descriptor's monthly fixed
// cost through the same getter the game uses, or zero when no vehicle with
// @p name is registered. The descriptor API does not expose this cost.
static sint64 get_vehicle_fixed_cost_for_testing(const char *name)
{
	const vehicle_desc_t *desc = vehicle_builder_t::get_info(name);
	return desc ? desc->get_fixed_cost() : 0;
}

// Scenario-only test hook. Returns the named vehicle descriptor's initial
// overhaul cost through the same getter the game uses, or zero when no vehicle
// with @p name is registered. The descriptor API does not expose this cost.
static sint64 get_vehicle_initial_overhaul_cost_for_testing(const char *name)
{
	const vehicle_desc_t *desc = vehicle_builder_t::get_info(name);
	return desc ? desc->get_initial_overhaul_cost() : 0;
}

// Scenario-only test hook. Returns the named vehicle descriptor's maximum
// overhaul cost through the same getter the game uses, or zero when no vehicle
// with @p name is registered. The descriptor API does not expose this cost.
static sint64 get_vehicle_max_overhaul_cost_for_testing(const char *name)
{
	const vehicle_desc_t *desc = vehicle_builder_t::get_info(name);
	return desc ? desc->get_max_overhaul_cost() : 0;
}

// TESTING: scenario-only test hook. Returns the monthly staff salary after the
// same calc_adjusted_monthly_figure conversion used by convoi_t::get_salaries
// and finance_t::get_staff_costs_with_bits. The scale-change scenario uses it
// to assert that karte_t::set_scale() does not apply a second distance
// conversion to karte_t::salaries.
static sint64 get_adjusted_staff_salary_for_testing(sint32 monthyear, uint8 staff_type)
{
	return welt->calc_adjusted_monthly_figure(welt->get_staff_salary(monthyear, staff_type));
}


static plainstring double_to_string(double f, sint32 decimals)
{
	number_to_string(buf, f, decimals);
	return buf;
}

static plainstring integer_to_string(sint64 f)
{
	number_to_string(buf, f, 0);
	return buf;
}

static plainstring money_to_string_intern(sint64 m)
{
	money_to_string(buf, m, false);

	return buf;
}

static plainstring difftick_to_string_intern(sint32 f )
{
	return difftick_to_string( f, false );
}

static plainstring koord_to_string_intern(koord k)
{
	return k.get_str();
}

static plainstring koord3d_to_string_intern(koord3d k)
{
	return k.get_str();
}

/*
 * Standard semantics: clear_way_tool_rect/cube(player_nr, tool_id, wt, nw, se,
 * allow) removes the stored rectangular rule of the requested kind, allow=true
 * meaning an allow rule and allow=false a forbid rule.
 *
 * Extended stores rectangular scenario rules only as forbid rules; its
 * allow_way_tool_rect/allow_way_tool_cube calls remove a forbid rule. Therefore:
 *  - allow=false (clear the forbid rule) maps to allow_way_tool_* here;
 *  - allow=true (clear an allow rule) has nothing to clear, because Extended
 *    never stores an allow rule. It is deliberately a no-op, not a prohibition:
 *    it must not add a forbid rule, which is what an inverted mapping would do.
 */
void clear_way_tool_rect(uint8 player_nr, uint16 tool_id, waytype_t wt, koord pos_nw, koord pos_se, bool allow)
{
	if (!allow) {
		welt->get_scenario()->allow_way_tool_rect(player_nr, tool_id, wt, pos_nw, pos_se);
	}
}

void clear_way_tool_cube(uint8 player_nr, uint16 tool_id, waytype_t wt, koord3d pos_nw, koord3d pos_se, bool allow)
{
	if (!allow) {
		welt->get_scenario()->allow_way_tool_cube(player_nr, tool_id, wt, pos_nw, pos_se);
	}
}

void export_string_methods(HSQUIRRELVM vm)
{
	/**
	 * Helper method to translate strings.
	 * @param text string to translate
	 * @returns translation of given string
	 */
	// need to identify the correct overloaded function
	register_method<const char* (*)(const char*)>(vm, &translator::translate, "translate");

	/**
	 * Pretty-print floating point numbers, use language specific separator for powers of thousands.
	 * @param value number to print
	 * @param decimals how many decimals should be printed
	 * @returns a nice string
	 */
	register_method(vm, &double_to_string, "double_to_string");

	/**
	 * Pretty-print integers, use language specific separator for powers of thousands.
	 * @param value number to print
	 * @returns a nice string
	 */
	register_method(vm, &integer_to_string, "integer_to_string");

	/**
	 * Pretty-print money values, use language specific separator for powers of thousands.
	 * @param value number to print
	 * @returns a nice string with trailing dollar-sign
	 */
	register_method(vm, &money_to_string_intern, "money_to_string");

	/**
	 * Print coordinates, does automatic rotation.
	 * @param c coordinate
	 * @returns a nice string
	 */
	register_method(vm, &koord_to_string_intern, "coord_to_string");

	/**
	 * Print coordinates, does automatic rotation.
	 * @param c coordinate
	 * @returns a nice string
	 */
	register_method(vm, &koord3d_to_string_intern, "coord3d_to_string");

	/**
	 * Get name of given month.
	 * @param month number between 0 (january) and 11 (december)
	 * @returns month name in language of server
	 */
	register_method(vm, &translator::get_month_name, "get_month_name");

	/**
	 * Translates difference of ticks to string.
	 */
	register_method(vm, &difftick_to_string_intern, "difftick_to_string");
}


void export_scenario(HSQUIRRELVM vm)
{
	/**
	 * Helper method to load scenario-related translation files.
	 * Tries to load files in the following order relative to pakxx/scenario:
	 * -# scenario-name/iso/filename
	 * -# scenario-name/en/filename
	 * -# scenario-name/filename
	 *
	 * Here, iso refers to iso-abbreviation of currently active language.
	 *
	 * The content of the files is cached. The cache is cleared upon reloading of savegame.
	 * @param file name of txt-file
	 * @return content of loaded file
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &scenario_t::load_language_file, "load_language_file");

	/**
	 * Scenario-only test hook. Enables or disables simplified maintenance for
	 * the running world. A case that exercises the conditional-depot decision
	 * needs the setting off, because simplified maintenance suppresses every
	 * convoi_t::is_maintenance_needed() result.
	 * @param value true to enable simplified maintenance
	 * @returns true
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &set_simplified_maintenance_for_testing, "set_simplified_maintenance_for_testing");

	/**
	 * Scenario-only test hook. Changes the live world's distance scale through
	 * the normal settings setter, which must re-derive the shared object
	 * descriptors. Used to assert that descriptor prices follow a scale change
	 * and return when the scale is restored.
	 * @param meters_per_tile new distance scale; must be non-zero
	 * @returns true if the setting was applied, false if the hook is unavailable
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &set_meters_per_tile_for_testing, "set_meters_per_tile_for_testing");

	/**
	 * Scenario-only test hook. Returns the scaled construction price of the
	 * named pier descriptor, or zero when the pier is not registered. Piers
	 * have no Squirrel descriptor class.
	 * @param name pier descriptor name
	 * @returns price in Simucents
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_pier_price_for_testing, "get_pier_price_for_testing");

	/**
	 * Scenario-only test hook. Returns the exact scaled monthly maintenance of
	 * the named pier descriptor in thousandths of a Simucent, or zero when the
	 * pier is not registered.
	 * @param name pier descriptor name
	 * @returns maintenance in thousandths of a Simucent
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_pier_maintenance_milli_for_testing, "get_pier_maintenance_milli_for_testing");

	/**
	 * Scenario-only test hook. Returns the subsea construction cost per tile of
	 * the named tunnel descriptor at the live world's distance scale, or zero
	 * when the tunnel is not registered or forbids subsea construction. Tunnels
	 * have no Squirrel descriptor class.
	 * @param name tunnel descriptor name
	 * @returns cost in Simucents per tile
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_tunnel_subsea_cost_for_testing, "get_tunnel_subsea_cost_for_testing");

	/**
	 * Scenario-only test hook. Returns the subsea construction cost per tile
	 * that `tunnel_builder_t::get_total_cost` books: the distance-scaled
	 * sub-cost adjusted by the infrastructure price index through
	 * `tunnel_builder_t::get_inflation_adjusted_amount`. Returns zero when the
	 * tunnel is not registered or forbids subsea construction.
	 * @param name tunnel descriptor name
	 * @returns inflated cost in Simucents per tile
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_tunnel_subsea_cost_inflated_for_testing, "get_tunnel_subsea_cost_inflated_for_testing");

	/**
	 * Scenario-only test hook. Returns the subsea monthly maintenance per tile
	 * of the named tunnel descriptor at the live world's distance scale, in
	 * thousandths of a Simucent, or zero when the tunnel is not registered.
	 * @param name tunnel descriptor name
	 * @returns maintenance in thousandths of a Simucent per tile
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_tunnel_subsea_maintenance_milli_for_testing, "get_tunnel_subsea_maintenance_milli_for_testing");

	/**
	 * Scenario-only test hook. Returns the sub-waterline construction cost per
	 * tile of the named tunnel descriptor at the live world's distance scale, or
	 * zero when the tunnel is not registered or forbids sub-waterline
	 * construction.
	 * @param name tunnel descriptor name
	 * @returns cost in Simucents per tile
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_tunnel_subwaterline_cost_for_testing, "get_tunnel_subwaterline_cost_for_testing");

	/**
	 * Scenario-only test hook. Returns the sub-waterline monthly maintenance per
	 * tile of the named tunnel descriptor at the live world's distance scale, in
	 * thousandths of a Simucent, or zero when the tunnel is not registered.
	 * @param name tunnel descriptor name
	 * @returns maintenance in thousandths of a Simucent per tile
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_tunnel_subwaterline_maintenance_milli_for_testing, "get_tunnel_subwaterline_maintenance_milli_for_testing");

	/**
	 * Scenario-only test hook. Returns the monthly fixed cost of the named
	 * vehicle descriptor through `vehicle_desc_t::get_fixed_cost()`, or zero
	 * when the vehicle is not registered. The descriptor API does not expose
	 * this cost.
	 * @param name vehicle descriptor name
	 * @returns monthly fixed cost in Simucents
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_vehicle_fixed_cost_for_testing, "get_vehicle_fixed_cost_for_testing");

	/**
	 * Scenario-only test hook. Returns the initial overhaul cost of the named
	 * vehicle descriptor through `vehicle_desc_t::get_initial_overhaul_cost()`,
	 * or zero when the vehicle is not registered. The descriptor API does not
	 * expose this cost.
	 * @param name vehicle descriptor name
	 * @returns initial overhaul cost in Simucents
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_vehicle_initial_overhaul_cost_for_testing, "get_vehicle_initial_overhaul_cost_for_testing");

	/**
	 * Scenario-only test hook. Returns the maximum overhaul cost of the named
	 * vehicle descriptor through `vehicle_desc_t::get_max_overhaul_cost()`, or
	 * zero when the vehicle is not registered. The descriptor API does not
	 * expose this cost.
	 * @param name vehicle descriptor name
	 * @returns maximum overhaul cost in Simucents
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_vehicle_max_overhaul_cost_for_testing, "get_vehicle_max_overhaul_cost_for_testing");

	/**
	 * Scenario-only test hook. Returns the monthly salary of a staff type after
	 * `karte_t::calc_adjusted_monthly_figure`, the conversion used by
	 * `convoi_t::get_salaries` and `finance_t::get_staff_costs_with_bits`.
	 * @param monthyear month in the game's year*12 representation
	 * @param staff_type staff grade index
	 * @returns adjusted monthly salary in Simucents
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	register_method(vm, &get_adjusted_staff_salary_for_testing, "get_adjusted_staff_salary_for_testing");

	/**
	 * Table with methods to forbid and allow tools.
	 *
	 * Tools that are set to forbidden using the forbid_* methods can be allowed
	 * again by calls to the respective allow_* method with exact the same parameters.
	 *
	 * @note Only available in scenario mode.
	 * @ingroup scen_only
	 */
	begin_class(vm, "rules", 0);

	/**
	 * Forbid tool.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &scenario_t::forbid_tool, "forbid_tool");

	/**
	 * Allow tool.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &scenario_t::allow_tool,  "allow_tool");

	/**
	 * Forbid tool with certain waytype.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @param wt waytype
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &scenario_t::forbid_way_tool, "forbid_way_tool");

	/**
	 * Allow tool with certain waytype.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @param wt waytype
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &scenario_t::allow_way_tool,  "allow_way_tool");

	/**
	 * Forbid tool with certain waytype within rectangular region on the map.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @param wt waytype
	 * @param pos_nw coordinate of north-western corner of rectangle
	 * @param pos_se coordinate of south-eastern corner of rectangle
	 * @param err error message presented to user when trying to apply this tool, see also @ref is_work_allowed_here
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &scenario_t::forbid_way_tool_rect, "forbid_way_tool_rect");

	/**
	 * Allow tool with certain waytype within rectangular region on the map.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @param wt waytype
	 * @param pos_nw coordinate of north-western corner of rectangle
	 * @param pos_se coordinate of south-eastern corner of rectangle
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &scenario_t::allow_way_tool_rect,  "allow_way_tool_rect");

	/**
	 * Forbid tool with certain waytype within cubic region on the map.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @param wt waytype
	 * @param pos_nw 3d-coordinate of north-western corner of cube
	 * @param pos_se 3d-coordinate of south-eastern corner of cube
	 * @param err error message presented to user when trying to apply this tool, see also @ref is_work_allowed_here
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &scenario_t::forbid_way_tool_cube, "forbid_way_tool_cube");

	/**
	 * Allow tool with certain waytype within cubic region on the map.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @param wt waytype
	 * @param pos_nw 3d-coordinate of north-western corner of cube
	 * @param pos_se 3d-coordinate of south-eastern corner of cube
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &scenario_t::allow_way_tool_cube,  "allow_way_tool_cube");

	/**
	 * Allow again an internal tool.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &scenario_t::allow_tool, "clear_forbid_tool");

	/**
	 * Clear rule with certain waytype.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @param wt waytype
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &scenario_t::allow_way_tool, "clear_forbid_way_tool");

	/**
	 * Clear rule with certain waytype within rectangular region on the map.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @param wt waytype
	 * @param pos_nw coordinate of north-western corner of rectangle
	 * @param pos_se coordinate of south-eastern corner of rectangle
	 * @param allow false clears the stored forbid rule. true would clear a
	 *              stored allow rule; Extended stores no allow rules, so true
	 *              has no effect.
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &clear_way_tool_rect, "clear_way_tool_rect");

	/**
	 * Clear rule with certain waytype within cubic region on the map.
	 *
	 * @param player_nr number of player this rule applies to,
	 *                  if this is set to player_all then this acts for all players except public player
	 * @param tool_id id of tool
	 * @param wt waytype
	 * @param pos_nw 3d-coordinate of north-western corner of cube
	 * @param pos_se 3d-coordinate of south-eastern corner of cube
	 * @param allow false clears the stored forbid rule. true would clear a
	 *              stored allow rule; Extended stores no allow rules, so true
	 *              has no effect.
	 * @see tool_ids way_types player_all
	 */
	STATIC register_method(vm, &clear_way_tool_cube, "clear_way_tool_cube");

	/**
	 * Clear all forbidding rules, effectively allowing all tools again that were forbidden using functions of the table @ref rules.
	 *
	 * Only effects tools forbidden by rules::forbid_tool, rules::forbid_way_tool, rules::forbid_way_tool_cube, rules::forbid_way_tool_rect.
	 * The result of ::is_tool_allowed and ::is_work_allowed_here is not influenced.
	 */
	STATIC register_method(vm, &scenario_t::clear_rules,  "clear");

	/**
	 * Signals that toolbars and active tools need to be checked against scenario rules again.
	 */
	STATIC register_method(vm, &scenario_t::gui_needs_update,  "gui_needs_update");

	end_class(vm);


	/**
	 * Table with methods help debugging.
	 * @note Only available in scenario mode.
	 */
	begin_class(vm, "debug", 0);

	/**
	 * @returns text containing all active rules, can be used in @ref get_debug_text
	 * @note Only available in scenario mode.
	 */
	STATIC register_method(vm, &scenario_t::get_forbidden_text,  "get_forbidden_text");

	end_class(vm);
}
