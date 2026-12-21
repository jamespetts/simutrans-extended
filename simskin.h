/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef SIMSKIN_H
#define SIMSKIN_H


#include "simcolor.h"
#include "simtypes.h"

#define SYMBOL_OVERCROWDING (skinverwaltung_t::pax_evaluation_icons ? skinverwaltung_t::pax_evaluation_icons->get_image_id(1) : IMG_EMPTY)


// For test purposes themes can be disabled or an alternative theme.tab file can be used.
//  -1 = No theme, use internal fallback
//   0 = Normal use, read theme.tab
// n>0 = Use alternative file named theme_n.tab

template<class T> class slist_tpl;
class skin_desc_t;
class vehicle_desc_t;

/**
 * Returns the fuel symbol for a vehicle's traction type. Electric traction uses
 * the existing Electricity bolt; sailing traction has no fuel symbol.
 */
const skin_desc_t *get_vehicle_fuel_symbol(const vehicle_desc_t *veh);

// The same mapping for a raw vehicle_desc_t::engine_t value.
const skin_desc_t *get_engine_fuel_symbol(uint8 engine_type);

// Returns the glyph that a pakset or theme defines for a coupling constraint
// category or a way constraint, or NULL when none is defined. The pakset
// names the image through the coupling_constraint_<n>_glyph or
// way_constraint_<prohibitive|permissive>_<waytype>_<bit>_glyph translation
// key; the value is the name of a menu skin image.
const skin_desc_t *get_coupling_constraint_symbol(uint8 category);
const skin_desc_t *get_way_constraint_symbol(waytype_t waytype, bool prohibitive, uint8 bit);


class skinverwaltung_t {
public:
	enum skintyp_t {
		nothing,
		menu,
		cursor,
		symbol,
		misc
	};

	/// @name icons used in the toolbars
	/// @{

	/// icon images for advanced tools (everything that involves clicking on the map)
	static const skin_desc_t *tool_icons_general;
	/// icon images for simple tools (eg pause, fast forward)
	static const skin_desc_t *tool_icons_simple;
	/// icon images for GUI tools (which open windows)
	static const skin_desc_t *tool_icons_dialoge;
	/// icon images for toolbars
	static const skin_desc_t *tool_icons_toolbars;
	/// icon to skin toolbar background
	static const skin_desc_t *toolbar_background;
	/// @}

	/**
	 * Different GUI elements
	 */
	static const skin_desc_t* button;
	static const skin_desc_t* round_button;
	static const skin_desc_t* check_button;
	static const skin_desc_t* posbutton;
	static const skin_desc_t* back;
	static const skin_desc_t* scrollbar;
	static const skin_desc_t* divider;
	static const skin_desc_t* editfield;
	static const skin_desc_t* listbox;
	static const skin_desc_t* gadget;

	/// @name pictures used in the GUI
	/// @{

	/// image shown in welcome screen @see banner.cc
	static const skin_desc_t *logosymbol;
	/// image shown when loading pakset
	static const skin_desc_t *biglogosymbol;
	/// image shown with 'happy new year' message
	static const skin_desc_t *neujahrsymbol;
	/// image shown when creating new world
	static const skin_desc_t *neueweltsymbol;
	/// image shown in language selection
	static const skin_desc_t *flaggensymbol;
	/// image shown in message boxes @see gui/messagebox.h
	static const skin_desc_t *meldungsymbol;
	/// image shown in message options window
	static const skin_desc_t *message_options;
	/// image shown in color selection window
	static const skin_desc_t *color_options;
	// isometric compass for main map (evt. minimap)
	static const skin_desc_t *compass_iso;
	// normal staight compass for minimap
	static const skin_desc_t *compass_map;
	/// @}

	/// @name icons used for the tabs in the line management window
	/// @{
	static const skin_desc_t *zughaltsymbol;
	static const skin_desc_t *autohaltsymbol;
	static const skin_desc_t *schiffshaltsymbol;
	static const skin_desc_t *airhaltsymbol;
	static const skin_desc_t *monorailhaltsymbol;
	static const skin_desc_t *maglevhaltsymbol;
	static const skin_desc_t *narrowgaugehaltsymbol;
	static const skin_desc_t *bushaltsymbol;
	static const skin_desc_t *tramhaltsymbol;
	///@}

	/// @name icons shown in status bar at the bottom of the screen
	/// @{
	static const skin_desc_t *networksymbol;
	static const skin_desc_t *timelinesymbol;
	static const skin_desc_t *fastforwardsymbol;
	static const skin_desc_t *pausesymbol;
	static const skin_desc_t *seasons_icons;
	/// @}

	/// @name icons used to show which halt serves passengers / mail / freight
	/// @{
	static const skin_desc_t *passengers;
	static const skin_desc_t *mail;
	static const skin_desc_t *goods;
	static const skin_desc_t *goods_categories;
	/// @}

	/// @name icons used to passenger/mail evaluations
	/// @{
	static const skin_desc_t *pax_evaluation_icons;
	static const skin_desc_t *mail_evaluation_icons;
	/// @}

	static const skin_desc_t *staff_cost;
	/// small symbols used in the depot vehicle specification
	static const skin_desc_t *vehicle_price;
	static const skin_desc_t *vehicle_maintenance;
	static const skin_desc_t *vehicle_staff;
	static const skin_desc_t *vehicle_fuel;
	static const skin_desc_t *vehicle_fuel_steam;
	static const skin_desc_t *vehicle_fuel_diesel;
	static const skin_desc_t *vehicle_fuel_petrol;
	static const skin_desc_t *vehicle_fuel_turbine;
	static const skin_desc_t *vehicle_fuel_bio;
	static const skin_desc_t *vehicle_fuel_hydrogen;
	static const skin_desc_t *vehicle_fuel_battery;
	static const skin_desc_t *vehicle_fuel_fuel_cell;
	static const skin_desc_t *vehicle_fuel_electric;
	static const skin_desc_t *vehicle_availability;
	static const skin_desc_t *vehicle_overhaul;
	static const skin_desc_t *vehicle_range;
	static const skin_desc_t *vehicle_replenishment;

	/// images used to alert in line with message text
	static const skin_desc_t *alerts;

	/// images shown in display of lines in mini-map
	static const skin_desc_t *station_type;

	/// image to indicate power supply of factories
	static const skin_desc_t *electricity;
	/// image to indicate that an attraction is inside a town (attraction list window)
	static const skin_desc_t *intown;
	/// image to indicate that the vehicle has upgrade target
	static const skin_desc_t *upgradable;
	/// image to indicate that the line missing scheduled slot
	static const skin_desc_t *missing_scheduled_slot;
	/// image shown in display of travel time to the destination / lead time
	static const skin_desc_t *travel_time;
	/// image for comfort value
	static const skin_desc_t *comfort;

	/// images for the factory information
	static const skin_desc_t *input_output;
	static const skin_desc_t *in_transit;
	static const skin_desc_t *ind_sector_symbol;

	/// arrows representing the reverse order of the schedule
	static const skin_desc_t *reverse_arrows;

	/// image shown in display of waiting time at the station
	static const skin_desc_t *waiting_time;
	static const skin_desc_t *service_frequency;
	/// image to indicate that the movement method is walking
	static const skin_desc_t *on_foot;
	/// image shown in schedule dialog
	static const skin_desc_t *layover;
	static const skin_desc_t *refuel;
	static const skin_desc_t *ignore_choose;

	/// image to clarify the function of buttons
	static const skin_desc_t *open_window;
	static const skin_desc_t *search;

	/// @name symbols used at the start of tooltip lines
	/// @{
	static const skin_desc_t *tooltip_cost;
	static const skin_desc_t *tooltip_forge;
	static const skin_desc_t *tooltip_maintenance;
	static const skin_desc_t *tooltip_speed;
	static const skin_desc_t *tooltip_weight;
	static const skin_desc_t *tooltip_durability;
	static const skin_desc_t *tooltip_land;
	static const skin_desc_t *tooltip_trees;
	static const skin_desc_t *tooltip_structures;
	static const skin_desc_t *tooltip_restriction;
	static const skin_desc_t *tooltip_distance;
	static const skin_desc_t *tooltip_total;
	static const skin_desc_t *tooltip_way_road;
	static const skin_desc_t *tooltip_way_track;
	static const skin_desc_t *tooltip_way_narrowgauge;
	static const skin_desc_t *tooltip_way_tram;
	static const skin_desc_t *tooltip_way_monorail;
	static const skin_desc_t *tooltip_way_maglev;
	static const skin_desc_t *tooltip_way_water;
	static const skin_desc_t *tooltip_way_air;
	static const skin_desc_t *tooltip_way_powerline;
	static const skin_desc_t *tooltip_length;
	static const skin_desc_t *tooltip_height;
	static const skin_desc_t *tooltip_subsea_allowed;
	static const skin_desc_t *tooltip_subsea_prohibited;
	static const skin_desc_t *tooltip_depot;
	static const skin_desc_t *tooltip_hq;
	static const skin_desc_t *tooltip_replenish;
	static const skin_desc_t *tooltip_replenish_steam;
	static const skin_desc_t *tooltip_replenish_diesel;
	static const skin_desc_t *tooltip_replenish_electric;
	static const skin_desc_t *tooltip_replenish_bio;
	static const skin_desc_t *tooltip_replenish_sail;
	static const skin_desc_t *tooltip_replenish_fuel_cell;
	static const skin_desc_t *tooltip_replenish_hydrogen;
	static const skin_desc_t *tooltip_replenish_battery;
	static const skin_desc_t *tooltip_replenish_petrol;
	static const skin_desc_t *tooltip_replenish_turbine;
	/// @}


	/// @name cursors
	/// @{

	/// cursors for tools
	static const skin_desc_t *cursor_general;
	/// for allegro: emulate mouse cursor
	static const skin_desc_t *mouse_cursor;
	/// symbol to mark tiles by AI players and text labels
	static const skin_desc_t *belegtzeiger;
	/// icon to mark start tiles for construction (ie the bulldozer image)
	static const skin_desc_t *bauigelsymbol;
	/// @}

	/// shown in hidden-buildings mode instead of buildings images
	static const skin_desc_t *construction_site;
	/// texture to be shown beneath city roads to indicate pavements
	static const skin_desc_t *fussweg;
	/// transformer image: supply
	static const skin_desc_t *pumpe;
	/// transformer image: consumer
	static const skin_desc_t *senke;
	/// texture to be shown beneath ways in tunnel
	static const skin_desc_t *tunnel_texture;

	static bool register_desc(skintyp_t type, const skin_desc_t *desc);
	static bool successfully_loaded(skintyp_t type);

	/**
	 * retrieves objects with type=menu and given name
	 * @param str pointer to beginning of name string (not null-terminated)
	 * @param len length of string
	 * @return pointer to skin object or NULL if nothing found
	 */
	static const skin_desc_t *get_extra( const char *str, int len );

	/**
	 * Retrieves a menu skin image by its exact name. The lookup covers the
	 * named menu symbols in simskin.cc and any extra Obj=menu images that a
	 * theme or pakset loaded. Returns NULL when no image has that name.
	 */
	static const skin_desc_t *get_named_skin( const char *name );

	static const skin_desc_t *get_waytype_skin(const waytype_t wt);

private:
	/// holds objects from paks with type 'menu'
	static slist_tpl<const skin_desc_t *>extra_obj;
};

#endif
