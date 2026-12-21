/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "descriptor/skin_desc.h"
#include "descriptor/spezial_obj_tpl.h"
#include "descriptor/vehicle_desc.h"
#include "simskin.h"
#include "simworld.h"

#include "dataobj/translator.h"
#include "tpl/slist_tpl.h"
/*
 * Alle Skin-Bestandteile, die wir brauchen
 */

// menus
const skin_desc_t* skinverwaltung_t::tool_icons_general  = NULL;
const skin_desc_t* skinverwaltung_t::tool_icons_simple   = NULL;
const skin_desc_t* skinverwaltung_t::tool_icons_dialoge  = NULL;
const skin_desc_t* skinverwaltung_t::tool_icons_toolbars = NULL;
const skin_desc_t* skinverwaltung_t::toolbar_background = NULL;

/* Window skin images are menus too! */
const skin_desc_t* skinverwaltung_t::button = NULL;
const skin_desc_t* skinverwaltung_t::round_button = NULL;
const skin_desc_t* skinverwaltung_t::check_button = NULL;
const skin_desc_t* skinverwaltung_t::posbutton = NULL;
const skin_desc_t* skinverwaltung_t::back = NULL;
const skin_desc_t* skinverwaltung_t::scrollbar = NULL;
const skin_desc_t* skinverwaltung_t::divider = NULL;
const skin_desc_t* skinverwaltung_t::editfield = NULL;
const skin_desc_t* skinverwaltung_t::listbox = NULL;
const skin_desc_t* skinverwaltung_t::gadget= NULL;

// symbol images
const skin_desc_t* skinverwaltung_t::biglogosymbol      = NULL;
const skin_desc_t* skinverwaltung_t::logosymbol         = NULL;
const skin_desc_t* skinverwaltung_t::neujahrsymbol      = NULL;
const skin_desc_t* skinverwaltung_t::neueweltsymbol     = NULL;
const skin_desc_t* skinverwaltung_t::flaggensymbol      = NULL;
const skin_desc_t* skinverwaltung_t::meldungsymbol      = NULL;
const skin_desc_t* skinverwaltung_t::zughaltsymbol      = NULL;
const skin_desc_t* skinverwaltung_t::autohaltsymbol     = NULL;
const skin_desc_t* skinverwaltung_t::schiffshaltsymbol  = NULL;
const skin_desc_t* skinverwaltung_t::airhaltsymbol      = NULL;
const skin_desc_t* skinverwaltung_t::monorailhaltsymbol = NULL;
const skin_desc_t* skinverwaltung_t::maglevhaltsymbol   = NULL;
const skin_desc_t* skinverwaltung_t::narrowgaugehaltsymbol = NULL;
const skin_desc_t* skinverwaltung_t::bushaltsymbol      = NULL;
const skin_desc_t* skinverwaltung_t::tramhaltsymbol     = NULL;
const skin_desc_t* skinverwaltung_t::networksymbol      = NULL;
const skin_desc_t* skinverwaltung_t::timelinesymbol     = NULL;
const skin_desc_t* skinverwaltung_t::fastforwardsymbol  = NULL;
const skin_desc_t* skinverwaltung_t::pausesymbol        = NULL;

const skin_desc_t* skinverwaltung_t::electricity        = NULL;
const skin_desc_t* skinverwaltung_t::intown             = NULL;
const skin_desc_t* skinverwaltung_t::upgradable         = NULL;
const skin_desc_t* skinverwaltung_t::missing_scheduled_slot = NULL;
const skin_desc_t* skinverwaltung_t::passengers         = NULL;
const skin_desc_t* skinverwaltung_t::mail               = NULL;
const skin_desc_t* skinverwaltung_t::goods              = NULL;
const skin_desc_t* skinverwaltung_t::goods_categories   = NULL;
const skin_desc_t* skinverwaltung_t::station_type       = NULL;
const skin_desc_t* skinverwaltung_t::seasons_icons      = NULL;
const skin_desc_t* skinverwaltung_t::message_options    = NULL;
const skin_desc_t* skinverwaltung_t::color_options      = NULL;

const skin_desc_t* skinverwaltung_t::compass_iso        = NULL;
const skin_desc_t* skinverwaltung_t::compass_map        = NULL; // compass for minimap

const skin_desc_t* skinverwaltung_t::pax_evaluation_icons = NULL;
const skin_desc_t* skinverwaltung_t::mail_evaluation_icons = NULL;

const skin_desc_t* skinverwaltung_t::alerts             = NULL;
const skin_desc_t* skinverwaltung_t::input_output       = NULL; // industry input/output
const skin_desc_t* skinverwaltung_t::travel_time        = NULL; // travel time / lead time
const skin_desc_t* skinverwaltung_t::in_transit         = NULL; // goods in transit
const skin_desc_t* skinverwaltung_t::ind_sector_symbol  = NULL;
const skin_desc_t* skinverwaltung_t::reverse_arrows     = NULL;
const skin_desc_t* skinverwaltung_t::waiting_time       = NULL; // waiting time at the station
const skin_desc_t* skinverwaltung_t::service_frequency  = NULL; // line service frequency
const skin_desc_t* skinverwaltung_t::on_foot            = NULL;
const skin_desc_t* skinverwaltung_t::comfort            = NULL;

const skin_desc_t* skinverwaltung_t::search             = NULL;
const skin_desc_t* skinverwaltung_t::open_window        = NULL;
const skin_desc_t* skinverwaltung_t::layover            = NULL;
const skin_desc_t* skinverwaltung_t::refuel             = NULL;
const skin_desc_t* skinverwaltung_t::ignore_choose      = NULL;
const skin_desc_t* skinverwaltung_t::staff_cost         = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_price      = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_maintenance = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_staff      = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_fuel       = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_fuel_steam = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_fuel_diesel = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_fuel_petrol = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_fuel_turbine = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_fuel_bio  = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_fuel_hydrogen = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_fuel_battery = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_fuel_fuel_cell = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_fuel_electric = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_availability = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_overhaul   = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_range      = NULL;
const skin_desc_t* skinverwaltung_t::vehicle_replenishment = NULL;

const skin_desc_t* skinverwaltung_t::tooltip_cost       = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_forge      = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_maintenance = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_speed      = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_weight     = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_durability = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_land       = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_trees      = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_structures = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_restriction = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_distance   = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_total      = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_way_road   = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_way_track  = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_way_narrowgauge = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_way_tram   = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_way_monorail = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_way_maglev = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_way_water  = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_way_air    = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_way_powerline = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_length     = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_height     = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_subsea_allowed = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_subsea_prohibited = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_depot     = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_hq        = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish_steam = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish_diesel = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish_electric = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish_bio = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish_sail = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish_fuel_cell = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish_hydrogen = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish_battery = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish_petrol = NULL;
const skin_desc_t* skinverwaltung_t::tooltip_replenish_turbine = NULL;

// cursors
const skin_desc_t* skinverwaltung_t::cursor_general     = NULL; // new cursors
const skin_desc_t* skinverwaltung_t::bauigelsymbol      = NULL;
const skin_desc_t* skinverwaltung_t::belegtzeiger       = NULL;
const skin_desc_t* skinverwaltung_t::mouse_cursor       = NULL;

// misc images
const skin_desc_t* skinverwaltung_t::construction_site  = NULL;
const skin_desc_t* skinverwaltung_t::fussweg            = NULL;
const skin_desc_t* skinverwaltung_t::pumpe              = NULL;
const skin_desc_t* skinverwaltung_t::senke              = NULL;
const skin_desc_t* skinverwaltung_t::tunnel_texture     = NULL;

slist_tpl<const skin_desc_t *>skinverwaltung_t::extra_obj;


const skin_desc_t *get_engine_fuel_symbol(uint8 engine_type)
{
	switch ((vehicle_desc_t::engine_t)engine_type) {
		case vehicle_desc_t::steam:   return skinverwaltung_t::vehicle_fuel_steam;
		case vehicle_desc_t::diesel:  return skinverwaltung_t::vehicle_fuel_diesel;
		case vehicle_desc_t::petrol:  return skinverwaltung_t::vehicle_fuel_petrol;
		case vehicle_desc_t::turbine: return skinverwaltung_t::vehicle_fuel_turbine;
		case vehicle_desc_t::bio:     return skinverwaltung_t::vehicle_fuel_bio;
		case vehicle_desc_t::fuel_cell: return skinverwaltung_t::vehicle_fuel_fuel_cell;
		case vehicle_desc_t::hydrogene: return skinverwaltung_t::vehicle_fuel_hydrogen;
		case vehicle_desc_t::electric: return skinverwaltung_t::vehicle_fuel_electric;
		case vehicle_desc_t::battery: return skinverwaltung_t::vehicle_fuel_battery;
		case vehicle_desc_t::sail:    return NULL;
		default:                      return skinverwaltung_t::vehicle_fuel;
	}
}


const skin_desc_t *get_vehicle_fuel_symbol(const vehicle_desc_t *veh)
{
	if (veh == NULL || veh->get_power() == 0) {
		return NULL;
	}
	return get_engine_fuel_symbol((uint8)veh->get_engine_type());
}


static special_obj_tpl<skin_desc_t> const misc_objekte[] = {
	{ &skinverwaltung_t::senke,             "PowerDest"    },
	{ &skinverwaltung_t::pumpe,             "PowerSource"  },
	{ &skinverwaltung_t::construction_site, "Construction" },
	{ &skinverwaltung_t::fussweg,           "Sidewalk"     },
	{ &skinverwaltung_t::tunnel_texture,    "TunnelTexture"},
	{ NULL, NULL }
};

static special_obj_tpl<skin_desc_t> const menu_objekte[] = {
	// new menu system
	{ &skinverwaltung_t::button,            "Button"   },
	{ &skinverwaltung_t::round_button,      "Roundbutton"  },
	{ &skinverwaltung_t::check_button,      "Checkbutton"  },
	{ &skinverwaltung_t::posbutton,         "Posbutton"    },
	{ &skinverwaltung_t::scrollbar,         "Scrollbar"    },
	{ &skinverwaltung_t::divider,           "Divider"      },
	{ &skinverwaltung_t::editfield,         "Editfield"    },
	{ &skinverwaltung_t::listbox,           "Listbox"      },
	{ &skinverwaltung_t::back,              "Back"         },
	{ &skinverwaltung_t::gadget,            "Gadget"       },
	{ &skinverwaltung_t::tool_icons_general, "GeneralTools" },
	{ &skinverwaltung_t::tool_icons_simple,  "SimpleTools"  },
	{ &skinverwaltung_t::tool_icons_dialoge, "DialogeTools" },
	{ &skinverwaltung_t::tool_icons_toolbars,"BarTools"     },

	{ &skinverwaltung_t::alerts,             "Alerts"         },
	{ &skinverwaltung_t::waiting_time,       "WaitingTime"    },
	{ &skinverwaltung_t::travel_time,        "TravelTime"     },
	{ &skinverwaltung_t::service_frequency,  "ServiceFrequency" },
	{ &skinverwaltung_t::missing_scheduled_slot, "MissingScheduledSlot" },
	{ &skinverwaltung_t::on_foot,            "OnFoot"         },
	{ &skinverwaltung_t::comfort,            "Comfort"        },
	{ &skinverwaltung_t::upgradable,         "Upgradable"     },
	{ &skinverwaltung_t::input_output,       "InputOutput"    },
	{ &skinverwaltung_t::in_transit,         "InTransit"      },
	{ &skinverwaltung_t::reverse_arrows,     "ReverseArrows"  },
	{ &skinverwaltung_t::search,             "Search"         },
	{ &skinverwaltung_t::open_window,        "OpenWindow"     },
	{ &skinverwaltung_t::staff_cost,         "StaffCost"      },

	{ &skinverwaltung_t::vehicle_price,      "VehiclePrice"   },
	{ &skinverwaltung_t::vehicle_maintenance,"VehicleMaintenance" },
	{ &skinverwaltung_t::vehicle_staff,      "VehicleStaff"   },
	{ &skinverwaltung_t::vehicle_fuel,       "VehicleFuel"    },
	{ &skinverwaltung_t::vehicle_fuel_steam, "VehicleFuelSteam" },
	{ &skinverwaltung_t::vehicle_fuel_diesel,"VehicleFuelDiesel" },
	{ &skinverwaltung_t::vehicle_fuel_petrol,"VehicleFuelPetrol" },
	{ &skinverwaltung_t::vehicle_fuel_turbine,"VehicleFuelTurbine" },
	{ &skinverwaltung_t::vehicle_fuel_bio,   "VehicleFuelBio" },
	{ &skinverwaltung_t::vehicle_fuel_hydrogen, "VehicleFuelHydrogen" },
	{ &skinverwaltung_t::vehicle_fuel_battery, "VehicleFuelBattery" },
	{ &skinverwaltung_t::vehicle_fuel_fuel_cell, "VehicleFuelFuelCell" },
	{ &skinverwaltung_t::vehicle_fuel_electric, "VehicleElectric" },
	{ &skinverwaltung_t::vehicle_availability, "VehicleAvailability" },
	{ &skinverwaltung_t::vehicle_overhaul,   "VehicleOverhaul" },
	{ &skinverwaltung_t::vehicle_range,      "VehicleRange"   },
	{ &skinverwaltung_t::vehicle_replenishment, "VehicleReplenishment" },

	{ &skinverwaltung_t::tooltip_cost,       "TooltipCost"      },
	{ &skinverwaltung_t::tooltip_forge,      "TooltipForge"     },
	{ &skinverwaltung_t::tooltip_maintenance,"TooltipMaintenance" },
	{ &skinverwaltung_t::tooltip_speed,      "TooltipSpeed"     },
	{ &skinverwaltung_t::tooltip_weight,     "TooltipWeight"    },
	{ &skinverwaltung_t::tooltip_durability, "TooltipDurability" },
	{ &skinverwaltung_t::tooltip_land,       "TooltipLand"      },
	{ &skinverwaltung_t::tooltip_trees,      "TooltipTrees"     },
	{ &skinverwaltung_t::tooltip_structures, "TooltipStructures" },
	{ &skinverwaltung_t::tooltip_restriction, "TooltipRestriction" },
	{ &skinverwaltung_t::tooltip_distance,   "TooltipDistance"  },
	{ &skinverwaltung_t::tooltip_total,      "TooltipTotal"     },
	{ &skinverwaltung_t::tooltip_way_road,   "TooltipWayRoad"   },
	{ &skinverwaltung_t::tooltip_way_track,  "TooltipWayTrack"  },
	{ &skinverwaltung_t::tooltip_way_narrowgauge, "TooltipWayNarrowgauge" },
	{ &skinverwaltung_t::tooltip_way_tram,   "TooltipWayTram"   },
	{ &skinverwaltung_t::tooltip_way_monorail, "TooltipWayMonorail" },
	{ &skinverwaltung_t::tooltip_way_maglev, "TooltipWayMaglev" },
	{ &skinverwaltung_t::tooltip_way_water,  "TooltipWayWater"  },
	{ &skinverwaltung_t::tooltip_way_air,    "TooltipWayAir"    },
	{ &skinverwaltung_t::tooltip_way_powerline, "TooltipWayPowerline" },
	{ &skinverwaltung_t::tooltip_length,     "TooltipLength"    },
	{ &skinverwaltung_t::tooltip_height,     "TooltipHeight"    },
	{ &skinverwaltung_t::tooltip_subsea_allowed,    "TooltipSubseaAllowed"    },
	{ &skinverwaltung_t::tooltip_subsea_prohibited, "TooltipSubseaProhibited" },
	{ &skinverwaltung_t::tooltip_depot,             "TooltipDepot"            },
	{ &skinverwaltung_t::tooltip_hq,                "TooltipHQ"               },
	{ &skinverwaltung_t::tooltip_replenish,         "TooltipReplenish"        },
	{ &skinverwaltung_t::tooltip_replenish_steam,   "TooltipReplenishSteam"   },
	{ &skinverwaltung_t::tooltip_replenish_diesel,  "TooltipReplenishDiesel"  },
	{ &skinverwaltung_t::tooltip_replenish_electric,"TooltipReplenishElectric"},
	{ &skinverwaltung_t::tooltip_replenish_bio,     "TooltipReplenishBio"     },
	{ &skinverwaltung_t::tooltip_replenish_sail,    "TooltipReplenishSail"    },
	{ &skinverwaltung_t::tooltip_replenish_fuel_cell,"TooltipReplenishFuelCell"},
	{ &skinverwaltung_t::tooltip_replenish_hydrogen,"TooltipReplenishHydrogen"},
	{ &skinverwaltung_t::tooltip_replenish_battery, "TooltipReplenishBattery" },
	{ &skinverwaltung_t::tooltip_replenish_petrol,  "TooltipReplenishPetrol"  },
	{ &skinverwaltung_t::tooltip_replenish_turbine, "TooltipReplenishTurbine" },

	{ &skinverwaltung_t::layover,            "Layover"        },
	{ &skinverwaltung_t::refuel,             "Refuel"         },
	{ &skinverwaltung_t::ignore_choose,      "IgnoreChoose"   },
	{ NULL, NULL }
};

static special_obj_tpl<skin_desc_t> const symbol_objekte[] = {
	{ &skinverwaltung_t::seasons_icons,      "Seasons"        },
	{ &skinverwaltung_t::message_options,    "MessageOptions" },
	{ &skinverwaltung_t::color_options,      "ColorOptions"   },
	{ &skinverwaltung_t::logosymbol,         "Logo"           },
	{ &skinverwaltung_t::neujahrsymbol,      "NewYear"        },
	{ &skinverwaltung_t::neueweltsymbol,     "NewWorld"       },
	{ &skinverwaltung_t::flaggensymbol,      "Flags"          },
	{ &skinverwaltung_t::meldungsymbol,      "Message"        },
	{ &skinverwaltung_t::electricity,        "Electricity"    },
	{ &skinverwaltung_t::intown,             "InTown"         },
	{ &skinverwaltung_t::passengers,         "Passagiere"     },
	{ &skinverwaltung_t::mail,               "Post"           },
	{ &skinverwaltung_t::goods,              "Waren"          },
	{ NULL, NULL }
};

// simutrans will work without those
static special_obj_tpl<skin_desc_t> const fakultative_objekte[] = {
	{ &skinverwaltung_t::biglogosymbol,      "BigLogo"        },
	{ &skinverwaltung_t::mouse_cursor,       "Mouse"          },
	{ &skinverwaltung_t::zughaltsymbol,      "TrainStop"      },
	{ &skinverwaltung_t::autohaltsymbol,     "CarStop"        },
	{ &skinverwaltung_t::schiffshaltsymbol,  "ShipStop"       },
	{ &skinverwaltung_t::bushaltsymbol,      "BusStop"        },
	{ &skinverwaltung_t::airhaltsymbol,      "AirStop"        },
	{ &skinverwaltung_t::monorailhaltsymbol, "MonorailStop"   },
	{ &skinverwaltung_t::maglevhaltsymbol,   "MaglevStop"     },
	{ &skinverwaltung_t::narrowgaugehaltsymbol,"NarrowgaugeStop"},
	{ &skinverwaltung_t::tramhaltsymbol,     "TramStop"       },
	{ &skinverwaltung_t::networksymbol,      "networksym"     },
	{ &skinverwaltung_t::timelinesymbol,     "timelinesym"    },
	{ &skinverwaltung_t::fastforwardsymbol,  "fastforwardsym" },
	{ &skinverwaltung_t::pausesymbol,        "pausesym"       },
	{ &skinverwaltung_t::station_type,       "station_type"   },
	{ &skinverwaltung_t::toolbar_background, "ToolsBackground"},
	{ &skinverwaltung_t::compass_iso,        "CompassIso"     },
	{ &skinverwaltung_t::compass_map,        "CompassMap"    },
	{ &skinverwaltung_t::pax_evaluation_icons, "PassengersEvaluation" },
	{ &skinverwaltung_t::mail_evaluation_icons, "MailEvaluation" },
	{ &skinverwaltung_t::goods_categories,   "GoodsCategories"},
	{ &skinverwaltung_t::ind_sector_symbol,  "IndustrySectors" },
	{ NULL, NULL }
};

static special_obj_tpl<skin_desc_t> const cursor_objekte[] = {
	// old cursors
	{ &skinverwaltung_t::bauigelsymbol,  "Builder"      },
	{ &skinverwaltung_t::cursor_general, "GeneralTools" },
	{ &skinverwaltung_t::belegtzeiger,   "Marked"       },
	{ NULL, NULL }
};


bool skinverwaltung_t::successfully_loaded(skintyp_t type)
{
	special_obj_tpl<skin_desc_t> const* sd;
	switch (type) {
		case menu:    return true; // skins will be handled elsewhere
		case cursor:  sd = cursor_objekte; break;
		case symbol:  sd = symbol_objekte; break;
		case misc:
			sd = misc_objekte+2;
			// for compatibility: use sidewalk as tunneltexture
			if (tunnel_texture==NULL) {
				tunnel_texture = fussweg;
			}
			break;
		case nothing: return true;
		default:      return false;
	}
	return ::successfully_loaded(sd);
}


bool skinverwaltung_t::register_desc(skintyp_t type, const skin_desc_t* desc)
{
	special_obj_tpl<skin_desc_t> const* sd;
	switch (type) {
		case menu:    sd = menu_objekte;   break;
		case cursor:  sd = cursor_objekte; break;
		case symbol:  sd = symbol_objekte; break;
		case misc:    sd = misc_objekte;   break;
		case nothing: return true;
		default:      return false;
	}
	if(  !::register_desc(sd, desc)  ) {
		// currently no misc objects allowed ...
		if(  !(type==cursor  ||  type==symbol)  ) {
			if(  type==menu  ) {
				extra_obj.insert( desc );
				dbg->message( "skinverwaltung_t::register_desc()","Extra object %s added.", desc->get_name() );
			}
			else {
				dbg->warning("skinverwaltung_t::register_desc()","Spurious object '%s' loaded (will not be referenced anyway)!", desc->get_name() );
			}
		}
		else {
			return ::register_desc( fakultative_objekte,  desc );
		}
	}
	return true;
}



// return the extra_obj with this name
const skin_desc_t *skinverwaltung_t::get_extra( const char *str, int len )
{
	for(skin_desc_t const* const s : skinverwaltung_t::extra_obj) {
		if (strncmp(str, s->get_name(), len) == 0) {
			return s;
		}
	}
	return NULL;
}


const skin_desc_t *skinverwaltung_t::get_named_skin( const char *name )
{
	if(  name == NULL  ||  *name == '\0'  ) {
		return NULL;
	}
	for(  special_obj_tpl<skin_desc_t> const *so = menu_objekte;  so->name != NULL;  ++so  ) {
		if(  strcmp(so->name, name) == 0  ) {
			return *so->desc;
		}
	}
	for(  skin_desc_t const *s : skinverwaltung_t::extra_obj  ) {
		if(  strcmp(s->get_name(), name) == 0  ) {
			return s;
		}
	}
	return NULL;
}


// Look up the menu skin image named by a pakset translation key. A missing
// translation means that no glyph has been defined.
static const skin_desc_t *get_constraint_symbol_for_key(const char *key)
{
	const char *const name = translator::translate(key);
	if(  name == NULL  ||  strcmp(name, key) == 0  ) {
		return NULL;
	}
	return skinverwaltung_t::get_named_skin(name);
}


const skin_desc_t *get_coupling_constraint_symbol(uint8 category)
{
	char key[48];
	karte_t::get_coupling_constraint_glyph_key(category, key, sizeof(key));
	return get_constraint_symbol_for_key(key);
}


const skin_desc_t *get_way_constraint_symbol(waytype_t waytype, bool prohibitive, uint8 bit)
{
	char key[64];
	karte_t::get_way_constraint_glyph_key(waytype, prohibitive, bit, key, sizeof(key));
	return get_constraint_symbol_for_key(key);
}

const skin_desc_t *skinverwaltung_t::get_waytype_skin(waytype_t wt)
{
	switch (wt)
	{
		case road_wt:
			return autohaltsymbol;
			//return bushaltsymbol;
		case track_wt:
			return zughaltsymbol;
		case water_wt:
			return schiffshaltsymbol;
		case monorail_wt:
			return monorailhaltsymbol;
		case maglev_wt:
			return maglevhaltsymbol;
		case tram_wt:
			return tramhaltsymbol;
		case narrowgauge_wt:
			return narrowgaugehaltsymbol;
		case air_wt:
			return airhaltsymbol;
		default:
			break;
	}
	return NULL;
}
