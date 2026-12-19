/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "../simworld.h"
#include "../display/simimg.h"
#include "../display/viewport.h"
#include "../simware.h"
#include "../simfab.h"
#include "../simhalt.h"
#include "../simconvoi.h"
#include "../path_explorer.h"

#include "../descriptor/goods_desc.h"
#include "../descriptor/vehicle_desc.h"
#include "../bauer/goods_manager.h"
#include "../vehicle/vehicle.h"

#include "../dataobj/environment.h"
#include "../dataobj/translator.h"
#include "../dataobj/loadsave.h"
#include "../dataobj/koord.h"

#include "../utils/simstring.h"

#include "halt_detail.h"
#include "map_frame.h"
#include "linelist_stats_t.h"
#include "components/gui_label.h"
#include "components/gui_halthandled_lines.h"
#include "components/gui_convoi_button.h"
#include "components/gui_waytype_image_box.h"
#include "components/gui_convoy_payloadinfo.h"
#include "components/gui_image.h"
#include "components/gui_schedule_item.h"
#include "components/gui_table.h"


#define GOODS_WAITING_CELL_WIDTH 64
#define GOODS_WAITING_BAR_BASE_WIDTH 128
#define GOODS_LEAVING_BAR_HEIGHT 2
#define BARCOL_TRANSFER_IN color_idx_to_rgb(10)
#define MAX_CATEGORY_COLS 16

// Sets a tooltip when the mouse is over a custom-drawn text region. The route
// tab draws its values directly rather than with GUI components, so the text
// rectangles have to be tested explicitly.
static void set_text_tooltip(const scr_coord_val x, const scr_coord_val y, const scr_coord_val w, const char *text)
{
	if (text == NULL || w <= 0)
	{
		return;
	}
	const scr_coord mouse = get_mouse_pos();
	if (mouse.x >= x && mouse.x < x + w && mouse.y >= y && mouse.y < y + LINESPACE)
	{
		win_set_tooltip(mouse + TOOLTIP_MOUSE_OFFSET, text);
	}
}

// The full-route button follows the fixed distance column, so its horizontal
// position does not depend on the text of the row.
static scr_coord_val get_route_button_x()
{
	return D_POS_BUTTON_WIDTH + D_H_SPACE + proportional_string_width("000.00km") + D_H_SPACE;
}

sint16 halt_detail_t::tabstate = -1;


// A window that follows the stored next-stop chain for one destination and
// lists each leg with its actual time, comfort-adjusted time, vehicle comfort
// and stop comfort in a table. Route data is copied when the window opens, so
// the view does not change underneath a running path-explorer refresh.
class gui_halt_route_detail_t : public gui_frame_t
{
private:
	struct leg_t
	{
		leg_t() :
			journey_time(0),
			waiting_time(0),
			transfer_time(0),
			comfort_cost(0),
			maximum_comfortable_journey(0),
			maximum_tolerable_journey(0),
			maximum_comfortable_wait(0),
			maximum_tolerable_wait(0)
		{}

		halthandle_t from;
		halthandle_t to;
		uint32 journey_time;
		uint32 waiting_time;
		uint32 transfer_time;
		uint32 comfort_cost;
		uint16 maximum_comfortable_journey;
		uint16 maximum_tolerable_journey;
		uint16 maximum_comfortable_wait;
		uint16 maximum_tolerable_wait;
		linehandle_t line;
		convoihandle_t convoy;
	};

	vector_tpl<leg_t> legs;
	uint32 total_actual_time;
	uint32 total_waiting_time;
	uint32 total_journey_time;
	uint32 total_transfer_time;
	uint32 total_comfort_cost;
	uint32 stored_route_time;
	bool stored_route_available;
	bool route_complete;
	bool is_passenger;
	bool comfort_routing;

	gui_aligned_container_t cont;
	gui_scrollpane_t scrolly;

	void build_route(halthandle_t origin, halthandle_t destination, uint8 catg_index, uint8 g_class);
	void append_leg(halthandle_t from, halthandle_t to, const haltestelle_t::connexion *cnx, bool is_passenger, uint8 g_class);
	void build_gui(halthandle_t origin, halthandle_t destination, uint8 catg_index, uint8 g_class);

	// Formats a time in tenths of minutes, or "--:--" when there is no data.
	static void format_time(char *out, size_t out_size, uint32 tenths)
	{
		if (tenths > 0)
		{
			welt->sprintf_time_tenths(out, out_size, tenths);
		}
		else
		{
			tstrncpy(out, "--:--", out_size);
		}
	}

	// A right-aligned fixed-width time cell in the open legs table.
	static gui_label_buf_t *add_time_cell(gui_aligned_container_t *tbl, uint32 tenths, PIXVAL color = SYSCOL_TEXT, scr_coord_val width = D_TIME_6_DIGITS_WIDTH)
	{
		char time_as_clock[32];
		format_time(time_as_clock, sizeof(time_as_clock), tenths);
		gui_label_buf_t *lb = tbl->new_component<gui_label_buf_t>(tenths > 0 ? color : SYSCOL_TEXT_INACTIVE, gui_label_t::right);
		lb->buf().append(time_as_clock);
		lb->set_padding(scr_size(3, 2));
		lb->set_fixed_width(width);
		lb->update();
		return lb;
	}

	// A right-aligned fixed-width time cell with the totals row background.
	static gui_table_cell_buf_t *add_total_time_cell(gui_aligned_container_t *tbl, uint32 tenths, PIXVAL color = SYSCOL_TEXT, scr_coord_val width = D_TIME_6_DIGITS_WIDTH)
	{
		char time_as_clock[32];
		format_time(time_as_clock, sizeof(time_as_clock), tenths);
		gui_table_cell_buf_t *td = tbl->new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND_SUM, gui_label_t::right);
		td->set_flexible(false, false);
		td->set_fixed_width(width);
		td->buf().append(time_as_clock);
		td->set_color(tenths > 0 ? color : SYSCOL_TEXT_INACTIVE);
		td->update();
		return td;
	}

	// The colour of a leg's route bar: the line colour, the owning player's
	// colour for lineless convoys, grey for walking legs.
	static PIXVAL get_service_color(const leg_t &leg)
	{
		player_t *owner = leg.line.is_bound() ? leg.line->get_owner() : leg.convoy.is_bound() ? leg.convoy->get_owner() : NULL;
		if (owner == NULL)
		{
			return color_idx_to_rgb(MN_GREY3);
		}
		PIXVAL base_color;
		switch (leg.line.is_bound() ? leg.line->get_line_color_index() : 255)
		{
			case 254:
				base_color = color_idx_to_rgb(owner->get_player_color1() + 4);
				break;
			case 255:
				base_color = color_idx_to_rgb(owner->get_player_color1() + 2);
				break;
			default:
				base_color = line_color_idx_to_rgb(leg.line->get_line_color_index());
				break;
		}
		if (!is_dark_color(base_color))
		{
			base_color = display_blend_colors(base_color, color_idx_to_rgb(COL_BLACK), 15);
		}
		return base_color;
	}

public:
	gui_halt_route_detail_t(halthandle_t origin, halthandle_t destination, uint8 catg_index, uint8 g_class);
};


gui_halt_route_detail_t::gui_halt_route_detail_t(halthandle_t origin, halthandle_t destination, uint8 catg_index, uint8 g_class) :
	gui_frame_t(translator::translate("Route details")),
	scrolly(&cont, true, true)
{
	build_route(origin, destination, catg_index, g_class);
	build_gui(origin, destination, catg_index, g_class);

	reset_min_windowsize();
	scr_size open_size = get_min_windowsize();
	if (legs.get_count() > 0)
	{
		// Open large enough to show the whole table, bounded by the screen;
		// the scroll pane takes over when the route is longer.
		const scr_size content_min = cont.get_min_size();
		const scr_coord_val ideal_h = D_TITLEBAR_HEIGHT + scrolly.get_pos().y + content_min.h + D_MARGIN_BOTTOM;
		open_size.h = max(open_size.h, min(ideal_h, (display_get_height() * 3) / 4));
		scr_coord_val ideal_w = D_MARGINS_X + content_min.w;
		if (open_size.h < ideal_h)
		{
			// The vertical scrollbar takes from the content width.
			ideal_w += D_SCROLLBAR_WIDTH;
		}
		open_size.w = max(open_size.w, min(ideal_w, display_get_width() - D_MARGINS_X));
	}
	set_windowsize(open_size);
	set_resizemode(diagonal_resize);
}


void gui_halt_route_detail_t::append_leg(halthandle_t from, halthandle_t to, const haltestelle_t::connexion *cnx, bool is_passenger_, uint8 g_class)
{
	leg_t leg;
	leg.from = from;
	leg.to = to;
	leg.journey_time = cnx->journey_time;
	leg.waiting_time = cnx->waiting_time;
	leg.transfer_time = cnx->transfer_time;
	leg.comfort_cost = cnx->comfort_cost;
	leg.line = cnx->best_line;
	leg.convoy = cnx->best_convoy;
	if (is_passenger_)
	{
		leg.maximum_comfortable_journey = path_explorer_t::get_linkage_maximum_comfortable_journey(leg.line, leg.convoy, g_class);
		leg.maximum_tolerable_journey = path_explorer_t::get_linkage_maximum_tolerable_journey(leg.line, leg.convoy, g_class);
		from->get_wait_comfort(g_class, leg.maximum_comfortable_wait, leg.maximum_tolerable_wait);
	}
	legs.append(leg);
}


void gui_halt_route_detail_t::build_route(halthandle_t origin, halthandle_t destination, uint8 catg_index, uint8 g_class)
{
	legs.clear();
	total_actual_time = 0;
	total_waiting_time = 0;
	total_journey_time = 0;
	total_transfer_time = 0;
	total_comfort_cost = 0;
	stored_route_time = 0;
	stored_route_available = false;
	route_complete = false;

	is_passenger = catg_index == goods_manager_t::passengers->get_catg_index();
	comfort_routing = is_passenger && welt->get_settings().comfort_routing;

	halthandle_t first_next;
	stored_route_available = path_explorer_t::get_catg_path_between(catg_index, origin, destination, stored_route_time, first_next, g_class);

	halthandle_t current = origin;
	uint32 leg_count = 0;
	while (current != destination && leg_count < 256)
	{
		uint32 aggregate_time;
		halthandle_t next;
		if (!path_explorer_t::get_catg_path_between(catg_index, current, destination, aggregate_time, next, g_class)
			|| !next.is_bound() || next == current)
		{
			break;
		}
		haltestelle_t::connexion *cnx = current->get_connexions(catg_index, g_class)->get(next);
		if (cnx == NULL)
		{
			break;
		}

		append_leg(current, next, cnx, is_passenger, g_class);
		current = next;
		leg_count++;
	}

	// If the stored chain is unavailable, show the direct service as a single
	// leg rather than an empty window.
	if (legs.get_count() == 0)
	{
		haltestelle_t::connexion *cnx = origin->get_connexions(catg_index, g_class)->get(destination);
		if (cnx != NULL)
		{
			append_leg(origin, destination, cnx, is_passenger, g_class);
			route_complete = true;
			stored_route_available = false;
		}
	}
	else
	{
		route_complete = current == destination;
	}

	for (uint32 i = 0; i < legs.get_count(); i++)
	{
		const leg_t &leg = legs[i];
		total_waiting_time += leg.waiting_time;
		total_journey_time += leg.journey_time;
		total_transfer_time += leg.transfer_time;
		total_comfort_cost += leg.comfort_cost;
	}
	total_actual_time = total_waiting_time + total_journey_time + total_transfer_time;
}


void gui_halt_route_detail_t::build_gui(halthandle_t origin, halthandle_t destination, uint8 catg_index, uint8 g_class)
{
	set_table_layout(1, 0);
	set_margin(scr_size(D_MARGIN_LEFT, D_MARGIN_TOP), scr_size(D_MARGIN_RIGHT, D_MARGIN_BOTTOM));
	set_spacing(scr_size(0, D_V_SPACE));

	// Header: which route, for which category and class
	gui_label_buf_t *lb = new_component<gui_label_buf_t>(SYSCOL_TEXT);
	lb->buf().printf(translator::translate("Route from %s to %s"), origin->get_name(), destination->get_name());
	lb->update();

	add_table(2, 1)->set_spacing(scr_size(D_H_SPACE, 0));
	{
		const goods_desc_t *catg = goods_manager_t::get_info_catg_index(catg_index);
		if (catg->get_catg_symbol() != IMG_EMPTY)
		{
			new_component<gui_image_t>(catg->get_catg_symbol(), 0, ALIGN_CENTER_V, true);
		}
		else
		{
			new_component<gui_empty_t>();
		}
		lb = new_component<gui_label_buf_t>(SYSCOL_TEXT);
		if (is_passenger)
		{
			lb->buf().printf(translator::translate("Passengers, class: %s"), goods_manager_t::get_translated_fare_class_name(catg_index, g_class));
		}
		else
		{
			lb->buf().append(translator::translate(catg->get_catg_name()));
		}
		lb->update();
	}
	end_table();

	if (legs.get_count() == 0)
	{
		new_component<gui_label_t>("No route data available.", SYSCOL_TEXT_INACTIVE);
		return;
	}

	add_component(&scrolly);

	cont.set_table_layout(1, 0);
	cont.set_margin(scr_size(0, 0), scr_size(0, 0));
	cont.set_spacing(scr_size(0, 0));

	// Column widths shared by the header and data cells so the values line up
	// under their headings.
	const scr_coord_val time_col_width = D_TIME_6_DIGITS_WIDTH;
	const scr_coord_val adjusted_col_width = comfort_routing
		? max(time_col_width, proportional_string_width(translator::translate("Total (comfort adjusted)")))
		: 0;
	const scr_coord_val comfort_col_width = comfort_routing
		? max(time_col_width,
			max(proportional_string_width(translator::translate("Max. comfortable journey")),
				max(proportional_string_width(translator::translate("Max. tolerable journey")),
					max(proportional_string_width(translator::translate("Max. comfortable wait")),
						proportional_string_width(translator::translate("Max. tolerable wait"))))))
		: 0;

	// One row per stop and per leg, plus a header and a totals row.
	const uint8 cols = comfort_routing ? 12 : 7;
	gui_aligned_container_t *tbl = cont.add_table(cols, 0);
	tbl->set_table_frame(true, true);
	tbl->set_spacing(scr_size(0, 0));
	{
		// header row
		gui_table_header_t *th = cont.new_component<gui_table_header_t>("", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::left);
		th->set_flexible(false, false);
		th->set_fixed_width(D_ENTRY_NO_WIDTH);
		th = cont.new_component<gui_table_header_t>("", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::left);
		th->set_flexible(false, false);
		th->set_fixed_width(D_ENTRY_NO_WIDTH);
		th = cont.new_component<gui_table_header_t>("stations", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::left);
		th->set_flexible(true, false);
		th = cont.new_component<gui_table_header_t>("Waiting", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right);
		th->set_flexible(false, false);
		th->set_fixed_width(time_col_width);
		th->set_tooltip(translator::translate("Average time spent waiting for this route"));
		th = cont.new_component<gui_table_header_t>("Travel", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right);
		th->set_flexible(false, false);
		th->set_fixed_width(time_col_width);
		th->set_tooltip(translator::translate("Time spent in transit"));
		th = cont.new_component<gui_table_header_t>("Transfer", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right);
		th->set_flexible(false, false);
		th->set_fixed_width(time_col_width);
		th->set_tooltip(translator::translate("Transfer time at the boarding stop"));
		th = cont.new_component<gui_table_header_t>("Total", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right);
		th->set_flexible(false, false);
		th->set_fixed_width(time_col_width);
		th->set_tooltip(translator::translate("Total journey time: travel + waiting + transfer"));
		if (comfort_routing)
		{
			th = cont.new_component<gui_table_header_t>("Total (comfort adjusted)", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right);
			th->set_flexible(false, false);
			th->set_fixed_width(adjusted_col_width);
			th->set_tooltip(translator::translate("Comfort-adjusted time"));
			th = cont.new_component<gui_table_header_t>("Max. comfortable journey", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right);
			th->set_flexible(false, false);
			th->set_fixed_width(comfort_col_width);
			th->set_tooltip(translator::translate("Max. comfortable / tolerable journey time"));
			th = cont.new_component<gui_table_header_t>("Max. tolerable journey", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right);
			th->set_flexible(false, false);
			th->set_fixed_width(comfort_col_width);
			th->set_tooltip(translator::translate("Max. comfortable / tolerable journey time"));
			th = cont.new_component<gui_table_header_t>("Max. comfortable wait", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right);
			th->set_flexible(false, false);
			th->set_fixed_width(comfort_col_width);
			th->set_tooltip(translator::translate("Max. comfortable / tolerable waiting time"));
			th = cont.new_component<gui_table_header_t>("Max. tolerable wait", SYSCOL_TH_BACKGROUND_TOP, gui_label_t::right);
			th->set_flexible(false, false);
			th->set_fixed_width(comfort_col_width);
			th->set_tooltip(translator::translate("Max. comfortable / tolerable waiting time"));
		}

		for (uint32 i = 0; i < legs.get_count(); i++)
		{
			const leg_t &leg = legs[i];
			const bool walking = !leg.line.is_bound() && !leg.convoy.is_bound();

			// stop row: number box and name of the boarding stop
			// (the box takes a uint8 number; a route never approaches 254 legs)
			const bool is_interchange = (leg.from->registered_lines.get_count() + leg.from->registered_convoys.get_count()) > 1;
			cont.new_component<gui_schedule_entry_number_t>((uint8)min(i, (uint32)254), leg.from->get_owner()->get_player_color1(),
				is_interchange ? gui_schedule_entry_number_t::number_style::interchange : gui_schedule_entry_number_t::number_style::halt,
				scr_size(D_ENTRY_NO_WIDTH, max(D_POS_BUTTON_HEIGHT, D_ENTRY_NO_HEIGHT)), leg.from->get_basis_pos3d());
			cont.new_component<gui_empty_t>();
			lb = cont.new_component<gui_label_buf_t>(color_idx_to_rgb(leg.from->get_owner()->get_player_color1() + env_t::gui_player_color_dark), gui_label_t::left);
			lb->buf().append(leg.from->get_name());
			lb->set_padding(scr_size(D_BUTTON_PADDINGS_X, 0));
			lb->update();
			cont.new_component_span<gui_empty_t>(cols - 3);

			// leg row: route bar in the service colour, then the times
			cont.new_component<gui_empty_t>();
			cont.new_component<gui_colored_route_bar_t>(get_service_color(leg),
				walking ? gui_colored_route_bar_t::line_style::dashed : gui_colored_route_bar_t::line_style::solid);

			cont.add_table(2, 1)->set_spacing(scr_size(D_H_SPACE, 0));
			{
				if (walking)
				{
					if (skinverwaltung_t::on_foot)
					{
						cont.new_component<gui_image_t>(skinverwaltung_t::on_foot->get_image_id(0), 0, ALIGN_CENTER_V, true);
					}
					else
					{
						cont.new_component<gui_empty_t>();
					}
					lb = cont.new_component<gui_label_buf_t>(SYSCOL_TEXT_WEAK, gui_label_t::left);
					lb->buf().append(translator::translate("Walking"));
				}
				else
				{
					cont.new_component<gui_waytype_image_box_t>(leg.line.is_bound() ? simline_t::linetype_to_waytype(leg.line->get_linetype()) : leg.convoy->get_schedule()->get_waytype());
					lb = cont.new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::left);
					lb->buf().append(leg.line.is_bound() ? leg.line->get_name() : leg.convoy->get_name());
				}
				lb->set_padding(scr_size(D_BUTTON_PADDINGS_X, 0));
				lb->update();
			}
			cont.end_table();

			add_time_cell(tbl, leg.waiting_time);
			add_time_cell(tbl, leg.journey_time);
			add_time_cell(tbl, leg.transfer_time);
			add_time_cell(tbl, leg.waiting_time + leg.journey_time + leg.transfer_time);
			if (comfort_routing)
			{
				add_time_cell(tbl, leg.waiting_time + leg.journey_time + leg.transfer_time + leg.comfort_cost, color_idx_to_rgb(COL_DARK_BLUE), adjusted_col_width)
					->set_tooltip(translator::translate("Comfort-adjusted time"));
				if (!walking)
				{
					add_time_cell(tbl, leg.maximum_comfortable_journey, SYSCOL_TEXT_WEAK, comfort_col_width)
						->set_tooltip(translator::translate("Max. comfortable / tolerable journey time"));
					add_time_cell(tbl, leg.maximum_tolerable_journey, SYSCOL_TEXT_WEAK, comfort_col_width)
						->set_tooltip(translator::translate("Max. comfortable / tolerable journey time"));
					add_time_cell(tbl, leg.maximum_comfortable_wait, SYSCOL_TEXT_WEAK, comfort_col_width)
						->set_tooltip(translator::translate("Max. comfortable / tolerable waiting time"));
					add_time_cell(tbl, leg.maximum_tolerable_wait, SYSCOL_TEXT_WEAK, comfort_col_width)
						->set_tooltip(translator::translate("Max. comfortable / tolerable waiting time"));
				}
				else
				{
					cont.new_component<gui_empty_t>();
					cont.new_component<gui_empty_t>();
					cont.new_component<gui_empty_t>();
					cont.new_component<gui_empty_t>();
				}
			}
		}

		// destination stop row
		const halthandle_t last_stop = legs[legs.get_count() - 1].to;
		const bool is_interchange = (last_stop->registered_lines.get_count() + last_stop->registered_convoys.get_count()) > 1;
		cont.new_component<gui_schedule_entry_number_t>((uint8)min(legs.get_count(), (uint32)254), last_stop->get_owner()->get_player_color1(),
			is_interchange ? gui_schedule_entry_number_t::number_style::interchange : gui_schedule_entry_number_t::number_style::halt,
			scr_size(D_ENTRY_NO_WIDTH, max(D_POS_BUTTON_HEIGHT, D_ENTRY_NO_HEIGHT)), last_stop->get_basis_pos3d());
		cont.new_component<gui_empty_t>();
		lb = cont.new_component<gui_label_buf_t>(color_idx_to_rgb(last_stop->get_owner()->get_player_color1() + env_t::gui_player_color_dark), gui_label_t::left);
		lb->buf().append(last_stop->get_name());
		lb->set_padding(scr_size(D_BUTTON_PADDINGS_X, 0));
		lb->update();
		cont.new_component_span<gui_empty_t>(cols - 3);

		// totals row
		gui_table_cell_buf_t *td = cont.new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND_SUM);
		td->set_flexible(false, false);
		td->set_fixed_width(D_ENTRY_NO_WIDTH);
		td = cont.new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND_SUM);
		td->set_flexible(false, false);
		td->set_fixed_width(D_ENTRY_NO_WIDTH);
		td = cont.new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND_SUM, gui_label_t::right);
		td->set_flexible(true, false);
		td->buf().append(translator::translate("Total"));
		td->set_color(SYSCOL_TEXT);
		td->update();
		add_total_time_cell(tbl, total_waiting_time);
		add_total_time_cell(tbl, total_journey_time);
		add_total_time_cell(tbl, total_transfer_time);
		add_total_time_cell(tbl, total_actual_time);
		if (comfort_routing)
		{
			uint32 total_adjusted_time = total_actual_time + total_comfort_cost;
			if (route_complete && stored_route_available && stored_route_time >= total_actual_time)
			{
				// The matrix cell is the authoritative comfort-adjusted cost of
				// the stored chain; the per-leg sum can differ slightly when the
				// direct connexion table has been rebuilt since the path search.
				total_adjusted_time = stored_route_time;
			}
			add_total_time_cell(tbl, total_adjusted_time, color_idx_to_rgb(COL_DARK_BLUE), adjusted_col_width)
				->set_tooltip(translator::translate("Comfort-adjusted time"));
			for (uint8 i = 0; i < 4; i++)
			{
				td = cont.new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND_SUM);
				td->set_flexible(false, false);
				td->set_fixed_width(comfort_col_width);
			}
		}
	}
	cont.end_table();

	if (!route_complete)
	{
		cont.new_component<gui_margin_t>(0, D_V_SPACE);
		cont.new_component<gui_label_t>("The stored route ends before the destination.", COL_WARNING);
	}

	// Absorbs extra space when the window is taller than the table.
	cont.new_component<gui_fill_t>(false, true);
}


halt_detail_t::halt_detail_t(halthandle_t halt_) :
	gui_frame_t(""),
	halt(halt_),
	pas(halt_),
	cont_service(halt_),
	cont_vehicles(halt_),
	scrolly_pas(&pas),
	scrolly_goods(&cont_goods),
	scroll_service(&cont_service, true, true),
	scroll_vehicles(&cont_vehicles, true, true),
	scrolly_route(&cont_desinations),
	nearby_factory(halt_),
	destinations(halt_, selected_route_catg_index)
{
	if (halt.is_bound() && !halt->is_not_enabled()) {
		init();
	}
}


#define WARE_TYPE_IMG_BUTTON_WIDTH (D_BUTTON_HEIGHT * 3)
#define GOODS_TEXT_BUTTON_WIDTH (80)
#define CLASS_TEXT_BUTTON_WIDTH ((D_DEFAULT_WIDTH - D_MARGINS_X - WARE_TYPE_IMG_BUTTON_WIDTH)/5)
#define CATG_IMG_BUTTON_WIDTH (D_BUTTON_HEIGHT * 2)
void halt_detail_t::init()
{
	gui_frame_t::set_name(halt->get_name());
	gui_frame_t::set_owner(halt->get_owner());

	set_table_layout(1, 0);
	set_margin(scr_size(D_MARGIN_LEFT, 0), scr_size(D_MARGIN_RIGHT, 0));
	set_spacing(scr_size(0, D_V_SPACE));

	new_component<gui_halthandled_lines_t>(halt);
	waiting_bar = new_component<gui_halt_waiting_indicator_t>(halt);

	tabs.set_pos(scr_coord(0, LINESPACE*4 + D_MARGIN_TOP + D_V_SPACE));
	set_min_windowsize(scr_size(D_DEFAULT_WIDTH, D_TITLEBAR_HEIGHT + tabs.get_pos().y + D_TAB_HEADER_HEIGHT));

	old_factory_count = 0;
	old_catg_count = 0;
	cached_active_player=NULL;
	cached_size_y = 0;
	show_pas_info = false;
	show_freight_info = false;

	lb_nearby_factory.init("Fabrikanschluss"/* (en)Connected industries */, scr_coord(D_MARGIN_LEFT, 0),
		color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_dark), color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_bright), 2);

	// fill buffer with halt detail
	nearby_factory.recalc_size();
	update_components();

	tabs.add_listener(this);
	add_component(&tabs);

	cont_goods.set_pos(scr_coord(D_H_SPACE, D_MARGIN_TOP));
	cont_goods.add_component(&lb_nearby_factory);
	cont_goods.add_component(&nearby_factory);

	// service tab components
	//button_t bt_sv_frequency, bt_sv_route, bt_sv_catg;
	bt_sv_frequency.init(button_t::roundbox_left_state, "hd_sv_mode_frequency", scr_coord(0, 0), D_BUTTON_SIZE);
	bt_sv_frequency.add_listener(this);
	bt_sv_frequency.pressed = true;
	bt_sv_catg.init(button_t::roundbox_middle_state, "hd_sv_mode_catg", scr_coord(0, 0), D_BUTTON_SIZE);
	bt_sv_catg.add_listener(this);
	bt_sv_catg.pressed = false;
	bt_sv_route.init(button_t::roundbox_right_state, "hd_sv_mode_route", scr_coord(0, 0), D_BUTTON_SIZE);
	bt_sv_route.add_listener(this);
	bt_sv_route.pressed = false;
	cont_tab_service.set_table_layout(1,0);
	cont_tab_service.set_margin(scr_size(0,D_MARGIN_TOP), scr_size(0,0));
	cont_tab_service.add_table(4,2)->set_spacing(scr_size(0,D_V_SPACE));
	{
		cont_tab_service.new_component<gui_margin_t>(D_MARGIN_LEFT);
		cont_tab_service.add_component(&bt_sv_frequency);
		cont_tab_service.add_component(&bt_sv_catg);
		cont_tab_service.add_component(&bt_sv_route);

		cont_tab_service.new_component<gui_margin_t>(D_MARGIN_LEFT);
		bt_access_minimap.init(button_t::roundbox, "access_minimap", scr_coord(0, 0), D_WIDE_BUTTON_SIZE);
		if (skinverwaltung_t::open_window) {
			bt_access_minimap.set_image(skinverwaltung_t::open_window->get_image_id(0));
			bt_access_minimap.set_image_position_right(true);
		}
		bt_access_minimap.set_tooltip("helptxt_access_minimap");
		bt_access_minimap.add_listener(this);
		cont_tab_service.add_component(&bt_access_minimap,2);
		cont_tab_service.new_component<gui_empty_t>();
	}
	cont_tab_service.end_table();


	scroll_service.set_maximize(true);
	cont_tab_service.add_component(&scroll_service);
	cont_tab_service.set_size(cont_tab_service.get_min_size());

	// route tab components
	cont_route.set_table_layout(1,0);
	cont_route.add_table(4,1)->set_spacing(scr_size(0,0));
	{
		cont_route.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(0, 0));

		bt_by_station.init(button_t::roundbox_left_state, "hd_btn_by_station", scr_coord(0, 0), D_WIDE_BUTTON_SIZE);
		bt_by_category.init(button_t::roundbox_right_state, "hd_btn_by_category", scr_coord(0, 0), D_WIDE_BUTTON_SIZE);
		bt_by_station.add_listener(this);
		bt_by_category.add_listener(this);
		bt_by_station.pressed = false;
		bt_by_category.pressed = true;
		cont_route.new_component<gui_fill_t>();
		cont_route.add_component(&bt_by_station);
		cont_route.add_component(&bt_by_category);
		cont_route.new_component<gui_margin_t>(D_MARGIN_RIGHT);
	}
	cont_route.end_table();
	lb_serve_catg.init("lb_served_goods_and_classes", scr_coord(0, 0),
		color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_dark), color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_bright), 2);
	cont_route.add_component(&lb_serve_catg);



	// goods button table
	cont_route.add_table(2,0);
	uint8 classes;
	// * passenger
	// ** catg button
	button_t *bp = new button_t();
	bp->init(button_t::roundbox_state, NULL);
	bp->set_image(goods_manager_t::get_info_catg_index(goods_manager_t::INDEX_PAS)->get_catg_symbol());
	bp->set_tooltip(translator::translate(goods_manager_t::get_info_catg_index(goods_manager_t::INDEX_PAS)->get_catg_name()));
	bp->add_listener(this);
	catg_buttons.append(bp);
	cont_route.add_component(bp);
	// *** class buttons
	classes = goods_manager_t::passengers->get_number_of_classes();
	// Button is not required if there is only one class
	if (classes > 0) {
		cont_route.add_table(classes, 1)->set_spacing(scr_size(0, 0));
		{
			for (uint8 c = 0; c < classes; c++) {
				button_t *cb = new button_t();
				cb->init(button_t::roundbox_state, goods_manager_t::get_translated_fare_class_name(goods_manager_t::INDEX_PAS, c), scr_coord(0, 0), scr_size(CLASS_TEXT_BUTTON_WIDTH, D_BUTTON_HEIGHT));
				if (classes>1) {
					if (c == 0) { cb->set_typ(button_t::roundbox_left_state);  }
					else if(c == classes-1) { cb->set_typ(button_t::roundbox_right_state); }
					else { cb->set_typ(button_t::roundbox_middle_state); }
				}
				cb->disable();
				cb->add_listener(this);
				cont_route.add_component(cb);
				pas_class_buttons.append(cb);
			}
		}
		cont_route.end_table();
	}
	else {
		cont_route.new_component<gui_empty_t>();
	}

	// * mail
	// ** catg button
	button_t *bm = new button_t();
	bm->init(button_t::roundbox_state, NULL);
	bm->set_image(goods_manager_t::get_info_catg_index(goods_manager_t::INDEX_MAIL)->get_catg_symbol());
	bm->set_tooltip(translator::translate(goods_manager_t::get_info_catg_index(goods_manager_t::INDEX_MAIL)->get_catg_name()));
	bm->add_listener(this);
	catg_buttons.append(bm);
	cont_route.add_component(bm);
	// *** class buttons
	classes = goods_manager_t::mail->get_number_of_classes();
	// Button is not required if there is only one class
	if (classes > 0) {
		cont_route.add_table(classes, 1)->set_spacing(scr_size(0, 0));
		{
			for (uint8 c = 0; c < classes; c++) {
				button_t *cb = new button_t();
				cb->init(button_t::roundbox_state, goods_manager_t::get_translated_fare_class_name(goods_manager_t::INDEX_MAIL, c), scr_coord(0, 0), scr_size(CLASS_TEXT_BUTTON_WIDTH, D_BUTTON_HEIGHT));
				if (classes > 1) {
					if (c == 0) { cb->set_typ(button_t::roundbox_left_state); }
					else if (c == classes - 1) { cb->set_typ(button_t::roundbox_right_state); }
					else { cb->set_typ(button_t::roundbox_middle_state); }
				}
				cb->disable();
				cb->add_listener(this);
				cont_route.add_component(cb);
				mail_class_buttons.append(cb);
			}
		}
		cont_route.end_table();
	}
	else {
		cont_route.new_component<gui_empty_t>();
	}

	// *goods
	// ** freight group image
	cont_route.new_component<gui_empty_t>();
	// *** catg buttons
	cont_route.add_table(8, 0)->set_spacing(scr_size(0, 0));
	{
		uint8 cnt = 0;
		for (uint8 i = 0; i < goods_manager_t::get_max_catg_index(); i++) {
			if (goods_manager_t::get_info_catg_index(i) == goods_manager_t::none
				|| i == goods_manager_t::INDEX_PAS || i == goods_manager_t::INDEX_MAIL) {
				continue;
			}
			// make goods category buttons
			button_t *b = new button_t();
			if (goods_manager_t::get_info_catg_index(i)->get_catg_symbol() == IMG_EMPTY || goods_manager_t::get_info_catg_index(i)->get_catg_symbol() == skinverwaltung_t::goods->get_image_id(0)) {
				// category text button (pakset does not have symbol)
				b->init(button_t::roundbox_state, goods_manager_t::get_info_catg_index(i)->get_catg_name(), scr_coord(0,0), scr_size(GOODS_TEXT_BUTTON_WIDTH, D_BUTTON_HEIGHT));
			}
			else {
				// category symbol button
				b->init(button_t::roundbox_state, NULL, scr_coord(0,0), scr_size(CATG_IMG_BUTTON_WIDTH, D_BUTTON_HEIGHT));
				b->set_image(goods_manager_t::get_info_catg_index(i)->get_catg_symbol());
			}
			b->set_tooltip(translator::translate(goods_manager_t::get_info_catg_index(i)->get_catg_name()));
			b->add_listener(this);
			catg_buttons.append(b);
			cont_route.add_component(b);
			cnt++;
		}

		if (!cnt) {
			cont_route.new_component<gui_empty_t>();
		}
	}
	cont_route.end_table();

	cont_route.end_table(); // button table end

	lb_routes.init("Direkt erreichbare Haltestellen", scr_coord(0, 0),
		color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_dark), color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_bright), 2);
	cont_route.add_component(&lb_routes);
	cont_route.add_component(&scrolly_route);

	// list (inside the scroll panel)
	lb_selected_route_catg.set_pos(scr_coord(0, D_V_SPACE));
	lb_selected_route_catg.set_size(scr_size(LINESPACE*16, LINESPACE));
	destinations.set_pos(scr_coord(0, lb_selected_route_catg.get_pos().y + D_BUTTON_HEIGHT));
	destinations.recalc_size();
	cont_desinations.add_component(&lb_selected_route_catg);
	cont_desinations.add_component(&destinations);


	// Adjust window to optimal size
	set_tab_opened();

	tabs.set_size(get_client_windowsize() - tabs.get_pos() - scr_size(0, 1));

	set_resizemode(diagonal_resize);
	resize(scr_coord(0,0));
}

halt_detail_t::~halt_detail_t()
{
	while (!catg_buttons.empty()) {
		button_t *b = catg_buttons.remove_first();
		cont_desinations.remove_component(b);
		delete b;
	}
	while (!pas_class_buttons.empty()) {
		button_t *b = pas_class_buttons.remove_first();
		cont_desinations.remove_component(b);
		delete b;
	}
	while (!mail_class_buttons.empty()) {
		button_t *b = mail_class_buttons.remove_first();
		cont_desinations.remove_component(b);
		delete b;
	}
}


koord3d halt_detail_t::get_weltpos(bool)
{
	return halt->get_basis_pos3d();
}


bool halt_detail_t::is_weltpos()
{
	return (welt->get_viewport()->is_on_center(get_weltpos(false)));
}

// update all buffers
void halt_detail_t::update_components()
{
	waiting_bar->update();
	bool reset_tab = false;
	int old_tab = tabs.get_active_tab_index();
	if (!show_pas_info && (halt->get_pax_enabled() || halt->get_mail_enabled())) {
		show_pas_info = true;
		reset_tab = true;
		old_tab++;
	}
	if (!show_freight_info && halt->get_ware_enabled())
	{
		show_freight_info = true;
		reset_tab = true;
		old_tab++;
	}
	if (reset_tab) {
		tabs.clear();
		if (show_pas_info) {
			scrolly_pas.set_size(pas.get_size());
			tabs.add_tab(&scrolly_pas, translator::translate("Passengers/mail"));
		}
		if (show_freight_info) {
			tabs.add_tab(&scrolly_goods, translator::translate("Freight"));
		}
		tabs.add_tab(&cont_tab_service, translator::translate("Services"));
		tabs.add_tab(&cont_route, translator::translate("Route_tab"));
		tabs.add_tab(&scroll_vehicles, translator::translate("Vehicles"));
		if (tabstate != -1) {
			tabs.set_active_tab_index(old_tab);
			tabstate = old_tab;
		}
		else {
			tabs.set_active_tab_index(0);
			tabstate = 0;
		}
	}

	// tab3
	if (halt.is_bound()) {
		if (cached_active_player != welt->get_active_player() || halt->registered_lines.get_count() != cached_line_count ||
			halt->registered_convoys.get_count() != cached_convoy_count ||
			welt->get_ticks() - update_time > 10000) {
			// fill buffer with halt detail
			cached_active_player = welt->get_active_player();
			update_time = (uint32)welt->get_ticks();
		}
	}

	// tab1
	if (cached_size_y != pas.get_size().h) {
		cached_size_y = pas.get_size().h;
		if (tabstate==HD_TAB_PAX) {
			set_tab_opened();
		}
	}

	// tab2
	scr_coord_val y = 0; // calc for layout
	lb_nearby_factory.set_pos(scr_coord(D_H_SPACE, 0));
	y += D_HEADING_HEIGHT + D_V_SPACE*2;
	nearby_factory.set_pos(scr_coord(0, y));
	if (halt->get_fab_list().get_count() != old_factory_count)
	{
		nearby_factory.recalc_size();
		old_factory_count = halt->get_fab_list().get_count();
	}
	y += nearby_factory.get_size().h;

	if (y != cont_goods.get_size().h) {
		cont_goods.set_size(scr_size(400, y));
	}

	// tab4
	// catg buttons
	if (!list_by_station) {
		bool chk_pressed = (selected_route_catg_index == goods_manager_t::INDEX_NONE) ? false : true;
		uint8 i = 0;
		FORX(slist_tpl<button_t *>, btn, catg_buttons, i++) {
			uint8 catg_index = (i < goods_manager_t::INDEX_NONE) ? i : i+1;
			btn->disable();
			if (halt->is_enabled(catg_index)) {
				// check station handled goods category
				if (catg_index == goods_manager_t::INDEX_PAS || catg_index == goods_manager_t::INDEX_MAIL)
				{
					btn->enable();
					if (!chk_pressed) {
						// Initialization
						btn->pressed = true;
						chk_pressed = true;
						selected_route_catg_index = catg_index;
						// Set the most higher wealth class by default. Because the higher class can choose the route of all classes
						selected_class = goods_manager_t::get_info_catg_index(catg_index)->get_number_of_classes() - 1;
					}
					else if (selected_route_catg_index != catg_index) {
						btn->pressed = false;
					}
					uint8 cl = 0;
					FORX(slist_tpl<button_t *>, cl_btn, (catg_index==goods_manager_t::INDEX_PAS) ? pas_class_buttons : mail_class_buttons, cl++) {
						cl_btn->pressed = selected_class >= cl;
						if (btn->enabled() == false) {
							cl_btn->disable();
							continue;
						}
						haltestelle_t::connexions_map *connexions = halt->get_connexions(catg_index, cl);
						if (!connexions->empty())
						{
							cl_btn->enable();
						}
						if (btn->pressed == false) {
							cl_btn->pressed = false;
						}
					}
				}
				else {
					uint8 g_class = goods_manager_t::get_classes_catg_index(catg_index) - 1;
					haltestelle_t::connexions_map *connexions = halt->get_connexions(catg_index, g_class);
					if (!connexions->empty())
					{
						btn->enable();
						if (!chk_pressed) {
							btn->pressed = true;
							chk_pressed = true;
							selected_route_catg_index = catg_index;
						}
						else if (selected_route_catg_index != catg_index) {
							btn->pressed = false;
						}
					}
				}
			}
			else if (catg_index == goods_manager_t::INDEX_PAS || catg_index == goods_manager_t::INDEX_MAIL) {
				if (selected_route_catg_index==catg_index) {
					selected_class = 0;
				}
				uint8 cl = goods_manager_t::get_info_catg_index(catg_index)->get_number_of_classes() - 1;
				FORX(slist_tpl<button_t *>, cl_btn, catg_index == goods_manager_t::INDEX_PAS ? pas_class_buttons : mail_class_buttons, cl--) {
					cl_btn->pressed = false;
					cl_btn->disable();
				}
			}
		}
		lb_selected_route_catg.buf().append(translator::translate(goods_manager_t::get_info_catg_index(selected_route_catg_index)->get_catg_name()));
		if (goods_manager_t::get_info_catg_index(selected_route_catg_index)->get_number_of_classes()>1) {
			lb_selected_route_catg.buf().printf(" > %s", goods_manager_t::get_translated_fare_class_name(selected_route_catg_index, selected_class));
		}
		destinations.build_halt_list(selected_route_catg_index, selected_class, list_by_station);
		lb_selected_route_catg.update();
	}
	destinations.recalc_size();
	cont_desinations.set_size(scr_size(max(get_windowsize().w, destinations.get_size().w), destinations.get_pos().y + destinations.get_size().h));

	resize(scr_coord(0, 0));

	set_dirty();
}



bool halt_detail_t::action_triggered( gui_action_creator_t *comp, value_t /*extra*/)
{
	if (tabstate != tabs.get_active_tab_index() || get_windowsize().h == get_min_windowsize().h) {
		set_tab_opened();
	}
	else if (comp == &bt_sv_frequency) {
		bt_sv_frequency.pressed = true;
		bt_sv_route.pressed = false;
		bt_sv_catg.pressed = false;
		cont_service.set_mode(0);
	}
	else if (comp == &bt_sv_catg) {
		bt_sv_frequency.pressed = false;
		bt_sv_route.pressed = false;
		bt_sv_catg.pressed = true;
		cont_service.set_mode(1);
	}
	else if (comp == &bt_sv_route) {
		bt_sv_frequency.pressed = false;
		bt_sv_route.pressed = true;
		bt_sv_catg.pressed = false;
		cont_service.set_mode(2);
	}
	else if (comp == &bt_by_category) {
		if (list_by_station) {
			list_by_station = false;
			destinations.build_halt_list(selected_route_catg_index, selected_class, list_by_station);
			open_close_catg_buttons();
		}
	}
	else if (comp == &bt_by_station) {
		if (!list_by_station) {
			list_by_station = true;
			destinations.build_halt_list(goods_manager_t::INDEX_NONE, 0, list_by_station);
			open_close_catg_buttons();
		}
	}
	else if (comp == &bt_access_minimap) {
		map_frame_t *win = dynamic_cast<map_frame_t*>(win_get_magic(magic_reliefmap));
		if (!win) {
			create_win({ -1, -1 }, new map_frame_t(), w_info, magic_reliefmap);
			win = dynamic_cast<map_frame_t*>(win_get_magic(magic_reliefmap));
		}
		win->set_halt(halt);
		top_win(win);
		return true;
	}
	else if(comp != &tabs){
		uint8 i = 0;
		uint8 cl = 0;
		FORX(slist_tpl<button_t *>, btn, catg_buttons,i++) {
			bool flag_all_classes_btn_on = false;
			bool flag_upper_classes_btn_off = false;
			uint8 catg_index = (i < goods_manager_t::INDEX_NONE) ? i : i + 1;
			if (comp == btn) {
				selected_class = 0;
				if (catg_index == goods_manager_t::INDEX_PAS || catg_index == goods_manager_t::INDEX_MAIL) {
					flag_all_classes_btn_on = true;
					// Set the most higher wealth class by default. Because the higher class can choose the route of all classes
					selected_class = goods_manager_t::get_info_catg_index(catg_index)->get_number_of_classes() - 1;
				}
				btn->pressed = true; // Don't release when press the same button
				selected_route_catg_index = catg_index;
			}
			if (catg_index == goods_manager_t::INDEX_PAS || catg_index == goods_manager_t::INDEX_MAIL)
			{
				cl = 0;
				FORX(slist_tpl<button_t *>, cl_btn, catg_index == goods_manager_t::INDEX_PAS ? pas_class_buttons : mail_class_buttons, cl++) {
					if (flag_all_classes_btn_on) {
						cl_btn->pressed = true;
						continue;
					}
					if (comp == cl_btn) {
						flag_upper_classes_btn_off = true;
						selected_class = cl;
						if (btn->pressed == false) {
							btn->pressed = true;
							selected_route_catg_index = catg_index;
							cl_btn->pressed = true;
						}
						else if(flag_upper_classes_btn_off) {
							cl_btn->pressed = false;
						}
					}
					else if(btn->pressed == false){
						cl_btn->pressed = false;
					}
					else{
						cl_btn->pressed = flag_upper_classes_btn_off;
					}
				}
			}
		}
		update_components();
	}
	return true;
}


bool halt_detail_t::infowin_event(const event_t *ev)
{
	if (ev->ev_class == EVENT_KEYBOARD && ev->ev_code == SIM_KEY_DOWN) {
		set_tab_opened();
	}
	if (ev->ev_class == EVENT_KEYBOARD && ev->ev_code == SIM_KEY_UP) {
		set_windowsize(get_min_windowsize());
	}
	return gui_frame_t::infowin_event(ev);
}


void halt_detail_t::open_close_catg_buttons()
{
	bt_by_category.pressed = !list_by_station;
	bt_by_station.pressed = list_by_station;
	// Show or hide buttons and labels
	lb_serve_catg.set_visible(!list_by_station);
	lb_selected_route_catg.set_visible(!list_by_station);
	uint8 i = 0;
	uint8 cl = 0;
	FORX(slist_tpl<button_t *>, btn, catg_buttons, i++) {
		btn->set_visible(!list_by_station);
		uint8 catg_index = i >= goods_manager_t::INDEX_NONE ? i + 1 : i;
		if (catg_index == goods_manager_t::INDEX_PAS || catg_index == goods_manager_t::INDEX_MAIL)
		{
			cl = goods_manager_t::get_info_catg_index(i)->get_number_of_classes() - 1;
			FORX(slist_tpl<button_t *>, cl_btn, catg_index == goods_manager_t::INDEX_PAS ? pas_class_buttons : mail_class_buttons, cl--) {
				cl_btn->set_visible(!list_by_station);
			}
		}
	}
	// Shift the list position
	if (list_by_station) {
		destinations.set_pos(scr_coord(0, 0));
	}
	else {
		destinations.set_pos(scr_coord(0, D_BUTTON_HEIGHT+D_V_SPACE));
	}
	cont_route.set_size(scr_size(cont_route.get_size().w, scrolly_route.get_pos().y + scrolly_route.get_size().h));
	cont_desinations.set_size(scr_size(max(get_windowsize().w, destinations.get_size().w), destinations.get_pos().y + destinations.get_size().h));
}

void halt_detail_t::set_tab_opened()
{
	update_components();
	tabstate = tabs.get_active_tab_index();

	int margin_above_tab = tabs.get_pos().y + D_TAB_HEADER_HEIGHT + D_MARGINS_Y + D_V_SPACE;
	switch (get_active_tab_index())
	{
		case HD_TAB_PAX:
		default:
			set_windowsize(scr_size(get_windowsize().w, min(display_get_height() - margin_above_tab, margin_above_tab + cached_size_y)));
			break;
		case HD_TAB_GOODS:
			set_windowsize(scr_size(get_windowsize().w, min(display_get_height() - margin_above_tab, margin_above_tab + cont_goods.get_size().h + D_MARGIN_TOP)));
			break;
		case HD_TAB_SERVICE:
			set_windowsize(scr_size(get_windowsize().w, min(display_get_height() - margin_above_tab, margin_above_tab + cont_service.get_size().h+D_BUTTON_HEIGHT*2 + D_MARGIN_TOP)));
			break;
		case HD_TAB_VEHICLES:
			set_windowsize(scr_size(get_windowsize().w, min(display_get_height() - margin_above_tab, margin_above_tab + cont_vehicles.get_size().h + D_MARGIN_TOP)));
			break;
		case HD_TAB_ROUTE:
			destinations.recalc_size();
			cont_desinations.set_size(scr_size(max(get_windowsize().w, destinations.get_size().w), destinations.get_pos().y + destinations.get_size().h));
			cont_route.set_size(scr_size(cont_route.get_size().w, scrolly_route.get_pos().y + scrolly_route.get_size().h));
			set_windowsize(scr_size(get_windowsize().w, min(display_get_height() - margin_above_tab, margin_above_tab + cont_route.get_size().h)));
			break;
	}
}


void halt_detail_t::show_vehicles_tab()
{
	// The Vehicles tab is the third always-present tab; the Passengers/mail
	// and Freight tabs precede it only when the stop handles that traffic.
	tabs.set_active_tab_index((uint8)((show_pas_info ? 1 : 0) + (show_freight_info ? 1 : 0) + 2));
	set_tab_opened();
}


void halt_detail_t::draw(scr_coord pos, scr_size size)
{
	if (halt->is_not_enabled()) {
		destroy_win( this );
		return;
	}
	update_components();
	gui_frame_t::draw( pos, size );
}



void halt_detail_t::set_windowsize(scr_size size)
{
	gui_frame_t::set_windowsize(size);
	tabs.set_size(get_client_windowsize() - tabs.get_pos() - scr_size(0, 1));
}



void halt_detail_t::rdwr(loadsave_t *file)
{
	koord3d halt_pos;
	scr_size size = get_windowsize();
	if(  file->is_saving()  ) {
		halt_pos = halt->get_basis_pos3d();
	}
	halt_pos.rdwr( file );
	size.rdwr( file );
	uint8 selected_tab = tabs.get_active_tab_index();
	file->rdwr_byte( selected_tab );
	if(  file->is_loading()  ) {
		halt = welt->lookup( halt_pos )->get_halt();
		// now we can open the window ...
		scr_coord const& pos = win_get_pos(this);
		halt_detail_t *w = new halt_detail_t(halt);
		create_win(pos, w, w_info, magic_halt_detail + halt.get_id());
		w->set_windowsize( size );
		w->tabs.set_active_tab_index(selected_tab);
		destroy_win( this );
	}
}


halt_detail_pas_t::halt_detail_pas_t(halthandle_t halt)
{
	this->halt = halt;
}


#define TOTAL_CELL_OFFSET_RIGHT (proportional_string_width(" (00.0%)"))
#define DEMANDS_CELL_WIDTH (max(100, proportional_string_width(" 00000") + TOTAL_CELL_OFFSET_RIGHT))
#define GENERATED_CELL_WIDTH (proportional_string_width(" 000,000,000"))
void halt_detail_pas_t::draw(scr_coord offset)
{
	// keep previous maximum width
	int x_size = get_size().w - 51 - pos.x;
	int top = D_MARGIN_TOP;
	offset.x += D_MARGIN_LEFT;
	sint16 left = D_MARGIN_LEFT;

	if (halt.is_bound()) {
		const PIXVAL col_passenger = goods_manager_t::passengers->get_color();
		// Calculate width of class name cell
		uint8 class_name_cell_width = 0;
		uint8 pass_classes = goods_manager_t::passengers->get_number_of_classes();
		uint8 mail_classes = goods_manager_t::mail->get_number_of_classes();
		for (uint8 i = 0; i < pass_classes; i++) {
			class_name_cell_width = max(proportional_string_width(goods_manager_t::get_translated_wealth_name(goods_manager_t::INDEX_PAS, i)), class_name_cell_width);
		}
		for (uint8 i = 0; i < mail_classes; i++) {
			class_name_cell_width = max(proportional_string_width(goods_manager_t::get_translated_wealth_name(goods_manager_t::INDEX_MAIL, i)), class_name_cell_width);
		}

		// passenger demands info
		const uint32 arround_population = halt->get_around_population();
		const uint32 arround_job_demand = halt->get_around_job_demand();
		if (halt->get_pax_enabled()) {
			display_heading_rgb(offset.x, offset.y + top, D_DEFAULT_WIDTH - D_MARGINS_X, D_HEADING_HEIGHT,
				color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_dark), color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_bright), translator::translate("Around passenger demands"), true, 2);
			top += D_HEADING_HEIGHT + D_V_SPACE*2;
			display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH, offset.y + top, translator::translate("hd_wealth"), ALIGN_LEFT, SYSCOL_TEXT, true);
			display_proportional_clip_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH + 4, offset.y + top, translator::translate("Population"), ALIGN_LEFT, SYSCOL_TEXT, true);
			display_proportional_clip_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH + DEMANDS_CELL_WIDTH + 4, offset.y + top, translator::translate("Visitor demand"), ALIGN_LEFT, SYSCOL_TEXT, true);
			display_proportional_clip_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH + DEMANDS_CELL_WIDTH * 2 + 5 + 4, offset.y + top, translator::translate("Jobs"), ALIGN_LEFT, SYSCOL_TEXT, true);
			top += LINESPACE + 2;

			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width, offset.y + top, color_idx_to_rgb(MN_GREY1));
			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + 4, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + DEMANDS_CELL_WIDTH, offset.y + top, color_idx_to_rgb(MN_GREY1));
			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + DEMANDS_CELL_WIDTH + 4, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + DEMANDS_CELL_WIDTH * 2 + 5, offset.y + top, color_idx_to_rgb(MN_GREY1));
			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + DEMANDS_CELL_WIDTH * 2 + 5 + 4, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + DEMANDS_CELL_WIDTH * 3 + 5, offset.y + top, color_idx_to_rgb(MN_GREY1));
			top += 4;

			const uint32 arround_visitor_demand = halt->get_around_visitor_demand();
			for (uint8 i = 0; i < pass_classes; i++) {
				// wealth name
				pas_info.clear();
				pas_info.append(goods_manager_t::get_translated_wealth_name(goods_manager_t::INDEX_PAS, i));
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH, offset.y + top, pas_info, ALIGN_LEFT, SYSCOL_TEXT, true);

				// population
				const uint32 arround_population_by_class = halt->get_around_population(i);
				pas_info.clear();
				pas_info.printf("%u (%4.1f%%)", arround_population_by_class, arround_population ? 100.0 * arround_population_by_class / arround_population : 0.0);
				uint colored_with = arround_population ? ((DEMANDS_CELL_WIDTH*arround_population_by_class) + (arround_population-1)) / arround_population : 0;
				display_linear_gradient_wh_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH+5, offset.y + top+1, colored_with, LINESPACE - 3, color_idx_to_rgb(COL_DARK_GREEN+1), 70, 15);
				display_proportional_clip_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH + DEMANDS_CELL_WIDTH, offset.y + top, pas_info, ALIGN_RIGHT, SYSCOL_TEXT, true);

				// visitor demand
				const uint32 arround_visitor_demand_by_class = halt->get_around_visitor_demand(i);
				pas_info.clear();
				pas_info.printf("%u (%4.1f%%)", arround_visitor_demand_by_class, arround_visitor_demand ? 100.0 * arround_visitor_demand_by_class / arround_visitor_demand : 0.0);
				colored_with = arround_visitor_demand ? ((DEMANDS_CELL_WIDTH*arround_visitor_demand_by_class) + (arround_visitor_demand-1)) / arround_visitor_demand : 0;
				display_linear_gradient_wh_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH + DEMANDS_CELL_WIDTH+5, offset.y + top + 1, colored_with, LINESPACE - 3, col_passenger, 70, 15);
				display_proportional_clip_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH + DEMANDS_CELL_WIDTH *2 + 5, offset.y + top, pas_info, ALIGN_RIGHT, SYSCOL_TEXT, true);

				// job demand
				const uint32 arround_job_demand_by_class = halt->get_around_job_demand(i);
				pas_info.clear();
				pas_info.printf("%u (%4.1f%%)", arround_job_demand_by_class, arround_job_demand ? 100.0 * arround_job_demand_by_class / arround_job_demand : 0.0);
				colored_with = arround_job_demand ? ((DEMANDS_CELL_WIDTH*arround_job_demand_by_class) + (arround_job_demand-1)) / arround_job_demand : 0;
				display_linear_gradient_wh_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH + (DEMANDS_CELL_WIDTH+5) *2, offset.y + top + 1, colored_with, LINESPACE - 3, color_idx_to_rgb(COL_COMMUTER-1), 70, 15);
				display_proportional_clip_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH + DEMANDS_CELL_WIDTH *3 + 5 + 4, offset.y + top, pas_info, ALIGN_RIGHT, SYSCOL_TEXT, true);

				top += LINESPACE;
			}
			top += 2;
			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width, offset.y + top, color_idx_to_rgb(MN_GREY1));
			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + 4, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + DEMANDS_CELL_WIDTH, offset.y + top, color_idx_to_rgb(MN_GREY1));
			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + DEMANDS_CELL_WIDTH + 4, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + DEMANDS_CELL_WIDTH * 2 + 5, offset.y + top, color_idx_to_rgb(MN_GREY1));
			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + DEMANDS_CELL_WIDTH * 2 + 5 + 4, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + class_name_cell_width + DEMANDS_CELL_WIDTH * 3 + 5, offset.y + top, color_idx_to_rgb(MN_GREY1));

			top += 4;
			pas_info.clear();
			pas_info.printf("%u", arround_population);
			display_proportional_clip_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH - TOTAL_CELL_OFFSET_RIGHT + DEMANDS_CELL_WIDTH, offset.y + top, pas_info, ALIGN_RIGHT, SYSCOL_TEXT, true);
			pas_info.clear();
			pas_info.printf("%u", arround_visitor_demand);
			display_proportional_clip_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH - TOTAL_CELL_OFFSET_RIGHT + DEMANDS_CELL_WIDTH * 2 + 5, offset.y + top, pas_info, ALIGN_RIGHT, SYSCOL_TEXT, true);
			pas_info.clear();
			pas_info.printf("%u", arround_job_demand);
			display_proportional_clip_rgb(offset.x + class_name_cell_width + GOODS_SYMBOL_CELL_WIDTH - TOTAL_CELL_OFFSET_RIGHT + DEMANDS_CELL_WIDTH * 3 + 5 + 4, offset.y + top, pas_info, ALIGN_RIGHT, SYSCOL_TEXT, true);

			top += LINESPACE;
		}

		// transportation status
		if ((halt->get_pax_enabled() && arround_population) || halt->get_mail_enabled()) {
			top += LINESPACE;
			display_heading_rgb(offset.x, offset.y + top, D_DEFAULT_WIDTH - D_MARGINS_X, D_HEADING_HEIGHT,
				color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_dark), color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_bright), translator::translate("Transportation status around this stop"), true, 2);
			top += D_HEADING_HEIGHT + D_V_SPACE * 2;
			// header
			display_proportional_clip_rgb(offset.x + D_BUTTON_WIDTH + GOODS_SYMBOL_CELL_WIDTH + 4, offset.y + top, translator::translate("hd_generated"), ALIGN_LEFT, SYSCOL_TEXT, true);
			display_proportional_clip_rgb(offset.x + D_BUTTON_WIDTH + GOODS_SYMBOL_CELL_WIDTH + GENERATED_CELL_WIDTH + D_H_SPACE + 4, offset.y + top, translator::translate("Success rate"), ALIGN_LEFT, SYSCOL_TEXT, true);
			top += LINESPACE + 2;
			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH, offset.y + top, color_idx_to_rgb(MN_GREY1));
			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + 4, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + GENERATED_CELL_WIDTH, offset.y + top, color_idx_to_rgb(MN_GREY1));
			display_direct_line_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + GENERATED_CELL_WIDTH + 4, offset.y + top, offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH * 2 + GENERATED_CELL_WIDTH + 5, offset.y + top, color_idx_to_rgb(MN_GREY1));
			top += 4;
			if (halt->get_pax_enabled() && arround_population) {
				// These are information about RES building
				// visiting trip
				display_colorbox_with_tooltip(offset.x, offset.y + top + GOODS_COLOR_BOX_YOFF, 8, 8, col_passenger, true, translator::translate("visitors"));
				pas_info.clear();
				pas_info.append(translator::translate("Visiting trip")); // Note: "Visiting" is used in chart button. "visiting" is used in cargo list
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH, offset.y + top, pas_info, ALIGN_LEFT, SYSCOL_TEXT, true);
				pas_info.clear();
				pas_info.append(halt->get_around_visitor_generated(), 0);
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + GENERATED_CELL_WIDTH, offset.y + top, pas_info, ALIGN_RIGHT, SYSCOL_TEXT, true);
				pas_info.clear();
				pas_info.printf(" %5.1f%%", halt->get_around_visitor_generated() ? 100.0 * halt->get_around_succeeded_visiting() / halt->get_around_visitor_generated() : 0.0);
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + GENERATED_CELL_WIDTH + D_H_SPACE, offset.y + top, pas_info, ALIGN_LEFT, SYSCOL_TEXT, true);
				top += LINESPACE;

				// commuting trip
				display_colorbox_with_tooltip(offset.x, offset.y + top + GOODS_COLOR_BOX_YOFF, 8, 8, color_idx_to_rgb(COL_COMMUTER), true, translator::translate("commuters"));
				pas_info.clear();
				pas_info.append(translator::translate("Commuting trip")); // Note: "Commuting" is used in chart button. "commuting" is used in cargo list
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH, offset.y + top, pas_info, ALIGN_LEFT, SYSCOL_TEXT, true);
				pas_info.clear();
				pas_info.append(halt->get_around_commuter_generated(), 0);
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + GENERATED_CELL_WIDTH, offset.y + top, pas_info, ALIGN_RIGHT, SYSCOL_TEXT, true);
				pas_info.clear();
				pas_info.printf(" %5.1f%%", halt->get_around_commuter_generated() ? 100.0 * halt->get_around_succeeded_commuting() / halt->get_around_commuter_generated() : 0.0);
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + GENERATED_CELL_WIDTH + D_H_SPACE, offset.y + top, pas_info, ALIGN_LEFT, SYSCOL_TEXT, true);
				top += LINESPACE;
			}

			if (halt->get_mail_enabled()) {
				display_colorbox_with_tooltip(offset.x, offset.y + top + GOODS_COLOR_BOX_YOFF, 8, 8, goods_manager_t::mail->get_color(), true, goods_manager_t::mail->get_name());
				pas_info.clear();
				pas_info.append(translator::translate("hd_mailing"));
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH, offset.y + top, pas_info, ALIGN_LEFT, SYSCOL_TEXT, true);
				pas_info.clear();
				pas_info.append(halt->get_around_mail_generated(), 0);
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + GENERATED_CELL_WIDTH, offset.y + top, pas_info, ALIGN_RIGHT, SYSCOL_TEXT, true);
				pas_info.clear();
				pas_info.printf(" %5.1f%%", halt->get_around_mail_generated() ? 100.0 * halt->get_around_mail_delivery_succeeded() / halt->get_around_mail_generated() : 0.0);
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + GENERATED_CELL_WIDTH + D_H_SPACE, offset.y + top, pas_info, ALIGN_LEFT, SYSCOL_TEXT, true);

				top += LINESPACE;
			}

			if (halt->get_pax_enabled() && arround_job_demand) {
				top += LINESPACE;
				// Staffing rate
				pas_info.clear();
				pas_info.append(translator::translate("Jobs"));
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH, offset.y + top, pas_info, ALIGN_LEFT, SYSCOL_TEXT, true);
				pas_info.clear();
				pas_info.append(arround_job_demand, 0);
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + GENERATED_CELL_WIDTH, offset.y + top, pas_info, ALIGN_RIGHT, SYSCOL_TEXT, true);
				pas_info.clear();
				pas_info.printf(" %5.1f%%", 100.0 * halt->get_around_employee_factor() / arround_job_demand);
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH + GENERATED_CELL_WIDTH + D_H_SPACE, offset.y + top, pas_info, ALIGN_LEFT, SYSCOL_TEXT, true);

			}
		}
		top += LINESPACE + D_MARGIN_BOTTOM;

		scr_size size(max(x_size + pos.x, get_size().w), top);
		if (size != get_size()) {
			set_size(size);
		}
	}
}


gui_halt_nearby_factory_info_t::gui_halt_nearby_factory_info_t(const halthandle_t & halt)
{
	this->halt = halt;

	line_selected = 0xFFFFFFFFu;
}

void gui_halt_nearby_factory_info_t::recalc_size()
{
	int yoff = 0;
	if (halt.is_bound()) {
		// set for default size
		yoff = halt->get_fab_list().get_count() * (LINESPACE + 1);
		if (yoff) { yoff += LINESPACE; }
		yoff += LINESPACE * 2;

		yoff += LINESPACE * max(required_material.get_count(), active_product.get_count() + inactive_product.get_count());

		set_size(scr_size(400, yoff));
	}
}


void gui_halt_nearby_factory_info_t::draw(scr_coord offset)
{
	static cbuffer_t buf;
	int xoff = pos.x;
	int yoff = pos.y;

	const slist_tpl<fabrik_t*> & fab_list = halt->get_fab_list();

	uint32 sel = line_selected;
	FORX(const slist_tpl<fabrik_t*>, const fab, fab_list, yoff += LINESPACE + 1) {
		xoff = D_POS_BUTTON_WIDTH + D_H_SPACE;
		// [status color bar]
		const PIXVAL col_val = color_idx_to_rgb(fabrik_t::status_to_color[fab->get_status()]);
		display_fillbox_wh_clip_rgb(offset.x + xoff + 1, offset.y + yoff + GOODS_COLOR_BOX_YOFF + 3, D_INDICATOR_WIDTH / 2 - 1, D_INDICATOR_HEIGHT, col_val, true);
		xoff += D_INDICATOR_WIDTH / 2 + 3;

		// [name]
		buf.clear();
		buf.printf("%s (%d,%d)", fab->get_name(), fab->get_pos().x, fab->get_pos().y);
		xoff += display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT, true);

		xoff = max(xoff, D_BUTTON_WIDTH * 2 + D_INDICATOR_WIDTH);

		uint has_input_output = 0;
		FOR(array_tpl<ware_production_t>, const& i, fab->get_input()) {
			goods_desc_t const* const ware = i.get_typ();
			if (skinverwaltung_t::input_output && !has_input_output) {
				display_color_img(skinverwaltung_t::input_output->get_image_id(0), offset.x + xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false);
				xoff += D_FIXED_SYMBOL_WIDTH + D_V_SPACE;
			}
			// input goods color square box
			display_colorbox_with_tooltip(offset.x + xoff, offset.y + yoff + GOODS_COLOR_BOX_YOFF, GOODS_COLOR_BOX_HEIGHT, GOODS_COLOR_BOX_HEIGHT, ware->get_color(), true, translator::translate(ware->get_name()));
			xoff += D_FIXED_SYMBOL_WIDTH;

			required_material.append_unique(ware);
			has_input_output++;
		}

		if (has_input_output < 4) {
			xoff += has_input_output ? D_FIXED_SYMBOL_WIDTH * (4 - has_input_output) : D_FIXED_SYMBOL_WIDTH * 5 + D_V_SPACE;
		}
		has_input_output = 0;
		FOR(array_tpl<ware_production_t>, const& i, fab->get_output()) {
			goods_desc_t const* const ware = i.get_typ();
			if (skinverwaltung_t::input_output && !has_input_output) {
				display_color_img(skinverwaltung_t::input_output->get_image_id(1), offset.x + xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false);
				xoff += D_FIXED_SYMBOL_WIDTH + D_V_SPACE;
			}
			// output goods color square box
			display_colorbox_with_tooltip(offset.x + xoff, offset.y + yoff + GOODS_COLOR_BOX_YOFF, GOODS_COLOR_BOX_HEIGHT, GOODS_COLOR_BOX_HEIGHT, ware->get_color(), true, translator::translate(ware->get_name()));
			xoff += D_FIXED_SYMBOL_WIDTH;

			if (!active_product.is_contained(ware)) {
				if ((fab->get_status() % fabrik_t::no_material || fab->get_status() % fabrik_t::material_shortage) && !i.menge) {
					// this factory is not in operation
					inactive_product.append_unique(ware);
				}
				else {
					active_product.append(ware);
				}
			}
			has_input_output++;
		}
		if (fab->get_sector() == fabrik_t::power_plant) {
			xoff += D_FIXED_SYMBOL_WIDTH;
			display_color_img(skinverwaltung_t::electricity->get_image_id(0), offset.x + xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false);
		}


		// goto button
		bool selected = sel == 0 || welt->get_viewport()->is_on_center(fab->get_pos());
		display_img_aligned(gui_theme_t::pos_button_img[selected], scr_rect(offset.x + D_H_SPACE, offset.y + yoff, D_POS_BUTTON_WIDTH, LINESPACE), ALIGN_CENTER_V | ALIGN_CENTER_H, true);
		sel--;

		if (win_get_magic((ptrdiff_t)fab)) {
			display_blend_wh_rgb(offset.x, offset.y + yoff, size.w, LINESPACE, SYSCOL_TEXT, 20);
		}
	}
	if (!halt->get_fab_list().get_count()) {
		display_proportional_clip_rgb(offset.x + D_MARGIN_LEFT, offset.y + yoff, translator::translate("keine"), ALIGN_LEFT, color_idx_to_rgb(MN_GREY0), true);
		yoff += LINESPACE;
	}
	yoff += LINESPACE;

	// [Goods needed by nearby industries]
	xoff = GOODS_SYMBOL_CELL_WIDTH + (int)(D_BUTTON_WIDTH*1.5); // 2nd col x offset
	offset.x += D_MARGIN_LEFT;
	if ((!required_material.empty() || !active_product.empty() || !inactive_product.empty()) && halt->get_ware_enabled()) {
		uint8 input_cnt = 0;
		uint8 output_cnt = 0;
		if (skinverwaltung_t::input_output) {
			display_color_img_with_tooltip(skinverwaltung_t::input_output->get_image_id(0), offset.x, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false, translator::translate("Angenommene Waren"));
			display_color_img(skinverwaltung_t::input_output->get_image_id(1), offset.x + xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false);
		}
		display_proportional_clip_rgb(skinverwaltung_t::input_output ? offset.x + GOODS_SYMBOL_CELL_WIDTH : offset.x, offset.y + yoff, translator::translate("Needed"), ALIGN_LEFT, SYSCOL_TEXT, true);
		display_proportional_clip_rgb(skinverwaltung_t::input_output ? offset.x + GOODS_SYMBOL_CELL_WIDTH + xoff : offset.x + xoff, offset.y + yoff, translator::translate("Products"), ALIGN_LEFT, SYSCOL_TEXT, true);
		yoff += LINESPACE;
		yoff += 2;

		display_direct_line_rgb(offset.x, offset.y + yoff, offset.x + xoff - 4, offset.y + yoff, color_idx_to_rgb(MN_GREY1));
		display_direct_line_rgb(offset.x + xoff, offset.y + yoff, offset.x + xoff + GOODS_SYMBOL_CELL_WIDTH + D_BUTTON_WIDTH * 1.5, offset.y + yoff, color_idx_to_rgb(MN_GREY1));
		yoff += 4;

		for (uint8 i = 0; i < goods_manager_t::get_count(); i++) {
			const goods_desc_t *ware = goods_manager_t::get_info(i);
			// inuput
			if (required_material.is_contained(ware)) {
				// category symbol
				display_color_img(ware->get_catg_symbol(), offset.x, offset.y + yoff + LINESPACE * input_cnt + FIXED_SYMBOL_YOFF, 0, false, false);
				// goods color
				display_colorbox_with_tooltip(offset.x + GOODS_SYMBOL_CELL_WIDTH, offset.y + yoff + LINESPACE * input_cnt + GOODS_COLOR_BOX_YOFF, GOODS_COLOR_BOX_HEIGHT, GOODS_COLOR_BOX_HEIGHT, ware->get_color(), false);
				// goods name
				display_proportional_clip_rgb(offset.x + GOODS_SYMBOL_CELL_WIDTH * 2 - 2, offset.y + yoff + LINESPACE * input_cnt, translator::translate(ware->get_name()), ALIGN_LEFT, SYSCOL_TEXT, true);
				input_cnt++;
			}

			//output
			if (active_product.is_contained(ware) || inactive_product.is_contained(ware)) {
				// category symbol
				display_color_img(ware->get_catg_symbol(), offset.x + xoff, offset.y + yoff + LINESPACE * output_cnt + FIXED_SYMBOL_YOFF, 0, false, false);
				// goods color
				display_colorbox_with_tooltip(offset.x + xoff + GOODS_SYMBOL_CELL_WIDTH, offset.y + yoff + LINESPACE * output_cnt + GOODS_COLOR_BOX_YOFF, GOODS_COLOR_BOX_HEIGHT, GOODS_COLOR_BOX_HEIGHT, ware->get_color(), false);
				// goods name
				PIXVAL text_color;
				display_proportional_clip_rgb(offset.x + xoff + GOODS_SYMBOL_CELL_WIDTH * 2 - 2, offset.y + yoff + LINESPACE * output_cnt, translator::translate(ware->get_name()), ALIGN_LEFT, text_color = active_product.is_contained(ware) ? SYSCOL_TEXT : SYSCOL_TEXT_WEAK, true);
				output_cnt++;
			}
		}

		if (required_material.empty()) {
			display_proportional_clip_rgb(offset.x + D_MARGIN_LEFT, offset.y + yoff, translator::translate("keine"), ALIGN_LEFT, color_idx_to_rgb(MN_GREY0), true);
		}
		if (active_product.empty() && inactive_product.empty()) {
			display_proportional_clip_rgb(offset.x + xoff + D_MARGIN_LEFT, offset.y + yoff, translator::translate("keine"), ALIGN_LEFT, color_idx_to_rgb(MN_GREY0), true);
		}
		yoff += LINESPACE * max(input_cnt, output_cnt) + 1;
	}

	set_size(scr_size(400, yoff - pos.y));
}


bool gui_halt_nearby_factory_info_t::infowin_event(const event_t * ev)
{
	const unsigned int line = (ev->click_pos.y) / (LINESPACE + 1);
	line_selected = 0xFFFFFFFFu;
	if (line >= halt->get_fab_list().get_count()) {
		return false;
	}

	fabrik_t * fab = halt->get_fab_list().at(line);
	const koord3d fab_pos = fab->get_pos();

	if (!fab) {
		welt->get_viewport()->change_world_position(fab_pos);
		return false;
	}

	if (IS_LEFTRELEASE(ev)) {
		if (ev->click_pos.x > 0 && ev->click_pos.x < 15) {
			welt->get_viewport()->change_world_position(fab_pos);
		}
		else {
			fab->show_info();
		}
	}
	else if (IS_RIGHTRELEASE(ev)) {
		welt->get_viewport()->change_world_position(fab_pos);
	}
	return false;
}


gui_halt_service_info_t::gui_halt_service_info_t(halthandle_t halt)
	: scrolly(&container)
{
	if (halt.is_bound()) {
		init(halt);
	}
}

void gui_halt_service_info_t::init(halthandle_t halt)
{
	this->halt = halt;
	cached_line_count = 0xFFFFFFFFul;
	cached_convoy_count = 0xFFFFFFFFul;

	update_connections();
}

void gui_halt_service_info_t::draw(scr_coord offset)
{

	update_connections();

	scrolly.set_size(scrolly.get_size());

	gui_aligned_container_t::draw(offset);
}

void gui_halt_service_info_t::update_connections()
{
	if (!halt.is_bound()) {
		// first call, or invalid handle
		remove_all();
		return;
	}

	if (display_mode!=old_mode) {
		old_mode=display_mode;
	}
	else if (halt->registered_lines.get_count() == cached_line_count && halt->registered_convoys.get_count() == cached_convoy_count) {
		// all current, so do nothing
		return;
	}

	// update connections from here
	remove_all();

	set_table_layout(1, 0);
	set_margin(scr_size(D_MARGIN_LEFT, D_V_SPACE), scr_size(D_MARGIN_RIGHT, D_V_SPACE));

	// add lines that serve this stop
	new_component<gui_heading_t>("Lines serving this stop", color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_dark), color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_bright), 2);
	add_table(4,0)->set_spacing(scr_size(D_H_SPACE, 2));
	if (halt->registered_lines.empty()) {
		insert_show_nothing();
	}
	else {
		for (uint8 lt = 1; lt < simline_t::MAX_LINE_TYPE; lt++) {
			uint waytype_line_cnt = 0;
			for (uint32 i = 0; i < halt->registered_lines.get_count(); i++) {
				const linehandle_t line = halt->registered_lines[i];
				if (line->get_linetype() != lt) {
					continue;
				}
				// Linetype if it is the first
				if (!waytype_line_cnt) {
					new_component_span<gui_empty_t>(3); new_component<gui_margin_t>(0, D_V_SPACE);

					new_component<gui_waytype_image_box_t>(simline_t::linetype_to_waytype(line->get_linetype()));
					new_component_span<gui_label_t>(translator::translate(line->get_linetype_name()),3);

				}

				// Line buttons only if owner ...
				new_component<gui_line_button_t>(line);

				// Line labels with color of player
				new_component<gui_line_label_t>(line);
				new_component<gui_empty_t>();

				switch (display_mode)
				{
					case 1:
						new_component<gui_line_handle_catg_img_t>(line);
						break;
					case 2:
						add_table(4,1);
						{
							const halthandle_t origin_halt = line->get_schedule()->get_origin_halt(line->get_owner());
							const halthandle_t destination_halt = line->get_schedule()->get_destination_halt(line->get_owner());
							/*
							if ( origin_halt.is_bound() ) {
								const bool is_interchange = (origin_halt.get_rep()->registered_lines.get_count() + origin_halt.get_rep()->registered_convoys.get_count()) > 1;
								new_component<gui_schedule_entry_number_t>(-1, origin_halt.get_rep()->get_owner()->get_player_color1(),
									is_interchange ? gui_schedule_entry_number_t::number_style::interchange : gui_schedule_entry_number_t::number_style::halt,
									scr_size(LINESPACE+4, LINESPACE),
									origin_halt.get_rep()->get_basis_pos3d()
									);
							}
							*/
							gui_label_buf_t *lb = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::left);
							if (origin_halt.is_bound()) {
								lb->buf().printf("%s", origin_halt->get_name());
							}
							lb->update();

							const PIXVAL line_color = line->get_line_color_index() > 253 ? color_idx_to_rgb(line->get_owner()->get_player_color1()+3) : line->get_line_color();
							new_component<gui_vehicle_bar_t>(line_color, scr_size(LINESPACE*3, LINEASCENT-4))->set_flags(
								line->get_schedule()->is_mirrored() ? vehicle_desc_t::can_be_head | vehicle_desc_t::can_be_tail : 0, vehicle_desc_t::can_be_head | vehicle_desc_t::can_be_tail, 3);

							lb = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::left);
							if (destination_halt.is_bound() && origin_halt!=destination_halt) {
								lb->buf().printf("%s", destination_halt->get_name());
							}
							lb->update();

							lb = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::left);
							line->get_travel_distance();
							lb->buf().printf(" %.1fkm ", (float)(line->get_travel_distance()*world()->get_settings().get_meters_per_tile() / 1000.0));
							lb->update();
						}
						end_table();
						break;
					case 0:
					default:
						add_table(4,1);
						{
							image_id schedule_symbol = skinverwaltung_t::service_frequency ? skinverwaltung_t::service_frequency->get_image_id(0):IMG_EMPTY;
							PIXVAL time_txtcol=SYSCOL_TEXT;
							if (line->get_state() & simline_t::line_has_stuck_convoy) {
								// has stucked convoy
								time_txtcol = color_idx_to_rgb(COL_DANGER);
								if (skinverwaltung_t::pax_evaluation_icons) schedule_symbol = skinverwaltung_t::pax_evaluation_icons->get_image_id(4);
							}
							else if (line->get_state() & simline_t::line_missing_scheduled_slots) {
								time_txtcol = color_idx_to_rgb(COL_DARK_TURQUOISE); // FIXME for dark theme
								if(skinverwaltung_t::missing_scheduled_slot) schedule_symbol = skinverwaltung_t::missing_scheduled_slot->get_image_id(0);
							}
							new_component<gui_image_t>(schedule_symbol, 0, ALIGN_CENTER_V, true);

							const sint64 service_frequency = line->get_service_frequency();
							gui_label_buf_t *lb_frequency = new_component<gui_label_buf_t>(time_txtcol, gui_label_t::right);
							if (service_frequency) {
								char as_clock[32];
								world()->sprintf_ticks(as_clock, sizeof(as_clock), service_frequency);
								lb_frequency->buf().printf(" %s", as_clock);
							}
							else {
								lb_frequency->buf().append("--:--:--");
								lb_frequency->set_color(COL_INACTIVE);
							}
							lb_frequency->update();
							lb_frequency->set_fixed_width( D_TIME_6_DIGITS_WIDTH );

							// convoy count
							gui_label_buf_t *lb_convoy_count = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
							lb_convoy_count->buf().append("");
							if (line->get_convoys().get_count() == 1) {
								lb_convoy_count->buf().append(translator::translate("1 convoi"));
							}
							else if(line->get_convoys().get_count()) {
								lb_convoy_count->buf().printf(translator::translate("%d convois"), line->get_convoys().get_count());
							}
							else {
								lb_convoy_count->buf().append(translator::translate("no convois")); // error
							}
							lb_convoy_count->set_color(line->has_overcrowded() ? color_idx_to_rgb(COL_DARK_PURPLE) : SYSCOL_TEXT);
							lb_convoy_count->update();
							new_component<gui_fill_t>();
						}
						end_table();
						break;
				}

				waytype_line_cnt++;
			}
		}
	}
	end_table();

	// add lineless convoys which serve this stop
	new_component<gui_margin_t>(0, D_V_SPACE);
	new_component<gui_heading_t>("Lineless convoys serving this stop", color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_dark), color_idx_to_rgb(halt->get_owner()->get_player_color1()+env_t::gui_player_color_bright), 2);
	add_table(4, 0)->set_spacing(scr_size(D_H_SPACE, 2));
	if (halt->registered_convoys.empty()) {
		insert_show_nothing();
	}
	else {
		for (uint8 lt = 1; lt < simline_t::MAX_LINE_TYPE; lt++) {
			uint lineless_convoy_cnt = 0;
			for (uint32 i = 0; i < halt->registered_convoys.get_count(); ++i) {
				const convoihandle_t cnv = halt->registered_convoys[i];
				if (cnv->get_schedule()->get_type() != lt) {
					continue;
				}
				// Linetype if it is the first
				if (!lineless_convoy_cnt) {
					new_component_span<gui_empty_t>(3); new_component<gui_margin_t>(0, D_V_SPACE);

					new_component<gui_waytype_image_box_t>(cnv->get_schedule()->get_waytype());
					new_component_span<gui_label_t>(translator::translate(cnv->get_schedule()->get_schedule_type_name()),3);
				}

				// Convoy buttons
				new_component<gui_convoi_button_t>(cnv);

				// Convoy labels with color of player
				gui_label_buf_t *lb = new_component<gui_label_buf_t>(PLAYER_FLAG | color_idx_to_rgb(cnv->get_owner()->get_player_color1() + env_t::gui_player_color_dark));
				lb->buf().append(cnv->get_name());
				lb->update();

				new_component<gui_empty_t>();

				switch (display_mode)
				{
					case 1:
						new_component<gui_convoy_handle_catg_img_t>(cnv);
						break;
					case 2:
						add_table(4, 1);
						{
							const halthandle_t origin_halt = cnv->get_schedule()->get_origin_halt(cnv->get_owner());
							const halthandle_t destination_halt = cnv->get_schedule()->get_destination_halt(cnv->get_owner());
							gui_label_buf_t *lb = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::left);
							if (origin_halt.is_bound()) {
								lb->buf().printf("%s", origin_halt->get_name());
							}
							lb->update();

							const PIXVAL line_color = color_idx_to_rgb(cnv->get_owner()->get_player_color1() + 3);
							new_component<gui_vehicle_bar_t>(line_color, scr_size(LINESPACE * 3, LINEASCENT - 4))->set_flags(
								cnv->get_schedule()->is_mirrored() ? vehicle_desc_t::can_be_head | vehicle_desc_t::can_be_tail : 0, vehicle_desc_t::can_be_head | vehicle_desc_t::can_be_tail, 3);

							lb = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::left);
							if (destination_halt.is_bound() && origin_halt != destination_halt) {
								lb->buf().printf("%s", destination_halt->get_name());
							}
							lb->update();

							lb = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::left);
							cnv->get_schedule()->get_travel_distance();
							lb->buf().printf(" %.1fkm ", (float)(cnv->get_schedule()->get_travel_distance()*world()->get_settings().get_meters_per_tile() / 1000.0));
							lb->update();
						}
						end_table();
						break;
					case 0:
					default:
						add_table(3,1);
						{
							image_id schedule_symbol = skinverwaltung_t::service_frequency ? skinverwaltung_t::service_frequency->get_image_id(0) : IMG_EMPTY;
							PIXVAL time_txtcol = SYSCOL_TEXT;
							if (cnv->get_state() == convoi_t::NO_ROUTE || cnv->get_state() == convoi_t::NO_ROUTE_TOO_COMPLEX || cnv->get_state() == convoi_t::OUT_OF_RANGE) {
								// convoy is stuck
								time_txtcol = color_idx_to_rgb(COL_DANGER);
								if (skinverwaltung_t::pax_evaluation_icons) schedule_symbol = skinverwaltung_t::pax_evaluation_icons->get_image_id(4);
							}
							new_component<gui_image_t>(schedule_symbol, 0, ALIGN_CENTER_V, true);

							const sint64 average_round_trip_time = cnv->get_average_round_trip_time();
							gui_label_buf_t *lb_triptime = new_component<gui_label_buf_t>(time_txtcol,gui_label_t::right);
							if (average_round_trip_time) {
								char as_clock[32];
								world()->sprintf_ticks(as_clock, sizeof(as_clock), average_round_trip_time);
								lb_triptime->buf().printf(" %s", as_clock);
							}
							else {
								lb_triptime->buf().append("--:--:--");
								lb_triptime->set_color(COL_INACTIVE);
							}
							lb_triptime->update();
							lb_triptime->set_fixed_width( D_TIME_6_DIGITS_WIDTH );

							new_component<gui_empty_t>();
						}
						end_table();
						break;
				}

				lineless_convoy_cnt++;
			}
		}
	}
	end_table();
	new_component<gui_margin_t>(0, D_MARGIN_BOTTOM);

	// ok, we have now this counter for pending updates
	cached_line_count = halt->registered_lines.get_count();
	cached_convoy_count = halt->registered_convoys.get_count();

	set_size(get_min_size());
}


class RelativeDistanceOrdering
{
private:
	const koord m_origin;

public:
	RelativeDistanceOrdering(const koord& origin)
		: m_origin(origin)
	{ /* nothing */
	}

	/// @returns true if @p a is closer to the origin than @p b, otherwise false.
	bool operator()(const halthandle_t &a, const halthandle_t &b) const
	{
		if (!a.is_bound() || !b.is_bound())
		{
			return false;
		}
		return koord_distance(m_origin, a->get_basis_pos()) < koord_distance(m_origin, b->get_basis_pos());
	}
};


class loose_recipient_scrollitem_t : public gui_scrolled_list_t::const_text_scrollitem_t
{
	plainstring text;

public:
	loose_recipient_scrollitem_t(plainstring const &text_) :
		gui_scrolled_list_t::const_text_scrollitem_t("", SYSCOL_TEXT),
		text(text_)
	{
		set_text_pointer(text);
	}
};


gui_halt_loose_vehicles_t::gui_halt_loose_vehicles_t(halthandle_t halt)
{
	cached_signature = 0xFFFFFFFFul;
	set_table_layout(1, 0);
	set_margin(scr_size(D_MARGIN_LEFT, D_V_SPACE), scr_size(D_MARGIN_RIGHT, D_V_SPACE));
	set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	new_component<gui_label_t>("Select loose wagons, choose their collecting service, then apply the recipient.");
	bt_select_all.init(button_t::roundbox, "Select all loose wagons");
	bt_select_all.add_listener(this);
	add_component(&bt_select_all);
	recipient_selector.add_listener(this);
	add_component(&recipient_selector);
	bt_apply_recipient.init(button_t::roundbox, "Apply recipient to selected wagons");
	bt_apply_recipient.add_listener(this);
	add_component(&bt_apply_recipient);
	add_component(&vehicle_rows);
	if (halt.is_bound())
	{
		init(halt);
	}
}

void gui_halt_loose_vehicles_t::init(halthandle_t halt)
{
	this->halt = halt;
	cached_signature = 0xFFFFFFFFul;
	update_vehicles();
}

void gui_halt_loose_vehicles_t::draw(scr_coord offset)
{
	update_vehicles();
	gui_aligned_container_t::draw(offset);
}

void gui_halt_loose_vehicles_t::update_vehicles()
{
	if (!halt.is_bound())
	{
		vehicle_rows.remove_all();
		vehicle_refs.clear();
		vehicle_selectors.clear();
		bt_select_all.disable();
		bt_apply_recipient.disable();
		return;
	}

	// Keep convoy handles and indices; no vehicle pointer is retained by the UI.
	uint32 signature = 0;
	for (auto cnv : halt->get_laid_over())
	{
		if (!cnv.is_bound())
		{
			continue;
		}
		for (uint16 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *v = cnv->get_vehicle((uint8)i);
			if (!v)
			{
				continue;
			}
			signature = signature * 33u + cnv.get_id() + i;
			signature = signature * 33u + v->get_total_cargo();
			signature = signature * 33u + v->get_loose_recipient_id();
			signature = signature * 33u + (v->get_loose_recipient_is_convoy() ? 1u : 0u)
				+ (v->get_loose_recipient_is_same() ? 2u : 0u) + (v->is_loose_recipient_any() ? 4u : 0u);
		}
	}
	if (signature == cached_signature)
	{
		return;
	}
	cached_signature = signature;

	recipient_choice_t old_choice = { 0, 0 };
	const sint32 old_selection = recipient_selector.get_selection();
	if (old_selection >= 0 && (uint32)old_selection < recipient_choices.get_count())
	{
		old_choice = recipient_choices[old_selection];
	}
	recipient_selector.clear_elements();
	recipient_choices.clear();
	recipient_choice_t choice = { 0, 0 };
	recipient_selector.new_component<loose_recipient_scrollitem_t>(translator::translate("Same service that released the wagon"));
	recipient_choices.append(choice);
	choice.kind = 1;
	recipient_selector.new_component<loose_recipient_scrollitem_t>(translator::translate("Any service"));
	recipient_choices.append(choice);
	for (auto cnv : halt->registered_convoys)
	{
		if (!cnv.is_bound())
		{
			continue;
		}
		cbuffer_t label;
		label.printf("%s: %s", translator::translate("Consist"), cnv->get_name());
		recipient_selector.new_component<loose_recipient_scrollitem_t>((const char *)label);
		choice.kind = 3;
		choice.id = cnv.get_id();
		recipient_choices.append(choice);
	}
	for (auto line : halt->registered_lines)
	{
		if (!line.is_bound())
		{
			continue;
		}
		cbuffer_t label;
		label.printf("%s: %s", translator::translate("Line"), line->get_name());
		recipient_selector.new_component<loose_recipient_scrollitem_t>((const char *)label);
		choice.kind = 2;
		choice.id = line.get_id();
		recipient_choices.append(choice);
	}
	sint32 selected_choice = 0;
	for (uint32 i = 0; i < recipient_choices.get_count(); i++)
	{
		if (recipient_choices[i].kind == old_choice.kind && recipient_choices[i].id == old_choice.id)
		{
			selected_choice = (sint32)i;
			break;
		}
	}
	recipient_selector.set_selection(selected_choice);

	vehicle_rows.remove_all();
	vehicle_rows.set_table_layout(4, 0);
	vehicle_rows.set_spacing(scr_size(D_H_SPACE, 2));
	vehicle_refs.clear();
	vehicle_selectors.clear();
	vehicle_rows.new_component<gui_label_t>(translator::translate("Selected"), SYSCOL_TEXT_UNUSED, gui_label_t::left);
	vehicle_rows.new_component<gui_label_t>(translator::translate("Vehicle"), SYSCOL_TEXT_UNUSED, gui_label_t::left);
	vehicle_rows.new_component<gui_label_t>(translator::translate("Owner"), SYSCOL_TEXT_UNUSED, gui_label_t::left);
	vehicle_rows.new_component<gui_label_t>(translator::translate("State and collecting service"), SYSCOL_TEXT_UNUSED, gui_label_t::left);

	bool have_vehicle = false;
	for (auto cnv : halt->get_laid_over())
	{
		if (!cnv.is_bound())
		{
			continue;
		}
		for (uint16 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *v = cnv->get_vehicle((uint8)i);
			if (!v)
			{
				continue;
			}
			have_vehicle = true;
			loose_vehicle_ref_t ref = { cnv, i };
			vehicle_refs.append(ref);
			button_t *selector = vehicle_rows.new_component<button_t>();
			selector->init(button_t::square_automatic, "");
			selector->set_tooltip(translator::translate("Select this loose wagon"));
			selector->add_listener(this);
			vehicle_selectors.append(selector);
			if (!player_t::check_owner(v->get_owner(), world()->get_active_player()))
			{
				selector->disable();
			}

			gui_label_buf_t *lb_name = vehicle_rows.new_component<gui_label_buf_t>();
			lb_name->buf().printf("%s", translator::translate(v->get_desc()->get_name()));
			if (v->get_is_mothballed())
			{
				lb_name->buf().printf(" (%s)", translator::translate("mothballed"));
			}
			lb_name->update();
			player_t *owner = v->get_owner();
			gui_label_buf_t *lb_owner = vehicle_rows.new_component<gui_label_buf_t>();
			lb_owner->buf().printf("%s", owner ? owner->get_name() : translator::translate("Unowned"));
			lb_owner->update();
			lb_owner->set_color(owner ? color_idx_to_rgb(owner->get_player_color1() + env_t::gui_player_color_bright) : SYSCOL_TEXT);

			gui_label_buf_t *lb_state = vehicle_rows.new_component<gui_label_buf_t>();
			lb_state->buf().append(translator::translate(v->get_total_cargo() > 0 ? "Waiting loaded" : (v->get_is_mothballed() ? "Mothballed" : "Waiting empty")));
			lb_state->buf().append("; ");
			if (v->is_loose_recipient_any())
			{
				lb_state->buf().append(translator::translate("Any service"));
			}
			else
			{
				const uint16 recipient_id = v->get_loose_recipient_id();
				bool named = false;
				if (v->get_loose_recipient_is_convoy())
				{
					convoihandle_t recipient;
					recipient.set_id(recipient_id);
					if (recipient.is_bound())
					{
						lb_state->buf().printf("%s: %s", translator::translate("Consist"), recipient->get_name());
						named = true;
					}
				}
				else
				{
					linehandle_t recipient;
					recipient.set_id(recipient_id);
					if (recipient.is_bound())
					{
						lb_state->buf().printf("%s: %s", translator::translate("Line"), recipient->get_name());
						named = true;
					}
				}
				lb_state->buf().append(named ? "" : translator::translate("Recipient no longer exists"));
				if (v->get_loose_recipient_is_same())
				{
					lb_state->buf().printf(" (%s)", translator::translate("Same as releasing service"));
				}
			}
			lb_state->update();
		}
	}
	if (!have_vehicle)
	{
		vehicle_rows.new_component<gui_label_t>(translator::translate("None"), SYSCOL_TEXT_INACTIVE);
		for (uint8 i = 0; i < 3; i++)
		{
			vehicle_rows.new_component<gui_empty_t>();
		}
	}
	vehicle_rows.set_size(vehicle_rows.get_min_size());
	bt_select_all.enable(have_vehicle);
	bt_apply_recipient.enable(have_vehicle);
}

void gui_halt_loose_vehicles_t::apply_recipient()
{
	const sint32 selection = recipient_selector.get_selection();
	if (selection < 0 || (uint32)selection >= recipient_choices.get_count())
	{
		return;
	}
	const recipient_choice_t choice = recipient_choices[selection];
	for (sint32 i = 0; i < min((sint32)vehicle_selectors.get_count(), (sint32)vehicle_refs.get_count()); i++)
	{
		if (!vehicle_selectors[i]->pressed)
		{
			continue;
		}
		const loose_vehicle_ref_t ref = vehicle_refs[i];
		if (!ref.convoy.is_bound() || ref.index >= ref.convoy->get_vehicle_count()
			|| ref.convoy->get_state() != convoi_t::LAYOVER)
		{
			continue;
		}
		vehicle_t *const v = ref.convoy->get_vehicle((uint8)ref.index);
		uint16 recipient_id = v->get_loose_recipient_id();
		uint8 flags = v->get_loose_recipient_is_convoy() ? vehicle_t::loose_recipient_is_convoy : 0;
		if (choice.kind == 0)
		{
			flags |= vehicle_t::loose_recipient_is_same;
		}
		else if (choice.kind == 1)
		{
			flags |= vehicle_t::loose_recipient_is_any;
		}
		else
		{
			recipient_id = choice.id;
			flags = choice.kind == 3 ? vehicle_t::loose_recipient_is_convoy : 0;
		}
		cbuffer_t extra;
		extra.printf("%u,%u,%u", (unsigned int)ref.index, (unsigned int)recipient_id, (unsigned int)flags);
		ref.convoy->call_convoi_tool('r', extra);
	}
	cached_signature = 0xFFFFFFFFul;
}

bool gui_halt_loose_vehicles_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	if (comp == &bt_apply_recipient)
	{
		apply_recipient();
	}
	else if (comp == &bt_select_all)
	{
		for (auto selector : vehicle_selectors)
		{
			if (selector->enabled())
			{
				selector->pressed = true;
			}
		}
	}
	return true;
}


gui_halt_route_info_t::gui_halt_route_info_t(const halthandle_t & halt, uint8 catg_index, bool station_mode)
{
	this->halt = halt;
	station_display_mode = station_mode;
	build_halt_list(catg_index, selected_class, station_display_mode);
	line_selected = 0xFFFFFFFFu;
}


void gui_halt_route_info_t::build_halt_list(uint8 catg_index, uint8 g_class, bool station_mode)
{
	halt_list.clear();
	station_display_mode = station_mode;
	if (!halt.is_bound() ||
		(!station_display_mode && (!halt->is_enabled(catg_index) || catg_index == goods_manager_t::INDEX_NONE || catg_index >= goods_manager_t::get_max_catg_index()))) {
		return;
	}

	if (station_display_mode) {
		// all connected stations
		for (uint8 i = 0; i < goods_manager_t::get_max_catg_index(); i++) {
			haltestelle_t::connexions_map *connexions = halt->get_connexions(i, goods_manager_t::get_classes_catg_index(i) - 1);
			if (!connexions->empty()) {
				for (const haltestelle_t::connexion &cnx : *connexions) {
					halthandle_t a_halt;
					a_halt.set_id(cnx.halt_id);
					if (a_halt.is_bound()) {
						halt_list.insert_unique_ordered(a_halt, RelativeDistanceOrdering(halt->get_basis_pos()));
					}
				}
			}
		}
	}
	else{
		selected_route_catg_index = catg_index;
		if (catg_index != goods_manager_t::INDEX_PAS && catg_index != goods_manager_t::INDEX_MAIL) {
			selected_class = 0;
		}
		else if (g_class == 255) {
			// initialize for passengers and mail
			// Set the most higher wealth class by default. Because the higher class can choose the route of all classes
			selected_class = goods_manager_t::get_info_catg_index(catg_index)->get_number_of_classes() - 1;
		}
		else {
			selected_class = g_class;
		}


		haltestelle_t::connexions_map *connexions = halt->get_connexions(selected_route_catg_index, selected_class);
		if (!connexions->empty()) {
			for (const haltestelle_t::connexion &cnx : *connexions) {
				halthandle_t a_halt;
				a_halt.set_id(cnx.halt_id);
				if (a_halt.is_bound()) {
					halt_list.insert_unique_ordered(a_halt, RelativeDistanceOrdering(halt->get_basis_pos()));
				}
			}
		}
	}
	halt_list.resize(halt_list.get_count());
}


bool gui_halt_route_info_t::infowin_event(const event_t * ev)
{
	halthandle_t destination;
	if (station_display_mode) {
		// Each destination occupies its name row followed by one row per category
		// with a connexion, matching the layout of draw_list_by_dest().
		scr_coord_val y = 0;
		for (const halthandle_t& dest : halt_list) {
			y += D_V_SPACE;
			if (ev->click_pos.y < y + LINESPACE) {
				destination = dest;
				break;
			}
			y += LINESPACE;
			for (uint8 i = 0; i < goods_manager_t::get_max_catg_index(); i++) {
				if (halt->get_connexions(i, goods_manager_t::get_classes_catg_index(i) - 1)->get(dest) != NULL) {
					y += LINESPACE;
				}
			}
			y += D_V_SPACE;
		}
	}
	else {
		const uint32 line = (uint32)ev->click_pos.y / (LINESPACE + 1);
		if (line < halt_list.get_count()) {
			destination = halt_list[line];
		}
	}
	line_selected = 0xFFFFFFFFu;
	if (!destination.is_bound()) {
		return false;
	}

	const koord3d halt_pos = destination->get_basis_pos3d();
	if (IS_LEFTRELEASE(ev)) {
		if (!station_display_mode) {
			const scr_coord_val route_button_x = get_route_button_x();
			if (ev->click_pos.x >= route_button_x && ev->click_pos.x < route_button_x + GOODS_SYMBOL_CELL_WIDTH) {
				if (halt->get_connexions(selected_route_catg_index, selected_class)->get(destination) != NULL) {
					create_win({ -1, -1 }, new gui_halt_route_detail_t(halt, destination, selected_route_catg_index, selected_class), w_info,
						magic_halt_route_detail + (((ptrdiff_t)halt.get_id() << 16) | destination.get_id()));
				}
				return false;
			}
		}
		if (ev->click_pos.x > 0 && ev->click_pos.x < 15) {
			welt->get_viewport()->change_world_position(halt_pos);
		}
		else if (IS_SHIFT_PRESSED(ev)) {
			destination->show_detail();
		}
		else {
			destination->show_info();
		}
	}
	else if (IS_RIGHTRELEASE(ev)) {
		welt->get_viewport()->change_world_position(halt_pos);
	}
	return false;
}


void gui_halt_route_info_t::recalc_size()
{
	if (size==scr_size(0,0)) {
		const scr_coord_val y_size = halt_list.get_count() ? halt_list.get_count() * (LINESPACE + 1) + D_MARGIN_BOTTOM : LINESPACE*2;
		set_size(scr_size(400, y_size));
	}
	else {
		set_size(size);
	}
}


void gui_halt_route_info_t::draw(scr_coord offset)
{
	build_halt_list(selected_route_catg_index, selected_class, station_display_mode);

	if (station_display_mode) {
		draw_list_by_dest(offset);
	}
	else {
		draw_list_by_catg(offset);
	}
}

void gui_halt_route_info_t::draw_list_by_dest(scr_coord offset)
{
	static cbuffer_t buf;
	int xoff = 0;
	int yoff = 0;
	int max_x = D_DEFAULT_WIDTH;

	FOR(const vector_tpl<halthandle_t>, const dest, halt_list) {
		xoff = D_POS_BUTTON_WIDTH + D_H_SPACE;
		yoff += D_V_SPACE;

		// [distance]
		buf.clear();
		const double km_to_halt = welt->tiles_to_km(shortest_distance(halt->get_next_pos(dest->get_basis_pos()), dest->get_next_pos(halt->get_basis_pos())));

		if (km_to_halt < 1000.0) {
			buf.printf("%.2fkm", km_to_halt);
		}
		else if (km_to_halt < 10000.0) {
			buf.printf("%.1fkm", km_to_halt);
		}
		else {
			buf.printf("%ukm", (uint)km_to_halt);
		}
		xoff += proportional_string_width("000.00km");
		display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, buf, ALIGN_RIGHT, SYSCOL_TEXT, true);
		xoff += D_H_SPACE;

		// [stop name]
		display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, dest->get_name(), ALIGN_LEFT, color_idx_to_rgb(dest->get_owner()->get_player_color1()+env_t::gui_player_color_dark), true);

		//TODO: set pos button here

		if (win_get_magic(magic_halt_info + dest.get_id())) {
			display_blend_wh_rgb(offset.x, offset.y + yoff, D_DEFAULT_WIDTH, LINESPACE, SYSCOL_TEXT, 20);
		}

		yoff += LINESPACE;

		for (uint8 i = 0; i < goods_manager_t::get_max_catg_index(); i++) {
			haltestelle_t::connexion* cnx = halt->get_connexions(i, goods_manager_t::get_classes_catg_index(i) - 1)->get(dest);
			if (cnx) {
				const bool is_walking = halt->is_within_walking_distance_of(dest) && !cnx->best_convoy.is_bound() && !cnx->best_line.is_bound();
				uint16 catg_xoff = GOODS_SYMBOL_CELL_WIDTH;
				// [goods catgory]
				const goods_desc_t* info = goods_manager_t::get_info_catg_index(i);
				display_color_img(info->get_catg_symbol(), offset.x + xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false);
				display_proportional_clip_rgb(offset.x + xoff + catg_xoff, offset.y + yoff, translator::translate(info->get_catg_name()), ALIGN_LEFT, SYSCOL_TEXT, true);
				// [travel time]
				catg_xoff += D_BUTTON_WIDTH;
				buf.clear();
				char travelling_time_as_clock[32];
				const uint32 journey_time = cnx->journey_time;
				welt->sprintf_time_tenths(travelling_time_as_clock, sizeof(travelling_time_as_clock), journey_time);

				if(const skin_desc_t* icon = is_walking ? skinverwaltung_t::on_foot : skinverwaltung_t::travel_time) {
					buf.printf("%5s", travelling_time_as_clock);
					display_color_img_with_tooltip(icon->get_image_id(0),offset.x + xoff + catg_xoff,offset.y + yoff + FIXED_SYMBOL_YOFF,0, false, false,translator::translate(is_walking ? "Walking time" : "Travel time and travel speed"));
					catg_xoff += GOODS_SYMBOL_CELL_WIDTH;
				} else {
					buf.printf(translator::translate(is_walking ? "%s mins. walking" : "%s mins. travelling"), travelling_time_as_clock);
					buf.append(", ");
				}
				const scr_coord_val travel_x = offset.x + xoff + catg_xoff;
				const scr_coord_val travel_w = display_proportional_clip_rgb(travel_x, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT, true);
				catg_xoff += travel_w;
				set_text_tooltip(travel_x, offset.y + yoff, travel_w,
					translator::translate(is_walking ? "Time spent walking" : "Time spent in transit"));

				// [average speed]
				buf.clear();
				buf.printf(" (%2ukm/h) ", journey_time ? kmh_from_meters_and_tenths((int)(km_to_halt * 1000), journey_time) : 0);
				catg_xoff += display_proportional_clip_rgb(offset.x + xoff + catg_xoff, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT_WEAK, true);

				// [waiting time]
				buf.clear();
				if (!is_walking) {
					if (skinverwaltung_t::waiting_time) {
						display_color_img_with_tooltip(skinverwaltung_t::waiting_time->get_image_id(0), offset.x + xoff + catg_xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false, translator::translate("Route average waiting time and speed evaluation"));
						catg_xoff += GOODS_SYMBOL_CELL_WIDTH;
					}
					const uint32 waiting_time = cnx->waiting_time;
					if (waiting_time > 0) {
						char waiting_time_as_clock[32];
						welt->sprintf_time_tenths(waiting_time_as_clock, sizeof(waiting_time_as_clock), waiting_time);
						if (!skinverwaltung_t::waiting_time) {
							buf.printf(translator::translate("%s mins. waiting"), waiting_time_as_clock);
						}
						else {
							buf.printf("%5s", waiting_time_as_clock);
						}
					}
					else {
						if (skinverwaltung_t::waiting_time) {
							buf.append("--:--");
						}
						else {
							buf.append(translator::translate("waiting time unknown"));
						}
					}
					const scr_coord_val wait_x = offset.x + xoff + catg_xoff;
					const scr_coord_val wait_w = display_proportional_clip_rgb(wait_x, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT, true);
					catg_xoff += wait_w;
					set_text_tooltip(wait_x, offset.y + yoff, wait_w,
						translator::translate(waiting_time > 0 ? "Average time spent waiting for this route" : "No waiting time data for this route"));

					// [average schedule speed]
					buf.clear();
					buf.printf(" (%2ukm/h) ", journey_time+waiting_time ? kmh_from_meters_and_tenths((int)(km_to_halt * 1000), journey_time + waiting_time) : 0);
					catg_xoff += display_proportional_clip_rgb(offset.x + xoff + catg_xoff, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT_WEAK, true);

					const uint32 actual_total = cnx->journey_time + cnx->waiting_time + cnx->transfer_time;
					char actual_time_as_clock[32];
					welt->sprintf_time_tenths(actual_time_as_clock, sizeof(actual_time_as_clock), actual_total);

					catg_xoff += D_H_SPACE;
					buf.clear();
					buf.printf("%s", actual_time_as_clock);
					const scr_coord_val actual_total_x = offset.x + xoff + catg_xoff;
					const scr_coord_val actual_total_w = display_proportional_clip_rgb(actual_total_x, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT, true);
					catg_xoff += actual_total_w;

					set_text_tooltip(actual_total_x, offset.y + yoff, actual_total_w,
						translator::translate("Total journey time: travel + waiting + transfer"));

					if (welt->get_settings().comfort_routing && cnx->comfort_cost > 0)
					{
						const uint32 adjusted_total = actual_total + cnx->comfort_cost;
						char adjusted_time_as_clock[32];
						welt->sprintf_time_tenths(adjusted_time_as_clock, sizeof(adjusted_time_as_clock), adjusted_total);

						buf.clear();
						buf.printf(" (");
						catg_xoff += display_proportional_clip_rgb(offset.x + xoff + catg_xoff, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT, true);
						if (skinverwaltung_t::comfort)
						{
							display_color_img_with_tooltip(skinverwaltung_t::comfort->get_image_id(0), offset.x + xoff + catg_xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false, translator::translate("Comfort-adjusted time"));
							catg_xoff += GOODS_SYMBOL_CELL_WIDTH;
						}
						buf.clear();
						buf.printf("%s)", adjusted_time_as_clock);
						catg_xoff += display_proportional_clip_rgb(offset.x + xoff + catg_xoff, offset.y + yoff, buf, ALIGN_LEFT, color_idx_to_rgb(COL_DARK_BLUE), true);
					}
					max_x = max(max_x, catg_xoff);
				}
#ifdef DEBUG
				// Who offers the best service?
				{
					// [best line]
					buf.clear();
					player_t *victor = NULL;
					linehandle_t preferred_line = halt->get_preferred_line(dest, i, goods_manager_t::get_classes_catg_index(i) - 1);
					if (preferred_line.is_bound()) {
						buf.printf(translator::translate(" DBG: Preferred line : %s"), preferred_line->get_name());
						victor = preferred_line->get_owner();
					}
					else {
						convoihandle_t preferred_convoy = halt->get_preferred_convoy(dest, i, goods_manager_t::get_classes_catg_index(i) - 1);
						if (preferred_convoy.is_bound()) {
							buf.printf(translator::translate("  DBG: Preferred convoy : %s"), preferred_convoy->get_name());
							victor = preferred_convoy->get_owner();
						}
						else if(!is_walking) {
							buf.append(" DBG: Preferred convoy : ** NOT FOUND! **");
						}
					}
					display_proportional_clip_rgb(offset.x + xoff + catg_xoff, offset.y + yoff, buf, ALIGN_LEFT, victor == NULL ? COL_DANGER : color_idx_to_rgb(victor->get_player_color1()+env_t::gui_player_color_dark), true);
				}
#endif
				yoff += LINESPACE;
			}
		}
		yoff += D_V_SPACE;
	}
	yoff += D_MARGIN_BOTTOM;

	set_size(scr_size(max_x, yoff));
}

void gui_halt_route_info_t::draw_list_by_catg(scr_coord offset)
{
	static cbuffer_t buf;
	int xoff = pos.x;
	int yoff = pos.y;
	int max_x = D_DEFAULT_WIDTH;

	uint8 g_class = goods_manager_t::get_classes_catg_index(selected_route_catg_index) - 1;

	FORX(const vector_tpl<halthandle_t>, const dest, halt_list, yoff += LINESPACE + 1)
	{
		if (!dest.is_bound())
		{
			continue;
		}
		haltestelle_t::connexion* cnx = halt->get_connexions(selected_route_catg_index, g_class)->get(dest);
		xoff = D_POS_BUTTON_WIDTH + D_H_SPACE;

		// [distance]
		buf.clear();
		const double km_to_halt = welt->tiles_to_km(shortest_distance(halt->get_next_pos(dest->get_basis_pos()), dest->get_next_pos(halt->get_basis_pos())));
		const bool is_walking = cnx ? halt->is_within_walking_distance_of(dest) && !cnx->best_convoy.is_bound() && !cnx->best_line.is_bound() : halt->is_within_walking_distance_of(dest);
		if (km_to_halt < 1000.0) {
			buf.printf("%.2fkm", km_to_halt);
		}
		else if(km_to_halt < 10000.0) {
			buf.printf("%.1fkm", km_to_halt);
		}
		else {
			buf.printf("%ukm", (uint)km_to_halt);
		}
		xoff += proportional_string_width("000.00km");
		display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, buf, ALIGN_RIGHT, is_walking ? SYSCOL_TEXT_WEAK : SYSCOL_TEXT, true);
		if (is_walking && skinverwaltung_t::on_foot) {
			display_color_img(skinverwaltung_t::on_foot->get_image_id(0), offset.x + D_MARGIN_LEFT, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false);
		}
		xoff += D_H_SPACE;

		// [full route]
		if (cnx) {
			if (skinverwaltung_t::open_window) {
				display_color_img_with_tooltip(skinverwaltung_t::open_window->get_image_id(0), offset.x + xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false, translator::translate("Show full route"));
			}
			else {
				display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, ">", ALIGN_LEFT, SYSCOL_TEXT, true);
			}
		}
		xoff += GOODS_SYMBOL_CELL_WIDTH;

		// [name]
		xoff += max(display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, dest->get_name(), ALIGN_LEFT, color_idx_to_rgb(dest->get_owner()->get_player_color1()+env_t::gui_player_color_dark), true), D_BUTTON_WIDTH * 2);

		if (!cnx) {
			continue; // After that, it will not be displayed until the connection data is updated.
		}

		// [travel time]
		buf.clear();
		char travelling_time_as_clock[32];
		welt->sprintf_time_tenths(travelling_time_as_clock, sizeof(travelling_time_as_clock), cnx->journey_time);
		if (is_walking) {
			if (skinverwaltung_t::on_foot) {
				buf.printf("%5s", travelling_time_as_clock);
				display_color_img_with_tooltip(skinverwaltung_t::on_foot->get_image_id(0), offset.x + xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false, translator::translate("Walking time"));
				xoff += GOODS_SYMBOL_CELL_WIDTH;
			}
			else {
				buf.printf(translator::translate("%s mins. walking"), travelling_time_as_clock);
				buf.append(", ");
			}
		}
		else {
			if (skinverwaltung_t::travel_time) {
				buf.printf("%5s", travelling_time_as_clock);
				display_color_img(skinverwaltung_t::travel_time->get_image_id(0), offset.x + xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false);
				xoff += GOODS_SYMBOL_CELL_WIDTH;
			}
			else {
				buf.printf(translator::translate("%s mins. travelling"), travelling_time_as_clock);
				buf.append(", ");
			}
		}
		const scr_coord_val travel_x = offset.x + xoff;
		const scr_coord_val travel_w = display_proportional_clip_rgb(travel_x, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT, true);
		xoff += travel_w;
		set_text_tooltip(travel_x, offset.y + yoff, travel_w,
			translator::translate(is_walking ? "Time spent walking" : "Time spent in transit"));
#ifdef DEBUG
		// [avarage speed]
		buf.clear();
		sint64 average_speed = kmh_from_meters_and_tenths((int)(km_to_halt*1000), cnx->journey_time);
		buf.printf(" (%2ukm/h)", average_speed);
		xoff += display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT_WEAK, true);
#endif

		xoff += D_H_SPACE*2;
		// [waiting time]
		buf.clear();
		if (!is_walking){
			if (skinverwaltung_t::waiting_time) {
				display_color_img(skinverwaltung_t::waiting_time->get_image_id(0), offset.x + xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false);
				xoff += GOODS_SYMBOL_CELL_WIDTH;
			}
			if (cnx->waiting_time > 0) {
				char waiting_time_as_clock[32];
				welt->sprintf_time_tenths(waiting_time_as_clock, sizeof(waiting_time_as_clock), cnx->waiting_time);
				if (!skinverwaltung_t::waiting_time) {
					buf.printf(translator::translate("%s mins. waiting"), waiting_time_as_clock);
				}
				else {
					buf.printf("%5s", waiting_time_as_clock);
				}
			}
			else {
				if (skinverwaltung_t::waiting_time) {
					buf.append("--:--");
				}
				else {
					buf.append(translator::translate("waiting time unknown"));
				}
			}
			const scr_coord_val wait_x = offset.x + xoff;
			const scr_coord_val wait_w = display_proportional_clip_rgb(wait_x, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT, true);
			xoff += wait_w;
			set_text_tooltip(wait_x, offset.y + yoff, wait_w,
				translator::translate(cnx->waiting_time > 0 ? "Average time spent waiting for this route" : "No waiting time data for this route"));
#ifdef DEBUG
			// [avarage schedule speed]
			buf.clear();
			sint64 schedule_speed = kmh_from_meters_and_tenths((int)(km_to_halt * 1000), cnx->journey_time + cnx->waiting_time);
			buf.printf(" (%2ukm/h) ", schedule_speed);
			xoff += display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT_WEAK, true);
#endif

			const uint32 actual_total = cnx->journey_time + cnx->waiting_time + cnx->transfer_time;
			char actual_time_as_clock[32];
			welt->sprintf_time_tenths(actual_time_as_clock, sizeof(actual_time_as_clock), actual_total);

			xoff += D_H_SPACE;
			buf.clear();
			buf.printf("%s", actual_time_as_clock);
			const scr_coord_val actual_total_x = offset.x + xoff;
			const scr_coord_val actual_total_w = display_proportional_clip_rgb(actual_total_x, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT, true);
			xoff += actual_total_w;

			set_text_tooltip(actual_total_x, offset.y + yoff, actual_total_w,
				translator::translate("Total journey time: travel + waiting + transfer"));

			if (welt->get_settings().comfort_routing && cnx->comfort_cost > 0)
			{
				const uint32 adjusted_total = actual_total + cnx->comfort_cost;
				char adjusted_time_as_clock[32];
				welt->sprintf_time_tenths(adjusted_time_as_clock, sizeof(adjusted_time_as_clock), adjusted_total);

				buf.clear();
				buf.printf(" (");
				xoff += display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, buf, ALIGN_LEFT, SYSCOL_TEXT, true);
				if (skinverwaltung_t::comfort)
				{
					display_color_img_with_tooltip(skinverwaltung_t::comfort->get_image_id(0), offset.x + xoff, offset.y + yoff + FIXED_SYMBOL_YOFF, 0, false, false, translator::translate("Comfort-adjusted time"));
					xoff += GOODS_SYMBOL_CELL_WIDTH;
				}
				buf.clear();
				buf.printf("%s)", adjusted_time_as_clock);
				xoff += display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, buf, ALIGN_LEFT, color_idx_to_rgb(COL_DARK_BLUE), true);
			}

#ifdef DEBUG
			// Who offers the best service?
			{
				// [best line]
				buf.clear();
				player_t *victor = NULL;
				linehandle_t preferred_line = halt->get_preferred_line(dest, selected_route_catg_index, goods_manager_t::get_classes_catg_index(selected_route_catg_index)-1);
				if (preferred_line.is_bound()) {
					buf.printf(translator::translate(" DBG: Preferred line : %s"), preferred_line->get_name());
					victor = preferred_line->get_owner();
				}
				else {
					convoihandle_t preferred_convoy = halt->get_preferred_convoy(dest, selected_route_catg_index, goods_manager_t::get_classes_catg_index(selected_route_catg_index)-1);
					if (preferred_convoy.is_bound()) {
						buf.printf(translator::translate("  DBG: Preferred convoy : %s"), preferred_convoy->get_name());
						victor = preferred_convoy->get_owner();
					}
					else {
						buf.append(" DBG: Preferred convoy : ** NOT FOUND! **");
					}
				}
				display_proportional_clip_rgb(offset.x + xoff, offset.y + yoff, buf, ALIGN_LEFT, victor == NULL ? COL_DANGER : color_idx_to_rgb(victor->get_player_color1()+env_t::gui_player_color_dark), true);
			}
#endif

		}
		max_x = max(max_x, xoff);
		if (win_get_magic(magic_halt_info + dest.get_id())) {
			display_blend_wh_rgb(offset.x, offset.y + yoff, max_x, LINESPACE, SYSCOL_TEXT, 20);
		}
	}

	if (!halt_list.get_count()) {
		display_proportional_clip_rgb(offset.x + D_MARGIN_LEFT, offset.y + yoff, translator::translate("keine"), ALIGN_LEFT, MN_GREY0, true);
		yoff += LINESPACE;
	}
	yoff += D_MARGIN_BOTTOM;

	set_size(scr_size(max_x, yoff - pos.y));
}
