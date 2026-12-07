/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <string.h>

#include "money_frame.h"
#include "ai_option_t.h"
#include "headquarter_info.h"
#include "simwin.h"

#include "../simworld.h"
#include "../simdebug.h"
#include "../display/simgraph.h"
#include "../simcolor.h"
#include "../utils/simstring.h"
#include "../dataobj/translator.h"
#include "../dataobj/environment.h"
#include "../dataobj/scenario.h"
#include "../dataobj/loadsave.h"

#include "components/gui_button_to_chart.h"

// for headquarter construction only ...
#include "../simmenu.h"

// for stats only ...
#include "../convoy.h"
#include "../simhalt.h"
#include "../simline.h"
#include "../linehandle_t.h"
#include "../simdepot.h"
#include "../obj/bruecke.h"
#include "../obj/gebaeude.h"
#include "../obj/wayobj.h"
#include "../obj/signal.h"
#include "../obj/roadsign.h"
#include "../obj/tunnel.h"
#include "../descriptor/way_desc.h"
#include "../descriptor/building_desc.h"
#include "../descriptor/tunnel_desc.h"
#include "../vehicle/vehicle.h"
#include "halt_list_frame.h"
#include "schedule_list.h"
#include "convoi_frame.h"
#include "components/gui_divider.h"
#include "components/gui_waytype_image_box.h"
#include "signalboxlist_frame.h"
#include "../simsignalbox.h"
#include "player_ranking_frame.h"
#include "prices_frame.h"
#include "loan_frame.h"

// remembers last settings
static vector_tpl<sint32> bFilterStates;

#define BUTTONSPACE max(D_BUTTON_HEIGHT, LINESPACE)

#define FINANCE_TABLE_ROWS 16

static const char *cost_type_name[MAX_PLAYER_COST_BUTTON] =
{
	"Revenue",
	"Maint./km",
	"Fixed maint.",
	"Maintenance",
	"Road toll",
	"Ops Profit",
	"New Vehicles",
	"Construction_Btn",
	"Interest",
	"Gross Profit",
	"Pax-km",
	"Cash",
	"Assets",
	"Net Wealth",
	"Overdraft limit",
	"Overdraft solvency limit",
	"Margin (%%)",
	"Mail-km",
	"Freight-km",
	"Staff",
	"Fuel",
	"Dividend"
};

static const char *cost_tooltip[MAX_PLAYER_COST_BUTTON] =
{
  "Gross revenue",
  "Distance-based vehicle maintenance cost per km",
  "Fixed vehicle maintenance per month",
  "Recurring expenses of infrastructure maintenance",
  "The charges incurred or revenues earned by running on other players' ways",
  "Operating revenue less operating expenditure",
  "Capital expenditure on vehicle purchases and upgrades",
  "Capital expenditure on infrastructure",
  "Cost of overdraft interest payments",
  "Total income less total expenditure",
  "A measure of the amount of passengers transported, expressed in passenger-kilometre",
  "Total liquid assets",
  "Total capital assets, excluding liabilities",
  "Total assets less total liabilities",
  "The maximum overdraft that can be used without prohibiting further capital outlays",
  "The overdraft at which the company would be insolvent",
  "Percentage of revenue retained as profit",
  "A measure of the amount of mail transported, expressed in tonne-kilometre",
  "A measure of the amount of freight transported, expressed in tonne-kilometre",
  "Staff costs per month",
  "Fuel and electricity costs",
  "Ordinary dividends paid to outside shareholders"
};


static const uint8 cost_type_color[MAX_PLAYER_COST_BUTTON] =
{
	COL_REVENUE,
	COL_OPERATION,
	COL_VEH_MAINTENANCE,
	COL_MAINTENANCE,
	COL_TOLL,
	COL_PROFIT,
	COL_NEW_VEHICLES,
	COL_CONSTRUCTION,
	COL_INTEREST,
	COL_CASH_FLOW,
	COL_LIGHT_PURPLE,
	COL_CASH,
	COL_VEHICLE_ASSETS,
	COL_WEALTH,
	COL_SOFT_CREDIT_LIMIT,
	COL_HARD_CREDIT_LIMIT,
	COL_MARGIN,
	COL_TRANSPORTED,
	COL_BROWN,
	COL_DARK_SLATEBLUE,
	COL_DARK_TURQUOISE,
	COL_DARK_ORCHID
};


static const uint8 cost_type[3*MAX_PLAYER_COST_BUTTON] =
{
	ATV_REVENUE_TRANSPORT,          TT_ALL, gui_chart_t::MONEY,    // Income
	ATV_RUNNING_COST,               TT_ALL, gui_chart_t::MONEY,    // Vehicle running costs
	ATV_VEHICLE_MAINTENANCE,        TT_ALL, gui_chart_t::MONEY,    // Vehicle monthly maintenance
	ATV_INFRASTRUCTURE_MAINTENANCE, TT_ALL, gui_chart_t::MONEY,    // Upkeep
	ATV_WAY_TOLL,                   TT_ALL, gui_chart_t::MONEY,
	ATV_OPERATING_PROFIT,           TT_ALL, gui_chart_t::MONEY,
	ATV_NEW_VEHICLE,                TT_ALL, gui_chart_t::MONEY,    // New vehicles
	ATV_CONSTRUCTION_COST,          TT_ALL, gui_chart_t::MONEY,    // Construction
	ATC_INTEREST,                   TT_MAX, gui_chart_t::MONEY,    // Interest paid servicing debt
	ATV_PROFIT,                     TT_ALL, gui_chart_t::MONEY,
	ATV_TRANSPORTED_PASSENGER,      TT_ALL, gui_chart_t::PAX_KM,   // all transported pax
	ATC_CASH,                       TT_MAX, gui_chart_t::MONEY,    // Cash
	ATV_NON_FINANCIAL_ASSETS,       TT_ALL, gui_chart_t::MONEY,    // value of all vehicles and buildings
	ATC_NETWEALTH,                  TT_MAX, gui_chart_t::MONEY,    // Total Cash + Assets
	ATC_SOFT_CREDIT_LIMIT,          TT_MAX, gui_chart_t::MONEY,    // Maximum amount that can be borrowed
	ATC_HARD_CREDIT_LIMIT,          TT_MAX, gui_chart_t::MONEY,    // Borrowing which will lead to insolvency
	ATV_PROFIT_MARGIN,              TT_ALL, gui_chart_t::PERCENT,
	ATV_TRANSPORTED_MAIL,           TT_ALL, gui_chart_t::TON_KM_MAIL,  // all transported mail
	ATV_TRANSPORTED_GOOD,           TT_ALL, gui_chart_t::TON_KM,   // all transported goods
	ATV_STAFF_COST,                 TT_ALL, gui_chart_t::MONEY,    // Staff costs
	ATV_FUEL_COST,                  TT_ALL, gui_chart_t::MONEY,    // Fuel and electricity costs
	ATC_ORDINARY_DIVIDEND,          TT_MAX, gui_chart_t::MONEY,    // Dividends paid to outside shareholders
};

static const sint8 cell_to_buttons[] =
{
	0,  -1,  -1,  -1,  -1,
	1,  -1,  -1,  -1,  -1,
	2,  -1,  -1,  -1,  -1,
	3,  -1,  -1,  -1,  -1,
	20,  -1,  -1,  -1,  -1,
	19,  -1,  -1,  -1,  -1,
	4,  -1,  -1,  -1,  -1,
	5,  -1,  -1,  -1,  -1,
	6,  -1,  -1,  11,  -1,
	7,  -1,  -1,  12,  -1,
	8,  -1,  -1,  13,  -1,
	21, -1,  -1,  -1,  -1,
	9,  -1,  -1,  14,  -1,
	10, -1,  -1,  15,  -1,
	17,  -1,  -1,  16,  -1,
	18,  -1,  -1,  -1,  -1
};


// money label types: tt, atv, current/previous, type
static const uint16 label_type[] =
{
	TT_ALL, ATV_REVENUE_TRANSPORT,          0, gui_chart_t::MONEY,
	TT_ALL, ATV_REVENUE_TRANSPORT,          1, gui_chart_t::MONEY,
	TT_ALL, ATV_RUNNING_COST,               0, gui_chart_t::MONEY,
	TT_ALL, ATV_RUNNING_COST,               1, gui_chart_t::MONEY,
	TT_ALL, ATV_VEHICLE_MAINTENANCE,        0, gui_chart_t::MONEY,
	TT_ALL, ATV_VEHICLE_MAINTENANCE,        1, gui_chart_t::MONEY,
	TT_ALL, ATV_INFRASTRUCTURE_MAINTENANCE, 0, gui_chart_t::MONEY,
	TT_ALL, ATV_INFRASTRUCTURE_MAINTENANCE, 1, gui_chart_t::MONEY,
	TT_ALL, ATV_WAY_TOLL,                   0, gui_chart_t::MONEY,
	TT_ALL, ATV_WAY_TOLL,                   1, gui_chart_t::MONEY,
	TT_ALL, ATV_OPERATING_PROFIT,           0, gui_chart_t::MONEY,
	TT_ALL, ATV_OPERATING_PROFIT,           1, gui_chart_t::MONEY,
	TT_ALL, ATV_NEW_VEHICLE,                0, gui_chart_t::MONEY,
	TT_ALL, ATV_NEW_VEHICLE,                1, gui_chart_t::MONEY,
	TT_ALL, ATV_CONSTRUCTION_COST,          0, gui_chart_t::MONEY,
	TT_ALL, ATV_CONSTRUCTION_COST,          1, gui_chart_t::MONEY,
	TT_MAX, ATC_INTEREST,                   0, gui_chart_t::MONEY,
	TT_MAX, ATC_INTEREST,                   1, gui_chart_t::MONEY,
	TT_ALL, ATV_PROFIT,                     0, gui_chart_t::MONEY,
	TT_ALL, ATV_PROFIT,                     1, gui_chart_t::MONEY,
	TT_ALL, ATV_TRANSPORTED_PASSENGER,      0, gui_chart_t::PAX_KM,
	TT_ALL, ATV_TRANSPORTED_PASSENGER,      1, gui_chart_t::PAX_KM,
	TT_ALL, ATV_TRANSPORTED_MAIL,           0, gui_chart_t::TON_KM_MAIL,
	TT_ALL, ATV_TRANSPORTED_MAIL,           1, gui_chart_t::TON_KM_MAIL,
	TT_ALL, ATV_TRANSPORTED_GOOD,           0, gui_chart_t::TON_KM,
	TT_ALL, ATV_TRANSPORTED_GOOD,           1, gui_chart_t::TON_KM,
	TT_MAX, ATC_CASH,                       0, gui_chart_t::MONEY,
	TT_ALL, ATV_NON_FINANCIAL_ASSETS,       0, gui_chart_t::MONEY,
	TT_MAX, ATC_NETWEALTH,                  0, gui_chart_t::MONEY,
	TT_MAX, ATC_SOFT_CREDIT_LIMIT,          0, gui_chart_t::MONEY,
	TT_MAX, ATC_HARD_CREDIT_LIMIT,          0, gui_chart_t::MONEY,
	TT_ALL, ATV_PROFIT_MARGIN,              0, gui_chart_t::PERCENT,
	TT_ALL, ATV_FUEL_COST,                  0, gui_chart_t::MONEY,
	TT_ALL, ATV_FUEL_COST,                  1, gui_chart_t::MONEY
};

static const sint8 cell_to_moneylabel[] =
{
	-1,   0,   1,  -1,  -1,
	-1,   2,   3,  -1,  -1,
	-1,   4,   5,  -1,  -1,
	-1,   6,   7,  -1,  -1,
	-1,  32,  33,  -1,  -1,
	-1,  -1,  -1,  -1,  -1,
	-1,   8,   9,  -1,  -1,
	-1,  10,  11,  -1,  -1,
	-1,  12,  13,  -1,  26,
	-1,  14,  15,  -1,  27,
	-1,  16,  17,  -1,  28,
	-1,  -1,  -1,  -1,  -1,
	-1,  18,  19,  -1,  29,
	-1,  20,  21,  -1,  30,
	-1,  22,  23,  -1,  31,
	-1,  24,  25,  -1,  -1
};


/// Helper method to query data from players statistics
sint64 money_frame_t::get_statistics_value(int tt, uint8 type, int yearmonth, bool monthly)
{
	const finance_t* finance = player->get_finance();
	if (tt == TT_MAX) {
		return monthly ? finance->get_history_com_month(yearmonth, type)
		               : finance->get_history_com_year( yearmonth, type);
	}
	else {
		assert(0 <= tt  &&  tt < TT_MAX);
		return monthly ? finance->get_history_veh_month((transport_type)tt, yearmonth, type)
		               : finance->get_history_veh_year( (transport_type)tt, yearmonth, type);
	}
}

class money_frame_label_t : public gui_label_buf_t
{
	uint8 transport_type;
	uint8 type;
	uint8 label_type;
	uint8 index;
	bool monthly;

public:
	money_frame_label_t(uint8 tt, uint8 t, uint8 lt, uint8 i, bool mon)
	: gui_label_buf_t(lt == gui_chart_t::STANDARD ? SYSCOL_TEXT : MONEY_PLUS, lt != gui_chart_t::MONEY ? gui_label_t::right : gui_label_t::money_right)
	, transport_type(tt), type(t), label_type(lt), index(i), monthly(mon)
	{
	}

	void update(money_frame_t *mf)
	{
		uint8 tt = transport_type == TT_ALL ? mf->transport_type_option : transport_type;
		sint64 value = mf->get_statistics_value(tt, type, index, monthly ? 1 : 0);
		PIXVAL color = value >= 0 ? (value > 0 ? MONEY_PLUS : SYSCOL_TEXT_UNUSED) : MONEY_MINUS;

		switch (label_type) {
			case gui_chart_t::MONEY:
				buf().append_money(value / 100.0);
				break;
			case gui_chart_t::PERCENT:
				buf().append(value / 100.0, 2);
				buf().append("%");
				break;
			case gui_chart_t::PAX_KM:
				buf().append(value / 10.0, 0);
				buf().append(translator::translate("pkm"));
				break;
			case gui_chart_t::TON_KM_MAIL:
				buf().append(value / 1000.0, 2);
				buf().append(translator::translate("tkm"));
				break;
			case gui_chart_t::TON_KM:
				buf().append(value / 10.0, 0);
				buf().append(translator::translate("tkm"));
				break;
			default:
				buf().append(value * 1.0, 0);
		}
		gui_label_buf_t::update();
		set_color(color);
	}
};


static const char *const accrual_pl_name[money_frame_t::ACCRUAL_PL_ROWS] =
{
	"Revenue", "Operating costs", "Operating profit", "Depreciation",
	"Operating profit after depreciation", "Interest", "Tax and fuel duty",
	"of which fuel duty", "Profit after depreciation and tax"
};

static const uint8 accrual_pl_color[money_frame_t::ACCRUAL_PL_ROWS] =
{
	COL_REVENUE, COL_OPERATION, COL_PROFIT, COL_MAINTENANCE,
	COL_CASH_FLOW, COL_INTEREST, COL_LIGHT_PURPLE, COL_DARK_SLATEBLUE, COL_WEALTH
};

static const char *const accrual_pl_tooltip[money_frame_t::ACCRUAL_PL_ROWS] =
{
	"Operating revenue from passenger, mail and goods transport",
	"Distance-based vehicle maintenance, fixed vehicle maintenance, fuel, fuel duty, staff, infrastructure maintenance and tolls",
	"Revenue less operating costs",
	"Pooled depreciation charge; no cash effect",
	"Operating profit less the depreciation charge",
	"Interest paid on secured debt and the overdraft, less interest received",
	"Corporation tax plus fuel duty. Fuel duty is already deducted in operating costs; this heading groups the two tax charges.",
	"Fuel duty already deducted in operating costs and therefore not deducted again in the profit after tax line",
	"Operating profit after depreciation, interest and corporation tax"
};

static const char *const balance_sheet_name[money_frame_t::ACCRUAL_BS_ROWS] =
{
	"Cash balance", "Vehicles at sale value", "Infrastructure at book value",
	"Secured debt", "Overdraft", "Equity"
};


/// A profit-and-loss figure for the current or previous year/month.
class accrual_frame_label_t : public gui_label_buf_t
{
	uint8 row;
	uint8 period;
	bool monthly;

public:
	accrual_frame_label_t(uint8 row_, uint8 period_, bool monthly_)
	: gui_label_buf_t(MONEY_PLUS, gui_label_t::money_right)
	, row(row_), period(period_), monthly(monthly_)
	{
	}

	void update(money_frame_t *mf)
	{
		buf().append_money(mf->get_accrual_value(row, period, monthly) / 100.0);
		gui_label_buf_t::update();
	}
};


/// A current balance-sheet figure.
class balance_frame_label_t : public gui_label_buf_t
{
	uint8 row;

public:
	balance_frame_label_t(uint8 row_)
	: gui_label_buf_t(MONEY_PLUS, gui_label_t::money_right)
	, row(row_)
	{
	}

	void update(money_frame_t *mf)
	{
		buf().append_money(mf->get_balance_sheet_value(row) / 100.0);
		gui_label_buf_t::update();
	}
};


sint64 money_frame_t::get_accrual_value(uint8 row, int period, bool monthly) const
{
	const finance_t *const finance = player->get_finance();
	const sint64 revenue = monthly ? finance->get_history_veh_month(TT_ALL, period, ATV_REVENUE_TRANSPORT)
	                               : finance->get_history_veh_year (TT_ALL, period, ATV_REVENUE_TRANSPORT);
	const sint64 operating_costs = monthly ? finance->get_history_veh_month(TT_ALL, period, ATV_EXPENDITURE)
	                                      : finance->get_history_veh_year (TT_ALL, period, ATV_EXPENDITURE);
	const sint64 operating_profit = monthly ? finance->get_history_veh_month(TT_ALL, period, ATV_OPERATING_PROFIT)
	                                       : finance->get_history_veh_year (TT_ALL, period, ATV_OPERATING_PROFIT);
	const sint64 depreciation = monthly ? finance->get_history_com_month(period, ATC_DEPRECIATION)
	                                   : finance->get_history_com_year (period, ATC_DEPRECIATION);
	const sint64 interest = monthly ? finance->get_history_com_month(period, ATC_INTEREST)
	                               : finance->get_history_com_year (period, ATC_INTEREST);
	const sint64 tax = monthly ? finance->get_history_com_month(period, ATC_TAX)
	                          : finance->get_history_com_year (period, ATC_TAX);
	const sint64 fuel_duty = monthly ? finance->get_history_veh_month(TT_ALL, period, ATV_FUEL_DUTY)
	                                : finance->get_history_veh_year (TT_ALL, period, ATV_FUEL_DUTY);

	switch (row)
	{
		case 0: return revenue;
		case 1: return operating_costs;
		case 2: return operating_profit;
		case 3: return depreciation;
		case 4: return operating_profit + depreciation;
		case 5: return interest;
		case 6: return tax + fuel_duty;
		case 7: return fuel_duty;
		case 8: return operating_profit + depreciation + interest + tax;
		default: return 0;
	}
}


sint64 money_frame_t::get_balance_sheet_value(uint8 row)
{
	finance_t *const finance = player->get_finance();
	const sint64 cash = finance->get_history_com_month(0, ATC_CASH);
	const sint64 vehicles = finance->get_financial_assets();
	const sint64 infrastructure = finance->get_asset_value(TT_ALL);
	const sint64 secured_debt = finance->get_total_secured_debt();

	switch (row)
	{
		case 0: return cash;
		case 1: return vehicles;
		case 2: return infrastructure;
		case 3: return -secured_debt;
		case 4: return cash < 0 ? cash : 0;
		case 5: return cash + vehicles + infrastructure - secured_debt;
		default: return 0;
	}
}


void money_frame_t::fill_accrual_chart_tables()
{
	for (uint8 i = 0; i < money_frame_t::ACCRUAL_PL_ROWS; i++)
	{
		for (int j = 0; j < MAX_PLAYER_HISTORY_MONTHS; j++)
		{
			accrual_table_month[j][i] = get_accrual_value(i, j, true);
		}
		for (int j = 0; j < MAX_PLAYER_HISTORY_YEARS; j++)
		{
			accrual_table_year[j][i] = get_accrual_value(i, j, false);
		}
	}
}


void money_frame_t::build_cash_view(gui_aligned_container_t *view, gui_chart_t *view_chart, sint64 (*table)[MAX_PLAYER_COST_BUTTON], bool monthly, button_t *buttons[])
{
	view->set_table_layout(1, 0);
	view->add_table(5, FINANCE_TABLE_ROWS + 1);

	view->new_component<gui_empty_t>();
	view->new_component<gui_label_t>(monthly ? "This Month" : "This Year", SYSCOL_TEXT_HIGHLIGHT);
	view->new_component<gui_label_t>(monthly ? "Last Month" : "Last Year", SYSCOL_TEXT_HIGHLIGHT);
	view->new_component<gui_empty_t>();
	view->new_component<gui_empty_t>();

	uint8 k = 0;
	for (uint8 r = 0; r < FINANCE_TABLE_ROWS; r++)
	{
		for (uint8 c = 0; c < 5; c++, k++)
		{
			const sint8 cost = cell_to_buttons[k];
			const sint8 l = cell_to_moneylabel[k];
			if (cost >= 0)
			{
				const int curve_type = cost_type[3*cost+2];
				const int curve_precision = (curve_type == gui_chart_t::STANDARD) ? 0 : (curve_type == gui_chart_t::MONEY || curve_type == gui_chart_t::PERCENT) ? 2 : (curve_type == gui_chart_t::TON_KM_MAIL) ? 3 : 1;
				const sint16 curve = view_chart->add_curve(color_idx_to_rgb(cost_type_color[cost]), *table, MAX_PLAYER_COST_BUTTON, cost,
					monthly ? MAX_PLAYER_HISTORY_MONTHS : MAX_PLAYER_HISTORY_YEARS, curve_type, false, true, curve_precision);

				button_t *b;
				if (!monthly)
				{
					b = view->new_component<button_t>();
					b->init(button_t::box_state_automatic | button_t::flexible, cost_type_name[cost]);
					b->set_tooltip(cost_tooltip[cost]);
					b->background_color = color_idx_to_rgb(cost_type_color[cost]);
					b->pressed = false;
					buttons[cost] = b;
				}
				else
				{
					b = buttons[cost];
					view->add_component(b);
				}
				button_to_chart.append(b, view_chart, curve);
			}
			else if (l >= 0)
			{
				money_labels.append(view->new_component<money_frame_label_t>(label_type[4*l], label_type[4*l+1], label_type[4*l+3], label_type[4*l+2], monthly));
			}
			else
			{
				if (monthly && r == 2 && c == 3)
				{
					view->new_component<gui_label_t>("Next Month", SYSCOL_TEXT_HIGHLIGHT);
				}
				else if (monthly && r == 3 && c == 3)
				{
					view->add_component(&maintenance_money);
				}
				else if (r == 5 && c == 4)
				{
					view->new_component<gui_label_t>("This Year", SYSCOL_TEXT_HIGHLIGHT);
				}
				else
				{
					view->new_component<gui_empty_t>();
				}
			}
		}
	}
	view->end_table();
	view->new_component<gui_margin_t>(LINESPACE / 2);
	view->add_component(view_chart);
}


void money_frame_t::build_accrual_view(gui_aligned_container_t *view, gui_chart_t *view_chart, sint64 (*table)[ACCRUAL_SERIES], bool monthly, button_t *buttons[])
{
	view->set_table_layout(1, 0);
	view->add_table(5, money_frame_t::ACCRUAL_PL_ROWS + 1);

	view->new_component<gui_empty_t>();
	view->new_component<gui_label_t>(monthly ? "This Month" : "This Year", SYSCOL_TEXT_HIGHLIGHT);
	view->new_component<gui_label_t>(monthly ? "Last Month" : "Last Year", SYSCOL_TEXT_HIGHLIGHT);
	view->new_component<gui_label_t>("Current", SYSCOL_TEXT_HIGHLIGHT);
	view->new_component<gui_empty_t>();

	for (uint8 r = 0; r < money_frame_t::ACCRUAL_PL_ROWS; r++)
	{
		const sint16 curve = view_chart->add_curve(color_idx_to_rgb(accrual_pl_color[r]), *table, ACCRUAL_SERIES, r,
			monthly ? MAX_PLAYER_HISTORY_MONTHS : MAX_PLAYER_HISTORY_YEARS, gui_chart_t::MONEY, false, true, 2);

		button_t *b;
		if (!monthly)
		{
			b = view->new_component<button_t>();
			b->init(button_t::box_state_automatic | button_t::flexible, accrual_pl_name[r]);
			b->set_tooltip(accrual_pl_tooltip[r]);
			b->background_color = color_idx_to_rgb(accrual_pl_color[r]);
			b->pressed = false;
			buttons[r] = b;
		}
		else
		{
			b = buttons[r];
			view->add_component(b);
		}
		accrual_button_to_chart.append(b, view_chart, curve);

		accrual_labels.append(view->new_component<accrual_frame_label_t>(r, 0, monthly));
		accrual_labels.append(view->new_component<accrual_frame_label_t>(r, 1, monthly));

		if (r < money_frame_t::ACCRUAL_BS_ROWS)
		{
			view->new_component<gui_label_t>(balance_sheet_name[r]);
			balance_labels.append(view->new_component<balance_frame_label_t>(r));
		}
		else
		{
			view->new_component<gui_empty_t>();
			view->new_component<gui_empty_t>();
		}
	}
	view->end_table();
	view->new_component<gui_margin_t>(LINESPACE / 2);

	// The accrual table is wider than the cash table. Keep the chart at the
	// cash chart's effective width so the year labels do not crowd together.
	view->add_table(2, 1);
	view->add_component(view_chart);
	view->new_component<gui_margin_t>(80);
	view->end_table();
}



void money_frame_t::fill_chart_tables()
{
	// fill tables for chart curves
	for (int i = 0; i<MAX_PLAYER_COST_BUTTON; i++) {
		const uint8 tt = cost_type[3*i+1] == TT_ALL ? transport_type_option : cost_type[3*i+1];

		for(int j=0; j<MAX_PLAYER_HISTORY_MONTHS; j++) {
			chart_table_month[j][i] = get_statistics_value(tt, cost_type[3*i], j, true);
		}

		for(int j=0; j<MAX_PLAYER_HISTORY_YEARS; j++) {
			chart_table_year[j][i] =  get_statistics_value(tt, cost_type[3*i], j, false);
		}
	}

	fill_accrual_chart_tables();
}


bool money_frame_t::is_chart_table_zero(int ttoption)
{
	if (player->get_finance()->get_maintenance_with_bits((transport_type)ttoption) != 0) {
		return false;
	}
	// search for any non-zero values
	for (int i = 0; i<MAX_PLAYER_COST_BUTTON; i++) {
		const uint8 tt = cost_type[3*i+1] == TT_ALL ? ttoption : cost_type[3*i+1];

		if (tt == TT_MAX  &&  ttoption != TT_ALL) {
			continue;
		}

		for(int j=0; j<MAX_PLAYER_HISTORY_MONTHS; j++) {
			if (get_statistics_value(tt, cost_type[3*i], j, true) != 0) {
				return false;
			}
		}

		for(int j=0; j<MAX_PLAYER_HISTORY_YEARS; j++) {
			if (get_statistics_value(tt, cost_type[3*i], j, false) != 0) {
				return false;
			}
		}
	}
	return true;
}

#define L_VALUE_CELL_WIDTH proportional_string_width("8,888.8km")
void money_frame_t::init_stats()
{
	uint8 active_wt_count = 0;
	for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
		if( depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) ) ) {
			active_wt_count++;
		}
	}
	cont_stats.set_table_layout(1,0);
	cont_stats.new_component<gui_heading_t>("Monthly maintenance cost details", SYSCOL_TEXT, get_titlecolor(), 2);
	cont_stats.add_table(active_wt_count+3,0)->set_spacing( scr_size(D_H_SPACE,1) );
	{
		// 0. header (symbol)
		cont_stats.new_component<gui_margin_t>(10);
		cont_stats.new_component<gui_margin_t>(10);
		// symbol
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.new_component<gui_waytype_image_box_t>( finance_t::translate_tt_to_waytype((transport_type)(i+1)), true );
			}
		}
		cont_stats.new_component<gui_label_t>("Total", SYSCOL_TEXT_TITLE, gui_label_t::centered);

		//-- buildings
		// 1-2. depots
		bt_access_depotlist.init(button_t::arrowright_state, "");
		bt_access_depotlist.add_listener(this);
		cont_stats.add_component(&bt_access_depotlist);
		cont_stats.new_component<gui_label_t>("Depots")->set_tooltip(translator::translate("Number of depots per way type, and those monthly maintenance costs."));
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_depots[i]);
				lb_depots[i].set_align(gui_label_t::right);
			}
		}
		lb_total_depots.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_total_depots);

		cont_stats.new_component<gui_empty_t>();
		cont_stats.new_component<gui_empty_t>();
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_depots_maint[i]);
				lb_depots_maint[i].set_align(gui_label_t::right);
			}
		}
		lb_total_depot_maint.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_total_depot_maint);
		cont_stats.new_component_span<gui_margin_t>(0, LINESPACE / 2, active_wt_count+3);

		// 3. station counts
		bt_access_haltlist.init(button_t::arrowright_state, "");
		bt_access_haltlist.add_listener(this);
		cont_stats.add_component(&bt_access_haltlist);
		cont_stats.new_component<gui_label_t>("Stops")->set_tooltip(translator::translate("hlptxt_mf_stations"));
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_station_counts[i]);
				lb_station_counts[i].set_align(gui_label_t::right);
				lb_station_counts[i].set_min_size(scr_size(L_VALUE_CELL_WIDTH,D_LABEL_HEIGHT));
			}
		}
		lb_total_halts.set_align(gui_label_t::right);
		lb_total_halts.set_min_size(scr_size(L_VALUE_CELL_WIDTH, D_LABEL_HEIGHT));
		cont_stats.add_component(&lb_total_halts);

		cont_stats.new_component_span<gui_empty_t>(active_wt_count+2);
		lb_total_halt_maint.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_total_halt_maint);
		cont_stats.new_component_span<gui_margin_t>(0, LINESPACE / 2, active_wt_count+3);

		// 4. signalbox
		bt_access_signalboxlist.init(button_t::arrowright_state, "");
		bt_access_signalboxlist.add_listener(this);
		cont_stats.add_component(&bt_access_signalboxlist);
		cont_stats.new_component<gui_label_t>("Signalboxes")->set_tooltip(translator::translate("Number of signalboxes and total monthly maintenance costs."));
		cont_stats.new_component_span<gui_empty_t>(active_wt_count);
		lb_signalbox_count.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_signalbox_count);

		cont_stats.new_component_span<gui_empty_t>(active_wt_count+2);
		lb_signalbox_maint.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_signalbox_maint);

		// divider
		cont_stats.new_component_span<gui_divider_t>(active_wt_count+3);

		// way and way objects
		// 5-6. way total distance (tiles)
		cont_stats.new_component<gui_empty_t>();
		cont_stats.new_component<gui_label_t>("way_distances")->set_tooltip(translator::translate("hlptxt_mf_way_distances"));
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_way_distances[i]);
				lb_way_distances[i].set_align(gui_label_t::right);
			}
		}
		cont_stats.new_component<gui_empty_t>();

		cont_stats.new_component<gui_empty_t>();
		cont_stats.new_component<gui_empty_t>();
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_way_maintenances[i]);
				lb_way_maintenances[i].set_align(gui_label_t::right);
			}
		}
		lb_total_way_maint.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_total_way_maint);
		cont_stats.new_component_span<gui_margin_t>(0, LINESPACE/2, active_wt_count+3);

		// 4-5. electrification  distance (tiles)
		cont_stats.new_component<gui_empty_t>();
		cont_stats.new_component<gui_label_t>("Electrified Distances")->set_tooltip(translator::translate("hlptxt_mf_electrified_distances"));
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_electrified_distances[i]);
				lb_electrified_distances[i].set_align(gui_label_t::right);
			}
		}
		cont_stats.new_component<gui_empty_t>();

		cont_stats.new_component<gui_empty_t>();
		cont_stats.new_component<gui_empty_t>();
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_electrification_maint[i]);
				lb_electrification_maint[i].set_align(gui_label_t::right);
			}
		}
		lb_total_electrification_maint.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_total_electrification_maint);
		cont_stats.new_component_span<gui_margin_t>(0, LINESPACE/2, active_wt_count+3);

		// 12. signals/signs
		cont_stats.new_component<gui_empty_t>();
		cont_stats.new_component<gui_label_t>("Signals/signs")->set_tooltip(translator::translate("Number of signals and signs per way type, and those monthly maintenance costs."));
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_sign_counts[i]);
				lb_sign_counts[i].set_align(gui_label_t::right);
			}
		}
		lb_own_sign_count.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_own_sign_count);

		cont_stats.new_component<gui_empty_t>();
		cont_stats.new_component<gui_empty_t>();
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_sign_maint[i]);
				lb_sign_maint[i].set_align(gui_label_t::right);
			}
		}
		lb_total_sign_maint.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_total_sign_maint);

		// divider
		cont_stats.new_component_span<gui_divider_t>(active_wt_count+3);

		// 8. lines
		bt_access_schedulelist.init(button_t::arrowright_state, "");
		bt_access_schedulelist.add_listener(this);
		cont_stats.add_component(&bt_access_schedulelist);
		cont_stats.new_component<gui_label_t>("Active lines")->set_tooltip(translator::translate("Number of active lines per way type."));
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_line_counts[i]);
				lb_line_counts[i].set_align(gui_label_t::right);
			}
		}
		lb_total_active_lines.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_total_active_lines);
		cont_stats.new_component_span<gui_margin_t>(0, LINESPACE/2, active_wt_count+3);

		// 9. convoys
		bt_access_convoylist.init(button_t::arrowright_state, "");
		bt_access_convoylist.add_listener(this);
		cont_stats.add_component(&bt_access_convoylist);
		cont_stats.new_component<gui_label_t>("Convois")->set_tooltip(translator::translate("Number of convoys per way type, and inactive convoys number in parentheses."));
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				lb_convoy_counts[i].set_align(gui_label_t::right);
				cont_stats.add_component(&lb_convoy_counts[i]);
			}
		}
		lb_own_convoy_count.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_own_convoy_count);
		cont_stats.new_component_span<gui_margin_t>(0, LINESPACE/2, active_wt_count+3);

		// 10-11. vehicles
		cont_stats.new_component<gui_empty_t>();
		cont_stats.new_component<gui_label_t>("Vehicles")->set_tooltip(translator::translate("Number of vehicles per way type, and those monthly maintenance costs."));
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_vehicle_counts[i]);
				lb_vehicle_counts[i].set_align(gui_label_t::right);
			}
		}
		lb_own_vehicle_count.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_own_vehicle_count);

		cont_stats.new_component<gui_empty_t>();
		cont_stats.new_component<gui_empty_t>();
		for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
			if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
				cont_stats.add_component(&lb_vehicle_maint[i]);
				lb_vehicle_maint[i].set_align(gui_label_t::right);
			}
		}
		lb_total_veh_maint.set_align(gui_label_t::right);
		cont_stats.add_component(&lb_total_veh_maint);
	}
	cont_stats.end_table();
}

money_frame_t::money_frame_t(player_t *player) :
	gui_frame_t( translator::translate("Finanzen"), player),
	maintenance_money(MONEY_PLUS, gui_label_t::money_right),
	scenario_desc(SYSCOL_TEXT_HIGHLIGHT, gui_label_t::left),
	scenario_completion(SYSCOL_TEXT, gui_label_t::left),
	warn(SYSCOL_TEXT_STRONG, gui_label_t::centered),
	scrolly_stats(&cont_stats, true),
	transport_type_option(0),
	accounting_basis(0)
{
	if(welt->get_player(0)!=player) {
		money_frame_title.printf(translator::translate("Finances of %s"), translator::translate(player->get_name()) );
		set_name(money_frame_title);
	}

	this->player = player;

	set_table_layout(1,0);

	// scenario name
	if(player->get_player_nr()!=1  &&  welt->get_scenario()->active()) {

		add_table(3,1);
		new_component<gui_label_t>("Scenario_", SYSCOL_TEXT_HIGHLIGHT);
		add_component(&scenario_desc);
		add_component(&scenario_completion);
		end_table();
	}

	// select transport type
	gui_aligned_container_t *top = add_table(7,1);
	{
		transport_type_label = new_component<gui_label_t>("Show finances for transport type");

		transport_type_c.set_focusable( false );

		for(int i=0, count=0; i<TT_MAX; ++i) {
			if (!is_chart_table_zero(i)) {
				transport_type_c.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(translator::translate(finance_t::transport_type_values[i]), SYSCOL_TEXT);
				transport_types[ count++ ] = i;
			}
		}

		add_component(&transport_type_c);
		transport_type_c.add_listener( this );

		transport_type_c.set_selection(0);
		top->set_focus( &transport_type_c );
		set_focus(top);

		new_component<gui_fill_t>();

		bt_open_ranking.init(button_t::roundbox_state, "Player ranking");
		if (skinverwaltung_t::open_window) {
			bt_open_ranking.set_image(skinverwaltung_t::open_window->get_image_id(0));
			bt_open_ranking.set_image_position_right(true);
		}	bt_open_ranking.add_listener(this);
		bt_open_ranking.set_tooltip(translator::translate("Open the player ranking dialog"));
		add_component(&bt_open_ranking);

		bt_open_prices.init(button_t::roundbox_state, "Prices and rates");
		if (skinverwaltung_t::open_window) {
			bt_open_prices.set_image(skinverwaltung_t::open_window->get_image_id(0));
			bt_open_prices.set_image_position_right(true);
		}	bt_open_prices.add_listener(this);
		bt_open_prices.set_tooltip(translator::translate("Open the prices and rates dialog"));
		add_component(&bt_open_prices);

		bt_open_loans.init(button_t::roundbox_state, "Financing");
		if (skinverwaltung_t::open_window) {
			bt_open_loans.set_image(skinverwaltung_t::open_window->get_image_id(0));
			bt_open_loans.set_image_position_right(true);
		}	bt_open_loans.add_listener(this);
		bt_open_loans.set_tooltip(translator::translate("Open the borrowing dialog"));
		add_component(&bt_open_loans);

		add_component(&headquarter);
		headquarter.init(button_t::roundbox, "", scr_coord(0,0), D_BUTTON_SIZE);
		headquarter.add_listener(this);
	}
	end_table();

	// Total secured debt, the detailed borrowing being in the borrowing window,
	// and the company founding date derived from the company age.
	{
		add_table(4, 1);
		new_component<gui_label_t>("Debt");
		add_component(&lb_debt);
		new_component<gui_label_t>("Estd.");
		gui_label_buf_t *founding = new_component<gui_label_buf_t>();
		const uint32 founding_month = welt->get_current_month() - player->get_player_age();
		founding->buf().printf("%s %u", translator::get_month_name(founding_month % 12), founding_month / 12);
		founding->update();
		end_table();
	}

	// Accounting basis: cash flow or accruals, applied to both tabs.
	{
		add_table(4, 1);
		new_component<gui_label_t>("Accounting basis");
		bt_basis_cash.init(button_t::roundbox_state, "Cash accounting");
		bt_basis_cash.add_listener(this);
		bt_basis_cash.set_tooltip(translator::translate("Show cash received and paid in the period"));
		add_component(&bt_basis_cash);

		bt_basis_accruals.init(button_t::roundbox_state, "Accrual accounting");
		bt_basis_accruals.add_listener(this);
		bt_basis_accruals.set_tooltip(translator::translate("Show revenue and costs when earned and incurred, including depreciation"));
		add_component(&bt_basis_accruals);

		new_component<gui_fill_t>();
		end_table();
	}

	// The Years and Months tabs each hold a cash view and an accrual view; the
	// accounting basis buttons show one pair at a time.
	container_year.set_table_layout(1, 0);
	container_month.set_table_layout(1, 0);
	container_year.add_component(&cash_year);
	container_year.add_component(&accrual_year);
	container_month.add_component(&cash_month);
	container_month.add_component(&accrual_month);

	// .. put the same buttons in both containers
	button_t* buttons[MAX_PLAYER_COST_BUTTON];
	button_t* accrual_buttons[money_frame_t::ACCRUAL_PL_ROWS];
	build_cash_view(&cash_year, &chart, chart_table_year, false, buttons);
	build_cash_view(&cash_month, &mchart, chart_table_month, true, buttons);
	build_accrual_view(&accrual_year, &accrual_chart, accrual_table_year, false, accrual_buttons);
	build_accrual_view(&accrual_month, &accrual_mchart, accrual_table_month, true, accrual_buttons);

	// tab panels
	// tab (month/year)
	year_month_tabs.add_tab( &container_year, translator::translate("Years"));
	year_month_tabs.add_tab( &container_month, translator::translate("Months"));
	// tab (stats)
	init_stats();
	update_stats(); // Needed to initialize size
	cont_stats.set_size(cont_stats.get_size());
	year_month_tabs.add_tab( &scrolly_stats, translator::translate("player_stats"));

	year_month_tabs.add_listener(this);

	// bankruptcy notice, common to both accounting bases
	add_component(&warn);
	warn.set_visible(false);

	add_component(&year_month_tabs);

	// recover button states
	if (bFilterStates.get_count() > 0) {
		for(uint8 i = 0; i<bFilterStates.get_count(); i++) {
			button_to_chart[i]->get_button()->pressed = bFilterStates[i] > 0;
			button_to_chart[i]->update();
		}
	}

	chart.set_min_size(scr_size(0 ,8*BUTTONSPACE));
	chart.set_dimension(MAX_PLAYER_HISTORY_YEARS, 10000);
	chart.set_seed(welt->get_last_year());
	chart.set_background(SYSCOL_CHART_BACKGROUND);

	mchart.set_min_size(scr_size(0,8*BUTTONSPACE));
	mchart.set_dimension(MAX_PLAYER_HISTORY_MONTHS, 10000);
	mchart.set_seed(0);
	mchart.set_background(SYSCOL_CHART_BACKGROUND);

	accrual_chart.set_min_size(scr_size(0, 8*BUTTONSPACE));
	accrual_chart.set_dimension(MAX_PLAYER_HISTORY_YEARS, 10000);
	accrual_chart.set_seed(welt->get_last_year());
	accrual_chart.set_background(SYSCOL_CHART_BACKGROUND);

	accrual_mchart.set_min_size(scr_size(0, 8*BUTTONSPACE));
	accrual_mchart.set_dimension(MAX_PLAYER_HISTORY_MONTHS, 10000);
	accrual_mchart.set_seed(0);
	accrual_mchart.set_background(SYSCOL_CHART_BACKGROUND);

	player->get_finance()->calc_finance_history();
	fill_chart_tables();
	update_labels();
	apply_accounting_basis();

	reset_min_windowsize();
	set_windowsize(get_min_windowsize());
	set_resizemode(diagonal_resize);
	resize(scr_size(0,0));
}


money_frame_t::~money_frame_t()
{
	bFilterStates.clear();
	// save button states
	for(gui_button_to_chart_t* b2c : button_to_chart.list()) {
		bFilterStates.append( b2c->get_button()->pressed ? 1 : 0);
	}
}

void money_frame_t::update_labels()
{
	for(money_frame_label_t* lb : money_labels) {
		lb->update(this);
	}

	for(accrual_frame_label_t* lb : accrual_labels) {
		lb->update(this);
	}

	for(balance_frame_label_t* lb : balance_labels) {
		lb->update(this);
	}

	// scenario
	if(player->get_player_nr()!=1  &&  welt->get_scenario()->active()) {
		welt->get_scenario()->update_scenario_texts();
		scenario_desc.buf().append( welt->get_scenario()->description_text );
		scenario_desc.buf().append( ":" );
		scenario_desc.update();

		sint32 percent = welt->get_scenario()->get_completion(player->get_player_nr());
		if (percent >= 0) {
			scenario_completion.buf().printf(translator::translate("Scenario complete: %i%%"), percent );
		}
		else {
			scenario_completion.buf().printf(translator::translate("Scenario lost!"));
		}
		scenario_completion.update();
	}

	// update headquarter button
	headquarter.disable();
	/*if(  player->get_ai_id()!=player_t::HUMAN  ) {
		headquarter.set_tooltip( "Configure AI setttings" );
		headquarter.set_text( "Configure AI" );
		headquarter.enable();
	}
	else {*/
	if (player->get_ai_id() == player_t::HUMAN) {
		koord pos = player->get_headquarter_pos();
		headquarter.set_text( pos != koord::invalid ? "show HQ" : "build HQ" );
		headquarter.set_tooltip( NULL );

		if (pos == koord::invalid) {
			if(player == welt->get_active_player()) {
				// Reuse the structured tooltip from tool_headquarter_t.
				headquarter_tooltip.clear();
				tool_t::general_tool[TOOL_HEADQUARTER]->build_tooltip(headquarter_tooltip, player);
				if(!headquarter_tooltip.empty()) {
					// only true, if the headquarter can be built/updated
					headquarter.set_tooltip( headquarter_tooltip );
					headquarter.enable();
				}

			}
		}
		else {
			headquarter.enable();
		}
	}

	// current maintenance
	double maintenance = player->get_finance()->get_maintenance_with_bits((transport_type)transport_type_option) / 100.0;
	maintenance_money.append_money(-maintenance);
	maintenance_money.update();

	// warning/success messages
	bool visible = warn.is_visible();

	if (player->check_solvency() == player_t::in_administration)
	{
		warn.set_color(COL_DARK_BLUE);
		warn.buf().append(translator::translate("in_administration"));
		warn.set_visible(true);
	}
	else if (player->check_solvency() == player_t::in_liquidation)
	{
		warn.set_color(COL_DARK_RED);
		warn.buf().append(translator::translate("in_liquidation"));
		warn.set_visible(true);
	}
	else if (player->get_finance()->get_history_com_month(0, ATC_CASH) < player->get_finance()->get_history_com_month(0, ATC_SOFT_CREDIT_LIMIT))
	{
		warn.set_color(MONEY_MINUS);
		warn.buf().append(translator::translate("Credit limit exceeded"));
		warn.set_visible(true);
	}
	else if (player->get_finance()->get_history_com_year(0, ATC_NETWEALTH) * 10 < welt->get_settings().get_starting_money(welt->get_current_month() / 12))
	{
		warn.set_color(MONEY_MINUS);
		warn.buf().append( translator::translate("Net wealth near zero") );
		warn.set_visible(true);
	}
	else if (player->get_account_overdrawn())
	{
		warn.set_color(COL_YELLOW);
		warn.buf().printf(translator::translate("On loan since %i month(s)"), player->get_account_overdrawn() );
		warn.set_visible(true);
	}
	else {
		warn.set_visible(false);
	}
	warn.update();
	if (visible != warn.is_visible()) {
		resize(scr_size(0,0));
	}
}

void money_frame_t::update_stats()
{
	// reset data
	for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
		tt_halt_counts[i] = 0;
		tt_way_length[i] = 0;
		tt_way_maint[i] = 0;
		tt_electrified_len[i] = 0;
		tt_electrification_maint[i] = 0;
		tt_convoy_counts[i] = 0;
		tt_inactive_convoy_counts[i] = 0;
		tt_vehicle_counts[i] = 0;
		tt_vehicle_maint[i] = 0;
		tt_depot_counts[i] = 0;
		tt_depot_maint[i] = 0;
		tt_sign_counts[i] = 0;
		tt_sign_maint[i] = 0;
	}
	/*
	memset(tt_halt_counts,            0, sizeof(tt_halt_counts));
	memset(tt_way_length,             0, sizeof(tt_way_length));
	memset(tt_way_maint,              0, sizeof(tt_way_maint));
	memset(tt_electrified_len,        0, sizeof(tt_electrified_len));
	memset(tt_electrification_maint,  0, sizeof(tt_electrification_maint));
	memset(tt_convoy_counts,          0, sizeof(tt_convoy_counts));
	memset(tt_inactive_convoy_counts, 0, sizeof(tt_inactive_convoy_counts));
	memset(tt_vehicle_counts,         0, sizeof(tt_vehicle_counts));
	memset(tt_vehicle_maint,          0, sizeof(tt_vehicle_maint));
	memset(tt_depot_counts,           0, sizeof(tt_depot_counts));
	memset(tt_depot_maint,            0, sizeof(tt_depot_maint));
	memset(tt_sign_counts,            0, sizeof(tt_sign_counts));
	memset(tt_sign_maint,             0, sizeof(tt_sign_maint));
	*/
	// Collect data
	uint16 total_halts=0;
	sint64 total_halt_maint=0;
	sint64 total_way_maintenance = 0;
	sint64 total_electrification_maintenance = 0;
	uint16 total_own_convoys = 0;
	uint32 total_own_vehicles = 0;
	uint32 total_depots = 0;
	sint64 total_depot_maintenance=0;
	sint64 total_vehicle_maintenance = 0;
	sint64 total_sign_maintenance = 0;
	uint16 total_own_signalboxes = 0;
	sint64 total_signalbox_maintenance = 0;

	// - stations
	for(halthandle_t const halt :  haltestelle_t::get_alle_haltestellen()) {
		if (halt->get_owner() == player) {
			for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
				if (finance_t::translate_tt_to_waytype((transport_type)(i+1)) ==road_wt) {
					if (halt->get_station_type() & haltestelle_t::busstop || halt->get_station_type() & haltestelle_t::loadingbay) {
						tt_halt_counts[i]++;
					}
				}
				else if (halt->get_station_type() & simline_t::linetype_to_stationtype[simline_t::waytype_to_linetype( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )]) {
					tt_halt_counts[i]++;
				}
			}
			total_halts++;
			total_halt_maint += halt->calc_maintenance();
		}
	}
	// - depot & vehicle
	for(depot_t* const depot : depot_t::get_depot_list()) {
		if (depot->get_owner_nr() == player->get_player_nr()) {
			const uint8 tt_idx = finance_t::translate_waytype_to_tt(depot->get_waytype())-1;
			tt_depot_counts[tt_idx]++;
			const sint64 depot_maint = depot->get_tile()->get_desc()->get_maintenance_milli_nominal();
			total_depot_maintenance += depot_maint;
			tt_depot_maint[tt_idx] += depot_maint;
			total_depots++;
			// all vehicles stored in depot not part of a convoi
			tt_vehicle_counts[tt_idx] += depot->get_vehicle_list().get_count();
			total_own_vehicles += depot->get_vehicle_list().get_count();
			for(vehicle_t* vehicle : depot->get_vehicle_list()) {
				total_vehicle_maintenance += vehicle->get_fixed_cost(welt);
				tt_vehicle_maint[tt_idx] += vehicle->get_fixed_cost(welt);
			}
		}
	}
	// - convoys
	for(convoihandle_t const cnv : welt->convoys()) {
		if (cnv->get_owner() == player) {
			const uint8 tt_idx = finance_t::translate_waytype_to_tt(cnv->front()->get_desc()->get_waytype())-1;
			tt_convoy_counts[tt_idx]++;
			if (cnv->in_depot()) {
				tt_inactive_convoy_counts[tt_idx]++;
			}
			tt_vehicle_counts[tt_idx] += cnv->get_vehicle_count();
			total_own_vehicles += cnv->get_vehicle_count();
			total_own_convoys++;
			tt_vehicle_maint[tt_idx] += cnv->get_fixed_cost();
			total_vehicle_maintenance+=cnv->get_fixed_cost();
		}
	}
	// - signalboxes
	for(signalbox_t* const sigb : signalbox_t::all_signalboxes) {
		if (sigb->get_owner() == player && sigb->get_first_tile() == sigb) {
			total_signalbox_maintenance += welt->lookup(sigb->get_pos())->get_building()->get_tile()->get_desc()->get_maintenance_milli_nominal();
			total_own_signalboxes++;
		}
	}
	// - way & electrification
	for(auto & way : weg_t::get_alle_wege()) {
		const uint8 tt_idx = finance_t::translate_waytype_to_tt(way->get_desc()->get_finance_waytype())-1;
		if (tt_idx >= TT_MAX_VEH-1) {
			continue;
		}
		const grund_t* gr = welt->lookup(way->get_pos());
		if (way->get_owner()==player) {
			sint64 maint = way->get_desc()->get_maintenance_milli();

			if( gr->ist_bruecke() ) {
				if( bruecke_t* bridge = gr->find<bruecke_t>(1) ) {
					maint += bridge->get_desc()->get_maintenance_milli();
				}
			}
			if( gr->ist_tunnel() ) {
				if( tunnel_t* tunnel = gr->find<tunnel_t>(1) ) {
					maint += tunnel->get_desc()->get_maintenance_milli();
				}
			}

			if(way->is_diagonal()){
				maint *= 10;
				maint /= 14;
				tt_way_length[tt_idx]+=7;
			}
			else {
				tt_way_length[tt_idx]+=10;
			}
			total_way_maintenance += maint;
			tt_way_maint[tt_idx]  += maint;
		}
		// way and electrification object owners can be different
		if (way->is_electrified()) {
			const wayobj_t *wo = gr->get_wayobj(way->get_waytype());
			if (wo->get_owner() == player) {
				sint64 wo_maint = wo->get_desc()->get_maintenance_milli();
				if (way->is_diagonal()) {
					tt_electrified_len[tt_idx] += 7;
					wo_maint *= 10;
					wo_maint /= 14;
				}
				else {
					tt_electrified_len[tt_idx] += 10;
				}
				tt_electrification_maint[tt_idx] += wo_maint;
				total_electrification_maintenance += wo_maint;
			}
		}
		if (way->has_sign()) {
			const roadsign_t* rs = gr->find<roadsign_t>();
			if (rs->get_owner()==player) {
				tt_sign_counts[tt_idx]++;
				tt_sign_maint[tt_idx]+= rs->get_desc()->get_maintenance_milli();
			}
		}
		if (way->has_signal()) {
			const signal_t* sig = gr->find<signal_t>();
			if (sig->get_owner() == player) {
				tt_sign_counts[tt_idx]++;
				tt_sign_maint[tt_idx] += sig->get_desc()->get_maintenance_milli();
			}
		}
	}


	// The maintenance arrays hold thousandths of a Simucent, so the display
	// expressions below divide by 1000 as well as by 100.
	// Update table(labels)
	uint32 active_lines = 0;
	for (uint8 i = 0; i < TT_MAX_VEH-1; i++) {
		if (depotlist_frame_t::is_available_wt( finance_t::translate_tt_to_waytype((transport_type)(i+1)) )) {
			// depots
			if (tt_depot_counts[i]) {
				lb_depots[i].buf().printf("%u", tt_depot_counts[i]);
				lb_depots_maint[i].buf().append_money((double)welt->get_inflation_adjusted_price(welt->get_timeline_year_month(), welt->calc_adjusted_monthly_figure(tt_depot_maint[i]), buildings) / 100000.0);
			}
			else {
				lb_depots[i].buf().append("-");
			}
			lb_depots_maint[i].update();
			lb_depots[i].update();

			// halt
			if (tt_halt_counts[i]) {
				lb_station_counts[i].buf().printf("%u", tt_halt_counts[i]);
			}
			else {
				lb_station_counts[i].buf().append("-");
			}
			lb_station_counts[i].update();

			// way
			if (tt_way_length[i]) {
				lb_way_distances[i].buf().printf("%.1fkm", (double)(tt_way_length[i] * welt->get_settings().get_meters_per_tile()/10000.0));
				lb_way_maintenances[i].buf().append_money((double)welt->get_inflation_adjusted_price(welt->get_timeline_year_month(), welt->calc_adjusted_monthly_figure(tt_way_maint[i]), infrastructure) / 100000.0);
			}
			else {
				lb_way_distances[i].buf().append("-");
			}
			lb_way_distances[i].update();
			lb_way_maintenances[i].update();
			// electrification
			if (tt_electrified_len[i]) {
				lb_electrified_distances[i].buf().printf("%.1fkm", (double)(tt_electrified_len[i] * welt->get_settings().get_meters_per_tile() / 10000.0));
				lb_electrification_maint[i].buf().append_money((double)welt->get_inflation_adjusted_price(welt->get_timeline_year_month(), welt->calc_adjusted_monthly_figure(tt_electrification_maint[i]), infrastructure) / 100000.0);
			}
			else {
				lb_electrified_distances[i].buf().append("-");
			}
			lb_electrified_distances[i].update();
			lb_electrification_maint[i].update();

			// lines
			vector_tpl<linehandle_t> lines;
			player->simlinemgmt.get_lines(simline_t::waytype_to_linetype( finance_t::translate_tt_to_waytype((transport_type)(i+1)) ), &lines, 0, false);
			if (lines.get_count()) {
				lb_line_counts[i].buf().append(lines.get_count());
				active_lines+=lines.get_count();
			}
			else {
				lb_line_counts[i].buf().append("-");
			}
			lb_line_counts[i].update();

			// convoys
#ifdef DEBUG
			sint64 temp = player->get_finance()->get_history_veh_month((transport_type)(i + 1), 0, ATV_CONVOIS);
			if (temp != tt_convoy_counts[i]) {
				dbg->warning("money_frame_t::update_stats()", "player (tt:%u) convoy count mismatch - %i vs %i", i+1, temp, tt_convoy_counts[i]);
			}
#endif // DEBUG

			if (tt_convoy_counts[i]) {
				lb_convoy_counts[i].buf().printf("%u", tt_convoy_counts[i]);
				if (tt_inactive_convoy_counts[i]) {
					lb_convoy_counts[i].buf().printf("(%u)", tt_inactive_convoy_counts[i]);
				}
			}
			else {
				lb_convoy_counts[i].buf().append("-");
			}
			lb_convoy_counts[i].update();

			// vehicles
			if (tt_vehicle_counts[i]) {
				lb_vehicle_counts[i].buf().printf("%u", tt_vehicle_counts[i]);
				lb_vehicle_maint[i].buf().append_money((double)welt->calc_adjusted_monthly_figure(tt_vehicle_maint[i]) / 100.0);
			}
			else {
				lb_vehicle_counts[i].buf().append("-");
			}
			lb_vehicle_maint[i].update();
			lb_vehicle_counts[i].update();

			// signs
			if (tt_sign_counts[i]) {
				lb_sign_counts[i].buf().printf("%u", tt_sign_counts[i]);
				lb_sign_maint[i].buf().append_money((double)welt->get_inflation_adjusted_price(welt->get_timeline_year_month(), welt->calc_adjusted_monthly_figure(tt_sign_maint[i]), infrastructure) / 100000.0);
				total_sign_maintenance += tt_sign_maint[i];
			}
			else {
				lb_sign_counts[i].buf().append("-");
			}
			lb_sign_maint[i].update();
			lb_sign_counts[i].update();
		}
	}
	// update total values
	lb_total_halts.buf().append(total_halts,0);
	lb_total_halts.update();
	lb_total_halt_maint.buf().append_money((double)welt->get_inflation_adjusted_price(welt->get_timeline_year_month(), welt->calc_adjusted_monthly_figure(total_halt_maint), buildings) / 100000.0);
	lb_total_halt_maint.update();

	lb_total_way_maint.buf().append_money((double)welt->get_inflation_adjusted_price(welt->get_timeline_year_month(), welt->calc_adjusted_monthly_figure(total_way_maintenance), infrastructure) / 100000.0);
	lb_total_way_maint.update();

	lb_total_electrification_maint.buf().append_money((double)welt->get_inflation_adjusted_price(welt->get_timeline_year_month(), welt->calc_adjusted_monthly_figure(total_electrification_maintenance), infrastructure) / 100000.0);
	lb_total_electrification_maint.update();

	lb_total_depots.buf().append(total_depots, 0);
	lb_total_depots.update();
	lb_total_depot_maint.buf().append_money((double)welt->get_inflation_adjusted_price(welt->get_timeline_year_month(), welt->calc_adjusted_monthly_figure(total_depot_maintenance), buildings) / 100000.0);
	lb_total_depot_maint.update();

	lb_total_active_lines.buf().append(active_lines, 0);
	lb_total_active_lines.update();

#ifdef DEBUG
	sint64 temp = player->get_finance()->get_history_veh_month(TT_ALL, 0, ATV_CONVOIS);
	if (temp != total_own_convoys) {
		dbg->warning("money_frame_t::update_stats()", "player total convoy count mismatch - %i vs %i", temp, total_own_convoys);
	}
#endif // DEBUG
	lb_own_convoy_count.buf().append(total_own_convoys, 0);
	lb_own_convoy_count.update();

	lb_own_vehicle_count.buf().append(total_own_vehicles, 0);
	lb_own_vehicle_count.update();

	lb_total_veh_maint.buf().append_money((double)welt->calc_adjusted_monthly_figure(total_vehicle_maintenance) / 100.0);
	lb_total_veh_maint.update();

	lb_total_sign_maint.buf().append_money((double)welt->get_inflation_adjusted_price(welt->get_timeline_year_month(), welt->calc_adjusted_monthly_figure(total_sign_maintenance), infrastructure) / 100000.0);
	lb_total_sign_maint.update();

	lb_signalbox_count.buf().append(total_own_signalboxes, 0);
	lb_signalbox_count.update();
	lb_signalbox_maint.buf().append_money((double)welt->get_inflation_adjusted_price(welt->get_timeline_year_month(), welt->calc_adjusted_monthly_figure(total_signalbox_maintenance), buildings) / 100000.0);
	lb_signalbox_maint.update();
}

void money_frame_t::apply_accounting_basis()
{
	bt_basis_cash.pressed = accounting_basis == 0;
	bt_basis_accruals.pressed = accounting_basis == 1;

	cash_year.set_visible(accounting_basis == 0);
	cash_month.set_visible(accounting_basis == 0);
	accrual_year.set_visible(accounting_basis == 1);
	accrual_month.set_visible(accounting_basis == 1);

	// The transport-type selector filters the cash views only. Disable it on the
	// accrual basis, keeping its selection for the return to cash.
	if (accounting_basis == 0) {
		transport_type_c.enable();
		transport_type_c.set_focusable(false);
		transport_type_label->set_color(SYSCOL_TEXT);
		transport_type_label->set_tooltip(NULL);
	}
	else {
		transport_type_c.disable();
		transport_type_label->set_color(SYSCOL_TEXT_INACTIVE);
		transport_type_label->set_tooltip(translator::translate("Only the cash views can be filtered by transport type."));
	}

	reset_min_windowsize();
	resize(scr_size(0, 0));
}


void money_frame_t::set_windowsize(scr_size size)
{
	gui_frame_t::set_windowsize(size);
	// recompute the active container
	if (year_month_tabs.get_active_tab_index() == 0) {
		container_year.set_size( container_year.get_size() );
	}
	else {
		container_month.set_size( container_month.get_size() );
	}
}


void money_frame_t::draw(scr_coord pos, scr_size size)
{

	player->get_finance()->calc_finance_history();
	fill_chart_tables();
	update_labels();

	// update chart seed
	chart.set_seed(welt->get_last_year());
	accrual_chart.set_seed(welt->get_last_year());

	if (year_month_tabs.get_active_tab_index() == 2) {
		update_stats();
	}

	{
		char buffer[64];
		money_to_string(buffer, (double)player->get_finance()->get_total_secured_debt() / 100.0);
		lb_debt.buf().printf("%s", buffer);
		lb_debt.update();
	}

	bt_open_ranking.pressed = win_get_magic(magic_player_ranking);
	bt_open_prices.pressed = win_get_magic(magic_prices_frame);
	bt_open_loans.pressed = win_get_magic(magic_loan_frame);

	gui_frame_t::draw(pos, size);
}


bool money_frame_t::action_triggered( gui_action_creator_t *comp,value_t /* */)
{
	if (comp == &bt_basis_cash  ||  comp == &bt_basis_accruals) {
		const uint8 new_basis = comp == &bt_basis_accruals ? 1 : 0;
		if (new_basis != accounting_basis) {
			accounting_basis = new_basis;
			apply_accounting_basis();
		}
		return true;
	}

	if(  comp == &headquarter  ) {
		if(  player->get_ai_id()!=player_t::HUMAN  ) {
			create_win( new ai_option_t(player), w_info, magic_ai_options_t+player->get_player_nr() );
		}
		else {
			if (player->get_headquarter_pos() == koord::invalid) {
				welt->set_tool( tool_t::general_tool[TOOL_HEADQUARTER], player );
			}
			else {
				// open dedicated HQ window
				create_win( new headquarter_info_t(player), w_info, magic_headquarter+player->get_player_nr() );
			}
		}
		return true;
	}
	if (comp == &year_month_tabs) {
		if (year_month_tabs.get_active_tab_index() == 0) {
			container_year.set_size( container_year.get_size() );
		}
		else {
			container_month.set_size( container_month.get_size() );
		}
	}
	if(  comp == &transport_type_c) {
		int tmp = transport_type_c.get_selection();
		if((0 <= tmp) && (tmp < transport_type_c.count_elements())) {
			transport_type_option = transport_types[tmp];
		}
		return true;
	}
	if (  comp == &bt_access_haltlist  ) {
		create_win( new halt_list_frame_t(), w_info, magic_halt_list );
		return true;
	}
	if (  comp == &bt_access_depotlist  ) {
		create_win( new depotlist_frame_t(player), w_info, magic_depotlist + player->get_player_nr() );
		return true;
	}
	if (  comp == &bt_access_schedulelist  ) {
		create_win( new schedule_list_gui_t(player), w_info, magic_line_management_t + player->get_player_nr() );
		return true;
	}
	if (  comp == &bt_access_convoylist  ) {
		create_win( new convoi_frame_t(), w_info, magic_convoi_list + player->get_player_nr() );
		return true;
	}
	if (  comp == &bt_access_signalboxlist) {
		create_win( new signalboxlist_frame_t(player), w_info, magic_signalboxlist + player->get_player_nr() );
		return true;
	}
	else if ( comp==&bt_open_ranking ) {
		create_win(new player_ranking_frame_t(player->get_player_nr()), w_info, magic_player_ranking);
	}
	else if ( comp==&bt_open_prices ) {
		create_win(new prices_frame_t(), w_info, magic_prices_frame);
		return true;
	}
	else if ( comp==&bt_open_loans ) {
		create_win(new loan_frame_t(player), w_info, magic_loan_frame);
		return true;
	}
	return false;
}


bool money_frame_t::infowin_event(const event_t *ev)
{
	bool swallowed = gui_frame_t::infowin_event(ev);
	set_focus( &transport_type_c );
	return swallowed;
}


uint32 money_frame_t::get_rdwr_id()
{
	return magic_finances_t+player->get_player_nr();
}


void money_frame_t::rdwr( loadsave_t *file )
{
	// button-to-chart array
	button_to_chart.rdwr(file);

	year_month_tabs.rdwr(file);

	file->rdwr_short(transport_type_option);
	if (file->is_loading()) {
		for(int i=0; i<transport_type_c.count_elements(); i++) {
			if (transport_types[i] == transport_type_option) {
				transport_type_c.set_selection(i);
				break;
			}
		}
	}
}
