---
status: draft
verified: ex-15 @ 2a60e66159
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
roadsigns, stations, depots and vehicles) are process-global tables: the object reader that
loads the pak files creates them once, and every world in the process shares them. Each such
descriptor stores the pakset value in `base_cost`, `base_maintenance` and
`base_way_only_cost`, and the value for the current `meters_per_tile` in `price`,
`maintenance` and `way_only_cost` [CODE descriptor/obj_base_desc.h:116-150, 2a60e66159].
`obj_desc_transport_related_t::set_scale` recomputes the scaled fields from the base fields,
so calling it repeatedly with the same factor does not change them. Industry descriptors are
also process-global and scale their distance caps in `factory_desc_t::set_scale`; goods
descriptors have no scaled fields (`goods_desc_t::set_scale` is empty).

`karte_t::set_scale` (simworld.cc) passes `settings_t::get_meters_per_tile()` to every such
table, to `settings_t`'s scale-derived reverse times, and to the staff salary table
[CODE simworld.cc:3519, 2a60e66159]. It runs from the `karte_t` constructor, from
`karte_t::init` after the new world's settings are assigned, from `karte_t::rdwr_gamestate`
after the save's settings and the load-time simuconf overrides, and from
`settings_t::set_meters_per_tile` when the changed object is the live world's settings (the
world currently loaded in the process) [CODE simworld.cc:1565,9251;
dataobj/settings.cc:3828, 2a60e66159]. The last path also covers the settings window's
"Simuconf.tab" and "Default.sve" buttons, which replace the live settings in place, and the
window's close action [CODE gui/settings_frame.cc:159,185, 2a60e66159].

The salary table is the only value that `karte_t::set_scale` converts in place from its
current value instead of from a stored base value. `karte_t::set_scale` therefore records
the factor it last used and converts salaries only when the factor changes; repeated calls
at the same factor leave them alone [CODE simworld.cc:3598-3620, 2a60e66159].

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
[CODE tests/scale-change/scenario.nut, 2a60e66159]. Run it with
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

- Real-time month duration at default settings: the user states 6:24 per month
  [RECOLLECTION:2026-09-23], while a source comment implies 3:12 for the same values
  [CODE simworld.h:1549-1553] and another ties month duration to `2^bits_per_month` ms
  [CODE simutrans/config/simuconf.tab:1119-1120]. These cannot all be correct; the discrepancy
  is untriaged.
- Whether any per-month datum bypasses `calc_adjusted_monthly_figure` (and is therefore
  fixed-rate regardless of these settings) was not enumerated.
