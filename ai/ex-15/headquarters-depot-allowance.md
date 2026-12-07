---
status: draft
verified: ex-15 @ d93f108f84 plus working tree (2026-12-07)
---
# Headquarters depot allowance

**Covers:** `dataobj/settings.*` (the `depots_allowed_with_hq_level` table and its
serialisation), `simversion.h` (the revision bump), `player/simplay.*`
(`player_t::count_depots`), `simtool.cc` (`tool_build_depot_t::tool_depot_aux`,
`tool_build_depot_t::build_tooltip` and `tool_headquarter_t::build_tooltip`),
`player/finance.h` (`NOTICE_DEPOT_LIMIT`), `gui/tooltip.*` (the disabled line
flag), `gui/components/gui_button.*` (the structured tooltip form),
`gui/money_frame.*` and `gui/headquarter_info.*` (the Finances and headquarters
window tooltips), `simutrans/config/simuconf.tab` and the `TooltipDepot` and
`TooltipHQ` theme images.

## Terms

A **Headquarters Level** is the value returned by
`player_t::get_headquarters_level()`. Level 0 means that the company has no
headquarters; level 1 means that the company has built its first headquarters;
level 2 means that it has upgraded once, and so on.

A **Depot Allowance** is the maximum number of depots that the company may own
at one Headquarters Level. A company may own depots without limit when its
Depot Allowance is the sentinel `settings_t::DEPOTS_UNLIMITED` (`UINT16_MAX`).
The user-facing tooltip text abbreviates headquarters as HQ.

## Configuration

`settings_t::parse_simuconf` reads `depots_allowed_with_hq_level[level]`, where
`level` is a decimal Headquarters Level. The value is either a non-negative
decimal integer or the lower-case word `unlimited`.

Parsing starts at level 0. It stops at the first level whose key is absent and
at the first level whose value is `unlimited`; the stop level and every later
level are unlimited. A value that is not a non-negative decimal integer emits a
warning and is treated as `unlimited`, so it also stops parsing. If level 0 is
absent, the method leaves the existing table unchanged; this lets later
simuconf files override earlier files without erasing a table that they do not
mention. The `settings_t` constructor, and therefore a game with no configured
table, starts with level 0 unlimited.

The parsed table is saved in `settings_t::rdwr` at Extended save revision 35;
the savegame versioning mechanism is defined in
[savegame versioning](../savegame-versioning.md). A save at revision 34 or
earlier has no table, so it keeps the value already in memory from the
constructor and any simuconf files loaded before it; that value is unlimited
unless a simuconf file set it. The table is part of the saved settings, so a
network client receives the server's table with the joining savegame and every
peer applies the same Depot Allowance.

`simutrans/config/simuconf.tab` documents the keys in a commented example.

## Enforcement

`settings_t::get_depots_allowed_with_hq_level(level)` returns the table entry
for a level inside the table and `DEPOTS_UNLIMITED` for a negative level or a
level beyond the table.

`player_t::count_depots()` counts the entries in `depot_t::get_depot_list()`
whose `depot_t::get_owner_nr()` equals the player's number. It is a derived
count, not a stored counter.

`tool_build_depot_t::tool_depot_aux` refuses construction with
`NOTICE_DEPOT_LIMIT` when the player's owned depot count has reached a finite
Depot Allowance for the current Headquarters Level. Existing depots above a
reduced Depot Allowance are not removed; the check only blocks new
construction. The limit applies to every player, including the public player,
because the rule is stated in terms of owned depots and Headquarters Level.

## Tooltips

`tool_build_depot_t::build_tooltip` adds the depot name icon, cost, monthly
maintenance and staff breakdown as usual. When the player has reached the
finite Depot Allowance, it calls `tooltip_t::set_disabled()`, which marks every
line already added; the renderer draws a disabled line's text in
`SYSCOL_TEXT_INACTIVE`. The tooltip then adds a `Can be built now` line with
`TOOLTIP_SYMBOL_DEPOT` and a `TOOLTIP_SYMBOL_RESTRICTION` line that states
whether the company must build its first headquarters, upgrade its current
headquarters, or has reached the limit with no further Headquarters Level
available.

`tool_headquarter_t::get_icon` returns the theme image `TooltipHQ` for the tool
strip and the tooltip title when the theme provides it, and falls back to the
pakset headquarters cursor otherwise. `tool_headquarter_t::build_tooltip` adds a
`Depots` section after the staff breakdown. That section has two indented
`TOOLTIP_SYMBOL_DEPOT` lines: `Can be built now` and
`Can be built after building the HQ` when the
company has no headquarters, or `Can be built after upgrade` when it has one.
Each value is the Depot Allowance at the current or next Headquarters Level
less `player_t::count_depots()`, clamped at zero, or `Unlimited` when the Depot
Allowance is `DEPOTS_UNLIMITED`.

The lines after the staff breakdown state the existing and post-build
Headquarters Levels separately. With no headquarters they read
`Current HQ level: none` and `Level after building the HQ: <n>`; with an
existing headquarters they read `Current HQ level: <n>` and
`Level after upgrade: <n>`. The post-build value is
`building_desc_t::get_extra() + 1`, the same value that
`player_t::add_headquarter` stores.

The Finances window's build HQ button (`money_frame_t::update`) and the
headquarters window's upgrade HQ button (`headquarter_info_t::update`) also call
`tool_headquarter_t::build_tooltip` and pass the result to
`button_t::set_tooltip(const tooltip_t&)`, so they show the same structured
tooltip as the tool strip.

The depot glyph is the theme image `TooltipDepot`, mapped from cell
`tooltip-symbols.6.2` (or `tooltip-symbols-large.6.2` in the large old railway
theme). The headquarters glyph is the theme image `TooltipHQ`, mapped from cell
`tooltip-symbols.6.3` (or `tooltip-symbols-large.6.3` in the large old railway
theme).

## Open questions

- Should the public player (the player that owns public infrastructure) be
  exempt from the Depot Allowance? It is currently subject to the same rule as
  every other player.
