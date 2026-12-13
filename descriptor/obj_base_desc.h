/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DESCRIPTOR_OBJ_BASE_DESC_H
#define DESCRIPTOR_OBJ_BASE_DESC_H


#include "text_desc.h"

class checksum_t;
class tool_t;

/**
 * Common base class for all object descriptors, which get their name and
 * copyright information from child 0 and 1
 */
class obj_named_desc_t : public obj_desc_t
{
public:
	// The Squirrel API stores a descriptor pointer and retrieves it through the
	// declared base-class type without a runtime cast. A virtual destructor
	// puts the vtable pointer at offset zero, so obj_named_desc_t and every
	// class derived from it share the same address. obj_desc_t has no virtual
	// functions, so its subobject follows the vtable pointer.
	virtual ~obj_named_desc_t() {}

	const char *get_name() const
	{
		return get_child<text_desc_t>(0)->get_text();
	}

	const char *get_copyright() const
	{
		const text_desc_t *const ts = get_child<text_desc_t>(1);
		if (!ts) {
			return 0;
		}

		const char *const text = ts->get_text();
		return text[0] != '\0' ? text : NULL;
	}
};

/**
 * Base class for all stuff that depends on timeline.
 */
class obj_desc_timelined_t : public obj_named_desc_t {

protected:
	uint16 intro_date;    ///< this thing is available from this date
	uint16 retire_date; ///< this thing is available until this date

public:
	obj_desc_timelined_t() : obj_named_desc_t(),
		intro_date(0), retire_date(0) {}

	uint16 get_intro_year_month() const { return intro_date; }

	uint16 get_retire_year_month() const { return retire_date; }

	/// @return true if this object is available with timeline.
	bool is_available(const uint16 month_now) const
	{
		return month_now==0  ||  (intro_date<=month_now  &&  retire_date>month_now);
	}

	// Returns 2 in the near future. Use the judgment of 2 only when control the display of the future
	uint8 is_future(const uint16 month_now) const
	{
		return (!month_now || (intro_date - month_now <= 0)) ? 0 : (intro_date - month_now < 12) ? 2 : 1;
	}

	/// @return true if this is obsolete
	bool is_retired(const uint16 month_now) const
	{
		return month_now  &&  (retire_date <= month_now);
	}

	void calc_checksum(checksum_t *chk) const;
};

/**
 * Base class for all transport related stuff.
 */
class obj_desc_transport_related_t : public obj_desc_timelined_t {

protected:
	sint32 base_maintenance;
	sint64 base_cost;
	sint32 maintenance;			///< monthly cost for bits_per_month=18, in Simucents per tile
	sint64 maintenance_milli;	///< the exact scaled monthly cost per tile, in thousandths of a Simucent
	sint64 price;				///< cost to build this thing [1/100 credits] per tile/object
	uint8  wtyp;				///< waytype of this thing
	uint16 axle_load;			///< up to this load vehicle may pass (default 9999)
	sint32 topspeed;			///< maximum allowed speed in km/h
	sint32 topspeed_gradient_1; ///< maximum allowed speed in km/h for a half/single height gradient
	sint32 topspeed_gradient_2; ///< maximum allowed speed in km/h for a single/double height gradient
	sint8 max_altitude;			///< Maximum height in tiles above sea level at which this way may be built
	uint8 max_vehicles_on_tile;	///< Maximum number of vehicles permitted on the tile at once. Only used for waterways. Default: 251
	uint32 wear_capacity;		///< The total number of standard axle passes (*10,000 for precision) that this way can take
	uint32 monthly_base_wear;	///< The amount of wear (in the same units as above) as the way experienecs monthly from the weather etc. without taking into account vehicles passing upon it. Default 1/12th of 1/50th of the way's total capacity (i.e., will wear out in 50 years with no traffic) unless a waterway.
	sint64 base_way_only_cost;	///< The cost of upgrading/renewing only the way on the elevated way (without scale factor).
	sint64 way_only_cost;		///< The cost of upgrading/renewing only the way on the elevated way.
	uint8 upgrade_group;		///< The group of elevated ways between which this can be upgraded for the way only cost.

public:
	obj_desc_transport_related_t() :
		obj_desc_timelined_t(),
		base_maintenance(0),
		base_cost(0),
		maintenance(0),
		maintenance_milli(0),
		price(0),
		wtyp(255),
		axle_load(9999),
		topspeed(0),
		topspeed_gradient_1(0),
		topspeed_gradient_2(0),
		base_way_only_cost(0),
		way_only_cost(0)
	{}

	virtual inline sint64 get_base_maintenance() const { return base_maintenance; }

	/**
	 * The scaled monthly cost per tile, rounded to a whole Simucent.
	 * Use this for comparisons and for one-off valuations. Recurring charges
	 * must use get_maintenance_milli() so that the fractional part of every
	 * tile is carried into the player's maintenance total.
	 */
	virtual inline sint64 get_maintenance() const { return maintenance; }

	/**
	 * The exact scaled monthly cost per tile, in thousandths of a Simucent.
	 * The value is base_maintenance * meters_per_tile, so the sum of a
	 * player's per-tile contributions carries the exact fraction of every
	 * tile instead of truncating each one.
	 */
	virtual inline sint64 get_maintenance_milli() const { return maintenance_milli; }

	virtual inline sint64 get_base_price() const { return base_cost; }
	virtual inline sint64 get_value() const { return price; }

	virtual inline sint64 get_base_way_only_cost() const { return base_way_only_cost; }
	virtual inline sint64 get_way_only_cost() const { return way_only_cost; }

	inline uint8 get_upgrade_group() const { return upgrade_group; }

	waytype_t get_waytype() const { return static_cast<waytype_t>(wtyp); }
	waytype_t get_wtyp() const { return get_waytype(); }

	sint32 get_topspeed() const { return topspeed; }
	sint32 get_topspeed_gradient_1() const { return topspeed_gradient_1; }
	sint32 get_topspeed_gradient_2() const { return topspeed_gradient_2; }
	sint8 get_max_altitude() const { return max_altitude; }
	uint8 get_max_vehicles_on_tile() const { return max_vehicles_on_tile; }

	inline uint16 get_axle_load() const { return axle_load; }

	inline uint32 get_wear_capacity() const { return wear_capacity; }

	inline uint32 get_monthly_base_wear() const { return monthly_base_wear; }

	void set_scale(uint16 scale_factor)
	{
		price = set_scale_generic<sint64>(base_cost, scale_factor);
		if (base_cost && !price) price = 1;

		// Keep the exact product so that per-tile truncation does not
		// accumulate over every tile the player owns. get_maintenance() is
		// the rounded value for display and comparison.
		maintenance_milli = (sint64)base_maintenance * (sint64)scale_factor;
		const sint64 maintenance_rounded = maintenance_milli >= 0
			? (maintenance_milli + MAINTENANCE_MILLI_SCALE / 2) / MAINTENANCE_MILLI_SCALE
			: (maintenance_milli - MAINTENANCE_MILLI_SCALE / 2) / MAINTENANCE_MILLI_SCALE;
		maintenance = (sint32)maintenance_rounded;
		if (base_maintenance && !maintenance) maintenance = 1;

		way_only_cost = set_scale_generic<sint64>(base_way_only_cost, scale_factor);
		if (base_way_only_cost && !way_only_cost) way_only_cost = 1;
	}

	void calc_checksum(checksum_t *chk) const;
};

/**
 * Base class for all transport infrastructure.
 */
class obj_desc_transport_infrastructure_t : public obj_desc_transport_related_t {

protected:
	tool_t *builder;  ///< default tool for building

public:

	// Overrides necessary for inflation adjustment to be bespoke per type
	// Note that we do not override maintenance as this is a consolidated figure and needs to be handled in the player object.
	sint64 get_base_price() const OVERRIDE;
	sint64 get_value() const OVERRIDE;
	sint64 get_base_way_only_cost() const OVERRIDE;
	sint64 get_way_only_cost() const OVERRIDE;

	tool_t *get_builder() const {
		return builder;
	}

	void set_builder( tool_t *tool )  {
		builder = tool;
	}
};

#endif
