/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DATAOBJ_REPLACE_DATA_H
#define DATAOBJ_REPLACE_DATA_H


#include "../simconvoi.h"
#include "../dataobj/koord3d.h"
#include "../tpl/vector_tpl.h"

class vehicle_t;
class vehicle_desc_t;
class cbuffer_t;

class replace_data_t
{
public:
	enum replacement_time
	{
		immediate,			// Set by the player to replace as soon as the player closes the replace window
		on_replenish,		// Set by the player to replace at the next replenishment point; the exchange happens in a depot
		on_maintenance,		// Set by the player to replace as soon as the convoy next visits the depot for maintenance
		on_overhaul,		// Set by the player to replace as soon as the convoy next visits the depot for an overhaul
		manual,				// Set by the player to replace only when next manually sent to the depot
		automatic			// Set by the code to replace forthwith once one of the above conditions should have been fulfilled.
	};

	/**
	 * What happens to a vehicle that the replacement removes from its Consist.
	 */
	enum disposal_t
	{
		disposal_retain,	// Keep the vehicle in the depot for later use.
		disposal_sale,		// List the vehicle on the second-hand market.
		disposal_scrap		// Scrap the vehicle and book its scrap value.
	};

private:
	/**
	* The replacing vehicles, if any
	*/
	vector_tpl<const vehicle_desc_t *> *replacing_vehicles;

	/**
	* The convoys currently being replaced
	*/
	vector_tpl<convoihandle_t> *replacing_convoys;

	/**
	 * if marked for replacing, once in depot, auto restart the vehicle
	 * @author isidoro
	 */
	bool autostart = true;

	/**
	 * What happens to a vehicle that the replacement removes from its Consist.
	 * Retain is the default because it is the least destructive and most
	 * reversible outcome. This is the single owner of the disposal choice;
	 * get_retain_in_depot() reports whether that choice is disposal_retain.
	 * @author: jamespetts, March 2010
	 */
	uint8 disposal = disposal_retain;

	/**
	 * If this is true, the replacement prefers a matching vehicle listed on
	 * the second-hand market to buying a new one.
	 */
	bool purchase_second_hand = false;

	/**
	 * If this is true, the convoy will go, if it can, to its
	 * home depot for the replacement, even if that is not the
	 * closest depot.
	 * @author: jamespetts, March 2010
	 */
	bool use_home_depot = false;

	/**
	 * If this is true, when the convoy is replaced, vehicles
	 * already in the depot will be used where available in
	 * preference to buying new or upgrading.
	 * @author: jamespetts, March 2010
	 */
	bool allow_using_existing_vehicles = true;

	// When the replacement should take place.
	uint8 replace_at = immediate;

	/* The number of (identical) convoys that use this set of
	 * replace data
	 * @author: jamespetts, March 2010
	 */
	sint16 number_of_convoys = 0;

	bool clearing = false;

	// Where retained vehicles are delivered for the next Cascade step. The
	// field belongs to the recipe, not to each vehicle.
	koord3d receiving_depot = koord3d::invalid;

public:
	sint16 get_number_of_convoys() const { return number_of_convoys; }

	const koord3d& get_receiving_depot() const { return receiving_depot; }
	void set_receiving_depot(const koord3d &value) { receiving_depot = value; }

	bool get_autostart() const { return autostart; }
	void set_autostart(bool new_autostart) { autostart=new_autostart; }

	bool get_retain_in_depot() const { return disposal == disposal_retain; }
	void set_retain_in_depot(bool value) { disposal = value ? disposal_retain : disposal_scrap; }

	uint8 get_disposal() const { return disposal; }
	void set_disposal(uint8 value) { disposal = value <= (uint8)disposal_scrap ? value : (uint8)disposal_scrap; }

	bool get_purchase_second_hand() const { return purchase_second_hand; }
	void set_purchase_second_hand(bool value) { purchase_second_hand = value; }

	bool get_use_home_depot() const { return use_home_depot; }
	void set_use_home_depot(bool value) { use_home_depot = value; }

	bool get_allow_using_existing_vehicles() const { return allow_using_existing_vehicles; }
	void set_allow_using_existing_vehicles(bool value) { allow_using_existing_vehicles = value; }

	uint8 get_replace_at() const { return replace_at; }
	void set_replace_at(replacement_time value) { replace_at = value; }

	const vector_tpl<const vehicle_desc_t *>* get_replacing_vehicles() const { return replacing_vehicles; }
	const vehicle_desc_t* get_replacing_vehicle(uint16 number) const;
	void set_replacing_vehicles(vector_tpl<const vehicle_desc_t *> *rv) { replacing_vehicles = rv; }
	void add_vehicle(const vehicle_desc_t* vehicle, bool add_at_front = false);

	void increment_convoys(convoihandle_t cnv);
	void decrement_convoys(convoihandle_t cnv);

	bool check_contained(convoihandle_t cnv);

	/**
	 * fills the given buffer with replace data
	 */
	void sprintf_replace( cbuffer_t &buf ) const;

	/**
	 * converts this string into replace data
	 */
	bool sscanf_replace( const char * );

	void rdwr(loadsave_t *file);

	/**
	 * Will clear the replace data of all convoys currently
	 * being replaced with this dataset.
	 * WARNING: This is equivalent to *deleting* this object.
	 */
	void clear_all();

	replace_data_t* copy() const { replace_data_t *r = new replace_data_t(this); return r; }

	/**
	 * Makes a recipe for one Consist only. The returned recipe has the same
	 * vehicles and settings, but its own convoy count, so changing the timing of
	 * one Consist's copy does not advance the timing of the other Consists that
	 * share the original recipe.
	 */
	replace_data_t* clone_for_convoy() const;

	replace_data_t();
	replace_data_t(loadsave_t *file);
	replace_data_t(const replace_data_t *copy_from);

	~replace_data_t();
};

#endif
