/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef PLAYER_FINANCE_H
#define PLAYER_FINANCE_H


#include <assert.h>

#include "../simtypes.h"
#include "../simworld.h"
#include "loan.h"
#include "maintenance_series.h"

 /****************************************** notification strings **************************************/

 /**
 * Translated notification text identifiers used by tools are placed here.
 * This is because they are not simple well structured internal identifiers.
 * Instead they can be complex sentences intended to be read untranslated.
 * Using these constants assues a valid and correct text identifier is choosen.
 */

 /**
 * Message returned when a player cannot afford to complete an action.
 */
char const *const NOTICE_INSUFFICIENT_FUNDS = "That would exceed\nyour credit limit.";

/**
* Message returned when a player tries to place trees when trees are disabled.
*/
char const *const NOTICE_NO_TREES = "Trees disabled!";

/**
* Message returned when valid terrain cannot be found for a tool to use.
*/
char const *const NOTICE_UNSUITABLE_GROUND = "No suitable ground!";

/**
* Message returned when a tool fails because the target is owned by another player and access is not granted.
*/
char const *const NOTICE_OWNED_BY_OTHER_PLAYER = "Das Feld gehoert\neinem anderen Spieler\n";

/**
* Message returned when a depot cannot be placed.
*/
char const *const NOTICE_DEPOT_BAD_POS = "Cannot built depot here!";

/**
* Message returned when a company has reached the number of depots allowed by
* its current headquarters level.
*/
char const *const NOTICE_DEPOT_LIMIT = "You have reached the depot limit for your headquarters level. Build or upgrade a headquarters to allow more depots.";

/**
* Message returned when a tool fails due to the target tile being occupied.
*/
char const *const NOTICE_TILE_FULL = "Tile not empty.";

/**
 * Message returned when a company tries to make a public way when public ways are disabled.
 */
char const *const NOTICE_DISABLED_PUBLIC_WAY = "Not allowed to make publicly owned ways!";

enum accounting_history_mode {
	AC_HISTORY_MONTHS,
	AC_HISTORY_YEARS,
	MAX_PLAYER_HISTORY_MODES
};
static const char* const chart_span_text[MAX_PLAYER_HISTORY_MODES] =
{
	"monthly_chart", "yearly_chart"
};

/// for compatibility with old versions
/// Must be different in extended!
#define OLD_MAX_PLAYER_COST (21)

/// number of years to keep history
#define MAX_PLAYER_HISTORY_YEARS  (26)

/// number of months to keep history
#define MAX_PLAYER_HISTORY_MONTHS (26)


/**
 * Type of transport used in accounting statistics.
 * waytype_t was not used because of values assigned to air_wt and powerline_wt.
 * There are also buildings like railway station that can be distinguished
 * by transport_type and can not be distinguished by waytype_t.
 */
enum transport_type {
	TT_ALL=0,
	TT_ROAD,
	TT_RAILWAY,
	TT_SHIP,
	TT_MONORAIL,
	TT_MAGLEV,
	TT_TRAM,
	TT_NARROWGAUGE,
	TT_AIR,
	TT_OTHER,  ///< everything else that can not be differentiated (e.g. houses), not powerlines
	TT_MAX_VEH = TT_OTHER,
	TT_POWERLINE,
	TT_MAX
};


/**
 * ATC = accounting type common (common means data common for all transport types).
 *
 * Supersedes COST_ types, that CAN NOT be distinguished by type of transport-
 * - the data are concerning to whole company
 */
enum accounting_type_common {
	ATC_CASH = 0,				///< Cash
	ATC_NETWEALTH,				///< Total Cash + Assets
	ATC_HALTS,			        ///< Halt count
	ATC_SCENARIO_COMPLETED,		///< Scenario success (only useful if there is one ... )
	ATC_INTEREST,				/// interest received/paid
	ATC_SOFT_CREDIT_LIMIT,		/// soft credit limit (player cannot spend money)
	ATC_HARD_CREDIT_LIMIT,		/// hard credit limit (player is insolvent)
	ATC_TAX,					/// Corporation tax paid
	ATC_LOAN_REPAYMENT,			/// Principal repaid on term instruments (negative cash flow)
	ATC_DEPRECIATION,			/// Pooled depreciation charge (accrual view only)
	ATC_SECURED_DEBT,			/// Total outstanding secured principal at the month end
	ATC_TAX_ALLOWANCE,			/// Pooled tax allowance for the period
	ATC_ORDINARY_DIVIDEND,		///< Ordinary dividend paid on outside capital (negative cash flow)
	ATC_EQUITY_ISSUE,			///< Cash received from issuing outside capital
	ATC_EQUITY_BUYBACK,			///< Cash paid to buy back outside capital (negative cash flow)
	ATC_MAX
};


/**
 * ATV = accounting type vehicles.
 * Supersedes COST_ types, that CAN be distinguished by type of transport.
 */
enum accounting_type_vehicles {
	ATV_REVENUE_PASSENGER = 0, ///< Revenue from passenger transport
	ATV_REVENUE_MAIL,          ///< Revenue from mail transport
	ATV_REVENUE_GOOD,          ///< Revenue from good transport
	ATV_REVENUE_TRANSPORT,     ///< Operating profit = passenger + mail + goods = was: COST_INCOME
	ATV_TOLL_RECEIVED,         ///< Toll paid to you by another player
	ATV_REVENUE,               ///< Operating profit = revenue_transport + toll = passenger + mail+ goods + toll_received

	ATV_RUNNING_COST,               ///< Distance based running costs, was: COST_VEHICLE_RUN
	ATV_VEHICLE_MAINTENANCE,        ///< Monthly vehicle maintenance.
	ATV_INFRASTRUCTURE_MAINTENANCE, ///< Infrastructure maintenance (roads, railway, ...), was: COST_MAINTENANCE
	ATV_TOLL_PAID,                  ///< Toll paid by you to another player
	ATV_EXPENDITURE,                ///< Total expenditure = RUNNING_COSTS+VEHICLE_MAINTENANCE+INFRACTRUCTURE_MAINTENANCE+TOLL_PAID
	ATV_OPERATING_PROFIT,           ///< ATV_REVENUE - ATV_EXPENDITURE, was: COST_OPERATING_PROFIT
	ATV_NEW_VEHICLE,                ///< Payment for new vehicles
	ATV_CONSTRUCTION_COST,          ///< Construction cost, COST_CONSTRUCTION mapped here
	ATV_PROFIT,                     ///< ATV_OPERATING_PROFIT - (CONSTRUCTION_COST + NEW_VEHICLE) + COST_INTEREST, was: COST_PROFIT
	ATV_WAY_TOLL,                   ///< = ATV_TOLL_PAID + ATV_TOLL_RECEIVED, was: COST_WAY_TOLLS
	ATV_NON_FINANCIAL_ASSETS,       ///< Value of vehicles owned by your company, was: COST_ASSETS
	ATV_PROFIT_MARGIN,              ///< ATV_OPERATING_PROFIT / ATV_REVENUE, was: COST_MARGIN

	ATV_TRANSPORTED_PASSENGER, ///< Passenger-distance
	ATV_TRANSPORTED_MAIL,      ///< Number of transported mail
	ATV_TRANSPORTED_GOOD,      ///< Payload-distance in tonne km

	ATV_CONVOY_DISTANCE,       ///< Travel distance of convoys
	ATV_VEHICLE_DISTANCE,      ///< Travel distance of vehicles

	// == The records below must carry over the previous month's data to the new month,
	// except ATV_STAFF_COST, ATV_FUEL_COST and ATV_FUEL_DUTY, which are reset
	// explicitly in roll_history_month() and roll_history_year().
	ATV_CONVOIS,               ///< Number of convois
	ATV_CARRY_OVER_DATA_TO_NEXT_MON = ATV_CONVOIS,
	ATV_VEHICLES,              ///< Number of vehicles
	ATV_WAY_LENGTH,            ///< tile base length for Way kilometreage
	ATV_STAFF_COST,            ///< Monthly staff cost of owned buildings and vehicles
	ATV_FUEL_COST,             ///< Fuel and electricity cost of vehicles
	ATV_FUEL_DUTY,             ///< Fuel duty paid by vehicles

	ATV_MAX
};


/**
 * The credit-rating scale, best band first. The numeric values index the
 * rating tables in the settings, so the order must not change.
 */
enum credit_rating_t
{
	CREDIT_RATING_AAA = 0,
	CREDIT_RATING_AA,
	CREDIT_RATING_A,
	CREDIT_RATING_BBB,
	CREDIT_RATING_BB,
	CREDIT_RATING_B,
	CREDIT_RATING_CCC,
	CREDIT_RATING_CC,
	CREDIT_RATING_C,
	CREDIT_RATING_MAX
};

/// The rating labels, indexed by credit_rating_t. Callers translate them.
extern char const *const credit_rating_names[CREDIT_RATING_MAX];


class loadsave_t;
class karte_t;
class player_t;
class scenario_t;


/**
 * Encapsulate margin calculation  (Operating_Profit / Income)
 */
inline sint64 calc_margin(sint64 operating_profit, sint64 proceeds)
{
	if (proceeds == 0) {
		return 0;
	}
	return (10000 * operating_profit) / proceeds;
}


/**
 * convert to displayed value
 */
inline sint64 convert_money(sint64 value) { return (value + 50) / 100; }


/**
 * Class to encapsulate all company related statistics.
 */
class finance_t {
	/** transport company */
	player_t * player;

	karte_t * world;

	/**
	 * Amount of money, previously known as "konto"
	 */
	sint64 account_balance;

	/**
	 * Shows how many months you have been in red numbers.
	 */
	sint32 account_overdrawn;

	/**
	 * Remember the starting money, used e.g. in scenarios.
	 */
	sint64 starting_money;

	/**
	 * Contains values having relation with whole company but not with particular
	 * type of transport (com - common).
	 */
	sint64 com_year[MAX_PLAYER_HISTORY_YEARS][ATC_MAX];

	/**
	 * Monthly finance history, data not distinguishable by transport type.
	 */
	sint64 com_month[MAX_PLAYER_HISTORY_MONTHS][ATC_MAX];

	/**
	 * Finance history having relation with particular type of service
	 */
	sint64 veh_year[TT_MAX][MAX_PLAYER_HISTORY_YEARS][ATV_MAX];
	sint64 veh_month[TT_MAX][MAX_PLAYER_HISTORY_MONTHS][ATV_MAX];

	/**
	 * Nominal monthly maintenance cost, in thousandths of a Simucent, stored
	 * separately for each price series.
	 * See get_maintenance_with_bits() for the conversion to money. The month
	 * change applies the buildings index to the MS_BUILDINGS total and the
	 * infrastructure index to the MS_INFRASTRUCTURE total.
	 */
	sint64 maintenance[TT_MAX][MS_COUNT];

	/**
	 * Staff required by the player's buildings, in hundredths of a person, per
	 * transport type and staff type. The month change multiplies each nonzero
	 * entry by the current salary from staff.tab; no building is visited.
	 * This array is rebuilt from the map on load, like maintenance[].
	 */
	sint64 staff_hundredths[TT_MAX][MAX_STAFF_TYPES];

	/**
	 * Book value of the fixed assets used for the credit assessment, pooled
	 * per transport type. Excludes vehicles, which are valued separately by
	 * their sale value.
	 */
	sint64 asset_value[TT_MAX];

	/**
	 * Tax written-down value of the pooled assets, per transport type.
	 */
	sint64 tax_pool[TT_MAX];

	/**
	 * Set when the savegame predates the asset ledger, so that
	 * player_t::finish_rd() initialises it from the way length.
	 */
	bool asset_ledger_needs_initialisation;

	/**
	 * Term instruments: bank loans and bonds.
	 */
	vector_tpl<loan_t> loans;

	/// Next identifier to assign to a new instrument.
	uint32 next_loan_id;

	/// The stored credit rating, one of credit_rating_t.
	uint8 credit_rating;

	/// The month in which the stored credit rating was assessed.
	sint32 credit_assessment_month;

	/// Outside ordinary capital: perpetual issues, each with its own yield.
	vector_tpl<equity_t> equity_capital;

	/// Next identifier to assign to a new outside capital issue.
	uint32 next_equity_id;

	/// Profit retained after interest, tax and ordinary dividends.
	sint64 retained_earnings;

	/// The standing dividend instruction set by the player.
	dividend_policy_t dividend_policy;

	/// Market rating from 0 to 100, assessed after the annual accounts close.
	uint8 market_rating;

	/// The four inputs of the market rating, each from 0 to 100.
	uint8 rating_return_input;
	uint8 rating_dividend_input;
	uint8 rating_asset_input;
	uint8 rating_peer_input;

	/// The month in which the market rating was last assessed.
	sint32 rating_assessment_month;

	/// The calendar year in which the company was founded.
	sint32 founding_year;

	/// Expected ordinary dividend by year, used by the dividend record input.
	sint64 dividend_expected[MAX_PLAYER_HISTORY_YEARS];

	/// Outside ordinary capital by year, used to weight the dividend record.
	sint64 outside_capital_by_year[MAX_PLAYER_HISTORY_YEARS];

	/**
	 * Monthly vehicle maintenance cost per transport type.
	 */
	// Unused because vehicle maintenance varies monthly for each vehicle.
	// sint64 vehicle_maintenance[TT_MAX];

public:
	finance_t(player_t * _player, karte_t * _world);

	/**
	 * Adds construction cost to finance stats.
	 * @param amount sum of money
	 * @param wt way type, e.g. tram_wt
	 */
	inline void book_construction_costs(const sint64 amount, const waytype_t wt) {
		transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_CONSTRUCTION_COST] += amount;
		veh_month[tt][0][ATV_CONSTRUCTION_COST] += amount;

		// A negative amount is capital expenditure; a positive amount is money
		// received on removal.
		book_infrastructure_capital(-amount, wt);

		account_balance += amount;
	}

	/**
	 * Adds count to number of convois in statistics.
	 */
	inline void book_convoi_number( const int count, const waytype_t wt) {
		veh_year[TT_ALL][0][ATV_CONVOIS]  += count;
		veh_month[TT_ALL][0][ATV_CONVOIS] += count;
		transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_CONVOIS]  += count;
		veh_month[tt][0][ATV_CONVOIS] += count;
	}

	/**
	 * Adds count to number of stops in statistics.
	 */
	inline void book_stop_number( const int count ) {
		com_year[0][ATC_HALTS]  += count;
		com_month[0][ATC_HALTS] += count;
	}

	/**
	 * Adds maintenance into/from finance stats.
	 * @param change monthly maintenance cost difference, in thousandths of a
	 * Simucent, before the prices.tab adjustment.
	 * @param series price series that will be applied to this amount at the
	 * month change.
	 * @param wt - waytype for accounting purposes
	 */
	inline sint64 book_maintenance(sint64 change, maintenance_series series, waytype_t const wt = ignore_wt)
	{
		assert(series < MS_COUNT);
		transport_type tt = translate_waytype_to_tt(wt);
		maintenance[tt][series] += change;
		maintenance[TT_ALL][series] += change;
		return maintenance[tt][MS_BUILDINGS] + maintenance[tt][MS_INFRASTRUCTURE];
	}

	/**
	 * Adds or removes building staff headcount.
	 * @param change staff change in hundredths of a person
	 * @param staff_type pakset staff type index
	 * @param wt waytype for accounting purposes
	 */
	inline void book_staff(sint64 change, uint8 staff_type, waytype_t const wt = ignore_wt)
	{
		assert(staff_type < MAX_STAFF_TYPES);
		const transport_type tt = translate_waytype_to_tt(wt);
		staff_hundredths[tt][staff_type] += change;
		staff_hundredths[TT_ALL][staff_type] += change;
	}

	/**
	 * Adds or removes the capital value of infrastructure. A positive amount is
	 * a capital addition; a negative amount is a reduction on removal. Both the
	 * credit asset ledger and the tax written-down pool are affected.
	 */
	inline void book_infrastructure_capital(const sint64 amount, const waytype_t wt)
	{
		const transport_type tt = translate_waytype_to_tt(wt);
		asset_value[tt] += amount;
		tax_pool[tt] += amount;
		if (asset_value[tt] < 0) { asset_value[tt] = 0; }
		if (tax_pool[tt] < 0) { tax_pool[tt] = 0; }
	}

	/**
	 * Adds or removes the tax written-down value of vehicles. Vehicles are not
	 * held in the credit asset ledger, which uses their sale value instead.
	 */
	inline void book_vehicle_capital(const sint64 amount, const waytype_t wt)
	{
		const transport_type tt = translate_waytype_to_tt(wt);
		tax_pool[tt] += amount;
		if (tax_pool[tt] < 0) { tax_pool[tt] = 0; }
	}

	/**
	 * Adds way renewal into/from finance stats (booked as a one off payment of infrastructure maintenance)
	 * @param renewal cost
	 * @param wt - waytype for accounting purposes
	 */
	inline void book_way_renewal(const sint64 amount, const waytype_t wt)
	{
		transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_INFRASTRUCTURE_MAINTENANCE] += amount;
		veh_month[tt][0][ATV_INFRASTRUCTURE_MAINTENANCE] += amount;

		account_balance += amount;
	}

	/**
	 * Adds way distance for player ranking stats
	 * @param straight=10, diagonal=7
	 * @param wt - waytype for accounting purposes
	 */
	inline void book_way_length(const sint64 amount, const waytype_t wt)
	{
		veh_year[TT_ALL][0][ATV_WAY_LENGTH] += amount;
		veh_month[TT_ALL][0][ATV_WAY_LENGTH] += amount;
		transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_WAY_LENGTH] += amount;
		veh_month[tt][0][ATV_WAY_LENGTH] += amount;
	}

	/**
	 * Account purchase of new vehicle: Subtracts money, increases assets.
	 * @param amount money paid for vehicle (negative)
	 * @param wt - waytype of vehicle
	 */
	inline void book_new_vehicle(const sint64 amount, const waytype_t wt)
	{
		// Note that for a new vehicle, amount is NEGATIVE
		// It is positive for a SALE of a vehicle
		const transport_type tt = translate_waytype_to_tt(wt);

		veh_year[ tt][0][ATV_NEW_VEHICLE] += amount;
		veh_month[tt][0][ATV_NEW_VEHICLE] += amount;

		update_assets(-amount, wt);
		book_vehicle_capital(-amount, wt);

		account_balance += amount;
	}

	/**
	 * Adds count to number of vehicles in statistics.
	 */
	inline void book_vehicle_number(const int count, const waytype_t wt) {
		veh_year[TT_ALL][0][ATV_VEHICLES] += count;
		veh_month[TT_ALL][0][ATV_VEHICLES] += count;
		transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_VEHICLES] += count;
		veh_month[tt][0][ATV_VEHICLES] += count;
	}

	/**
	 * Accounts income from transport of passenger, mail, or, goods.
	 * @param amount earned money
	 * @param wt waytype of vehicle
	 * @param index 0 = passenger, 1 = mail, 2 = goods
	 */
	inline void book_revenue(const sint64 amount, const waytype_t wt, sint32 index)
	{
		const transport_type tt = translate_waytype_to_tt(wt);

		index = ((0 <= index) && (index <= 2)? index : 2);

		veh_year[tt][0][ATV_REVENUE_PASSENGER+index] += amount;
		veh_month[tt][0][ATV_REVENUE_PASSENGER+index] += amount;

		account_balance += amount;
	}

	/**
	* Adds tax to accounting statistics.
	*/
	void book_tax(const sint64 amount)
	{
		com_year[0][ATC_TAX] += amount;
		com_month[0][ATC_TAX] += amount;
		account_balance += amount;
	}

	/**
	* Adds tax to accounting statistics.
	*/
	void book_interest(const sint64 amount)
	{
		com_year[0][ATC_INTEREST] += amount;
		com_month[0][ATC_INTEREST] += amount;
		account_balance += amount;
	}

	/**
	* Books repayment of term-instrument principal.
	*/
	void book_loan_repayment(const sint64 amount)
	{
		com_year[0][ATC_LOAN_REPAYMENT] += amount;
		com_month[0][ATC_LOAN_REPAYMENT] += amount;
		account_balance += amount;
	}

	/// Books an ordinary dividend. The amount is negative.
	void book_ordinary_dividend(const sint64 amount)
	{
		com_year[0][ATC_ORDINARY_DIVIDEND] += amount;
		com_month[0][ATC_ORDINARY_DIVIDEND] += amount;
		account_balance += amount;
	}

	/// Books cash received from issuing outside capital. The amount is positive.
	void book_equity_capital_received(const sint64 amount)
	{
		com_year[0][ATC_EQUITY_ISSUE] += amount;
		com_month[0][ATC_EQUITY_ISSUE] += amount;
		account_balance += amount;
	}

	/// Books cash paid to buy back outside capital. The amount is negative.
	void book_equity_buyback(const sint64 amount)
	{
		com_year[0][ATC_EQUITY_BUYBACK] += amount;
		com_month[0][ATC_EQUITY_BUYBACK] += amount;
		account_balance += amount;
	}

	/**
	 * Accounts distance-based running costs
	 * @param amount sum of money
	 * @param wt way type
	 */
	inline void book_running_costs(const sint64 amount, const waytype_t wt)
	{
		const transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_RUNNING_COST] += amount;
		veh_month[tt][0][ATV_RUNNING_COST] += amount;
		account_balance += amount;
	}

	/**
	 * Accounts vehicle staff salaries. Building staff is instead accumulated as
	 * headcount in staff_hundredths[] and charged once by new_month().
	 */
	inline void book_staff_costs(const sint64 amount, const waytype_t wt)
	{
		const transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_STAFF_COST] += amount;
		veh_month[tt][0][ATV_STAFF_COST] += amount;
		account_balance += amount;
	}

	/**
	 * Accounts vehicle fuel and electricity costs.
	 */
	inline void book_fuel_costs(const sint64 amount, const waytype_t wt)
	{
		const transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_FUEL_COST] += amount;
		veh_month[tt][0][ATV_FUEL_COST] += amount;
		account_balance += amount;
	}

	/**
	 * Accounts fuel duty separately from the net fuel price.
	 */
	inline void book_fuel_duty(const sint64 amount, const waytype_t wt)
	{
		const transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_FUEL_DUTY] += amount;
		veh_month[tt][0][ATV_FUEL_DUTY] += amount;
		account_balance += amount;
	}

	/**
	 * Account toll we have paid to any other company.
	 * @param amount sum of money
	 * @param wt way type
	 */
	inline void book_toll_paid(const sint64 amount, const waytype_t wt)
	{
		const transport_type tt =  translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_TOLL_PAID] += amount;
		veh_month[tt][0][ATV_TOLL_PAID] += amount;
		account_balance += amount;
	}

	/**
	 * Account toll we have received from another company.
	 * @param amount sum of money
	 * @param wt way type
	 */
	inline void book_toll_received(const sint64 amount, const waytype_t wt)
	{
		const transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_TOLL_RECEIVED] += amount;
		veh_month[tt][0][ATV_TOLL_RECEIVED] += amount;
		account_balance += amount;
	}

	/**
	 * Makes stats of amount of transported passenger, mail and goods
	 * @param amount sum of money
	 * @param wt way type
	 * @param index 0 = passenger, 1 = mail, 2 = goods
	 */
	inline void book_transported(const sint64 amount, const waytype_t wt, int index)
	{
		const transport_type tt = translate_waytype_to_tt(wt);

		// there are: passenger, mail, goods
		if( (index < 0) || (index > 2)){
			index = 2;
		}

		veh_year[ tt][0][ATV_TRANSPORTED_PASSENGER+index] += amount;
		veh_month[tt][0][ATV_TRANSPORTED_PASSENGER+index] += amount;
	}

	/**
	 * Traveled distance of convoy/vehicle to player statistics.
	 * @param travel distance of convoy
	 * @param wt type of transport used for accounting statistics
	 * @param vehicle number of convoy
	 */
	inline void book_convoy_distance(const sint64 distance, const waytype_t wt, uint8 vehicle_count)
	{
		veh_year[TT_ALL][0][ATV_CONVOY_DISTANCE]   += distance;
		veh_month[TT_ALL][0][ATV_CONVOY_DISTANCE]  += distance;
		veh_year[TT_ALL][0][ATV_VEHICLE_DISTANCE]  += distance * vehicle_count;
		veh_month[TT_ALL][0][ATV_VEHICLE_DISTANCE] += distance * vehicle_count;
		const transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_CONVOY_DISTANCE]   += distance;
		veh_month[tt][0][ATV_CONVOY_DISTANCE]  += distance;
		veh_year[tt][0][ATV_VEHICLE_DISTANCE]  += distance * vehicle_count;
		veh_month[tt][0][ATV_VEHICLE_DISTANCE] += distance * vehicle_count;
	}

	/**
	 * Accounts monthly vehicle maintenance costs
	 * Called monthly by *each vehicle* (therefore inline)
	 * "Monthly" amounts are adjusted for bits_per_month
	 * (so they're actually amounts per "x minutes")
	 * @param wt way type
	 * @author neroden
	 */
	inline void book_vehicle_maintenance_with_bits(const sint64 amount, const waytype_t wt) {
		const transport_type tt = translate_waytype_to_tt(wt);
		sint64 real_amount = world->calc_adjusted_monthly_figure(amount);
		veh_year[tt][0][ATV_VEHICLE_MAINTENANCE] += real_amount;
		veh_month[tt][0][ATV_VEHICLE_MAINTENANCE] += real_amount;
		account_balance += real_amount;
	}

	/**
	 * Accounts a one-off vehicle maintenance payment, such as an overhaul.
	 * The amount is not adjusted for bits_per_month because the payment is
	 * not a monthly recurring cost.
	 */
	inline void book_vehicle_maintenance_one_off(const sint64 amount, const waytype_t wt) {
		const transport_type tt = translate_waytype_to_tt(wt);
		veh_year[tt][0][ATV_VEHICLE_MAINTENANCE] += amount;
		veh_month[tt][0][ATV_VEHICLE_MAINTENANCE] += amount;
		account_balance += amount;
	}

	/**
	 * Calculates the finance history for player.
	 * This method has to be called before reading any variables besides account_balance!
	 */
	void calc_finance_history();

	/**
	 * @returns amount of money on account (also known as konto)
	 */
	inline sint64 get_account_balance() { return account_balance; }

	/**
	 * Is player allowed to purchase something of this price, or is player
	 * too deep in debt?  (Note that this applies to all players; the public
     * player is special-cased in player_t, and skips this routine.)
	 * @returns whether player is allowed to purchase something of cost "price"
	 * @params price
	 */
	inline bool can_afford(sint64 price) const
	{
		if (price <= 0) return true;  // Always allow things which generate money
		else if (account_balance - price >= get_soft_credit_limit() ) return true;
		else if ( world->get_settings().insolvent_purchases_allowed() ) return true;
		else if ( world->get_settings().is_freeplay() ) return true;
		else return false;
	}

	/**
	 * This is a negative number.  Upon having an account balance more negative than this,
	 * the player cannot purchase new things.
	 */
	inline sint64 get_soft_credit_limit() const { return com_month[0][ATC_SOFT_CREDIT_LIMIT]; }

	/**
	 * This is a negative number.  Upon having an account balance more negative than this,
	 * the player becomes insolvent.
	 */
	inline sint64 get_hard_credit_limit() const { return com_month[0][ATC_HARD_CREDIT_LIMIT]; }

	/**
	* Return the number of consecutiuve months for which this player has been insolvent, starting
	* with the current month. If the player is not currently insolvent, 0 is returned. The maximum
	* number returned is MAX_PLAYER_HISTORY_MONTHS.
	*/
	inline uint32 get_number_of_months_insolvent() const
	{
		if (account_balance >= com_month[0][ATC_HARD_CREDIT_LIMIT])
		{
			return 0;
		}

		uint32 months = 0;
		for (uint32 i = 0; i < MAX_PLAYER_HISTORY_MONTHS; i++)
		{
			if (com_month[i][ATC_CASH] < com_month[i][ATC_HARD_CREDIT_LIMIT])
			{
				months++;
			}
			else
			{
				break;
			}
		}

		return months;
	}

	/**
	 * Recalculate credit limits.
	 * Should not be called more than once a month.
	 */
	void calc_credit_limits();

	/**
	 * Total outstanding principal of all term instruments.
	 */
	sint64 get_total_secured_debt() const;

	/**
	 * Total term-debt limit: the greater of the configured minimum facility and
	 * the maximum secured gearing of the credit asset value, both in Simucents.
	 */
	sint64 get_term_debt_limit() const;

	/**
	 * Amount available for a new term instrument.
	 */
	sint64 get_available_term_debt() const;

	/**
	 * Settlement amount for repaying an instrument early, using the current
	 * discount rate. Includes any amount above the outstanding principal.
	 */
	sint64 get_early_repayment_settlement(const loan_t &loan) const;

	/// The stored credit rating, one of credit_rating_t.
	uint8 get_credit_rating() const { return credit_rating; }

	/// The stored credit rating as an integer, for the scripting API.
	sint32 get_credit_rating_index() const { return credit_rating; }

	/// Number of term instruments outstanding.
	uint32 get_loan_count() const { return loans.get_count(); }

	sint32 get_credit_assessment_month() const { return credit_assessment_month; }

	/**
	 * Assesses the credit rating from the debt-service cover and the leverage,
	 * taking the worse of the two. A provisional assessment includes an
	 * instrument that has not been issued yet.
	 * @param additional_principal principal of a proposed instrument
	 * @param additional_debt_service its debt service over the next year
	 */
	uint8 assess_credit_rating(sint64 additional_principal = 0, sint64 additional_debt_service = 0) const;

	/**
	 * Assesses the credit rating for a proposed instrument, including the
	 * interest that the instrument itself would pay. The interest depends on
	 * the rate, which depends on the rating, so the rating is iterated from
	 * the current one until the band stops changing.
	 * @param type LOAN_TYPE_BANK or LOAN_TYPE_BOND
	 * @param term the proposed term
	 * @param amount the principal in Simucents
	 * @param replaced the instrument that the proposal replaces, or NULL
	 */
	uint8 assess_credit_rating_for_instrument(uint8 type, loan_term_t term, sint64 amount, const loan_t *replaced) const;

	/// Reassesses and stores the credit rating. Called once a month.
	void update_credit_rating();

	/// Spread over the base rate for a rating band, in basis points.
	sint32 get_credit_spread_bp(uint8 rating) const;

	/// Secured-gearing premium for a post-loan secured debt, in basis points.
	sint32 get_secured_gearing_premium_bp(sint64 total_secured_debt) const;

	/// Overdraft rate in basis points, including the rating spread.
	sint32 get_overdraft_rate_bp() const;

	/// Overdraft rate in per cent, rounded to the nearest per cent.
	sint16 get_overdraft_rate_percent() const;

	/// Annual rate in basis points for a new term instrument.
	sint32 get_term_rate_bp(loan_term_t term, uint8 rating, sint64 additional_principal) const;

	/// Whether the rating allows this term and instrument type.
	bool is_term_available(loan_term_t term, uint8 type, uint8 rating) const;

	/// The term index whose length is nearest to a number of months.
	static loan_term_t term_from_months(sint32 months);

	const vector_tpl<loan_t> & get_loans() const { return loans; }

	/// Finds an instrument by identifier, or NULL.
	loan_t * get_loan(uint32 id);

	/**
	 * Issues a term instrument and books the proceeds.
	 * @return NULL on success, or a translated reason for refusal.
	 */
	char const *issue_loan(uint8 type, sint64 amount, loan_term_t term);

	/**
	 * Repays an instrument early at the make-whole settlement.
	 * @return NULL on success, or a translated reason for refusal.
	 */
	char const *repay_loan(uint32 id);

	/**
	 * Replaces an instrument with a new one for the same outstanding principal.
	 * @return NULL on success, or a translated reason for refusal.
	 */
	char const *refinance_loan(uint32 id, loan_term_t term);

	/// Outside ordinary capital issues, in issue order.
	const vector_tpl<equity_t> & get_equity_capital() const { return equity_capital; }

	/// Number of outside ordinary capital issues.
	uint32 get_equity_count() const { return equity_capital.get_count(); }

	/// Total capital contributed by outside shareholders, in Simucents.
	sint64 get_outside_equity() const;

	/// The player's own capital at founding, in Simucents.
	sint64 get_founders_stake() const { return starting_money; }

	/// The founding year of the company.
	sint32 get_founding_year() const { return founding_year; }

	/// Profit retained after interest, tax and ordinary dividends.
	sint64 get_retained_earnings() const { return retained_earnings; }

	/// The standing dividend instruction.
	dividend_policy_t get_dividend_policy() const { return dividend_policy; }
	uint8 get_payout_target_percent() const { return dividend_policy.payout_target_percent; }
	uint8 get_reserve_floor_months() const { return dividend_policy.reserve_floor_months; }
	uint8 get_shortfall_rule() const { return dividend_policy.shortfall_rule; }

	/// The market rating and its four inputs, each from 0 to 100.
	uint8 get_market_rating() const { return market_rating; }
	uint8 get_market_appetite() const { return world->get_market_appetite(); }
	uint8 get_rating_return_input() const { return rating_return_input; }
	uint8 get_rating_dividend_input() const { return rating_dividend_input; }
	uint8 get_rating_asset_input() const { return rating_asset_input; }
	uint8 get_rating_peer_input() const { return rating_peer_input; }
	sint32 get_rating_assessment_month() const { return rating_assessment_month; }

	/// Required yield of the era from prices.tab, in basis points.
	sint32 get_base_required_yield_bp() const;

	/// Required yield of new ordinary capital after rating and market appetite.
	sint32 get_issue_required_yield_bp() const;

	/// Capital-weighted required yield of the outstanding issues, in basis points.
	sint32 get_weighted_required_yield_bp() const;

	/// Standing ceiling and unused amount for new outside capital.
	sint64 get_equity_facility() const;
	sint64 get_available_equity() const;

	/// Dividend targeted for the current month, and the cash reserve floor.
	sint64 get_monthly_dividend_target() const;
	sint64 get_dividend_reserve_floor() const;

	/// Price at which an issue can be bought back, in Simucents.
	sint64 get_buyback_price(const equity_t &issue) const;

	/**
	 * Issues outside ordinary capital and books the proceeds.
	 * @return NULL on success, or a translated reason for refusal.
	 */
	char const *issue_equity(sint64 amount);

	/**
	 * Buys back one issue of outside capital.
	 * @return NULL on success, or a translated reason for refusal.
	 */
	char const *buy_back_equity(uint32 id);

	/**
	 * Sets the standing dividend instruction.
	 * @return NULL on success, or a translated reason for refusal.
	 */
	char const *set_dividend_policy(uint8 payout_target, uint8 reserve_floor, uint8 shortfall_rule);

	/// Pays the ordinary dividend for the current month from distributable profit.
	void book_dividend_monthly();

	/// Assesses the four rating inputs and combines them into the market rating.
	/// @param peer_input the company's return on capital relative to its peers
	void update_market_rating(uint8 peer_input);

	/// Removes outside capital when a company is taken over.
	void clear_equity();

	/**
	 * Settles an instrument at the make-whole amount and removes it.
	 * @param replacing true when the principal is drawn again immediately
	 */
	char const *settle_loan(uint32 id, bool replacing);

	/// Books the monthly interest and principal of every instrument.
	void book_loans_monthly();

	/**
	 * Takes over the term instruments of another company on a takeover. The
	 * instruments keep their fixed rates but are renumbered within this player.
	 */
	void assume_loans(finance_t const *other);

	/**
	 * Book interest (once a month, please!)
	 */
	void book_interest_monthly();

	/**
	 * Reduces the credit asset ledger by the monthly depreciation charge and
	 * records the charge in ATC_DEPRECIATION. This has no cash effect.
	 */
	void depreciate_assets_monthly();

	/**
	 * Reduces the tax written-down pools by the monthly allowance and records
	 * the allowance in ATC_TAX_ALLOWANCE.
	 */
	void book_tax_allowance_monthly();

	/**
	 * Book corporation tax (monthy)
	 */
	void book_corporation_tax_monthly();

	/**
	 * Books amount of money to account
	 */
	void book_account(sint64 amount)
	{
		account_balance += amount;
		com_month[0][ATC_CASH] = account_balance;
		com_year [0][ATC_CASH] = account_balance;
		com_month[0][ATC_NETWEALTH] += amount;
		com_year [0][ATC_NETWEALTH] += amount;
		//FIXME: profit is not adjusted when calling this method
	}

	/**
	 * Returns the finance history (indistinguishable part) for player.
	 * Call calc_finance_history before use!
	 * @param year 0 .. current year, 1 .. last year, etc
	 * @param type one of accounting_type_common
	 */
	sint64 get_history_com_year(int year, int type) const { return com_year[year][type]; }
	sint64 get_history_com_month(int month, int type) const { return com_month[month][type]; }

	/**
	 * Returns the finance history (distinguishable by type of transport) for player.
	 * Call calc_finance_history before use!
	 * @param tt one of transport_type
	 * @param year 0 .. current year, 1 .. last year, etc
	 * @param type one of accounting_type_vehicles
	 */
	sint64 get_history_veh_year(transport_type tt, int year, int type) const { return veh_year[tt][year][type]; }
	sint64 get_history_veh_month(transport_type tt, int month, int type) const { return veh_month[tt][month][type]; }

	/**
	 * @return how much month we have been in red numbers (= we had negative account balance)
	 */
	sint32 get_account_overdrawn() const { return account_overdrawn; }

	/**
	 * @returns the nominal maintenance total for this transport type, in the
	 * internal unit (thousandths of a Simucent), summed over both price series.
	 * Used to transfer the accumulator between players unchanged.
	 * @param tt transport type (Truck, Ship Aircraft, ...)
	 */
	sint64 get_maintenance(transport_type tt=TT_ALL) const
	{
		assert(tt<TT_MAX);
		return maintenance[tt][MS_BUILDINGS] + maintenance[tt][MS_INFRASTRUCTURE];
	}

	/**
	 * @returns the nominal maintenance for one price series, in thousandths of
	 * a Simucent. Used by the takeover transfer so that both series survive.
	 */
	sint64 get_maintenance(transport_type tt, maintenance_series series) const
	{
		assert(tt<TT_MAX);
		assert(series<MS_COUNT);
		return maintenance[tt][series];
	}

	/**
	 * @returns maintenance scaled with bits_per_month and converted to
	 * whole Simucents, with the buildings index applied to the buildings total
	 * and the infrastructure index applied to the infrastructure total
	 */
	sint64 get_maintenance_with_bits(transport_type tt=TT_ALL) const;

	/**
	 * @returns maintenance scaled with bits_per_month, converted to whole
	 * Simucents, and not adjusted for inflation. Used by the scale-change
	 * scenario to compare the charge with the descriptor's per-kilometre
	 * figure at a known price level.
	 */
	sint64 get_maintenance_with_bits_unadjusted(transport_type tt=TT_ALL) const;

	/**
	 * @returns building staff headcount in hundredths for one transport type
	 * and staff type. Used by takeover and by tests.
	 */
	sint64 get_staff_hundredths(transport_type tt, uint8 staff_type) const
	{
		assert(tt < TT_MAX);
		assert(staff_type < MAX_STAFF_TYPES);
		return staff_hundredths[tt][staff_type];
	}

	/**
	 * @returns the monthly building staff cost in whole Simucents, after the
	 * month-length adjustment. Staff.tab already contains absolute wages, so no
	 * prices.tab series is applied.
	 */
	sint64 get_staff_costs_with_bits(transport_type tt=TT_ALL) const;

	sint64 get_netwealth() const
	{
		// return com_year[0][ATC_NETWEALTH]; wont work as ATC_NETWEALTH is *only* updated in calc_finance_history
		// see calc_finance_history
		return veh_month[TT_ALL][0][ATV_NON_FINANCIAL_ASSETS] + account_balance;
	}

	sint64 get_financial_assets() const {return veh_month[TT_ALL][0][ATV_NON_FINANCIAL_ASSETS];}

	/**
	 * Book value of the infrastructure ledger. With TT_ALL, the sum over every
	 * transport type.
	 */
	sint64 get_asset_value(transport_type tt = TT_ALL) const
	{
		if (tt == TT_ALL)
		{
			sint64 total = 0;
			for (int i = 0; i < TT_MAX; i++)
			{
				total += asset_value[i];
			}
			return total;
		}
		assert(tt < TT_MAX);
		return asset_value[tt];
	}

	/**
	 * Tax written-down value of the pooled assets. With TT_ALL, the sum over
	 * every transport type.
	 */
	sint64 get_tax_pool(transport_type tt = TT_ALL) const
	{
		if (tt == TT_ALL)
		{
			sint64 total = 0;
			for (int i = 0; i < TT_MAX; i++)
			{
				total += tax_pool[i];
			}
			return total;
		}
		assert(tt < TT_MAX);
		return tax_pool[tt];
	}

	/**
	 * Total credit asset value: the infrastructure ledger plus the sale value
	 * of the vehicles. This is the denominator of the secured gearing ratio and
	 * the asset term of the leverage ratio.
	 */
	sint64 get_credit_asset_value() const
	{
		return veh_month[TT_ALL][0][ATV_NON_FINANCIAL_ASSETS] + get_asset_value(TT_ALL);
	}

	bool get_asset_ledger_needs_initialisation() const { return asset_ledger_needs_initialisation; }

	/**
	 * Initialises the asset ledger and tax pool of a savegame that predates
	 * them, from the way length and the configured legacy asset cost.
	 */
	void initialise_legacy_asset_ledger();

	sint64 get_scenario_completed() const { return com_month[0][ATC_SCENARIO_COMPLETED]; }

	void set_scenario_completed(sint64 percent) { com_year[0][ATC_SCENARIO_COMPLETED] = com_month[0][ATC_SCENARIO_COMPLETED] = percent; }

	sint64 get_starting_money() const { return starting_money; }

	/**
	 * @returns vehicle maintenance scaled with bits_per_month
	 */
	// sint64 get_vehicle_maintenance_with_bits(transport_type tt=TT_ALL) const;

	/**
	 * @returns TRUE if there is at least one convoi, otherwise returns false
	 */
	bool has_convoi() const { return (veh_year[TT_ALL][0][ATV_CONVOIS] > 0); }

	/**
	 * returns TRUE if net wealth > 0 (but this of course requires that we keep netwealth up to date!)
	 */
	bool has_money_or_assets() const { return ( get_netwealth() > 0 ); }

	/**
	 * increases number of month for which the company is in red numbers
	 */
	void increase_account_overdrawn() { account_overdrawn++; }

	/**
	 * Called at beginning of new month.
	 */
	void new_month();

	/**
	 * rolls the finance history for player (needed when new_year() or new_month()) triggered
	 */
	void roll_history_year();
	void roll_history_month();

	/**
	 * loads or saves finance statistic
	 */
	void rdwr(loadsave_t *file);

	/// loads statistics of old versions
	void rdwr_compatibility(loadsave_t *file);

	/**
	 * Sets account balance. This method enables to load old game format.
	 * Do NOT use it in any other places!
	 */
	void set_account_balance(sint64 amount) { account_balance = amount; }

	void set_assets(const sint64 (&assets)[TT_MAX]);

	/**
	 * Sets number of months for that the account balance is below zero. This method enables to load old game format.
	 * Do NOT use it in any other places for any other purpose!
	 */
	void set_account_overdrawn(sint32 num) { account_overdrawn = num; }

	void set_starting_money(sint64 amount) {  starting_money = amount; }

	/**
	 * Translates building_desc_t to transport_type
	 * Building can be assigned to transport type using utyp
	 */
	static transport_type translate_utyp_to_tt(int utyp);

	/**
	 * Translates waytype_t to transport_type
	 */
	static transport_type translate_waytype_to_tt(waytype_t wt);

	// to tranlate back to strings for finances GUI
	static const char* transport_type_values[TT_MAX];

	static waytype_t translate_tt_to_waytype(transport_type tt);

	void update_assets(sint64 delta, waytype_t wt);

private:
	/**
	 * Subroutine for credit limits
	 * @author neroden
	 */
	sint64 credit_limit_by_assets() const;

	/**
	 * Subroutine for credit limits
	 * @author neroden
	 */
	sint64 credit_limit_by_profits() const;

	/// Proportion of the company's fleet and ways that are within their
	/// maintenance intervals, from 0 to 100.
	uint8 get_asset_condition_input() const;

	/**
	 * Translates finance statistics from new format to old one.
	 * Used for saving data in old format
	 */
	void export_to_cost_month(sint64 finance_history_month[][OLD_MAX_PLAYER_COST]);
	void export_to_cost_year( sint64 finance_history_year[][OLD_MAX_PLAYER_COST]);


	/**
	 * Translates finance statistics from old format to new one.
	 * Used for loading data from old format
	 */
	void import_from_cost_month(const sint64 finance_history_month[][OLD_MAX_PLAYER_COST]);
	void import_from_cost_year( const sint64 finance_history_year[][OLD_MAX_PLAYER_COST]);
};

#endif
