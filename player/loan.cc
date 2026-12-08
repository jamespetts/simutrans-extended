/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "../dataobj/loadsave.h"

#include "loan.h"


dividend_policy_t::dividend_policy_t() :
	payout_target_percent(100),
	reserve_floor_months(6),
	shortfall_rule(EQUITY_SHORTFALL_DRAW_RESERVE)
{}


dividend_policy_t::dividend_policy_t(uint8 payout_target_percent, uint8 reserve_floor_months, uint8 shortfall_rule) :
	payout_target_percent(payout_target_percent),
	reserve_floor_months(reserve_floor_months),
	shortfall_rule(shortfall_rule)
{}


void dividend_policy_t::rdwr(loadsave_t *file)
{
	file->rdwr_byte(payout_target_percent);
	file->rdwr_byte(reserve_floor_months);
	file->rdwr_byte(shortfall_rule);
	if (file->is_loading())
	{
		if (payout_target_percent > 150) { payout_target_percent = 150; }
		if (reserve_floor_months > 24) { reserve_floor_months = 24; }
		if (shortfall_rule > EQUITY_SHORTFALL_CUT_FIRST) { shortfall_rule = EQUITY_SHORTFALL_DRAW_RESERVE; }
	}
}


dividend_policy_t dividend_policy_for_preset(uint8 preset)
{
	switch (preset)
	{
		case DIVIDEND_PRESET_GROWTH:   return dividend_policy_t(60, 12, EQUITY_SHORTFALL_CUT_FIRST);
		case DIVIDEND_PRESET_BALANCED: return dividend_policy_t(100, 6, EQUITY_SHORTFALL_DRAW_RESERVE);
		case DIVIDEND_PRESET_INCOME:   return dividend_policy_t(120, 3, EQUITY_SHORTFALL_DRAW_RESERVE);
		default:                       return dividend_policy_t();
	}
}


void clamp_dividend_policy(dividend_policy_t &policy,
	uint8 minimum_payout_percent, uint8 maximum_reserve_floor_months)
{
	if (policy.payout_target_percent < minimum_payout_percent)
	{
		policy.payout_target_percent = minimum_payout_percent;
	}
	if (policy.payout_target_percent > 150)
	{
		policy.payout_target_percent = 150;
	}
	if (policy.reserve_floor_months > maximum_reserve_floor_months)
	{
		policy.reserve_floor_months = maximum_reserve_floor_months;
	}
	if (policy.shortfall_rule > EQUITY_SHORTFALL_CUT_FIRST)
	{
		policy.shortfall_rule = EQUITY_SHORTFALL_DRAW_RESERVE;
	}
}


sint32 loan_term_months(loan_term_t term)
{
	switch (term)
	{
		case LOAN_TERM_1_YEAR:   return 12;
		case LOAN_TERM_2_YEARS:  return 24;
		case LOAN_TERM_5_YEARS:  return 60;
		case LOAN_TERM_10_YEARS: return 120;
		case LOAN_TERM_25_YEARS: return 300;
		default:                 return 0;
	}
}


loan_t::loan_t() :
	id(0),
	type(LOAN_TYPE_BANK),
	start_month(0),
	term_months(0),
	principal(0),
	outstanding(0),
	rate_bp(0),
	rating(0),
	payments_made(0)
{}


loan_t::loan_t(uint32 id, uint8 type, sint32 start_month, sint32 term_months, sint64 principal, sint32 rate_bp, uint8 rating) :
	id(id),
	type(type),
	start_month(start_month),
	term_months(term_months),
	principal(principal),
	outstanding(principal),
	rate_bp(rate_bp),
	rating(rating),
	payments_made(0)
{}


sint64 loan_t::get_interest_for_month() const
{
	if (outstanding <= 0 || rate_bp <= 0)
	{
		return 0;
	}
	return (outstanding * (sint64)rate_bp) / 120000ll;
}


sint64 loan_t::get_principal_due_this_month() const
{
	if (outstanding <= 0 || term_months <= 0)
	{
		return 0;
	}

	if (type == LOAN_TYPE_BOND)
	{
		// Repaid in one sum at maturity, which the caller checks separately.
		return 0;
	}

	if (payments_made + 1 >= (uint16)term_months)
	{
		// The final instalment takes the rounding remainder.
		return outstanding;
	}

	const sint64 instalment = principal / (sint64)term_months;
	return min(instalment, outstanding);
}


sint32 loan_t::get_months_remaining(sint32 current_month) const
{
	const sint32 remaining = start_month + term_months - current_month;
	return remaining > 0 ? remaining : 0;
}


bool loan_t::is_matured(sint32 current_month) const
{
	return current_month - start_month >= term_months;
}


sint64 loan_t::get_total_interest_remaining() const
{
	if (outstanding <= 0 || rate_bp <= 0)
	{
		return 0;
	}

	sint64 total = 0;
	sint64 projected_outstanding = outstanding;
	uint16 projected_payments = payments_made;

	while (projected_outstanding > 0 && projected_payments < (uint16)term_months)
	{
		sint64 interest;
		sint64 principal_due;
		project_next_payment(projected_outstanding, projected_payments, interest, principal_due);
		total += interest;
	}

	return total;
}


sint64 loan_t::get_debt_service_for_next_months(sint32 months) const
{
	if (outstanding <= 0)
	{
		return 0;
	}

	sint64 total = 0;
	sint64 projected_outstanding = outstanding;
	uint16 projected_payments = payments_made;

	for (sint32 i = 0; i < months && projected_outstanding > 0 && projected_payments < (uint16)term_months; i++)
	{
		sint64 interest;
		sint64 principal_due;
		project_next_payment(projected_outstanding, projected_payments, interest, principal_due);
		total += interest + principal_due;
	}

	return total;
}


sint64 loan_t::get_early_repayment_settlement(sint32 discount_rate_bp) const
{
	if (outstanding <= 0)
	{
		return 0;
	}

	// Fixed-scale integer discounting. The scale is one millionth of a unit;
	// the monthly factor and every discounted payment are truncated. Truncation
	// can only reduce the present value, so the par floor below protects the
	// lender from a settlement below the outstanding principal.
	static const sint64 SCALE = 1000000ll;
	sint64 factor = SCALE;
	if (discount_rate_bp > 0)
	{
		factor -= (SCALE * (sint64)discount_rate_bp) / 120000ll;
	}
	if (factor < 0)
	{
		factor = 0;
	}

	sint64 discount = SCALE;
	sint64 present_value = 0;
	sint64 projected_outstanding = outstanding;
	uint16 projected_payments = payments_made;

	while (projected_outstanding > 0 && projected_payments < (uint16)term_months)
	{
		sint64 interest;
		sint64 principal_due;
		project_next_payment(projected_outstanding, projected_payments, interest, principal_due);
		discount = (discount * factor) / SCALE;
		present_value += ((interest + principal_due) * discount) / SCALE;
	}

	return max(outstanding, present_value);
}


void loan_t::project_next_payment(sint64 &projected_outstanding, uint16 &projected_payments, sint64 &interest, sint64 &principal_due) const
{
	interest = (projected_outstanding * (sint64)rate_bp) / 120000ll;

	if (type == LOAN_TYPE_BOND)
	{
		principal_due = (projected_payments + 1 >= (uint16)term_months) ? projected_outstanding : 0;
	}
	else
	{
		const sint64 instalment = principal / (sint64)term_months;
		principal_due = (projected_payments + 1 >= (uint16)term_months) ? projected_outstanding : min(instalment, projected_outstanding);
	}

	if (principal_due > projected_outstanding)
	{
		principal_due = projected_outstanding;
	}
	if (principal_due < 0)
	{
		principal_due = 0;
	}

	projected_outstanding -= principal_due;
	projected_payments++;
}


void loan_t::rdwr(loadsave_t *file)
{
	file->rdwr_long(id);
	file->rdwr_byte(type);
	file->rdwr_long(start_month);
	file->rdwr_long(term_months);
	file->rdwr_longlong(principal);
	file->rdwr_longlong(outstanding);
	file->rdwr_long(rate_bp);
	file->rdwr_byte(rating);
	file->rdwr_short(payments_made);
}


equity_t::equity_t() :
	id(0),
	start_month(0),
	capital(0),
	yield_bp(0)
{}


equity_t::equity_t(uint32 id, sint32 start_month, sint64 capital, sint32 yield_bp) :
	id(id),
	start_month(start_month),
	capital(capital),
	yield_bp(yield_bp)
{}


sint64 equity_t::get_annual_dividend(uint8 payout_target_percent) const
{
	if (capital <= 0 || yield_bp <= 0)
	{
		return 0;
	}
	// capital * yield_bp / 10000 is one year's required return in Simucents;
	// the payout target is a percentage of that return.
	return (capital * (sint64)yield_bp * (sint64)payout_target_percent) / 1000000ll;
}


sint64 equity_t::get_monthly_dividend(uint8 payout_target_percent) const
{
	return get_annual_dividend(payout_target_percent) / 12ll;
}


void equity_t::rdwr(loadsave_t *file)
{
	file->rdwr_long(id);
	file->rdwr_long(start_month);
	file->rdwr_longlong(capital);
	file->rdwr_long(yield_bp);
}
