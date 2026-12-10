---
status: draft
verified: ex-15 working tree 2026-12-10
---
# Equity finance

**Covers:** the outside-equity layer of company finance: the capital issues in
`finance_t::equity_capital` and `equity_t`, the standing dividend instruction in
`dividend_policy_t`, the market rating and market appetite, and their controls in
`gui/loan_frame.cc`. Parent: [cost-of-capital](../cost-of-capital.md). The
pakset design and its evidence are in the pakset repository documents
`ai/equity-finance-design.md` and `ai/equity-finance-engine.md`.

## Terms

Each term has one meaning throughout this document.

- **Founder's stake**: the money granted at founding, stored as
  `finance_t::starting_money`. The company pays no dividend on it.
- **Ordinary capital**: outside equity recorded as one `equity_t` issue. An issue
  contributes capital once, has no repayment schedule and carries a fixed annual
  required yield set at issue.
- **Payout target**: the percentage of the weighted required yield that the
  standing dividend instruction aims to pay on ordinary capital.
- **Reserve floor**: a number of months of monthly interest on Term Instruments,
  defined in [cost-of-capital](../cost-of-capital.md#terms), kept as cash before an
  ordinary dividend is paid.
- **Shortfall rule**: the choice between drawing on cash above the reserve floor
  and cutting the dividend first. Saving this instruction sends the `d` subcommand
  described below.
- **Weighted required yield**: the capital-weighted average of the required
  yields of the ordinary capital issues, returned by
  `finance_t::get_weighted_required_yield_bp()`.
- **Distributable profit**: `finance_t::retained_earnings` plus the current
  month's `ATV_PROFIT` and `ATC_TAX` for the company as a whole. `ATC_TAX` is
  negative, so this is profit after interest and tax.
- **Dividend record**: a five-year, capital-weighted measure of the ordinary
  dividend actually paid against the dividend expected under the policy. Years
  in which the company could not pay the target are excluded from the average.
- **Market rating**: a company score from 0 to 100 that prices new equity. A
  rating of 100 means that the company earns its cost of capital, pays its
  expected dividend and keeps its assets within their maintenance intervals.
  New issues are closed below 50.
- **Market appetite**: a score from 0 to 200 with 100 neutral, shared by every
  transport company in the game. It stays at 100 until at least the configured
  number of operating transport companies exists.
- **Required yield**: the annual return demanded on ordinary capital, expressed
  in basis points (100 basis points make one percentage point). The
  `required yield` series in `config/prices.tab` supplies the era's base value.
- **Equity facility**: the standing ceiling on ordinary capital, stored as the
  result of `finance_t::get_equity_facility()`.
- **Buy-back price**: the price at which the company repurchases an issue: the
  issue's annual policy dividend divided by the current required yield, with
  the contributed capital as a floor.

Money figures are in Simucents, defined in [cost-of-capital](../cost-of-capital.md).

## Capital and the issue facility

A new company starts with the founder's stake and an empty
`finance_t::equity_capital`. `settings_t::get_share_list_prior` interpolates the
`share_list_prior` year/value series from `config/simuconf.tab`; the value is the
typical company's share capital as a multiple of the founder's stake in the
founding year. `finance_t::founding_year` is saved with the company.

`finance_t::get_equity_facility()` returns

```
max(minimum_equity_limit, max(initial facility, equity_multiple * credit asset value / 100))
    * market rating * market appetite / 10000
```

where the initial facility is `founder's stake * share_list_prior * market
appetite / 100`. Both limit terms are indexed to current money through the
`general` series in `config/prices.tab`. `finance_t::get_available_equity()` is
the facility less the capital already issued, floored at zero.

`finance_t::issue_equity` appends an `equity_t` carrying the amount, the current
month and the yield from `finance_t::get_issue_required_yield_bp()`, credits the
cash and records the amount in the world's five-year issue ring. The yield is

```
base required yield * (300 - 2 * market rating) / market appetite
```

with the market appetite floored at one for the division. A rating below 50, an
appetite of zero, an amount above the available facility, insolvency and a
non-positive amount each refuse the issue.

`finance_t::buy_back_equity` removes one issue after paying its buy-back price
from the company's cash. The founder's stake remains in the company. Buying
back capital ends that issue's dividend permanently.

## The dividend instruction

`dividend_policy_t` holds `payout_target_percent`, `reserve_floor_months` and
`shortfall_rule`. The Growth, Balanced and Income presets defined by
`dividend_policy_for_preset` set 60/12/cut, 100/6/draw and 120/3/draw
respectively. `finance_t::set_dividend_policy` accepts a payout target from
`settings_t::minimum_dividend_payout_percent` to 150, a reserve floor from 0 to
`settings_t::maximum_dividend_reserve_floor_months` and a shortfall rule of draw
on reserve or cut first. The minimum keeps the policy from targeting no
dividend at all; a zero target would otherwise let a company use the capital
without paying for it. The engine defaults for the minimum payout target and the
maximum reserve floor are 35 per cent and 15 months, and a pakset sets its own
values in `config/simuconf.tab`; a 35 per cent payout target corresponds to a
35 per cent dividend payout ratio for a company that earns its required yield.
`gui/loan_frame.cc` clamps the preset buttons to the bounds with
`clamp_dividend_policy`; `finance_t::rdwr` clamps a policy loaded from a save;
and `finance_t::set_dividend_policy` refuses a policy command outside them.
Growth retains the largest share of the required yield and cuts the
dividend first when profit falls, preserving cash for network investment. Balanced draws on
its reserve to smooth a normal dividend. Income promises 120 per cent and draws on its small
reserve to sustain the higher payment. The pakset repository document
`New/ai/equity-finance-design.md` states that draw on reserve spends the reserve above the
floor to hold the dividend, while cut first preserves the reserve and cuts the dividend.

`finance_t::book_dividend_monthly` runs at the end of `finance_t::new_month`,
after Term Instrument interest, overdraft interest, tax and fixed charges. It
adds the month's profit after interest and tax to retained earnings, computes
the target from every issue's `equity_t::get_monthly_dividend` and records the
expected dividend for the dividend record. The dividend is limited by
distributable profit and by cash. The draw-on-reserve rule also allows cash
above the reserve floor to be used; the cut-first rule pays from distributable
profit at its current cash value. An optional statutory cap, configured by
`statutory_dividend_cap_percent` and `statutory_dividend_cap_end_year`, limits
the annual dividend on issued capital and forces retention above that limit.
A company in Administration or Liquidation, the two insolvency states named in
[cost-of-capital](../cost-of-capital.md), pays no dividend and preserves its
reserve.

## Market rating and market appetite

`finance_t::update_market_rating` runs once a year at the January month change.
It assesses four inputs:

- **return on capital**: five years of `ATV_OPERATING_PROFIT` divided by five
  times capital employed, where capital employed is the Credit Asset Value,
  defined in [cost-of-capital](../cost-of-capital.md#terms), plus positive cash,
  divided by the Weighted required yield. Earning the Weighted required yield
  scores 100.
- **dividend record**: the capital-weighted average of actual over expected
  dividend for the previous five years, excluding years with no expected
  dividend.
- **asset condition**: the sale value of vehicles within their maintenance and
  overhaul intervals combined with the count of ways that are not degraded.
  Each part is expressed as the proportion within its interval; the combined
  score is weighted by fleet sale value and way count. A company using
  simplified maintenance takes the neutral value 100.
- **peer comparison**: the company's return-on-capital input relative to the
  average of the other operating transport companies, capped at 100. With no
  peers the input is 100.

`settings_t::equity_rating_weight` supplies the weights; the defaults are 40
per cent return, 20 per cent each for the other three inputs. The result is
stored in `finance_t::market_rating` and each input is stored in the
`finance_t::rating_*_input` fields for display.

`karte_t::update_market_appetite` runs at the January month change after all
players have stepped. It averages the return and dividend inputs of operating
transport companies, counts companies in Administration or Liquidation in the
current year's failure slot and sums their issues in the current year's issue
slot. Both are five-year rings rotated at the year boundary. The appetite is
`clamp(100 + (20 * (return - 100) + 10 * (dividend - 50) - 50 * failure rate -
10 * saturation) / 100, 0, 200)`, using coefficients from
`settings_t::market_appetite_coefficient`. Saturation is five-year issued
capital as a percentage of the companies' founder's stakes plus ordinary
capital. With fewer operating companies than
`settings_t::market_appetite_min_companies`, the appetite keeps its neutral
value.

All rating and appetite arithmetic uses integers. The rating's five-year
windows read `finance_t::com_year` and `finance_t::veh_year` slots 1 to 5; slot
0 is the partial current year.

## Commands, savegame and network

`TOOL_CHANGE_PLAYER` carries three further subcommands, executed by every peer
through the normal queued command path:

| Subcommand | Parameters | Action |
|---|---|---|
| `q` | `q,<player>,<amount>` | issue ordinary capital |
| `x` | `x,<player>,<issue id>` | buy back an issue |
| `d` | `d,<player>,<payout>,<reserve>,<rule>` | set the dividend instruction |

`tool_change_player_t::init` checks the company lock before calling the finance
method, as it does for borrowing. The finance methods repeat the solvency,
facility and amount checks on every peer.

Extended save revision 28 adds the ordinary capital list, retained earnings,
the dividend instruction, the market rating and its inputs, the founding year,
the expected-dividend and capital-by-year arrays, the world's market appetite
and its five-year rings. An older save loads with no ordinary capital, the
default instruction, a rating of 100, an appetite of 100 and empty rings.
Extended save revision 36 adds `settings_t::minimum_dividend_payout_percent` and
`settings_t::maximum_dividend_reserve_floor_months`; a save older than revision 36
uses the values configured by the pakset and the user's settings file.
`ATC_ORDINARY_DIVIDEND`, `ATC_EQUITY_ISSUE` and `ATC_EQUITY_BUYBACK` are appended
to the common accounting history; a reader with fewer entries stores the
surplus in a dummy variable. The `required yield` price series is persisted
under the same revision, with the loop in `karte_t::prices_rdwr` bounded by the
revision being read or written.

## Interface

`gui/loan_frame.cc` is the **Financing** window, opened from the Financing
button in the finance window and identified by `magic_loan_frame`. Two tabs
hold `debt_page` and `equity_page`, and the active tab is persisted by
`loan_frame_t::rdwr`.

The **Debt financing** tab contains the existing credit assessment, debt graph,
Term Instrument table and borrowing form. The **Equity financing** tab shows:

- Summary values: founder's stake, share capital, equity facility, amount
  available to issue, market rating, market appetite, annual policy dividend,
  dividend paid this month, required yield, weighted required yield, retained
  earnings and reserve floor amount.
- Market rating, market appetite and the four inputs of the market rating are
  drawn as outlined horizontal bars. The value as a whole-number percentage of
  the maximum, rounded to the nearest per cent, appears to the right of each
  bar; the market appetite bar has a maximum of 200, so a value of 100 shows 50
  per cent.
- The weight of each input in the market rating appears in parentheses,
  followed by the word weighting, to the right of that input's percentage; for
  example, `(40% weighting)`.
- Growth policy, Balanced policy and Income policy preset buttons plus editable
  payout target, reserve floor and shortfall rule fields.
- A graph of dividends paid and capital issued, with a toggle for each curve.
  The table of issues shows identifier, date, capital, yield, buy-back price and
  a Buy back button in each row.
- An amount field with an Issue capital button, the required yield and the
  estimated annual dividend on the proposed amount.

The debt table likewise places Repay and Refinance buttons in the rows of the
Term Instruments, under a single Action header. The debt chart has toggles for
secured debt, interest and repaid principal; the equity chart has toggles for
dividends paid and capital issued. The preset buttons are available once the
company has outside capital. Dates in both tables use the translated month
name followed by the year. The two amount fields start from a base of 100,000
SimuCredits indexed through the `general` price series and rounded to the
nearest hundred thousand; they follow the month change while the displayed
value equals the computed default.

The controls that commit simulated state send the `q`, `x` and `d` commands
through `karte_t::set_tool`, following the rule in
[sync-and-determinism](../sync-and-determinism.md) that an interface must not
change live simulated objects directly.

## Tests

`tests/test_equity_finance.nut` checks the initial state exposed by the
`player_x` scripting methods: no outside capital, neutral market rating and
appetite, the default instruction, a positive facility and a positive required
yield. The fixture, the remaining acceptance cases and the script-host gap are in
[equity finance tests](../scripting-and-tests/equity-finance.md).

## Open questions

- The prior anchors, rating weights, appetite coefficients and yield premium
  are provisional values from the pakset specification. The calibration against
  the pakset's actual price series has not been measured.
- The statutory dividend cap has no per-era series; a single percentage and end
  year apply when configured.
- Asset condition uses current vehicle and way state, and is assessed once a
  year. The consequence of a large map with many ways has not been measured.
- The buy-back price uses the current required yield, including the company's
  own rating. The effect of a deliberately lowered rating on buy-back cost has
  not been measured.
