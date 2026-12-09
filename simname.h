/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef SIMNAME_H
#define SIMNAME_H


#include "simtypes.h"
#include "dataobj/koord.h"
#include "tpl/stringhashtable_tpl.h"
#include "tpl/hashtable_tpl.h"

/**
 * Names already used by halts and depots in one world. The registry is shared
 * so that a generated depot name cannot duplicate a stop name.
 */
class name_registry_t
{
	stringhashtable_tpl<char, N_BAGS_LARGE> entries;

public:
	bool is_in_use(const char *name) const { return name != NULL && entries.get(name) != 0; }
	void add(const char *name) { if (name != NULL) { entries.set(name, 1); } }
	void remove(const char *name) { if (name != NULL) { entries.remove(name); } }
	void clear() { entries.clear(); }
};

/**
 * Creates a unique name for a stop or a depot at @p k. @p typ is the
 * translated type word that ends the name, for example "Depot". The result is
 * malloc'ed and belongs to the caller. The function draws synced randomness,
 * so it is called only from tools and load paths that run on every peer.
 */
char *create_unique_name(koord k, const char *typ, const name_registry_t &names);

#endif
