/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "prices_frame.h"

#include "gui_theme.h"
#include "components/gui_waytype_tab_panel.h"
#include "../simcolor.h"
#include "../simskin.h"
#include "../simworld.h"
#include "../display/simgraph.h"
#include "../descriptor/skin_desc.h"
#include "../descriptor/vehicle_desc.h"
#include "../dataobj/settings.h"
#include "../dataobj/translator.h"
#include "../utils/simstring.h"


// The line colour palette holds MAX_LINE_COLOR_PALETTE distinct colours. Stepping
// through it 17 entries at a time (17 shares no factor with the palette size)
// makes consecutive series take colours from different parts of the palette, and
// uses every palette colour before any colour repeats.
static PIXVAL series_color(uint16 index)
{
	return line_color_idx_to_rgb((uint8)((index * 17) % MAX_LINE_COLOR_PALETTE));
}


static const char* const section_title[4] =
{
	"Price indices",
	"Interest and tax rates",
	"Fuel prices",
	"Staff wages"
};


// The waytypes that fuel_duty[engine,waytype] keys may use. The order matches
// karte_t::fuel_duty_init().
static const waytype_t fuel_duty_waytypes[] =
{
	road_wt, track_wt, water_wt, tram_wt, narrowgauge_wt,
	monorail_wt, maglev_wt, air_wt
};


static const char* rate_row_name[4] =
{
	"Base rate",
	"Overdraft rate",
	"Corporation tax",
	"Required yield"
};


static const uint8 rate_row_color[4] =
{
	COL_INTEREST,
	COL_RED,
	COL_DARK_ORCHID,
	COL_BLUE
};


prices_frame_t::prices_frame_t() :
	gui_frame_t(translator::translate("Prices and rates")),
	last_month(welt->get_last_month()),
	chrome_size(0, 0),
	fitted(false),
	simple_view(false),
	simple_scrolly(&simple_cont, false, true)
{
	set_table_layout(1, 0);

	if (welt->get_timeline_year_month() == 0)
	{
		// Timeline disabled: prices, fuel costs and wages never change, so there is
		// no history to chart. Show the current values instead.
		build_simple_view();
		set_resizemode(diagonal_resize);
		reset_min_windowsize();
		set_windowsize(get_min_windowsize());
		return;
	}

	for (uint8 k = 0; k < MAX_KINDS; k++) {
		sections[k].title = section_title[k];
	}
	sections[sk_index].curve_type = gui_chart_t::PERCENT;
	sections[sk_index].precision = 0;
	sections[sk_rate].curve_type = gui_chart_t::PERCENT;
	sections[sk_rate].precision = 0;
	sections[sk_fuel].curve_type = gui_chart_t::MONEY;
	sections[sk_fuel].precision = 2;
	sections[sk_staff].curve_type = gui_chart_t::MONEY;
	sections[sk_staff].precision = 2;

	build_series();
	build_fuel_waytype_controls();

	if (series.get_count() == 0)
	{
		// The pakset defines no prices, fuel costs or staff wages, so no entry in
		// sections is present. Adding the "Tables" and "Graphs" tabs here would
		// leave their sub-tab panels without pages; gui_tab_panel_t::infowin_event
		// and gui_tab_panel_t::draw dereference the active page.
		new_component<gui_label_t>("This pakset defines no prices, fuel costs or staff wages, so there is no history to show.");
		set_resizemode(diagonal_resize);
		reset_min_windowsize();
		set_windowsize(get_min_windowsize());
		return;
	}

	for (uint8 k = 0; k < MAX_KINDS; k++) {
		section_t& s = sections[k];
		if (!s.present) {
			continue;
		}
		build_table(s, k);
		build_chart(s, k);
		sub_tabs_table.add_tab(&s.page, translator::translate(s.title));
		sub_tabs_charts.add_tab(&s.scrolly_chart, translator::translate(s.title));
	}

	tabs.add_tab(&sub_tabs_table, translator::translate("Tables"));
	tabs.add_tab(&sub_tabs_charts, translator::translate("Graphs"));
	tabs.add_listener(this);
	sub_tabs_table.add_listener(this);
	sub_tabs_charts.add_listener(this);

	// Period selector: the most recent years, or the whole history available in
	// the pakset series (mutually exclusive, like a radio pair).
	bt_recent.init(button_t::roundbox_state, "Recent");
	bt_all_time.init(button_t::roundbox_state, "All time");
	bt_recent.set_tooltip("Show only the most recent years.");
	bt_all_time.set_tooltip("Show the whole history, sampled every few years.");
	bt_recent.add_listener(this);
	bt_all_time.add_listener(this);
	bt_recent.pressed = true;
	gui_aligned_container_t* const period_sel = add_table(2, 1);
	period_sel->set_spacing(scr_size(D_H_SPACE, 0));
	period_sel->add_component(&bt_recent);
	period_sel->add_component(&bt_all_time);
	end_table();
	add_component(&tabs);

	update_values();
	update_fuel_series_visibility();

	set_resizemode(diagonal_resize);
	reset_min_windowsize();
	set_windowsize(get_min_windowsize());
	// The window is not fitted here: create_win() subsequently floors every new
	// window to D_DEFAULT_WIDTH x D_DEFAULT_HEIGHT, so fitting must wait until the
	// first draw (see draw()).
}


void prices_frame_t::set_windowsize(scr_size size)
{
	gui_frame_t::set_windowsize(size);

	// The head spans the page width inside its left and right margins. Set each
	// toggle row's column count for that width, then lay out again so the new row
	// count and the window size agree.
	const scr_coord_val head_width = max((scr_coord_val)1, get_client_windowsize().w - D_MARGIN_LEFT - D_MARGIN_RIGHT);
	for (uint8 k = 0; k < MAX_KINDS; k++) {
		if (sections[k].present) {
			update_toggle_columns(sections[k], head_width);
		}
	}
	gui_aligned_container_t::set_size(get_client_windowsize());
}


// Display names for the price-index series. The canonical price_type strings double
// as config/prices.tab keys and must stay byte-stable, so the dialog maps them to
// presentable (translatable) labels instead of renaming them.
static const char* index_series_display_key(uint8 pt)
{
	switch (pt) {
		case price_type::general:             return "General";
		case price_type::passenger_fare:      return "Passenger fares";
		case price_type::mail_rate:           return "Mail rates";
		case price_type::goods_rate:          return "Goods rates";
		case price_type::vehicle_purchase:    return "Vehicle purchase";
		case price_type::vehicle_maintenance: return "Vehicle maintenance";
		case price_type::buildings:           return "Buildings";
		case price_type::infrastructure:      return "Infrastructure";
		case price_type::city_land:           return "City land";
		case price_type::country_land:        return "Country land";
		default:                              return karte_t::get_price_type_name(pt);
	}
}


bool prices_frame_t::fuel_engine_defined(uint8 engine_type) const
{
	if (karte_t::is_fuel_cost_defined(engine_type)) {
		return true;
	}
	for (uint8 w = 0; w < lengthof(fuel_duty_waytypes); w++) {
		if (karte_t::is_fuel_duty_defined(engine_type, (uint8)fuel_duty_waytypes[w])) {
			return true;
		}
	}
	return false;
}


sint64 prices_frame_t::effective_fuel_cost(sint32 monthyear, uint8 engine_type) const
{
	if ((engine_type == vehicle_desc_t::battery || engine_type == vehicle_desc_t::fuel_cell)
		&& !karte_t::is_fuel_cost_defined(engine_type))
	{
		return welt->get_fuel_cost(monthyear, vehicle_desc_t::electric);
	}
	return welt->get_fuel_cost(monthyear, engine_type);
}


sint64 prices_frame_t::effective_fuel_duty(sint32 monthyear, uint8 engine_type, uint8 waytype) const
{
	if (!fuel_duty_enabled) {
		return 0;
	}
	if ((engine_type == vehicle_desc_t::battery || engine_type == vehicle_desc_t::fuel_cell)
		&& !karte_t::is_fuel_duty_defined(engine_type, waytype))
	{
		return welt->get_fuel_duty(monthyear, vehicle_desc_t::electric, waytype);
	}
	return welt->get_fuel_duty(monthyear, engine_type, waytype);
}


bool prices_frame_t::fuel_series_in_use(uint8 engine_type, uint8 waytype) const
{
	const sint32 current_monthyear = welt->get_timeline_year_month();
	const sint32 start_year = welt->get_settings().get_starting_year();
	const sint32 start_monthyear = (sint32)start_year * 12 + (sint32)welt->get_settings().get_starting_month();
	for (uint8 j = 0; j < YEARS_DISPLAYED; j++) {
		const sint32 row_year = display_row_year(sections[sk_fuel], j);
		const sint32 monthyear = (j == 0) ? current_monthyear : (row_year == start_year ? start_monthyear : row_year * 12 + 11);
		if (effective_fuel_cost(monthyear, engine_type) != 0
			|| effective_fuel_duty(monthyear, engine_type, waytype) != 0) {
			return true;
		}
	}
	return false;
}


void prices_frame_t::build_fuel_waytype_controls()
{
	fuel_waytypes.clear();
	fuel_waytype_buttons_table.clear();
	fuel_waytype_buttons_chart.clear();

	for (uint8 w = 0; w < lengthof(fuel_duty_waytypes); w++) {
		bool defined = false;
		for (uint8 engine = 0; engine < vehicle_desc_t::MAX_TRACTION_TYPE; engine++) {
			if (karte_t::is_fuel_duty_defined(engine, (uint8)fuel_duty_waytypes[w])) {
				defined = true;
				break;
			}
		}
		if (defined) {
			fuel_waytypes.append((uint8)fuel_duty_waytypes[w]);
		}
	}

	fuel_waytype = fuel_waytypes.get_count() > 0 ? fuel_waytypes[0] : (uint8)road_wt;
	fuel_duty_enabled = fuel_waytypes.get_count() > 0;
}


void prices_frame_t::build_fuel_waytype_buttons(gui_aligned_container_t* row, vector_tpl<button_t*>& buttons)
{
	buttons.clear();
	for (uint32 i = 0; i < fuel_waytypes.get_count(); i++) {
		const waytype_t waytype = (waytype_t)fuel_waytypes[i];
		const char* const name = gui_waytype_tab_panel_t::get_translated_waytype_name(waytype);
		const char* const label = name != NULL ? name : "?";
		const skin_desc_t* const skin = skinverwaltung_t::get_waytype_skin(waytype);
		button_t* const button = row->new_component<button_t>();
		if (skin != NULL) {
			button->init(button_t::imagebox_state, "");
			button->set_image(skin->get_image_id(0));
			button->set_size(button->get_min_size());
		}
		else {
			button->init(button_t::roundbox_state, "");
		}
		// The waytype names are already translated; pass them through unchanged.
		button->set_no_translate(true);
		if (skin == NULL) {
			button->set_text(label);
		}
		button->set_tooltip(label);
		button->add_listener(this);
		button->pressed = fuel_duty_enabled && (fuel_waytypes[i] == fuel_waytype);
		buttons.append(button);
	}
}


sint32 prices_frame_t::year_step(const section_t& s) const
{
	if (!bt_all_time.pressed) {
		return 1;
	}
	// Whole history: decimate the span from the section's earliest defined year to
	// the current year so that about YEARS_DISPLAYED points are shown.
	const sint32 current_year = welt->get_timeline_year_month() / 12;
	const sint32 first_year = s.first_year > 0
		? min(s.first_year, current_year)
		: welt->get_settings().get_starting_year();
	const sint32 span = max(0, current_year - first_year);
	return max(1, (span + YEARS_DISPLAYED - 2) / (YEARS_DISPLAYED - 1));
}


sint32 prices_frame_t::display_row_year(const section_t& s, uint8 j) const
{
	const sint32 current_year = welt->get_timeline_year_month() / 12;
	const sint32 row_year = current_year - (sint32)j * year_step(s);
	if (!bt_all_time.pressed) {
		return row_year;
	}
	const sint32 first_year = s.first_year > 0
		? min(s.first_year, current_year)
		: welt->get_settings().get_starting_year();
	return max(first_year, row_year);
}


sint32 prices_frame_t::series_first_year(const series_t& s) const
{
	switch (s.kind) {
		case sk_index:
			return karte_t::get_price_first_year(s.id);
		case sk_rate:
			if (s.id == rate_tax) {
				return karte_t::get_price_first_year(price_type::corporation_tax);
			}
			if (s.id == rate_required_yield) {
				return karte_t::get_price_first_year(price_type::required_yield);
			}
			return karte_t::get_price_first_year(price_type::base_rate);
		case sk_fuel:
			if ((s.id == vehicle_desc_t::battery || s.id == vehicle_desc_t::fuel_cell)
				&& !karte_t::is_fuel_cost_defined(s.id)) {
				return karte_t::get_fuel_first_year(vehicle_desc_t::electric);
			}
			return karte_t::get_fuel_first_year(s.id);
		case sk_staff:
			return karte_t::get_staff_first_year(s.id);
		default:
			return 0;
	}
}


void prices_frame_t::build_series()
{
	// Count the rows of every section first and size the series vector once: entries
	// hold pointers into their own name_buf, so the vector must not reallocate afterwards.
	// The count must match the series actually added below exactly; any gap leaves
	// uninitialised entries that update_values() would then dereference.
	uint8 counts[MAX_KINDS] = { 0, 0, 0, 0 };

	for (uint8 pt = 0; pt < price_type::corporation_tax; pt++) {
		if (karte_t::is_price_type_defined(pt)) {
			counts[sk_index]++;
		}
	}
	if (karte_t::is_price_type_defined(price_type::base_rate)) {
		counts[sk_rate] += 2;
	}
	if (karte_t::is_price_type_defined(price_type::corporation_tax)) {
		counts[sk_rate]++;
	}
	if (karte_t::is_price_type_defined(price_type::required_yield)) {
		counts[sk_rate]++;
	}
	for (uint8 et = 0; et < vehicle_desc_t::MAX_TRACTION_TYPE; et++) {
		// An engine type has a series when it has its own fuel price or any fuel-duty
		// series. Battery and fuel-cell traction without a series of its own is covered
		// by the electric series, because get_fuel_cost_per_unit() and
		// get_fuel_duty_per_unit() use the electric price and duty in that case.
		if (fuel_engine_defined(et)) {
			counts[sk_fuel]++;
		}
	}
	for (uint16 st = 0; st < 255; st++) {
		if (karte_t::is_staff_type_defined((uint8)st)) {
			counts[sk_staff]++;
		}
	}

	uint32 total = 0;
	for (uint8 k = 0; k < MAX_KINDS; k++) {
		section_t& s = sections[k];
		s.present = counts[k] > 0;
		s.first_series = (uint8)total;
		s.series_count = counts[k];
		total += counts[k];
	}
	series.set_count(total);

	index_chart_table.set_count(YEARS_DISPLAYED * (uint32)counts[sk_index]);
	rate_chart_table.set_count(YEARS_DISPLAYED * (uint32)counts[sk_rate]);
	fuel_chart_table.set_count(YEARS_DISPLAYED * (uint32)counts[sk_fuel]);
	fuel_ghost_chart_table.set_count(YEARS_DISPLAYED * (uint32)counts[sk_fuel]);
	staff_chart_table.set_count(YEARS_DISPLAYED * (uint32)counts[sk_staff]);
	for (uint8 k = 0; k < MAX_KINDS; k++) {
		vector_tpl<sint64>& table = k == sk_index ? index_chart_table : k == sk_rate ? rate_chart_table : k == sk_fuel ? fuel_chart_table : staff_chart_table;
		for (uint32 i = 0; i < table.get_count(); i++) {
			table[i] = 0;
		}
	}
	for (uint32 i = 0; i < fuel_ghost_chart_table.get_count(); i++) {
		fuel_ghost_chart_table[i] = CHART_NO_VALUE;
	}

	uint32 k = 0;

	// Price indices: all price types except corporation tax and base rate, which
	// are absolute rates rather than inflation multipliers and appear in the rates section.
	{
		uint8 col = 0;
		for (uint8 pt = 0; pt < price_type::corporation_tax; pt++) {
			if (!karte_t::is_price_type_defined(pt)) {
				continue;
			}
			series_t& s = series[k++];
			s.kind = sk_index;
			s.id = pt;
			s.name = index_series_display_key(pt);
			s.color = series_color(col++);
		}
	}

	if (karte_t::is_price_type_defined(price_type::base_rate)) {
		for (uint8 r = rate_base; r <= rate_overdraft; r++) {
			series_t& s = series[k++];
			s.kind = sk_rate;
			s.id = r;
			s.name = rate_row_name[r];
			s.color = color_idx_to_rgb(rate_row_color[r]);
		}
	}
	if (karte_t::is_price_type_defined(price_type::corporation_tax)) {
		series_t& s = series[k++];
		s.kind = sk_rate;
		s.id = rate_tax;
		s.name = rate_row_name[rate_tax];
		s.color = color_idx_to_rgb(rate_row_color[rate_tax]);
	}
	if (karte_t::is_price_type_defined(price_type::required_yield)) {
		series_t& s = series[k++];
		s.kind = sk_rate;
		s.id = rate_required_yield;
		s.name = rate_row_name[rate_required_yield];
		s.color = color_idx_to_rgb(rate_row_color[rate_required_yield]);
	}

	{
		uint8 col = 0;
		for (uint8 et = 0; et < vehicle_desc_t::MAX_TRACTION_TYPE; et++) {
			if (!fuel_engine_defined(et)) {
				continue;
			}
			series_t& s = series[k++];
			s.kind = sk_fuel;
			s.id = et;
			s.name = vehicle_desc_t::get_engine_type_string(et);
			s.color = series_color(col++);
		}
	}

	{
		uint8 col = 0;
		for (uint16 st = 0; st < 255; st++) {
			if (!karte_t::is_staff_type_defined((uint8)st)) {
				continue;
			}
			// Staff types are pakset-defined numbers. The canonical translation scheme
			// composes the full key ("Staff type 0") and translates that, so language
			// files can name each type.
			series_t& s = series[k++];
			s.kind = sk_staff;
			s.id = (uint8)st;
			snprintf(s.name_buf, sizeof(s.name_buf), "Staff type %i", (sint32)st);
			s.name = s.name_buf;
			karte_t::get_staff_type_description_key((uint8)st, s.desc_key, sizeof(s.desc_key));
			s.color = series_color(col++);
		}
	}

	// Point each series into its section's chart table column. The tables are never
	// resized after this point, so the pointers (also held by the chart curves) stay valid.
	for (uint32 i = 0; i < series.get_count(); i++) {
		series_t& s = series[i];
		section_t& sec = sections[s.kind];
		const uint8 col = (uint8)(i - sec.first_series);
		vector_tpl<sint64>& table = s.kind == sk_index ? index_chart_table : s.kind == sk_rate ? rate_chart_table : s.kind == sk_fuel ? fuel_chart_table : staff_chart_table;
		s.chart_stride = sec.series_count;
		s.chart_values = sec.series_count > 0 ? &table[col] : NULL;
		s.ghost_chart_values = (s.kind == sk_fuel && sec.series_count > 0) ? &fuel_ghost_chart_table[col] : NULL;
		s.chart = NULL;
		s.curve_id = 0;
		s.ghost_curve_id = 0;
		s.chart_toggle = NULL;
		s.table_toggle = NULL;
		s.header = NULL;
		s.available = true;
		for (uint8 j = 0; j < YEARS_DISPLAYED; j++) {
			s.cells[j] = NULL;
		}
	}

	// Earliest year defined by any series in each section, used as the start of
	// that section's All time span.
	for (uint8 k = 0; k < MAX_KINDS; k++) {
		section_t& sec = sections[k];
		sec.first_year = 0;
		for (uint8 c = 0; c < sec.series_count; c++) {
			const sint32 first = series_first_year(series[sec.first_series + c]);
			if (first > 0 && (sec.first_year == 0 || first < sec.first_year)) {
				sec.first_year = first;
			}
		}
	}
}


void prices_frame_t::build_simple_view()
{
	// Timeline disabled: the value table replaces both tabs. The sections are the
	// ones build_series() and update_values() use, each valued with monthyear set
	// to 0.
	simple_view = true;
	build_fuel_waytype_controls();

	new_component<gui_label_t>("The timeline is disabled, so only current values are shown.");
	new_component<gui_label_t>("Interest and tax rates need the timeline, so they are not shown.");

	if (fuel_waytypes.get_count() > 0)
	{
		gui_aligned_container_t* const duty_row = add_table(2, 1);
		duty_row->set_spacing(scr_size(D_H_SPACE, 0));
		gui_label_t* const duty_label = duty_row->new_component<gui_label_t>("Show fuel duty for", SYSCOL_TEXT, gui_label_t::left);
		duty_label->set_tooltip(translator::translate("Show fuel prices with and without fuel duty. Select a waytype to add its duty; select it again to remove it."));
		gui_aligned_container_t* const duty_buttons = duty_row->add_table(fuel_waytypes.get_count(), 1);
		duty_buttons->set_spacing(scr_size(D_H_SPACE, 0));
		build_fuel_waytype_buttons(duty_buttons, fuel_waytype_buttons_table);
		duty_row->end_table();
		end_table();
	}

	simple_cont.set_table_layout(3, 0);
	simple_cont.set_spacing(scr_size(0, 0));
	simple_cont.set_margin(scr_size(D_MARGIN_LEFT, 0), scr_size(D_MARGIN_RIGHT, D_MARGIN_BOTTOM));
	// create_win() floors a new window to the default size, so the table would
	// otherwise spread its spare height across the rows.
	simple_cont.set_shrink_to_min(true);

	simple_cont.new_component<gui_table_header_t>("Item", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::left, true, true);
	simple_cont.new_component<gui_table_header_t>("Current value", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right, true, true);
	simple_cont.new_component<gui_table_header_t>("Fuel duty", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right, true, true);

	// Price indices: the price types that are inflation multipliers, as in
	// build_series(). No inflation is applied without a timeline, so every index
	// reads 100%.
	{
		bool present = false;
		for (uint8 pt = 0; pt < price_type::corporation_tax; pt++) {
			present |= karte_t::is_price_type_defined(pt);
		}
		if (present) {
			add_simple_section("Price indices");
			for (uint8 pt = 0; pt < price_type::corporation_tax; pt++) {
				if (karte_t::is_price_type_defined(pt)) {
					add_simple_row(sk_index, pt, index_series_display_key(pt));
				}
			}
		}
	}

	// Fuel prices: one row per engine type that has a fuel price or any fuel duty,
	// the same set as build_series().
	{
		bool present = false;
		for (uint8 et = 0; et < vehicle_desc_t::MAX_TRACTION_TYPE; et++) {
			present |= fuel_engine_defined(et);
		}
		if (present) {
			add_simple_section("Fuel prices");
			for (uint8 et = 0; et < vehicle_desc_t::MAX_TRACTION_TYPE; et++) {
				if (fuel_engine_defined(et)) {
					add_simple_row(sk_fuel, et, vehicle_desc_t::get_engine_type_string(et));
				}
			}
		}
	}

	// Staff wages: monthly wage per defined staff type.
	{
		bool present = false;
		for (uint16 st = 0; st < 255; st++) {
			present |= karte_t::is_staff_type_defined((uint8)st);
		}
		if (present) {
			add_simple_section("Staff wages");
			for (uint16 st = 0; st < 255; st++) {
				if (karte_t::is_staff_type_defined((uint8)st)) {
					add_simple_row(sk_staff, (uint8)st, NULL);
				}
			}
		}
	}

	simple_scrolly.set_show_scroll_x(true);
	add_component(&simple_scrolly);
	update_simple_values();
}


void prices_frame_t::add_simple_section(const char* title)
{
	// The table has no column spanning, so a section header fills all three cells
	// with header bands and carries its title in the first.
	simple_cont.new_component<gui_table_header_t>(title, SYSCOL_TH_BACKGROUND_TOP, gui_label_t::left, true, true);
	simple_cont.new_component<gui_table_header_t>("", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::left, true, true);
	simple_cont.new_component<gui_table_header_t>("", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::left, true, true);
}


void prices_frame_t::add_simple_row(series_kind_t kind, uint8 id, const char* name)
{
	if (kind == sk_staff) {
		// Staff types are pakset-defined numbers. The canonical translation scheme
		// composes the full key ("Staff type 0") and translates that, as
		// build_series() does. The cell buffer copies the result, so the composed
		// key can be a local buffer.
		char name_buf[64];
		snprintf(name_buf, sizeof(name_buf), "Staff type %i", (sint32)id);
		gui_table_cell_buf_t* const cell = simple_cont.new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::left, true);
		cell->buf().append(translator::translate(name_buf));
		cell->update();
	}
	else {
		// gui_table_cell_t translates its text.
		simple_cont.new_component<gui_table_cell_t>(name, SYSCOL_TD_BACKGROUND, gui_label_t::left, true);
	}

	simple_row_t row;
	row.kind = kind;
	row.id = id;
	row.value = simple_cont.new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::right, true);
	row.value->set_min_width(proportional_string_width("88,888.88" MONEY_SYMBOL));
	if (kind == sk_fuel) {
		row.duty = simple_cont.new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::right, true);
		row.duty->set_min_width(proportional_string_width("8,888.88" MONEY_SYMBOL));
	}
	else {
		// Keep the third column present so the rows stay aligned.
		row.duty = NULL;
		simple_cont.new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND, gui_label_t::right, true);
	}
	simple_rows.append(row);
}


void prices_frame_t::update_simple_values()
{
	for (uint32 i = 0; i < simple_rows.get_count(); i++)
	{
		simple_row_t& row = simple_rows[i];
		switch (row.kind) {
			case sk_index:
				// Same accessor as update_values(), with monthyear set to 0. The
				// timeline-off fallback returns the base_price argument unchanged,
				// so the percentage is the reference value itself.
				row.value->buf().append((double)welt->get_inflation_adjusted_price(0, 100, (price_type)row.id), 0);
				row.value->buf().append("%");
				break;
			case sk_fuel:
			{
				const sint64 net = effective_fuel_cost(0, row.id);
				const sint64 duty = effective_fuel_duty(0, row.id, fuel_waytype);
				row.value->buf().append_money((net + duty) / 100.0);
				if (duty != 0) {
					row.duty->buf().append_money(duty / 100.0);
				}
				else {
					row.duty->buf().append("-");
				}
				break;
			}
			case sk_staff:
				row.value->buf().append_money(welt->get_staff_salary(0, row.id) / 100.0);
				break;
			default:
				break;
		}
		row.value->update();
		if (row.duty != NULL) {
			row.duty->update();
		}
	}
}


void prices_frame_t::build_table(section_t& s, uint8 kind)
{
	// Page: fixed controls above the scrolled data grid. Keeping the controls
	// outside the scroll pane lets the toggle rows wrap to the visible width and
	// keeps them in place when the grid is scrolled sideways.
	s.page.set_table_layout(1, 0);
	s.page.set_margin(scr_size(0, 0), scr_size(0, 0));
	s.page.set_spacing(scr_size(0, 0));

	s.head.set_table_layout(1, 0);

	s.head.add_component(&s.note_table);
	// Breathing room between the note and the controls (finance-window idiom).
	s.head.new_component<gui_margin_t>(0, LINESPACE / 2);

	if (kind == sk_fuel) {
		if (fuel_waytypes.get_count() > 0) {
			gui_aligned_container_t* const duty_buttons = s.head.add_table(fuel_waytypes.get_count(), 1);
			duty_buttons->set_spacing(scr_size(D_H_SPACE, 0));
			build_fuel_waytype_buttons(duty_buttons, fuel_waytype_buttons_table);
			s.head.end_table();
			s.head.new_component<gui_margin_t>(0, LINESPACE / 2);
		}
	}

	gui_aligned_container_t* const select_row = s.head.add_table(2, 1);
	select_row->set_spacing(scr_size(D_H_SPACE, 0));
	s.select_all = select_row->new_component<button_t>();
	s.select_all->init(button_t::roundbox, "Select all");
	s.select_all->add_listener(this);
	s.select_none = select_row->new_component<button_t>();
	s.select_none->init(button_t::roundbox, "Select none");
	s.select_none->add_listener(this);
	s.head.end_table();

	build_toggles(s, false);
	s.head.new_component<gui_margin_t>(0, LINESPACE / 2);

	// Scrolled data grid. The note and controls do not scroll with it. Both margins
	// match the head's; when the height forces a vertical scrollbar, fit_to_content
	// widens the window by the scrollbar width so the grid keeps the right margin.
	s.cont.set_table_layout(1, 0);
	s.cont.set_margin(scr_size(D_MARGIN_LEFT, 0), scr_size(D_MARGIN_RIGHT, D_MARGIN_BOTTOM));
	// More series columns than fit the window width are reached by horizontal scrolling.
	s.scrolly.set_show_scroll_x(true);

	const uint8 cols = 1 + s.series_count;
	gui_aligned_container_t* const grid = s.cont.add_table(cols, 0);
	grid->set_spacing(scr_size(0, 0));
	s.table_grid = grid;

	// Column headers: the year corner, then one column per series.
	grid->new_component<gui_table_header_t>("Year", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true);
	for (uint8 c = 0; c < s.series_count; c++) {
		series_t& ser = series[s.first_series + c];
		gui_table_header_t* const h = grid->new_component<gui_table_header_t>(ser.name, SYSCOL_TH_BACKGROUND_TOP, gui_label_t::centered, true, true);
		ser.header = h;
		if (ser.kind == sk_staff) {
			const char* const desc = karte_t::get_staff_type_description(ser.id);
			if (desc != NULL) {
				// gui_label_t::set_tooltip does not translate, so pass the translated text.
				h->set_tooltip(desc);
			}
		}
	}

	// One row per year, newest first; the year rows scroll vertically. Data rows
	// alternate two theme data shades so rows stay readable across wide grids.
	for (uint8 j = 0; j < YEARS_DISPLAYED; j++) {
		const PIXVAL band = (j & 1) ? SYSCOL_TD_BACKGROUND_SUM : SYSCOL_TD_BACKGROUND;
		s.year_cells[j] = grid->new_component<gui_table_header_buf_t>("", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::centered, true, true);
		s.year_cells[j]->set_min_width(proportional_string_width("8888"));
		for (uint8 c = 0; c < s.series_count; c++) {
			series_t& ser = series[s.first_series + c];
			ser.cells[j] = grid->new_component<gui_table_cell_buf_t>("", band, gui_label_t::right, true);
			ser.cells[j]->set_min_width(proportional_string_width(s.curve_type == gui_chart_t::PERCENT ? "88,888%" : "88,888.88" MONEY_SYMBOL));
		}
	}
	s.cont.end_table();

	s.page.add_component(&s.head);
	// gui_aligned_container_t::add_component clears the margins of an aligned
	// container it takes, so the head's margins are set after it joins the page.
	// They keep the note and the toggle buttons clear of the window frame, level
	// with the scrolled grid's own margins.
	s.head.set_margin(scr_size(D_MARGIN_LEFT, D_V_SPACE), scr_size(D_MARGIN_RIGHT, 0));
	s.page.add_component(&s.scrolly);
}


void prices_frame_t::build_toggles(section_t& s, bool chart)
{
	gui_aligned_container_t* row = NULL;
	if (chart) {
		// Graph toggles stretch to the chart width and do not need to wrap.
		const uint8 per_row = 5;
		const uint8 button_rows = (s.series_count + per_row - 1) / per_row;
		row = s.cont_chart.add_table(per_row, button_rows);
	}
	else {
		// Table toggles wrap to the visible window width above the scrolled grid.
		row = s.head.add_table(1, 0);
		s.toggle_row = row;
	}

	for (uint8 c = 0; c < s.series_count; c++) {
		series_t& ser = series[s.first_series + c];
		button_t* b = row->new_component<button_t>();
		b->init(button_t::box_state_automatic | button_t::flexible, ser.name);
		b->background_color = ser.color;
		b->pressed = true;
		b->add_listener(this);
		if (ser.kind == sk_staff && karte_t::get_staff_type_description(ser.id) != NULL) {
			// button_t::set_tooltip translates, so pass the raw key (stored in the
			// series, which lives as long as the window) rather than translated text.
			b->set_tooltip(ser.desc_key);
		}
		if (chart) {
			ser.chart_toggle = b;
		}
		else {
			ser.table_toggle = b;
		}
	}

	if (chart) {
		s.cont_chart.end_table();
	}
	else {
		s.head.end_table();
	}
}


void prices_frame_t::build_chart(section_t& s, uint8 kind)
{
	s.cont_chart.set_table_layout(1, 0);
	s.cont_chart.set_margin(scr_size(D_MARGIN_LEFT, D_V_SPACE), scr_size(D_MARGIN_RIGHT + D_SCROLLBAR_WIDTH, D_MARGIN_BOTTOM + D_SCROLLBAR_HEIGHT));
	s.cont_chart.set_spacing(scr_size(D_H_SPACE, D_V_SPACE));

	// No heading here: the active sub-tab already names the section.
	s.cont_chart.add_component(&s.note_chart);

	if (kind == sk_fuel) {
		if (fuel_waytypes.get_count() > 0) {
			gui_aligned_container_t* const duty_row = s.cont_chart.add_table(2, 1);
			duty_row->set_spacing(scr_size(D_H_SPACE, 0));
			gui_label_t* const duty_label = duty_row->new_component<gui_label_t>("Show fuel duty for", SYSCOL_TEXT, gui_label_t::left);
			duty_label->set_tooltip(translator::translate("Show fuel prices with and without fuel duty. Select a waytype to add its duty; select it again to remove it."));
			gui_aligned_container_t* const duty_buttons = duty_row->add_table(fuel_waytypes.get_count(), 1);
			duty_buttons->set_spacing(scr_size(D_H_SPACE, 0));
			build_fuel_waytype_buttons(duty_buttons, fuel_waytype_buttons_chart);
			duty_row->end_table();
			s.cont_chart.end_table();
		}
	}

	build_toggles(s, true);

	// Room for the y-axis maximum label, which the chart draws above its own top edge.
	s.cont_chart.new_component<gui_margin_t>(LINESPACE / 2);

	s.chart.set_background(SYSCOL_CHART_BACKGROUND);
	// Graphs favour a long horizontal view: a wide chart keeps 26 years readable.
	s.chart.set_min_size(scr_size(36 * LINESPACE, 15 * LINESPACE));
	s.chart.set_dimension(YEARS_DISPLAYED, 10000);
	s.chart.set_seed(welt->get_last_year());

	for (uint8 c = 0; c < s.series_count; c++) {
		series_t& ser = series[s.first_series + c];
		ser.chart = &s.chart;
		ser.curve_id = s.chart.add_curve(ser.color, ser.chart_values, ser.chart_stride, 0, YEARS_DISPLAYED, s.curve_type, true, false, s.precision);
		if (ser.kind == sk_fuel && ser.ghost_chart_values != NULL) {
			const PIXVAL ghost_color = display_blend_colors(ser.color, color_idx_to_rgb(COL_WHITE), 60);
			ser.ghost_curve_id = s.chart.add_curve(ghost_color, ser.ghost_chart_values, ser.chart_stride, 0, YEARS_DISPLAYED, s.curve_type, true, false, s.precision, NULL, gui_chart_t::none);
			s.chart.set_band(ser.curve_id, ser.ghost_curve_id);
		}
	}

	s.cont_chart.add_component(&s.chart);
}


void prices_frame_t::update_values()
{
	// Year rows: row 0 is the current (possibly partway through) year at the current
	// month; older rows are complete years, valued at their December.
	const sint32 current_year = welt->get_timeline_year_month() / 12;
	const sint32 current_monthyear = welt->get_timeline_year_month();
	// The inflation baseline is the first month of the game, as chosen at map creation,
	// so that the 100% reference point never shifts while the window is open.
	const sint32 start_monthyear = (sint32)welt->get_settings().get_starting_year() * 12 + (sint32)welt->get_settings().get_starting_month();
	const sint32 start_year = welt->get_settings().get_starting_year();
	const sint16 overdraft_margin = welt->get_settings().get_overdraft_percent_above_base_rate();

	for (uint8 k = 0; k < MAX_KINDS; k++) {
		section_t& s = sections[k];
		if (!s.present) {
			continue;
		}

		const sint32 step = year_step(s);
		s.chart.set_seed(current_year);
		s.chart.set_x_axis_span(step);

		for (uint8 j = 0; j < YEARS_DISPLAYED; j++) {
			s.year_cells[j]->buf().printf("%i", (sint32)display_row_year(s, j));
			s.year_cells[j]->update();
		}

		switch ((series_kind_t)k) {
			case sk_index:
				s.note_table.buf().printf(translator::translate("Percentages of the %i value."), start_year);
				s.note_chart.buf().printf(translator::translate("Percentages of the %i value."), start_year);
				break;
			case sk_rate:
				s.note_table.buf().append(translator::translate("Annual rates."));
				s.note_chart.buf().append(translator::translate("Annual rates."));
				break;
			case sk_fuel:
				if (fuel_waytypes.get_count() > 0) {
					if (fuel_duty_enabled) {
						s.note_table.buf().append(translator::translate("Fuel cost per unit, including duty."));
						s.note_chart.buf().append(translator::translate("Fuel cost per unit, including duty."));
					}
					else {
						s.note_table.buf().append(translator::translate("Fuel cost per unit, excluding duty."));
						s.note_chart.buf().append(translator::translate("Fuel cost per unit, excluding duty."));
					}
				}
				else {
					s.note_table.buf().append(translator::translate("Fuel cost per unit, excluding duty. No fuel duty history is available for this game."));
					s.note_chart.buf().append(translator::translate("Fuel cost per unit, excluding duty. No fuel duty history is available for this game."));
				}
				break;
			case sk_staff:
				s.note_table.buf().append(translator::translate("Monthly wage per staff member."));
				s.note_chart.buf().append(translator::translate("Monthly wage per staff member."));
				break;
			default:
				break;
		}
		s.note_table.update();
		s.note_chart.update();
	}

	for (uint32 i = 0; i < series.get_count(); i++) {
		series_t& s = series[i];

		// Index rows are rebased to the first month of the game.
		sint64 start_index = 0;
		if (s.kind == sk_index) {
			start_index = welt->get_inflation_adjusted_price(start_monthyear, 100, (price_type)s.id);
		}

		for (uint8 j = 0; j < YEARS_DISPLAYED; j++) {
			// Historical rows are valued at their December; the row representing the
			// game's first year is valued exactly at the start month so it reads 100%
			// rather than drifting with the interpolation across that first year.
			const sint32 row_year = display_row_year(sections[s.kind], j);
			const sint32 monthyear = (j == 0) ? current_monthyear : (row_year == start_year ? start_monthyear : row_year * 12 + 11);
			sint64 value = 0;

			switch (s.kind) {
				case sk_index:
				{
					const sint64 index = welt->get_inflation_adjusted_price(monthyear, 100, (price_type)s.id);
					value = (start_index > 0) ? (index * 100) / start_index : 0;
					s.cells[j]->buf().append((double)value, 0);
					s.cells[j]->buf().append("%");
					break;
				}
				case sk_rate:
					if (s.id == rate_tax) {
						value = welt->get_inflation_adjusted_price(monthyear, 100, price_type::corporation_tax);
					}
					else if (s.id == rate_required_yield) {
						value = welt->get_inflation_adjusted_price(monthyear, 100, price_type::required_yield);
					}
					else {
						value = welt->get_inflation_adjusted_price(monthyear, 100, price_type::base_rate);
						if (s.id == rate_overdraft) {
							value += overdraft_margin;
						}
					}
					s.cells[j]->buf().append((double)value, 0);
					s.cells[j]->buf().append("%");
					break;
				case sk_fuel:
				{
					const sint64 net = effective_fuel_cost(monthyear, s.id);
					const sint64 duty = effective_fuel_duty(monthyear, s.id, fuel_waytype);
					value = net + duty;
					s.cells[j]->buf().append_money(value / 100.0);
					if (s.ghost_chart_values != NULL) {
						s.ghost_chart_values[(uint32)j * s.chart_stride] = duty != 0 ? net : CHART_NO_VALUE;
					}
					break;
				}
				case sk_staff:
					value = welt->get_staff_salary(monthyear, s.id);
					s.cells[j]->buf().append_money(value / 100.0);
					break;
				default:
					break;
			}

			s.cells[j]->update();
			if (s.chart_values != NULL) {
				s.chart_values[(uint32)j * s.chart_stride] = value;
			}
		}
	}
}


void prices_frame_t::update_fuel_series_visibility()
{
	section_t& sec = sections[sk_fuel];
	if (!sec.present) {
		return;
	}

	bool layout_changed = false;
	for (uint8 c = 0; c < sec.series_count; c++) {
		series_t& s = series[sec.first_series + c];
		const bool available = fuel_series_in_use(s.id, fuel_waytype);
		const bool was_available = s.available;
		s.available = available;

		if (available) {
			if (s.table_toggle != NULL) {
				s.table_toggle->set_visible(true);
				if (!was_available) {
					s.table_toggle->pressed = true;
				}
				set_table_column_visible(s, s.table_toggle->pressed);
			}
			if (s.chart_toggle != NULL) {
				s.chart_toggle->set_visible(true);
				if (!was_available) {
					s.chart_toggle->pressed = true;
				}
				if (s.chart != NULL) {
					if (s.chart_toggle->pressed) {
						s.chart->show_curve(s.curve_id);
						if (s.ghost_chart_values != NULL) {
							s.chart->show_curve(s.ghost_curve_id);
						}
					}
					else {
						s.chart->hide_curve(s.curve_id);
						if (s.ghost_chart_values != NULL) {
							s.chart->hide_curve(s.ghost_curve_id);
						}
					}
				}
			}
		}
		else {
			if (s.table_toggle != NULL) {
				s.table_toggle->set_visible(false);
				set_table_column_visible(s, false);
			}
			if (s.chart_toggle != NULL) {
				s.chart_toggle->set_visible(false);
				s.chart_toggle->pressed = false;
				if (s.chart != NULL) {
					s.chart->hide_curve(s.curve_id);
					if (s.ghost_chart_values != NULL) {
						s.chart->hide_curve(s.ghost_curve_id);
					}
				}
			}
		}

		if (was_available != available) {
			layout_changed = true;
		}
	}

	if (layout_changed) {
		update_table_columns(sec);
		update_toggle_columns(sec, max((scr_coord_val)1, get_client_windowsize().w - D_MARGIN_LEFT - D_MARGIN_RIGHT));
	}
}


void prices_frame_t::toggle_fuel_waytype(uint8 waytype)
{
	if (fuel_duty_enabled && fuel_waytype == waytype) {
		// Pressing the selected button again removes the duty from both views.
		fuel_duty_enabled = false;
	}
	else {
		fuel_waytype = waytype;
		fuel_duty_enabled = true;
	}
	for (uint32 i = 0; i < fuel_waytypes.get_count(); i++) {
		const bool selected = fuel_duty_enabled && (fuel_waytypes[i] == fuel_waytype);
		if (i < fuel_waytype_buttons_table.get_count()) {
			fuel_waytype_buttons_table[i]->pressed = selected;
		}
		if (i < fuel_waytype_buttons_chart.get_count()) {
			fuel_waytype_buttons_chart[i]->pressed = selected;
		}
	}
	if (simple_view) {
		// The simplified view has no history to rebuild, only the current values.
		update_simple_values();
		// The duty text can change width, so lay the table out again. The first
		// pass resizes the content and the second updates the scrollbars from the
		// new content size, as update_table_columns() does.
		simple_scrolly.set_size(simple_scrolly.get_size());
		simple_scrolly.set_size(simple_scrolly.get_size());
		return;
	}
	update_values();
	update_fuel_series_visibility();
	fit_to_content();
}


void prices_frame_t::set_table_column_visible(series_t& s, bool visible)
{
	s.table_toggle->pressed = visible;
	if (s.header != NULL) {
		s.header->set_visible(visible);
	}
	for (uint8 j = 0; j < YEARS_DISPLAYED; j++) {
		if (s.cells[j] != NULL) {
			s.cells[j]->set_visible(visible);
		}
	}
}


void prices_frame_t::update_table_columns(section_t& s)
{
	// The grid keeps one column per series. Hidden cells reserve no space, so the
	// column count must follow the visible series for the rows to break in the
	// right places.
	uint8 visible_columns = 0;
	for (uint8 c = 0; c < s.series_count; c++) {
		if (series[s.first_series + c].table_toggle->pressed) {
			visible_columns++;
		}
	}
	s.table_grid->set_table_layout(1 + visible_columns, 0);
	// Re-lay out the scroll pane: the first pass resizes the content, the second
	// updates the scrollbar visibility from the new content size.
	s.scrolly.set_size(s.scrolly.get_size());
	s.scrolly.set_size(s.scrolly.get_size());
	// Hiding columns lowers the content minimum, so let the window shrink below
	// its previous minimum afterwards.
	reset_min_windowsize();
}


void prices_frame_t::update_toggle_columns(section_t& s, scr_coord_val width)
{
	if (s.toggle_row == NULL || s.series_count == 0) {
		return;
	}
	scr_coord_val max_button_width = 0;
	uint8 visible_series = 0;
	for (uint8 c = 0; c < s.series_count; c++) {
		button_t* const toggle = series[s.first_series + c].table_toggle;
		if (toggle != NULL && toggle->is_visible()) {
			visible_series++;
			max_button_width = max(max_button_width, toggle->get_min_size().w);
		}
	}
	if (max_button_width <= 0 || visible_series == 0) {
		return;
	}
	const scr_coord_val spacing = D_H_SPACE;
	uint16 per_row = (uint16)max((scr_coord_val)1, (width + spacing) / (max_button_width + spacing));
	if (per_row > visible_series) {
		per_row = visible_series;
	}
	s.toggle_row->set_table_layout(per_row, 0);
}


void prices_frame_t::draw(scr_coord pos, scr_size size)
{
	if (!fitted && !simple_view) {
		// First draw: the window now has its real size and layout.
		fit_to_content();
	}

	if (series.get_count() > 0 && welt->get_last_month() != last_month) {
		last_month = welt->get_last_month();
		update_values();
		update_fuel_series_visibility();
	}

	gui_frame_t::draw(pos, size);
}


void prices_frame_t::fit_to_content()
{
	// Tables are tall (26 year rows) and vary in width by series count; graphs are
	// shorter and deliberately wide. Snap the window to the newly active sub-tab so
	// narrow sections open narrow, wide ones (e.g. staff wages) widen, and graphs
	// keep their long horizontal shape. Manual resizing stays user-controlled until
	// the next switch.
	const bool graphs = tabs.get_active_tab_index() == 1;
	gui_component_t* const active = graphs ? sub_tabs_charts.get_aktives_tab() : sub_tabs_table.get_aktives_tab();
	section_t* sec = NULL;
	for (uint8 k = 0; k < MAX_KINDS; k++) {
		if (!sections[k].present) {
			continue;
		}
		if ((graphs ? (gui_component_t*)&sections[k].scrolly_chart : (gui_component_t*)&sections[k].page) == active) {
			sec = &sections[k];
			break;
		}
	}
	if (sec == NULL) {
		return;
	}
	if (!fitted) {
		// First fit runs from draw(), after create_win() has sized and laid out the
		// window. Measure the decoration from the tables page: it is the initially
		// laid-out one, whereas the graphs viewport may never have been shown if the
		// user/automation switched tabs before the first draw. The decoration is
		// identical for both views. A degenerate page means the layout is not ready
		// yet, so try again next draw.
		const section_t* ref = NULL;
		for (uint8 k = 0; k < MAX_KINDS; k++) {
			if (sections[k].present) {
				ref = &sections[k];
				break;
			}
		}
		if (ref == NULL) {
			return;
		}
		const gui_aligned_container_t& page = ref->page;
		if (page.get_size().w <= D_DEFAULT_WIDTH / 4 || page.get_size().h <= D_DEFAULT_HEIGHT / 4) {
			return;
		}
		// The tab page spans the full client width: the tab panels are marginless,
		// so they fill the frame even when their page is narrower than the window
		// at this point in the layout. Only the height above the page is decoration;
		// measuring the width as (window - page) would count an unstretched page's
		// empty strip as decoration and add it back to every fitted width.
		chrome_size = scr_size(0, get_windowsize().h - page.get_size().h);
		fitted = true;
	}
	scr_size data(0, 0);
	scr_size want;
	if (graphs) {
		want = sec->cont_chart.get_min_size();
	}
	else {
		// The table page holds fixed controls above the scrolled grid. Size the page
		// to the grid's full height so the year rows fit without a vertical scrollbar.
		data = sec->cont.get_min_size();
		update_toggle_columns(*sec, max((scr_coord_val)1, data.w - D_MARGIN_LEFT - D_MARGIN_RIGHT));
		const scr_size head = sec->head.get_min_size();
		want = scr_size(max(head.w, data.w), head.h + data.h);
	}
	// Never narrower than the sub-tab row, or the "Price indices … Staff wages"
	// tabs would be cut off and force left/right arrow scrolling.
	const gui_tab_panel_t& sub = graphs ? sub_tabs_charts : sub_tabs_table;
	const scr_coord_val subtab_bar_w = sub.get_required_size().w + D_H_SPACE;
	scr_coord_val w = clamp(max(want.w, subtab_bar_w) + chrome_size.w, (scr_coord_val)(8 * D_TITLEBAR_HEIGHT), (scr_coord_val)display_get_width());
	if (!graphs) {
		// The toggle row wraps at the width the window actually gets, which may be
		// narrower than the table. Recompute its row count at that width so the
		// window is tall enough for the controls as well as the year rows.
		const scr_coord_val head_width = max((scr_coord_val)1, w - chrome_size.w - D_MARGIN_LEFT - D_MARGIN_RIGHT);
		update_toggle_columns(*sec, head_width);
		const scr_size head = sec->head.get_min_size();
		want.h = head.h + data.h;
		if (head.w + chrome_size.w > w) {
			w = clamp(head.w + chrome_size.w, (scr_coord_val)(8 * D_TITLEBAR_HEIGHT), (scr_coord_val)display_get_width());
			update_toggle_columns(*sec, max((scr_coord_val)1, w - chrome_size.w - D_MARGIN_LEFT - D_MARGIN_RIGHT));
			want.h = sec->head.get_min_size().h + data.h;
		}
	}
	scr_coord_val h = clamp(want.h + chrome_size.h, (scr_coord_val)(4 * D_TITLEBAR_HEIGHT), (scr_coord_val)display_get_height());
	// Lower the minimum past the new size where needed so it sticks; never raise it.
	scr_size mn = get_min_windowsize();
	mn.w = min(mn.w, w);
	mn.h = min(mn.h, h);
	set_min_windowsize(mn);
	set_windowsize(scr_size(w, h));

	if (!graphs) {
		// The toggle row can wrap at a width narrower than the table, and a
		// horizontal scrollbar takes height from the grid. If the laid-out page
		// still needs a vertical scrollbar, grow the window until the year rows fit.
		for (uint8 pass = 0; pass < 2 && sec->scrolly.is_scroll_y_visible(); pass++) {
			const scr_coord_val needed_h = clamp(get_windowsize().h + D_SCROLLBAR_HEIGHT + LINESPACE, (scr_coord_val)(4 * D_TITLEBAR_HEIGHT), (scr_coord_val)display_get_height());
			if (needed_h <= get_windowsize().h) {
				break;
			}
			set_windowsize(scr_size(get_windowsize().w, needed_h));
		}
		// A vertical scrollbar takes the scrollbar width from the grid. When the
		// height is clamped by the display, widen the window by that width so the
		// grid keeps its full width and its right margin.
		if (sec->scrolly.is_scroll_y_visible()) {
			const scr_coord_val needed_w = clamp(get_windowsize().w + D_SCROLLBAR_WIDTH, (scr_coord_val)(8 * D_TITLEBAR_HEIGHT), (scr_coord_val)display_get_width());
			if (needed_w > get_windowsize().w) {
				set_windowsize(scr_size(needed_w, get_windowsize().h));
			}
		}
	}
}


bool prices_frame_t::action_triggered(gui_action_creator_t* comp, value_t)
{
	if (comp == &bt_recent || comp == &bt_all_time) {
		const bool all_time = comp == &bt_all_time;
		bt_recent.pressed = !all_time;
		bt_all_time.pressed = all_time;
		update_values();
		update_fuel_series_visibility();
		return true;
	}
	for (uint32 i = 0; i < fuel_waytypes.get_count(); i++) {
		const bool table_button = i < fuel_waytype_buttons_table.get_count() && comp == fuel_waytype_buttons_table[i];
		const bool chart_button = i < fuel_waytype_buttons_chart.get_count() && comp == fuel_waytype_buttons_chart[i];
		if (table_button || chart_button) {
			toggle_fuel_waytype(fuel_waytypes[i]);
			return true;
		}
	}
	if (comp == &sub_tabs_table || comp == &sub_tabs_charts) {
		// Keep the same series group selected on both pages, so switching
		// between Tables and Graphs does not change the displayed group.
		const int active = comp == &sub_tabs_table
			? sub_tabs_table.get_active_tab_index()
			: sub_tabs_charts.get_active_tab_index();
		sub_tabs_table.set_active_tab_index(active);
		sub_tabs_charts.set_active_tab_index(active);
		fit_to_content();
		return true;
	}
	if (comp == &tabs) {
		fit_to_content();
		return true;
	}
	for (uint8 k = 0; k < MAX_KINDS; k++) {
		section_t& sec = sections[k];
		if (comp == sec.select_all || comp == sec.select_none) {
			const bool visible = comp == sec.select_all;
			for (uint8 c = 0; c < sec.series_count; c++) {
				series_t& s = series[sec.first_series + c];
				if (s.available) {
					set_table_column_visible(s, visible);
				}
			}
			update_table_columns(sec);
			return true;
		}
	}
	for (uint32 i = 0; i < series.get_count(); i++) {
		series_t& s = series[i];
		if (s.chart_toggle != NULL && comp == s.chart_toggle) {
			if (s.chart_toggle->pressed) {
				s.chart->show_curve(s.curve_id);
				if (s.ghost_chart_values != NULL) {
					s.chart->show_curve(s.ghost_curve_id);
				}
			}
			else {
				s.chart->hide_curve(s.curve_id);
				if (s.ghost_chart_values != NULL) {
					s.chart->hide_curve(s.ghost_curve_id);
				}
			}
			return true;
		}
		if (s.table_toggle != NULL && comp == s.table_toggle) {
			set_table_column_visible(s, s.table_toggle->pressed);
			update_table_columns(sections[s.kind]);
			return true;
		}
	}
	return false;
}
