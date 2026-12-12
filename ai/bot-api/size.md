---
status: draft
verified: ex-15 @ 6ca2532a46; measurements 2026-12-09
---
# Controller size in completed-feature terms

**Covers:** measured code changes in feature packages completed on `ex-15` since 2026-09-01, and
the estimated code size of the AI Company controller design.

Read when judging how large the controller project is, comparing it with recently completed
features, or deciding how much of it an AI coding agent can carry. The work plan is in
[plan](plan.md); the architecture is in [bot-api](../bot-api.md).

Line counts are an imperfect measure of effort. They are used here as an empirical anchor because
engineer-day estimates produced by an LLM are not reliable. The measurements are `[CODE]` at
ex-15 @ 6ca2532a46; the controller estimates are `[UNVERIFIED]`.

## How the measurements were made

- For a feature that was merged from its own branch, the measurement is
  `git diff --numstat <merge-base>..<branch-tip>`.
- For a feature committed directly on `ex-15`, the measurement is the `git show --numstat` of its
  main `ADD` commit or commits.
- For a multi-commit cluster, the numbers are the sum of the per-commit `--numstat` values. This is
  an upper bound because a later commit that edits a line adds that line again.
- **Code** means `.cc`, `.h`, `.cpp`, `.hpp` and `.nut`. Documentation (`.md`, help `.txt`), build
  files, CI, pak data and shell scripts are excluded. Tests written in `.nut` count as code;
  tests written as Markdown case descriptions do not.
- **Files** are unique paths within the measured diff or commit set, not file-change events. They
  include test and documentation files where those files changed, so the file count is broader
  than the code-line count.
- A negative number is deletion. The comparison packages delete some code; the controller also
  deletes the old planner code.

## Recently completed packages

| Package | Completed | Code added / deleted | Unique files | Notes |
| --- | --- | --- | --- | --- |
| Cost of capital | merged 2026-11-18 | +2,347 / -24 | 30 | Loans and bonds, Credit Rating, Asset Ledger, Term-Debt Limit |
| Equity finance | 2026-12-02 | +2,237 / -191 | 33 | Outside capital, Financing window, dividend instruction |
| Road vehicle operations | merged 2026-11-22 | +3,333 / -121 | 46 | Stop stands, queueing, junction clearance, pull-over |
| Path explorer optimisation | merged 2026-11-07 | +683 / -269 | 20 | Expanded-state routing, save revision, tests |
| Overhaul time limit | merged 2026-11-30 | +54 / -12 | 12 | Small sub-feature of depot maintenance |
| City growth margin | 2026-11-29 | +84 / -14 | 3 | Small, local rule change |
| Staff costs | 2026-11-29 | +954 / -26 | 75 | Building and stop staff accumulators |
| Fuel and movement physics, core | 2026-12-06 | +5,447 / -503 | 34 | One-force fuel, movement physics, fuel UI |
| Fuel and movement physics, full follow-up set | 2026-12-03 to 12-08 | +7,041 / -735 | 55 | Core plus fuel duty, reserves, trailing drag, fixes |
| Consist recombination, full set | 2026-09 to 11-22 | +13,585 / -1,225 | 89 | Couple/divide, paired exchange, choose signals, tests; summed, upper bound |
| Depot and Fleet Management cluster | 2026-11-24 to 12-06 | +16,978 / -1,404 | 152 | Depot maintenance, overhaul, replenishment, Fleet Management, multi-traction, second-hand market; summed, upper bound |

Two reference points show why line counts are only an anchor:

- **Path explorer optimisation** is only 683 added code lines in this measurement, but it changes
  the routing database, the save revision and the hot path, and needs performance and determinism
  work. Its line count understates its difficulty.
- **Depot and Fleet Management** is the largest cluster, with 152 unique files. A large part is
  GUI, save and test work around a smaller simulation core. Its line count overstates the
  conceptual difficulty of any one part.

## The controller's estimated code size

[UNVERIFIED]

The first release, maintenance and finance only, is estimated at **6,000 to 9,000 added code lines
and 30 to 50 unique files**, with roughly **1,000 to 2,000 lines of old planner code deleted**.
The components are:

| Component | Estimated added code lines |
| --- | --- |
| `bot/` runtime, Local API, JSON and scheduling | 2,000 to 3,000 |
| Squirrel Query/Action library and bindings | 1,500 to 2,500 |
| Finance actions and queries | 400 to 700 |
| AI window, Audit Log and start/stop | 300 to 500 |
| MCP Adapter | 500 to 1,000 |
| Help bridge and API Overlay plumbing | 200 to 400 |
| Tests | 1,000 to 2,000 |
| **Total** | **6,000 to 9,000** |

The first release with new construction adds route planning, site finding, tunnel and bridge
composition, headquarters, depot disposal and bounding-box queries. That is estimated at
**8,000 to 12,000 added code lines and 40 to 60 unique files**.

These estimates are design estimates, not measured code. The largest uncertainty is the Squirrel
binding and planner work, not the runtime or the adapter.

## What that means in completed-feature terms

| Comparison | First release, maintenance + finance | First release, with new construction |
| --- | --- | --- |
| Cost of capital + Equity finance (+4,584 / -215, about 60 file entries) | About 1.3 to 2 times | About 1.7 to 2.6 times |
| Road vehicle operations (+3,333 / -121, 46 files) | About 1.8 to 2.7 times | About 2.4 to 3.6 times |
| Fuel and movement physics, core (+5,447 / -503, 34 files) | Similar, or slightly larger | About 1.5 to 2.2 times |
| Fuel and movement physics, full set (+7,041 / -735, 55 files) | Similar | About 1.1 to 1.7 times |
| Consist recombination, full set (+13,585 / -1,225, 89 files) | About 0.4 to 0.7 times | About 0.6 to 0.9 times |
| Depot and Fleet Management (+16,978 / -1,404, 152 files) | About 0.35 to 0.55 times | About 0.5 to 0.7 times |

The closest single comparison for the **maintenance-and-finance first release** is the **Fuel and
movement physics** package. The closest combination is **Cost of capital plus Equity finance**. It
is clearly larger than **Road vehicle operations**, and clearly smaller than the full **Consist
recombination** or **Depot and Fleet Management** clusters.

The **new-construction** release is closer to the full **Fuel and movement physics** set or the
**Consist recombination** set, and remains smaller than **Depot and Fleet Management**.

## What this means for an AI coding agent

[UNVERIFIED]

In completed-feature terms, the maintenance-and-finance first release is a **two-medium-package
project**, comparable to Cost of capital plus Equity finance or to Fuel and movement physics. It is
not a single-session edit. The new-construction release adds roughly another medium package.

An AI agent can carry the mechanical work: the runtime/Local API/JSON layer, the MCP Adapter, the
finance bindings, the AI shell/UI changes and most tests. The parts that need human-supervised
iteration are:

- the Squirrel async result path and the VM integration;
- the savegame round-trip and older-target-version check;
- route planning, site finding and the composite construction decomposition;
- the GUI layout and visual verification;
- the finance edge cases and the API Overlay content against the queued player-doc update.

The line-count comparison is a better planning anchor than an engineer-day figure, but it does not
measure those risks. The path-explorer example shows that a small, complex package can carry more
risk per line than a large GUI-heavy package.

## Open questions

- Should the comparison include documentation and test lines? The table excludes them so that the
  code comparison is consistent; a docs-inclusive comparison would favour the controller because
  its design and help material are larger.
- Should the Depot and Fleet Management cluster be split into its component packages? The summed
  152-file figure is an upper bound across several features; a narrower comparison would be
  smaller.
- Should the controller estimate be revised after the first vertical slice is built and measured?
  The design recommends replacing the estimate with actual `git diff --stat` numbers once the
  read-only observer exists.
