---
status: draft
verified: ex-15 @ 39db47c223 plus working tree; master @ 5ff46acbe4 (2026-12-08 re-audit of every entry against the code; the "persisted actual_industry_density discarded" entry was fixed the same day — single-definition accounting and a revision-37 load gate)
---
# Industry generation defects (consumption-centric rework)

**Covers:** open defects in the consumption-centric industry-generation system (merged into
ex-15): `bauer/fabrikbauer.cc`, the industry-density handling in `karte_t::load` and
`karte_t::recalc_idp` (`simworld.cc`), and the density accounting in `simfab.cc`.
Registry rules, priority scale and the hard "delete on fix" rule → [known-bugs](known-bugs.md),
which keys this doc. Mechanics of the two industry-generation designs →
[industry-generation-rework](industry-generation-rework.md); subsystem architecture →
[industry](industry.md).

Unlike the forum-derived rows in [known-bugs](known-bugs.md), every entry here is a
code-inspection finding and is tagged accordingly. Provenance discipline:

- `[CODE]` marks the *existence* of the defect — the missing guard, the arithmetic, the control
  flow — read on the branch named in the entry.
- `[UNVERIFIED]` marks reachability or frequency in normal play. None of these was reproduced by
  execution; treat trigger likelihood as reasoned, not observed.
- Entries name the branch they affect.

## P2 — medium

### Density cap fails open when actual exceeds target (master only)

- In `factory_builder_t::increase_industry_density` on master, the `do_not_add_beyond_target_density`
  check compares `100U / consumer->get_distribution_weight()` against
  `welt->get_target_industry_density() - welt->get_actual_industry_density()`, an unsigned
  subtraction: when actual density exceeds target it wraps, the comparison passes, and industries are
  added beyond the target. The same expression also divides by an unclamped `get_distribution_weight()`
  (zero weight → divide by zero) [CODE master @ 5ff46acbe4].
- Consequence on master: unbounded consumer-industry infill once actual density exceeds the target
  [UNVERIFIED frequency].

## P4 — very low / backlog

### Dead code and diagnostic noise (ex-15)

- `factory_builder_t::is_final_good` is declared (`bauer/fabrikbauer.h`) and defined
  (`bauer/fabrikbauer.cc`) with no callers [CODE ex-15 working tree 2026-12-08].
- `karte_t::init` declares `consecutive_producer_failures` (`simworld.cc`) and never uses it
  [CODE ex-15 working tree 2026-12-08].
- Superseded code is left commented out rather than deleted: the two alternative oversupplied-goods
  weight expressions in `factory_builder_t::increase_industry_density` and the nominal-production
  lines in `factory_builder_t::get_global_production` (`bauer/fabrikbauer.cc`)
  [CODE ex-15 working tree 2026-12-08].
- Diagnostic noise on every load: `karte_t::load` prints "beginning to load industry density code!",
  and `karte_t::recalc_idp` and `karte_t::recalc_actual_density` print several `DBG_MESSAGE` lines
  per load (`simworld.cc`) [CODE ex-15 working tree 2026-12-08].
- Unchecked this pass: whether superseded blocks remain elsewhere in `simfab.cc` or `gui/welt.cc`, and
  whether only `en.tab` and `fr.tab` carry the renamed mapgen label key (other languages then fall back
  to English → [translations](translations.md)). Verify before acting.

## Open questions

- Is a goods cycle reachable in any shipping pakset? The recursion depth cap
  (`MAX_INDUSTRY_RECURSION_DEPTH`, `bauer/fabrikbauer.cc`) bounds the cost, so a cycle no longer
  means stack overflow; whether the capped recursion's cost is acceptable is unmeasured — profile per
  [performance](performance.md) before choosing between keeping the cap, memoisation, a visited set, or
  descriptor-load acyclicity validation.
- Are the tolerance bands (`* 8` vs `* 9` comparisons in `factory_builder_t::increase_industry_density`)
  intended to become parameters? They are the extension point for
  ports/import-export → [industry-generation-rework](industry-generation-rework.md).
