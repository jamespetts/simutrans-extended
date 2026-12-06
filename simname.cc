/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "simname.h"

#include "simworld.h"
#include "simcity.h"
#include "simhalt.h"
#include "dataobj/translator.h"
#include "utils/cbuffer_t.h"
#include "utils/simrandom.h"

char *create_unique_name(koord k, const char *typ, const name_registry_t &names)
{
	const int lang = world()->get_settings().get_name_language_id();
	const char *stop = translator::translate(typ, lang);
	cbuffer_t buf;
	const stadt_t *stadt = world()->find_nearest_city(k);

	if (stadt == NULL)
	{
		for (uint32 i = 1; i < 65536; i++)
		{
			buf.printf(translator::translate("land stop %i %s", lang), i, stop);
			if (!names.is_in_use(buf)  &&  !haltestelle_t::is_name_in_use(buf))
			{
				return strdup(buf);
			}
			buf.clear();
		}
		return strdup("Unnamed");
	}

	const char *city_name = stadt->get_name();
	const koord townhall = stadt->get_townhall_road();
	const bool inside = shortest_distance(k, townhall) < 8;

	// Street names come from the region's list. One synced random draw is
	// taken whether or not the list is available, so every peer generates
	// the same name.
	const vector_tpl<char*> &street_names = translator::get_street_name_list(world()->get_region(k));
	const uint32 count = street_names.get_count();
	const uint32 offset = count > 0 ? simrand(count, "create_unique_name") : simrand(5, "create_unique_name dummy");
	for (uint32 i = 0; i < count; i++)
	{
		const uint32 index = (offset + i) % count;
		if (cbuffer_t::check_and_repair_format_strings("%s %s", street_names[index]))
		{
			buf.printf(street_names[index], city_name, stop);
			if (!names.is_in_use(buf)  &&  !haltestelle_t::is_name_in_use(buf))
			{
				return strdup(buf);
			}
			buf.clear();
		}
	}

	// Numbered names are used when no street name is free.
	const char *base_name = translator::translate(inside ? "%s city %d %s" : "%s land %d %s", lang);
	for (uint32 i = 1; i < 65536; i++)
	{
		buf.printf(base_name, city_name, i, stop);
		if (!names.is_in_use(buf)  &&  !haltestelle_t::is_name_in_use(buf))
		{
			return strdup(buf);
		}
		buf.clear();
	}
	return strdup("Unnamed");
}
