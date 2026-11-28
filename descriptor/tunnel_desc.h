/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DESCRIPTOR_TUNNEL_DESC_H
#define DESCRIPTOR_TUNNEL_DESC_H


#include "../display/simimg.h"
#include "../simtypes.h"
#include "../dataobj/way_constraints.h"
#include "obj_base_desc.h"
#include "skin_desc.h"
#include "image_array.h"
#include "way_desc.h"

/**
 * The value of tunnel_desc_t::subsea_cost, subwaterline_cost or
 * subbuilding_cost that means construction in that situation is not allowed.
 */
static const uint64 TUNNEL_SUBCOST_DISALLOWED = UINT64_MAX_VALUE;

/*
 * node structure:
 *  0   Name
 *  1   Copyright
 *  2   Image-list Background
 *  3   Image-list Foreground
 *  4   cursor(image 0) and icon (image 1)
 *[ 5   Image-list Background - snow ] (if present)
 *[ 6   Image-list Foreground - snow ] (if present)
 *[ 7 (or 5 if no snow image) underground way ] (if present)
 */
class tunnel_desc_t : public obj_desc_transport_infrastructure_t {
	friend class tunnel_reader_t;
	friend class tunnel_builder_t; // to convert the old tunnels to new ones

private:
	static int slope_indices[81];

	/* number of seasons (0 = none, 1 = no snow/snow)
	*/
	sint8 number_of_seasons;

	/*Way constraints for, e.g., loading gauges, types of electrification, etc.
	* @author: jamespetts*/
	way_constraints_of_way_t way_constraints;

	/* has underground way image ? (0 = no, 1 = old type way, 2 = underground tunnel images, 3 = both)  [way parameter]
	*/
	uint8 has_way;

	/* Has broad portals?
	 */
	uint8 broad_portals;

	bool is_half_height;
	uint64 subsea_cost; ///< TUNNEL_SUBCOST_DISALLOWED if subsea construction is not allowed
	sint64 subsea_maintenance; ///< pakset monthly maintenance per tile at 1000 m/tile
	uint64 subwaterline_cost; ///< TUNNEL_SUBCOST_DISALLOWED if construction below the waterline is not allowed
	sint64 subwaterline_maintenance; ///< pakset monthly maintenance per tile at 1000 m/tile
	uint64 subbuilding_cost; ///< TUNNEL_SUBCOST_DISALLOWED if construction beneath a building is not allowed
	sint64 subway_cost;
	sint64 depth_cost;
	sint64 depth2_cost;
	uint8 depth_limit;
	uint8 underwater_limit;
	uint16 length_limit;
public:

	/*
	* Nodes:
	* Data (0),
	* way (1),
	* back portal images (normal) (2),
	* front portal images (normal) (3),
	* cursor images (4),
	* back portal images (snow) (5),
	* front portal images (snow) (6),
	* back underground flat (7),
	* back underground slope (8),
	* back underground diagonal (9),
	* front underground flat (10),
	* front underground slope (11),
	* front underground diagonal (12).
	*/

	const image_t *get_background(slope_t::type slope, uint8 season, uint8 type ) const
	{
	  const uint8 n = season && number_of_seasons == 1 ? 5 : 2;
		return get_child<image_list_t>(n)->get_image(slope_indices[slope] + 4 * type);
	}

	image_id get_background_id(slope_t::type slope, uint8 season, uint8 type ) const
	{
		const image_t *desc = get_background(slope, season, type );
		return desc != NULL ? desc->get_id() : IMG_EMPTY;
	}

	const image_t *get_foreground(slope_t::type slope, uint8 season, uint8 type ) const
	{
	  const uint8 n = season && number_of_seasons == 1 ? 6 : 3;
		return get_child<image_list_t>(n)->get_image(slope_indices[slope] + 4 * type);
	}

	image_id get_foreground_id(slope_t::type slope, uint8 season, uint8 type) const
	{
		const image_t *desc = get_foreground(slope, season, type );
		return desc != NULL ? desc->get_id() : IMG_EMPTY;
	}

	image_id get_underground_background_id(ribi_t::ribi ribi, slope_t::type slope) const
	{
		return slope == slope_t::flat ? get_child<image_list_t>(7)->get_image_id(ribi) : get_slope_image_nr(slope, false);
	}

	image_id get_underground_foreground_id(ribi_t::ribi ribi, slope_t::type slope) const
	{
		return slope == slope_t::flat ? get_child<image_list_t>(10)->get_image_id(ribi) : get_slope_image_nr(slope, true);
	}

	image_id get_diagonal_image_id(ribi_t::ribi ribi, bool front) const
	{
		const uint16 n = front ? 12 : 9;
		return get_child<image_list_t>(n)->get_image_id(ribi / 3 - 1);
	}

private:

	image_id get_slope_image_nr(slope_t::type slope,  bool front) const
	{
		int const n = front ? 11 : 8;

		if(slope_indices[n] < 0)
		{
			return IMG_EMPTY;
		}

		int nr;
		switch (slope)
		{
		case 4:
			nr = 0;
			break;
		case 12:
			nr = 1;
			break;
		case 28:
			nr = 2;
			break;
		case 36:
			nr = 3;
			break;
		case 8:
			nr = 4;
			break;
		case 24:
			nr = 5;
			break;
		case 56:
			nr = 6;
			break;
		case 72:
			nr = 7;
			break;
		default:
			return IMG_EMPTY;
		}

		image_id slope_img = get_child<image_list_t>(n)->get_image_id(nr);

		if (nr > 3 && slope_img == IMG_EMPTY  &&  get_child<image_list_t>(n)->get_count() <= 4)
		{
			// hack for old ways without double height images to use single slope images for both
			nr -= 4;
			slope_img = get_child<image_list_t>(n)->get_image_id(nr);
		}
		return slope_img;
	}

public:

	skin_desc_t const* get_cursor() const { return get_child<skin_desc_t>(4); }

	waytype_t get_finance_waytype() const;

	uint32  get_max_axle_load() const { return axle_load; }

	inline bool get_has_way() const { return has_way == 1 || has_way == 3; }

	inline bool has_tunnel_internal_images() const { return has_way == 2 || has_way == 3;  }

	bool get_is_half_height() const {return is_half_height;}

	/*
	 * The sub-costs and sub-maintenances below are stored as the pakset
	 * per-tile amounts, authored at 1000 m/tile. The get_*_cost and
	 * get_*_maintenance getters return those stored amounts. The
	 * get_scaled_*_cost and get_*_maintenance_milli functions convert them
	 * for the tile scale in use, with the same conversions that
	 * obj_desc_transport_related_t::set_scale applies to base_cost and
	 * base_maintenance.
	 */

	bool get_subsea_allowed() const {return subsea_cost!=TUNNEL_SUBCOST_DISALLOWED;}
	uint64 get_subsea_cost() const {return subsea_cost;}
	sint64 get_subsea_maintenance() const {return subsea_maintenance;}

	/**
	 * The subsea construction cost per tile at @p meters_per_tile.
	 * Check get_subsea_allowed() first: a disallowed subsea cost has no
	 * scaled value.
	 */
	sint64 get_scaled_subsea_cost(uint16 meters_per_tile) const
	{
		return set_scale_generic<sint64>((sint64)subsea_cost, meters_per_tile);
	}

	/**
	 * The subsea monthly maintenance per tile at @p meters_per_tile, in
	 * thousandths of a Simucent.
	 */
	sint64 get_subsea_maintenance_milli(uint16 meters_per_tile) const
	{
		return subsea_maintenance * (sint64)meters_per_tile;
	}

	bool get_subwaterline_allowed() const {return subwaterline_cost!=TUNNEL_SUBCOST_DISALLOWED;}
	uint64 get_subwaterline_cost() const {return subwaterline_cost;}
	sint64 get_subwaterline_maintenance() const {return subwaterline_maintenance;}

	/**
	 * The sub-waterline construction cost per tile at @p meters_per_tile.
	 * Check get_subwaterline_allowed() first: a disallowed sub-waterline
	 * cost has no scaled value.
	 */
	sint64 get_scaled_subwaterline_cost(uint16 meters_per_tile) const
	{
		return set_scale_generic<sint64>((sint64)subwaterline_cost, meters_per_tile);
	}

	/**
	 * The sub-waterline monthly maintenance per tile at @p meters_per_tile,
	 * in thousandths of a Simucent.
	 */
	sint64 get_subwaterline_maintenance_milli(uint16 meters_per_tile) const
	{
		return subwaterline_maintenance * (sint64)meters_per_tile;
	}

	bool get_subbuilding_allowed() const {return subbuilding_cost!=TUNNEL_SUBCOST_DISALLOWED;}
	uint64 get_subbuilding_cost() const {return subbuilding_cost;}

	/**
	 * The sub-building construction cost per tile at @p meters_per_tile.
	 * Check get_subbuilding_allowed() first: a disallowed sub-building cost
	 * has no scaled value.
	 */
	sint64 get_scaled_subbuilding_cost(uint16 meters_per_tile) const
	{
		return set_scale_generic<sint64>((sint64)subbuilding_cost, meters_per_tile);
	}

	sint64 get_subway_cost() const {return subway_cost;}

	/**
	 * The sub-way construction cost per tile at @p meters_per_tile.
	 */
	sint64 get_scaled_subway_cost(uint16 meters_per_tile) const
	{
		return set_scale_generic<sint64>(subway_cost, meters_per_tile);
	}

	sint64 get_depth_cost() const {return depth_cost;}

	/**
	 * The construction cost of one tile of depth at @p meters_per_tile.
	 * The caller multiplies this by the depth.
	 */
	sint64 get_scaled_depth_cost(uint16 meters_per_tile) const
	{
		return set_scale_generic<sint64>(depth_cost, meters_per_tile);
	}

	sint64 get_depth2_cost() const {return depth2_cost;}

	/**
	 * The construction cost of one tile of depth squared at
	 * @p meters_per_tile. The caller multiplies this by the square of the
	 * depth.
	 */
	sint64 get_scaled_depth2_cost(uint16 meters_per_tile) const
	{
		return set_scale_generic<sint64>(depth2_cost, meters_per_tile);
	}
	uint8 get_depth_limit() const {return depth_limit;}
	uint8 get_underwater_limit() const {return underwater_limit;}
	uint16 get_length_limit() const {return length_limit;}

	bool check_way_slope(slope_t::type slope) const;

	/* Way constraints: determines whether vehicles
	 * can travel on this way. This method decodes
	 * the byte into bool values. See here for
	 * information on bitwise operations:
	 * http://www.cprogramming.com/tutorial/bitwise_operators.html
	 * @author: jamespetts
	 * */
	const way_constraints_of_way_t& get_way_constraints() const { return way_constraints; }
	void set_way_constraints(const way_constraints_of_way_t& value) { way_constraints = value; }

	const way_desc_t *get_way_desc() const
	{
		if(get_has_way())
		{
			return get_child<way_desc_t>(5 + number_of_seasons * 2);
		}
		return NULL;
	}

	bool has_broad_portals() const { return (broad_portals != 0); }

	void calc_checksum(checksum_t *chk) const;
};

#endif
