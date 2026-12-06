---
status: draft
verified: ex-15 working tree (2026-12-02; `cl_title` and `vh_title` values renamed)
---
# Fleet management: window renames and headings

Parent: [fleet management](../fleet-management.md). This document defines the two window renames,
the depot window heading and the text and translation rules for the fleet management work.
`[CODE]` is verified against the checked-out tree.

## Text renames

The Consist List is the existing `convoi_frame_t` window. It continues to show one row per Consist
and does not list individual vehicles; per-vehicle information belongs to the Fleet Management
window. The only visible change is the window title: the `cl_title` value is "Consist List" in
`simutrans/text/en.tab`. The window content, filters, sort modes and help
file remain otherwise unchanged; the help file `convoi.txt` is updated to use Consist consistently.

The Vehicle catalogue is the existing `vehiclelist_frame_t` window. It continues to show the vehicle
types that the pakset offers for purchase, with its existing filters, sort columns, waytype tabs and
the selected type's specification. The only visible change is the window title: the `vh_title` value
changes from "Available vehicle list" to "Vehicle catalogue" in `simutrans/text/en.tab`. The window
declares the help file `vehiclelist.txt` (`vehiclelist_frame_t::get_help_filename()`), but no English
help file of that name exists in `simutrans/text/en/`, so there is nothing to update until one is
written.

No C++ identifier is renamed, because `convoi_frame_t`, `vehiclelist_frame_t` and the `cl_*` and
`vh_*` source strings are historic names ([AGENTS.md](../../../AGENTS.md) rule 17).

## Depot window heading

The depot window gains the depot type name above the name input. The type name is the translated
building descriptor name, for example `Rail depot (electric)`; the name input holds the depot
identity, for example `Christminster Pied Pigeon Street Depot`. The heading uses
`SYSCOL_TEXT_STRONG` and one theme margin row of spacing below it. The window title remains the
depot identity. The mechanism and the persistence rules are in
[fleet management: depot identity](depot-identity.md).

## Text and translation

Every new string goes through `translator::translate()` exactly once, and every control has a
tooltip that names the value and the units. The new strings are listed in the implementation
commit, not in this design document, because the list changes as the layout is built. The
translation workflow is in [translations](../../translations.md).
