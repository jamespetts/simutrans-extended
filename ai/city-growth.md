---
status: draft
verified: ex-15 @ 61e6505a46 (2026-11-29); cityrules facts at master @ 206db8379
---
# City growth

**Covers:** the city growth and city border code in `simcity.cc`/`simcity.h`:
`stadt_t::build()`, `stadt_t::step_grow_city()`, `stadt_t::change_size()`,
`stadt_t::reset_city_borders()`, `stadt_t::check_city_tiles()`,
`stadt_t::enlarge_city_borders()`, `stadt_t::can_extend_border_to()`,
`stadt_t::build_city_building()`, `stadt_t::maybe_build_road()`,
`stadt_t::bewerte_loc()`, `stadt_t::bewerte_haus()`,
`stadt_t::check_bau_spezial()`, `stadt_t::check_bau_townhall()`,
`stadt_t::check_bau_factory()`, `stadt_t::cityrules_init()` and
`stadt_t::cityrules_rdwr()`; the pakset `config/cityrules.tab`; the city border state
`stadt_t::lo`/`stadt_t::ur` and the `planquadrat_t::city` pointers. NOT covered here:
passenger/mail generation, player finance and fares -> [economy-and-passengers](economy-and-passengers.md);
factory and goods descriptors, industry density and chain building -> [industry](industry.md);
map, ground and place-finding -> [world-and-ground](world-and-ground.md); building objects
-> [objects](objects.md).

## Terms

- **City border** - the rectangle from `stadt_t::lo` (north-west corner) to `stadt_t::ur`
  (south-east corner). `stadt_t::is_within_city_limits(k)` tests it.
  `stadt_t::check_city_tiles(false)` sets `planquadrat_t::city` for every tile in the
  rectangle; `stadt_t::check_city_tiles(true)` clears the pointer on tiles that belong to
  this city.
- **Growth margin** - the `city_growth_margin` band of tiles outside the city border; see
  [Growth margin](#growth-margin).
- **Cityrules** - the pakset `config/cityrules.tab`. A `<user_dir>/cityrules.tab` overrides
  the pakset copy.
- **House rules** - the `house_N` entries in `cityrules.tab`, evaluated by
  `stadt_t::bewerte_loc()`. The name covers the rules that select residential, commercial
  and industrial city buildings.
- **Candidate sweep** - the loop in `stadt_t::build()` that collects empty nature tiles in
  the city border and the growth margin and evaluates the road and house rules.

## City border

`stadt_t::reset_city_borders()` recomputes `lo`/`ur` as the smallest rectangle containing
every non-headquarters building in `stadt_t::buildings` and `townhall_road`, then calls
`check_city_tiles(true)` and `check_city_tiles(false)` to rebuild the per-tile
`planquadrat_t::city` pointers. It runs after each successful city building, after
building removal, and from `stadt_t::finish_rd()` on load.

`stadt_t::enlarge_city_borders()` adds one full row or column on a randomly chosen side
when `stadt_t::build()` finds no buildable candidate. It refuses a row or column that
would leave the map or enter another city's tiles. `stadt_t::rotate90()` rotates the
rectangle with the map.

`karte_t::get_city()` tests the `lo`/`ur` rectangle. Routing, private cars, vehicles,
depots and signalboxes use the per-tile `planquadrat_t::get_city()` pointer. The
rectangle and the per-tile pointers describe the same area and must stay consistent.

## Growth loop

`stadt_t::change_size(delta, new_town, map_generation)` adds positive growth to
`unsupplied_city_growth` and calls `stadt_t::step_grow_city()`. `step_grow_city()`
processes one citizen per growth step. For each citizen it increments `bev`; while
`bev * 2 > won + arb + 100` (equivalently `homeless + unemployed > 100`), it calls
`stadt_t::build()` up to `num_tries` times (60 for a new town, 30 otherwise). When the
inner loop reaches `num_tries` without success, it sets `failure = true` and skips
`build()` for the remaining citizens in that call. `stadt_t::check_bau_spezial()`,
`stadt_t::check_bau_townhall()` and `stadt_t::check_bau_factory()` run on every growth
step.

Outside the `quick_city_growth=1` path, `stadt_t::build()` attempts renovation first. If
a building was renovated, it returns. Otherwise it runs the candidate sweep; when the
sweep finds no buildable candidate, it calls `stadt_t::enlarge_city_borders()` and
retries, up to four times. The `quick_city_growth=1` path instead samples one tile from
`lo - 1` to `ur`, evaluates the house rules on that tile, and evaluates the road rules
only when the tile is inside the border.

## Cityrules and placement

`stadt_t::cityrules_init()` reads `cityrules.tab`. Each `house_N` or `road_N` rule is
gated at `simrand(8 + distribution_weight) == 0`; a negative weight makes the rule more
likely. A weight of -8 makes the rule guaranteed and consumes no RNG draw (`simrand`
early-returns when `max <= 1`). The legacy `.chance` key is read and
`.distribution_weight` overrides it. `rule_t::rdwr()` and
`stadt_t::cityrules_rdwr()` keep the rule set network-synced.
[CODE master @ 206db8379; EXECUTION-VERIFIED:2026-09-18]

`stadt_t::bewerte_loc()` evaluates the 7x7 rule pattern; `stadt_t::bewerte_haus()` draws
the rule gate; `stadt_t::maybe_build_road()` calls `stadt_t::build_road()`.
`stadt_t::build_city_building()` chooses a residential, commercial or industrial
descriptor with `hausbauer_t::get_residential()`, `get_commercial()` or
`get_industrial()` from the relative scores returned by `stadt_t::bewerte_res_com_ind()`
together with the city's employment and housing wants, builds it with
`hausbauer_t::build()`, adds it with `stadt_t::add_gebaeude_to_stadt()` and calls
`stadt_t::reset_city_borders()`.

## Growth margin

`city_growth_margin` is the number of tiles beyond the city border in which
`stadt_t::build()` may place a building. `stadt_t::cityrules_init()` reads the key from
`cityrules.tab` and clamps it to 0..8; an absent key uses the engine fallback of 0.

A tile in the margin is considered only when `planquadrat_t::get_city()` returns NULL or
this city, and extending the border to it would not overlap another city
(`stadt_t::can_extend_border_to()`). The city evaluates the house rules on that tile but
does not build a road there: `stadt_t::maybe_build_road()` runs only for tiles inside the
border.

When a city building is built outside the border, `stadt_t::build_city_building()` calls
`stadt_t::add_gebaeude_to_stadt()` and `stadt_t::reset_city_borders()`; the border then
includes the new building's tiles. For a building outside the border,
`process_city_street()` runs only on neighbour tiles inside the border, so roads outside
the border keep their type and ownership.

`stadt_t::cityrules_rdwr()` includes the value in network saves from revision 25; earlier
network saves, and single-player saves, use the value from `cityrules.tab`
([savegame-versioning](savegame-versioning.md)).

[CODE ex-15 @ 61e6505a46 (2026-11-29)]

## Savegame and network

`stadt_t::cityrules_rdwr()` saves the cityrules values in network games. The growth margin
is included from save revision 25. `unsupplied_city_growth`, `number_of_cars`,
`outgoing_private_cars`, `private_cars_month` and `incoming_private_cars_month` are saved
in `stadt_t::rdwr()`. The rules for serialised simulation state and network determinism
are in [savegame-versioning](savegame-versioning.md) and
[sync-and-determinism](sync-and-determinism.md).

## Performance hotspots

Map generation is dominated by city growth. The candidate sweep, `stadt_t::bewerte_loc()`,
the rule-gate `simrand()` draws and `stadt_t::reset_city_borders()` are the measured hot
spots. The canonical `-generate_map` case and the full inventory are in
[performance](performance.md). `city_growth_margin` widens the candidate sweep and the
`stadt_t::loc_cache` rectangle by the margin on each side.

## Open questions

- Should `city_growth_margin` default to 3 in the engine, or remain a pakset opt-in with
  the engine fallback of 0?
- Should a city retry `build()` after the `failure` flag is set, so a large manual growth
  does not skip building for its remaining citizens? The public player's Grow City tool
  (`tool_change_city_size_t`) can produce special buildings without normal buildings when
  a city is landlocked [EXECUTION-VERIFIED:2026-11-29 headless test].
- Should the growth area eventually follow the built-up front rather than the `lo`/`ur`
  rectangle? The growth margin is a search band; it does not change the rectangle.
