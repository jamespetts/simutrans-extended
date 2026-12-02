---
status: draft
verified: ex-15 working tree 2026-12-02
---
# Equity finance tests

**Covers:** `tests/test_equity_finance.nut`, the `player_x` methods that expose
outside capital, and the acceptance cases proposed by the pakset specification.
Parent: [scripting-and-tests](../scripting-and-tests.md). Feature:
[equity finance](../cost-of-capital/equity-finance.md).

## Scripted case

`test_equity_finance_initial_state` uses `player_x(0)` and checks the state of a
newly founded company through the read-only API:

- `get_equity_count()` is zero and `get_outside_equity()` is zero;
- `get_market_rating()` and `get_market_appetite()` are both 100;
- `get_payout_target()` is 100 and `get_reserve_floor()` is 6, matching the
  default Balanced instruction;
- `get_equity_facility()` and `get_required_yield_bp()` are positive.

The case is registered in `tests/all_tests.nut` through an `include` and an
entry in `all_tests`.

## Acceptance cases still to script

The pakset engine specification lists ten acceptance cases. The initial-state
case above covers the absence of outside equity and the neutral market values.
The remaining cases require a tool-driven script host or a test hook for issuing
capital, changing the instruction and advancing months:

1. A standing instruction pays dividends each month without further input.
2. An underpaying policy lowers the rating, making the next issue smaller and
   dearer.
3. A loss year with no reserve leaves the dividend record unchanged.
4. Debenture interest is paid before any ordinary dividend.
5. A statutory dividend cap forces retention in a good year.
6. A company in Administration can issue no equity and pays no dividend.
7. A takeover settles outside equity and leaves the acquirer with the whole
   company.
8. An older savegame loads with no outside capital and the default instruction.
9. A network game reproduces the same dividends from the same instruction and
   history.

## Open questions

- The tool-driven cases need a scenario hook that can issue `TOOL_CHANGE_PLAYER`
  subcommands `q`, `x` and `d`; the current script API exposes read-only finance
  access.
- There is no fixture that runs the dividend waterfall over a controlled
  twelve-month history, so the rating response has not been measured.
