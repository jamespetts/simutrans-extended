/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DATAOBJ_SCHEDULE_ENTRY_H
#define DATAOBJ_SCHEDULE_ENTRY_H


#include "koord3d.h"

/**
 * A schedule entry.
 */
struct schedule_entry_t
{
public:
	schedule_entry_t() :
		pos(koord3d::invalid),
		minimum_loading(0),
		spacing_shift(0),
		unique_entry_id(0),
		condition_bitfield_broadcaster(0),
		condition_bitfield_receiver(0),
		target_id_condition_trigger(0),
		target_id_couple(0),
		target_id_uncouple(0),
		target_unique_entry_uncouple(0),
		target_unique_entry_couple(0),
		waiting_time_shift(0),
		reverse(-1)
	{}

	schedule_entry_t(koord3d const& pos,
		uint16 const minimum_loading,
		sint8 const waiting_time_shift,
		sint16 spacing_shift,
		sint8 reverse,
		uint32 flags,
		uint16 unique_entry_id,
		uint16 condition_bitfield_broadcaster,
		uint16 condition_bitfield_receiver,
		uint16 target_id_condition_trigger,
		uint16 target_id_couple,
		uint16 target_id_uncouple,
		uint16 target_unique_entry_uncouple,
		uint16 target_max_speed_kmh,
		uint16 target_unique_entry_couple = 0) :
		pos(pos),
		minimum_loading(minimum_loading),
		spacing_shift(spacing_shift),
		waiting_time_shift(waiting_time_shift),
		reverse(reverse),
		flags(flags),
		unique_entry_id(unique_entry_id),
		condition_bitfield_broadcaster(condition_bitfield_broadcaster),
		condition_bitfield_receiver(condition_bitfield_receiver),
		target_id_condition_trigger(target_id_condition_trigger),
		target_id_couple(target_id_couple),
		target_id_uncouple(target_id_uncouple),
		target_unique_entry_uncouple(target_unique_entry_uncouple),
		target_unique_entry_couple(target_unique_entry_couple),
		max_speed_kmh(target_max_speed_kmh)
	{}

	/**
	 * target position
	 */
	koord3d pos;

	enum schedule_entry_flag
	{
		/* General*/
		wait_for_time                   = (1u << 0u),
		lay_over                        = (1u << 1u),
		ignore_choose                   = (1u << 2u),
		force_range_stop                = (1u << 3u),

		discharge_payload               = (1u << 16u),
		set_down_only                   = (1u << 17u),
		pick_up_only                    = (1u << 18u),

		/* Conditional triggers */
		conditional_depart_before_wait  = (1u << 4u),
		conditional_depart_after_wait   = (1u << 5u),
		conditional_skip                = (1u << 6u),
		send_trigger                    = (1u << 7u),
		cond_trigger_is_line_or_cnv     = (1u << 8u),
		clear_stored_triggers_on_dep    = (1u << 9u),
		trigger_one_only                = (1u << 10u),

		/* Re-combination */
		couple                          = (1u << 11u),
		uncouple                        = (1u << 12u),
		couple_target_is_line_or_cnv    = (1u << 13u),
		uncouple_target_is_line_or_cnv  = (1u << 14u),
		uncouple_target_sch_is_reversed = (1u << 15u),
		couple_target_sch_is_reversed   = (1u << 19u),

		/*
		* Set only on the one-entry schedule that the 'T' command of
		* tool_change_depot_t::init() writes for a newly formed Consist. On
		* arrival at the entry's stop the Consist is split into its individual
		* vehicles, which wait there as loose stock available to consist
		* orders, and the emptied Consist is destroyed. The flag is carried in
		* the existing 32-bit flags field, so the schedule string and the
		* savegame format need no new field.
		*/
		disassemble                     = (1u << 20u)
	};

	// These are used in place of minimum_loading to control
	// what a vehicle does when it goes to the depot.
	enum depot_flag
	{
		delete_entry			= (1u << 0u),
		store					= (1u << 1u),
		maintain_or_overhaul	= (1u << 2u)
	};

//private:
	/*
	* A bitfield of flags of the type schedule_entry_flag (supra)
	*/
	uint32 flags = 0;
//public:

	/**
	 * Wait for % load at this stop
	 * (ignored on waypoints)
	 */
	uint16 minimum_loading;

	/**
	 * spacing shift
	 */
	sint16 spacing_shift;

	/*
	* A unique reference for this schedule entry that
	* remains constant even when the sequence (and
	* therefore the index) of this entry changes
	*/
	uint16 unique_entry_id;

	/*
	* A bitfield of the conditions to trigger
	* (in the range 1u << 0 to 1u << 15)
	* when this convoy arrives at this stop
	* or depot.
	*/
	uint16 condition_bitfield_broadcaster;

	/*
	* A bitfield of the conditions all of
	* which must be matched by the convoy's
	* list of stored triggers before the
	* convoy will leave the stop or depot
	*/
	uint16 condition_bitfield_receiver;

	/*
	* The ID of the line or convoy that will
	* receive the trigger when a convoy with
	* this schedule arrives at the stop
	* with this entry.
	*/
	uint16 target_id_condition_trigger;

	/*
	* The ID of the line or convoy to which
	* the convoy with this schedule will attempt
	* to couple on reaching this destination.
	*/
	uint16 target_id_couple;

	/*
	* The ID of the line or convoy the schedule of
	* which the convoy formed by the uncoupled vehicles
	* from the convoy with this schedule will adopt on
	* reaching the destination specified in this entry.
	*/
	uint16 target_id_uncouple;

	/*
	* The unique ID of the point in the schedule specified
	* in target_id_uncouple from which the convoy comprising
	* the vehicles uncoupled at this schedule entry will
	* start.
	*/
	uint16 target_unique_entry_uncouple;

	/*
	* The unique ID of the point in the schedule specified
	* in target_id_couple from which the vehicles taken by
	* the convoy with this schedule are travelling when the
	* coupling takes place. The path explorer needs this to
	* determine which stops are upstream of the coupling on
	* the target schedule; it is not required by the runtime,
	* which finds the target at the stop itself.
	*/
	uint16 target_unique_entry_couple;

	/**
	* Maximum waiting time in 1/2^(16-n) parts of a month. It caps two waits:
	* the loading wait of check_departure, when the entry also waits for a
	* minimum load or for a departure time, and the wait for a departure
	* trigger. The trigger deadline runs from the convoy's arrival at the
	* entry, and an expired trigger wait does not consume the stored trigger
	* bits.
	*/
	sint8 waiting_time_shift;

	/**
	 * Whether a convoy needs to reverse after this entry.
	 * 0 = no; 1 = yes; -1 = undefined
	 * @author: jamespetts
	 */
	sint8 reverse;

	/**
	* The maximum speed in km/h that this convoy may travel
	* to its current destination. 65535 = unlimited
	*/
	uint16 max_speed_kmh = 65535;

	bool is_flag_set(schedule_entry_flag flag) const { return flags & flag; }

	void set_flag(schedule_entry_flag flag) { flags |= flag; }

	void clear_flag(schedule_entry_flag flag) { flags &= ~flag; }

};

inline bool operator == (const schedule_entry_t &a, const schedule_entry_t &b)
{
	return a.pos == b.pos && a.minimum_loading == b.minimum_loading && a.waiting_time_shift == b.waiting_time_shift;
}


#endif
