/* This file is part of the Simutrans project under the artistic licence.
* (see licence.txt)
*
* @author: jamespetts, February 2018
*
* A consist order is the ordered list of vehicle slots that a schedule entry
* requires. The user interface calls the running object a consist; the code
* retains the historic term convoy for the convoi_t object.
*/

#ifndef DATAOBJ_CONSIST_ORDER_T_H
#define DATAOBJ_CONSIST_ORDER_T_H


#include "../bauer/goods_manager.h"
#include "../convoihandle_t.h"
#include "../descriptor/vehicle_desc.h"

class vehicle_desc_t;
class loadsave_t;
class cbuffer_t;

struct vehicle_description_element
{
	/*
	* If a specific vehicle is required in this slot,
	* this is specified. If not, this is a nullptr, and
	* the rules for vehicle selection are used instead.
	* If this is != nullptr, the rules below here are
	* ignored.
	*/
	const vehicle_desc_t* specific_vehicle = nullptr;

	/*
	* If this is set on a rule-based alternative, the alternative is a
	* wildcard: it matches any vehicle irrespective of the other rules.
	* It does not make the slot optional.
	*/
	bool empty = true;

	enum load_requirement_t
	{
		load_any = 0,
		load_only_loaded = 1,
		load_only_empty = 2
	};

	// Require a vehicle to have cargo, be empty, or have either state.
	uint8 load_requirement = load_any;

	/* Rules hereinafter */

	uint8 engine_type = 0;

	uint8 min_catering = 0;
	uint8 max_catering = 255;

	// Note that this is the *minimum* class that the vehicle carries.
	// In other words, if the vehicle carries more than one class,
	// the higher class is ignored.
	// This stipulation is necessary for the path explorer.
	uint8 must_carry_class = 0;

	uint32 min_range = 0;
	uint32 max_range = UINT32_MAX_VALUE;

	uint16 min_brake_force = 0;
	uint16 max_brake_force = 65535;
	uint32 min_power = 0;
	uint32 max_power = UINT32_MAX_VALUE;
	uint32 min_tractive_effort = 0;
	uint32 max_tractive_effort = UINT32_MAX_VALUE;
	uint32 min_topspeed = 0;
	uint32 max_topspeed = UINT32_MAX_VALUE;

	uint32 max_weight = UINT32_MAX_VALUE;
	uint32 min_weight = 0;
	uint32 max_axle_load = UINT32_MAX_VALUE;
	uint32 min_axle_load = 0;

	uint16 min_capacity = 0;
	uint16 max_capacity = 65535;

	uint32 max_running_cost = UINT32_MAX_VALUE;
	uint32 min_running_cost = 0;
	uint32 max_fixed_cost = UINT32_MAX_VALUE;
	uint32 min_fixed_cost = 0;

	uint32 max_fuel_per_km = UINT32_MAX_VALUE;
	uint32 min_fuel_per_km = 0;

	uint32 max_staff_hundredths = UINT32_MAX_VALUE;
	uint32 min_staff_hundredths = 0;
	uint32 max_drivers = UINT32_MAX_VALUE;
	uint32 min_drivers = 0;

	void set_empty(bool yesno) { empty=yesno; }

	bool operator!= (const vehicle_description_element& other) const;

	// Serialise one element, in the same shape as the per-alternative
	// serialisation inside consist_order_t::rdwr (which uses this method).
	void rdwr(loadsave_t *file);
};

class consist_order_element_t
{
	friend class consist_order_t;
protected:
	/*
	* The goods category of the vehicle that must occupy this slot.
	* COMPULSORY
	*/
	uint8 catg_index = goods_manager_t::INDEX_NONE;

	// An optional slot may be omitted at any position. Filled slots retain
	// their authored order, so later mandatory slots move forward.
	bool optional = false;

	// Do not keep the vehicle already in this position. The position is filled
	// from the other available vehicles (the consist's own, a joining or paired
	// consist, and the stop's laid-over pool), and a fully replenished
	// candidate is preferred. This is the rotation setting: it distinguishes
	// "take a fresh vehicle" from "keep the vehicle that is already here" when
	// both have the same vehicle type.
	bool replace = false;

	vector_tpl<vehicle_description_element> vehicle_description;

public:
	consist_order_element_t() { vehicle_description.clear(); }

	// Wildcard category: skips the category check in matching. Slots with this
	// category contribute nothing to the path-explorer carried-category tables,
	// as the carried set cannot be known in advance.
	static const uint8 any_catg_index = 255;

	uint32 get_count() const { return vehicle_description.get_count(); }

	uint8 get_catg_index() const { return catg_index; }
	bool is_optional() const { return optional; }
	void set_optional(bool value) { optional = value; }
	bool is_replace() const { return replace; }
	void set_replace(bool value) { replace = value; }

	// The category is a property of the whole slot: the solver's rule matching
	// and schedule_t::parse_orders' carried-category tables read the single
	// stored value, so it must describe every alternative in the slot. A change
	// contradicting the specific vehicles already there is refused; the wildcard
	// category accepts any change.
	bool set_catg_index(uint8 catg);

	// Adds the vehicle as the next alternative. The first alternative fixes the
	// slot's category; a vehicle of a different category is refused rather than
	// appended (the old behaviour overwrote the category silently). Returns
	// false when refused.
	bool append_vehicle(const vehicle_desc_t *v);

	// Append a rule-based alternative (no specific vehicle: the hard-constraint
	// ranges select the vehicle). Enforced (empty=false) so the rule actually
	// constrains matching; set_empty changes it into a wildcard alternative.
	// Engine defaults to "any" (MAX_TRACTION_TYPE, the matcher wildcard).
	void append_rule()
	{
		vehicle_description_element rule;
		rule.specific_vehicle = nullptr;
		rule.empty = false;
		rule.engine_type = vehicle_desc_t::MAX_TRACTION_TYPE;
		vehicle_description.append(rule);
	}

	void remove_vehicle_description_at(uint32 description_index)
	{
		if (description_index >= vehicle_description.get_count()) { return; }
		vehicle_description.remove_at(description_index, false);
	}

	void clear_vehicles()
	{
		vehicle_description.clear();
	}

	vehicle_description_element &access_vehicle_description(uint32 description_index)
	{
		return vehicle_description.get_element(description_index);
	}

	const vehicle_description_element& get_vehicle_description(uint32 description_index) const
	{
		return vehicle_description.get_element(description_index);
	}

	// Returns whether the passed vehicle can be connected to the rear or front of this element
	bool can_connect(const vehicle_desc_t *v, bool to_rear=true) const;

	// True if the vehicle_description has the same vehicles
	bool has_same_vehicle(const vehicle_desc_t *v) const;

	bool operator!= (const consist_order_element_t& other) const;
	bool operator== (const consist_order_element_t& other) const;
};

// Result of checking whether a consist order describes a consist that can be
// formed. Slots are numbered from the front of the consist. Only the first
// reason found is reported; "slot" is the zero-based slot it refers to (0 when
// the reason is not about a particular slot). "unjudged" means the order
// contains a rule-based slot and no vehicles were supplied to test it against,
// so nothing can be said about the order.
struct consist_order_check_t
{
	enum reason_t
	{
		ok = 0,
		// The order has no slots at all.
		empty_list,
		// A slot has no alternatives.
		slot_without_vehicle,
		// A slot's alternatives are all rules, and no supplied vehicle
		// satisfies them.
		slot_without_available_vehicle,
		// No vehicle in a slot can be coupled to any vehicle of the slot in
		// front of it.
		slot_does_not_connect,
		// No vehicle in the first slot can be at the front of a consist.
		front_cannot_lead,
		// No vehicle in the last slot can be at the rear of a consist.
		rear_cannot_be_last,
		// No vehicle in any slot provides power.
		no_power
	};

	reason_t reason = ok;
	uint32 slot = 0;
	bool unjudged = false;
};


class consist_order_t
{
	friend class schedule_t;
public:
	// Recipient modes stored in available_to_flags. A zero id with zero
	// flags means any line or consist; a zero id with the same flag means
	// the line or consist that released the vehicles. Otherwise the id
	// names a line, or a convoy when the convoy flag is set.
	enum
	{
		available_to_is_convoy = 1u << 0u,
		available_to_is_same = 1u << 1u
	};

protected:
	/*
	* The unique ID of the schedule entry to which this consist order refers
	* is stored as the key of the hashtable in which these are stored, and
	* thus need not be stored here.
	*/

	/*
	* The recipient of any vehicles released by this consist order.
	* available_to_id is either a line ID or a convoy ID according to
	* available_to_flags. Zero id and zero flags mean that any line or
	* consist may take them; the available_to_is_same flag (with a zero
	* id) means only the line or consist that released them. The default
	* is the same line or consist that released them.
	*/
	uint16 available_to_id = 0;
	uint8 available_to_flags = available_to_is_same;

	vector_tpl<consist_order_element_t> orders;

	/*
	* Transient mutation counter for GUI refresh. Incremented by every
	* consist_order_t-level mutator so views can detect changes (e.g. slot
	* reordering) that do not alter the element count. Never serialised,
	* never transmitted, never compared: it rides along with by-value copies
	* but is only ever compared against itself in the GUI that owns the copy.
	*/
	uint32 mod_count = 0;

public:

	uint16 get_available_to_id() const { return available_to_id; }
	uint8 get_available_to_flags() const { return available_to_flags; }
	bool get_available_to_is_convoy() const { return (available_to_flags & available_to_is_convoy) != 0; }
	bool is_available_to_any() const { return available_to_id == 0 && available_to_flags == 0; }
	bool is_available_to_same() const { return available_to_id == 0 && (available_to_flags & available_to_is_same) != 0; }

	void set_available_to_any()
	{
		available_to_id = 0;
		available_to_flags = 0;
	}

	void set_available_to_same()
	{
		available_to_id = 0;
		available_to_flags = (uint8)available_to_is_same;
	}

	void set_available_to(uint16 id, bool is_convoy)
	{
		available_to_id = id;
		available_to_flags = is_convoy ? (uint8)available_to_is_convoy : 0;
	}

	consist_order_element_t& access_order(uint32 element_number)
	{
		return orders[element_number];
	}

	const consist_order_element_t& get_order(uint32 element_number) const
	{
		assert(element_number < orders.get_count());
		if (element_number > orders.get_count()) { element_number = 0; }
		return orders[element_number];
	}

	void rdwr(loadsave_t* file);

	uint32 get_count() const { return orders.get_count(); }

	uint32 get_mod_count() const { return mod_count; }

	// Bump the mutation counter without structural change: rule-editor value
	// edits refresh the GUI views, which watch the counter.
	void touch() { mod_count++; }

	void append(consist_order_element_t elem)
	{
		orders.append(elem);
		mod_count++;
		return;
	}

	void insert_at(uint32 pos, consist_order_element_t elem)
	{
		if (!get_count() || pos >= get_count()) {
			orders.append(elem);
		}
		else {
			orders.insert_at(pos, elem);
		}
		mod_count++;
		return;
	}

	bool append_vehicle_at(uint32 element_number, const vehicle_desc_t *v)
	{
		// NOTE: deliberately does not bump mod_count. Appending an
		// alternative description to an existing slot is refreshed by the
		// slot widget itself; creating a new slot changes the element count,
		// which the views already watch. Bumping here would needlessly clear
		// the vehicle-picker selection on every alternative added.
		if (element_number < orders.get_count()) {
			return orders[element_number].append_vehicle(v);
		}
		consist_order_element_t new_elem;
		new_elem.append_vehicle(v);
		orders.append(new_elem);
		return true;
	}

	void remove_order(uint32 element_number)
	{
		orders.remove_at(element_number);
		mod_count++;
		return;
	}

	// Move the slot at index "from" so that it ends up at index "to",
	// shifting the slots in between. Out-of-range indices and from == to
	// are ignored. Used by the consist-order GUI slot-reorder buttons.
	void move_element(uint32 from, uint32 to);

	// Copy order from specific convoy
	void set_convoy_order(convoihandle_t cnv);

	// Determine if a combination of vehicles in consecutive order elements is possible
	PIXVAL get_constraint_state_color(uint32 element_number, bool rear_side = true);

	// Check that the order describes a consist that can be formed: every slot can
	// be filled, each pair of adjacent slots can be coupled, the first and last
	// vehicles can be at the ends of the consist, and at least one vehicle
	// provides power. The pool is the set of vehicle types a rule-based slot may
	// draw on; a named vehicle is always available. The result is the first
	// problem found, or ok. This checks the order in the direction it is written
	// (front to rear); it cannot know which way round a vehicle will be when the
	// consist is formed.
	consist_order_check_t check(const vector_tpl<const vehicle_desc_t*> &pool) const;

	void sprintf_consist_order(cbuffer_t &buf) const;
	const char* sscanf_consist_order(const char* ptr);

	bool operator== (const consist_order_t& other) const;
};

#endif
