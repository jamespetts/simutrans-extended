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
	retain_in_depot = copy_from->get_retain_in_depot();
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
	buf.append_bool(retain_in_depot);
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
	buf.printf("|%i,%i,%i", receiving_depot.x, receiving_depot.y, receiving_depot.z);
}


bool replace_data_t::sscanf_replace(const char* ptr)
{
	const char* p = ptr;
	// First, get the general settings.
	autostart = cbuffer_t::decode_bool(p);
	retain_in_depot = cbuffer_t::decode_bool(p);
	use_home_depot = cbuffer_t::decode_bool(p);
	allow_using_existing_vehicles = cbuffer_t::decode_bool(p);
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
	receiving_depot = koord3d::invalid;
	if (*p == '|')
	{
		p++;
		int x = 0, y = 0, z = 0;
		if (sscanf(p, "%i,%i,%i", &x, &y, &z) == 3)
		{
			receiving_depot = koord3d((sint16)x, (sint16)y, (sint8)z);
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
	file->rdwr_bool(retain_in_depot);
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
	if (file->is_version_ex_atleast(15, 29))
	{
		receiving_depot.rdwr(file);
	}
	else if (file->is_loading())
	{
		receiving_depot = koord3d::invalid;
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
