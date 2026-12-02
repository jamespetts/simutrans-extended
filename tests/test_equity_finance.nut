//
// This file is part of the Simutrans-Extended project under the Artistic License.
// (see LICENSE.txt)
//

//
// Equity finance: initial state of a newly founded company.
//

function test_equity_finance_initial_state()
{
	local company = player_x(0);

	// The founder's stake is the only capital at inception.
	ASSERT_EQUAL(company.get_equity_count(), 0);
	ASSERT_EQUAL(company.get_outside_equity(), 0);

	// The market starts neutral and the default policy is Balanced.
	ASSERT_EQUAL(company.get_market_rating(), 100);
	ASSERT_EQUAL(company.get_market_appetite(), 100);
	ASSERT_EQUAL(company.get_payout_target(), 100);
	ASSERT_EQUAL(company.get_reserve_floor(), 6);

	// A new company has an initial facility derived from its founder's stake.
	ASSERT_GREATER(company.get_equity_facility(), 0);
	ASSERT_GREATER(company.get_required_yield_bp(), 0);
}
