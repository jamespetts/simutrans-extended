/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "replace_data.h"

#include "loadsave.h"
#include "translator.h"

#include "../utils/cbuffer_t.h"

#include "../bauer/vehikelbauer.h"

#include "../vehicle/vehicle.h"
#include "../descriptor/vehicle_desc.h"


replace_data_t::replace_data_t()
{
	replacing_vehicles = new vector_tpl<const vehicle_desc_t *>;
	replacing_convoys = new vector_tpl<convoihandle_t>();
}

replace_data_t::replace_data_t(const replace_data_t* copy_from)
{
	autostart = copy_from->get_autostart();
	disposal = copy_from->get_disposal();
	purchase_second_hand = copy_from->get_purchase_second_hand();
	use_home_depot = copy_from->get_use_home_depot();
	allow_using_existing_vehicles = copy_from->get_allow_using_existing_vehicles();
	replace_at = copy_from->get_replace_at();
	receiving_depot = copy_from->get_receiving_depot();
	const uint16 replace_count = copy_from->get_replacing_vehicles()->get_count();
	replacing_vehicles = new vector_tpl<const vehicle_desc_t*>(replace_count);
	replacing_convoys = new vector_tpl<convoihandle_t>();
	for(uint16 i = 0; i < replace_count; i ++)
	{
		replacing_vehicles->append(copy_from->get_replacing_vehicle(i));
	}

	number_of_convoys = copy_from->get_number_of_convoys();
}


replace_data_t* replace_data_t::clone_for_convoy() const
{
	replace_data_t *const copy = new replace_data_t(this);
	// The copy belongs to one Consist until it is assigned. set_replace() adds
	// that Consist and increments the count.
	copy->number_of_convoys = 0;
	return copy;
}

replace_data_t::replace_data_t(loadsave_t *file)
{
	replacing_vehicles = new vector_tpl<const vehicle_desc_t *>;
	replacing_convoys = new vector_tpl<convoihandle_t>();
	rdwr(file);
	// When replace data are loaded, there is no easy way of checking
	// to see which are identical, so they are assigned to convoys one
	// each, rather than being pooled as is the case when replacing is
	// first set without a save/load cycle.
	number_of_convoys = 1;
}


void replace_data_t::sprintf_replace(cbuffer_t &buf) const
{
	// First of all, general information
	buf.append_bool(autostart);
	buf.append_bool(get_retain_in_depot());
	buf.append_bool(use_home_depot);
	buf.append_bool(allow_using_existing_vehicles);
	buf.append_fixed(replace_at);

	const uint16 number = number_of_convoys < 0 ? 0 : number_of_convoys; // Do we need this check?
	buf.append_fixed(number);

	// Finally, the replacing vehicles.
	// Separate each name with the "|" character.
	buf.append("|");
	for(auto replacing_vehicle : *replacing_vehicles)
	{
		buf.append(replacing_vehicle->get_name());
		buf.append("|");
	}
	// Terminating character, then the Cascade delivery depot. Older readers
	// stop at the terminating character and ignore the coordinates.
	buf.append("~");
	buf.printf("|%i,%i,%i|%u|%u", receiving_depot.x, receiving_depot.y, receiving_depot.z, disposal, purchase_second_hand ? 1 : 0);
}


bool replace_data_t::sscanf_replace(const char* ptr)
{
	const char* p = ptr;
	// First, get the general settings.
	autostart = cbuffer_t::decode_bool(p);
	const bool retain = cbuffer_t::decode_bool(p);
	use_home_depot = cbuffer_t::decode_bool(p);
	allow_using_existing_vehicles = cbuffer_t::decode_bool(p);
	// The disposal choice and the second-hand preference follow the delivery
	// depot below. A string written before they existed keeps the old rule:
	// a retained vehicle is retained and every other removed vehicle is
	// scrapped.
	disposal = retain ? disposal_retain : disposal_scrap;
	purchase_second_hand = false;
	// sprintf_replace() writes replace_at as a fixed three-character field.
	replace_at = cbuffer_t::decode_uint8(p);


	// Secondly, get the number of replacing vehicles (apparently deprecated)
	/*char rv[6];
	for(uint8 i = 0; i < 5; i ++)
	{
		rv[i] = *p++;
	}
	rv[5] = 0;
	number_of_convoys = atoi(rv);*/

	// The count is not carried in the tool string: the recipe is assigned to one
	// Consist and set_replace() increments the count for each further Consist.
	// Advance past the fixed-width field and start the count at zero.
	cbuffer_t::decode_uint16(p);
	number_of_convoys = 0;

	// Thirdly, get the replacing vehicles.
	replacing_vehicles->clear();

	while(  *p  &&  *p!='|'  )
	{
		p++;
	}
	if(  *p!='|'  )
	{
		dbg->error( "replace_data_t::sscanf_replace()","incomplete entry termination!" );
		return false;
	}
	p++;
	// now scan the entries
	while(*p!='~')
	{
		char vehicle_name[256];
		uint8 n = 0;
		while(*p!='|')
		{
			vehicle_name[n++] = *p++;
		}
		vehicle_name[n] = '\0';

		const vehicle_desc_t* desc = vehicle_builder_t::get_info(vehicle_name);
		if(desc == NULL)
		{
			desc = vehicle_builder_t::get_info(translator::compatibility_name(vehicle_name));
		}
		if(desc == NULL)
		{
			dbg->warning("replace_data_t::sscanf_replace()","no vehicle pak for '%s' search for something similar", vehicle_name);
		}
		else
		{
			replacing_vehicles->append(desc);
		}
		p++;
	}
	// The Cascade delivery depot follows the terminating character. Recipes
	// written by older versions have no coordinates and keep no delivery.
	// The disposal choice and the second-hand preference follow the
	// coordinates in recipes written by the current version. `p` points at
	// the terminating '~' here; skip it before testing for the '|' that
	// starts the trailing fields.
	receiving_depot = koord3d::invalid;
	if (*p == '~')
	{
		p++;
	}
	if (*p == '|')
	{
		p++;
		int x = 0, y = 0, z = 0;
		unsigned int parsed_disposal = disposal_scrap;
		unsigned int parsed_second_hand = 0;
		const int parsed = sscanf(p, "%i,%i,%i|%u|%u", &x, &y, &z, &parsed_disposal, &parsed_second_hand);
		if (parsed >= 3)
		{
			receiving_depot = koord3d((sint16)x, (sint16)y, (sint8)z);
		}
		if (parsed >= 4)
		{
			disposal = parsed_disposal <= disposal_scrap ? parsed_disposal : disposal_scrap;
		}
		if (parsed >= 5)
		{
			purchase_second_hand = parsed_second_hand != 0;
		}
	}
	return true;
}

replace_data_t::~replace_data_t()
{
	delete replacing_vehicles;
	delete replacing_convoys;
}

void replace_data_t::rdwr(loadsave_t *file)
{
	file->rdwr_bool(autostart);
	bool retain = get_retain_in_depot();
	file->rdwr_bool(retain);
	file->rdwr_bool(use_home_depot);
	file->rdwr_bool(allow_using_existing_vehicles);

	if (file->get_extended_version() >= 15)
	{
		file->rdwr_byte(replace_at);
	}
	else
	{
		replace_at = immediate;
	}

	uint16 replacing_vehicles_count;

	if(file->is_saving())
	{
		replacing_vehicles_count = replacing_vehicles->get_count();
		file->rdwr_short(replacing_vehicles_count);
		for(auto replacing_vehicle : *replacing_vehicles)
		{
			const char *s = replacing_vehicle->get_name();
			file->rdwr_str(s);
		}
	}
	else
	{
		file->rdwr_short(replacing_vehicles_count);
		for(uint16 i = 0; i < replacing_vehicles_count; i ++)
		{
			char vehicle_name[512];
			file->rdwr_str(vehicle_name, 512);
			const vehicle_desc_t* desc = vehicle_builder_t::get_info(vehicle_name);
			if(desc == NULL)
			{
				desc = vehicle_builder_t::get_info(translator::compatibility_name(vehicle_name));
			}
			if(desc == NULL)
			{
				dbg->warning("replace_data_t::rdwr()","no vehicle pak for '%s' search for something similar", vehicle_name);
			}
			else
			{
				replacing_vehicles->append(desc);
			}
		}
	}
	// The receiving depot was added with the Fleet Management replacement
	// fields at Extended save revision 34. A revision-30 to 33 save does not
	// contain it; reading it shifts every following field.
	if (file->is_version_ex_atleast(15, 34))
	{
		receiving_depot.rdwr(file);
	}
	else if (file->is_loading())
	{
		receiving_depot = koord3d::invalid;
	}
	// The disposal choice and the second-hand preference became part of the
	// record at Extended save revision 39. A save written before that revision
	// keeps the old rule: a retained vehicle is retained and every other
	// removed vehicle is scrapped.
	if (file->is_version_ex_atleast(15, 39))
	{
		file->rdwr_byte(disposal);
		file->rdwr_bool(purchase_second_hand);
	}
	else if (file->is_loading())
	{
		disposal = retain ? disposal_retain : disposal_scrap;
		purchase_second_hand = false;
	}
}

const vehicle_desc_t* replace_data_t::get_replacing_vehicle(uint16 number) const
{
	return replacing_vehicles->get_element(number);

}

void replace_data_t::decrement_convoys(convoihandle_t cnv)
{
	if(!clearing)
	{
		replacing_convoys->remove(cnv);
	}

	if(--number_of_convoys <= 0 && !clearing)
	{
		// See https://isocpp.org/wiki/faq/freestore-mgmt#delete-this
		// When maintaining this code, ensure that the above criteria remain satisfied.
		delete this;
	}
}

bool replace_data_t::check_contained(convoihandle_t cnv)
{
	return replacing_convoys->append_unique(cnv);
}

void replace_data_t::add_vehicle(const vehicle_desc_t* vehicle, bool add_at_front)
{
	if(add_at_front)
	{
		replacing_vehicles->insert_at(0, vehicle);
	}
	else
	{
		replacing_vehicles->append(vehicle);
	}
}

void replace_data_t::increment_convoys(convoihandle_t cnv)
{
	replacing_convoys->append(cnv);
	number_of_convoys ++;
}

void replace_data_t::clear_all()
{
	clearing = true;
	for(auto replacing_convoy : *replacing_convoys)
	{
		if(replacing_convoy.is_bound())
		{
			replacing_convoy->clear_replace();
			replacing_convoy->set_depot_when_empty(false);
			replacing_convoy->set_no_load(false);
		}
	}
	delete this;
}
