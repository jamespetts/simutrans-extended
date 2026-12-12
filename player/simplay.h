/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef PLAYER_SIMPLAY_H
#define PLAYER_SIMPLAY_H


#include "../network/pwd_hash.h"
#include "../simtypes.h"
#include "../simlinemgmt.h"
#include "maintenance_series.h"

#include "../halthandle_t.h"
#include "../convoihandle_t.h"

#include "../dataobj/koord.h"
#include "../dataobj/koord3d.h"

#include "../tpl/slist_tpl.h"
#include "../tpl/vector_tpl.h"
#include "../tpl/inthashtable_tpl.h"

#include "../simworld.h"


class karte_ptr_t;
class fabrik_t;
class tool_t;
class finance_t;
class vehicle_desc_t;
class loadsave_t;


#define HUMAN_PLAYER_NR  (0)
#define PUBLIC_PLAYER_NR (1)


/**
 * Class to hold information about one player/company. AI players are derived from this class.
 */
class player_t
{
public:
	enum {
		EMPTY        = 0,
		HUMAN        = 1,
		AI_GOODS     = 2,
		AI_PASSENGER = 3,
		AI_SCRIPTED  = 4,
		MAX_AI,
		PASSWORD_PROTECTED = 128
	};

protected:
	char player_name_buf[256];

	/* "new" finance history */
	finance_t *finance;

	/**
	 * Die Welt in der gespielt wird.
	 */
	static karte_ptr_t welt;

	// when was the company founded
	uint16 player_age;


	/**
	 * Floating massages for all players here
	 */
	class income_message_t {
	public:
		char str[33];
		koord pos;
		sint64 amount;
		sint8 alter;
		income_message_t() { str[0]=0; alter=127; pos=koord::invalid; amount=0; }
		income_message_t( sint64 betrag, koord pos );
		void * operator new(size_t s);
		void operator delete(void *p);
	};

	slist_tpl<income_message_t *> messages;

	/**
	 * Creates new income message entry or merges with existing one if the
	 * most recent one is at the same coordinate
	 */
	void add_message(sint64 amount, koord k);

public:
	/**
	 * Displays amount of money when koordinates are on screen
	 */
	void add_money_message(sint64 amount, koord k);

	/*
	* This defines the three possible solvency states of a player. Solvent is normal.
	* A company in administration can keep playing, but may be taken over. A company
	* in liquidation ceases operation and its assets are put up for sale. After a
	* period, if they be not sold, the assets will be scrapped.
	*/
	enum solvency_status { solvent, in_administration, in_liquidation };

protected:
	/**
	 * Colors of the player
	 */
	uint8 player_color_1, player_color_2;

	/**
	 * Player number; only player 0 can do interaction
	 */
	uint8 player_nr;

	/**
	 * Adds some amount to the maintenance costs.
	 * @param change the change, in thousandths of a Simucent before the
	 * prices.tab adjustment
	 * @param series the prices.tab series that the month change applies to
	 * this amount
	 * @return the new nominal maintenance total for the waytype
	 */
	sint64 add_maintenance(sint64 change, maintenance_series series, waytype_t const wt=ignore_wt);

	/**
	 * Adds or removes building staff headcount.
	 * @param change staff change in hundredths of a person
	 * @param staff_type pakset staff type index
	 * @param wt type of transport used for accounting statistics
	 */
	void add_staff(sint64 change, uint8 staff_type, waytype_t const wt=ignore_wt);

	/**
	 * Is this player an AI player?
	 */
	bool active;

	/**
	 * Are this player allowed to do any changes?
	 */
	bool locked;

	bool unlock_pending;

	// contains the password hash for local games
	pwd_hash_t pwd_hash;

	/**
	 * Allow access to the player number
	 * in the array.
	 * @author: jamespetts, October 2011
	 */
	bool access[MAX_PLAYER_COUNT];

	uint16 favorite_livery_scheme[9/*simline_t::MAX_LINE_TYPE*/];

	/* This flag is set if the player has already been
	 * warned this month that there is insufficient money
	 * for automatic way renewals*/
	bool has_been_warned_about_no_money_for_renewals;

	/// Any player may take over this company at any time if
	/// this evaluates to true.
	bool allow_voluntary_takeover;

	/// Staff costs accrued this month per player.
	/// Key: pay grade
	/// Value: ticks of time employed
	typedef inthashtable_tpl<uint8, sint64, N_BAGS_SMALL> staff_map_player;
	staff_map_player staff_costs_this_month;

public:
	/**
	 * Sums up "count" with number of convois in statistics,
	 * supersedes buche( count, COST_ALL_CONVOIS).
	 */
	void book_convoi_number(int count, const waytype_t wt);

	void book_stop_number(int count);

	/**
	 * Adds construction costs to accounting statistics.
	 * @param amount How much does it cost
	 * @param wt type of transport
	 */
	static void book_construction_costs(player_t * const player, const sint64 amount, const koord k, const waytype_t wt=ignore_wt);

	/**
	 * Accounts bought/sold vehicles.
	 * @param price money used for purchase of vehicle,
	 *              negative value = vehicle bought,
	 *              positive value = vehicle sold
	 * @param wt type of transport for accounting purpose
	 */
	void book_new_vehicle(const sint64 price, const koord k, const waytype_t wt=ignore_wt);

	void book_vehicle_number(const sint64 count, const waytype_t wt);

	/**
	 * Adds income to accounting statistics.
	 * @param amount earned money
	 * @param wt transport type used in accounting statistics
	 * @param cathegory parameter
	 *  0 ... passenger
	 *  1 ... mail
	 *  2 ... good (and powerlines revenue)
	 */
	void book_revenue(const sint64 amount, const koord k, const waytype_t wt=ignore_wt, sint32 cathegory=2);

	/**
	* Adds tax to accounting statistics.
	*/
	void book_tax(const sint64 amount);

	/**
	 * Adds running costs to accounting statistics.
	 * @param amount How much does it cost
	 * @param wt type of transport used for accounting statistics
	 */
	void book_running_costs(const sint64 amount, const waytype_t wt=ignore_wt);

	/**
	 * Adds vehicle staff costs to accounting statistics and the cash balance.
	 * @param amount How much does it cost
	 * @param wt type of transport used for accounting statistics
	 */
	void book_staff_costs(const sint64 amount, const waytype_t wt=ignore_wt);

	/**
	 * Adds vehicle fuel and electricity costs to accounting statistics and the
	 * cash balance.
	 * @param amount How much does it cost
	 * @param wt type of transport used for accounting statistics
	 */
	void book_fuel_costs(const sint64 amount, const waytype_t wt=ignore_wt);
	void book_fuel_duty(const sint64 amount, const waytype_t wt=ignore_wt);

	/**
	 * Adds traveled distance of convoy/vehicle to player statistics.
	 * @param travel distance of convoy
	 * @param wt type of transport used for accounting statistics
	 * @param vehicle number of convoy
	 */
	void book_convoy_distance(const sint64 distance, const waytype_t wt, uint8 vehicle_count);

	/**
	 * Adds monthly vehicle maintenance to accounting statistics.
	 * @param amount (should be negative, will be adjusted for bits_per_month)
	 * @param wt type of transport for accounting
	 * @author neroden
	 */
	void book_vehicle_maintenance(const sint64 amount, const waytype_t wt=ignore_wt);
	void book_vehicle_maintenance_one_off(const sint64 amount, const waytype_t wt=ignore_wt);

	/**
	 * Adds way renewals to accounting statistics.
	 * @param amount (should be negative, will be adjusted for bits_per_month)
	 * @param wt type of transport for accounting
	 * @author jamespetts
	 */
	void book_way_renewal(const sint64 amount, const waytype_t wt = ignore_wt);

	/**
	 * Adds way length to accounting statistics.
	 * @param length factor (will be adjusted for meter per tile and is_diagonal)
	 * @param wt type of transport for accounting
	 */
	void book_way_length(const sint64 meter, const waytype_t wt);

	/**
	 * Books toll paid by our company to someone else.
	 * @param amount money paid to our company
	 * @param wt type of transport used for accounting statistics
	 */
	void book_toll_paid(const sint64 amount, const waytype_t wt=ignore_wt);

	/**
	 * Books toll paid to our company by someone else.
	 * @param amount money paid for usage of our roads,railway,channels, ... ; positive sign
	 * @param wt type of transport used for accounting statistics
	 */
	void book_toll_received(const sint64 amount, waytype_t wt=ignore_wt);

	/**
	 * Add amount of transported passenger, mail, goods to accounting statistics.
	 * @param amount sum of money
	 * @param wt way type
	 * @param index 0 = passenger, 1 = mail, 2 = goods
	 */
	void book_transported(const sint64 amount, const waytype_t wt=ignore_wt, int index=2);

   /**
     * Is player allowed to purchase something of this price, or is player
     * too deep in debt?  (This routine allows the public service player to
	 * always buy anything.)
     * @returns whether player is allowed to purchase something of cost "price"
     * @params price
     */
	bool can_afford(sint64 price) const ;
	/**
	 * Static version.  If player is NULL, player can afford anything.
	 */
	static bool can_afford(player_t* player, sint64 price);

	bool has_money_or_assets() const;

	finance_t * get_finance() { return finance; }

	/**
	 * Is this the public service player?
	 * This is a subroutine to allow the public service player to be redefined in the future
	 */
	bool is_public_service() const { return player_nr == 1; }

	virtual bool set_active( bool b ) { return active = b; }

	bool is_active() const { return active; }

	bool is_locked() const { return locked; }

	bool is_unlock_pending() const { return unlock_pending; }

	void unlock(bool unlock_, bool unlock_pending_=false) { if(check_solvency() != in_liquidation) locked = !unlock_; unlock_pending = unlock_pending_; }

	void check_unlock( const pwd_hash_t& hash ) { locked = (pwd_hash != hash) || check_solvency() == in_liquidation; }

	bool get_has_been_warned_about_no_money_for_renewals() const { return has_been_warned_about_no_money_for_renewals; }
	void set_has_been_warned_about_no_money_for_renewals(bool value) { has_been_warned_about_no_money_for_renewals = value; }

	// some routine needs this for direct manipulation
	pwd_hash_t& access_password_hash() { return pwd_hash; }

	// this type of AIs identifier
	virtual uint8 get_ai_id() const { return HUMAN; }

	simlinemgmt_t simlinemgmt;

	/// Age messages (move them upwards)
	void age_messages(uint32 delta_t);

	/// Handles player colors
	uint8 get_player_color1() const { return player_color_1; }
	uint8 get_player_color2() const { return player_color_2; }
	// Change and report message
	void set_player_color(uint8 col1, uint8 col2);
	// Change, do not report message
	// Used for setting default colors
	void set_player_color_no_message(uint8 col1, uint8 col2);

	/**
	 * @return the name of the player; "player -1" sits in front of the screen
	 */
	const char* get_name() const;
	void set_name(const char *);

	sint8 get_player_nr() const {return player_nr; }

	/**
	 * return true, if the owner is none, myself or player(1), i.e. the ownership _can be taken by player test
	 */
	static bool check_owner( const player_t *owner, const player_t *test );

	/**
	 * @param welt World this players belong to.
	 * @param player_nr Number assigned to this player - it's an ID.
	 */
	player_t(uint8 player_nr );

	virtual ~player_t();

	/**
	 * This is safe to be called with player==NULL
	 */
	static sint64 add_maintenance(player_t *player, sint64 const change, maintenance_series series, waytype_t const wt=ignore_wt)
	{
		if(player) {
			return player->add_maintenance(change, series, wt);
		}
		return 0;
	}

	/**
	 * This is safe to be called with player==NULL.
	 */
	static void add_staff(player_t *player, sint64 const change, uint8 staff_type, waytype_t const wt=ignore_wt)
	{
		if(player) {
			player->add_staff(change, staff_type, wt);
		}
	}

	/**
	 * Adds way length to accounting statistics.
	 * @param length factor (will be adjusted for meter per tile and is_diagonal)
	 * @param wt type of transport for accounting
	 */
	static void add_way_length(player_t* player, const sint64 len, const waytype_t wt)
	{
		if (player) {
			player->book_way_length(len, wt);
		}
	}

	/**
	 * Cached value of scenario completion percentage.
	 * To get correct values for clients call scenario_t::get_completion instead.
	 */
	sint32 get_scenario_completion() const;

	void set_scenario_completion(sint32 percent);

	/**
	 * @return Account balance as a double (floating point) value
	 */
	double get_account_balance_as_double() const;

	sint64 get_account_balance() const;

	/**
	 * @return true when account balance is overdrawn
	 */
	int get_account_overdrawn() const;


	// Returns the player's age (*NOT in month*)
	// This will increase in January
	uint16 get_age() const;
	// return player age in months
	uint16 get_player_age() const { return player_age; }

	/**
	 * Displays messages from the queue of the player on the screen
	 * Show income messages
	 */
	void display_messages();

	/**
	 * Called often by simworld.cc during simulation
	 * @note Any action goes here (only need for AI at the moment)
	 */
	virtual void step();

	/**
	 * Called monthly by simworld.cc during simulation
	 * @returns false if player has to be removed (bankrupt/inactive)
	 */
	virtual bool new_month();

	/**
	 * Called yearly by simworld.cc during simulation
	 */
	virtual void new_year() {}

	/**
	 * Stores/loads the player state
	 * @param file where the data will be saved/loaded
	 */
	virtual void rdwr(loadsave_t *file);

	/*
	 * Called after game is fully loaded;
	 */
	virtual void finish_rd();

	virtual void rotate90( const sint16 y_size );

	/**
	* Calculates the assets of the player
	*/
	void calc_assets();

	/**
	* Updates the assets value of the player
	*/
	void update_assets(sint64 const delta, const waytype_t wt = ignore_wt);

	/**
	 * Report the player one of his vehicles has a problem
	 */
	virtual void report_vehicle_problem(convoihandle_t cnv,const koord3d position);

	/**
	 * Tells the player the result of tool-work commands.
	 * If player is active then play sound, popup error msg etc.
	 */
	virtual void tell_tool_result(tool_t *tool, koord3d pos, const char *err);

	/**
	 * Tells the player that the factory
	 * is going to be deleted (flag==0)
	 */
	enum notification_factory_t {
		notify_delete // notified immediately before object is deleted (and before nulled in the slist_tpl<>)!
	};
	virtual void notify_factory(notification_factory_t, const fabrik_t*) {}

	solvency_status check_solvency() const;

	// Fleet management: a disposal removes vehicles from this player's Fleet.
	// The descriptor name is saved so that the record survives a pakset change.
	struct disposal_record_t
	{
		enum outcome_t { outcome_scrapped = 0, outcome_refunded = 1, outcome_sold = 2 };
		sint32 month = 0;
		const vehicle_desc_t *desc = NULL;
		char desc_name[256] = { 0 };
		uint16 count = 0;
		uint8 outcome = outcome_scrapped;
		uint8 buyer_nr = 0;
		sint64 amount = 0;
		koord3d depot_pos = koord3d::invalid;

		void rdwr(loadsave_t *file);
	};

	// Fleet management: a user-set rule. Every value is a real quantity
	// chosen by the player; the rule never uses a hidden suitability score.
	struct fleet_policy_t
	{
		enum mode_t { mode_off = 0, mode_advise = 1, mode_draft = 2, mode_automatic = 3 };
		enum retirement_action_t { action_replace = 0, action_retire = 1, action_scrap = 2, action_list = 3 };
		enum overhaul_option_t { overhaul_prefer = 0, overhaul_upgrade = 1, overhaul_replace_if_costly = 2, overhaul_best_value = 3 };

		uint8 mode = mode_off;
		uint8 least_busy_depot = 0;
		uint8 prefer_new_stock = 0;
		uint8 retirement_type_months_enabled = 0;
		uint16 retirement_type_months = 0;
		uint8 service_maintenance = 0;
		uint8 service_overhaul = 0;
		uint8 service_any = 1;
		uint8 condition_availability = 0;
		uint16 availability_threshold = 0;
		uint8 condition_mileage = 0;
		uint32 mileage_threshold = 0;
		uint8 condition_any = 1;
		uint8 retirement_action = action_replace;
		uint8 overhaul_option = overhaul_prefer;
		uint8 automatic_confirmed = 0;
		char target_type_name[256] = { 0 };

		// Which of the four policy definitions this record holds. The first
		// fleet_policy_count records of a save made before revision 40 are the
		// four global definitions and take their policy number from the index.
		uint8 policy_nr = 0;
		// The vehicle type that this record applies to. Empty means every type;
		// the empty-type record is the default that a per-type record copies.
		char type_name[256] = { 0 };
		// A policy applies to every line unless all_lines is cleared, in which
		// case line_ids names the lines it applies to.
		uint8 all_lines = 1;
		vector_tpl<uint16> line_ids;

		void rdwr(loadsave_t *file);
	};

	// Fleet management: one logged run of a policy.
	struct policy_log_t
	{
		sint32 month = 0;
		uint8 policy_nr = 0;
		uint16 affected = 0;
		char reason[128] = { 0 };
		char result[128] = { 0 };

		void rdwr(loadsave_t *file);
	};

	enum { max_disposal_records = 16, max_policy_log_records = 16, fleet_policy_count = 4 };

	static const char* const fleet_policy_names[fleet_policy_count];

	vector_tpl<disposal_record_t> disposal_records;
	vector_tpl<fleet_policy_t> fleet_policies;
	vector_tpl<policy_log_t> policy_log;

	void append_disposal_record(const vehicle_desc_t *desc, uint16 count, uint8 outcome, uint8 buyer_nr, sint64 amount, const koord3d &depot_pos);
	void append_policy_log(uint8 policy_nr, uint16 affected, const char *reason, const char *result);
	const vector_tpl<disposal_record_t>& get_disposal_records() const { return disposal_records; }
	const vector_tpl<fleet_policy_t>& get_fleet_policies() const { return fleet_policies; }
	vector_tpl<fleet_policy_t>& get_fleet_policies() { return fleet_policies; }
	const vector_tpl<policy_log_t>& get_policy_log() const { return policy_log; }
	// Find the policy record for one definition and one vehicle type. The
	// per-type record is preferred; an empty type name selects the global
	// default. Returns NULL when no matching record exists.
	const fleet_policy_t *find_fleet_policy(uint8 policy_nr, const char *type_name) const;
	// The same lookup for a line-specific decision. A type-specific record
	// with a matching line scope wins over a type-specific record for every
	// line, which wins over a global record for the matching line, which wins
	// over a global record for every line.
	const fleet_policy_t *find_fleet_policy(uint8 policy_nr, const char *type_name, uint16 line_id) const;
	// Return the record for a definition and type, creating a per-type copy of
	// the global default when create is true and none exists.
	fleet_policy_t *get_fleet_policy(uint8 policy_nr, const char *type_name, bool create);
	void step_fleet_policies();

private:
	/// undo information
	vector_tpl<koord3d> last_built;
	waytype_t undo_type;

public:
	/**
	 * Function for UNDO
	 */
	void init_undo(waytype_t t, unsigned short max );

	/**
	 * Function for UNDO
	 */
	void add_undo(koord3d k);

	/**
	 * Function for UNDO
	 */
	sint64 undo();

private:
	// headquarters stuff
	sint32 headquarter_level;
	koord headquarter_pos;

	// The signalbox last selected. Used for placing signals attached to this box.
	// Local only: this datum is transmitted over the network when the tool is used.
	// Do not load/save.
	signalbox_t* selected_signalbox;

public:
	void add_headquarter(short hq_level, koord hq_pos)
	{
		headquarter_level = hq_level;
		headquarter_pos = hq_pos;
	}
	koord get_headquarter_pos() const { return headquarter_pos; }
	short get_headquarters_level() const { return headquarter_level; }

	/// The number of depots owned by this company.
	uint32 count_depots() const;

	void begin_liquidation();
	void complete_liquidation();

	bool allows_access_to(uint8 other_player_nr) const { return player_nr == other_player_nr || access[other_player_nr]; }
	void set_allow_access_to(uint8 other_player_nr, bool allow) { access[other_player_nr] = allow; }

	uint16 get_favorite_livery_scheme_index(uint8 linetype = 0) const { assert(linetype<9/*simline_t::MAX_LINE_TYPE*/); return favorite_livery_scheme[linetype]; }
	void set_favorite_livery_scheme_index(uint8 linetype = 0, uint16 livery_scheme_index = UINT16_MAX)
	{
		if (linetype >= 9/*simline_t::MAX_LINE_TYPE*/) { linetype = 0; }
		favorite_livery_scheme[linetype] = livery_scheme_index;
	}

	bool get_allow_voluntary_takeover() const { return allow_voluntary_takeover; }
	void set_allow_voluntary_takeover(bool value) { allow_voluntary_takeover = value; }

	bool available_for_takeover() const { return allow_voluntary_takeover || check_solvency() != solvent; }

	void set_selected_signalbox(signalbox_t* sb);
	const signalbox_t* get_selected_signalbox() const { return selected_signalbox; }
	signalbox_t* get_selected_signalbox() { return selected_signalbox; }

	const char* can_take_over(player_t* target_player);
	void take_over(player_t* target_player);
	/// Returns *negative* number constituting the cost
	sint64 calc_takeover_cost() const;
};

#endif
