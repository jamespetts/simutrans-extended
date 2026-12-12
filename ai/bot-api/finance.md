---
status: draft
verified: ex-15 @ 6ca2532a46; preliminary design 2026-12-09
---
# Controller finance actions and queries

**Covers:** `player/finance.{h,cc}`, `player/loan.{h,cc}`, `simtool.cc`
(`tool_change_player_t`), `script/api/api_player.cc`, `gui/loan_frame.cc`.

Read when adding borrowing, bond, equity, dividend or takeover actions to the controller API, or
when exposing the company's debt and capital position to the LLM. The action/query model is in
[squirrel-reuse](squirrel-reuse.md); the authority model is in [authority](authority.md).

Code claims are `[CODE ex-15 @ 6ca2532a46]` unless tagged otherwise. Design proposals are
`[UNVERIFIED]` and are not implemented. The Credit Rating, Term-Debt Limit, make-whole settlement
and equity facility are defined in [cost of capital](../cost-of-capital.md) and
[equity finance](../cost-of-capital/equity-finance.md).

## Why finance is part of the design

An AI Company cannot grow by construction alone. It needs working capital for ways, stations,
depots and vehicles, and it must manage the resulting debt, equity and dividend obligations. The
finance actions are therefore part of the first-release controller API, not an optional extra.

The existing Squirrel API exposes much of the finance *read* model but none of the finance
*mutators*. The engine already implements the mutators as `TOOL_CHANGE_PLAYER | SIMPLE_TOOL`
commands in `tool_change_player_t::init` [CODE]. The controller work is to expose them through
typed Squirrel helpers and to expose the full decision data.

## Existing engine actions

`tool_change_player_t::init` parses `default_param` as `[letter],[player],[arguments]` and acts on
`welt->get_player(id)` only when that player equals the acting player (`player_in`) and is not
locked [CODE]. The finance letters are:

| Letter | Command | Engine call |
| --- | --- | --- |
| `b` | `b,<player>,<type>,<term>,<amount>` | `finance_t::issue_loan(type, amount, term)` |
| `p` | `p,<player>,<instrument>` | `finance_t::repay_loan(instrument)` |
| `e` | `e,<player>,<instrument>,<term>` | `finance_t::refinance_loan(instrument, term)` |
| `q` | `q,<player>,<amount>` | `finance_t::issue_equity(amount)` |
| `x` | `x,<player>,<instrument>` | `finance_t::buy_back_equity(instrument)` |
| `d` | `d,<player>,<payout>,<reserve>,<rule>` | `finance_t::set_dividend_policy(payout, reserve, rule)` |
| `t` | `t,<player>,<state>` | `player_t::set_allow_voluntary_takeover(state)` |
| `u` | `u,<player>,<target>` | `player_t::take_over(target)` |

The `type` value is `LOAN_TYPE_BANK` or `LOAN_TYPE_BOND`; the `term` value is one of
`LOAN_TERM_1_YEAR`, `LOAN_TERM_2_YEARS`, `LOAN_TERM_5_YEARS`, `LOAN_TERM_10_YEARS` or
`LOAN_TERM_25_YEARS`; the `amount` is in Simucents (1/100 of a Simucredit); the `instrument` is
the id of a loan or equity issue [CODE player/loan.h, player/finance.h].

The engine enforces the Credit Rating, the Term-Debt Limit, the available equity facility, the
dividend-policy bounds and the insolvency rules. The controller helpers return the engine's error
string; they do not duplicate the rules and cannot bypass them [CODE player/finance.cc].

## Proposed controller helpers

[UNVERIFIED]

Add the finance methods to `player_x`, where the existing finance getters already live. A separate
`finance_x` view returned by `player_x.get_finance()` is an alternative if the `player_x` surface
becomes too large, but it adds a class and a conversion for no functional gain.

Actions:

| Helper | Arguments | Effect |
| --- | --- | --- |
| `player_x.issue_loan(type, term, amount)` | `loan_type_t`, `loan_term_t`, Simucents | Issue a bank loan or bond |
| `player_x.repay_loan(instrument_id)` | loan id | Repay early at the engine's settlement |
| `player_x.refinance_loan(instrument_id, term)` | loan id, term | Replace the instrument |
| `player_x.issue_equity(amount)` | Simucents | Issue outside capital |
| `player_x.buy_back_equity(instrument_id)` | equity id | Buy back one issue |
| `player_x.set_dividend_policy(payout, reserve, shortfall_rule)` | three percentages/months/enum values | Set the standing dividend instruction |
| `player_x.set_allow_voluntary_takeover(state)` | bool | Mark the company as available for takeover |
| `player_x.take_over(target_player)` | `player_x` | Take over a company that permits it |

The helpers use `call_tool_init(TOOL_CHANGE_PLAYER | SIMPLE_TOOL, param, 0, player)` and therefore
travel through the normal command path. The `player == player_in` check means a controller bound to
one company cannot issue debt for another company, even if it constructs a `finance_x` for another
player [CODE simtool.cc].

`take_over` is a strategic action, not a financing action. The first release can omit it and leave
company takeover to the human; the design lists it because the engine command exists and an AI
competitor may need it later. The same applies to `set_allow_voluntary_takeover`.

## Proposed read model

[UNVERIFIED]

The LLM needs the terms and costs before it can choose an instrument. Add read getters for:

- the loan list: id, type, start month, term months, principal, outstanding, rate in basis points,
  rating band, payments made and months remaining;
- the equity list: id, amount, required yield, issue month and buy-back price;
- `get_term_rate_bp(term, rating, additional_principal)` and
  `is_term_available(term, type, rating)`;
- `get_early_repayment_settlement(loan_id)` and `get_buyback_price(equity_id)`;
- `get_available_equity`, `get_monthly_dividend_target` and `get_dividend_reserve_floor`.

The existing `player_x` already exposes the monthly and yearly finance history, the cash, assets,
secured debt (`get_debt`), the Term-Debt Limit (`get_loan_limit`), the soft and hard credit limits
(`get_soft_credit_limit`, `get_hard_credit_limit`), the Credit Rating (`get_credit_rating`), the
outside equity (`get_outside_equity`), the market rating and appetite (`get_market_rating`,
`get_market_appetite`), the payout target (`get_payout_target`), the reserve floor
(`get_reserve_floor`), the equity facility (`get_equity_facility`) and the required yield
(`get_required_yield_bp`) [CODE script/api/api_player.cc]. The new getters complete the picture
with instrument-level detail and the marginal cost of a proposed instrument.

## Units and types

[UNVERIFIED]

- Amounts in the action helpers and the loan/equity snapshots are in Simucents, matching
  `finance_t`. The query layer may also return whole credits in a separate field when that is
  clearer; the field name states the unit.
- `loan_type_t` and `loan_term_t` are exported as integer constants in the Squirrel API, like the
  existing accounting-type constants.
- `dividend_policy_t` exposes `payout_target_percent`, `reserve_floor_months` and
  `shortfall_rule`; the shortfall rule is `EQUITY_SHORTFALL_DRAW_RESERVE` or
  `EQUITY_SHORTFALL_CUT_FIRST` [CODE player/loan.h].
- The engine clamps the dividend policy to the settings bounds; the helper returns the engine's
  error string if the policy is refused [CODE player/finance.cc].

## AI decision support

[UNVERIFIED]

The finance read model lets the LLM answer the questions a real treasurer would ask:

- How much debt can the company carry before the Term-Debt Limit or the soft credit limit binds?
- What rate would a new bank loan or bond of a given term and amount cost at the current Credit
  Rating?
- Is refinancing an existing instrument cheaper than its make-whole settlement?
- How much outside capital can be issued before the equity facility is exhausted, and at what
  required yield?
- What dividend does the standing policy target, and what reserve floor does it keep?
- Does the company's market rating and the world's market appetite make a new issue attractive?

The LLM makes the strategic choice; the engine computes the rates, limits and settlement amounts.
The controller does not invent an interest rate or a credit limit.

## Authority

[UNVERIFIED]

In the first release the AI Company Controller has full finance authority within its own company:
it can borrow, refinance, repay, issue equity, buy back equity and set the dividend policy. The
company is not the human player's, so these actions do not need a per-session grant.

In the future Deputy Manager, finance is the `allow_finance` Controller Scope category. The human
can grant it, limit it with the per-action and per-month spend limits, or withhold it. The
recommended default for a deputy is to withhold finance: borrowing and equity change the
company's capital structure and are better handled by the owner.

## Tests

[UNVERIFIED]

1. Issue a bank loan and a bond at each available term; verify the cash proceeds, the loan list and
   the monthly interest and principal bookings.
2. Repay a loan early; verify the make-whole settlement and the removal from the loan list.
3. Refinance a loan; verify the old instrument is replaced and the outstanding principal is
   unchanged.
4. Issue equity; verify the cash, the equity list and the required yield. Buy back one issue and
   verify the price and the list.
5. Set each dividend preset and a custom policy; verify the bounds, the monthly target and the
   reserve floor.
6. Attempt an issue above the Term-Debt Limit, the soft credit limit and the equity facility;
   verify the engine refusal and the unchanged state.
7. Save and reload with loans and equity outstanding; verify the instruments and their ids.
8. Verify that a controller bound to company A cannot issue debt for company B.

## Code size

[UNVERIFIED] The finance API is a small package: about **400 to 700 added code lines across 5 to
10 files**. It is smaller than the Staff costs package (+954 code lines, 75 files) and far smaller
than the Cost of capital or Equity finance packages. The engine finance model is already
implemented; the work is the API surface and its tests.

## Open questions

- Should the controller use a separate `finance_x` class or add the methods to `player_x`? The
  design recommends adding them to `player_x`, where the finance getters already live; a separate
  view is a fallback if the class becomes too large.
- Should the first release expose `take_over` and `set_allow_voluntary_takeover`? The design
  recommends leaving company takeover to the human in the first release; the finance actions are
  the priority.
- Should the action helpers accept whole credits and convert to Simucents, or accept Simucents
  only? The design recommends Simucents only in the helper, with a documented unit, to avoid
  rounding ambiguity.
- Should the read model return the full loan schedule or only the next payment, outstanding
  principal and months remaining? The design recommends the summary fields; a full schedule is
  available from `loan_t` if a later query needs it.
