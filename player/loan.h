/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef PLAYER_LOAN_H
#define PLAYER_LOAN_H


#include "../simtypes.h"


class loadsave_t;


/**
 * The two term instruments. A bank loan repays its principal in equal monthly
 * instalments; a bond pays interest only and repays the principal in one sum at
 * maturity.
 */
enum loan_type_t
{
	LOAN_TYPE_BANK = 0,
	LOAN_TYPE_BOND = 1
};


/**
 * How a company responds when the cash available for a dividend is below the
 * payout target. Keeping a reserve means drawing on cash above the reserve
 * floor; cutting first means paying only from current distributable profit.
 */
enum equity_shortfall_rule_t
{
	EQUITY_SHORTFALL_DRAW_RESERVE = 0,
	EQUITY_SHORTFALL_CUT_FIRST = 1
};


/**
 * A standing instruction for the ordinary dividend. The payout target is a
 * percentage of the weighted required yield; the reserve floor is a number of
 * months of fixed charges kept before paying a dividend.
 */
struct dividend_policy_t
{
	uint8 payout_target_percent;
	uint8 reserve_floor_months;
	uint8 shortfall_rule;

	dividend_policy_t();
	dividend_policy_t(uint8 payout_target_percent, uint8 reserve_floor_months, uint8 shortfall_rule);

	void rdwr(loadsave_t *file);
};


/// The three policy choices offered in the financing window.
enum dividend_preset_t
{
	DIVIDEND_PRESET_GROWTH = 0,
	DIVIDEND_PRESET_BALANCED = 1,
	DIVIDEND_PRESET_INCOME = 2,
	DIVIDEND_PRESET_CUSTOM = 3
};


dividend_policy_t dividend_policy_for_preset(uint8 preset);


/**
 * Restricts a dividend policy to the configured payout-target and reserve-floor
 * bounds.
 * @param policy the policy to restrict in place
 * @param minimum_payout_percent the lowest permitted payout target
 * @param maximum_reserve_floor_months the highest permitted reserve floor
 */
void clamp_dividend_policy(dividend_policy_t &policy,
	uint8 minimum_payout_percent, uint8 maximum_reserve_floor_months);


/**
 * The available terms. The numeric value indexes the term-offset table in the
 * settings, so the order must not change.
 */
enum loan_term_t
{
	LOAN_TERM_1_YEAR = 0,
	LOAN_TERM_2_YEARS,
	LOAN_TERM_5_YEARS,
	LOAN_TERM_10_YEARS,
	LOAN_TERM_25_YEARS,
	LOAN_TERM_MAX
};


/**
 * @return the term in months for a term index.
 */
sint32 loan_term_months(loan_term_t term);


/**
 * One term instrument held by a player. Interest is fixed at drawdown and is
 * charged monthly in arrears on the opening outstanding principal.
 */
class loan_t
{
public:
	/// Unique within the owning player.
	uint32 id;

	/// One of loan_type_t.
	uint8 type;

	/// karte_t::get_current_month() at drawdown.
	sint32 start_month;

	/// Term in months.
	sint32 term_months;

	/// Original amount in Simucents.
	sint64 principal;

	/// Remaining principal in Simucents.
	sint64 outstanding;

	/// Fixed annual rate in basis points.
	sint32 rate_bp;

	/// The credit-rating band at drawdown, used by the make-whole discount.
	uint8 rating;

	/// Number of principal instalments already paid; unused for a bond.
	uint16 payments_made;

	loan_t();
	loan_t(uint32 id, uint8 type, sint32 start_month, sint32 term_months, sint64 principal, sint32 rate_bp, uint8 rating);

	/// Interest falling due in the current month, on the opening balance.
	sint64 get_interest_for_month() const;

	/// Principal falling due in the current month.
	sint64 get_principal_due_this_month() const;

	/// Interest plus principal falling due over the next months, projected on
	/// the contractual schedule from the next unprocessed payment.
	sint64 get_debt_service_for_next_months(sint32 months) const;

	/// Months from the current month to maturity, never negative.
	sint32 get_months_remaining(sint32 current_month) const;

	/// Total interest remaining over the rest of the contract.
	sint64 get_total_interest_remaining() const;

	/**
	 * Settlement amount for early repayment: the greater of the outstanding
	 * principal and the present value of the remaining contractual payments,
	 * discounted at the given annual rate in basis points.
	 */
	sint64 get_early_repayment_settlement(sint32 discount_rate_bp) const;

	bool is_matured(sint32 current_month) const;

	void rdwr(loadsave_t *file);

private:
	/**
	 * Advances a projected copy of the instrument by one monthly payment.
	 * @param projected_outstanding running outstanding principal, updated
	 * @param projected_payments running payment count, updated
	 * @param interest receives the interest of that month
	 * @param principal_due receives the principal of that month
	 */
	void project_next_payment(sint64 &projected_outstanding, uint16 &projected_payments, sint64 &interest, sint64 &principal_due) const;
};


/**
 * One issue of outside ordinary capital. The capital is contributed once and
 * never repaid by a schedule; the dividend is paid from distributable profit.
 */
class equity_t
{
public:
	/// Unique within the owning player.
	uint32 id;

	/// karte_t::get_current_month() at issue.
	sint32 start_month;

	/// Capital contributed in Simucents.
	sint64 capital;

	/// Annual required yield fixed at issue, in basis points.
	sint32 yield_bp;

	equity_t();
	equity_t(uint32 id, sint32 start_month, sint64 capital, sint32 yield_bp);

	/// Annual dividend at the given payout target, in Simucents.
	sint64 get_annual_dividend(uint8 payout_target_percent) const;

	/// Monthly dividend at the given payout target, in Simucents.
	sint64 get_monthly_dividend(uint8 payout_target_percent) const;

	void rdwr(loadsave_t *file);
};

#endif
