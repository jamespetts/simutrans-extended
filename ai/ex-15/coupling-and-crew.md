---
status: draft
verified: none
---
# Coupling constraints and per-consist staff

**Covers:** `dataobj/coupling_constraints.h`, the coupling and staff members and pairing predicates
of `descriptor/vehicle_desc.{h,cc}`, `descriptor/reader/vehicle_reader.cc`,
`descriptor/writer/vehicle_writer.cc`, the pairing and staff code in `simconvoi.{h,cc}` and
`simtool.cc`, the category name and glyph lookups in `simworld.{h,cc}` and `simskin.{h,cc}`, and
the windows listed under [Display](#display).
Parent: [ex-15](../ex-15.md). Current mechanisms: [vehicles-and-convoys](../vehicles-and-convoys.md),
[economy-and-vehicles](economy-and-vehicles.md#staff-costs--implemented), [gui](../gui.md).

The engine mechanisms and every window listed under [Display](#display) are implemented, and the
help pages describe them. The coupling and crew regression test exercises the descriptor tails,
the pairing rule and the crew rules with a synthetic test pak.

## Terms

- **Coupling face**: one end of a vehicle as declared in its `.dat` file. The *front face* is the
  `constraint[prev]` side and the *rear face* is the `constraint[next]` side.
- **Legacy partner list**: the vehicles named by `constraint[prev][N]` and `constraint[next][N]`.
  makeobj writes them as child descriptors, counted by `vehicle_desc_t::leader_count` and
  `vehicle_desc_t::trailer_count`.
- **Declared face**: a coupling face that has a legacy partner list. `none` counts, because makeobj
  stores it as a list of one null entry; `any` does not, because it says only that the face must
  have a neighbour.
- **Coupling category**: a number naming a piece of equipment or an interface that a face may
  provide or require. The pakset chooses the numbers and their meaning.
- **Meeting faces**: the two coupling faces physically in contact between two neighbouring vehicles.
  A vehicle that stands turned round in a consist (`vehicle_t::is_reversed()`) presents its other
  face to each neighbour.
- **Per-consist staff type**: a staff type for which a consist needs the largest number declared by
  any one of its vehicles rather than the sum over its vehicles.
- **Leading vehicle of a multiple-working type**: the vehicle nearest the front of the consist
  whose `vehicle_desc_t::multiple_working_type` equals that type. The other vehicles of the same
  type are worked from it.
- **Headcount**: the number of persons of one staff type that a consist pays.

## Way constraints, the model for coupling categories

`way_constraints_t` (`dataobj/way_constraints.h`) holds two eight-bit masks, `permissive` and
`prohibitive`. A vehicle's permissive bit means that the way must have that category; a way's
prohibitive bit means that the vehicle must have it. `missing_way_constraints_t` computes the bits
that fail and `check_next_tile()` returns true when none fail. makeobj reads
`way_constraint_permissive[N]` and `way_constraint_prohibitive[N]`, where the value is the category
number and `N` is only a slot, and writes one byte per mask. A value of 8 or more is ignored.
`[CODE]`

## Coupling constraints

### Data

`coupling_constraints_t` (`dataobj/coupling_constraints.h`) is a mask class shaped like
`way_constraints_t`, with three 32-bit masks per face: `provides` (categories the face
offers), `requires` (categories the neighbouring face must all have) and `requires_any` (categories
of which the neighbouring face must have at least one). Bit n names category n, for n from 0 to 31.
`get_unmet_requires()` and `get_unmet_requires_any()` return what a face requires of another face
and the other face does not provide. `missing_coupling_constraints_t` holds what is outstanding in
both directions for a pair of faces, and `check_next_vehicle()` returns true when nothing is
outstanding. `vehicle_desc_t` holds one `coupling_constraints_t` per coupling face and returns them
from `get_front_coupling_constraints()` and `get_rear_coupling_constraints()`;
`has_coupling_constraints()` reports whether either face declares a category. `[CODE]`

### The pairing rule

Two neighbouring vehicles may stand together only if each of the two meeting faces accepts the
other. Face A accepts face B when

- everything in A's `requires` is in B's `provides`; and
- A's `requires_any` is empty, or at least one member of it is in B's `provides`.

A face that declares no category provides nothing, so a neighbour that requires something refuses
it. Negation is not expressible.

### Which system decides a face

A face decides in one of two ways, and a pair is accepted only if both faces accept:

- a declared face decides by its legacy partner list and its basic constraint flags alone;
- a face without a partner list decides by the pairing rule. A face with no list and no category
  imposes no partner restriction, as before.

The end of a consist (`can_lead(NULL)`, `can_follow(NULL)`) is decided by the basic constraint
flags of the face that stands at that end and never by categories. `[CODE]`

### Meeting faces

`vehicle_desc_t::can_lead(next_veh, this_reversed, next_veh_reversed)` tests this vehicle's
trailing end against `next_veh`'s leading end, and
`vehicle_desc_t::can_follow(prev_veh, this_reversed, prev_veh_reversed)` tests this vehicle's
leading end against `prev_veh`'s trailing end; both read the partner list, the flags and the
categories of the face that is physically in contact. `vehicle_desc_t::can_couple()` combines the
two for a pair. The verdict is reached in the same way for the legacy lists as before, so a
turned-round vehicle is checked against its own other face. `[CODE]`

The engine callers pass the orientation of the vehicles they hold: `convoi_t::check_validity()`,
the consist-order helpers `consist_vehicle_can_be_at_front()`, `consist_vehicle_can_be_at_rear()`
and `consist_vehicles_couple()` in `simconvoi.cc`, the second-hand coupled-set purchase and the
loose-vehicle assembly in `simtool.cc`. Descriptor-only callers (the Consist Order matcher in
`dataobj/consist_order_t.cc`, the vehicle search in `bauer/vehikelbauer.cc`, load-time vehicle
replacement in `vehicle/rail_vehicle.cc`) call the predicates without flags, as before.
`[CODE]`

### Category names and glyphs

`karte_t::get_coupling_constraint_name()` looks up the translation key
`coupling_constraint_<n>_name` and returns the translated short name, or NULL when the key is
untranslated. `karte_t::get_coupling_constraint_description()` looks up
`coupling_constraint_<n>_description` in the same way and returns the longer description, or NULL
when the key is untranslated; that is the same lookup that `karte_t::get_staff_type_description()`
uses for staff types. `karte_t::get_coupling_constraint_name_key()`,
`karte_t::get_coupling_constraint_description_key()` and
`karte_t::get_coupling_constraint_glyph_key()` format the three keys. The English text is pakset
data: `simutrans/pak128.Britain-Ex/text/en.tab` writes each key on one line and its English text on
the next, as it does for `staff_type_<n>_description`. A category with no short name is shown by its
number; where the pakset supplies a description different from the short name, the description is
the row tooltip. `[CODE]`

The value of `coupling_constraint_<n>_glyph` is the name of a menu skin image:
`get_coupling_constraint_symbol()` resolves the key and calls
`skinverwaltung_t::get_named_skin()`, which searches the built-in menu symbols in `simskin.cc` and
the `Obj=menu` images that themes and paksets load into `skinverwaltung_t::extra_obj`. For way
constraints, `karte_t::get_way_constraint_name_key()` formats `Permissive <waytype>-<bit>` and
`Prohibitive <waytype>-<bit>`, `karte_t::get_way_constraint_glyph_key()` formats
`way_constraint_permissive_<waytype>_<bit>_glyph` and
`way_constraint_prohibitive_<waytype>_<bit>_glyph`, and `get_way_constraint_symbol()` resolves the
glyph key through the same menu-skin lookup. A missing or untranslated glyph key leaves the item
row without a symbol. `[CODE]`

### Pak keys and pak format

makeobj reads, for `face` in `front` and `rear`, with the category number as the value:

```
coupling_constraint_provides[face][N]
coupling_constraint_requires[face][N]
coupling_constraint_requires_any[face][N]
```

A category number of 32 or more is reported as a warning and ignored. `consist_staff[N]` declares
whole persons of a per-consist staff type. makeobj writes vehicle extended version 23 for a vehicle
that declares coupling categories: the six masks are 32-bit values, followed by the per-consist
staff section with a zero count when the vehicle declares no per-consist staff. A vehicle that
declares only per-consist staff is written at extended version 22 with the staff map in the
encoding of the earlier staff maps. `vehicle_reader_t` also accepts extended versions 21 and 22,
whose coupling tail holds 16-bit masks. `[CODE]`

## Per-consist staff

### Data and rule

`vehicle_desc_t::consist_staff` maps a staff type to whole persons who are needed once per consist.
`convoi_t::get_consist_staff_count(type)` is the largest number any vehicle of the consist declares
for that type. `convoi_t::get_staff_count(type)` is the sum of three parts: the drivers, the
per-vehicle staff and the per-consist staff. `[CODE]`

- **Drivers**: for each distinct non-zero `multiple_working_type` among the vehicles that declare
  drivers of that type, the leading vehicle of that type supplies its declared number of drivers;
  a vehicle whose multiple working type is zero pays its own.
- **Per-vehicle staff**: `staff_hundredths` summed over the consist and rounded up once.
- **Per-consist staff**: the maximum over the consist.

`convoi_t::get_vehicle_staff_count(index, type)` puts a driver or per-consist person on the one
vehicle that represents its group: the leading vehicle of its multiple-working type for drivers,
or the first vehicle in order that holds the largest per-consist number for per-consist staff. The
per-vehicle cells then add up to the total for drivers and for per-consist staff.
`[CODE]`

### Charging

`convoi_t::get_salaries()` prices each type from `karte_t::get_staff_salary()` and
`convoi_t::book_salaries()` settles the period; both use the headcount rule above.
`convoi_t::is_in_active_service()` defines active service as every state other than depot
storage (`INITIAL`), schedule editing (`EDIT_SCHEDULE`), layover (`LAYOVER`), maintenance
(`MAINTENANCE`) and overhaul (`OVERHAUL`); waiting at a stop is active service.
`convoi_t::set_state()` settles the wages accrued in active service before a transition into
a non-service state and starts a new salary period when service resumes, so time out of
service is not charged. The period is also settled monthly by `convoi_t::new_month()` and
whenever `add_vehicle()`, `remove_vehicle()` or `remove_vehicle_at()` changes the vehicle
set. `convoi_t::get_salaries_for_ticks()` computes the amount from the service ticks
directly and rounds once, with less than one Simucent of rounding per settlement. `[CODE]`

### Relationship to the existing keys

`staff[N]` and `staff_hundredths[N]` write one map, and a later declaration overwrites an earlier
one for the same type, as before. `consist_staff[N]` writes a different map, so a vehicle that
declares the same type in `staff_hundredths` and in `consist_staff` is charged for both. `[CODE]`

## Display

Every row is implemented in the working tree.

| Window | Status | Addition |
|---|---|---|
| Depot vehicle specification (`gui_vehicle_spec_t`) and the pickers that host it | implemented | a full-width block below the three specification columns, built by `add_coupling_constraint_columns()` and shown only when the type declares a coupling condition. The block has one row per face. Each row has a `Front coupling:` or `Rear coupling:` heading cell in its left column and, beside it, a groups table with one row for each of `Requires:`, `Requires one of:` and `Provides:` in that order, each carrying up to three categories along the row with further categories in the next row. A category carries the pakset glyph from `get_coupling_constraint_symbol()`, the short name from `karte_t::get_coupling_constraint_name()` (or the category number where none is defined) and the description as its tooltip. Way constraints stay in the right-hand constraint table through the way-constraint name and glyph helpers. A note above the livery selector names the category that fails when the vehicle under the pointer cannot be appended or inserted, using `append_coupling_category_names()`; "(per consist)" appears beside the count of a per-consist staff type |
| Depot consist summary (`cont_convoi_spec`) | implemented | the six-column full-width summary table has the `Staff:` heading carrying the staff symbol and the total headcount in the first pair of columns, then the `staff_cost` heading and the total monthly wages in the second pair, and the columns for the per-staff-type rows; one row per staff type follows in the same table with its left-aligned headcount and monthly wages, marked `(per consist)` where the whole figure is per-consist staff. The staff heading cells are updated in place by `update_convoi_staff()` |
| Vehicle details (`vehicle_detail_t`) | implemented | the coupling categories of both faces are drawn by the shared `add_coupling_constraint_rows()` in a three-column table below the access row and above the specification tabs, using the same glyph, short-name and description-tooltip rows as the depot specification; the block is hidden when the type declares no coupling category |
| Consist details (`gui_convoy_spec_table_t`) | implemented | the per-consist note on the staff type row, and the corrected per-vehicle cells; the table shows per staff type one row of per-vehicle cells with the consist total |
| Fleet Management, Fleet tab (`fleet_management_frame_t`) | implemented | the coupling categories in the type's specification through `gui_vehicle_spec_t`; no per-consist figure, because a vehicle type has no consist |
| Replace (`fleet_replace_frame_t`) and the Consist Order editor | implemented | the compatibility colours from meeting faces, with the orientation flags passed |
| Line Management (`schedule_list_gui_t`) | implemented | a Staff tab listing, per staff type, the line's headcount (the sum over its consists of each consist's paid headcount) and monthly cost, with the staff glyph and a total row; the same table sits in the line detail of the Fleet Management window. The shared table is `gui_line_staff_table_t` (`gui/components/gui_line_staff_table.*`). The counting rule is stated in the Line Management help page, `simutrans/text/en/linemanagement.txt` |

Windows that show a per-consist staff type mark its row `(per consist)`; the counting rule and the
states in which staff are paid are stated in the help pages (`simutrans/text/en/linemanagement.txt`,
`depot.txt` and `convoidetail.txt`). Every change to a window follows the mandatory visual
verification procedure in [gui](../gui.md).

## Tests

The descriptor tails, pairing rule, crew rule and salary rule are covered by the
[coupling and crew test](../scripting-and-tests/coupling-and-crew.md).

## Serialisation, sync and version constants

Neither mechanism adds simulation state: the pairing result and the headcount are pure functions of
descriptors and of the saved per-vehicle orientation. No `rdwr` method changes and the Extended
save revision does not move. The 32-bit masks change the vehicle pak format to extended version 23;
`MAKEOBJ_VERSION` in `simversion.h` is 60.29. `vehicle_desc_t::calc_checksum()` inputs the six
coupling masks and the three staff maps, in staff type order so that the checksum does not depend
on the iteration order of a hash table. `[CODE]`

## Open questions

- Which pak categories the pakset will define, and how the replacement of long legacy partner lists
  by categories should proceed.
- Whether a declared face's own categories should be able to veto a pairing as well as its partner
  list; at present they are visible only to its neighbour.

## Provenance

- The correspondence between the way-constraint rule and the pairing rule, the meeting-face
  reading, and the orientation fix for consist reassembly: `[USER-DIRECTION:2026-12-20]`.
- Per-consist staff by maximum with a plain per-vehicle map and no sharing label:
  `[USER-DIRECTION:2026-12-20]`.
- The correction of the driver rule to one driver group per distinct non-zero multiple working
  type, supplied by the leading vehicle of that type: `[USER-DIRECTION:2026-12-20]`.
- The forum record of the design history of vehicle staff:
  [economy-and-vehicles](economy-and-vehicles.md#staff-costs--implemented) and its cited forum
  threads.
- The widening of the coupling mask to 32 categories with vehicle extended version 23:
  `[USER-DIRECTION:2026-12-21]`.
- The constraint table rows, pakset glyph and short-name keys, and shared vehicle-details rows:
  `[USER-DIRECTION:2026-12-21]`.
