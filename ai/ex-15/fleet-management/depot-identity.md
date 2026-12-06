---
status: draft
verified: ex-15 @ b88836780b plus working tree (2026-12-02; cited code entities checked, no depot-identity code exists)
---
# Fleet management: depot identity

Parent: [fleet management](../fleet-management.md). This document defines the depot naming change:
every new depot receives its own generated name, the depot window shows the building type name above
the depot's name, the depot arrival message names the depot, and the Depot stock button is disabled
when the depot has nothing to show. `[CODE]` is verified against the checked-out tree; `[PROPOSED]`
is planned behaviour; `[OPEN]` is unresolved.

`name_registry_t` and `create_unique_name()` are implemented in `simname.*` and owned by
`karte_t::world_names`. New depots receive a generated name, and `depot_t::get_type_name()` supplies
the building type name for the depot window heading. The arrival message names the depot. The Depot
stock button is disabled when the depot has no loose vehicles, jobs, Consists or listings.

## Current behaviour

`depot_t` stores one name in `depot_t::name`, a 128-byte array [CODE `simdepot.h`]. A depot built
by a player starts with the literal value `unnamed`, and a depot loaded from a savegame before
Extended save version 14.56 also starts with that value [CODE `simdepot.cc`, the build constructor
and `depot_t::rdwr`]. `depot_t::get_name()` returns the stored name when it is not `unnamed`, and
otherwise returns `translator::translate(gebaeude_t::get_name())`, which is the building descriptor
name, for example `Rail depot (electric)` [CODE `simdepot.cc`]. Every depot of one building type
therefore has the same displayed name until the player renames it.

The depot window title is set from `depot_t::get_name()` (`depot_frame_t::reset_depot_name()`), as
is the Depot List row name (`depotlist_stats_t`) and the Line Management Depots tab row
[CODE `gui/depot_frame.cc`; `gui/depotlist_frame.cc`; `gui/schedule_list.cc`].

## Shared name creation helper

The naming algorithm currently lives in `haltestelle_t::create_name()`
(`haltestelle_t::create_name(koord k, const char *typ)`, `simhalt.cc`). It tries, in order, a nearby
factory name, a nearby monument or town-hall name, a street name from
`translator::get_street_name_list()` for the region, and a numbered direction name. Every path
substitutes the translated `typ` into the name, and every candidate is tested against
`haltestelle_t::all_names`, the halt name registry [CODE `simhalt.cc`; `simhalt.h`].

The design extracts the algorithm into a neutral helper rather than adding depots to a halt
function:

- a `name_registry_t` holds the names that are already in use, with `is_in_use`, `add` and
  `remove`;
- `create_unique_name(koord k, const char *typ, const name_registry_t &names)` runs the algorithm
  and returns a `strdup`ed name; the caller frees it;
- `haltestelle_t` and `depot_t` both call `create_unique_name()` with their own type word
  (`"BF"`, `"H"`, `"Dock"`, `"Airport"` for halts; `"Depot"` for depots) and with the registry of
  generated names.

The depot type word is the capitalised `Depot`, not the lowercase `depot`, because it ends a proper
name such as `Christminster Pied Pigeon Street Depot`. It has its own translation entry so that
translators can translate it independently of the other uses of the word "depot". The English entry
is the key `Depot` with the value `Depot`; a language that has not translated it yet falls back to
the English word.

The helper lives in a new `simname.h` and `simname.cc`, beside the other root simulation modules,
and does not depend on `haltestelle_t` or `depot_t`. The `self` handle that the current halt
function reads is not needed: the only branch that uses it builds a list that the function never
reads, so removing it does not change the names that are generated.

The registry is one instance for the whole world, so that a depot and a halt cannot receive the
same name. It replaces `haltestelle_t::all_names`; the halt save and load path registers and removes
names through the same registry [CODE `simhalt.cc`, `haltestelle_t::rdwr()` and
`haltestelle_t::set_name()`]. A `name_registry_t` owned by `karte_t` is the cleanest place for it,
because the names belong to one world; a static instance in `simname.cc` is the smaller change and
keeps the current lifetime. The design prefers the `karte_t` member and records the ownership
choice as an open question.

## Generated depot names

When a depot is built, the build constructor calls
`create_unique_name(pos.get_2d(), "Depot", world_names)` and stores the result with
`depot_t::set_name()`:

- the name is generated during the build tool, which is a synced command, and uses `simrand()` and
  the map state, so every peer computes the same name [CODE
  [sync and determinism](../../sync-and-determinism.md)];
- the name is saved by `depot_t::rdwr` from Extended save version 14.56, so no new saved field and
  no savegame revision change are required [CODE];
- a depot loaded from a savegame registers its stored name in the registry in the load constructor
  after `rdwr()` reads it; a depot whose stored value is `unnamed` is not registered.

Saved depots keep the name that they have. A depot created before this change therefore keeps its
stored name, or its building type name when the stored value is `unnamed`; the change does not
rename existing depots on load. A player who wants a generated name for an existing depot can
rename it by hand.

## Depot type name and depot identity

`depot_t::get_name()` keeps its current contract: the depot identity when one is set, and the
building type name otherwise. Existing savegames therefore keep working.

The depot window needs both values at once. A new accessor `depot_t::get_type_name()` returns
`gebaeude_t::get_name()`, the untranslated building descriptor name; the window translates it once.
`gebaeude_t::get_name()` is called explicitly to bypass the `depot_t::get_name()` override
[CODE `obj/gebaeude.cc`].

The depot window's header table gains one row above the name input:

```
Rail depot (electric)
[Christminster Pied Pigeon Street Depot_____________] [bolt] [fuel] [traction types]
```

The new label uses `SYSCOL_TEXT_STRONG` and `D_V_SPACE` below it. The existing header table starts
at `D_MARGIN_TOP` inside `depot_frame_t::init_table()`, so the label and the name row must share
that top margin rather than each taking their own. The minimum window size that
`depot_frame_t::init()` calculates is not affected, because the label is narrower than the name
input's current width.

## Depot arrival message

`convoi_t::ziel_erreicht()` posts the message `!1_DEPOT_REACHED` when a Consist arrives at a depot
on its schedule [CODE `simconvoi.cc`]. The English value is `%s has entered a depot.` and the only
argument is the Consist name, so the message does not say which depot was entered [CODE
`simutrans/text/en.tab`].

The message gains the depot identity as a second argument, for example
`%s has entered %s.` with the Consist name and `dp->get_name()`. The value is a new source string;
the `!1_DEPOT_REACHED` key is not reused, because a translation of that key has one placeholder.
The new string is added to the English table and to the translator workflow in
[translations](../../translations.md). The message keeps its `message_t::warnings` category, its
player flag and its empty image [CODE].

## Depot stock button

`depot_frame_t::bt_stock` opens `depot_stock_frame_t` [CODE `gui/depot_frame.cc`]. The button is
disabled when the depot has nothing for the window to show. The approved definition of "nothing to
show" is all of the following being empty:

- `depot_t::get_vehicle_list()` (loose vehicles);
- `depot_t::get_maintenance_queue()` (vehicles with a depot job);
- `depot_t::convoi_count()` (Consists assembled in the depot);
- `depot_t::get_under_maintenance()` (Consists under maintenance or overhaul);
- the `second_hand_market_t` listings whose `origin_depot` is this depot.

The state is recomputed in `depot_frame_t::update_data()`, which `depot_t::update_win()` reaches
through `depot_frame_t::set_convoy()`, and the button tooltip states why it is disabled when it is.
A disabled button keeps its minimum size, so the action row does not reflow.

## Generated-name edge cases

- **No town near the depot.** `create_unique_name` falls back to the translated key
  `land stop %i %s`, which produces `land stop 1 Depot` for a depot [CODE]. The phrase "land stop"
  is inherited from halt naming. The design leaves the fallback unchanged in the first version and
  records the wording as an open question.
- **Renaming to an empty string.** `depot_frame_t::rename_depot()` only sends the rename tool when
  the new text is non-empty [CODE]. A depot therefore cannot be returned to the unnamed state from
  the window.
- **Renaming to a name in use.** `depot_t::set_name()` does not check uniqueness. The design keeps
  that behaviour; a duplicate name is a cosmetic problem, not a simulation problem [OPEN: whether
  to refuse the rename instead].

## Open questions

- Should the world name registry be a `karte_t` member or a static instance in `simname.cc`?
- Should the "no town" fallback use a depot-specific phrase instead of `land stop`?
- Should a depot rename to a name that another halt or depot already uses be refused?
