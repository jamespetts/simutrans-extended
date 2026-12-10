/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "../simworld.h"
#include "../simtool.h"
#include "../dataobj/translator.h"
#include "../dataobj/loadsave.h"
#include "../dataobj/settings.h"
#include "../dataobj/koord3d.h"
#include "../player/simplay.h"
#include "../utils/cbuffer_t.h"
#include "../utils/simstring.h"

#include "simwin.h"
#include "loan_frame.h"


// Colours for the graph series: debt, interest and principal repaid.
static const uint8 chart_series_color[3] = { 132, 36, 44 };
static const char *const debt_series_name[3] = { "Secured debt", "Interest", "Principal repaid" };
static const char *const debt_series_tooltip[3] =
{
	"Toggle the line showing the outstanding secured principal at each month end.",
	"Toggle the line showing the interest paid on term borrowing in each month.",
	"Toggle the line showing the principal repaid on term instruments in each month."
};

// Colours for the equity graph series: dividends paid and capital issued.
static const uint8 equity_chart_series_color[2] = { COL_RED, COL_BLUE };
static const char *const equity_series_name[2] = { "Dividends paid", "Capital issued" };
static const char *const equity_series_tooltip[2] =
{
	"Toggle the red line: ordinary dividends paid in each month.",
	"Toggle the blue line: outside capital issued in each month."
};

// "Growth" is a translation key for city growth, so these labels use a
// distinct key to keep the dividend presets separate from that text.
static const char *const policy_text[3] = { "Growth policy", "Balanced policy", "Income policy" };
static const uint8 policy_color[3] = { COL_LIGHT_BLUE, COL_LIGHT_ORANGE, COL_LILAC };
static const char *const policy_tooltip[3] =
{
	"Growth policy: pay 60 per cent of the required yield, keep 12 months of loan interest as a reserve and cut the dividend before drawing on that reserve, leaving cash for investment.",
	"Balanced policy: pay 100 per cent of the required yield, keep 6 months of loan interest as a reserve and draw on that reserve before cutting the dividend.",
	"Income policy: pay 120 per cent of the required yield, keep 3 months of loan interest as a reserve and draw on that reserve before cutting the dividend, maintaining payments when profit falls."
};
static const char *const shortfall_text[2] = { "Draw on reserve", "Cut dividend first" };
static const char *const shortfall_tooltip[2] =
{
	"Draw on reserve: if current profit is short of the payout target, pay the rest from cash above the reserve floor. This keeps dividends steadier and leaves less cash for lean months.",
	"Cut dividend first: pay only from current distributable profit. The dividend varies with profit and the reserve stays intact for later."
};
static const char *const rating_text[4] = { "Return on capital", "Dividend record", "Asset condition", "Peer comparison" };
static const char *const rating_tooltip[4] =
{
	"Five years of operating profit relative to capital employed and the cost of capital. Earning the cost of capital scores 100.",
	"The proportion of the expected dividend paid over the previous five years. Years in which the company could not pay the target are excluded.",
	"The proportion of the fleet and ways within their maintenance intervals. Deferred overhauls and degraded ways lower this score.",
	"The company's return on capital relative to the average of the other operating transport companies. This input is neutral when there are no peers."
};

static const char *const loan_type_text[2] = { "Bank loan", "Bond" };
static const char *const loan_type_tooltip[2] =
{
	"Bank loan: principal repaid in monthly instalments.",
	"Bond: interest only until maturity, when the principal is repaid; a 25-year term is available only for bonds."
};
static const char *const loan_term_text[LOAN_TERM_MAX] = { "1 year", "2 years", "5 years", "10 years", "25 years" };


static char const *rating_name(uint8 rating)
{
	if (rating >= CREDIT_RATING_MAX)
	{
		rating = CREDIT_RATING_C;
	}
	return translator::translate(credit_rating_names[rating]);
}


/// Formats a sum in Simucents for immediate use in a tooltip.
static const char *format_money(sint64 simucents)
{
	static char buffer[64];
	money_to_string(buffer, (double)simucents / 100.0);
	return buffer;
}


/// Reformats a sum in Simucents as a money label.
static void set_money(gui_label_buf_t &label, sint64 simucents)
{
	char buffer[64];
	money_to_string(buffer, (double)simucents / 100.0);
	label.buf().printf("%s", buffer);
	label.update();
}


scr_size financing_score_bar_t::get_min_size() const
{
	return scr_size(bar_width + 4 + proportional_string_width("100%"), D_LABEL_HEIGHT);
}


void financing_score_bar_t::draw(scr_coord offset)
{
	offset += pos;

	const scr_coord_val bar_height = max(4, LINEASCENT / 2 + 2);
	const scr_coord_val bar_top = offset.y + max(0, (size.h - bar_height) / 2);
	const sint32 bounded = maximum > 0 ? min(max(value, 0), maximum) : 0;
	const sint32 percent = maximum > 0 ? (sint32)(((sint64)bounded * 100 + maximum / 2) / maximum) : 0;
	const PIXVAL fill_color = percent >= 75 ? COL_SAFETY
		: percent >= 50 ? COL_CAUTION
		: percent >= 25 ? color_idx_to_rgb(COL_ORANGE)
		: COL_DANGER;

	// The track, the fill and then the outline, so that the outline covers
	// the edge pixels of both.
	display_fillbox_wh_clip_rgb(offset.x + 1, bar_top + 1, bar_width - 2, bar_height - 2, SYSCOL_EMPTY, true);
	display_fillbox_wh_clip_rgb(offset.x + 1, bar_top + 1, (bar_width - 2) * percent / 100, bar_height - 2, fill_color, true);
	display_ddd_box_clip_rgb(offset.x, bar_top, bar_width, bar_height, SYSCOL_TEXT, SYSCOL_SHADOW);

	char text[8];
	sprintf(text, "%d%%", percent);
	display_proportional_clip_rgb(offset.x + bar_width + 4, offset.y, text, ALIGN_LEFT, SYSCOL_TEXT, true);
}


sint32 loan_frame_t::get_inflation_adjusted_default(karte_t *world, sint32 base_amount)
{
	// The number input is in SimuCredits. Round the indexed default to a whole
	// hundred thousand so that the figure stays readable at every date.
	const sint64 adjusted = world->get_inflation_adjusted_price(
		world->get_timeline_year_month(), base_amount, general);
	sint64 rounded = ((adjusted + 50000) / 100000) * 100000;
	if (rounded < 100000) { rounded = 100000; }
	if (rounded > 2000000000ll) { rounded = 2000000000ll; }
	return (sint32)rounded;
}


loan_frame_t::loan_frame_t(player_t *player) :
	gui_frame_t(translator::translate("Financing"), player),
	instrument_scroll(&instrument_cont, true, true),
	equity_scroll(&equity_cont, true, true),
	selected_term(LOAN_TERM_5_YEARS),
	selected_type(LOAN_TYPE_BANK),
	quote_valid(false),
	credit_blocked(false),
	debt_default_amount(get_inflation_adjusted_default(welt, 100000)),
	equity_default_amount(debt_default_amount),
	last_month(0xFFFFFFFF),
	last_loan_count(0xFFFFFFFF),
	last_equity_count(0xFFFFFFFF),
	equity_quote_valid(false)
{
	this->player = player;
	displayed_policy = get_finance()->get_dividend_policy();
	policy_change_pending = false;

	set_table_layout(1, 0);

	debt_page.set_table_layout(1, 0);

	// The lender view.
	debt_page.add_table(4, 3);
	{
		debt_page.new_component<gui_label_t>("Credit rating")->set_tooltip(translator::translate("The credit band assessed from debt-service cover and leverage. Better bands permit longer terms and lower spreads."));
		debt_page.add_component(&lb_rating);
		lb_rating.set_tooltip(translator::translate("The band used to price new borrowing and to decide which terms are available."));
		debt_page.new_component<gui_label_t>("Available credit")->set_tooltip(translator::translate("The term borrowing limit less the principal already outstanding on bank loans and bonds."));
		debt_page.add_component(&lb_available);
		lb_available.set_tooltip(translator::translate("The principal still available to borrow under the term borrowing limit."));

		debt_page.new_component<gui_label_t>("Term borrowing limit")->set_tooltip(translator::translate("The greater of the configured minimum facility and the gearing limit on the credit asset value."));
		debt_page.add_component(&lb_credit_limit);
		lb_credit_limit.set_tooltip(translator::translate("The greatest total principal that the company may have in bank loans and bonds."));
		debt_page.new_component<gui_label_t>("Secured debt")->set_tooltip(translator::translate("Outstanding principal of all bank loans and bonds. The overdraft is separate."));
		debt_page.add_component(&lb_secured_debt);
		lb_secured_debt.set_tooltip(translator::translate("The sum of the outstanding principals of the Term Instruments."));

		debt_page.new_component<gui_label_t>("Credit asset value")->set_tooltip(translator::translate("Infrastructure at book value plus vehicles at sale value. This is the security offered for term borrowing."));
		debt_page.add_component(&lb_asset_value);
		lb_asset_value.set_tooltip(translator::translate("The value of the assets that secure bank loans and bonds."));
		debt_page.new_component<gui_label_t>("Secured gearing")->set_tooltip(translator::translate("Secured debt divided by credit asset value, expressed as a percentage."));
		debt_page.add_component(&lb_gearing);
		lb_gearing.set_tooltip(translator::translate("How much of the company's asset value is already pledged to lenders."));
	}
	debt_page.end_table();

	debt_page.new_component<gui_margin_t>(0, 2 * LINESPACE);

	// The debt history graph and its line toggles.
	debt_page.add_table(CHART_SERIES, 1);
	{
		for (uint8 i = 0; i < CHART_SERIES; i++)
		{
			chart_toggles[i].init(button_t::roundbox_state, translator::translate(debt_series_name[i]));
			chart_toggles[i].set_tooltip(translator::translate(debt_series_tooltip[i]));
			chart_toggles[i].add_listener(this);
			debt_page.add_component(&chart_toggles[i]);
			chart_curve_visible[i] = true;
		}
	}
	debt_page.end_table();

	chart.set_min_size(scr_size(0, 100));
	chart.set_dimension(MAX_PLAYER_HISTORY_MONTHS, 10000);
	chart.set_seed(0);
	chart.set_background(SYSCOL_CHART_BACKGROUND);
	for (uint8 i = 0; i < CHART_SERIES; i++)
	{
		chart_curve_ids[i] = chart.add_curve(color_idx_to_rgb(chart_series_color[i]), *chart_table, CHART_SERIES, i, MAX_PLAYER_HISTORY_MONTHS, gui_chart_t::MONEY, true, true, 2);
	}
	debt_page.add_table(2, 1);
	debt_page.add_component(&chart);
	debt_page.new_component<gui_margin_t>(45);
	debt_page.end_table();

	// The instrument table. The last two columns hold per-instrument actions.
	instrument_cont.set_table_layout(INSTRUMENT_COLUMNS, MAX_INSTRUMENT_ROWS + 1);
	instrument_cont.set_spacing(scr_size(0, 0));
	instrument_cont.new_component<compact_financing_header_t>("Type", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("Bank loans repay principal monthly; bonds repay it at maturity."));
	instrument_cont.new_component<compact_financing_header_t>("Start", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("The month and year in which the instrument was issued."));
	instrument_cont.new_component<compact_financing_header_t>("Matures", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("The month and year in which the principal is fully repaid."));
	instrument_cont.new_component<compact_financing_header_t>("Rate", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("The fixed annual interest rate set at drawdown."));
	instrument_cont.new_component<compact_financing_header_t>("Principal", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("Original principal"));
	instrument_cont.new_component<compact_financing_header_t>("Balance", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("Outstanding principal"));
	instrument_cont.new_component<compact_financing_header_t>("Payment", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("Next payment, interest plus principal"));
	instrument_cont.new_component<compact_financing_header_t>("Interest", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("Interest remaining"));
	instrument_cont.new_component<compact_financing_header_t>("Action", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("Buttons that act on the instrument in this row."));
	instrument_cont.new_component<compact_financing_header_t>("", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true);
	for (uint8 row = 0; row < MAX_INSTRUMENT_ROWS; row++)
	{
		const PIXVAL band = (row & 1) ? SYSCOL_TD_BACKGROUND_SUM : SYSCOL_TD_BACKGROUND;
		for (uint8 column = 0; column < INSTRUMENT_ACTION_START; column++)
		{
			instrument_rows[row][column].set_bgcolor(band);
			instrument_rows[row][column].set_border_bottom_right(true);
			instrument_rows[row][column].set_align(column >= 3 ? gui_label_t::right : gui_label_t::left);
			instrument_cont.add_component(&instrument_rows[row][column]);
		}
		bt_repay[row].init(button_t::roundbox, "Repay");
		bt_repay[row].add_listener(this);
		instrument_cont.add_component(&bt_repay[row]);
		bt_refinance[row].init(button_t::roundbox, "Refinance");
		bt_refinance[row].add_listener(this);
		instrument_cont.add_component(&bt_refinance[row]);
	}
	debt_page.new_component<gui_label_t>("Existing instruments", SYSCOL_TEXT_HIGHLIGHT)->set_tooltip(translator::translate("The table lists each outstanding bank loan and bond, with its action buttons at the right."));
	debt_page.add_component(&instrument_scroll);

	// The borrowing form.
	debt_page.add_table(4, 1);
	{
		debt_page.new_component<gui_label_t>("New instrument")->set_tooltip(translator::translate("Choose a bank loan or a bond. A bond pays interest only until its maturity."));
		debt_page.add_component(&type_c);
		for (uint8 i = 0; i < 2; i++)
		{
			type_c.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(loan_type_text[i]), SYSCOL_TEXT);
		}
		type_c.set_selection(0);
		type_c.add_listener(this);

		debt_page.new_component<gui_label_t>("Amount")->set_tooltip(translator::translate("The principal to borrow, in SimuCredits. The default follows inflation and is rounded to the nearest hundred thousand."));
		amount.init(debt_default_amount, 0, 2000000000, 100000, false, 12, true);
		amount.set_formatted(true);
		amount.add_listener(this);
		debt_page.add_component(&amount);
	}
	debt_page.end_table();

	debt_page.add_table(LOAN_TERM_MAX + 3, 1);
	{
		debt_page.new_component<gui_label_t>("Term")->set_tooltip(translator::translate("The repayment term. Longer terms lower the monthly principal but raise the total interest and may need a better credit rating."));
		for (uint8 i = 0; i < LOAN_TERM_MAX; i++)
		{
			term_buttons[i].init(button_t::box_state, loan_term_text[i]);
			term_buttons[i].add_listener(this);
			debt_page.add_component(&term_buttons[i]);
		}

		debt_page.new_component<gui_margin_t>(D_H_SPACE * 2);

		bt_borrow.init(button_t::roundbox, "Borrow");
		bt_borrow.add_listener(this);
		bt_borrow.set_tooltip(translator::translate("Issue a bank loan or bond for the selected amount and term."));
		debt_page.add_component(&bt_borrow);
	}
	debt_page.end_table();

	debt_page.add_component(&lb_quote);
	lb_quote.set_tooltip(translator::translate("The rate and monthly payment for the proposed borrowing. The status line below states any condition that prevents the issue."));
	debt_page.add_component(&lb_status);
	lb_status.set_tooltip(translator::translate("Explains why the proposed borrowing is unavailable when the Borrow button is disabled."));

	// Equity financing summary.
	equity_page.set_table_layout(1, 0);
	equity_page.add_table(4, 4);
	{
		equity_page.new_component<gui_label_t>("Market rating")->set_tooltip(translator::translate("A score from 0 to 100. New capital is available at 50 or above; 100 means that the company earns its cost of capital, pays its expected dividend and keeps its assets in order."));
		equity_page.add_component(&market_rating_bar);
		equity_page.new_component<gui_label_t>("Market appetite")->set_tooltip(translator::translate("A shared score from 0 to 200, shown as a percentage of its maximum: a score of 100 is 50% and is neutral; a score of 200 is 100% and is the strongest appetite. It rises when transport companies earn good returns and pay dividends, and falls after failures and heavy equity issues."));
		equity_page.add_component(&market_appetite_bar);

		equity_page.new_component<gui_label_t>("Share capital")->set_tooltip(translator::translate("The capital contributed by outside shareholders. It has no repayment schedule and receives the dividend set by the policy."));
		equity_page.add_component(&lb_share_capital);
		lb_share_capital.set_tooltip(translator::translate("The sum of all outstanding issues of ordinary capital."));
		equity_page.new_component<gui_label_t>("Founder's stake")->set_tooltip(translator::translate("The money granted when the company was founded. No dividend is paid on this capital."));
		equity_page.add_component(&lb_founders_stake);
		lb_founders_stake.set_tooltip(translator::translate("The company's own starting capital."));

		equity_page.new_component<gui_label_t>("Equity facility")->set_tooltip(translator::translate("The ceiling for outside capital. It starts from the founder's stake and the typical share capital of the founding year, and later also scales with credit asset value, market rating and market appetite."));
		equity_page.add_component(&lb_equity_facility);
		lb_equity_facility.set_tooltip(translator::translate("The greatest total outside capital that the company may have under current conditions."));
		equity_page.new_component<gui_label_t>("Available to issue")->set_tooltip(translator::translate("The equity facility less share capital already raised, floored at zero."));
		equity_page.add_component(&lb_available_equity);
		lb_available_equity.set_tooltip(translator::translate("The amount of new outside capital that can be issued now."));

		equity_page.new_component<gui_label_t>("Annual dividend")->set_tooltip(translator::translate("The annual dividend currently targeted on all outstanding outside capital at the payout target. Actual payments depend on profit and the shortfall rule."));
		equity_page.add_component(&lb_annual_dividend);
		lb_annual_dividend.set_tooltip(translator::translate("The sum of the annual policy dividends on every issue of outside capital."));
		equity_page.new_component<gui_label_t>("Dividend this month")->set_tooltip(translator::translate("The ordinary dividend paid in the current month from distributable profit and, where the rule allows, cash above the reserve floor."));
		equity_page.add_component(&lb_dividend_paid);
		lb_dividend_paid.set_tooltip(translator::translate("The most recent monthly payment to outside shareholders."));
	}
	equity_page.end_table();

	// The four market-rating inputs and their weights.
	equity_page.new_component<gui_label_t>("Market rating inputs", SYSCOL_TEXT_HIGHLIGHT)->set_tooltip(translator::translate("The market rating is the weighted average of these four scores. Each weight is a percentage of the total."));
	equity_page.add_table(3, 4);
	{
		for (uint8 i = 0; i < 4; i++)
		{
			equity_page.new_component<gui_label_t>(rating_text[i])->set_tooltip(rating_tooltip[i]);
			equity_page.add_component(&rating_bars[i]);
			equity_page.add_component(&rating_weights[i]);
			rating_weights[i].set_tooltip(translator::translate("The weight of this input in the market rating, in per cent."));
		}
	}
	equity_page.end_table();

	// The standing dividend policy.
	equity_page.new_component<gui_label_t>("Dividend policy", SYSCOL_TEXT_HIGHLIGHT)->set_tooltip(translator::translate("A standing instruction applied each month. Presets set all three values together; the fields below set each value separately."));
	equity_page.add_table(3, 1);
	{
		for (uint8 i = 0; i < 3; i++)
		{
			policy_buttons[i].init(button_t::box_state_automatic | button_t::flexible, policy_text[i]);
			policy_buttons[i].background_color = color_idx_to_rgb(policy_color[i]);
			policy_buttons[i].set_tooltip(policy_tooltip[i]);
			policy_buttons[i].add_listener(this);
			equity_page.add_component(&policy_buttons[i]);
		}
	}
	equity_page.end_table();

	equity_page.add_table(4, 2);
	{
		equity_page.new_component<gui_label_t>("Payout target (%)")->set_tooltip(translator::translate("The annual dividend as a percentage of the weighted required yield on outside capital, within the minimum and maximum set by the game. Lowering it pays shareholders less now and keeps more profit in the company, leaving more cash for investment and lean months; the dividend record falls, so later issues of capital become smaller and more expensive. Raising it pays more now, leaves less retained profit, and can force dividend cuts when profits fall."));
		payout_input.init(100, welt->get_settings().get_minimum_dividend_payout_percent(), 150, gui_numberinput_t::PLAIN, false, 4, true);
		payout_input.add_listener(this);
		equity_page.add_component(&payout_input);

		equity_page.new_component<gui_label_t>("Reserve floor")->set_tooltip(translator::translate("Months of monthly loan interest kept as cash before a dividend, within the maximum set by the game. A higher floor protects the company but reduces dividends in lean months."));
		reserve_input.init(6, 0, welt->get_settings().get_maximum_dividend_reserve_floor_months(), gui_numberinput_t::PLAIN, false, 3, true);
		reserve_input.add_listener(this);
		equity_page.add_component(&reserve_input);

		equity_page.new_component<gui_label_t>("Shortfall rule")->set_tooltip(translator::translate("Chooses what happens when profit is below the payout target. The full explanation is in this control's tooltip and in the Financing help page."));
		for (uint8 i = 0; i < 2; i++)
		{
			shortfall_c.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(shortfall_text[i]), SYSCOL_TEXT);
		}
		shortfall_c.set_tooltip(translator::translate("Draw on reserve pays the shortfall from cash above the reserve floor. Cut dividend first pays only current distributable profit and preserves the reserve."));
		shortfall_c.add_listener(this);
		equity_page.add_component(&shortfall_c);

		equity_page.new_component<gui_margin_t>(0);
	}
	equity_page.end_table();

	equity_page.add_table(4, 2);
	{
		equity_page.new_component<gui_label_t>("Required yield")->set_tooltip(translator::translate("The annual return demanded on a new issue, after the market rating and market appetite. Below a rating of 50 no new capital is available."));
		equity_page.add_component(&lb_required_yield);
		lb_required_yield.set_tooltip(translator::translate("The required yield on capital issued now, in per cent per year."));
		equity_page.new_component<gui_label_t>("Weighted required yield")->set_tooltip(translator::translate("The capital-weighted average of the required yields fixed at each issue. The payout target is a percentage of this figure."));
		equity_page.add_component(&lb_weighted_yield);
		lb_weighted_yield.set_tooltip(translator::translate("The average required yield of existing outside capital."));

		equity_page.new_component<gui_label_t>("Retained earnings")->set_tooltip(translator::translate("Profit kept in the company after interest, tax and earlier dividends. A dividend may be paid from this balance up to the current profit."));
		equity_page.add_component(&lb_retained_earnings);
		lb_retained_earnings.set_tooltip(translator::translate("Undistributed profit available for future dividends."));
		equity_page.new_component<gui_label_t>("Reserve floor amount")->set_tooltip(translator::translate("The reserve floor converted into cash: the floor in months multiplied by one month of loan interest."));
		equity_page.add_component(&lb_reserve_floor_amount);
		lb_reserve_floor_amount.set_tooltip(translator::translate("Cash kept back under the reserve floor before paying a dividend."));
	}
	equity_page.end_table();

	// The dividend and capital-issue history graph, with a toggle for each line.
	equity_page.new_component<gui_margin_t>(0, D_V_SPACE);
	equity_page.add_table(EQUITY_CHART_SERIES, 1);
	{
		for (uint8 i = 0; i < EQUITY_CHART_SERIES; i++)
		{
			equity_chart_toggles[i].init(button_t::roundbox_state, translator::translate(equity_series_name[i]));
			equity_chart_toggles[i].set_tooltip(equity_series_tooltip[i]);
			equity_chart_toggles[i].add_listener(this);
			equity_page.add_component(&equity_chart_toggles[i]);
			equity_curve_visible[i] = true;
		}
	}
	equity_page.end_table();

	equity_chart.set_min_size(scr_size(0, 100));
	equity_chart.set_dimension(MAX_PLAYER_HISTORY_MONTHS, 10000);
	equity_chart.set_seed(0);
	equity_chart.set_background(SYSCOL_CHART_BACKGROUND);
	for (uint8 i = 0; i < EQUITY_CHART_SERIES; i++)
	{
		equity_curve_ids[i] = equity_chart.add_curve(color_idx_to_rgb(equity_chart_series_color[i]), *equity_chart_table, EQUITY_CHART_SERIES, i, MAX_PLAYER_HISTORY_MONTHS, gui_chart_t::MONEY, true, true, 2);
	}
	equity_page.add_table(2, 1);
	equity_page.add_component(&equity_chart);
	equity_page.new_component<gui_margin_t>(45);
	equity_page.end_table();

	// The table of outside capital issues, with a buy-back button per issue.
	equity_cont.set_table_layout(EQUITY_COLUMNS, MAX_EQUITY_ROWS + 1);
	equity_cont.set_spacing(scr_size(0, 0));
	{
		gui_table_header_t *header = equity_cont.new_component<compact_financing_header_t>("Issue", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true);
		header->set_tooltip(translator::translate("The identifier of the issue, unique within the company."));
		header->set_fixed_width(48);
	}
	equity_cont.new_component<compact_financing_header_t>("Date", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("The month and year in which the capital was issued."));
	equity_cont.new_component<compact_financing_header_t>("Capital", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("The cash contributed by this issue."));
	equity_cont.new_component<compact_financing_header_t>("Yield", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("The annual required yield fixed at issue."));
	equity_cont.new_component<compact_financing_header_t>("Buy-back", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("The present value of this issue's policy dividend at the current required yield, with the contributed capital as a minimum."));
	equity_cont.new_component<compact_financing_header_t>("", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true);
	equity_cont.new_component<compact_financing_header_t>("Action", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true)->set_tooltip(translator::translate("Buy back this issue and end its dividend."));
	for (uint8 row = 0; row < MAX_EQUITY_ROWS; row++)
	{
		const PIXVAL band = (row & 1) ? SYSCOL_TD_BACKGROUND_SUM : SYSCOL_TD_BACKGROUND;
		for (uint8 column = 0; column < EQUITY_DATA_COLUMNS; column++)
		{
			equity_rows[row][column].set_bgcolor(band);
			equity_rows[row][column].set_border_bottom_right(true);
			equity_rows[row][column].set_align(column >= 2 ? gui_label_t::right : gui_label_t::left);
			if (column == 0)
			{
				equity_rows[row][column].set_fixed_width(48);
			}
			equity_cont.add_component(&equity_rows[row][column]);
		}
		equity_cont.new_component<gui_margin_t>(D_H_SPACE, 0);
		bt_buyback[row].init(button_t::roundbox, "Buy back");
		bt_buyback[row].add_listener(this);
		equity_cont.add_component(&bt_buyback[row]);
	}
	equity_page.new_component<gui_label_t>("Outside capital", SYSCOL_TEXT_HIGHLIGHT)->set_tooltip(translator::translate("Each issue is perpetual. Buying it back removes its dividend permanently."));
	equity_page.add_component(&equity_scroll);

	// Issue new capital.
	equity_page.add_table(4, 1);
	{
		equity_page.new_component<gui_label_t>("New capital")->set_tooltip(translator::translate("The amount of outside capital to issue, in SimuCredits. The default follows inflation and is rounded to the nearest hundred thousand."));
		equity_amount.init(equity_default_amount, 0, 2000000000, 100000, false, 12, true);
		equity_amount.set_formatted(true);
		equity_amount.add_listener(this);
		equity_page.add_component(&equity_amount);

		bt_issue_equity.init(button_t::roundbox, "Issue capital");
		bt_issue_equity.add_listener(this);
		bt_issue_equity.set_tooltip(translator::translate("Contribute the selected amount of outside capital and fix its required yield at the quoted rate."));
		equity_page.add_component(&bt_issue_equity);
	}
	equity_page.end_table();
	equity_page.add_component(&lb_equity_quote);
	lb_equity_quote.set_tooltip(translator::translate("The required yield on this proposed issue."));
	equity_page.add_component(&lb_equity_quote_dividend);
	lb_equity_quote_dividend.set_tooltip(translator::translate("The annual dividend that this proposed issue would carry at the current payout target."));
	equity_page.add_component(&lb_equity_status);
	lb_equity_status.set_tooltip(translator::translate("Explains why new capital cannot be issued when the Issue capital button is disabled."));

	tabs.add_tab(&debt_page, translator::translate("Debt financing"), NULL, translator::translate("Bank loans, bonds, interest and repayment."));
	tabs.add_tab(&equity_page, translator::translate("Equity financing"), NULL, translator::translate("Outside capital, dividends, market rating and market appetite."));
	tabs.add_listener(this);
	add_component(&tabs);

	update_data();
	update_equity_data();
	update_chart_toggles();
	instrument_scroll.set_min_width(instrument_cont.get_min_size().w);
	equity_scroll.set_min_width(equity_cont.get_min_size().w);

	reset_min_windowsize();
	set_windowsize(get_min_windowsize());
	set_resizemode(diagonal_resize);
	resize(scr_size(0,0));
}


finance_t *loan_frame_t::get_finance() const
{
	return player->get_finance();
}


void loan_frame_t::update_quote()
{
	finance_t *finance = get_finance();
	const sint64 amount_simucents = (sint64)amount.get_value() * 100ll;
	const sint32 term_months = loan_term_months(selected_term);
	const uint8 rating = finance->assess_credit_rating_for_instrument((uint8)selected_type, selected_term, amount_simucents, NULL);

	lb_quote.buf().clear();
	lb_status.buf().clear();
	quote_valid = false;

	if (amount_simucents <= 0 || !finance->is_term_available(selected_term, (uint8)selected_type, rating))
	{
		lb_status.buf().printf("%s", translator::translate("This term is not available at your credit rating."));
		lb_status.update();
		lb_quote.update();
		return;
	}

	if (finance->get_available_term_debt() <= 0)
	{
		lb_status.buf().printf("%s", translator::translate("No further borrowing is available within the term borrowing limit."));
		lb_status.update();
		lb_quote.update();
		return;
	}

	if (amount_simucents > finance->get_available_term_debt())
	{
		lb_status.buf().printf("%s", translator::translate("That would exceed the term borrowing limit."));
		lb_status.update();
		lb_quote.update();
		return;
	}

	quote_valid = true;
	const sint32 rate_bp = finance->get_term_rate_bp(selected_term, rating, amount_simucents);
	loan_t proposed(0, (uint8)selected_type, welt->get_current_month(), term_months, amount_simucents, rate_bp, rating);
	const sint64 monthly_interest = (amount_simucents * (sint64)rate_bp) / 120000ll;
	const sint64 monthly_principal = proposed.get_principal_due_this_month();

	char payment[64];
	money_to_string(payment, (double)(monthly_interest + monthly_principal) / 100.0);
	char total_interest[64];
	money_to_string(total_interest, (double)proposed.get_total_interest_remaining() / 100.0);

	const uint32 maturity = welt->get_current_month() + term_months;
	lb_quote.buf().printf(translator::translate("Rate %.2f%%, payment %s per month, total interest %s, maturity %s %u"),
		(double)rate_bp / 100.0, payment, total_interest,
		translator::get_month_name(maturity % 12), maturity / 12);
	lb_quote.update();
	lb_status.update();
}


void loan_frame_t::update_data()
{
	finance_t *finance = get_finance();

	lb_rating.buf().printf("%s", rating_name(finance->get_credit_rating()));
	lb_rating.update();

	set_money(lb_credit_limit, finance->get_term_debt_limit());
	set_money(lb_available, finance->get_available_term_debt());
	set_money(lb_secured_debt, finance->get_total_secured_debt());
	set_money(lb_asset_value, finance->get_credit_asset_value());

	const sint64 asset_value = finance->get_credit_asset_value();
	lb_gearing.buf().printf("%.1f%%", asset_value > 0 ? (double)(finance->get_total_secured_debt() * 100) / (double)asset_value : 0.0);
	lb_gearing.update();

	// The instrument table.
	const vector_tpl<loan_t> &loans = finance->get_loans();
	const bool none = loans.get_count() == 0;
	for (uint8 row = 0; row < MAX_INSTRUMENT_ROWS; row++)
	{
		const bool used = none ? (row == 0) : (row < loans.get_count());
		for (uint8 column = 0; column < INSTRUMENT_ACTION_START; column++)
		{
			instrument_rows[row][column].buf().clear();
			instrument_rows[row][column].set_visible(used);
		}
		bt_repay[row].set_visible(used);
		bt_refinance[row].set_visible(used);
		bt_repay[row].disable();
		bt_refinance[row].disable();
		if (!used)
		{
			continue;
		}
		bt_repay[row].enable();
		bt_refinance[row].enable();

		gui_table_cell_buf_t *const cells = instrument_rows[row];
		if (none)
		{
			cells[0].buf().append(translator::translate("None"));
			continue;
		}

		const loan_t &loan = loans[row];
		cells[0].buf().printf("%s", translator::translate(loan.type == LOAN_TYPE_BOND ? "Bond" : "Bank loan"));
		cells[1].buf().printf("%s %u", translator::get_month_name(loan.start_month % 12), loan.start_month / 12);
		const sint32 maturity = loan.start_month + loan.term_months;
		cells[2].buf().printf("%s %u", translator::get_month_name(maturity % 12), maturity / 12);
		cells[3].buf().printf("%.2f%%", (double)loan.rate_bp / 100.0);

		char buffer[64];
		money_to_string(buffer, (double)loan.principal / 100.0);
		cells[4].buf().printf("%s", buffer);
		money_to_string(buffer, (double)loan.outstanding / 100.0);
		cells[5].buf().printf("%s", buffer);
		money_to_string(buffer, (double)(loan.get_interest_for_month() + loan.get_principal_due_this_month()) / 100.0);
		cells[6].buf().printf("%s", buffer);
		money_to_string(buffer, (double)loan.get_total_interest_remaining() / 100.0);
		cells[7].buf().printf("%s", buffer);

		const sint64 settlement = finance->get_early_repayment_settlement(loan);
		const sint64 charge = settlement - loan.outstanding;
		char charge_text[64];
		money_to_string(charge_text, (double)charge / 100.0);
		repay_tooltip.clear();
		repay_tooltip.printf(translator::translate("Repay this instrument early, including the early repayment charge of %s."), charge_text);
		bt_repay[row].set_tooltip(repay_tooltip);
		bt_refinance[row].set_tooltip(translator::translate("Replace this instrument with a new one for its outstanding principal on the term selected in the borrowing form."));
	}

	// The graph.
	for (int month = 0; month < MAX_PLAYER_HISTORY_MONTHS; month++)
	{
		chart_table[month][0] = finance->get_history_com_month(month, ATC_SECURED_DEBT);
		chart_table[month][1] = -finance->get_history_com_month(month, ATC_INTEREST);
		chart_table[month][2] = -finance->get_history_com_month(month, ATC_LOAN_REPAYMENT);
	}

	for (uint8 i = 0; i < MAX_INSTRUMENT_ROWS; i++)
	{
		for (uint8 j = 0; j < INSTRUMENT_ACTION_START; j++)
		{
			instrument_rows[i][j].update();
		}
	}

	update_quote();
	instrument_scroll.set_min_width(instrument_cont.get_min_size().w);
}


void loan_frame_t::update_equity_quote()
{
	finance_t *finance = get_finance();
	const sint64 requested = (sint64)equity_amount.get_value() * 100ll;
	const uint8 rating = finance->get_market_rating();
	const uint8 appetite = welt->get_market_appetite();
	const uint8 payout = displayed_policy.payout_target_percent;

	lb_equity_quote.buf().clear();
	lb_equity_quote_dividend.buf().clear();
	lb_equity_status.buf().clear();
	equity_quote_valid = false;

	if (rating < 50)
	{
		lb_equity_status.buf().printf("%s", translator::translate("The market rating is below 50; new equity is unavailable."));
	}
	else if (appetite == 0)
	{
		lb_equity_status.buf().printf("%s", translator::translate("The market is not funding new transport companies."));
	}
	else if (requested <= 0)
	{
		lb_equity_status.buf().printf("%s", translator::translate("Enter an amount greater than zero."));
	}
	else if (requested > finance->get_available_equity())
	{
		lb_equity_status.buf().printf("%s", translator::translate("That would exceed the equity facility."));
	}
	else
	{
		equity_quote_valid = true;
		const sint32 yield_bp = finance->get_issue_required_yield_bp();
		const sint64 annual_dividend = (requested * (sint64)yield_bp * (sint64)payout) / 1000000ll;
		char dividend[64];
		money_to_string(dividend, (double)annual_dividend / 100.0);
		lb_equity_quote.buf().printf(translator::translate("Required yield %.2f%%"), (double)yield_bp / 100.0);
		lb_equity_quote_dividend.buf().printf(translator::translate("Annual dividend %s"), dividend);
	}
	lb_equity_quote.update();
	lb_equity_quote_dividend.update();
	lb_equity_status.update();
}


void loan_frame_t::update_equity_data()
{
	finance_t *finance = get_finance();
	const settings_t &settings = welt->get_settings();

	market_rating_bar.set_value(finance->get_market_rating(), 100);
	market_appetite_bar.set_value(welt->get_market_appetite(), 200);

	set_money(lb_share_capital, finance->get_outside_equity());
	set_money(lb_founders_stake, finance->get_founders_stake());
	set_money(lb_equity_facility, finance->get_equity_facility());
	set_money(lb_available_equity, finance->get_available_equity());
	set_money(lb_retained_earnings, finance->get_retained_earnings());
	set_money(lb_reserve_floor_amount, finance->get_dividend_reserve_floor());
	set_money(lb_dividend_paid, -finance->get_history_com_month(0, ATC_ORDINARY_DIVIDEND));

	sint64 total_annual_dividend = 0;
	const vector_tpl<equity_t> &issues = finance->get_equity_capital();
	for (uint32 i = 0; i < issues.get_count(); i++)
	{
		total_annual_dividend += issues[i].get_annual_dividend(displayed_policy.payout_target_percent);
	}
	set_money(lb_annual_dividend, total_annual_dividend);

	lb_required_yield.buf().printf("%.2f%%", (double)finance->get_issue_required_yield_bp() / 100.0);
	lb_required_yield.update();
	lb_weighted_yield.buf().printf("%.2f%%", (double)finance->get_weighted_required_yield_bp() / 100.0);
	lb_weighted_yield.update();

	const uint8 values[4] = {
		finance->get_rating_return_input(),
		finance->get_rating_dividend_input(),
		finance->get_rating_asset_input(),
		finance->get_rating_peer_input()
	};
	for (uint8 i = 0; i < 4; i++)
	{
		rating_bars[i].set_value(values[i], 100);
		rating_weights[i].buf().printf(translator::translate("(%u%% weighting)"), (unsigned)settings.get_equity_rating_weight(i));
		rating_weights[i].update();
	}

	const dividend_policy_t policy = displayed_policy;
	payout_input.set_value(policy.payout_target_percent);
	reserve_input.set_value(policy.reserve_floor_months);
	shortfall_c.set_selection(policy.shortfall_rule);
	update_policy_buttons();

	for (int month = 0; month < MAX_PLAYER_HISTORY_MONTHS; month++)
	{
		equity_chart_table[month][0] = -finance->get_history_com_month(month, ATC_ORDINARY_DIVIDEND);
		equity_chart_table[month][1] = finance->get_history_com_month(month, ATC_EQUITY_ISSUE);
	}

	const bool none = issues.get_count() == 0;
	for (uint8 row = 0; row < MAX_EQUITY_ROWS; row++)
	{
		const bool used = none ? (row == 0) : (row < issues.get_count());
		for (uint8 column = 0; column < EQUITY_DATA_COLUMNS; column++)
		{
			equity_rows[row][column].buf().clear();
			equity_rows[row][column].set_visible(used);
		}
		bt_buyback[row].set_visible(used);
		bt_buyback[row].disable();
		bt_buyback[row].set_tooltip(translator::translate("No issue in this row."));
		if (!used)
		{
			continue;
		}
		gui_table_cell_buf_t *const cells = equity_rows[row];
		if (none)
		{
			cells[0].buf().append(translator::translate("None"));
			continue;
		}
		const equity_t &issue = issues[row];
		cells[0].buf().printf("%u", (unsigned)issue.id);
		cells[1].buf().printf("%s %u", translator::get_month_name(issue.start_month % 12), issue.start_month / 12);
		char buffer[64];
		money_to_string(buffer, (double)issue.capital / 100.0);
		cells[2].buf().printf("%s", buffer);
		cells[3].buf().printf("%.2f%%", (double)issue.yield_bp / 100.0);
		money_to_string(buffer, (double)finance->get_buyback_price(issue) / 100.0);
		cells[4].buf().printf("%s", buffer);

		const sint64 price = finance->get_buyback_price(issue);
		const bool solvent = player->check_solvency() == player_t::solvent;
		char price_text[64];
		money_to_string(price_text, (double)price / 100.0);
		buyback_tooltip.clear();
		if (!solvent)
		{
			buyback_tooltip.printf(translator::translate("Buy back issue %u costs %s. A company in administration or liquidation cannot buy back capital."),
				(unsigned)issue.id, price_text);
		}
		else if (price > finance->get_account_balance())
		{
			buyback_tooltip.printf(translator::translate("Buy back issue %u costs %s. The company has %s in cash, so this button is unavailable until it can afford the price."),
				(unsigned)issue.id, price_text, format_money(finance->get_account_balance()));
		}
		else
		{
			buyback_tooltip.printf(translator::translate("Buy back issue %u for %s, ending its dividend."), (unsigned)issue.id, price_text);
		}
		bt_buyback[row].set_tooltip(buyback_tooltip);
		if (solvent && price <= finance->get_account_balance())
		{
			bt_buyback[row].enable();
		}
	}
	for (uint8 i = 0; i < MAX_EQUITY_ROWS; i++)
	{
		for (uint8 j = 0; j < EQUITY_DATA_COLUMNS; j++)
		{
			equity_rows[i][j].update();
		}
	}

	equity_scroll.set_min_width(equity_cont.get_min_size().w);
	update_equity_quote();
}


void loan_frame_t::update_policy_buttons()
{
	const dividend_policy_t policy = displayed_policy;
	const bool has_outside_capital = get_finance()->get_outside_equity() > 0;
	const settings_t &settings = welt->get_settings();
	for (uint8 i = 0; i < 3; i++)
	{
		dividend_policy_t preset = dividend_policy_for_preset(i);
		clamp_dividend_policy(preset,
			settings.get_minimum_dividend_payout_percent(),
			settings.get_maximum_dividend_reserve_floor_months());
		policy_buttons[i].pressed = policy.payout_target_percent == preset.payout_target_percent
			&& policy.reserve_floor_months == preset.reserve_floor_months
			&& policy.shortfall_rule == preset.shortfall_rule;
		if (has_outside_capital)
		{
			policy_buttons[i].enable();
		}
		else
		{
			policy_buttons[i].disable();
		}
	}
}


void loan_frame_t::update_chart_toggles()
{
	for (uint8 i = 0; i < CHART_SERIES; i++)
	{
		chart_toggles[i].pressed = chart_curve_visible[i];
		if (chart_curve_visible[i])
		{
			chart.show_curve(chart_curve_ids[i]);
		}
		else
		{
			chart.hide_curve(chart_curve_ids[i]);
		}
	}
	for (uint8 i = 0; i < EQUITY_CHART_SERIES; i++)
	{
		equity_chart_toggles[i].pressed = equity_curve_visible[i];
		if (equity_curve_visible[i])
		{
			equity_chart.show_curve(equity_curve_ids[i]);
		}
		else
		{
			equity_chart.hide_curve(equity_curve_ids[i]);
		}
	}
}


void loan_frame_t::draw(scr_coord pos, scr_size size)
{
	// An issue is executed through the command queue, so the preset
	// availability is refreshed on every draw rather than only when the
	// locally observed counts change.
	update_policy_buttons();

	// A policy command is executed on the command queue. Keep showing the
	// locally chosen values until the finance object catches up, then adopt
	// the applied values.
	const dividend_policy_t actual_policy = get_finance()->get_dividend_policy();
	const bool policy_matches = actual_policy.payout_target_percent == displayed_policy.payout_target_percent
		&& actual_policy.reserve_floor_months == displayed_policy.reserve_floor_months
		&& actual_policy.shortfall_rule == displayed_policy.shortfall_rule;
	if (policy_change_pending)
	{
		if (policy_matches)
		{
			policy_change_pending = false;
		}
	}
	else if (!policy_matches)
	{
		displayed_policy = actual_policy;
		update_equity_data();
	}

	const uint32 loan_count = get_finance()->get_loans().get_count();
	const uint32 equity_count = get_finance()->get_equity_capital().get_count();
	if (welt->get_current_month() != last_month || loan_count != last_loan_count || equity_count != last_equity_count)
	{
		last_month = welt->get_current_month();
		last_loan_count = loan_count;
		last_equity_count = equity_count;

		// Move the default amounts with inflation while the user has kept the
		// automatically chosen values.
		const sint32 new_debt_default = get_inflation_adjusted_default(welt, 100000);
		if (amount.get_value() == debt_default_amount)
		{
			amount.set_value(new_debt_default);
		}
		debt_default_amount = new_debt_default;
		if (equity_amount.get_value() == equity_default_amount)
		{
			equity_amount.set_value(new_debt_default);
		}
		equity_default_amount = new_debt_default;

		update_data();
		update_equity_data();
		reset_min_windowsize();
	}

	// The instrument-type tooltip describes the currently selected type only.
	const int type_selection = type_c.get_selection();
	type_c.set_tooltip(loan_type_tooltip[type_selection == 1 ? 1 : 0]);

	// Term availability and the selected-instrument controls depend on the
	// company state, which changes outside the month turn.
	const uint8 rating = get_finance()->assess_credit_rating();
	bool any_term_available = false;
	for (uint8 i = 0; i < LOAN_TERM_MAX; i++)
	{
		const loan_term_t term = (loan_term_t)i;
		const bool available = get_finance()->is_term_available(term, (uint8)selected_type, rating);
		if (available)
		{
			any_term_available = true;
			term_buttons[i].enable();
			term_buttons[i].set_tooltip(NULL);
		}
		else
		{
			term_buttons[i].disable();
			if (!welt->get_settings().term_loans_allowed())
			{
				term_buttons[i].set_tooltip(translator::translate("Term borrowing is disabled."));
			}
			else if (selected_type == LOAN_TYPE_BANK && term == LOAN_TERM_25_YEARS)
			{
				term_buttons[i].set_tooltip(translator::translate("A 25-year term is available only for bonds."));
			}
			else
			{
				term_buttons[i].set_tooltip(translator::translate("This term is not available at your credit rating."));
			}
		}
		term_buttons[i].pressed = available && selected_term == term;
	}

	// A fully used term-debt limit blocks new borrowing entirely.
	const sint64 available_credit = get_finance()->get_available_term_debt();
	const sint64 requested = (sint64)amount.get_value() * 100ll;
	const bool no_credit = available_credit <= 0;
	if (no_credit != credit_blocked)
	{
		credit_blocked = no_credit;
		if (no_credit)
		{
			type_c.disable();
			amount.disable();
		}
		else
		{
			type_c.enable();
			amount.enable();
		}
		update_quote();
	}
	if (no_credit)
	{
		quote_valid = false;
		bt_borrow.set_tooltip(translator::translate("No further borrowing is available within the term borrowing limit."));
	}
	else if (!welt->get_settings().term_loans_allowed())
	{
		quote_valid = false;
		bt_borrow.set_tooltip(translator::translate("Term borrowing is disabled."));
	}
	else if (!any_term_available)
	{
		quote_valid = false;
		bt_borrow.set_tooltip(translator::translate("Your credit rating does not permit new term borrowing."));
	}
	else if (!get_finance()->is_term_available(selected_term, (uint8)selected_type, rating))
	{
		quote_valid = false;
		if (selected_type == LOAN_TYPE_BANK && selected_term == LOAN_TERM_25_YEARS)
		{
			bt_borrow.set_tooltip(translator::translate("A 25-year term is available only for bonds."));
		}
		else
		{
			bt_borrow.set_tooltip(translator::translate("The selected term is not available at your credit rating."));
		}
	}
	else if (requested <= 0)
	{
		quote_valid = false;
		bt_borrow.set_tooltip(translator::translate("Enter an amount greater than zero."));
	}
	else if (requested > available_credit)
	{
		quote_valid = false;
		bt_borrow.set_tooltip(translator::translate("The amount exceeds the remaining term borrowing limit."));
	}
	else if (!quote_valid)
	{
		bt_borrow.set_tooltip(translator::translate("The proposed borrowing is not available on the selected term."));
	}
	else
	{
		bt_borrow.set_tooltip(translator::translate("Commit the selected term and amount"));
	}

	if (quote_valid)
	{
		bt_borrow.enable();
	}
	else
	{
		bt_borrow.disable();
	}

	if (equity_quote_valid)
	{
		bt_issue_equity.enable();
	}
	else
	{
		bt_issue_equity.disable();
	}

	gui_frame_t::draw(pos, size);
}


bool loan_frame_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	finance_t *finance = get_finance();
	static char param[128];

	if (comp == &tabs)
	{
		return true;
	}

	if (comp == &type_c)
	{
		selected_type = (uint16)type_c.get_selection();
		update_quote();
		return true;
	}

	for (uint8 i = 0; i < LOAN_TERM_MAX; i++)
	{
		if (comp == &term_buttons[i])
		{
			selected_term = (loan_term_t)i;
			update_quote();
			return true;
		}
	}

	if (comp == &amount)
	{
		update_quote();
		return true;
	}

	for (uint8 i = 0; i < CHART_SERIES; i++)
	{
		if (comp == &chart_toggles[i])
		{
			chart_curve_visible[i] = !chart_curve_visible[i];
			update_chart_toggles();
			return true;
		}
	}

	for (uint8 i = 0; i < EQUITY_CHART_SERIES; i++)
	{
		if (comp == &equity_chart_toggles[i])
		{
			equity_curve_visible[i] = !equity_curve_visible[i];
			update_chart_toggles();
			return true;
		}
	}

	if (comp == &equity_amount)
	{
		update_equity_quote();
		return true;
	}

	for (uint8 i = 0; i < 3; i++)
	{
		if (comp == &policy_buttons[i])
		{
			dividend_policy_t preset = dividend_policy_for_preset(i);
			const settings_t &settings = welt->get_settings();
			clamp_dividend_policy(preset,
				settings.get_minimum_dividend_payout_percent(),
				settings.get_maximum_dividend_reserve_floor_months());
			displayed_policy = preset;
			policy_change_pending = true;
			payout_input.set_value(preset.payout_target_percent);
			reserve_input.set_value(preset.reserve_floor_months);
			shortfall_c.set_selection(preset.shortfall_rule);
			update_policy_buttons();
			sprintf(param, "d,%i,%i,%i,%i", player->get_player_nr(),
				(int)preset.payout_target_percent, (int)preset.reserve_floor_months, (int)preset.shortfall_rule);
			tool_t *tool = create_tool(TOOL_CHANGE_PLAYER | SIMPLE_TOOL);
			tool->set_default_param(param);
			welt->set_tool(tool, player);
			delete tool;
			return true;
		}
	}

	if (comp == &payout_input || comp == &reserve_input || comp == &shortfall_c)
	{
		const uint8 payout = (uint8)payout_input.get_value();
		const uint8 reserve = (uint8)reserve_input.get_value();
		const uint8 rule = (uint8)max(0, shortfall_c.get_selection());
		displayed_policy = dividend_policy_t(payout, reserve, rule);
		policy_change_pending = true;
		update_policy_buttons();
		sprintf(param, "d,%i,%i,%i,%i", player->get_player_nr(), (int)payout, (int)reserve, (int)rule);
		tool_t *tool = create_tool(TOOL_CHANGE_PLAYER | SIMPLE_TOOL);
		tool->set_default_param(param);
		welt->set_tool(tool, player);
		delete tool;
		return true;
	}

	if (comp == &bt_borrow)
	{
		sprintf(param, "b,%i,%i,%i,%lld", player->get_player_nr(), (int)selected_type, (int)selected_term, (long long)((sint64)amount.get_value() * 100ll));
		tool_t *tool = create_tool(TOOL_CHANGE_PLAYER | SIMPLE_TOOL);
		tool->set_default_param(param);
		welt->set_tool(tool, player);
		delete tool;
		return true;
	}

	if (comp == &bt_issue_equity)
	{
		sprintf(param, "q,%i,%lld", player->get_player_nr(), (long long)((sint64)equity_amount.get_value() * 100ll));
		tool_t *tool = create_tool(TOOL_CHANGE_PLAYER | SIMPLE_TOOL);
		tool->set_default_param(param);
		welt->set_tool(tool, player);
		delete tool;
		return true;
	}

	const vector_tpl<loan_t> &loans = finance->get_loans();
	for (uint8 row = 0; row < MAX_INSTRUMENT_ROWS; row++)
	{
		if (row >= loans.get_count())
		{
			break;
		}
		if (comp == &bt_repay[row])
		{
			sprintf(param, "p,%i,%u", player->get_player_nr(), (unsigned)loans[row].id);
			tool_t *tool = create_tool(TOOL_CHANGE_PLAYER | SIMPLE_TOOL);
			tool->set_default_param(param);
			welt->set_tool(tool, player);
			delete tool;
			return true;
		}
		if (comp == &bt_refinance[row])
		{
			sprintf(param, "e,%i,%u,%i", player->get_player_nr(), (unsigned)loans[row].id, (int)selected_term);
			tool_t *tool = create_tool(TOOL_CHANGE_PLAYER | SIMPLE_TOOL);
			tool->set_default_param(param);
			welt->set_tool(tool, player);
			delete tool;
			return true;
		}
	}

	const vector_tpl<equity_t> &issues = finance->get_equity_capital();
	for (uint8 row = 0; row < MAX_EQUITY_ROWS; row++)
	{
		if (row >= issues.get_count())
		{
			break;
		}
		if (comp == &bt_buyback[row])
		{
			sprintf(param, "x,%i,%u", player->get_player_nr(), (unsigned)issues[row].id);
			tool_t *tool = create_tool(TOOL_CHANGE_PLAYER | SIMPLE_TOOL);
			tool->set_default_param(param);
			welt->set_tool(tool, player);
			delete tool;
			return true;
		}
	}

	return false;
}


void loan_frame_t::rdwr(loadsave_t *file)
{
	scr_size size = get_windowsize();
	size.rdwr(file);
	if (file->is_loading())
	{
		reset_min_windowsize();
		set_windowsize(size);
	}
	tabs.rdwr(file);
}
