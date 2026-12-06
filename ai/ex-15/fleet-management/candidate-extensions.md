---
status: draft
verified: ex-15 working tree (2026-12-02; candidate uses remain planned)
---
# Fleet management: candidate extensions

Parent: [fleet management](../fleet-management.md). These are candidate uses of the fleet data and
of the [Consist plan table](consist-action-list.md). They are not part of the approved design; they
are recorded so that the design can grow without a second fleet window. The approved user-set
policies are in [fleet management: policies](policies.md). `[CODE]` is verified against the
checked-out tree.

## Inside the plan table

- **Next depot and due state per Consist.** Add columns for the depot at which the Consist will next
  be maintained or replaced, and whether it is due for routine maintenance or an overhaul. The
  player sees where and when the plan will act instead of an abstract list. The data is the
  Consist's schedule and the existing `vehicle_t::is_maintenance_needed()` and
  `vehicle_t::is_overhaul_due()` tests. These columns also make the evidence behind the approved
  policies visible.
- **Fits the line.** Warn when the target composition is longer than the shortest platform on the
  line, exceeds a way constraint on the route (axle load, height, weight), cannot keep the line's
  scheduled speed, or lacks the power to work the schedule. The data is the line schedule, the
  target descriptors and the existing `convoi_t::check_validity()` rules.
- **Cascade suitability.** Warn when a cascaded vehicle is due for an overhaul, cannot use the
  receiving line's way or traction type, or has less capacity than the receiving line needs. A
  cascaded vehicle that is due for overhaul will need a depot visit on the receiving line.
- **Before and after.** A summary of the fleet composition by type and status, the monthly fixed
  cost, the owned value, the depot load and the line capacity before and after the plan.

## Elsewhere in the Fleet Management window

- **Alerts panel.** Types that are out of production or close to their retirement date, vehicles due
  for overhaul, and lines below their Target Fleet Size. The depot backlog alert is not part of this
  candidate list: it is a baseline feature that always reports a depot whose waiting jobs exceed
  its maintenance capacity. The panel adds the other company-wide alerts.
- **Fill from stock.** For a line with a shortfall in the Lines tab, create a plan that moves the
  required type from depots that hold it, using the pool and the paid transfer rather than buying
  new.
- **Copy a composition to another line.** Use an existing Consist's composition as the target for a
  line's Depot Consist Order, using stock or buying new.
- **Overhaul cost forecast.** The next twelve months of overhaul costs per type, using the existing
  overhaul cost formula and the vehicles' counters.
- **Bulk mothball and unmothball.** Apply the existing `vehicle_t::mothball()` and
  `vehicle_t::un_mothball()` to all stored vehicles of a type, with the monthly fixed cost saved or
  restored shown beside the control.
- **Bulk livery and class reassignment.** Apply a livery scheme or passenger class to all vehicles
  of a type or line, using the existing setters.

## Needs more work

- **Staggered maintenance.** Limit how many of a line's Consists enter a depot at once, or spread
  overhauls over several months. The per-line `simline_t::max_convoys_at_depot` is the starting
  point, but a stagger policy needs new schedule logic.
- **Saved plan templates.** Reuse a replacement or cascade plan for seasonal changes or another
  line. This needs a saved plan object and is an open question in the Consist plan table.
- **Automatic cascade chain.** Reuse a saved cascade chain to draft the next cascade when a line
  receives new stock. The manual chain is part of the cascade feature; only the automatic reuse of
  a saved chain is a later addition.
