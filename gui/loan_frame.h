/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_LOAN_FRAME_H
#define GUI_LOAN_FRAME_H


#include "gui_frame.h"
#include "components/action_listener.h"
#include "components/gui_aligned_container.h"
#include "components/gui_button.h"
#include "components/gui_chart.h"
#include "components/gui_combobox.h"
#include "components/gui_label.h"
#include "components/gui_numberinput.h"
#include "components/gui_scrollpane.h"
#include "components/gui_tab_panel.h"
#include "components/gui_table.h"

#include "../player/finance.h"
#include "../utils/cbuffer_t.h"


class player_t;


/**
 * A table header with a single-line height. The standard gui_table_header_t
 * leaves two pixels of vertical padding, which makes the financing tables
 * taller than their data rows.
 */
class compact_financing_header_t : public gui_table_header_t
{
public:
	compact_financing_header_t(const char *text, PIXVAL bgcolor = SYSCOL_TH_BACKGROUND_TOP,
		gui_label_t::align_t align = gui_label_t::centered, bool border_tl = false, bool border_br = true)
		: gui_table_header_t(text, bgcolor, align, border_tl, border_br)
	{
		set_padding(scr_size(3, 0));
		set_flexible(true, false);
	}
};


/**
 * Instrument table: reports a non-zero scroll minimum so that
 * gui_scrollpane_t::get_min_size() uses the table's own minimum size instead of
 * collapsing to the scrollbar width.
 */
class loan_instrument_table_t : public gui_aligned_container_t
{
public:
	scr_size get_min_scroll_size() const OVERRIDE { return scr_size(1, 1); }
};


/**
 * Outside-capital table: reports a non-zero scroll minimum so that
 * gui_scrollpane_t::get_min_size() uses the table's own minimum size.
 */
class loan_equity_table_t : public gui_aligned_container_t
{
public:
	scr_size get_min_scroll_size() const OVERRIDE { return scr_size(1, 1); }
};


/**
 * A horizontal score bar with a percentage label to its right.
 *
 * The fill and the label show the value as a whole-number percentage of the
 * maximum, rounded to the nearest per cent. The fill is green at 75 per cent
 * or more, yellow at 50 or more, orange at 25 or more and red below.
 */
class financing_score_bar_t : public gui_component_t
{
	sint32 value = 0;
	sint32 maximum = 100;
	scr_coord_val bar_width = D_BUTTON_WIDTH;

public:
	void set_value(sint32 value_, sint32 maximum_ = 100)
	{
		value = value_;
		maximum = maximum_;
	}

	void draw(scr_coord offset) OVERRIDE;

	scr_size get_min_size() const OVERRIDE;

	scr_size get_max_size() const OVERRIDE { return get_min_size(); }
};


/**
 * Financing window: debt financing and equity financing for one player's
 * company, each in its own tab.
 */
class loan_frame_t : public gui_frame_t, private action_listener_t
{
	static const uint8 MAX_INSTRUMENT_ROWS = 16;
	static const uint8 INSTRUMENT_COLUMNS = 10;
	static const uint8 INSTRUMENT_ACTION_START = 8;
	static const uint8 CHART_SERIES = 3;
	static const uint8 MAX_EQUITY_ROWS = 16;
	static const uint8 EQUITY_COLUMNS = 7;
	static const uint8 EQUITY_DATA_COLUMNS = 5;
	static const uint8 EQUITY_CHART_SERIES = 2;

	player_t *player;

	gui_tab_panel_t tabs;
	gui_aligned_container_t debt_page;
	gui_aligned_container_t equity_page;

	loan_instrument_table_t instrument_cont;
	gui_scrollpane_t instrument_scroll;

	/// Rows of the instrument table: type, start, maturity, rate, original
	/// principal, outstanding principal, next payment, interest remaining,
	/// repay button and refinance button.
	gui_table_cell_buf_t instrument_rows[MAX_INSTRUMENT_ROWS][INSTRUMENT_ACTION_START];
	button_t bt_repay[MAX_INSTRUMENT_ROWS];
	button_t bt_refinance[MAX_INSTRUMENT_ROWS];

	// The borrower view.
	gui_label_buf_t lb_rating;
	gui_label_buf_t lb_credit_limit;
	gui_label_buf_t lb_available;
	gui_label_buf_t lb_secured_debt;
	gui_label_buf_t lb_asset_value;
	gui_label_buf_t lb_gearing;

	// The borrowing form.
	gui_combobox_t type_c;
	button_t term_buttons[LOAN_TERM_MAX];
	gui_numberinput_t amount;
	button_t bt_borrow;
	gui_label_buf_t lb_quote;
	gui_label_buf_t lb_status;
	cbuffer_t repay_tooltip;
	sint32 debt_default_amount;

	loan_term_t selected_term;
	uint16 selected_type;
	bool quote_valid;
	bool credit_blocked;

	gui_chart_t chart;
	sint64 chart_table[MAX_PLAYER_HISTORY_MONTHS][CHART_SERIES];
	button_t chart_toggles[CHART_SERIES];
	uint32 chart_curve_ids[CHART_SERIES];
	bool chart_curve_visible[CHART_SERIES];

	uint32 last_month;
	uint32 last_loan_count;

	// The equity financing view.
	loan_equity_table_t equity_cont;
	gui_scrollpane_t equity_scroll;
	gui_table_cell_buf_t equity_rows[MAX_EQUITY_ROWS][EQUITY_DATA_COLUMNS];
	button_t bt_buyback[MAX_EQUITY_ROWS];

	financing_score_bar_t market_rating_bar;
	financing_score_bar_t market_appetite_bar;
	gui_label_buf_t lb_share_capital;
	gui_label_buf_t lb_founders_stake;
	gui_label_buf_t lb_equity_facility;
	gui_label_buf_t lb_available_equity;
	gui_label_buf_t lb_required_yield;
	gui_label_buf_t lb_weighted_yield;
	gui_label_buf_t lb_dividend_paid;
	gui_label_buf_t lb_annual_dividend;
	gui_label_buf_t lb_retained_earnings;
	gui_label_buf_t lb_reserve_floor_amount;
	financing_score_bar_t rating_bars[4];
	gui_label_buf_t rating_weights[4];

	button_t policy_buttons[3];
	gui_numberinput_t payout_input;
	gui_numberinput_t reserve_input;
	gui_combobox_t shortfall_c;
	dividend_policy_t displayed_policy;
	bool policy_change_pending;

	gui_chart_t equity_chart;
	sint64 equity_chart_table[MAX_PLAYER_HISTORY_MONTHS][EQUITY_CHART_SERIES];
	button_t equity_chart_toggles[EQUITY_CHART_SERIES];
	uint32 equity_curve_ids[EQUITY_CHART_SERIES];
	bool equity_curve_visible[EQUITY_CHART_SERIES];

	gui_numberinput_t equity_amount;
	button_t bt_issue_equity;
	gui_label_buf_t lb_equity_quote;
	gui_label_buf_t lb_equity_quote_dividend;
	gui_label_buf_t lb_equity_status;
	cbuffer_t buyback_tooltip;
	sint32 equity_default_amount;

	uint32 last_equity_count;
	bool equity_quote_valid;

	finance_t *get_finance() const;

	void update_data();
	void update_quote();
	void update_equity_quote();
	void update_equity_data();
	void update_policy_buttons();
	void update_chart_toggles();

	static sint32 get_inflation_adjusted_default(karte_t *world, sint32 base_amount);

public:
	loan_frame_t(player_t *player);

	const char *get_help_filename() const OVERRIDE { return "financing.txt"; }

	void draw(scr_coord pos, scr_size size) OVERRIDE;

	bool action_triggered(gui_action_creator_t *comp, value_t v) OVERRIDE;

	void rdwr(loadsave_t *file) OVERRIDE;

	uint32 get_rdwr_id() OVERRIDE { return magic_loan_frame; }
};

#endif
