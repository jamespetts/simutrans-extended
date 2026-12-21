---
status: draft
verified: ex-15 @ 95dcd9caa5, 64-bit capital-price changes, including buildings, ground objects, pier scaling, vehicle fixed and overhaul costs and the tunnel sub-cost and sub-maintenance scaling and inflation adjustment (2026-11-28); maintenance series split (2026-11-29); building staff pak tail and checksum (2026-11-29); direct depot prices (2026-11-29); vehicle max_months_between_overhauls pak tail and checksum @ 25251e5f01 (2026-11-30); multi-mode vehicle extended version 15 and .dat keys (2026-11-30); extended version 16 recharge flag (2026-12-02); extended version 18 work-based fuel fields with the separate fuel air-drag field removed (2026-12-04); extended versions 19 and 20 with the per-mode output ratios, water resistance, cruise altitude and ground fuel distance, MAKEOBJ_VERSION 60.27 (2026-12-04); headquarters depot allowance cross-reference (2026-12-07); per-Traction-Type replenishment and building extended version 11 (2026-12-14); vehicle extended versions 21 and 22, MAKEOBJ_VERSION 60.28 (2026-12-20); vehicle extended version 23 with 32-bit coupling masks, MAKEOBJ_VERSION 60.29 (2026-12-21)
---
# Data, descriptors & pak format

**Covers:** `descriptor/` (including `reader/` and `writer/`), the `makeobj/` pak compiler,
`io/` and `ifc/`, `descriptor/objversion.h`, and the `dataobj/` files that carry descriptor
data (`tabfile.*`, `loadsave.*`, `environment.*`, `settings.*`). Savegame serialisation is
versioned separately: [savegame-versioning](savegame-versioning.md). Translations and
language files are covered by [translations](translations.md).

Money units (the Simucredit and the Simucent) are defined in
[economy-and-passengers](economy-and-passengers.md).

A **pakset** is the collection of `.pak` files, configuration files and texts that supplies
one game's objects. A `.pak` file is the compiled object file produced by `makeobj` from
`.dat` source files.

## Descriptor hierarchy

A **descriptor** is the in-memory record of one pakset object: its name, dates, costs,
capacities and image references. The object reader creates descriptors when it loads `.pak`
files, and the builders keep them in process-global tables that every world in the process
shares [CODE descriptor/obj_desc.h, descriptor/reader/obj_reader.cc].

`obj_desc_t` is the base class. Its derived classes that matter for money are:

- `obj_named_desc_t` adds the name and copyright child nodes;
- `obj_desc_timelined_t` adds `intro_date` and `retire_date`;
- `obj_desc_transport_related_t` adds the money, waytype, speed, axle-load and wear fields;
- `obj_desc_transport_infrastructure_t` adds the default construction tool and overrides the
  price getters so that inflation is applied for the infrastructure price series.

`vehicle_desc_t` derives directly from `obj_desc_transport_related_t`. `way_desc_t`,
`bridge_desc_t`, `tunnel_desc_t`, `way_obj_desc_t`, `roadsign_desc_t` and `pier_desc_t`
derive from `obj_desc_transport_infrastructure_t` [CODE descriptor/obj_base_desc.h,
descriptor/*_desc.h].

Building descriptors use the `buildings` price series for their prices, including every halt
type, station extension and depot. A depot's `cost` sets its construction price directly;
when the `building_desc_t` for a depot omits `cost`, `tool_build_depot_t` falls back to
`settings_t::get_cost_depot_*()` multiplied by `building_desc_t::get_level()`. Depot prices
are not multiplied by `meters_per_tile`: depots are absent from
`hausbauer_t::modifiable_station_buildings`, so `building_desc_t::set_scale()` does not adjust
them. The station, dock, roadstop, air terminal and post office
construction multipliers (`settings_t::get_cost_multiply_*`) also use `buildings`.
`building_desc_t::get_maintenance_milli_nominal()` resolves a descriptor that omits
maintenance (`PRICE_MAGIC`) to the nominal per-level
`settings_t::get_maint_building_nominal()` value. Recurring maintenance is stored as a nominal
total per price series and the month change applies each series once; see
[way-maintenance-accounting](way-maintenance-accounting.md).

## Money storage in descriptors

Each transport descriptor stores two forms of every capital price:

- the **pakset value**, read from the `.pak` file and kept in `base_cost` and
  `base_way_only_cost`;
- the **scaled value** for the current `meters_per_tile`, kept in `price` and
  `way_only_cost` and recomputed by `obj_desc_transport_related_t::set_scale`
  ([scale-factoring](scale-factoring.md)).

All four fields are `sint64`. The signed 64-bit type is required because pakset capital
costs can exceed `SINT32_MAX` (2,147,483,647) and `UINT32_MAX` (4,294,967,295): values that
require the wider field include a 7,608,981,835 freight aircraft and a 3,984,111,893 canal
way.
`sint64` is also the return type of `get_base_price()`, `get_value()`,
`get_base_way_only_cost()` and `get_way_only_cost()` [CODE descriptor/obj_base_desc.h,
descriptor/obj_base_desc.cc].

`vehicle_desc_t` stores every money amount that recurs monthly or is charged at an
overhaul as `sint64`: `base_upgrade_price` and `upgrade_price`,
`base_fixed_cost` and `fixed_cost`, `base_initial_overhaul_cost` and
`initial_overhaul_cost`, and `base_max_overhaul_cost` and `max_overhaul_cost`.
`get_upgrade_price()`, `get_fixed_cost()`, `get_adjusted_monthly_fixed_cost()`,
`get_initial_overhaul_cost()` and `get_max_overhaul_cost()` all return `sint64`.
`vehicle_desc_t::calc_running_cost`, which applies the obsolescence increase to
any of these amounts, also takes and returns `sint64`. The per-kilometre
`running_cost` and `max_running_cost` fields remain `uint16`;
`get_running_cost(const karte_t*)` narrows the result to `uint16` and
`get_max_running_cost(const karte_t*)` narrows it to `uint32` [CODE
descriptor/vehicle_desc.h, descriptor/vehicle_desc.cc]. Vehicle sale value is
`sint64` (`vehicle_t::calc_sale_value`), because it derives from `get_value()`
[CODE vehicle/vehicle.h, vehicle/vehicle.cc].

`set_scale_generic` performs the scaling as `(value * scale_factor + 500) / 1000`, with
signed 64-bit arithmetic for these fields, so the product does not overflow at the known
pakset magnitudes [CODE simtypes.h, descriptor/obj_base_desc.h].

## Pak node structure

A `.pak` file is a tree of **nodes**. Each node has an `obj_node_info_t` header: a four-byte
object type, a two-byte child count and a two-byte data size. A data size of
`LARGE_RECORD_SIZE` (0xFFFF) marks a large node whose real size follows as a four-byte
value. The first two bytes of a versioned node's data are a version stamp: the highest bit
marks the node as versioned, and the next bit (`EX_VER`, 0x4000) marks the Extended format
[CODE descriptor/obj_node_info.h, descriptor/objversion.h, descriptor/writer/obj_node.cc,
descriptor/reader/obj_reader.h].

For an Extended node, the reader removes `EX_VER` and then counts the remaining `0x100`
steps to obtain the **Extended object version**. The writer adds `0x100` per Extended
format revision to the base version stamp. Old paks keep their old Extended version and are
read by the old branches of the reader [CODE descriptor/reader/way_reader.cc,
descriptor/reader/vehicle_reader.cc, descriptor/writer/way_writer.cc,
descriptor/writer/vehicle_writer.cc].

Node data is little-endian on disk. The reader decodes it with `decode_uint8`,
`decode_uint16`, `decode_uint32` and `decode_uint64`; the writer encodes it with the
matching `obj_node_t::write_uint*` methods, which call `endian()` before writing
[CODE descriptor/reader/obj_reader.h, descriptor/writer/obj_node.*, simtypes.h].

## 64-bit money values in the pak formats

Each descriptor pak format in the table keeps its existing fields at their
existing offsets. The full 64-bit money values are appended after the existing
data, so an old reader that ignores the tail still sees the old layout. The old
32-bit money field receives the low 32 bits of the 64-bit value. A pak whose
Extended object version is lower than the row's value loads through the old
branch and never reads the tail [CODE descriptor/writer/*_writer.cc,
descriptor/reader/*_reader.cc].

| Object type | Base version | Extended version | Appended values |
|---|---|---|---|
| Way | 6 | 3 | `price64` at offset 53, `way_only_cost64` at offset 61; node 69 bytes |
| Vehicle | 11 | 23 (15 for multi-mode; 16 with `recharge_from_electrified_way`; 18 with work-based fuel fields; 19 with output ratios, water resistance and cruise altitude; 20 with the ground fuel distance; 21 with the coupling constraint masks; 22 with the per-consist staff map; 23 with 32-bit coupling constraint masks) | `cost64`, `upgrade64`, `fixed_cost64`, `initial_overhaul_cost64` and `max_overhaul_cost64`, then the 16-bit `max_months_between_overhauls`, after the existing data, whose length depends on the vehicle's classes, staff, driver and sound name; extended version 15 then appends the traction-mode table, version 16 appends the one-byte `recharge_from_electrified_way` flag after that table, version 18 appends the per-mode fuel-model fields and the vehicle-wide reference mass and force law, version 19 widens each mode record with the two output ratios and appends `water_resistance` and `cruise_altitude`, version 20 appends `ground_fuel_km_tenths`, version 21 appends the provides, requires and requires-any masks of the front face and then of the rear face as 16-bit values, version 22 appends the per-consist staff map in the encoding of the earlier staff maps, and version 23 appends the six masks as 32-bit values followed by that staff map with a zero count where no per-consist staff is declared. Version 17 held the same fuel tail followed by a 16-bit fuel air-drag override; version 18 removed that field and reads it only to skip a version 17 pak |
| Bridge | 9 | 2 | `price64` at offset 38; node 46 bytes |
| Tunnel | 5 | 4 | `price64`, then the present sub-costs, then the present sub-maintenances, in the flag order described below |
| Way object | 1 | 2 | `price64` at offset 23; node 31 bytes |
| Roads sign | 4 | 3 | `base_cost64` at offset 45, `signal_upgrade_cost64` at offset 53; node 61 bytes |
| Pier | 9 | 4 | `price64` at offset 76; node 84 bytes |
| Building | 9 | 9; 10 when staff is declared; 11 when replenishment Traction Types are declared | `price64` after the existing variable-length layout; version 10 then appends a staff count and `count` pairs of one-byte staff type and four-byte hundredths; version 11 always carries that staff section (with a zero count when no staff is declared) and appends a 16-bit mask of Traction Types that the building can replenish. The node is 82 bytes plus 2 bytes per passenger or job class proportion, plus the staff tail, plus 2 bytes at version 11 |
| Ground object | 1 | 1 | `price64` at offset 16; node 24 bytes |

**Buildings.** `building_writer_t` emits extended version 11 when the descriptor
declares replenishment Traction Types, extended version 10 when it declares staff
without replenishment Traction Types, and extended version 9 otherwise. The
staff tail follows the appended 64-bit `price`: one `uint8` staff-type count,
then for each entry one `uint8` staff type and one `uint32` hundredths of a
person. Version 11 always carries the staff section, with a zero count when no
staff is declared, and appends a `uint16` replenishment Traction Type mask after
it. A mask bit is `1 << engine_type`, using `vehicle_desc_t::engine_t`; zero
means the building does not replenish vehicles. `building_reader_t` reads the
staff tail when the derived extended version is at least 10, reads the mask at
version 11, and rejects a higher version. The staff count is for the whole
building, not per tile. The staff `.dat` keys are `staff[N]` (whole people,
multiplied by 100 by the writer) and `staff_hundredths[N]` (used directly);
`staff_hundredths[N]` takes precedence when both are present for the same type.
The replenishment `.dat` keys are `replenish_type[N]` (an engine type name such
as `bio` or `diesel`, repeated for each list index) and the legacy
`replenish_enable=1` boolean. An explicit `replenish_type[N]` list determines
the mask. A building with `replenish_enable=1` and no list stores every
Traction Type bit, and an older pak with only `FLAG_REPLENISH_ENABLE` is read
with every Traction Type bit set. The writer also sets
`FLAG_REPLENISH_ENABLE` whenever the mask is nonzero, so older engines still
recognise the building as a replenishment facility.
`building_desc_t::calc_checksum` includes the staff map and includes the
replenishment mask when it is nonzero.

The **base version** column is the standard Simutrans object version carried in
the low 11 bits of the version stamp, before `EX_VER` and the Extended steps are
added. The **extended version** column is the number the reader derives after it
strips `EX_VER`, counts the remaining `0x100` steps and subtracts one (see
[Pak node structure](#pak-node-structure)). The pier reader derives the same
number by shifting the masked version stamp right by eight bits. In the
**appended values** column, an offset is measured from the start of the node
data. `price64` is the 64-bit form of `price`, `way_only_cost64` of
`way_only_cost`, `cost64` of `cost`, `upgrade64` of `upgrade_price`,
`fixed_cost64` of `fixed_cost`, `initial_overhaul_cost64` of
`initial_overhaul_cost`, `max_overhaul_cost64` of `max_overhaul_cost`,
`base_cost64` of `base_cost` and `signal_upgrade_cost64` of the
`signal_upgrade_cost` pak key, which the reader stores in `base_way_only_cost`.
The roadsign `cost` and `signal_upgrade_cost` keys are both authored in the
`.dat` credit unit; the writer multiplies both by 100 to store Simucents, and an
absent `signal_upgrade_cost` defaults to the converted `cost`.
The bridge writer emits base version 9 only; base versions 7 and 8 accept
extended version 1 and reject extended version 2, so a bridge with an appended
price is always base version 9.

**Ways.** `way_writer_t` emits base version 6 and extended version 3
(`0x8006 | EX_VER` plus `0x400`). The existing data is 53 bytes; `price64` is
appended at offset 53 and `way_only_cost64` at offset 61, making the node 69
bytes. The old 32-bit `price` (offset 2) and `way_only_cost` (offset 40) fields
remain in place and receive the low 32 bits. `way_reader_t` for extended version
3 reads the old layout, then overwrites `price` and `way_only_cost` from the two
appended `uint64` values [CODE descriptor/writer/way_writer.cc,
descriptor/reader/way_reader.cc].

**Vehicles.** `vehicle_writer_t` emits base version 11 and extended version 14
(`0x800B | EX_VER` plus `0xF00`) for a single-mode vehicle that declares no
mode-specific constraint and none of the version 16 to 20 keys. The existing data ends with the optional sound file name and the
version 12 tail, `cost64` and `upgrade64`. Extended version 13 appends three
signed 64-bit values in this order: `fixed_cost64`,
`initial_overhaul_cost64` and `max_overhaul_cost64`. Extended version 14 then
appends the 16-bit `max_months_between_overhauls`, where zero means that the
descriptor sets no time-based overhaul limit. The offset of the appended data
depends on the vehicle's classes, staff, driver and sound data and is not fixed.
The old 32-bit `fixed_cost`, `initial_overhaul_cost` and `max_overhaul_cost`
fields remain in place and receive the low 32 bits of their 64-bit values; a
vehicle that omits the fixed cost stores zero in the old field, because that
field has no sentinel meaning.

**Multi-mode vehicles.** Extended version 15 (`0x1000` added to the version
stamp) appends a traction-mode table after `max_months_between_overhauls`. The
writer emits extended version 15 when a descriptor declares two or more traction
modes, or a mode-specific constraint on its single mode. Extended version 16
(`0x1100` added to the version stamp) appends a one-byte
`recharge_from_electrified_way` flag after the table; the writer emits version 16
for a descriptor that declares that key, and a single-mode descriptor that does so
also receives a one-record table. Extended version 18 (`0x1300` added to the
version stamp) appends the work-based fuel fields described in
[fuel consumption model](ex-15/fuel-consumption-model.md) after the version 16 flag. The
writer emits version 18 when the descriptor declares any of `fuel_per_kwh`,
`aux_fuel_per_hour`, `regen_braking_percent`, `fuel_ref_weight` or `fuel_model`; it
then always writes the mode table and the recharge
flag, so a single-mode descriptor that declares only a fuel key still has both.
Extended version 19 (`0x1400` added to the version stamp) widens each mode record
with the two output ratios and appends `water_resistance` and `cruise_altitude`
after the fuel tail. Extended version 20 (`0x1500` added to the version stamp)
appends `ground_fuel_km_tenths` after the altitude. A version 20 pak contains the
version 19 tail and all the earlier tails; a version 19 pak contains the version
18 tail. The writer emits version 19 when the descriptor declares any of
`power_output_ratio`, `force_output_ratio`, `water_resistance`,
`cruise_altitude_meters` or `cruise_altitude_feet`, and version 20 when it
declares `ground_fuel_km`. The main body holds the values of mode 0, so a reader
that stops at version 14 sees a coherent single-mode vehicle.

The version 15 tail is one `uint8` mode count followed by one record per mode in
priority order: 27 bytes, or 31 bytes from extended version 19. The record fields
are:

| Field | Size |
|---|---|---|
| `engine_type` | `uint8` |
| `power` | `uint32` |
| `tractive_effort` | `uint16` |
| `gear` | `uint16` |
| `topspeed` | `uint16` |
| `range` | `uint16` |
| `fuel_per_km` | `uint32` |
| `calibration_speed` | `uint32` |
| `cut_off_speed` | `uint32` |
| permissive way constraints | `uint8` |
| prohibitive way constraints | `uint8` |
| `power_output_ratio` (version 19 and later) | `uint16` |
| `force_output_ratio` (version 19 and later) | `uint16` |

The two constraint bytes hold only the mode's own constraints; the general way
constraints remain in the main body. The two output ratios are percentages stored
in 64ths, like `gear`: a value of 100 is written as 64. The version 18 tail is one
9-byte record per mode in priority order: `uint32` `fuel_per_kwh`, `uint32` `aux_fuel_per_hour` and
one `uint8` `regen_braking_percent` (0 to 100). It is followed by one `uint32`
`fuel_ref_weight` in tonnes and one `uint8` `fuel_model` (0 to 5). Version 17
held the same tail followed by one `uint16` fuel air-drag override. Version 18
removed that field: the fuel charge reads the vehicle's existing `air_resistance` drag coefficient, so a
version 17 pak's override is read only to advance the read pointer and is
discarded.

The version 19 tail is one `uint32` `water_resistance` in hundredths of a newton
per metre per second squared, followed by one `uint16` `cruise_altitude` in metres.
The version 20 tail is one `uint16` `ground_fuel_km_tenths`, the taxi and ground
fuel distance in tenths of a kilometre.

`vehicle_reader_t` reads the existing version 14 layout and then the table,
bounds-checks it and calls `dbg->fatal` if it is truncated. For extended version
16 or later it then reads the recharge flag; a version 15 or earlier pak loads
with the flag set to 1. For extended version 17 or later it then reads the
fuel-model tail, rejecting a regenerative share above 100 or a fuel model above
5. For version 19 or later it reads the water resistance and the cruise altitude;
for version 20 it reads the ground fuel distance. The reader rejects an extended
version above 20. `vehicle_desc_t::calc_checksum` includes the mode count, every
per-mode field (including the work-based fuel fields and the two output ratios),
both constraint masks, the recharge flag, the vehicle-wide reference mass and force
law, the water resistance, the cruise altitude and the ground fuel distance.

In the `.dat` source, `engine_type` is a comma-separated list in priority order.
The keys `power`, `tractive_effort`, `gear`, `power_output_ratio`,
`force_output_ratio`, `speed`, `range`, `fuel_per_km`, `calibration_speed`,
`cut_off_speed`, `fuel_per_kwh`, `aux_fuel_per_hour` and
`regen_braking_percent` each hold either one value, which applies to every mode,
or one value per mode. `fuel_per_kwh` is fuel or energy per kilowatt-hour at the
engine or motor output. A non-zero value is used directly at that boundary: the
charge divides the rail work by `gear * power_output_ratio` before applying it. A
zero value with a non-zero `fuel_per_km` derives the specific consumption from
that reference burn through the one resistance force; that reference form is a
vehicle burn at the reference condition and is not converted. There is no charge-method selector. A mode may state one measured form, not
both: makeobj calls `dbg->fatal` when `fuel_per_kwh` and `fuel_per_km` are both non-zero, naming the
object, the mode and the engine type. The engine's `fuel_per_kwh == 1` with `fuel_per_km` path is a
compatibility path for already-compiled old paks, not a form a new build may state.
`aux_fuel_per_hour` is fuel or energy per hour and defaults to zero: a mode whose
pakset declares no rate burns no auxiliary. `regen_braking_percent` is 0 to 100;
makeobj clamps a larger value to 100 and the reader rejects a stored value above
100. `power_output_ratio` and `force_output_ratio` are per-mode percentages
defaulting to 100, stored in 64ths: a value of 100 is written as 64.
`way_constraint_permissive_mode[mode][bit]`
and `way_constraint_prohibitive_mode[mode][bit]` declare mode-specific
constraints. A single-mode descriptor may use `_mode[0]`; the writer then emits
the one-record table. `recharge_from_electrified_way` is a per-vehicle value of 0
or 1, default 1: 1 lets battery and fuel cell modes recharge while the vehicle
runs on electric power, and 0 restricts them to replenishment at a stop or a
depot. `fuel_ref_weight` is the reference gross mass in tonnes for a water or air
vehicle's `fuel_per_km`; zero uses `get_max_loading_weight() / 1000`.
`fuel_model` selects the drag law: 0 by waytype, 1 land, 2 displacement hull, 3
non-displacement hull, 4 aerodynamic and 5 lighter than air.

`water_resistance` is a vehicle key in hundredths of a newton per metre per second
squared, stored as a `uint32`; it is the quadratic drag coefficient of a
displacement hull. `air_resistance` is the corresponding `uint16` in hundredths.
A descriptor may not set both `water_resistance` and a non-zero `air_resistance`;
makeobj calls `dbg->fatal` when both keys are present and non-zero. The
`air_resistance` waytype default does not count as setting the key.

`cruise_altitude_meters` and `cruise_altitude_feet` state the vehicle's typical
cruising altitude. Makeobj stores only metres. A feet value converts exactly as
`(feet * 3048 + 5000) / 10000`, rounded to the nearest metre. When both keys are
present, makeobj accepts them if the converted values agree within one metre and
otherwise calls `dbg->fatal`; the metres value is stored. A negative value, or a
value above 65535 m, is rejected. `ground_fuel_km` is the taxi and ground fuel
distance in kilometres, stored as a `uint16` count of tenths of a kilometre;
makeobj rejects a negative value and a value above 6553.5 km.

`MAKEOBJ_VERSION` is 60.27 for this format.

An absent fixed or initial overhaul cost is stored in the appended field as
`SINT64_MAX_VALUE`. `vehicle_reader_t` for extended version 13 maps an absent
fixed cost to `DEFAULT_FIXED_VEHICLE_MAINTENANCE` (zero) and keeps the initial
cost derived from the 64-bit `base_cost / 5` when the appended initial cost is
absent. An absent maximum overhaul cost is stored as `UINT32_MAX_VALUE`
(4,294,967,295), which the reader assigns unchanged: its 32-bit `65535` "copy
the initial cost" branch is not triggered by that value. The appended field is
authoritative for every real value, so a cost whose low 32 bits equal one of the
old 32-bit sentinels (0xFFFFFFFF for the initial cost, 65535 for the maximum
cost) is still read correctly. The reader bounds-checks the 24-byte version 13
tail and the 2-byte version 14 field, and calls `dbg->fatal` if either is
truncated [CODE descriptor/writer/vehicle_writer.cc,
descriptor/reader/vehicle_reader.cc].

**Tunnels.** The existing tunnel layout is 33 bytes plus a flag-dependent
sequence: the subsea cost and maintenance for flag `0x02`, the subbuilding cost
for `0x04`, the subwaterline cost and maintenance for `0x08`, the subway, depth
and depth-squared costs with the depth limit for `0x10`, the underwater limit for
`0x20` and the length limit for `0x40`. Extended version 3 appends, after that
sequence, the 64-bit `price`, followed by one 8-byte 64-bit value for each of
those groups that is present, in the same order: subsea, subbuilding,
subwaterline, then subway, depth and depth-squared. Extended version 4 then
appends the signed 64-bit `subsea_maintenance` when flag `0x02` is set, followed
by the signed 64-bit `subwaterline_maintenance` when flag `0x08` is set. The
existing 32-bit fields remain and receive the low 32 bits; the reader overwrites
`price`, the six sub-costs and the two sub-maintenances from the appended
values. The version 5 reader accepts extended version 4 and rejects a higher
version [CODE descriptor/writer/tunnel_writer.cc,
descriptor/reader/tunnel_reader.cc].

`tunnel_desc_t::subsea_cost`, `subwaterline_cost` and `subbuilding_cost` are
`uint64`; the value `TUNNEL_SUBCOST_DISALLOWED` (`UINT64_MAX_VALUE`) means that
construction in that situation is not allowed. The old fixed-width
representation of that value is `0xFFFFFFFF`, and the reader maps a 32-bit
`0xFFFFFFFF` to `TUNNEL_SUBCOST_DISALLOWED`. `subway_cost`, `depth_cost` and
`depth2_cost` are `sint64`; `subsea_maintenance` and
`subwaterline_maintenance` are `sint64` too.
`tunnel_builder_t::get_total_cost` returns `sint64` and adds a sub-sea,
sub-building or sub-waterline sub-cost only when the corresponding
`get_subsea_allowed()`, `get_subbuilding_allowed()` or
`get_subwaterline_allowed()` function is true, so a sentinel is never added to a
total [CODE descriptor/tunnel_desc.h, bauer/tunnelbauer.cc, bauer/tunnelbauer.h].

The tunnel sub-costs and sub-maintenances are per-tile amounts authored at
1000 m/tile. `tunnel_builder_t::get_total_cost` passes the live
`meters_per_tile` to `tunnel_desc_t::get_scaled_subsea_cost`,
`get_scaled_subbuilding_cost`, `get_scaled_subwaterline_cost`,
`get_scaled_subway_cost`, `get_scaled_depth_cost` and
`get_scaled_depth2_cost`, each of which applies the same conversion as
`obj_desc_transport_related_t::set_scale` to `base_cost`. The depth and
depth-squared sub-costs are scaled before multiplication by the depth, not
after. Each scaled sub-cost then passes through
`tunnel_builder_t::get_inflation_adjusted_amount`, which applies
`karte_t::get_inflation_adjusted_price` with the `infrastructure` price series
for the live timeline month, matching what
`obj_desc_transport_infrastructure_t::get_value()` does to the base price; the
base `get_value()` is not adjusted a second time.
`tunnel_builder_t::get_total_maintenance` passes `meters_per_tile` to
`tunnel_desc_t::get_subsea_maintenance_milli` and
`get_subwaterline_maintenance_milli`, which multiply the stored amount by the
tile scale, because the base `get_maintenance_milli()` is already
`base_maintenance * meters_per_tile`; both results are in thousandths of a
Simucent ([scale-factoring](scale-factoring.md)) [CODE descriptor/tunnel_desc.h,
bauer/tunnelbauer.cc].

**Buildings.** `building_writer_t` emits base version 9 and extended version 9
(`0x8009 | EX_VER` plus `0xA00`). The existing field layout is unchanged; the
old 32-bit `price` field receives the low 32 bits, and the signed 64-bit price
is appended after `comfort_capacity`, the last field of the existing layout. `building_desc_t::price` and
`building_desc_t::scaled_price` are `sint64`; `maintenance` and
`scaled_maintenance` remain 32-bit and `scaled_maintenance_milli` holds the
exact scaled maintenance. `building_reader_t` for extended version 9 reads the
appended value and overwrites `price`. `building_desc_t::calc_checksum` inputs
the price through `checksum_t::input(sint64)` [CODE
descriptor/writer/building_writer.cc, descriptor/reader/building_reader.cc,
descriptor/building_desc.h, descriptor/building_desc.cc].

The building price has its own sentinel, `PRICE_MAGIC_64`
(`SINT64_MAX_VALUE`), because a legitimate price can equal the 32-bit
`PRICE_MAGIC` (2,147,483,647). `PRICE_MAGIC` remains the sentinel for the 32-bit
maintenance field. A reader that loads a pak whose Extended object version is
lower than 9 maps a 32-bit `PRICE_MAGIC` price to `PRICE_MAGIC_64`; the appended field of an
extended version 9 pak can hold `PRICE_MAGIC` as a real price and is not
mapped. `building_desc_t::get_price()` and
`building_desc_t::get_base_price()` return the sentinel unchanged instead of
applying the timeline price index [CODE
descriptor/building_desc.h, descriptor/building_desc.cc,
descriptor/reader/building_reader.cc].

**Ground objects.** `groundobj_writer_t` emits base version 1 and extended
version 1 (`0x8001 | EX_VER` plus `0x200`). The signed 64-bit removal cost is
appended at offset 16 after the existing 16-byte layout, making the node 24
bytes, and the old 32-bit field receives the low 32 bits.
`groundobj_desc_t::price` and `groundobj_desc_t::get_value()` are `sint64`, and
`groundobj_desc_t::calc_checksum` inputs the price through
`checksum_t::input(sint64)`. A standard version 1 ground object without
`EX_VER` loads through the old branch [CODE
descriptor/writer/groundobj_writer.cc, descriptor/reader/groundobj_reader.cc,
descriptor/groundobj_desc.h].

A value above `UINT32_MAX` cannot be represented in the old 32-bit field, so a
pak that needs such a value requires an engine that reads the appended field. Old
engines therefore misread these new paks; the new engine still loads old paks.

Each reader checks that enough bytes remain in the node before reading the
appended fields and calls `dbg->fatal` if the tail is truncated. A malformed pak
that declares the new extended version without the appended bytes is therefore
rejected with a diagnostic instead of being read past its data
[CODE descriptor/reader/*_reader.cc].

## makeobj integer parsing

`makeobj` reads `.dat` values through `tabfileobj_t`. `tabfileobj_t::get_int` returns a
32-bit `int` via `strtol`, so it cannot represent the large capital costs.
`tabfileobj_t::get_int64` converts through `double` (`atof` + 0.5). The exact helper
`tabfileobj_t::get_int64_exact` parses with `strtoll`, which accepts decimal and
`0x`-prefixed hexadecimal and covers the full `sint64` range. The writers use
`get_int64_exact` for every widened money key: the way `cost` and `way_only_cost`,
the vehicle `cost` and `upgrade_price`/`upgrade_cost`, the bridge `cost`, the
tunnel `cost`, all six sub-costs and the two sub-maintenances, the way object
`cost`, the roads sign `cost` and `signal_upgrade_cost`, the pier `cost`, the
building `cost` and `station_price`, and the ground object `cost` [CODE
dataobj/tabfile.h, dataobj/tabfile.cc, descriptor/writer/*_writer.cc].

## Checksums and versioning

Descriptor checksums feed the widened values through
`checksum_t::input(sint64)` or `checksum_t::input(uint64)`, which hash the low and
high 32-bit halves separately so the byte stream is identical on every
architecture. `obj_desc_transport_related_t::calc_checksum` includes `base_cost`
and `way_only_cost`; `vehicle_desc_t::calc_checksum` includes
`base_upgrade_price`, `base_fixed_cost`, `base_initial_overhaul_cost`,
`base_max_overhaul_cost`, `max_months_between_overhauls`, the traction-mode table,
the two per-mode output ratios, the `recharge_from_electrified_way` flag, the
vehicle-wide fuel reference mass and force law, the water resistance, the cruise
altitude and the ground fuel distance;
`tunnel_desc_t::calc_checksum` includes the six
sub-costs and the two sub-maintenances;
`roadsign_desc_t::calc_checksum` includes `base_way_only_cost`;
`building_desc_t::calc_checksum` includes the building `price`; and
`groundobj_desc_t::calc_checksum` includes the ground-object `price`
[CODE descriptor/obj_base_desc.cc, descriptor/vehicle_desc.cc,
descriptor/tunnel_desc.cc, descriptor/roadsign_desc.h,
descriptor/building_desc.cc, descriptor/groundobj_desc.h, network/checksum.*]. The
pier reader sets `base_cost` from the appended price so that the base-class
checksum covers the pier cost [CODE descriptor/reader/pier_reader.cc]. These
checksum inputs include the widened fields, `max_months_between_overhauls` and the
traction-mode table, so all peers must run the same build. No savegame version changes: descriptors are rebuilt from the pak on load
and are not stored in savegames.

## Tests

`scripts/run-scale-change-test.ps1` runs `tests/scale-change/scenario.nut`, which changes
`meters_per_tile` and asserts that way prices and maintenance, and the `brickarch` pier's
price and maintenance, follow [CODE tests/scale-change/scenario.nut].

`scripts/run-large-price-test.ps1` builds synthetic vehicle, way, bridge, tunnel,
way object, roads sign, pier, building and ground-object descriptors. It checks
the appended 64-bit fields in the compiled pak byte-for-byte, stages the pak into
the installed pakset, and runs `tests/large-price/scenario.nut`, which loads the
descriptors and asserts that their costs are above 2^31. The two vehicle
fixtures also declare fixed and overhaul costs above `SINT32_MAX`, and one of
them declares values above `UINT32_MAX`, so the compiled-pak check covers the
version 13 vehicle cost tail and offsets it by the trailing 2-byte version 14
`max_months_between_overhauls` field. The Squirrel descriptor class does not
expose the vehicle fixed or overhaul costs, so the scenario reads them through the
scenario-only hooks `get_vehicle_fixed_cost_for_testing`,
`get_vehicle_initial_overhaul_cost_for_testing` and
`get_vehicle_max_overhaul_cost_for_testing`, which call the same getters as the
game. Those getters apply timeline inflation and distance scaling, so the
scenario asserts that both vehicles are above 2^31 and that their ratio matches
the pakset values, rather than asserting exact amounts. This checks that the
reader read the version 13 cost tail at the right offsets with the version 14
field appended. The scenario reads the
staged tunnel descriptors through the scenario-only
`get_tunnel_subsea_cost_for_testing`,
`get_tunnel_subsea_maintenance_milli_for_testing`,
`get_tunnel_subwaterline_cost_for_testing` and
`get_tunnel_subwaterline_maintenance_milli_for_testing` hooks, which apply the
same distance conversions as `tunnel_builder_t::get_total_cost` and
`get_total_maintenance` without the timeline price index. It therefore asserts
the tunnel sub-costs and sub-maintenances exactly at 1000 m/tile and asserts
that a 125 -> 120 -> 125 m/tile change scales them and restores them. The
`get_tunnel_subsea_cost_inflated_for_testing` hook additionally applies
`tunnel_builder_t::get_inflation_adjusted_amount`, the same call that
construction makes, so the scenario asserts that the inflation-adjusted
sub-cost exceeds the nominal scaled value at the fixture's timeline month and
follows the same 120/125 ratio [CODE tests/large-price/scenario.nut,
script/api/api_scenario.cc]. The tunnel
fixture sets all four optional sub-cost groups, forbids building beneath a
building in one tunnel so that its appended subbuilding value is
`TUNNEL_SUBCOST_DISALLOWED`, uses a depth-squared cost above `UINT32_MAX`, and
declares subsea and subwaterline maintenance values above `UINT32_MAX`, so the
compiled-pak check covers the extended-version-4 tunnel tail. The building
fixture includes one descriptor that omits `cost`, so the writer
uses `PRICE_MAGIC_64` and the reader must preserve that sentinel; the scenario
asserts that its loaded cost is the 64-bit sentinel. The reader branch that maps
an old pak's 32-bit `PRICE_MAGIC` to `PRICE_MAGIC_64` is not exercised by a
newly written pak. Piers and ground objects have no
Squirrel descriptor class, so their readers are covered by the compiled-pak
check and by the game loading the staged pak. The scenario sets the distance
scale to 1000 m/tile so that the scaled price equals the pakset value before
inflation; because the test fixture uses the timeline, the scenario compares the
ratio of the two costs of each type instead of asserting the exact inflated
values [CODE tests/large-price, scripts/run-large-price-test.ps1].

The multi-mode vehicle format is checked by compiling the whole `New/trains` source tree
and by loading the rebuilt `trains.pak` through `-generate_map`. No automated scenario
asserts the per-mode descriptor values yet.

## Not yet covered here

The settings system (`dataobj/settings.*` and `dataobj/environment.h`), the purpose of
`io/` and `ifc/`, and the full `dataobj/` inventory are outside this article although the
retrieval key for this document also covers them. Their network-sync status is an open
question below. The per-headquarters-level depot allowance is documented in
[headquarters depot allowance](ex-15/headquarters-depot-allowance.md).

## Open questions

- Which settings are network-sync-relevant, and which does the server enforce? Verify before
  changing settings serialisation or defaults.
- `consist_order_t` stores `min_fixed_cost` and `max_fixed_cost` as `uint32` in the
  savegame and the network format, and `vehicle_t::desc_matches_rule` compares them with the
  widened descriptor fixed cost. A vehicle whose fixed cost exceeds `UINT32_MAX`
  (4,294,967,295) is therefore excluded by a rule whose maximum is `UINT32_MAX_VALUE`.
  Whether to widen those serialised bounds is not decided.
- The vehicle writer stores `UINT32_MAX_VALUE` for an absent `max_overhaul_cost`, while
  `vehicle_reader_t` treats a 32-bit `max_overhaul_cost` of `65535` as "copy the initial
  cost". The `65535` branch is unreachable for an absent maximum produced by this writer,
  and an absent maximum keeps 4,294,967,295 as a real maximum. Whether the writer default
  or the reader sentinel is intended has not been decided; the version 13 appended field
  preserves the writer's value.
- The exact `meters_per_tile` and timeline inflation factor of the installed
  pak128.Britain-Ex fixture are not fixed by the test; the large-price scenario therefore
  proves the 64-bit read by the ratio of two descriptors rather than by an absolute
  uninflated equality.
