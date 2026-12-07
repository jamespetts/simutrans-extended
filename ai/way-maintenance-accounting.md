---
status: draft
verified: cost-of-capital @ 307321fb (revenue-renewal section); master @ 61d022204 (rest); ex-15 @ d06ca65d09 plus working-tree maintenance series split and toll/powerline indexing (2026-11-29); building staff booking separated from maintenance (2026-11-29); bridge way-maintenance coexistence (2026-12-07)
---
# Way maintenance accounting

**Covers:** the booking paths into the per-player infrastructure-maintenance array
`finance_t::maintenance[]` (`player/finance.h`, updated from `player/simplay.cc`):
`boden/wege/weg.{h,cc}`, `bauer/wegbauer.cc` (road and track builders), `boden/grund.cc`
(`grund_t::neuen_weg_bauen`), `obj/bruecke.cc` and `obj/tunnel.cc` (tunnel suppression and
the bridge and tunnel own charges), `obj/leitung2.cc` (powerlines) and `obj/wayobj.cc`
(wayobjects), plus the
ownership-change paths in `player/simplay.cc` and `simtool.cc` (make-public). The finance
side of the array is documented in [economy-and-passengers](economy-and-passengers.md).

## The maintenance array and the way contribution

- `finance_t::maintenance[]` is a per-player array, one entry per transport type and per
  price series (`MS_BUILDINGS` and `MS_INFRASTRUCTURE`), plus a total for each series. It
  holds nominal thousandths of a Simucent, matching `get_maintenance_milli()` on the object
  descriptor and `building_desc_t::get_maintenance_milli_nominal()` for buildings (the
  fixed-point unit described in [scale-factoring](scale-factoring.md)). A per-tile value with
  a fractional part (such as 62.5 Simucents at 125 m per tile) is therefore summed exactly over
  every tile.
- `player_t::add_maintenance(change, series, waytype)` adds or removes an amount in that unit
  and records which series will be applied. The month change charges the total
  (`finance_t::new_month()`, `player_t::new_month()`).
  `finance_t::get_maintenance_with_bits()` applies the month-length adjustment to each series,
  applies the `buildings` index to the `MS_BUILDINGS` total and the `infrastructure` index to
  the `MS_INFRASTRUCTURE` total, adds the two adjusted totals, and divides by 1000 once.
- The series assignment is by object kind:
  - `MS_BUILDINGS`: every building, including bus stops, station platforms, bus terminals,
    docks, station extensions, depots, headquarters and signalboxes; and transformers.
  - `MS_INFRASTRUCTURE`: ways, bridges, tunnels, wayobjects, roadsigns, piers and powerlines.
  A building whose descriptor omits maintenance (the `PRICE_MAGIC` constant) uses the
  per-level `settings_t::get_maint_building_nominal()`; a transformer uses
  `settings_t::get_cost_maintain_transformer_nominal()`. Both are multiplied by 1000 when
  booked, and the month change applies the `buildings` index once.
- The array is **not saved**. On load, `karte_t::plans_finish_rd()` calls `finish_rd()` on
  every map object, and each object re-adds its contribution to the correct series, so the
  array is rebuilt from the map rather than loaded.
- A way tile contributes its desc's `get_maintenance_milli()` to `MS_INFRASTRUCTURE` (×10/14
  when the tile is diagonal) and its way length (10, or 7 when diagonal).
- `weg_t::book_maintenance(player, way_desc, sign)` centralises that arithmetic, including the
  diagonal correction, and passes `MS_INFRASTRUCTURE`. It books the maintenance only if
  `charges_own_maintenance()`; the way-length statistic is always booked.

## Which object books a tile's way maintenance

- A way books its own maintenance if it has an owner and its ground tile has no tunnel of the
  way's waytype; a tunnel books its own per-tile amount instead. A bridge does not suppress the
  way's charge: the way books its normal maintenance and the bridge books its own structure
  maintenance in addition. `weg_t::charges_own_maintenance()` is the single test for the way's
  booking, consulted by every way booking path.
- The rule applies per waytype; piers and bridges do not suppress the way's charge. The
  way-length statistic is separate and always follows the way.

## Powerlines and wayobjects

- A powerline (`leitung_t`) books its own desc maintenance unless its ground is a tunnel
  ground, where the tunnel books the tile instead; on a bridge ground it books in addition to
  the bridge's charge. `leitung_t::charges_own_maintenance()` is the single test, consulted by
  `finish_rd()` and the destructor. `stop_charging_own_maintenance()` removes the current
  booking when its ground is replaced (bridge ramp, tunnel portal, powerline desc change), and
  `change_owner()` transfers the booking. Transformers (`pumpe_t`, `senke_t`) are `leitung_t`
  subclasses; they book their separate transformer maintenance to `MS_BUILDINGS`, not
  `MS_INFRASTRUCTURE`. Powerline revenue is booked separately with
  `player_t::book_revenue` and is indexed with `general`, not `infrastructure`; it is a policy
  return on delivered power, not part of the maintenance booking.
- A wayobject (`wayobj_t`, e.g. a catenary) books its own desc maintenance to
  `MS_INFRASTRUCTURE` unconditionally; `wayobj_t::change_owner()` transfers the booking, and
  the make-public tool uses it.

## Booking paths

- `weg_t::set_desc()`: removes the old desc's contribution and adds the new desc's, for the
  owner current at the time it runs. Used by renewals, upgrades and city road changes.
- `weg_t::finish_rd()`: adds the current desc's contribution for the current owner. Called by
  the load rebuild and by `grund_t::neuen_weg_bauen()` for new ways. On a bridge tile the way
  books its own contribution; `bruecke_t::finish_rd()` calls `weg_t::change_owner()` so that
  the way's owner and booking follow the bridge owner.
- `weg_t::~weg_t()`: removes the contribution. It uses the stored diagonal flag rather than
  recomputing it, because the way may already be detached from the map.
- `weg_t::change_owner(new_owner)`: removes the contribution from the old owner, sets the owner
  and adds it to the new owner. Use this for gameplay ownership changes; a bare
  `obj_t::set_owner()` moves no booking and leaves the contribution with the previous owner,
  because `set_desc()` books on the owner current when it runs.
- `weg_t::stop_charging_own_maintenance()` / `start_charging_own_maintenance()`: called by the
  tunnel lifecycle when a tunnel of the way's waytype appears on or is removed from the way's
  tile; removes or adds the way's maintenance contribution (the way-length statistic is not
  affected). Bridge construction and removal do not call these functions.
- `bruecke_t::change_owner()` / `tunnel_t::change_owner()`: move the bridge's or tunnel's own
  per-tile charge between owners. `bruecke_t::change_owner()` also calls
  `weg_t::change_owner()` for the way on the tile, so the way's own booking follows the bridge
  owner. A way on a tunnel has no booking to move.
- `obj_t::set_owner()` (or `set_owner_nr()` on load) remains correct where the booking must not
  move: the load path uses `set_owner_nr()`, and new ways are booked by
  `neuen_weg_bauen()`/`finish_rd()`.

## Revenue renewal versus capital improvement

A way replacement is split between the recurring maintenance account and the construction
account, so that restoring a way's existing capability is an operating cost while improving it
is capital expenditure. `way_builder_t::split_way_replacement_cost` performs the split; the
capability measures, the reference-descriptor search and the callers are in
[way-renewal-classification](cost-of-capital/way-renewal-classification.md).

- The Revenue Renewal part is booked with `player_t::book_way_renewal` to
  `ATV_INFRASTRUCTURE_MAINTENANCE`.
- The Capital Improvement part is booked with `player_t::book_construction_costs` to
  `ATV_CONSTRUCTION_COST`, which also adds it to the Asset Ledger and the Tax Written-Down
  Pool ([cost-of-capital](cost-of-capital.md)).
- Because `player_t::book_way_renewal` raises no Money Message, `way_builder_t::build_road` and
  `way_builder_t::build_track` raise one for the Revenue Renewal part themselves; the message
  therefore coalesces with the construction-cost message into the whole amount paid.
- No disclosure of the classification is shown anywhere in the game.


## Invariant and special cases

- For each (tile, waytype) where a way runs, the `MS_INFRASTRUCTURE` total contains the way's
  own amount, plus the bridge's own amount when a bridge of that waytype occupies the tile.
  When a tunnel of that waytype occupies the tile, the tunnel's amount replaces the way's.
  The load rebuild restores this; in-session operations maintain it through the entry points
  above. A powerline follows its own rule (above): it books in addition to a bridge's charge
  and is suppressed on tunnel grounds.
- Every `add_maintenance` call records exactly one series. A building and a transformer
  contribute only to `MS_BUILDINGS`; a way, bridge, tunnel, wayobject, road sign, pier or
  powerline contributes only to `MS_INFRASTRUCTURE`. No contribution may be added to both
  totals.
- Building staff is a separate recurring cost and is **not** part of this array.
  `gebaeude_t::book_staff` records the whole building's staff once in
  `finance_t::staff_hundredths`; `finance_t::get_staff_costs_with_bits` charges it from
  `staff.tab`. Do not add a staff value to `MS_BUILDINGS`.
- Only tunnel construction and removal change which object books the way-side amount: the way
  transfer operation above. Bridge construction and removal add or remove the bridge's own
  amount without changing the way's booking. A way whose ground can no longer be found is
  treated as having no tunnel.

## Open questions

- Is a derived rebuild of way contributions (instead of incremental add/remove) viable for
  large maps, and should the other object types that add to the same array follow?
- `bruecke_t::finish_rd()` calls `weg_t::change_owner()` on load and assumes the way's
  `finish_rd()` has already booked its maintenance. The save writes the way before the bridge;
  is that order guaranteed for every save version?
