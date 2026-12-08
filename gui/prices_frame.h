/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_PRICES_FRAME_H
#define GUI_PRICES_FRAME_H


#include "gui_frame.h"
#include "components/gui_aligned_container.h"
#include "components/gui_button.h"
#include "components/gui_chart.h"
#include "components/gui_label.h"
#include "components/gui_scrollpane.h"
#include "components/gui_tab_panel.h"
#include "components/gui_table.h"
#include "components/action_listener.h"
#include "simwin.h"
#include "../player/finance.h"

/**
 * History of the prices.tab price factors (inflation indices), interest rates,
 * corporation tax rates, fuel prices and staff wages.
 * Passive display window: reads karte_t price/fuel/staff data; no simulation interaction.
 * Layout: the top tabs choose tables or graphs; sub-tabs choose the item group. Each table
 * holds the years as rows (26 rows, scrolled vertically) and the series of the selected
 * group as columns, drawn with the gui_table_* cells (theme backgrounds, grid borders,
 * alternating row bands); each table and graph has a toggle button per series, controlling
 * the column or curve visibility. Fuel types with no cost or duty anywhere in the displayed
 * span are omitted. A fuel series draws a solid curve for the net fuel price plus fuel duty
 * and a pale ghost curve for the net fuel price alone; the ghost curve is absent in years
 * whose duty is zero. On the graph page, the **Show fuel duty for** waytype buttons choose
 * the fuel duty series; pressing the selected button again removes the duty. Hovering a fuel
 * curve fills the band between its two curves. The table page has no duty controls; it
 * shows the prices for the current selection.
 *
 * When the timeline is disabled (`welt->get_timeline_year_month() == 0`), prices never
 * change, so the window shows a simplified current-values table instead: current price
 * indices, current fuel prices with the selected waytype's fuel duty and current staff
 * wages, with no charts and no history tabs. Interest and tax rates are omitted because
 * `karte_t::get_inflation_adjusted_price` returns its `base_price` argument without
 * reading the pakset rate series when `monthyear` is 0.
 */
class prices_frame_t : public gui_frame_t, private action_listener_t
{
public:
	// Years of history displayed; the same span as the player finance yearly graphs.
	static const uint8 YEARS_DISPLAYED = MAX_PLAYER_HISTORY_YEARS;

private:
	enum series_kind_t { sk_index, sk_rate, sk_fuel, sk_staff, MAX_KINDS };
	enum rate_id_t { rate_base = 0, rate_overdraft, rate_tax, rate_required_yield };

	struct series_t {
		series_kind_t kind;
		uint8 id;                 // price_type / rate_id_t / traction type / staff type
		const char* name;         // translation key (static literal or name_buf)
		char name_buf[64];        // storage for composed names (staff types)
		char desc_key[48];        // storage for the staff-type description translation key
		PIXVAL color;
		gui_chart_t* chart;
		uint32 curve_id;
		uint32 ghost_curve_id;    // fuel section: pale curve for the net fuel price alone
		uint8 chart_stride;       // number of series in the section (row width of its chart table)
		sint64* chart_values;     // &chart_table[column of this series]; YEARS_DISPLAYED entries, stride chart_stride
		sint64* ghost_chart_values; // fuel section: &fuel_ghost_chart_table[column], or NULL
		button_t* chart_toggle;   // graph curve visibility button
		button_t* table_toggle;   // table column visibility button
		gui_table_header_t* header; // table column header
		gui_table_cell_buf_t* cells[YEARS_DISPLAYED];
		bool available;           // false when the selected waytype has no price or duty for this series
	};

	// One item group: price indices, interest and tax rates, fuel prices, staff wages.
	struct section_t {
		const char* title;        // translation key
		bool present;
		uint8 first_series;
		uint8 series_count;
		sint32 first_year;        // earliest year defined by any series in this section, or 0
		int curve_type;
		int precision;
		gui_aligned_container_t page;         // table tab page: head + scrolled grid
		gui_aligned_container_t head;         // fixed table controls above the grid
		gui_aligned_container_t cont;         // scrolled table grid
		gui_scrollpane_t scrolly;
		gui_aligned_container_t* table_grid;  // table grid, owned by cont
		gui_aligned_container_t* toggle_row;  // table series toggle row
		button_t* select_all;                 // show every table series column
		button_t* select_none;                // hide every table series column
		gui_aligned_container_t cont_chart;   // graphs tab content
		gui_scrollpane_t scrolly_chart;
		gui_chart_t chart;
		// Separate note labels per tab: one component instance cannot live in two
		// containers (each parent would overwrite its position on resize).
		gui_label_buf_t note_table;
		gui_label_buf_t note_chart;
		gui_table_header_buf_t* year_cells[YEARS_DISPLAYED];

		section_t() :
			present(false),
			first_series(0),
			series_count(0),
			first_year(0),
			curve_type(gui_chart_t::STANDARD),
			precision(0),
			scrolly(&cont, false, true),
			table_grid(NULL),
			toggle_row(NULL),
			select_all(NULL),
			select_none(NULL),
			scrolly_chart(&cont_chart, false, true)
		{
			for (uint8 j = 0; j < YEARS_DISPLAYED; j++) {
				year_cells[j] = NULL;
			}
		}
	};

	// One row of the simplified current-values view shown when the timeline is
	// disabled. The row records what update_simple_values() must recompute; the
	// table cells themselves are owned by simple_cont.
	struct simple_row_t {
		series_kind_t kind;
		uint8 id;                     // price_type / traction type / staff type
		gui_table_cell_buf_t* value;  // current value cell
		gui_table_cell_buf_t* duty;   // fuel rows: the duty included in value; otherwise NULL
	};

	vector_tpl<series_t> series;
	section_t sections[MAX_KINDS];

	// Chart value tables, layout [year][series within section], sized once in
	// build_series() and never resized afterwards (the chart curves hold pointers into them).
	vector_tpl<sint64> index_chart_table;
	vector_tpl<sint64> rate_chart_table;
	vector_tpl<sint64> fuel_chart_table;
	vector_tpl<sint64> fuel_ghost_chart_table;
	vector_tpl<sint64> staff_chart_table;

	// Fuel-duty waytypes that the pakset defines for at least one engine type, and
	// the waytype currently shown. An empty list means the pakset defines no duty.
	vector_tpl<uint8> fuel_waytypes;
	uint8 fuel_waytype = road_wt;
	bool fuel_duty_enabled = true;
	vector_tpl<button_t*> fuel_waytype_buttons_table;
	vector_tpl<button_t*> fuel_waytype_buttons_chart;

	gui_tab_panel_t tabs;
	gui_tab_panel_t sub_tabs_table;
	gui_tab_panel_t sub_tabs_charts;

	// "Recent" (last YEARS_DISPLAYED years) versus "all time" (since the game
	// start, decimated): a mutually exclusive pair; bt_all_time.pressed selects
	// the whole-history span.
	button_t bt_recent;
	button_t bt_all_time;

	uint32 last_month;

	// Frame decorations (border + tab headers + scrollbars) measured once on the
	// first draw, when create_win has finally sized and laid out the window. The
	// content minimum varies per sub-tab; the decoration around it does not.
	scr_size chrome_size;
	bool fitted;

	// Simplified current-values view, shown when the timeline is disabled: one
	// table of current values and no charts or history tabs. simple_view diverts
	// the fuel-duty waytype buttons to update_simple_values().
	bool simple_view;
	gui_aligned_container_t simple_cont;
	gui_scrollpane_t simple_scrolly;
	vector_tpl<simple_row_t> simple_rows;

	void build_series();
	void build_fuel_waytype_controls();
	void build_fuel_waytype_buttons(gui_aligned_container_t* row, vector_tpl<button_t*>& buttons);
	void build_table(section_t& s, uint8 kind);
	void build_toggles(section_t& s, bool chart);
	void build_chart(section_t& s, uint8 kind);
	void build_simple_view();
	void update_simple_values();
	void add_simple_section(const char* title);
	void add_simple_row(series_kind_t kind, uint8 id, const char* name);
	void update_values();
	void update_fuel_series_visibility();
	void toggle_fuel_waytype(uint8 waytype);
	void set_table_column_visible(series_t& s, bool visible);
	void update_table_columns(section_t& s);
	void update_toggle_columns(section_t& s, scr_coord_val width);

	// True when the engine type has its own fuel price or any fuel-duty series.
	bool fuel_engine_defined(uint8 engine_type) const;

	// True when the engine type has a non-zero price or duty for this waytype
	// anywhere in the displayed span.
	bool fuel_series_in_use(uint8 engine_type, uint8 waytype) const;

	// The price and duty that a fuel series uses. Battery and fuel-cell traction
	// without a series of its own uses the electric series.
	sint64 effective_fuel_cost(sint32 monthyear, uint8 engine_type) const;
	sint64 effective_fuel_duty(sint32 monthyear, uint8 engine_type, uint8 waytype) const;

	// Number of years between two displayed rows: 1 for the recent view, or a
	// larger step that decimates the section's whole span down to ~YEARS_DISPLAYED
	// points for the all-time view.
	sint32 year_step(const section_t& s) const;

	// Year shown in row j: the recent view counts back from the current year; the
	// all-time view stops at the section's earliest defined year.
	sint32 display_row_year(const section_t& s, uint8 j) const;

	// First year defined by a series, or 0 when the pakset defines none.
	sint32 series_first_year(const series_t& s) const;

	// Snap the window to the active view's content (tall narrow tables of varying
	// width, short wide graphs); called on tab switches and once on the first draw.
	void fit_to_content();

public:
	prices_frame_t();

	// Update the wrapping toggle rows before laying out a new window size.
	void set_windowsize(scr_size size) OVERRIDE;

	/**
	 * Set the window associated helptext
	 * @return the filename for the helptext, or NULL
	 */
	const char * get_help_filename() const OVERRIDE { return "prices.txt"; }

	void draw(scr_coord pos, scr_size size) OVERRIDE;

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;

	// since no information is needed to restore this, returning magic is enough
	uint32 get_rdwr_id() OVERRIDE { return magic_prices_frame; }
};

#endif
