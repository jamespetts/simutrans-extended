//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//


//
// Test helpers
//
// Returns the headquarters building descriptor for a zero-based building
// level, sorted by headquarters level.
function get_headquarters_desc(level)
{
	local list = building_desc_x.get_building_list(building_desc_x.headquarter)
	list.sort(@(a, b) a.get_headquarter_level() <=> b.get_headquarter_level())
	return list[level]
}


// Builds and upgrades a headquarters until the player's headquarters level is
// at least the requested level, using a site away from the depot test area.
// Returns the headquarters position for remove_headquarters_for_testing.
function build_headquarters_for_testing(pl, level)
{
	local builder = command_x(tool_headquarter)
	local positions = [coord3d(30, 30, 0), coord3d(30, 34, 0), coord3d(34, 30, 0), coord3d(34, 34, 0)]
	local pos = null

	foreach (candidate in positions) {
		if (builder.work(pl, candidate, get_headquarters_desc(0).get_name()) == null) {
			pos = candidate
			break
		}
	}
	ASSERT_TRUE(pos != null)

	for (local current = 1; current < level; ++current) {
		ASSERT_EQUAL(builder.work(pl, pos, get_headquarters_desc(current).get_name()), null)
	}

	ASSERT_EQUAL(pl.get_headquarter_level(), level)
	return pos
}


// Removes a headquarters built by build_headquarters_for_testing.
function remove_headquarters_for_testing(public_pl, pl, pos)
{
	ASSERT_EQUAL(command_x(tool_remover).work(public_pl, tile_x(pos.x, pos.y, pos.z)), null)
	ASSERT_EQUAL(pl.get_headquarter_level(), 0)
}


function make_assertion_str(val)
{
	if (typeof val == "string") {
		return "\"" + val + "\""
	}
	else {
		return "" + val
	}
}


function ASSERT_EQUAL(act, exp)
{
	if (!(act == exp)) {
		local err = ttext("Assertion failed, '{act} == {exp}' was not true")
		err.act = make_assertion_str(act)
		err.exp = make_assertion_str(exp)
		throw err.tostring()
	}
}

function ASSERT_LESS(lhs, rhs)
{
	if (!(lhs < rhs)) {
		local err = ttext("Assertion failed, '{lhs} &lt; {rhs}' was not true")
		err.lhs = make_assertion_str(lhs)
		err.rhs = make_assertion_str(rhs)
		throw err.tostring()
	}
}

function ASSERT_GREATER(lhs, rhs)
{
	if (!(lhs > rhs)) {
		local err = ttext("Assertion failed, '{lhs} &gt; {rhs}' was not true")
		err.lhs = make_assertion_str(lhs)
		err.rhs = make_assertion_str(rhs)
		throw err.tostring()
	}
}

function ASSERT_TRUE(a)
{
	if (!(a == true)) {
		local err = ttext("Assertion failed, '{a}' was not true")
		err.a = make_assertion_str(a)
		throw err.tostring()
	}
}


function ASSERT_FALSE(a)
{
	if (!(a == false)) {
		local err = ttext("Assertion failed, '{a}' was not false")
		err.a = make_assertion_str(a)
		throw err.tostring()
	}
}


// Set player funds (incl. non-cash assets) to some specific amount (in credit-cents)
function SET_PLAYER_FUNDS(pl, amount)
{
	pl.book_cash(amount - pl.get_current_net_wealth())
}


function RESET_ALL_PLAYER_FUNDS()
{
	local default_cash = 33*1000*1000 * 100

	for (local i = 0; i < 8; ++i) {
		local pl = player_x(i)
		if (pl.is_valid()) {
			ASSERT_EQUAL(pl.get_current_maintenance(), 0)
			SET_PLAYER_FUNDS(pl, default_cash)
		}
	}
}


function char_to_dir(ch)
{
	switch (ch) {
	case '.': return dir.none // '.' == dontcare
	case '0': return dir.none
	case '1': return dir.north
	case '2': return dir.east
	case '3': return dir.northeast
	case '4': return dir.south
	case '5': return dir.northsouth
	case '6': return dir.southeast
	case '7': return dir.northsoutheast
	case '8': return dir.west
	case '9': return dir.northwest
	case 'A': return dir.eastwest
	case 'B': return dir.northeastwest
	case 'C': return dir.southwest
	case 'D': return dir.northsouthwest
	case 'E': return dir.southeastwest
	case 'F': return dir.all
	}

	ASSERT_TRUE(false) // should not reach here
}


function ASSERT_WAY_PATTERN(waytype, lefttop, pattern)
{
	local z = lefttop.z

	for (local y = 0; y < pattern.len(); ++y) {
		for (local x = 0; x < pattern[y].len(); ++x) {
			local tile = square_x(lefttop.x + x, lefttop.y + y).get_tile_at_height(z)
			local expected_dir = char_to_dir(pattern[y][x])

			if (tile != null) {
				local actual_dir = 0
				if (waytype != wt_power) {
					actual_dir = tile.get_way_dirs(waytype)
				}
				else {
					// powerlines connect to other powerlines automatically.
					local powerline = tile.find_object(mo_powerline)
					actual_dir = 0

					if (powerline) {
						for (local i = 0; i < 4; ++i) {
							local offset = dir.to_coord(1<<i)
							local nb = square_x(lefttop.x + x + offset.x, lefttop.y + y + offset.y)
							if (nb && nb.is_valid() && nb.get_tile_at_height(z) && nb.get_tile_at_height(z).find_object(mo_powerline)) {
								actual_dir = actual_dir | (1<<i)
							}
						}
					}
				}

				ASSERT_EQUAL(actual_dir, expected_dir)
			}
		}
	}
}


function ASSERT_WAY_PATTERN_MASKED(waytype, lefttop, pattern)
{
	if (waytype == wt_power) {
		ASSERT_WAY_PATTERN(waytype, lefttop, pattern)
		return
	}

	local z = lefttop.z

	for (local y = 0; y < pattern.len(); ++y) {
		for (local x = 0; x < pattern[y].len(); ++x) {
			local tile = square_x(lefttop.x + x, lefttop.y + y).get_tile_at_height(z)
			local expected_dir = char_to_dir(pattern[y][x])

			if (tile != null) {
				local actual_dir = tile.get_way_dirs_masked(waytype)
				ASSERT_EQUAL(actual_dir, expected_dir)
			}
		}
	}
}


function get_depot_by_wt(waytype)
{
	local list = building_desc_x.get_building_list(building_desc_x.depot)

	foreach (building in list) {
		if (building.get_type() == building_desc_x.depot && building.get_waytype() == waytype && building.is_available(world.get_time())) {
			return building
		}
	}

	return null
}
