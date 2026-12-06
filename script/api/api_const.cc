/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "api.h"

/** @file api_const.cc exports constants */

#include "../api_param.h"
#include "../../obj/simobj.h"
#include "../../obj/roadsign.h"
#include "../../simhalt.h"
#include "../../player/finance.h"
#include "../../boden/wege/schiene.h"
#include "../../simconvoi.h"
#include "../../simmenu.h"
#include "../../simunits.h"

using namespace script_api;

#define begin_enum(name) sq_pushconsttable(vm);
#define end_enum() sq_setconsttable(vm);
#define enum_slot create_slot<SQInteger>

void export_global_constants(HSQUIRRELVM vm)
{
	/**
	 * Constants to identify tools, ie actions a player can perform to
	 * alter the state of the game.
	 */
	begin_enum("tool_ids");
	/// remover tool
	enum_slot(vm, "tool_remover",   TOOL_REMOVER | GENERAL_TOOL);
	/// raise land tool
	enum_slot(vm, "tool_raise_land", TOOL_RAISE_LAND | GENERAL_TOOL);
	/// lower land tool
	enum_slot(vm, "tool_lower_land", TOOL_LOWER_LAND | GENERAL_TOOL);
	/// artificial slope
	enum_slot(vm, "tool_setslope", TOOL_SETSLOPE | GENERAL_TOOL);
	/// restore natural slope
	enum_slot(vm, "tool_restoreslope", TOOL_RESTORESLOPE | GENERAL_TOOL);
	/// set marker
	enum_slot(vm, "tool_set_marker", TOOL_MARKER | GENERAL_TOOL);
	/// clear block reservation
	enum_slot(vm, "tool_clear_reservation", TOOL_CLEAR_RESERVATION | GENERAL_TOOL);
	/// build transformer
	enum_slot(vm, "tool_build_transformer", TOOL_TRANSFORMER | GENERAL_TOOL);
	/// add city
	enum_slot(vm, "tool_add_city", TOOL_ADD_CITY | GENERAL_TOOL);
	/// change city size
	enum_slot(vm, "tool_change_city_size", TOOL_CHANGE_CITY_SIZE | GENERAL_TOOL);
	/// plant a tree
	enum_slot(vm, "tool_plant_tree", TOOL_PLANT_TREE | GENERAL_TOOL);
	// not needed? enum__slot(vm, "tool_schedule_add", TOOL_SCHEDULE_ADD | GENERAL_TOOL);
	// not needed? enum__slot(vm, "tool_schedule_ins", TOOL_SCHEDULE_INS | GENERAL_TOOL);
	/// build ways
	enum_slot(vm, "tool_build_way", TOOL_BUILD_WAY | GENERAL_TOOL);
	/// build bridges
	enum_slot(vm, "tool_build_bridge", TOOL_BUILD_BRIDGE | GENERAL_TOOL);
	/// build tunnel
	enum_slot(vm, "tool_build_tunnel", TOOL_BUILD_TUNNEL | GENERAL_TOOL);
	/// remove way
	enum_slot(vm, "tool_remove_way", TOOL_WAYREMOVER | GENERAL_TOOL);
	/// build overhead wires
	enum_slot(vm, "tool_build_wayobj", TOOL_BUILD_WAYOBJ | GENERAL_TOOL);
	/// build stations
	enum_slot(vm, "tool_build_station", TOOL_BUILD_STATION | GENERAL_TOOL);
	/// build signals and road signs
	enum_slot(vm, "tool_build_roadsign", TOOL_BUILD_ROADSIGN | GENERAL_TOOL);
	/// build depot
	enum_slot(vm, "tool_build_depot", TOOL_BUILD_DEPOT | GENERAL_TOOL);
	/// build city houses
	enum_slot(vm, "tool_build_house", TOOL_BUILD_HOUSE | GENERAL_TOOL);
	/// create industry chain with end consumer not in cities
	enum_slot(vm, "tool_land_chain", TOOL_BUILD_LAND_CHAIN | GENERAL_TOOL);
	/// create industry chain with end consumer in cities
	enum_slot(vm, "tool_city_chain", TOOL_CITY_CHAIN | GENERAL_TOOL);
	/// build a factory
	enum_slot(vm, "tool_build_factory", TOOL_BUILD_FACTORY | GENERAL_TOOL);
	/// link factories
	enum_slot(vm, "tool_link_factory", TOOL_LINK_FACTORY | GENERAL_TOOL);
	/// build headquarters
	enum_slot(vm, "tool_headquarter", TOOL_HEADQUARTER | GENERAL_TOOL);
	/// lock map: switching players not allowed anymore
	enum_slot(vm, "tool_lock_game", TOOL_LOCK_GAME | GENERAL_TOOL);
	/// add city car
	enum_slot(vm, "tool_add_citycar", TOOL_ADD_CITYCAR | GENERAL_TOOL);
	/// create forest
	enum_slot(vm, "tool_forest", TOOL_FOREST | GENERAL_TOOL);
	/// move stop tool
	enum_slot(vm, "tool_stop_mover", TOOL_STOP_MOVER | GENERAL_TOOL);
	/// make stop public
	enum_slot(vm, "tool_make_stop_public", TOOL_MAKE_STOP_PUBLIC | GENERAL_TOOL);
	/// remove way objects like overheadwires
	enum_slot(vm, "tool_remove_wayobj", TOOL_REMOVE_WAYOBJ | GENERAL_TOOL);
	// not needed? enum__slot(vm, "tool_sliced_and_underground_view", TOOL_SLICED_AND_UNDERGROUND_VIEW | GENERAL_TOOL);
	/// buy a house
	enum_slot(vm, "tool_buy_house", TOOL_BUY_HOUSE | GENERAL_TOOL);
	/// build city road with pavement
	enum_slot(vm, "tool_build_cityroad", TOOL_BUILD_CITYROAD | GENERAL_TOOL);
	/// alter water height
	enum_slot(vm, "tool_change_water_height", TOOL_CHANGE_WATER_HEIGHT | GENERAL_TOOL);
	/// change climate of tiles
	enum_slot(vm, "tool_set_climate", TOOL_SET_CLIMATE | GENERAL_TOOL);
	/// rotate a building
	enum_slot(vm, "tool_rotate_building", TOOL_ROTATE_BUILDING | GENERAL_TOOL);
// 	/// merge two stops
// 	enum_slot(vm, "tool_merge_stop", TOOL_MERGE_STOP | GENERAL_TOOL);
	/// scripted tool (one-click)
	enum_slot(vm, "tool_exec_script", TOOL_EXEC_SCRIPT | GENERAL_TOOL);
	/// scripted tool (two-click)
	enum_slot(vm, "tool_exec_two_click_script", TOOL_EXEC_TWO_CLICK_SCRIPT | GENERAL_TOOL);

	// simple tools
	/// increase industry density
	enum_slot(vm, "tool_increase_industry", TOOL_INCREASE_INDUSTRY | SIMPLE_TOOL);
	/// switch player
	enum_slot(vm, "tool_switch_player", TOOL_SWITCH_PLAYER | SIMPLE_TOOL);
	/// step year forward
	enum_slot(vm, "tool_step_year", TOOL_STEP_YEAR | SIMPLE_TOOL);
	/// fill area with trees
	enum_slot(vm, "tool_fill_trees", TOOL_FILL_TREES | SIMPLE_TOOL);
	/// set traffic level
	enum_slot(vm, "tool_set_traffic_level", TOOL_TRAFFIC_LEVEL | SIMPLE_TOOL);

	// tools to open certain windows
	/// open factory editor window
	enum_slot(vm, "dialog_edit_factory", DIALOG_EDIT_FACTORY | DIALOG_TOOL);
	/// open tourist attraction editor window
	enum_slot(vm, "dialog_edit_attraction", DIALOG_EDIT_ATTRACTION | DIALOG_TOOL);
	/// open house editor window
	enum_slot(vm, "dialog_edit_house", DIALOG_EDIT_HOUSE | DIALOG_TOOL);
	/// open tree editor window
	enum_slot(vm, "dialog_edit_tree", DIALOG_EDIT_TREE | DIALOG_TOOL);
	/// open map enlargement window
	enum_slot(vm, "dialog_enlarge_map", DIALOG_ENLARGE_MAP | DIALOG_TOOL);

	end_enum();

	/**
	 * Flags for scripted tools.
	 */
	begin_enum("tool_flags");
	enum_slot(vm, "shift_pressed", tool_t::WFL_SHIFT);
	enum_slot(vm, "ctrl_pressed",  tool_t::WFL_CTRL);
	end_enum();

	/**
	 * Constants for different way types.
	 */
	begin_enum("way_types");
	/// catch all value: used to forbid tools for all waytypes
	enum_slot(vm, "wt_all", invalid_wt);
	/// road
	enum_slot(vm, "wt_road", road_wt);
	/// rail
	enum_slot(vm, "wt_rail", track_wt);
	/// water
	enum_slot(vm, "wt_water", water_wt);
	/// monorail
	enum_slot(vm, "wt_monorail", monorail_wt);
	/// maglev
	enum_slot(vm, "wt_maglev", maglev_wt);
	/// trams
	enum_slot(vm, "wt_tram", tram_wt);
	/// narrow gauge
	enum_slot(vm, "wt_narrowgauge", narrowgauge_wt);
	/// aircrafts and airports
	enum_slot(vm, "wt_air", air_wt);
	/// powerlines
	enum_slot(vm, "wt_power", powerline_wt);
	/// invalid
	enum_slot(vm, "wt_invalid", invalid_wt);
	end_enum();

	/**
	 * Constants for different system types of ways.
	 * System type could take also other values than the ones defined here.
	 */
	begin_enum("way_system_types");
	/// flat ways
	enum_slot(vm, "st_flat", type_flat);
	/// elevated ways
	enum_slot(vm, "st_elevated", type_elevated);
	/// runway (for wt_air), equal to st_elevated
	enum_slot(vm, "st_runway", type_runway);
	/// tram tracks (here way type has to be wt_tram)
	enum_slot(vm, "st_tram", type_tram);
	end_enum();

	/**
	 * Transport types used to select a per-transport-type finance history
	 * series for player_x::get_vehicle_history.
	 */
	begin_enum("transport_types");
	/// the sum over every transport type
	enum_slot(vm, "tt_all", TT_ALL);
	/// road vehicles
	enum_slot(vm, "tt_road", TT_ROAD);
	/// railway
	enum_slot(vm, "tt_railway", TT_RAILWAY);
	/// ships
	enum_slot(vm, "tt_ship", TT_SHIP);
	/// monorail
	enum_slot(vm, "tt_monorail", TT_MONORAIL);
	/// maglev
	enum_slot(vm, "tt_maglev", TT_MAGLEV);
	/// trams
	enum_slot(vm, "tt_tram", TT_TRAM);
	/// narrow gauge
	enum_slot(vm, "tt_narrowgauge", TT_NARROWGAUGE);
	/// aircraft
	enum_slot(vm, "tt_air", TT_AIR);
	/// everything that cannot be differentiated, excluding powerlines
	enum_slot(vm, "tt_other", TT_OTHER);
	/// powerlines
	enum_slot(vm, "tt_powerline", TT_POWERLINE);
	end_enum();

	/**
	 * Halt financial history series for halt_x::get_stat, named after the
	 * HALT_ constants in simhalt.h.
	 */
	begin_enum("halt_stats");
	/// visitors boarding or alighting
	enum_slot(vm, "halt_visitors", HALT_VISITORS);
	/// commuters boarding or alighting
	enum_slot(vm, "halt_commuters", HALT_COMMUTERS);
	/// total cargo units waiting
	enum_slot(vm, "halt_waiting", HALT_WAITING);
	/// passengers that found a route and an uncrowded station
	enum_slot(vm, "halt_happy", HALT_HAPPY);
	/// passengers that could not start because the station was crowded
	enum_slot(vm, "halt_unhappy", HALT_UNHAPPY);
	/// passengers with no route
	enum_slot(vm, "halt_noroute", HALT_NOROUTE);
	/// convoys that arrived
	enum_slot(vm, "halt_convoys_arrived", HALT_CONVOIS_ARRIVED);
	/// passengers whose estimated journey time exceeded their tolerance
	enum_slot(vm, "halt_too_slow", HALT_TOO_SLOW);
	/// passengers who waited longer than their tolerance
	enum_slot(vm, "halt_too_waiting", HALT_TOO_WAITING);
	/// mail that reached its destination
	enum_slot(vm, "halt_mail_delivered", HALT_MAIL_DELIVERED);
	/// mail with no route
	enum_slot(vm, "halt_mail_noroute", HALT_MAIL_NOROUTE);
	/// mail handling volume
	enum_slot(vm, "halt_mail_handling_volume", HALT_MAIL_HANDLING_VOLUME);
	/// goods handling volume
	enum_slot(vm, "halt_goods_handling_volume", HALT_GOODS_HANDLING_VOLUME);
	end_enum();

	/**
	 * Whole-company finance history series for player_x::get_common_history,
	 * named after accounting_type_common.
	 */
	begin_enum("accounting_types_common");
	/// cash
	enum_slot(vm, "atc_cash", ATC_CASH);
	/// total cash and assets
	enum_slot(vm, "atc_net_wealth", ATC_NETWEALTH);
	/// number of stops
	enum_slot(vm, "atc_halts", ATC_HALTS);
	/// scenario completion percentage
	enum_slot(vm, "atc_scenario_completed", ATC_SCENARIO_COMPLETED);
	/// interest received and paid
	enum_slot(vm, "atc_interest", ATC_INTEREST);
	/// soft credit limit
	enum_slot(vm, "atc_soft_credit_limit", ATC_SOFT_CREDIT_LIMIT);
	/// hard credit limit
	enum_slot(vm, "atc_hard_credit_limit", ATC_HARD_CREDIT_LIMIT);
	/// corporation tax paid
	enum_slot(vm, "atc_tax", ATC_TAX);
	/// principal repaid on term instruments
	enum_slot(vm, "atc_loan_repayment", ATC_LOAN_REPAYMENT);
	/// pooled depreciation charge
	enum_slot(vm, "atc_depreciation", ATC_DEPRECIATION);
	/// total outstanding secured principal at the month end
	enum_slot(vm, "atc_secured_debt", ATC_SECURED_DEBT);
	/// pooled tax allowance for the period
	enum_slot(vm, "atc_tax_allowance", ATC_TAX_ALLOWANCE);
	/// ordinary dividend paid on outside capital
	enum_slot(vm, "atc_ordinary_dividend", ATC_ORDINARY_DIVIDEND);
	/// cash received from issuing outside capital
	enum_slot(vm, "atc_equity_issue", ATC_EQUITY_ISSUE);
	/// cash paid to buy back outside capital
	enum_slot(vm, "atc_equity_buyback", ATC_EQUITY_BUYBACK);
	end_enum();

	/**
	 * Per-transport-type finance history series for
	 * player_x::get_vehicle_history, named after accounting_type_vehicles.
	 */
	begin_enum("accounting_types_vehicles");
	/// revenue from passenger transport
	enum_slot(vm, "atv_revenue_passenger", ATV_REVENUE_PASSENGER);
	/// revenue from mail transport
	enum_slot(vm, "atv_revenue_mail", ATV_REVENUE_MAIL);
	/// revenue from goods transport
	enum_slot(vm, "atv_revenue_goods", ATV_REVENUE_GOOD);
	/// passenger, mail and goods revenue
	enum_slot(vm, "atv_revenue_transport", ATV_REVENUE_TRANSPORT);
	/// tolls received from other players
	enum_slot(vm, "atv_toll_received", ATV_TOLL_RECEIVED);
	/// revenue plus tolls received
	enum_slot(vm, "atv_revenue", ATV_REVENUE);
	/// distance-based running cost
	enum_slot(vm, "atv_running_cost", ATV_RUNNING_COST);
	/// monthly vehicle maintenance charge
	enum_slot(vm, "atv_vehicle_maintenance", ATV_VEHICLE_MAINTENANCE);
	/// monthly building and vehicle staff cost
	enum_slot(vm, "atv_staff_cost", ATV_STAFF_COST);
	/// vehicle fuel and electricity cost
	enum_slot(vm, "atv_fuel_cost", ATV_FUEL_COST);
	enum_slot(vm, "atv_fuel_duty", ATV_FUEL_DUTY);
	/// infrastructure maintenance
	enum_slot(vm, "atv_infrastructure_maintenance", ATV_INFRASTRUCTURE_MAINTENANCE);
	/// tolls paid to other players
	enum_slot(vm, "atv_toll_paid", ATV_TOLL_PAID);
	/// running cost, vehicle maintenance, fuel, staff, infrastructure maintenance and tolls paid
	enum_slot(vm, "atv_expenditure", ATV_EXPENDITURE);
	/// revenue less expenditure
	enum_slot(vm, "atv_operating_profit", ATV_OPERATING_PROFIT);
	/// payments for new vehicles
	enum_slot(vm, "atv_new_vehicle", ATV_NEW_VEHICLE);
	/// construction cost
	enum_slot(vm, "atv_construction_cost", ATV_CONSTRUCTION_COST);
	/// operating profit, capital expenditure and interest
	enum_slot(vm, "atv_profit", ATV_PROFIT);
	/// tolls paid plus tolls received
	enum_slot(vm, "atv_way_toll", ATV_WAY_TOLL);
	/// sale value of the vehicles owned
	enum_slot(vm, "atv_non_financial_assets", ATV_NON_FINANCIAL_ASSETS);
	/// operating profit as a percentage of revenue
	enum_slot(vm, "atv_profit_margin", ATV_PROFIT_MARGIN);
	/// passenger-distance
	enum_slot(vm, "atv_transported_passenger", ATV_TRANSPORTED_PASSENGER);
	/// transported mail
	enum_slot(vm, "atv_transported_mail", ATV_TRANSPORTED_MAIL);
	/// payload-distance in tonne km
	enum_slot(vm, "atv_transported_good", ATV_TRANSPORTED_GOOD);
	/// travel distance of convoys
	enum_slot(vm, "atv_convoy_distance", ATV_CONVOY_DISTANCE);
	/// travel distance of vehicles
	enum_slot(vm, "atv_vehicle_distance", ATV_VEHICLE_DISTANCE);
	/// number of convoys
	enum_slot(vm, "atv_convois", ATV_CONVOIS);
	/// number of vehicles
	enum_slot(vm, "atv_vehicles", ATV_VEHICLES);
	/// way length in units of ten per straight tile
	enum_slot(vm, "atv_way_length", ATV_WAY_LENGTH);
	end_enum();

	/**
	 * Signal aspects, as returned by sign_x::get_state.
	 */
	begin_enum("signal_aspects");
	enum_slot(vm, "danger", roadsign_t::danger);
	enum_slot(vm, "clear", roadsign_t::clear);
	enum_slot(vm, "caution", roadsign_t::caution);
	enum_slot(vm, "preliminary_caution", roadsign_t::preliminary_caution);
	enum_slot(vm, "advance_caution", roadsign_t::advance_caution);
	enum_slot(vm, "clear_no_choose", roadsign_t::clear_no_choose);
	enum_slot(vm, "caution_no_choose", roadsign_t::caution_no_choose);
	enum_slot(vm, "preliminary_caution_no_choose", roadsign_t::preliminary_caution_no_choose);
	enum_slot(vm, "advance_caution_no_choose", roadsign_t::advance_caution_no_choose);
	enum_slot(vm, "call_on", roadsign_t::call_on);
	end_enum();

	/**
	 * Signalling working methods. convoy_x::get_working_method returns -1 for a non-rail convoy.
	 */
	begin_enum("working_methods");
	enum_slot(vm, "drive_by_sight", drive_by_sight);
	enum_slot(vm, "time_interval", time_interval);
	enum_slot(vm, "absolute_block", absolute_block);
	enum_slot(vm, "token_block", token_block);
	enum_slot(vm, "track_circuit_block", track_circuit_block);
	enum_slot(vm, "cab_signalling", cab_signalling);
	enum_slot(vm, "moving_block", moving_block);
	enum_slot(vm, "one_train_staff", one_train_staff);
	enum_slot(vm, "time_interval_with_telegraph", time_interval_with_telegraph);
	end_enum();

	/**
	 * Reservation types, as returned by way_x::get_reservation_type.
	 */
	begin_enum("reservation_types");
	enum_slot(vm, "block", schiene_t::block);
	enum_slot(vm, "directional", schiene_t::directional);
	enum_slot(vm, "priority", schiene_t::priority);
	enum_slot(vm, "stale_block", schiene_t::stale_block);
	enum_slot(vm, "end", schiene_t::end);
	end_enum();

	// players
	begin_enum("");
	/// constant to forbid/allow tools for all players (except public player)
	enum_slot(vm, "player_all", PLAYER_UNOWNED);
	end_enum();

	/**
	 * Types of map objects.
	 */
	begin_enum("map_objects");
	/// tree
	enum_slot(vm, "mo_tree", obj_t::baum);
	/// pointer (bulldozers etc)
	enum_slot(vm, "mo_pointer", obj_t::zeiger);
	/// cloud and smoke
	enum_slot(vm, "mo_cloud", obj_t::wolke);
	/// building (houses, halts, factories ...)
	enum_slot(vm, "mo_building", obj_t::gebaeude);
	/// signalbox
	enum_slot(vm, "mo_signalbox", obj_t::signalbox);
	/// signal
	enum_slot(vm, "mo_signal", obj_t::signal);
	/// bridge
	enum_slot(vm, "mo_bridge", obj_t::bruecke);
	/// tunnel
	enum_slot(vm, "mo_tunnel", obj_t::tunnel);
	/// depot: rail
	enum_slot(vm, "mo_depot_rail", obj_t::bahndepot);
	/// depot: road
	enum_slot(vm, "mo_depot_road", obj_t::strassendepot);
	/// depot: ship
	enum_slot(vm, "mo_depot_water", obj_t::schiffdepot);
	/// powerline
	enum_slot(vm, "mo_powerline", obj_t::leitung);
	/// transformer at powerplant
	enum_slot(vm, "mo_transformer_s", obj_t::pumpe);
	/// transformer at factory
	enum_slot(vm, "mo_transformer_c", obj_t::senke);
	/// road-sign
	enum_slot(vm, "mo_roadsign", obj_t::roadsign);
	/// bridge pillar
	enum_slot(vm, "mo_pillar", obj_t::pillar);
	/// depot: airplanes
	enum_slot(vm, "mo_depot_air", obj_t::airdepot);
	/// depot: monorail
	enum_slot(vm, "mo_depot_monorail", obj_t::monoraildepot);
	/// depot: tram
	enum_slot(vm, "mo_depot_tram", obj_t::tramdepot);
	/// depot: maglev
	enum_slot(vm, "mo_depot_maglev", obj_t::maglevdepot);
	/// way object (overhead wires)
	enum_slot(vm, "mo_wayobj", obj_t::wayobj);
	/// way
	enum_slot(vm, "mo_way", obj_t::way);
	/// text label
	enum_slot(vm, "mo_label", obj_t::label);
	/// field
	enum_slot(vm, "mo_field", obj_t::field);
	/// crossing
	enum_slot(vm, "mo_crossing", obj_t::crossing);
	/// decorative objects (rocks, lakes ...)
	enum_slot(vm, "mo_groundobj", obj_t::groundobj);
	/// depot: narrowgauge
	enum_slot(vm, "mo_depot_narrowgauge", obj_t::narrowgaugedepot);
	/// pedestrian
	enum_slot(vm, "mo_pedestrian", obj_t::pedestrian);
	/// city car - not player owned
	enum_slot(vm, "mo_city_car", obj_t::road_user);
	/// road vehicle
	enum_slot(vm, "mo_car", obj_t::road_vehicle);
	/// rail vehicle
	enum_slot(vm, "mo_train", obj_t::rail_vehicle);
	/// monorail vehicle
	enum_slot(vm, "mo_monorail", obj_t::monorail_vehicle);
	/// maglev vehicle
	enum_slot(vm, "mo_maglev", obj_t::maglev_vehicle);
	/// narrowgauge vehicle
	enum_slot(vm, "mo_narrowgauge", obj_t::narrowgauge_vehicle);
	/// ship
	enum_slot(vm, "mo_ship", obj_t::water_vehicle);
	/// airplane
	enum_slot(vm, "mo_airplane", obj_t::air_vehicle);
	/// moving object (sheep ...)
	enum_slot(vm, "mo_moving_object", obj_t::movingobj);

	end_enum();

	/**
	 * Internal units.
	 */
	begin_enum("units");
	/// The length of one side of a tile in car units. @see vehicle_desc_x::get_length
	enum_slot(vm, "CARUNITS_PER_TILE", (uint32)CARUNITS_PER_TILE);

	end_enum();

	/**
	 * Climate zones. Their naming may differ from the graphical representation and
	 * translation in some paksets.
	 */
	begin_enum("climates");
	enum_slot(vm, "cl_water", water_climate);
	enum_slot(vm, "cl_desert", desert_climate);
	enum_slot(vm, "cl_tropic", tropic_climate);
	enum_slot(vm, "cl_mediterran", mediterran_climate);
	enum_slot(vm, "cl_temperate", temperate_climate);
	enum_slot(vm, "cl_tundra", tundra_climate);
	enum_slot(vm, "cl_rocky", rocky_climate);
	enum_slot(vm, "cl_arctic", arctic_climate);
	end_enum();

	/**
	 * Convoy states, as returned by convoy_x::get_state.
	 */
	begin_enum("convoy_states");
	enum_slot(vm, "convoy_state_initial",             convoi_t::INITIAL);
	enum_slot(vm, "convoy_state_edit_schedule",       convoi_t::EDIT_SCHEDULE);
	enum_slot(vm, "convoy_state_routing_1",           convoi_t::ROUTING_1);
	enum_slot(vm, "convoy_state_routing_2",           convoi_t::ROUTING_2);
	enum_slot(vm, "convoy_state_dummy5",              convoi_t::DUMMY5);
	enum_slot(vm, "convoy_state_no_route",            convoi_t::NO_ROUTE);
	enum_slot(vm, "convoy_state_driving",             convoi_t::DRIVING);
	enum_slot(vm, "convoy_state_loading",             convoi_t::LOADING);
	enum_slot(vm, "convoy_state_waiting_for_clearance", convoi_t::WAITING_FOR_CLEARANCE);
	enum_slot(vm, "convoy_state_waiting_for_clearance_one_month", convoi_t::WAITING_FOR_CLEARANCE_ONE_MONTH);
	enum_slot(vm, "convoy_state_can_start",           convoi_t::CAN_START);
	enum_slot(vm, "convoy_state_can_start_one_month", convoi_t::CAN_START_ONE_MONTH);
	enum_slot(vm, "convoy_state_self_destruct",       convoi_t::SELF_DESTRUCT);
	enum_slot(vm, "convoy_state_waiting_for_clearance_two_months", convoi_t::WAITING_FOR_CLEARANCE_TWO_MONTHS);
	enum_slot(vm, "convoy_state_can_start_two_months", convoi_t::CAN_START_TWO_MONTHS);
	enum_slot(vm, "convoy_state_leaving_depot",       convoi_t::LEAVING_DEPOT);
	enum_slot(vm, "convoy_state_entering_depot",      convoi_t::ENTERING_DEPOT);
	enum_slot(vm, "convoy_state_reversing",           convoi_t::REVERSING);
	enum_slot(vm, "convoy_state_out_of_range",        convoi_t::OUT_OF_RANGE);
	enum_slot(vm, "convoy_state_emergency_stop",      convoi_t::EMERGENCY_STOP);
	enum_slot(vm, "convoy_state_route_just_found",    convoi_t::ROUTE_JUST_FOUND);
	enum_slot(vm, "convoy_state_no_route_too_complex", convoi_t::NO_ROUTE_TOO_COMPLEX);
	enum_slot(vm, "convoy_state_waiting_for_loading_three_months", convoi_t::WAITING_FOR_LOADING_THREE_MONTHS);
	enum_slot(vm, "convoy_state_waiting_for_loading_four_months", convoi_t::WAITING_FOR_LOADING_FOUR_MONTHS);
	enum_slot(vm, "convoy_state_replenishing",        convoi_t::REPLENISHING);
	enum_slot(vm, "convoy_state_maintenance",         convoi_t::MAINTENANCE);
	enum_slot(vm, "convoy_state_overhaul",            convoi_t::OVERHAUL);
	enum_slot(vm, "convoy_state_awaiting_trigger",    convoi_t::AWAITING_TRIGGER);
	enum_slot(vm, "convoy_state_layover",             convoi_t::LAYOVER);
	enum_slot(vm, "convoy_state_shunting",            convoi_t::SHUNTING);
	enum_slot(vm, "convoy_state_awaiting_recombination", convoi_t::AWAITING_RECOMBINATION);
	end_enum();

}
