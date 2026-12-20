/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "gui_line_staff_table.h"

#include "../../simconvoi.h"
#include "../../simworld.h"
#include "../../simskin.h"
#include "../../simtypes.h"
#include "../../dataobj/translator.h"
#include "../../display/simgraph.h"
#include "gui_image.h"
#include "gui_label.h"
#include "gui_table.h"

// Width in pixels reserved for the staff symbol when the theme has none, matching the
// symbol column that gui_convoy_spec_table_t reserves.
static const uint16 line_staff_glyph_width = 22;

gui_line_staff_table_t::gui_line_staff_table_t(const linehandle_t &l) :
	line(l)
{
	set_table_layout(1, 0);
	set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	set_shrink_to_min(true);
	// Keep the right-aligned money column clear of the scroll pane's border.
	set_margin(scr_size(0, 0), scr_size(D_H_SPACE, 0));
	update();
}

void gui_line_staff_table_t::update()
{
	remove_all();
	set_table_layout(1, 0);
	set_spacing(scr_size(D_H_SPACE, 1));
	set_shrink_to_min(true);

	if (!line.is_bound()) {
		new_component<gui_label_t>("Select a line to see the staff its consists need.");
		return;
	}
	if (line->count_convoys() == 0) {
		new_component<gui_label_t>("This line has no consists.");
		return;
	}

	uint32 headcount[MAX_STAFF_TYPES] = {};
	uint16 consists_using[MAX_STAFF_TYPES] = {};
	for (uint32 c = 0; c < line->count_convoys(); c++) {
		const convoihandle_t cnv = line->get_convoy((int)c);
		if (!cnv.is_bound()) { continue; }
		for (uint16 k = 0; k < MAX_STAFF_TYPES; k++) {
			const uint32 count = cnv->get_staff_count((uint8)k);
			if (count > 0) { headcount[k] += count; consists_using[k]++; }
		}
	}

	set_table_layout(5, 0);
	new_component_span<gui_table_header_t>("Staff type", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left, 2);
	new_component<gui_table_header_t>("Consists", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::right)
		->set_tooltip(translator::translate("The number of this line's consists that need this staff type."));
	new_component<gui_table_header_t>("People", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::right)
		->set_tooltip(translator::translate("The total number of people of this staff type that this line's consists employ."));
	new_component<gui_table_header_t>("Cost per month", SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::right)
		->set_tooltip(translator::translate("The monthly wages that this line pays for this staff type."));

	const sint32 monthyear = world()->get_timeline_year_month();
	sint64 raw_total = 0;
	uint32 people_total = 0;
	for (uint16 k = 0; k < MAX_STAFF_TYPES; k++) {
		if (headcount[k] == 0) { continue; }
		const sint64 raw_this_type = (sint64)world()->get_staff_salary(monthyear, (uint8)k) * (sint64)headcount[k];
		raw_total += raw_this_type;
		people_total += headcount[k];
		if (skinverwaltung_t::vehicle_staff) {
			new_component<gui_image_t>(skinverwaltung_t::vehicle_staff->get_image_id(0), 0, ALIGN_CENTER_V, true);
		} else {
			new_component<gui_margin_t>(line_staff_glyph_width, D_LABEL_HEIGHT);
		}
		char name[32];
		snprintf(name, sizeof(name), "Staff type %i", (sint32)k);
		const char *const description = karte_t::get_staff_type_description((uint8)k);
		gui_label_buf_t *name_label = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::left);
		name_label->buf().append(translator::translate(name));
		if (description != NULL) { name_label->set_tooltip(description); }
		name_label->update();
		gui_label_buf_t *consists_label = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
		consists_label->buf().printf("%u", (uint32)consists_using[k]);
		consists_label->update();
		gui_label_buf_t *people_label = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
		people_label->buf().printf("%u", headcount[k]);
		people_label->update();
		gui_label_buf_t *cost_label = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
		cost_label->buf().append_money((double)world()->calc_adjusted_monthly_figure(raw_this_type) / 100.0);
		cost_label->update();
	}

	gui_table_cell_buf_t *total_label = new_component_span<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND_SUM, gui_label_t::right, 3);
	total_label->buf().append(translator::translate("Total"));
	total_label->update();
	gui_table_cell_buf_t *total_people = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND_SUM, gui_label_t::right);
	total_people->buf().printf("%u", people_total);
	total_people->update();
	gui_table_cell_buf_t *total_cost = new_component<gui_table_cell_buf_t>("", SYSCOL_TD_BACKGROUND_SUM, gui_label_t::right);
	total_cost->buf().append_money((double)world()->calc_adjusted_monthly_figure(raw_total) / 100.0);
	total_cost->update();
}
