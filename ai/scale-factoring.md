---
status: draft
verified: ex-15 @ 2a60e66159 plus working-tree maintenance precision, 64-bit capital-price changes, pier scaling and tunnel sub-cost and sub-maintenance scaling and inflation adjustment (2026-11-28); maintenance series split (2026-11-29); building staff uses the salary table (2026-11-29); subsea maintenance tooltip lines (2026-12-07); salary conversion removed and salary scaling documented as calc_adjusted_monthly_figure only @ ex-15 3ef76abeb4 (2026-12-13)
---
# Scale factoring (months and tiles)

**Covers:** `karte_t::calc_adjusted_monthly_figure` and `karte_t::scale_for_distance_only`
(simworld.h); `ticks_per_world_month` / `ticks_per_world_month_shift` (simworld.h, simworld.cc);
the `settings_t` scale keys `meters_per_tile`, `bits_per_month`, `base_meters_per_tile`,
`base_bits_per_month` (dataobj/settings.*) and their simuconf.tab parsing order (simmain.cc).
Applies to every quantity the pakset defines per month or per tile: industry production and
consumption, passenger/mail/visitor demand, fixed maintenance, fares.

## Mechanism

Pakset quantities are authored "per month" against an assumed base scale. The engine converts
each nominal figure to the actual game scale at use time, via two independent ratios
[CODE simworld.h:1557-1580]:

- month-length ratio: `2^(ticks_per_world_month_shift - base_bits_per_month)` (left shift for a
  longer actual month, right shift for a shorter one);
- tile-distance ratio: `base_meters_per_tile / meters_per_tile`.

`adjusted = nominal × month-length ratio ÷ distance ratio`. The factor is uniform across all
per-month quantities, so *ratios between* per-month quantities (e.g. a factory's consumption vs
its supplier's output) are invariant to these settings; only absolute magnitudes change [CODE].

`ticks_per_world_month_shift` is set from `settings.get_bits_per_month()` when a world is
created or loaded [CODE simworld.cc:1491,8932]. `scale_for_distance_only` applies the distance
ratio alone (e.g. where a quantity is per tile, not per month) [CODE simworld.h:1582-1612].

## Descriptor scaling

Transport infrastructure and vehicle descriptors (ways, bridges, tunnels, way objects,
roadsigns, piers, stations, depots and vehicles) are process-global tables: the object
reader that loads the pak files creates them once, and every world in the process shares
them. Each such descriptor stores the pakset value in `base_cost`, `base_maintenance` and
`base_way_only_cost`, and the value for the current `meters_per_tile` in `price`,
`maintenance` and `way_only_cost` [CODE descriptor/obj_base_desc.h:116-150, 2a60e66159].
`base_cost`, `price`, `base_way_only_cost` and `way_only_cost` are `sint64`
([data-and-pak](data-and-pak.md)). `obj_desc_transport_related_t::set_scale` recomputes
the scaled fields from the base fields,
so calling it repeatedly with the same factor does not change them. Industry descriptors are
also process-global and scale their distance caps in `factory_desc_t::set_scale`; goods
descriptors have no scaled fields (`goods_desc_t::set_scale` is empty).

`set_scale_generic` rounds each scaled value to the nearest unit (halves round up) instead of
truncating it. Maintenance is additionally kept at exact fixed-point precision: the descriptor
stores `base_maintenance * meters_per_tile` in `maintenance_milli`, in thousandths of the
money unit (the Simucent), and `get_maintenance_milli()` returns it. A per-tile
maintenance such as 62.5 Simucents cannot be represented as a whole unit, so truncating it
would undercharge every tile the player owns. `get_maintenance()` returns the rounded whole-unit
value for comparisons, heuristics and one-off valuations. Every path that books a descriptor's
recurring maintenance uses `get_maintenance_milli()`; contributions that come from settings are
multiplied by 1000 when booked. The monthly charge divides the player's total by 1000 once,
after the month-length and inflation adjustments
[CODE descriptor/obj_base_desc.h, descriptor/building_desc.h, player/finance.cc].
Building descriptors follow the same rule in `scaled_maintenance_milli` and
`building_desc_t::get_maintenance_milli()` [CODE descriptor/building_desc.h].
`building_desc_t::get_maintenance_milli_nominal()` additionally resolves the `PRICE_MAGIC`
case to the nominal per-level `settings_t::get_maint_building_nominal()` value, so every
building caller receives the amount before the `buildings` index is applied.

`finance_t::maintenance[]` stores the nominal total separately for `MS_BUILDINGS` and
`MS_INFRASTRUCTURE`. `finance_t::get_maintenance_with_bits()` applies the month-length
adjustment to each series, applies `buildings` to the buildings total and `infrastructure` to
the infrastructure total, adds the two adjusted totals, and divides by 1000 once. The series
assignment is documented in [way-maintenance-accounting](way-maintenance-accounting.md).
[CODE player/finance.cc]

Tunnel descriptors also carry per-tile sub-costs and subsea and subwaterline
sub-maintenances whose pakset values are authored at 1000 m/tile. These are not
part of the base and scaled pair that `set_scale` recomputes:
`tunnel_builder_t::get_total_cost` and `tunnel_builder_t::get_total_maintenance`
pass the live `meters_per_tile` to
`tunnel_desc_t::get_scaled_subsea_cost`, `get_scaled_subbuilding_cost`,
`get_scaled_subwaterline_cost`, `get_scaled_subway_cost`,
`get_scaled_depth_cost`, `get_scaled_depth2_cost`,
`get_subsea_maintenance_milli` and `get_subwaterline_maintenance_milli`. The
`get_scaled_*_cost` functions apply `set_scale_generic`, and the
`get_*_maintenance_milli` functions multiply the stored amount by
`meters_per_tile`, so their results are in thousandths of a Simucent like
`get_maintenance_milli()` [CODE descriptor/tunnel_desc.h, bauer/tunnelbauer.cc].

Construction then passes each scaled sub-cost through
`tunnel_builder_t::get_inflation_adjusted_amount`, which applies
`karte_t::get_inflation_adjusted_price` with the `infrastructure` price series
for the live timeline month. This is the series that
`obj_desc_transport_infrastructure_t::get_value()` applies to the base price, so
the sub-costs are scaled and then inflation-adjusted in the same order as the
base price. The tunnel build tooltip (`tool_build_tunnel_t::get_tooltip` in
`simtool.cc`) shows per-kilometre figures: because a pakset per-tile amount at
1000 m/tile is a per-kilometre amount, it passes the raw pakset sub-cost, and
the sub-maintenance after `calc_adjusted_monthly_figure`, through the same
function, so the tooltip uses the same series without the per-tile distance
scaling that construction applies [CODE bauer/tunnelbauer.h, bauer/tunnelbauer.cc,
simtool.cc]. The structured `tool_build_tunnel_t::build_tooltip` uses the same
per-kilometre conversion for its `Subsea maintenance` line, and the tunnel drag
estimate sums `tunnel_builder_t::get_total_maintenance()` over the route;
[gui](gui.md#tooltips) describes the tooltip layout.

`karte_t::set_scale` (simworld.cc) passes `settings_t::get_meters_per_tile()` to every such
table, including `pier_builder_t::set_scale`, which iterates the private
`pier_builder_t::desc_table`; it also updates `settings_t`'s scale-derived reverse times
[CODE simworld.cc:3519, 2a60e66159 plus working-tree pier scaling]. It runs from the
`karte_t` constructor, from
`karte_t::init` after the new world's settings are assigned, from `karte_t::rdwr_gamestate`
after the save's settings and the load-time simuconf overrides, and from
`settings_t::set_meters_per_tile` when the changed object is the live world's settings (the
world currently loaded in the process) [CODE simworld.cc:1565,9251;
dataobj/settings.cc:3828, 2a60e66159]. The last path also covers the settings window's
"Simuconf.tab" and "Default.sve" buttons, which replace the live settings in place, and the
window's close action [CODE gui/settings_frame.cc:159,185, 2a60e66159].

`karte_t::set_scale` does not convert the salary table. `karte_t::salaries` stores the
monthly Simucents defined in `simutrans/pak128.Britain-Ex/config/staff.tab`; each salary
consumer applies `karte_t::calc_adjusted_monthly_figure` once to convert a stored salary
to a monthly charge. Vehicle staff use `convoi_t::get_salaries`; building staff use
`finance_t::get_staff_costs_with_bits`. Building headcounts are not scaled because they
are counts rather than prices [CODE ex-15 @ 3ef76abeb4;
simutrans/pak128.Britain-Ex/config/staff.tab header, 2026-12-13].

The engine's start-up search for a demo game (`simu_main`, section "search for demo games")
loads `env_t::data_dir + env_t::objfilename + "demo.sve"` before the main menu
[CODE simmain.cc:1500-1512]. That save carries its own `meters_per_tile`, which need not
equal the pakset's `simuconf.tab` value; pak128.Britain-Ex's bundled `demo.sve` stores
120 m/tile while its simuconf sets 125. Starting a new game afterwards uses
`env_t::default_settings`, so the two scales can differ. The `karte_t::init` call to
`karte_t::set_scale` is what makes the new game's descriptors follow the new settings.

The scenario test `tests/scale-change/scenario.nut` uses the scenario-only
`set_meters_per_tile_for_testing` hook to change a 125 m/tile world to 120 and back, and
asserts that the prices and maintenance of the pakset's `wssri` (Steel track 95lb/yard) and
`wssr_light` (Steel track 70lb/yard) ways follow in both directions
[CODE tests/scale-change/scenario.nut]. Piers have no Squirrel descriptor class, so the
scenario reads the pakset's `brickarch` pier through the scenario-only
`get_pier_price_for_testing` and `get_pier_maintenance_milli_for_testing` hooks and asserts
that its price and monthly maintenance follow the same 125 -> 120 -> 125 m/tile change and
that the maintenance is non-zero [CODE script/api/api_scenario.cc]. The large-price test
stages tunnel descriptors whose sub-costs and sub-maintenances are known, including
values above `UINT32_MAX`; its scenario `tests/large-price/scenario.nut` reads them
through the scenario-only `get_tunnel_subsea_cost_for_testing`,
`get_tunnel_subsea_maintenance_milli_for_testing`,
`get_tunnel_subwaterline_cost_for_testing` and
`get_tunnel_subwaterline_maintenance_milli_for_testing` hooks and asserts the same
125 -> 120 -> 125 m/tile change [CODE tests/large-price/scenario.nut,
script/api/api_scenario.cc]. The `get_tunnel_subsea_cost_inflated_for_testing`
hook applies `tunnel_builder_t::get_inflation_adjusted_amount`, so the scenario
also asserts that the booked sub-cost exceeds the nominal scaled value and keeps
the 120/125 ratio. The scale-change scenario then
builds eight `wssri` tiles, which is one kilometre at 125 m/tile, and asserts that the
player's monthly maintenance accumulator equals the descriptor's per-kilometre figure. The
scenario-only `player.get_current_maintenance_unadjusted()` returns the accumulator after
the month-length and distance adjustments but before inflation, so the assertion does not
depend on the price index [CODE script/api/api_player.cc, player/finance.cc]. Run it with
`scripts/run-scale-change-test.ps1`.

## The figures are pakset/user settings, not code constants

The engine hard-codes only defaults, and every one of them is a simuconf.tab key. Parse order:
game `config/simuconf.tab` → pakset `config/simuconf.tab` → user `simuconf.tab` → addons
(later files win) [CODE simmain.cc:1163-1229].

| Key | Engine default | Meaning |
|---|---|---|
| `base_meters_per_tile` | 1000 | tile size the nominal figures were authored against |
| `base_bits_per_month` | 18 | month length the nominal figures were authored against |
| `meters_per_tile` | 1000 | actual distance scale |
| `bits_per_month` | 20 | actual month length |

[CODE dataobj/settings.cc:104-108; single-value parse sites dataobj/settings.cc:2004-2015,2532]

Authoring guidance in the simuconf comments: 1000/18 corresponds to the Simutrans-Standard base
scale; `base_meters_per_tile = 7500` makes a month equivalent to a 24-hour day for calibration
purposes [CODE simutrans/config/simuconf.tab:119-126].

Example of pakset-specific values: pak128.Britain-Ex's own config sets `meters_per_tile = 125`
and `bits_per_month = 22`, i.e. that pakset's nominal figures are converted with a ×8 distance
factor and a longer month than the engine default [CODE
simutrans/pak128.Britain-Ex/config/simuconf.tab:237,891]. These values belong to that pakset's
config and can change; only the mechanism is engine behaviour.

## Consequence for calibration

Because the factor is uniform, changing these settings rescales absolute magnitudes but cannot
fix relative imbalances within a chain (e.g. a processor too small for its consumer). Any
real-life calibration review (throughput per citizen, land use, etc.) must reference the
pakset's actual settings, and any *relative* calibration verdict is scale-setting independent.

## Open questions

- `karte_t::calc_adjusted_monthly_figure` computes its distance adjustment as the integer
  quotient `base_meters_per_tile / meters_per_tile`, so the conversion is approximate whenever
  the base tile size is not an exact multiple of the current tile size (for example 1000 / 120
  is 8 rather than 8.333). The descriptor scaling in `set_scale` does not have this limitation
  because it multiplies by `meters_per_tile` and divides by 1000. Whether the adjustment should
  be changed to the exact ratio, which would alter every per-month quantity at such scales, is
  not decided. [CODE simworld.h]
- Real-time month duration at default settings: the user states 6:24 per month
  [RECOLLECTION:2026-09-23], while a source comment implies 3:12 for the same values
  [CODE simworld.h:1549-1553] and another ties month duration to `2^bits_per_month` ms
  [CODE simutrans/config/simuconf.tab:1119-1120]. These cannot all be correct; the discrepancy
  is untriaged.
- Whether any per-month datum bypasses `calc_adjusted_monthly_figure` (and is therefore
  fixed-rate regardless of these settings) was not enumerated.
