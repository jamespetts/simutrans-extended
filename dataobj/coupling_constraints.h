/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DATAOBJ_COUPLING_CONSTRAINTS_H
#define DATAOBJ_COUPLING_CONSTRAINTS_H


#include "../simtypes.h"


typedef uint32 coupling_constraints_mask;


/*
 * coupling_constraints_t: the categories that one coupling face of a vehicle
 * declares. The face accepts a neighbouring face when every category in its
 * "requires" mask is in the neighbour's "provides" mask and, when its
 * "requires_any" mask is not empty, at least one category of that mask is in
 * the neighbour's "provides" mask. Bit n of a mask names category n.
 */
class coupling_constraints_t
{
private:
	coupling_constraints_mask provides;		// Categories that this face offers to the neighbouring face.
	coupling_constraints_mask requires;		// Categories that the neighbouring face must all have.
	coupling_constraints_mask requires_any;	// Categories of which the neighbouring face must have at least one.
public:
	coupling_constraints_t() : provides(0), requires(0), requires_any(0) {}
	coupling_constraints_t(const coupling_constraints_mask provides, const coupling_constraints_mask requires, const coupling_constraints_mask requires_any)
	{
		this->provides = provides;
		this->requires = requires;
		this->requires_any = requires_any;
	}

	// number of categories == number of bits in coupling_constraints_mask
	static uint8 get_count() { return sizeof(coupling_constraints_mask) * 8; }
	// getters
	coupling_constraints_mask get_provides() const { return provides; }
	coupling_constraints_mask get_requires() const { return requires; }
	coupling_constraints_mask get_requires_any() const { return requires_any; }
	bool get_provides(uint8 i) const { return (provides & ((coupling_constraints_mask)1 << i)) != 0; }
	bool get_requires(uint8 i) const { return (requires & ((coupling_constraints_mask)1 << i)) != 0; }
	bool get_requires_any(uint8 i) const { return (requires_any & ((coupling_constraints_mask)1 << i)) != 0; }
	bool has_any() const { return provides || requires || requires_any; }
	// setters
	void set_provides(const coupling_constraints_mask provides) { this->provides = provides; }
	void set_requires(const coupling_constraints_mask requires) { this->requires = requires; }
	void set_requires_any(const coupling_constraints_mask requires_any) { this->requires_any = requires_any; }
	/**
	* Note: this adds new categories - it does not replace existing ones or reset them.
	*/
	void add(const coupling_constraints_t& add) { provides |= add.provides; requires |= add.requires; requires_any |= add.requires_any; }
	void remove(const coupling_constraints_t& remove) { provides ^= remove.provides; requires ^= remove.requires; requires_any ^= remove.requires_any; }

	// The categories that this face requires of other and that other does not provide.
	coupling_constraints_mask get_unmet_requires(const coupling_constraints_t &other) const { return requires & ~other.provides; }
	// The whole of this face's "at least one" set when other provides none of it, and no
	// category otherwise. An empty set has nothing outstanding.
	coupling_constraints_mask get_unmet_requires_any(const coupling_constraints_t &other) const
	{
		return (requires_any & other.provides) != 0 ? (coupling_constraints_mask)0 : requires_any;
	}
};


/*
 * missing_coupling_constraints_t: the categories that prevent two neighbouring
 * faces from being connected, in either direction.
 */
class missing_coupling_constraints_t : public coupling_constraints_t
{
public:
	missing_coupling_constraints_t(const coupling_constraints_t &rear_face_of_leading, const coupling_constraints_t &front_face_of_following)
	{
		set_requires(
			rear_face_of_leading.get_unmet_requires(front_face_of_following)
			| front_face_of_following.get_unmet_requires(rear_face_of_leading));
		set_requires_any(
			rear_face_of_leading.get_unmet_requires_any(front_face_of_following)
			| front_face_of_following.get_unmet_requires_any(rear_face_of_leading));
	}

	/**
	 * can the two faces be connected? returns true when nothing is outstanding.
	 */
	bool check_next_vehicle() const { return !get_requires() && !get_requires_any(); }
};


// The first category named by set, or 0xFF when set names none.
static inline uint8 coupling_constraints_first_bit(const coupling_constraints_mask set)
{
	for (uint8 i = 0; i < coupling_constraints_t::get_count(); i++)
	{
		if (set & ((coupling_constraints_mask)1 << i))
		{
			return i;
		}
	}
	return 0xFF;
}

#endif
