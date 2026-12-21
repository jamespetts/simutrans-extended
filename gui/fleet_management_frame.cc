/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "fleet_management_frame.h"

#include <algorithm>

#include "../simworld.h"
#include "../simdepot.h"
#include "../simconvoi.h"
#include "../simline.h"
#include "../simmenu.h"
#include "../simtool.h"
#include "../simskin.h"
#include "../simunits.h"
#include "../display/simgraph.h"
#include "../bauer/vehikelbauer.h"
#include "../vehicle/vehicle.h"
#include "../descriptor/vehicle_desc.h"
#include "../descriptor/building_desc.h"
#include "../dataobj/translator.h"
#include "../dataobj/environment.h"
#include "../dataobj/loadsave.h"
#include "../dataobj/replace_data.h"
#include "../dataobj/consist_order_t.h"
#include "../dataobj/settings.h"
#include "../tpl/array_tpl.h"
#include "../utils/cbuffer_t.h"
#include "../utils/simstring.h"

#include "components/gui_scrolled_list.h"
#include "components/gui_image.h"
#include "components/gui_line_staff_table.h"
#include "minimap.h"

#define LABEL_COLUMNS 6
// Table header cells and data cells both reserve 3 pixels of padding on each
// side. The helpers below therefore subtract that padding from a header's
// fixed width and add it to a data label, so both have the same total width
// and the same text origin.
#define FLEET_CELL_PADDING 3

static uint32 next_replace_frame_instance = 0;
static uint32 next_action_frame_instance = 0;
static uint32 next_policy_frame_instance = 0;

/** A plain message box used for policy validation warnings. */
class fleet_policy_warning_t : public news_window
{
public:
	fleet_policy_warning_t(const char *text) : news_window(text, env_t::default_window_title_color) {}
};

// Default column widths of the selected type's Fleet Item table: Where,
// Fleet status, Age, Odometer, Since overhaul and Job. fill_type_detail()
// raises a column to the width that its sort header or its widest cell needs.
static const scr_coord_val fleet_item_default_widths[6] = { 500, 120, 110, 110, 110, 140 };

// Default column widths of the Fleet tab type table: Type, Owned, In service,
// Due, Cost/month and Cost/kilometre. fill_fleet() raises a column to the
// width that its sort header needs, and the Type column to the widest visible
// type image.
static const scr_coord_val fleet_type_default_widths[LABEL_COLUMNS] = { 165, 60, 55, 50, 70, 70 };

// Default column widths of the Maintenance tab: Type, Depot, Job, Queue,
// Remaining and Consist. fill_maintenance() raises a column above its default
// when its widest cell text or its sort header needs more room.
static const scr_coord_val maintenance_default_widths[6] = { 170, 170, 120, 55, 80, 170 };

// Column titles of the Maintenance tab, in column order. The fill also
// measures each title, so a sort header is never narrower than its own text.
static const char *const maintenance_column_titles[6] = { "Type", "Depot", "Job", "Queue", "Remaining", "Consist" };

// Default column widths of the Lines tab summary table. fill_lines() raises a
// column above its default when its widest cell text or its sort header needs
// more room.
static const scr_coord_val line_default_widths[5] = { 145, 55, 65, 55, 165 };
static const char *const line_column_titles[5] = { "Line", "Consists", "Required", "Shortfall", "Note" };
static const scr_coord_val line_detail_widths[8] = { 70, 160, 60, 80, 55, 55, 55, 60 };

// Default column widths and titles of the two Disposals tables. The
// constructor raises a column to the width that its sort header needs.
static const scr_coord_val for_sale_default_widths[4] = { 60, 220, 100, 150 };
static const char *const for_sale_column_titles[4] = { "Month", "Type", "Asking price", "Depot" };
static const scr_coord_val recent_disposal_default_widths[7] = { 60, 180, 50, 90, 90, 140, 120 };
static const char *const recent_disposal_column_titles[7] = { "Month", "Type", "Count", "Outcome", "Amount", "Depot", "Buyer" };
static const scr_coord_val policy_line_widths[1] = { 300 };

// Width that a fleet_row_t text cell needs, including the padding that
// fleet_row_t::set_cell() adds to the measured text. A column at least this
// wide draws the cell text without an ellipsis.
static scr_coord_val fleet_text_cell_width(const char *text)
{
	return proportional_string_width(text) + 2 * FLEET_CELL_PADDING;
}

// Text that fleet_row_t::set_cell(column, sint64) draws for a number, so that
// a table can measure the same text before it builds its rows.
static const char *fleet_number_text(char *buffer, sint64 value)
{
	if (value == 0)
	{
		strcpy(buffer, "-");
	}
	else
	{
		number_to_string(buffer, (double)value, 0);
	}
	return buffer;
}

// Column titles of the Fleet tab type table, in column order. The order is the
// order used by fleet_row_t::set_cell for a Fleet Type row.
static const char *const fleet_column_titles[LABEL_COLUMNS] = {
	"Type", "Owned", "In svc", "Due", "Cost/mo", "Cost/km"
};

// Column titles of the Fleet Item table, in column order.
static const char *const fleet_item_titles[6] = {
	"Where", "Fleet status", "Age", "Odometer", "Since overhaul", "Job"
};

// Full descriptions of the Fleet tab columns, used as header tooltips.
static const char *const fleet_column_tooltips[LABEL_COLUMNS] = {
	"The vehicle type. Hover over a type row to see its full name.",
	"The number of vehicles of this type that the company owns.",
	"The number of vehicles of this type that are in service.",
	"The number of vehicles of this type that are due for maintenance or an overhaul.",
	"Monthly fixed maintenance cost plus staff wages for every owned vehicle of this type.",
	"Maintenance running cost plus fuel cost, including fuel duty, per kilometre for every owned vehicle of this type."
};

// A table header cell adds its horizontal padding to the width that is passed
// to set_fixed_width(). Remove that padding so the header's total width and
// text origin match the data label: both then start at the cell's left edge
// and have exactly the same width.
static void set_fleet_header_width(gui_table_cell_t &header, scr_coord_val width)
{
	header.set_padding(scr_size(0, 2));
	header.set_fixed_width(width);
}

static void set_fleet_data_width(gui_label_t &label, scr_coord_val width)
{
	label.set_padding(scr_size(0, 0));
	label.set_fixed_width(width);
}

static void configure_fleet_sort_header(table_sort_button_t &header, const char *text, scr_coord_val width)
{
	header.set_text(text);
	header.set_text_align(gui_label_t::left);
	header.set_tooltip("Click to sort by this column, then click again to reverse the order.");
	header.set_width(width);
}


static const waytype_t fleet_waytypes[] = {
	road_wt, track_wt, water_wt, monorail_wt, maglev_wt, tram_wt, narrowgauge_wt, air_wt
};

// The plain "Maintenance" key is translated by the finance window as
// "Inf. maintenance". The tooltip_maint key carries the plain word in the
// English translation; other languages fall back to the ordinary key, as
// tooltip_maintenance_label() in simtool.cc does.
static const char *fleet_maintenance_label()
{
	const char *text = translator::translate("tooltip_maint");
	if (strcmp(text, "tooltip_maint") == 0)
	{
		return translator::translate("Maintenance");
	}
	return text;
}

// The "..." suffix marks a button that opens a dialogue. List all for sale
// and Mothball stored act only on loose depot vehicles and offer no options,
// so they run immediately and their labels carry no suffix.
static const char *fleet_action_names[fleet_management_frame_t::max_actions] = {
	"Replace type...", "Cascade...", "Withdraw all...", "Scrap all...", "List all for sale",
	"Retire all...", "Release to pool...", "Mothball stored", "Overhaul due...", "Send to depot...",
	"Upgrade where possible..."
};

// The same names without the "..." suffix, for dialogue text: the suffix is
// a button convention and does not belong inside a sentence.
static const char *fleet_action_summary_names[fleet_management_frame_t::max_actions] = {
	"Replace type", "Cascade", "Withdraw all", "Scrap all", "List all for sale",
	"Retire all", "Release to pool", "Mothball stored", "Overhaul due", "Send to depot",
	"Upgrade where possible"
};

// One tooltip for each action button, in the same order.
static const char *fleet_action_tooltips[fleet_management_frame_t::max_actions] = {
	"Replace the selected type, or remove it from the fleet.",
	"Open the Consist plan table to build a cascade of replacements.",
	"Send every Consist that contains the type to a depot and hold it there.",
	"Send every Consist that contains the type to a depot and scrap the type on arrival.",
	"List loose vehicles of the type on the second-hand market. Another company must buy them.",
	"Send every Consist that contains the type to a depot when it is empty and stop it loading.",
	"Send every Consist that contains the type to a named depot, decompose it there and set the recipient of its vehicles to a named line.",
	"Mothball every loose vehicle of the type.",
	"Send every Consist that contains a vehicle of the type that is due for an overhaul to a depot.",
	"Send every Consist that contains the type to a depot.",
	"Order an in-place upgrade for every vehicle of the type that has one."
};

// One sentence for each policy, used as the tooltip of the policy name so
// that the lower right pane explains what the rule does.
static const char *const fleet_policy_descriptions[player_t::fleet_policy_count] = {
	"Sets the home depot of a due Consist to the least-busy suitable depot on its line.",
	"Chooses whether replacements use depot stock or new vehicles.",
	"Retires or replaces vehicles that pass the chosen age, mileage or availability limits.",
	"Chooses between an overhaul, an in-place upgrade and a replacement."
};

static const char *fleet_plan_action_names[5] = {
	"Replace", "Cascade", "Release to pool", "Retire to depot", "Keep"
};

static scr_coord_val fleet_button_width(const char *text)
{
	return max((scr_coord_val)D_BUTTON_WIDTH,
		(scr_coord_val)proportional_string_width(translator::translate(text)) + 3 * D_H_SPACE);
}

/** Width of one button in a mutually exclusive option group. */
static scr_coord_val fleet_option_width(const char *text)
{
	return max((scr_coord_val)60,
		(scr_coord_val)proportional_string_width(translator::translate(text)) + 3 * D_H_SPACE);
}

/** Initialise a button that is one choice of a mutually exclusive group. */
static void init_option_button(button_t &button, const char *text, bool pressed = false)
{
	button.init(button_t::roundbox_state, text, scr_coord(0, 0),
		scr_size(fleet_option_width(text), D_BUTTON_HEIGHT));
	button.pressed = pressed;
}

/** Set one button of a mutually exclusive group and clear the others. */
static void set_exclusive_button(button_t *const *buttons, uint8 count, uint8 selected)
{
	for (uint8 i = 0; i < count; i++)
	{
		buttons[i]->pressed = i == selected;
	}
}

/**
 * The hosts that currently have a picker window open, with one instance id
 * each. A picker must not call a host window that the player has closed, so it
 * looks its host up in this list. The comparison uses the stored pointer and
 * id and never dereferences the pointer, which may already be freed.
 */
struct fleet_picker_host_entry_t
{
	const fleet_picker_host_t *host;
	uint32 id;
};

static vector_tpl<fleet_picker_host_entry_t> fleet_picker_hosts;

static void register_fleet_picker_host(const fleet_picker_host_t *host)
{
	fleet_picker_host_entry_t entry;
	entry.host = host;
	entry.id = host->get_picker_instance_id();
	fleet_picker_hosts.append(entry);
}

static void unregister_fleet_picker_host(const fleet_picker_host_t *host)
{
	for (uint32 i = 0; i < fleet_picker_hosts.get_count(); i++)
	{
		if (fleet_picker_hosts[i].host == host)
		{
			fleet_picker_hosts.remove_at(i);
			return;
		}
	}
}

static bool fleet_picker_host_is_live(const fleet_picker_host_t *host, uint32 id)
{
	for (const fleet_picker_host_entry_t &entry : fleet_picker_hosts)
	{
		if (entry.host == host  &&  entry.id == id)
		{
			return true;
		}
	}
	return false;
}

fleet_row_t::fleet_row_t(uint8 columns) : column_count(min(columns, max_columns))
{
	set_table_layout(column_count, 1);
	// The list's top border is drawn before its rows. A small top margin keeps
	// the first row's text off that border.
	set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, 0));
}

void fleet_row_t::draw(scr_coord offset)
{
	const scr_coord screen_pos = pos + offset;
	if (checked  ||  selected  ||  (!disabled  &&  getroffen(get_mouse_pos() - offset)))
	{
		// Leave the first pixel free so that the highlight never covers the
		// list's top border.
		display_fillbox_wh_clip_rgb(screen_pos.x, screen_pos.y + 1, get_size().w,
			max((scr_coord_val)1, get_size().h - 1),
			selected && focused ? SYSCOL_LIST_BACKGROUND_SELECTED_F : SYSCOL_LIST_BACKGROUND_SELECTED_NF, true);
	}
	gui_aligned_container_t::draw(offset);
	// The type list shows only the type image, so the name is the tooltip of
	// the whole row. Set it here rather than only on the image and the empty
	// label so that the tooltip also appears over the blank part of the type
	// cell and over the row margins.
	if (row_tooltip != NULL  &&  !disabled  &&  getroffen(get_mouse_pos() - offset))
	{
		win_set_tooltip(get_mouse_pos() + TOOLTIP_MOUSE_OFFSET, row_tooltip,
			row_tooltip_key != NULL ? row_tooltip_key : this);
	}
}

void fleet_row_t::set_disabled(bool yesno)
{
	disabled = yesno;
	if (disabled)
	{
		for (uint8 i = 0; i < column_count; i++)
		{
			labels[i].set_color(SYSCOL_TEXT_INACTIVE);
		}
	}
}

void fleet_row_t::set_cell(uint8 column, const char *value, PIXVAL color)
{
	if (column >= column_count)
	{
		return;
	}
	labels[column].init(color);
	labels[column].set_align(gui_label_t::left);
	if (custom_widths != NULL  &&  column < custom_count)
	{
		set_fleet_data_width(labels[column], custom_widths[column]);
	}
	labels[column].buf().append(value);
	labels[column].update();
	natural_widths[column] = fleet_text_cell_width(value);
	// A row with a row-wide tooltip (the icon-only Fleet type rows) must not
	// also register per-cell tooltips: a second owner restarts the tooltip
	// display delay every frame.
	if (row_tooltip == NULL)
	{
		set_cell_tooltip(column, value);
	}
	add_component(&labels[column]);
	if (column == 0)
	{
		sort_text.append(value);
		sort_text.append("|");
	}
}

void fleet_row_t::add_image_label_cell(uint8 column, const char *name, image_id img, uint8 owner, bool sort_key, bool show_text)
{
	if (column >= column_count)
	{
		return;
	}
	bool show_image = img != IMG_EMPTY;
	scr_coord_val image_width = 0;
	scr_coord_val column_width = 0;
	if (custom_widths != NULL)
	{
		column_width = column < custom_count ? custom_widths[column] : (scr_coord_val)0;
		if (show_image)
		{
			scr_coord_val x = 0, y = 0, w = 0, h = 0;
			display_get_base_image_offset(img, &x, &y, &w, &h);
			image_width = w + D_H_SPACE / 2;
			// The name keeps whatever the image leaves. An image at least as
			// wide as the column would leave no room for the name, so omit the
			// image and give the name the whole column instead.
			if (image_width >= column_width)
			{
				show_image = false;
				image_width = 0;
			}
		}
	}
	// An icon-only cell falls back to the name when there is no image to
	// show, so that a type without a pakset image does not leave a blank row.
	const bool draw_name = show_text  ||  !show_image;
	natural_widths[column] = image_width + 2 * FLEET_CELL_PADDING
		+ (draw_name ? proportional_string_width(name) : 0);
	labels[column].init(SYSCOL_TEXT);
	if (draw_name)
	{
		labels[column].buf().append(name);
	}
	labels[column].update();
	// An icon-only row carries its name as a tooltip on the row itself, so the
	// child components must not register their own tooltips: each registration
	// changes the tooltip owner and restarts the display delay.
	labels[column].set_tooltip(show_text ? name : NULL);
	if (custom_widths != NULL)
	{
		labels[column].set_padding(scr_size(0, 0));
		if (column_width > 0)
		{
			labels[column].set_fixed_width(column_width - image_width);
		}
	}
	if (sort_key)
	{
		sort_text.append(name);
		sort_text.append("|");
	}
	if (show_image)
	{
		gui_aligned_container_t *cell = add_table(2, 1);
		cell->set_spacing(scr_size(D_H_SPACE / 2, 0));
		gui_image_t *image = cell->new_component<gui_image_t>(img, owner, ALIGN_CENTER_V, true);
		if (show_text)
		{
			image->set_tooltip(name);
		}
		cell->add_component(&labels[column]);
		end_table();
	}
	else
	{
		add_component(&labels[column]);
	}
}

void fleet_row_t::set_name_cell(const char *name, image_id img, uint8 owner)
{
	add_image_label_cell(0, name, img, owner, true, true);
}

void fleet_row_t::set_icon_cell(const char *name, image_id img, uint8 owner)
{
	// The type list shows only the image, so the name becomes the tooltip of
	// the whole row. The descriptor is a stable key across the row rebuilds
	// that happen on every window refresh; the row object itself is not.
	row_tooltip = name;
	row_tooltip_key = desc != NULL ? (const void *)desc : (const void *)this;
	add_image_label_cell(0, name, img, owner, true, false);
}

void fleet_row_t::set_image_cell(uint8 column, const char *name, image_id img, uint8 owner)
{
	add_image_label_cell(column, name, img, owner, false, true);
}

void fleet_row_t::set_cell(uint8 column, sint64 value, PIXVAL color)
{
	char number[64];
	set_cell(column, fleet_number_text(number, value), color);
}

fleet_selector_t::fleet_selector_t(fleet_picker_kind_t kind, uint8 player_nr, const char *empty_text,
	bool stacked, const char *choose_text) :
	kind(kind),
	image(IMG_EMPTY, player_nr, ALIGN_CENTER_V, true),
	line_code(0),
	depot_box(SYSCOL_TEXT, 12)
{
	glyphs.set_table_layout(1, 1);
	glyphs.set_margin(scr_size(0, 0), scr_size(0, 0));
	glyphs.add_component(&image);
	glyphs.add_component(&line_code);
	glyphs.add_component(&depot_box);
	image.set_visible(kind == fleet_picker_vehicle_type  ||  kind == fleet_picker_consist);
	line_code.set_visible(kind == fleet_picker_line);
	depot_box.set_visible(kind == fleet_picker_depot);

	static const char *const button_texts[] = {
		"Choose vehicle type...", "Choose consist...", "Choose line...", "Choose depot..."
	};
	const char *const default_text = button_texts[kind <= fleet_picker_depot ? kind : fleet_picker_vehicle_type];
	const char *const button_text = choose_text != NULL ? choose_text : default_text;
	bt_choose.init(button_t::roundbox, button_text, scr_coord(0, 0),
		scr_size(fleet_button_width(button_text), D_BUTTON_HEIGHT));

	name.init(SYSCOL_TEXT);
	name.set_align(gui_label_t::left);
	name.set_min_width(120);
	set_empty_text(empty_text);

	// Both forms add the same three components in the same order: image, name,
	// button. The table shape decides whether they sit in one row or in one
	// stacked column.
	set_table_layout(stacked ? 1 : 3, stacked ? 3 : 1);
	set_spacing(scr_size(stacked ? 0 : D_H_SPACE / 2, stacked ? D_V_SPACE / 2 : 0));
	set_margin(scr_size(0, 0), scr_size(0, 0));
	add_component(&glyphs);
	add_component(&name);
	add_component(&bt_choose);
}

void fleet_selector_t::set_name_text(const char *text)
{
	name_tooltip.clear();
	name_tooltip.append(text);
	name.set_tooltip(name_tooltip.get_str());
	name.buf().clear();
	name.buf().append(text);
	name.update();
}

void fleet_selector_t::set_empty_text(const char *text)
{
	set_name_text(translator::translate(text));
	image.set_image(IMG_EMPTY, true);
	line_code.set_base_color(0);
	line_code.clear_text();
	line_code.set_style(0);
	if (kind == fleet_picker_depot)
	{
		depot_box.set_visible(true);
		depot_box.set_color(SYSCOL_TEXT_INACTIVE);
	}
}

void fleet_selector_t::set_type(const vehicle_desc_t *desc)
{
	if (desc == NULL)
	{
		set_empty_text("No type chosen");
		return;
	}
	image.set_image(desc->get_base_image(), true);
	set_name_text(translator::translate(desc->get_name()));
}

void fleet_selector_t::set_consist(convoihandle_t cnv)
{
	if (!cnv.is_bound())
	{
		set_empty_text("No consist chosen");
		return;
	}
	image.set_image(cnv->get_vehicle_count() > 0 ? cnv->front()->get_desc()->get_base_image() : IMG_EMPTY, true);
	set_name_text(cnv->get_name());
}

void fleet_selector_t::set_line(linehandle_t line)
{
	if (!line.is_bound())
	{
		set_empty_text("No line chosen");
		line_code.set_visible(true);
		return;
	}
	line_code.set_visible(true);
	PIXVAL line_color = line->get_line_color();
	if (line_color == 0)
	{
		// A line without a palette colour still needs a visible glyph.
		line_color = color_idx_to_rgb(COL_ORANGE);
	}
	line_code.set_base_color(line_color);
	line_code.set_line(line);
	set_name_text(line->get_name());
}

void fleet_selector_t::set_lines(const vector_tpl<linehandle_t> &lines, bool all_lines, const char *all_text)
{
	if (all_lines  ||  lines.empty())
	{
		set_empty(all_text);
		return;
	}
	if (lines.get_count() == 1)
	{
		set_line(lines[0]);
		return;
	}

	// Use the first line's colour plate and a short list of the chosen lines.
	// The name label carries the full list as its tooltip.
	set_line(lines[0]);
	cbuffer_t summary;
	summary.printf("%u lines: %s", lines.get_count(), lines[0]->get_name());
	const uint32 shown = min((uint32)3, lines.get_count());
	for (uint32 i = 1; i < shown; i++)
	{
		summary.append(", ");
		summary.append(lines[i]->get_name());
	}
	if (lines.get_count() > shown)
	{
		summary.append(", ...");
	}
	set_name_text(summary.get_str());
	name_tooltip.clear();
	name_tooltip.printf("%u lines:", lines.get_count());
	for (const linehandle_t line : lines)
	{
		if (line.is_bound())
		{
			name_tooltip.append("\n");
			name_tooltip.append(line->get_name());
		}
	}
	name.set_tooltip(name_tooltip.get_str());
}

void fleet_selector_t::set_depot(depot_t *depot)
{
	if (depot == NULL)
	{
		set_empty_text("No depot chosen");
		return;
	}
	depot_box.set_visible(true);
	depot_box.set_color(minimap_t::get_depot_color(depot->get_typ()));
	set_name_text(depot->get_name());
}

fleet_picker_frame_t::fleet_picker_frame_t(fleet_picker_model_t *model, bool multi_select) :
	gui_frame_t(model->get_title(), model->get_player()),
	model(model), multi_select(multi_select)
{
	set_table_layout(1, 0);
	filter_available = model->has_filter();
	use_waytype_tabs = model->has_waytype_tabs();
	column_count = min(model->get_column_count(), (uint8)lengthof(column_widths));

	if (filter_available)
	{
		bt_show_all.init(button_t::square_state, "Show all", scr_coord(0, 0),
			scr_size(120, D_BUTTON_HEIGHT));
		bt_show_all.pressed = show_all;
		bt_show_all.set_tooltip(model->get_filter_tooltip());
		bt_show_all.add_listener(this);
		add_component(&bt_show_all);
	}

	list_page.set_table_layout(1, 0);
	list_page.set_spacing(scr_size(0, 0));
	header.set_table_layout(column_count, 1);
	header.set_spacing(scr_size(0, 0));
	header.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	header.set_shrink_to_min(true);
	for (uint8 i = 0; i < column_count; i++)
	{
		column_widths[i] = model->get_column_width(i);
		configure_fleet_sort_header(sort_headers[i], model->get_column_title(i), column_widths[i]);
		sort_headers[i].add_listener(this);
		header.add_component(&sort_headers[i]);
	}
	list_page.add_component(&header);
	// add_component() resets a child container's margin. The header reserves
	// the list's own horizontal inset and its vertical scrollbar so that a
	// header column stays over its data column.
	header.set_margin(scr_size(D_H_SPACE, 0), scr_size(2 * D_H_SPACE + D_SCROLLBAR_WIDTH, 0));

	list.set_maximize(true);
	list.set_checkered(true);
	list.set_skin_type(gui_scrolled_list_t::listskin);
	if (multi_select)
	{
		list.enable_multiple_selection();
	}
	list.add_listener(this);
	list_page.add_component(&list);

	if (use_waytype_tabs)
	{
		waytype_tabs.init_tabs(&list_page);
		waytype_tabs.add_listener(this);
		add_component(&waytype_tabs);
	}
	else
	{
		add_component(&list_page);
	}

	gui_aligned_container_t *buttons = add_table(2, 1);
	bt_choose.init(button_t::roundbox, model->get_choose_text(), scr_coord(0, 0),
		scr_size(D_BUTTON_WIDTH, D_BUTTON_HEIGHT));
	bt_choose.add_listener(this);
	bt_choose.enable(false);
	buttons->add_component(&bt_choose);
	bt_cancel.init(button_t::roundbox, "Cancel", scr_coord(0, 0),
		scr_size(D_BUTTON_WIDTH, D_BUTTON_HEIGHT));
	bt_cancel.add_listener(this);
	buttons->add_component(&bt_cancel);
	end_table();

	// The window opens at the size its candidates need, clamped to the
	// screen; refresh_list() performs that fit.
	set_resizemode(diagonal_resize);
	refresh_list();
}

fleet_picker_frame_t::~fleet_picker_frame_t()
{
	delete model;
}

void fleet_picker_frame_t::update_sort_headers()
{
	for (uint8 i = 0; i < column_count; i++)
	{
		sort_headers[i].pressed = sort_column == (sint8)i;
		sort_headers[i].set_reverse(!sort_reverse);
	}
}

void fleet_picker_frame_t::refresh_list()
{
	// Preserve the player's unsaved choices across the rebuild: capture the
	// identity of every selected row and of the focus row before clearing
	// the list, and restore them from the identities after the rebuild. The
	// model's own selection marks only the host's saved choice, which would
	// otherwise overwrite edits made in this picker.
	const bool rebuilt = list.get_count() > 0;
	vector_tpl<uint64> old_keys;
	model->append_row_keys(old_keys);
	vector_tpl<uint64> selected_keys;
	uint64 focus_key = 0;
	bool had_focus = false;
	const sint32 focused = list.get_selection();
	for (sint32 i = 0; i < list.get_count()  &&  i < (sint32)old_keys.get_count(); i++)
	{
		const gui_scrolled_list_t::scrollitem_t *const item = list.get_element(i);
		if (item != NULL  &&  item->selected)
		{
			selected_keys.append(old_keys[i]);
		}
		if (i == focused)
		{
			focus_key = old_keys[i];
			had_focus = true;
		}
	}
	const sint32 scroll_x = list.get_scroll_x();
	const sint32 scroll_y = list.get_scroll_y();

	list.clear_elements();
	const waytype_t active_waytype = use_waytype_tabs
		? waytype_tabs.get_active_tab_waytype() : invalid_wt;
	model->collect_candidates(show_all, active_waytype);
	model->sort_candidates(sort_column, sort_reverse);
	model->fill_rows(list, column_widths);
	list.sort(0);

	// Grow any column whose widest cell text does not fit, then fill again
	// with the new widths so the rows and the sort headers keep the same
	// column geometry. The measured widths cover every listed row; columns
	// only grow, so ticking Show all can widen them further but never
	// narrows them again.
	bool widened = false;
	for (sint32 i = 0; i < list.get_count(); i++)
	{
		const fleet_row_t *const row = dynamic_cast<const fleet_row_t *>(list.get_element(i));
		if (row == NULL)
		{
			continue;
		}
		for (uint8 c = 0; c < column_count; c++)
		{
			if (row->get_natural_cell_width(c) > column_widths[c])
			{
				column_widths[c] = row->get_natural_cell_width(c);
				widened = true;
			}
		}
	}
	if (widened)
	{
		for (uint8 c = 0; c < column_count; c++)
		{
			sort_headers[c].set_width(column_widths[c]);
		}
		list.clear_elements();
		model->fill_rows(list, column_widths);
		list.sort(0);
	}

	if (rebuilt)
	{
		// Restore the captured selection. set_selection() moves the focus
		// without scrolling; the scroll offset is restored after the refit.
		vector_tpl<uint64> new_keys;
		model->append_row_keys(new_keys);
		sint32 new_focus = -1;
		for (sint32 i = 0; i < (sint32)new_keys.get_count(); i++)
		{
			if (had_focus  &&  new_keys[i] == focus_key)
			{
				new_focus = i;
				break;
			}
		}
		list.set_selection(new_focus);
		for (sint32 i = 0; i < list.get_count()  &&  i < (sint32)new_keys.get_count(); i++)
		{
			gui_scrolled_list_t::scrollitem_t *const item = list.get_element(i);
			if (item != NULL)
			{
				item->selected = selected_keys.is_contained(new_keys[i]);
			}
		}
	}
	else
	{
		// First fill: the model marked the host's current choice. Capture the
		// marked rows before set_selection() clears the flags, then restore
		// them after the focus row is set.
		vector_tpl<sint32> preselected;
		for (sint32 i = 0; i < list.get_count(); i++)
		{
			const gui_scrolled_list_t::scrollitem_t *const item = list.get_element(i);
			if (item != NULL  &&  item->selected)
			{
				preselected.append(i);
			}
		}
		if (!preselected.empty())
		{
			list.set_selection(preselected[0]);
		}
		else if (list.get_count() > 0)
		{
			list.set_selection(0);
		}
		for (const sint32 index : preselected)
		{
			gui_scrolled_list_t::scrollitem_t *const item = list.get_element(index);
			if (item != NULL)
			{
				item->selected = true;
			}
		}
	}

	update_sort_headers();
	refit_size();
	list.set_scroll_position(scroll_x, scroll_y);
	bt_choose.enable(multi_select ? !list.get_selections().empty() : list.get_selection() >= 0);
}

void fleet_picker_frame_t::refit_size()
{
	reset_min_windowsize();
	const scr_size min_size = get_min_windowsize();

	// gui_scrollpane_t::get_min_size() caps the list's minimum height, so the
	// full content height comes from the rows themselves. The chrome is
	// everything except the list: title bar, tab strip, Show all, header,
	// buttons and margins.
	scr_coord_val content_height = 2 * D_V_SPACE;
	for (sint32 i = 0; i < list.get_count(); i++)
	{
		content_height += list.get_element(i)->get_min_size().h;
	}
	const scr_coord_val chrome = max((scr_coord_val)0, min_size.h - list.get_min_size().h);

	scr_size size = get_windowsize();
	if (fitted_height == 0  ||  size.h == fitted_height)
	{
		size.h = min(max(min_size.h, chrome + content_height), display_get_height() - 100);
	}
	if (fitted_width == 0  ||  size.w == fitted_width)
	{
		size.w = min(max(min_size.w, model->get_minimum_width()), display_get_width() - 40);
	}
	size.clip_lefttop(min_size);
	set_windowsize(size);
	fitted_width = get_windowsize().w;
	fitted_height = get_windowsize().h;
}

void fleet_picker_frame_t::draw(scr_coord pos, scr_size size)
{
	if (!shown)
	{
		shown = true;
		// create_win() enlarges every window without a stored size to at
		// least D_DEFAULT_WIDTH x D_DEFAULT_HEIGHT, after the constructor's
		// fit. Fit again from the content so a short list does not stay in
		// an over-tall window, and record the size actually reached as the
		// baseline that later rebuilds may refit.
		fitted_width = 0;
		fitted_height = 0;
		refit_size();
		size = get_windowsize();
	}
	bt_choose.enable(multi_select ? !list.get_selections().empty() : list.get_selection() >= 0);
	gui_frame_t::draw(pos, size);
}

bool fleet_picker_frame_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	if (filter_available  &&  component == &bt_show_all)
	{
		show_all = !show_all;
		bt_show_all.pressed = show_all;
		refresh_list();
		return true;
	}
	if (use_waytype_tabs  &&  component == &waytype_tabs)
	{
		refresh_list();
		return true;
	}
	for (uint8 i = 0; i < column_count; i++)
	{
		if (component == &sort_headers[i])
		{
			if (sort_column == (sint8)i)
			{
				sort_reverse = !sort_reverse;
			}
			else
			{
				sort_column = (sint8)i;
				sort_reverse = false;
			}
			refresh_list();
			return true;
		}
	}
	if (component == &list)
	{
		bt_choose.enable(multi_select ? !list.get_selections().empty() : list.get_selection() >= 0);
		return true;
	}
	if (component == &bt_choose)
	{
		vector_tpl<sint32> selection;
		if (multi_select)
		{
			selection = list.get_selections();
		}
		else
		{
			const sint32 selected = list.get_selection();
			if (selected >= 0)
			{
				selection.append(selected);
			}
		}
		if (selection.empty())
		{
			return true;
		}
		if (model->is_host_live())
		{
			model->report(selection);
		}
		destroy_win(this);
		return true;
	}
	return false;
}


static const char *fleet_picker_line_name(linehandle_t line)
{
	return line.is_bound() ? line->get_name() : translator::translate("No line");
}

static void fleet_picker_depot_text(const koord3d &pos, char *buf, size_t size)
{
	const grund_t *const gr = pos != koord3d::invalid ? world()->lookup(pos) : NULL;
	const depot_t *const depot = gr != NULL ? gr->get_depot() : NULL;
	if (depot != NULL)
	{
		snprintf(buf, size, "%s %s", depot->get_name(), pos.get_2d().get_fullstr());
	}
	else if (pos != koord3d::invalid)
	{
		snprintf(buf, size, "%s", pos.get_2d().get_fullstr());
	}
	else
	{
		buf[0] = 0;
	}
}

void fleet_consist_home_depot_text(convoihandle_t cnv, char *buf, size_t size)
{
	fleet_picker_depot_text(cnv->get_home_depot(), buf, size);
	if (buf[0] == 0)
	{
		snprintf(buf, size, "%s", translator::translate("Not set"));
	}
}

/** Model for a vehicle-type picker. */
class fleet_type_picker_model_t : public fleet_picker_model_t
{
	fleet_picker_host_t *host;
	uint32 host_id;
	sint32 purpose;
	const char *title;
	bool target;
	bool all_waytypes;
	waytype_t waytype;
	bool current_only;
	bool allow_empty;
	cbuffer_t empty_text_buf;
	cbuffer_t keep_name;
	vector_tpl<const vehicle_desc_t *> types;

	void collect_candidates(bool, waytype_t) OVERRIDE
	{
		types.clear();
		const sint32 month = world()->get_current_month();
		if (!target)
		{
			for (const convoihandle_t cnv : world()->convoys())
			{
				if (!cnv.is_bound()  ||  cnv->get_owner() != host->get_picker_player())
				{
					continue;
				}
				for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
				{
					const vehicle_desc_t *const desc = cnv->get_vehicle(i)->get_desc();
					if (desc != NULL  &&  !types.is_contained(desc))
					{
						types.append(desc);
					}
				}
			}
			for (depot_t *const depot : depot_t::get_depot_list())
			{
				if (depot->get_owner_nr() != host->get_picker_player()->get_player_nr())
				{
					continue;
				}
				for (vehicle_t *const vehicle : depot->get_vehicle_list())
				{
					if (!types.is_contained(vehicle->get_desc()))
					{
						types.append(vehicle->get_desc());
					}
				}
			}
		}
		else
		{
			const uint8 count = all_waytypes ? (uint8)lengthof(fleet_waytypes) : 1;
			for (uint8 w = 0; w < count; w++)
			{
				const waytype_t wt = all_waytypes ? fleet_waytypes[w] : waytype;
				for (const vehicle_desc_t *desc : vehicle_builder_t::get_info(wt))
				{
					if (desc == NULL  ||  desc->is_future(month))
					{
						continue;
					}
					if (current_only  &&  desc->is_obsolete(month)
						&&  (keep_name.len() == 0 || strcmp(desc->get_name(), keep_name.get_str()) != 0))
					{
						continue;
					}
					types.append(desc);
				}
			}
		}
	}

	void sort_candidates(uint8 column, bool reverse) OVERRIDE
	{
		if (column >= 5)
		{
			return;
		}
		std::sort(types.begin(), types.end(), [column](const vehicle_desc_t *a, const vehicle_desc_t *b) {
			int cmp = 0;
			switch (column)
			{
				case 0: cmp = strcmp(a->get_name(), b->get_name()); break;
				case 1: cmp = strcmp(gui_waytype_tab_panel_t::get_translated_waytype_name(a->get_waytype()),
					gui_waytype_tab_panel_t::get_translated_waytype_name(b->get_waytype())); break;
				case 2: cmp = (int)a->get_topspeed() - (int)b->get_topspeed(); break;
				case 3: cmp = a->get_value() < b->get_value() ? -1 : (a->get_value() > b->get_value() ? 1 : 0); break;
				case 4: cmp = a->get_intro_year_month() - b->get_intro_year_month(); break;
			}
			if (cmp == 0)
			{
				cmp = strcmp(a->get_name(), b->get_name());
			}
			return cmp < 0;
		});
		if (reverse)
		{
			std::reverse(types.begin(), types.end());
		}
	}

	void fill_rows(gui_scrolled_list_t &list, const scr_coord_val *widths) OVERRIDE
	{
		const vehicle_desc_t *const current = host->picker_current_type(purpose);
		if (allow_empty)
		{
			list.new_component<fleet_row_t>(5);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row != NULL)
			{
				row->set_column_widths(widths, 5);
				row->set_cell(0, translator::translate(empty_text_buf.get_str()), SYSCOL_TEXT_INACTIVE);
				row->set_cell(1, "-");
				row->set_cell(2, "-");
				row->set_cell(3, "-");
				row->set_cell(4, "-");
				row->selected = current == NULL;
			}
		}
		for (const vehicle_desc_t *desc : types)
		{
			list.new_component<fleet_row_t>(5);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row == NULL)
			{
				continue;
			}
			row->set_column_widths(widths, 5);
			row->set_name_cell(translator::translate(desc->get_name()), desc->get_base_image(),
				host->get_picker_player()->get_player_nr());
			row->set_cell(1, gui_waytype_tab_panel_t::get_translated_waytype_name(desc->get_waytype()));
			char speed[32], price[64];
			snprintf(speed, lengthof(speed), "%u km/h", desc->get_topspeed());
			money_to_string(price, (double)desc->get_value() / 100.0, false);
			row->set_cell(2, speed);
			row->set_cell(3, price);
			row->set_cell(4, translator::get_year_month(desc->get_intro_year_month()));
			row->selected = desc == current;
		}
		if (list.get_count() == 0)
		{
			list.new_component<fleet_row_t>(1);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row != NULL)
			{
				row->set_cell(0, translator::translate("No vehicle type is available."));
				row->set_disabled(true);
			}
		}
	}

	void report(const vector_tpl<sint32> &selection) OVERRIDE
	{
		if (selection.empty())
		{
			return;
		}
		uint32 index = (uint32)selection[0];
		if (allow_empty)
		{
			if (index == 0)
			{
				host->picker_vehicle_type_chosen(NULL, purpose);
				return;
			}
			index--;
		}
		if (index < types.get_count())
		{
			host->picker_vehicle_type_chosen(types[index], purpose);
		}
	}

	void append_row_keys(vector_tpl<uint64> &keys) const OVERRIDE
	{
		// The empty-choice row uses 0; descriptor addresses are never 0.
		if (allow_empty)
		{
			keys.append(0);
		}
		for (const vehicle_desc_t *const desc : types)
		{
			keys.append((uint64)(size_t)desc);
		}
	}

public:
	fleet_type_picker_model_t(fleet_picker_host_t *host, sint32 purpose, const char *title,
		bool target, bool all_waytypes, waytype_t waytype, bool current_only,
		const char *keep_name, const char *empty_text) :
		host(host), host_id(host->get_picker_instance_id()), purpose(purpose), title(title),
		target(target), all_waytypes(all_waytypes), waytype(waytype),
		current_only(current_only), allow_empty(empty_text != NULL)
	{
		if (empty_text != NULL)
		{
			empty_text_buf.append(empty_text);
		}
		if (keep_name != NULL)
		{
			this->keep_name.append(keep_name);
		}
	}

	player_t *get_player() const OVERRIDE { return host->get_picker_player(); }
	const char *get_title() const OVERRIDE { return title; }
	uint8 get_column_count() const OVERRIDE { return 5; }
	const char *get_column_title(uint8 column) const OVERRIDE
	{
		static const char *const titles[5] = { "Type", "Waytype", "Speed", "Price", "Available" };
		return column < 5 ? titles[column] : "";
	}
	scr_coord_val get_column_width(uint8 column) const OVERRIDE
	{
		static const scr_coord_val widths[5] = { 300, 80, 65, 90, 120 };
		return column < 5 ? widths[column] : 0;
	}
	scr_coord_val get_minimum_width() const OVERRIDE { return 780; }
	bool is_host_live() const OVERRIDE { return fleet_picker_host_is_live(host, host_id); }
};


/** Model for a line picker, used for single-line and multiple-line choices. */
class fleet_line_picker_model_t : public fleet_picker_model_t
{
	fleet_picker_host_t *host;
	uint32 host_id;
	sint32 purpose;
	cbuffer_t title_buf;
	const char *choose_text;
	const fleet_line_filter_t *filter;
	bool include_lines_without_consists;
	bool allow_all_lines;
	bool show_waytype_tabs;
	bool own_host;
	scr_coord_val minimum_width;
	vector_tpl<linehandle_t> all_lines;
	vector_tpl<linehandle_t> lines;

	// Whether the host's filter criterion accepts the line. Every line is
	// accepted while no criterion is active. While Show all is clear only
	// accepted lines are listed; while it is ticked the rejected lines are
	// listed too, greyed out and not selectable.
	bool line_is_applicable(linehandle_t line) const
	{
		return filter == NULL  ||  !filter->is_active()  ||  filter->accepts(line);
	}

	void count_line(linehandle_t line, uint32 &consists, uint32 &vehicles) const
	{
		consists = 0;
		vehicles = 0;
		for (const convoihandle_t cnv : world()->convoys())
		{
			if (cnv.is_bound()  &&  cnv->get_owner() == host->get_picker_player()
				&&  cnv->get_line().is_bound()  &&  cnv->get_line().get_id() == line.get_id())
			{
				consists++;
				vehicles += cnv->get_vehicle_count();
			}
		}
	}

	void collect_candidates(bool show_all, waytype_t active_waytype) OVERRIDE
	{
		all_lines.clear();
		lines.clear();
		host->get_picker_player()->simlinemgmt.get_lines(simline_t::line, &all_lines, 0,
			include_lines_without_consists);
		for (const linehandle_t line : all_lines)
		{
			if (!line.is_bound())
			{
				continue;
			}
			if (active_waytype != invalid_wt  &&  active_waytype != ignore_wt)
			{
				const waytype_t line_waytype = line->get_schedule() != NULL
					? line->get_schedule()->get_waytype()
					: simline_t::linetype_to_waytype(line->get_linetype());
				if (line_waytype != active_waytype)
				{
					continue;
				}
			}
			if (!show_all  &&  !line_is_applicable(line))
			{
				continue;
			}
			lines.append(line);
		}
	}

	void sort_candidates(uint8 column, bool reverse) OVERRIDE
	{
		if (column >= 3)
		{
			return;
		}
		std::sort(lines.begin(), lines.end(), [this, column](const linehandle_t &a, const linehandle_t &b) {
			int cmp = 0;
			if (column == 0)
			{
				cmp = strcmp(a->get_name(), b->get_name());
			}
			else
			{
				uint32 a_consists = 0, a_vehicles = 0, b_consists = 0, b_vehicles = 0;
				count_line(a, a_consists, a_vehicles);
				count_line(b, b_consists, b_vehicles);
				cmp = column == 1 ? (int)a_consists - (int)b_consists
					: (int)a_vehicles - (int)b_vehicles;
			}
			if (cmp == 0)
			{
				cmp = strcmp(a->get_name(), b->get_name());
			}
			return cmp < 0;
		});
		if (reverse)
		{
			std::reverse(lines.begin(), lines.end());
		}
	}

	void fill_rows(gui_scrolled_list_t &list, const scr_coord_val *widths) OVERRIDE
	{
		vector_tpl<linehandle_t> current;
		bool all = false;
		host->picker_current_lines(purpose, current, all);
		if (allow_all_lines)
		{
			list.new_component<fleet_row_t>(3);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row != NULL)
			{
				row->set_column_widths(widths, 3);
				row->set_cell(0, translator::translate("All lines"), SYSCOL_TEXT_INACTIVE);
				row->set_cell(1, "-");
				row->set_cell(2, "-");
				row->selected = all || current.empty();
			}
		}
		for (uint32 i = 0; i < lines.get_count(); i++)
		{
			const linehandle_t line = lines[i];
			list.new_component<fleet_row_t>(3);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row == NULL)
			{
				continue;
			}
			row->set_column_widths(widths, 3);
			row->set_cell(0, line->get_name(), line->get_line_color());
			uint32 consists = 0, vehicles = 0;
			count_line(line, consists, vehicles);
			row->set_cell(1, (sint64)consists);
			row->set_cell(2, (sint64)vehicles);
			row->selected = current.is_contained(line);
			row->set_disabled(!line_is_applicable(line));
		}
		if (list.get_count() == 0)
		{
			list.new_component<fleet_row_t>(1);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row != NULL)
			{
				row->set_cell(0, translator::translate("No line is available."));
				row->set_disabled(true);
			}
		}
	}

	void report(const vector_tpl<sint32> &selection) OVERRIDE
	{
		bool all = false;
		vector_tpl<linehandle_t> chosen;
		uint32 first = 0;
		if (allow_all_lines)
		{
			if (selection.is_contained(0))
			{
				all = true;
			}
			first = 1;
		}
		if (!all)
		{
			for (const sint32 index : selection)
			{
				if (index >= (sint32)first  &&  index - (sint32)first < (sint32)lines.get_count()
					&&  line_is_applicable(lines[index - first]))
				{
					chosen.append(lines[index - first]);
				}
			}
		}
		host->picker_lines_chosen(chosen, all, purpose);
	}

	void append_row_keys(vector_tpl<uint64> &keys) const OVERRIDE
	{
		// The All lines row uses 0; line ids are offset by 1 so that line
		// id 0 cannot collide with it.
		if (allow_all_lines)
		{
			keys.append(0);
		}
		for (const linehandle_t line : lines)
		{
			keys.append(1 + (uint64)line.get_id());
		}
	}

public:
	fleet_line_picker_model_t(fleet_picker_host_t *host, sint32 purpose, const char *title,
		bool include_lines_without_consists, bool allow_all_lines,
		const fleet_line_filter_t *filter, bool show_waytype_tabs,
		const char *choose_text, scr_coord_val minimum_width, bool own_host = false) :
		host(host), host_id(host->get_picker_instance_id()), purpose(purpose),
		choose_text(choose_text != NULL ? choose_text : "Choose"),
		filter(filter), include_lines_without_consists(include_lines_without_consists),
		allow_all_lines(allow_all_lines), show_waytype_tabs(show_waytype_tabs),
		own_host(own_host), minimum_width(minimum_width)
	{
		title_buf.append(title);
	}

	~fleet_line_picker_model_t() OVERRIDE
	{
		if (own_host)
		{
			delete host;
		}
	}

	player_t *get_player() const OVERRIDE { return host->get_picker_player(); }
	const char *get_title() const OVERRIDE { return title_buf.get_str(); }
	const char *get_choose_text() const OVERRIDE { return choose_text; }
	uint8 get_column_count() const OVERRIDE { return 3; }
	const char *get_column_title(uint8 column) const OVERRIDE
	{
		static const char *const titles[3] = { "Line", "Consists", "Vehicles" };
		return column < 3 ? titles[column] : "";
	}
	scr_coord_val get_column_width(uint8 column) const OVERRIDE
	{
		static const scr_coord_val widths[3] = { 240, 80, 80 };
		return column < 3 ? widths[column] : 0;
	}
	scr_coord_val get_minimum_width() const OVERRIDE { return minimum_width; }
	bool has_filter() const OVERRIDE { return filter != NULL; }
	const char *get_filter_tooltip() const OVERRIDE
	{
		return "Tick to list every line. The lines that do not apply to this choice are shown in grey and cannot be chosen. Clear to list only the lines that apply.";
	}
	bool has_waytype_tabs() const OVERRIDE { return show_waytype_tabs; }
	bool is_host_live() const OVERRIDE { return fleet_picker_host_is_live(host, host_id); }
};


/** Model for a Consist picker. */
class fleet_consist_picker_model_t : public fleet_picker_model_t
{
	fleet_picker_host_t *host;
	uint32 host_id;
	sint32 purpose;
	const char *title;
	const fleet_consist_filter_t *filter;
	convoihandle_t exclude;
	vector_tpl<convoihandle_t> all_convoys;
	vector_tpl<convoihandle_t> convoys;

	// Whether the host's filter criterion accepts the Consist. Every Consist
	// is accepted while no criterion is active. While Show all is clear only
	// accepted Consists are listed; while it is ticked the rejected Consists
	// are listed too, greyed out and not selectable.
	bool consist_is_applicable(convoihandle_t cnv) const
	{
		return filter == NULL  ||  !filter->is_active()  ||  filter->accepts(cnv);
	}

	void collect_candidates(bool show_all, waytype_t) OVERRIDE
	{
		all_convoys.clear();
		convoys.clear();
		for (const convoihandle_t cnv : world()->convoys())
		{
			if (cnv.is_bound()  &&  cnv->get_owner() == host->get_picker_player()  &&  cnv != exclude)
			{
				all_convoys.append(cnv);
			}
		}
		for (const convoihandle_t cnv : all_convoys)
		{
			if (!show_all  &&  !consist_is_applicable(cnv))
			{
				continue;
			}
			convoys.append(cnv);
		}
	}

	void sort_candidates(uint8 column, bool reverse) OVERRIDE
	{
		if (column >= 4)
		{
			return;
		}
		std::sort(convoys.begin(), convoys.end(), [column](const convoihandle_t &a, const convoihandle_t &b) {
			int cmp = 0;
			switch (column)
			{
				case 0: cmp = strcmp(a->get_name(), b->get_name()); break;
				case 1: cmp = strcmp(fleet_picker_line_name(a->get_line()), fleet_picker_line_name(b->get_line())); break;
				case 2: cmp = (int)a->get_vehicle_count() - (int)b->get_vehicle_count(); break;
				case 3:
				{
					char a_depot[192], b_depot[192];
					fleet_consist_home_depot_text(a, a_depot, sizeof(a_depot));
					fleet_consist_home_depot_text(b, b_depot, sizeof(b_depot));
					cmp = strcmp(a_depot, b_depot);
					break;
				}
			}
			if (cmp == 0)
			{
				cmp = strcmp(a->get_name(), b->get_name());
			}
			return cmp < 0;
		});
		if (reverse)
		{
			std::reverse(convoys.begin(), convoys.end());
		}
	}

	void fill_rows(gui_scrolled_list_t &list, const scr_coord_val *widths) OVERRIDE
	{
		const convoihandle_t current = host->picker_current_consist(purpose);
		for (uint32 i = 0; i < convoys.get_count(); i++)
		{
			const convoihandle_t cnv = convoys[i];
			list.new_component<fleet_row_t>(4);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row == NULL)
			{
				continue;
			}
			row->set_column_widths(widths, 4);
			const image_id image = cnv->get_vehicle_count() > 0 ? cnv->front()->get_desc()->get_base_image() : IMG_EMPTY;
			row->set_name_cell(cnv->get_name(), image, host->get_picker_player()->get_player_nr());
			row->set_cell(1, fleet_picker_line_name(cnv->get_line()));
			row->set_cell(2, (sint64)cnv->get_vehicle_count());
			char depot[192];
			fleet_consist_home_depot_text(cnv, depot, sizeof(depot));
			row->set_cell(3, depot);
			row->selected = cnv == current;
			row->set_disabled(!consist_is_applicable(cnv));
		}
		if (list.get_count() == 0)
		{
			list.new_component<fleet_row_t>(1);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row != NULL)
			{
				row->set_cell(0, translator::translate("No consist is available."));
				row->set_disabled(true);
			}
		}
	}

	void report(const vector_tpl<sint32> &selection) OVERRIDE
	{
		if (selection.empty()  ||  (uint32)selection[0] >= convoys.get_count()
			||  !consist_is_applicable(convoys[selection[0]]))
		{
			return;
		}
		host->picker_consist_chosen(convoys[selection[0]], purpose);
	}

	void append_row_keys(vector_tpl<uint64> &keys) const OVERRIDE
	{
		for (const convoihandle_t cnv : convoys)
		{
			keys.append(1 + (uint64)cnv.get_id());
		}
	}

public:
	fleet_consist_picker_model_t(fleet_picker_host_t *host, sint32 purpose, const char *title,
		convoihandle_t exclude, const fleet_consist_filter_t *filter) :
		host(host), host_id(host->get_picker_instance_id()), purpose(purpose), title(title),
		filter(filter), exclude(exclude)
	{
	}

	player_t *get_player() const OVERRIDE { return host->get_picker_player(); }
	const char *get_title() const OVERRIDE { return title; }
	uint8 get_column_count() const OVERRIDE { return 4; }
	const char *get_column_title(uint8 column) const OVERRIDE
	{
		static const char *const titles[4] = { "Consist", "Line", "Vehicles", "Home depot" };
		return column < 4 ? titles[column] : "";
	}
	scr_coord_val get_column_width(uint8 column) const OVERRIDE
	{
		static const scr_coord_val widths[4] = { 240, 140, 75, 190 };
		return column < 4 ? widths[column] : 0;
	}
	scr_coord_val get_minimum_width() const OVERRIDE { return 700; }
	bool has_filter() const OVERRIDE { return filter != NULL; }
	const char *get_filter_tooltip() const OVERRIDE
	{
		return "Tick to list every consist. The consists that do not apply to this choice are shown in grey and cannot be chosen. Clear to list only the consists that apply.";
	}
	bool is_host_live() const OVERRIDE { return fleet_picker_host_is_live(host, host_id); }
};


/** Model for a depot picker. */
class fleet_depot_picker_model_t : public fleet_picker_model_t
{
	fleet_picker_host_t *host;
	uint32 host_id;
	sint32 purpose;
	const char *title;
	bool allow_none;
	vector_tpl<depot_t *> candidates;
	vector_tpl<depot_t *> depots;

	void collect_candidates(bool, waytype_t) OVERRIDE
	{
		depots.clear();
		for (depot_t *const depot : candidates)
		{
			depots.append(depot);
		}
	}

	void sort_candidates(uint8 column, bool reverse) OVERRIDE
	{
		if (column >= 3)
		{
			return;
		}
		std::sort(depots.begin(), depots.end(), [column](const depot_t *a, const depot_t *b) {
			int cmp = 0;
			switch (column)
			{
				case 0: cmp = strcmp(a->get_name(), b->get_name()); break;
				case 1: cmp = strcmp(a->get_pos().get_2d().get_fullstr(), b->get_pos().get_2d().get_fullstr()); break;
				case 2: cmp = strcmp(gui_waytype_tab_panel_t::get_translated_waytype_name(a->get_wegtyp()),
					gui_waytype_tab_panel_t::get_translated_waytype_name(b->get_wegtyp())); break;
			}
			if (cmp == 0)
			{
				cmp = strcmp(a->get_name(), b->get_name());
			}
			return cmp < 0;
		});
		if (reverse)
		{
			std::reverse(depots.begin(), depots.end());
		}
	}

	void fill_rows(gui_scrolled_list_t &list, const scr_coord_val *widths) OVERRIDE
	{
		depot_t *const current = host->picker_current_depot(purpose);
		if (allow_none)
		{
			list.new_component<fleet_row_t>(3);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row != NULL)
			{
				row->set_column_widths(widths, 3);
				row->set_cell(0, translator::translate("No depot"), SYSCOL_TEXT_INACTIVE);
				row->set_cell(1, "-");
				row->set_cell(2, "-");
				row->selected = current == NULL;
			}
		}
		for (depot_t *const depot : depots)
		{
			list.new_component<fleet_row_t>(3);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row == NULL)
			{
				continue;
			}
			row->set_column_widths(widths, 3);
			row->set_cell(0, depot->get_name(), minimap_t::get_depot_color(depot->get_typ()));
			row->set_cell(1, depot->get_pos().get_2d().get_fullstr());
			row->set_cell(2, gui_waytype_tab_panel_t::get_translated_waytype_name(depot->get_wegtyp()));
			row->selected = depot == current;
		}
		if (list.get_count() == 0)
		{
			list.new_component<fleet_row_t>(1);
			fleet_row_t *const row = dynamic_cast<fleet_row_t *>(list.get_element((sint32)list.get_count() - 1));
			if (row != NULL)
			{
				row->set_cell(0, translator::translate("No depot is available."));
				row->set_disabled(true);
			}
		}
	}

	void report(const vector_tpl<sint32> &selection) OVERRIDE
	{
		if (selection.empty())
		{
			return;
		}
		uint32 index = (uint32)selection[0];
		if (allow_none)
		{
			if (index == 0)
			{
				host->picker_depot_chosen(NULL, purpose);
				return;
			}
			index--;
		}
		if (index < depots.get_count())
		{
			host->picker_depot_chosen(depots[index], purpose);
		}
	}

	void append_row_keys(vector_tpl<uint64> &keys) const OVERRIDE
	{
		// The No depot row uses 0; depot addresses are never 0.
		if (allow_none)
		{
			keys.append(0);
		}
		for (depot_t *const depot : depots)
		{
			keys.append((uint64)(size_t)depot);
		}
	}

public:
	fleet_depot_picker_model_t(fleet_picker_host_t *host, sint32 purpose, const char *title,
		const vector_tpl<depot_t *> &candidates, bool allow_none) :
		host(host), host_id(host->get_picker_instance_id()), purpose(purpose), title(title),
		allow_none(allow_none), candidates(candidates)
	{
	}

	player_t *get_player() const OVERRIDE { return host->get_picker_player(); }
	const char *get_title() const OVERRIDE { return title; }
	uint8 get_column_count() const OVERRIDE { return 3; }
	const char *get_column_title(uint8 column) const OVERRIDE
	{
		static const char *const titles[3] = { "Depot", "Position", "Waytype" };
		return column < 3 ? titles[column] : "";
	}
	scr_coord_val get_column_width(uint8 column) const OVERRIDE
	{
		static const scr_coord_val widths[3] = { 230, 90, 80 };
		return column < 3 ? widths[column] : 0;
	}
	scr_coord_val get_minimum_width() const OVERRIDE { return 520; }
	bool is_host_live() const OVERRIDE { return fleet_picker_host_is_live(host, host_id); }
};

/**
 * Host of the policy line-scope picker. It holds the policy identity, reports
 * the chosen line set through the shared line picker, and sends the policy
 * action on Save. The picker model owns this object, so its lifetime is the
 * picker's lifetime.
 */
static uint32 next_policy_scope_instance = 0;

static void send_policy_action(player_t *player, uint8 policy_nr,
	const player_t::fleet_policy_t &policy, const vehicle_desc_t *target);

class fleet_policy_scope_host_t : public fleet_picker_host_t, public fleet_line_filter_t
{
	player_t *player;
	uint8 policy_nr;
	const vehicle_desc_t *policy_type;
	vector_tpl<linehandle_t> selected_lines;
	bool all_lines;
	uint32 instance_id;

public:
	fleet_policy_scope_host_t(player_t *player, uint8 policy_nr, const vehicle_desc_t *policy_type) :
		player(player), policy_nr(policy_nr), policy_type(policy_type),
		all_lines(true), instance_id(++next_policy_scope_instance)
	{
		const player_t::fleet_policy_t *policy = policy_type != NULL
			? player->find_fleet_policy(policy_nr, policy_type->get_name()) : NULL;
		if (policy == NULL)
		{
			policy = player->find_fleet_policy(policy_nr, "");
		}
		if (policy != NULL)
		{
			all_lines = policy->all_lines != 0;
			if (!all_lines)
			{
				for (const uint16 id : policy->line_ids)
				{
					for (const linehandle_t line : player->simlinemgmt.get_line_list())
					{
						if (line.is_bound()  &&  line.get_id() == id)
						{
							selected_lines.append(line);
							break;
						}
					}
				}
			}
		}
		register_fleet_picker_host(this);
	}

	~fleet_policy_scope_host_t() OVERRIDE
	{
		unregister_fleet_picker_host(this);
	}

	player_t *get_picker_player() const OVERRIDE { return player; }
	uint32 get_picker_instance_id() const OVERRIDE { return instance_id; }

	bool is_active() const OVERRIDE { return policy_type != NULL; }

	bool accepts(linehandle_t line) const OVERRIDE
	{
		if (policy_type == NULL  ||  !line.is_bound())
		{
			return true;
		}
		for (const convoihandle_t cnv : world()->convoys())
		{
			if (!cnv.is_bound()  ||  cnv->get_owner() != player
				||  !cnv->get_line().is_bound()  ||  cnv->get_line().get_id() != line.get_id())
			{
				continue;
			}
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				if (cnv->get_vehicle(i)->get_desc() == policy_type)
				{
					return true;
				}
			}
		}
		return false;
	}

	void picker_current_lines(sint32, vector_tpl<linehandle_t> &lines, bool &all) const OVERRIDE
	{
		lines = selected_lines;
		all = all_lines;
	}

	void picker_lines_chosen(const vector_tpl<linehandle_t> &lines, bool all, sint32) OVERRIDE
	{
		const player_t::fleet_policy_t *saved = policy_type != NULL
			? player->find_fleet_policy(policy_nr, policy_type->get_name()) : NULL;
		if (saved == NULL)
		{
			saved = player->find_fleet_policy(policy_nr, "");
		}
		player_t::fleet_policy_t policy = saved != NULL ? *saved : player_t::fleet_policy_t();
		policy.policy_nr = policy_nr;
		if (policy_type != NULL)
		{
			strncpy(policy.type_name, policy_type->get_name(), lengthof(policy.type_name) - 1);
			policy.type_name[lengthof(policy.type_name) - 1] = 0;
		}
		policy.all_lines = all ? 1 : 0;
		policy.line_ids.clear();
		if (!all)
		{
			for (const linehandle_t line : lines)
			{
				if (line.is_bound())
				{
					policy.line_ids.append(line.get_id());
				}
			}
		}
		const vehicle_desc_t *const target = policy.target_type_name[0] != 0
			? vehicle_builder_t::get_info(policy.target_type_name) : NULL;
		send_policy_action(player, policy_nr, policy, target);
	}
};

// The ordering of the Fleet Status values follows the Fleet Status model:
// for sale, mothballed, under overhaul, in maintenance, replenishing,
// stored, laid over, in service.
static uint8 fleet_status_of(const vehicle_t *v)
{
	if (world()->get_second_hand_market() != NULL)
	{
		for (const second_hand_listing_t *listing : world()->get_second_hand_market()->get_listings())
		{
			if (listing->vehicle == v  &&  listing->seller_nr == v->get_owner_nr())
			{
				return 0;
			}
		}
	}
	if (v->get_is_mothballed())
	{
		return 1;
	}
	if (v->get_depot_job_type() == vehicle_t::depot_job_type_overhaul)
	{
		return 2;
	}
	if (v->get_depot_job_type() == vehicle_t::depot_job_type_maintenance  ||  v->get_depot_job_type() == vehicle_t::depot_job_type_unknown)
	{
		if (v->has_depot_job())
		{
			return 3;
		}
	}
	if (!v->has_depot_job()  &&  v->get_depot_release_time() > world()->get_ticks())
	{
		return 4;
	}
	const convoi_t *cnv = v->get_convoi();
	if (cnv != NULL)
	{
		switch (cnv->get_state())
		{
			case convoi_t::OVERHAUL: return 2;
			case convoi_t::MAINTENANCE: return 3;
			case convoi_t::REPLENISHING: return 4;
			case convoi_t::INITIAL: return 5;
			case convoi_t::LAYOVER:
			case convoi_t::AWAITING_TRIGGER:
			case convoi_t::AWAITING_RECOMBINATION: return 6;
			default: break;
		}
	}
	else
	{
		return 5;
	}
	return 7;
}

static const char *fleet_status_name(uint8 status)
{
	static const char *const names[fleet_management_frame_t::fleet_status_count] = {
		"For sale", "Mothballed", "Under overhaul", "In maintenance",
		"Replenishing", "Stored", "Laid over", "In service"
	};
	return translator::translate(names[status < fleet_management_frame_t::fleet_status_count ? status : 7]);
}

// Text of the Where column: the Consist name, or Stored for a loose vehicle.
static const char *fleet_item_where(const vehicle_t *v)
{
	const convoi_t *cnv = v->get_convoi();
	return cnv != NULL ? cnv->get_name() : translator::translate("Loose");
}

// The counter that the Since overhaul column shows. A type uses either a
// distance or a time interval; when it uses neither, the counter is zero.
static uint32 fleet_item_since_overhaul(const vehicle_t *v)
{
	if (v->get_desc()->get_max_distance_between_overhauls() > 0)
	{
		return v->get_km_since_last_overhaul();
	}
	if (v->get_desc()->get_max_months_between_overhauls() > 0)
	{
		return v->get_months_since_last_overhaul();
	}
	return 0;
}

// Format an age in months into one or two lines that state their units. An age
// of one year or less takes one line in months. A longer age takes one line in
// years and, when whole months are left over, a second line in months.
static void fleet_format_age(char *first, size_t first_size, char *second, size_t second_size, sint32 months)
{
	if (months < 0)
	{
		months = 0;
	}
	second[0] = 0;
	if (months > 12)
	{
		const sint32 years = months / 12;
		const sint32 remainder = months % 12;
		snprintf(first, first_size, translator::translate(years == 1 ? "%i year" : "%i years"), years);
		if (remainder > 0)
		{
			snprintf(second, second_size, translator::translate(remainder == 1 ? "%i month" : "%i months"), remainder);
		}
	}
	else
	{
		snprintf(first, first_size, translator::translate(months == 1 ? "%i month" : "%i months"), months);
	}
}

// Text of the Since overhaul column: the vehicle's active overhaul counter
// with its unit, or empty when the type has no overhaul interval.
static void fleet_format_since_overhaul(char *buffer, size_t size, const vehicle_t *v)
{
	if (v->get_desc()->get_max_distance_between_overhauls() > 0)
	{
		snprintf(buffer, size, translator::translate("%u km"), v->get_km_since_last_overhaul());
	}
	else if (v->get_desc()->get_max_months_between_overhauls() > 0)
	{
		snprintf(buffer, size, translator::translate("%u months"), v->get_months_since_last_overhaul());
	}
	else
	{
		buffer[0] = 0;
	}
}

// One cell of the Vehicles table. It draws the row's background band and the
// table borders, then its text. The Age cell uses the second line to show
// months below years for a vehicle older than one year.
class fleet_item_cell_t : public gui_table_cell_buf_t
{
	cbuffer_t second_line;
	bool two_lines = false;
	scr_coord_val first_width = 0;
	scr_coord_val second_width = 0;

public:
	fleet_item_cell_t() : gui_table_cell_buf_t("")
	{
		set_padding(scr_size(0, 0));
	}

	void set_cell_band(PIXVAL band)
	{
		set_bgcolor(band);
		set_border_bottom_right(true);
	}

	void set_cell_text(const char *first, const char *second = NULL)
	{
		buf().clear();
		buf().append(first);
		first_width = proportional_string_width(buf().get_str());
		second_line.clear();
		if (second != NULL)
		{
			second_line.append(second);
			second_width = proportional_string_width(second_line.get_str());
			two_lines = true;
		}
		else
		{
			second_width = 0;
			two_lines = false;
		}
		update();
	}

	scr_size get_min_size() const OVERRIDE
	{
		return scr_size(fixed_width ? fixed_width : max(first_width, second_width) + 2 * FLEET_CELL_PADDING,
			(two_lines ? 2 : 1) * D_LABEL_HEIGHT + 4);
	}

	void draw(scr_coord offset) OVERRIDE
	{
		const scr_coord p = pos + offset;
		display_fillbox_wh_clip_rgb(p.x, p.y, get_size().w, get_size().h, bgcolor, true);
		if (border_bottom_right)
		{
			display_fillbox_wh_clip_rgb(p.x, p.y + get_size().h - 1, get_size().w, 1, border_color, true);
			display_fillbox_wh_clip_rgb(p.x + get_size().w - 1, p.y, 1, get_size().h, border_color, true);
		}
		const scr_coord text_pos(p.x + FLEET_CELL_PADDING, p.y + 2);
		display_proportional_clip_rgb(text_pos.x, text_pos.y, get_text_pointer(), ALIGN_LEFT, SYSCOL_TEXT, true);
		if (two_lines)
		{
			display_proportional_clip_rgb(text_pos.x, text_pos.y + D_LABEL_HEIGHT, second_line.get_str(), ALIGN_LEFT, SYSCOL_TEXT, true);
		}
	}
};

// One row of the Vehicles table: six shaded cells sharing the column widths.
// Consecutive rows use the two table-data background colours.
class fleet_item_row_t : public gui_aligned_container_t
{
	fleet_item_cell_t cells[6];

public:
	fleet_item_row_t(PIXVAL band)
	{
		set_table_layout(6, 1);
		set_margin(scr_size(0, 0), scr_size(0, 0));
		set_spacing(scr_size(0, 0));
		for (uint8 c = 0; c < 6; c++)
		{
			cells[c].set_cell_band(band);
			add_component(&cells[c]);
		}
	}

	void set_column_widths(const scr_coord_val *widths)
	{
		for (uint8 c = 0; c < 6; c++)
		{
			cells[c].set_fixed_width(widths[c]);
		}
	}

	fleet_item_cell_t &cell(uint8 column) { return cells[column]; }
};

// Order two Fleet Items by one column of the Vehicles table. Jobs sort before
// idle vehicles, then by queue position and remaining time.
static sint32 compare_fleet_items(const vehicle_t *a, const vehicle_t *b, uint8 column)
{
	switch (column)
	{
		case 1:
		{
			const uint8 status_a = fleet_status_of(a);
			const uint8 status_b = fleet_status_of(b);
			return status_a < status_b ? -1 : (status_a > status_b ? 1 : 0);
		}
		case 2:
		{
			const sint32 age_a = world()->get_current_month() - a->get_purchase_time();
			const sint32 age_b = world()->get_current_month() - b->get_purchase_time();
			return age_a < age_b ? -1 : (age_a > age_b ? 1 : 0);
		}
		case 3:
		{
			const uint32 km_a = a->get_km_since_new();
			const uint32 km_b = b->get_km_since_new();
			return km_a < km_b ? -1 : (km_a > km_b ? 1 : 0);
		}
		case 4:
		{
			const uint32 used_a = fleet_item_since_overhaul(a);
			const uint32 used_b = fleet_item_since_overhaul(b);
			return used_a < used_b ? -1 : (used_a > used_b ? 1 : 0);
		}
		case 5:
		{
			const bool job_a = a->has_depot_job();
			const bool job_b = b->has_depot_job();
			if (job_a != job_b)
			{
				return job_a ? -1 : 1;
			}
			if (!job_a)
			{
				return 0;
			}
			const uint32 queue_a = a->get_depot_queue_index();
			const uint32 queue_b = b->get_depot_queue_index();
			if (queue_a != queue_b)
			{
				return queue_a < queue_b ? -1 : 1;
			}
			const sint64 release_a = a->get_depot_release_time();
			const sint64 release_b = b->get_depot_release_time();
			return release_a < release_b ? -1 : (release_a > release_b ? 1 : 0);
		}
		default:
			return strcmp(fleet_item_where(a), fleet_item_where(b));
	}
}

struct fleet_type_data_t
{
	const vehicle_desc_t *desc = NULL;
	uint16 count = 0;
	uint16 status[fleet_management_frame_t::fleet_status_count] = { 0 };
	uint16 due_maintenance = 0, due_overhaul = 0;
	sint64 fixed_cost = 0;       // sum of the monthly fixed cost
	sint64 staff_cost = 0;       // sum of the monthly staff wages
	sint64 running_cost = 0;     // sum of the running cost per kilometre
	sint64 fuel_cost = 0;        // sum of the fuel cost per kilometre
	sint64 staff_cost_per_vehicle = 0;
	sint64 value = 0;
	sint32 age_sum = 0;
	vector_tpl<vehicle_t *> vehicles;
	vector_tpl<linehandle_t> lines;
	vector_tpl<depot_t *> depots;
};

// Fuel cost per kilometre for one vehicle of this type at its design speed.
// Fuel duty is included, as in the vehicle specification. The quantity is
// computed per vehicle so that the sum over a type is the type's fleet total.
static sint64 fleet_fuel_cost_per_km(const vehicle_desc_t *desc)
{
	const sint64 fuel_per_km = desc->get_reference_fuel_per_km(0);
	const sint64 divider = world()->get_settings().get_fuel_unit_cost_divider();
	if (fuel_per_km <= 0  ||  divider <= 0)
	{
		return 0;
	}
	return ((sint64)desc->get_fuel_cost_per_unit(0) + desc->get_fuel_duty_per_unit(0))
		* fuel_per_km / divider;
}

static void count_fleet_item(fleet_type_data_t &data, vehicle_t *v)
{
	data.count++;
	data.status[fleet_status_of(v)]++;
	data.fixed_cost += v->get_fixed_cost(world());
	data.staff_cost += data.staff_cost_per_vehicle;
	data.running_cost += v->get_running_cost(world());
	data.fuel_cost += fleet_fuel_cost_per_km(v->get_desc());
	data.value += v->get_desc()->get_value();
	data.age_sum += world()->get_current_month() - v->get_purchase_time();
	if (v->is_maintenance_needed()) data.due_maintenance++;
	if (v->is_overhaul_due()) data.due_overhaul++;
	data.vehicles.append(v);
}

// Collect every vehicle that the player owns, in the three places where the
// game keeps them.
static void collect_owned_vehicles(player_t *player, vector_tpl<vehicle_t*> &owned)
{
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (cnv.is_bound()  &&  cnv->get_owner() == player)
		{
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				owned.append(cnv->get_vehicle(i));
			}
		}
	}
	for (depot_t *const dep : depot_t::get_depot_list())
	{
		if (dep->get_owner_nr() == player->get_player_nr())
		{
			for (vehicle_t *const v : dep->get_vehicle_list())
			{
				owned.append(v);
			}
		}
	}
	if (world()->get_second_hand_market() != NULL)
	{
		for (const second_hand_listing_t *listing : world()->get_second_hand_market()->get_listings())
		{
			if (listing->seller_nr == player->get_player_nr()  &&  listing->vehicle != NULL)
			{
				owned.append(listing->vehicle);
			}
		}
	}
}

static fleet_type_data_t *find_fleet_type(vector_tpl<fleet_type_data_t> &types, const vehicle_desc_t *desc)
{
	for (uint32 t = 0; t < types.get_count(); t++)
	{
		if (types[t].desc == desc)
		{
			return &types[t];
		}
	}
	types.append(fleet_type_data_t());
	fleet_type_data_t *data = &types.back();
	data->desc = desc;
	data->staff_cost_per_vehicle = desc->get_staff_cost(world(), world()->get_timeline_year_month());
	return data;
}

// Collect every vehicle that the player owns, wherever it is, and group the
// vehicles by descriptor. The three sources are exclusive.
static void collect_fleet_types(player_t *player, vector_tpl<fleet_type_data_t> &types)
{
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player)
		{
			continue;
		}
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *v = cnv->get_vehicle(i);
			fleet_type_data_t *data = find_fleet_type(types, v->get_desc());
			count_fleet_item(*data, v);
			if (cnv->get_line().is_bound()  &&  !data->lines.is_contained(cnv->get_line()))
			{
				data->lines.append(cnv->get_line());
			}
		}
	}

	for (depot_t *const dep : depot_t::get_depot_list())
	{
		if (dep->get_owner_nr() != player->get_player_nr())
		{
			continue;
		}
		for (vehicle_t *const v : dep->get_vehicle_list())
		{
			fleet_type_data_t *data = find_fleet_type(types, v->get_desc());
			count_fleet_item(*data, v);
			if (!data->depots.is_contained(dep))
			{
				data->depots.append(dep);
			}
		}
	}

	if (world()->get_second_hand_market() != NULL)
	{
		for (const second_hand_listing_t *listing : world()->get_second_hand_market()->get_listings())
		{
			if (listing->seller_nr != player->get_player_nr()  ||  listing->vehicle == NULL)
			{
				continue;
			}
			vehicle_t *v = listing->vehicle;
			fleet_type_data_t *data = find_fleet_type(types, v->get_desc());
			count_fleet_item(*data, v);
			const grund_t *gr = world()->lookup(listing->origin_depot);
			if (gr != NULL  &&  gr->get_depot() != NULL  &&  !data->depots.is_contained(gr->get_depot()))
			{
				data->depots.append(gr->get_depot());
			}
		}
	}
}

struct fleet_cost_estimate_t
{
	sint64 purchase = 0;
	sint64 upgrade = 0;
	sint64 proceeds = 0;
	sint64 delivery = 0;
	sint64 fixed_delta = 0;

	sint64 net() const { return purchase + upgrade + delivery - proceeds; }
};

// The amount the replacement pays for a matching second-hand vehicle, or -1
// when no suitable listing from another company remains. The chosen listing is
// recorded in `used_listing_ids` so one listing cannot price two recipe slots.
static sint64 second_hand_purchase_price(player_t *player, const convoihandle_t &cnv,
	const vehicle_desc_t *target, vector_tpl<uint32> &used_listing_ids)
{
	second_hand_market_t *const market = world()->get_second_hand_market();
	if (market == NULL)
	{
		return -1;
	}
	const koord3d release = cnv->get_home_depot();
	for (const second_hand_listing_t *const listing : market->get_listings())
	{
		if (listing->vehicle == NULL  ||  listing->vehicle->get_desc() != target
			||  listing->seller_nr == player->get_player_nr()
			||  world()->get_player(listing->seller_nr) == NULL
			||  used_listing_ids.is_contained(listing->id))
		{
			continue;
		}
		used_listing_ids.append(listing->id);
		sint64 price = listing->price;
		if (release != koord3d::invalid)
		{
			price += listing->vehicle->calc_delivery_cost(listing->origin_depot, release);
		}
		if (listing->vehicle->get_is_mothballed())
		{
			price += world()->calc_adjusted_monthly_figure(listing->vehicle->get_fixed_cost(world()));
		}
		return price;
	}
	return -1;
}

static fleet_cost_estimate_t estimate_recipe(player_t *player, const convoihandle_t &cnv,
	const vector_tpl<const vehicle_desc_t*> &recipe, uint8 disposal, bool force_new,
	bool purchase_second_hand, const koord3d &receiving)
{
	fleet_cost_estimate_t result;
	const bool retain = disposal == replace_data_t::disposal_retain;
	vector_tpl<uint32> used_listing_ids;
	vector_tpl<bool> consumed;
	for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
	{
		consumed.append(false);
	}
	for (const vehicle_desc_t *target : recipe)
	{
		if (target == NULL)
		{
			continue;
		}
		bool matched = false;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			if (!consumed[i]  &&  cnv->get_vehicle(i)->get_desc() == target)
			{
				consumed[i] = true;
				matched = true;
				break;
			}
		}
		if (matched)
		{
			continue;
		}
		if (!retain)
		{
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				if (consumed[i])
				{
					continue;
				}
				const vehicle_desc_t *old = cnv->get_vehicle(i)->get_desc();
				for (uint8 u = 0; u < old->get_upgrades_count(); u++)
				{
					if (old->get_upgrades(u) == target)
					{
						const sint64 price = target->get_upgrade_price();
						result.upgrade += price;
						result.fixed_delta += target->get_fixed_cost(world()) - old->get_fixed_cost(world());
						consumed[i] = true;
						matched = true;
						break;
					}
				}
				if (matched)
				{
					break;
				}
			}
		}
		if (matched)
		{
			continue;
		}
		if (!force_new)
		{
			for (depot_t *const dep : depot_t::get_depot_list())
			{
				if (dep->get_owner_nr() == player->get_player_nr()  &&  dep->find_oldest_newest(target, true) != NULL)
				{
					matched = true;
					break;
				}
			}
		}
		if (matched)
		{
			continue;
		}
		if (purchase_second_hand)
		{
			const sint64 second_hand_price = second_hand_purchase_price(player, cnv, target, used_listing_ids);
			result.purchase += second_hand_price >= 0 ? second_hand_price : target->get_value();
		}
		else
		{
			result.purchase += target->get_value();
		}
		result.fixed_delta += target->get_fixed_cost(world());
	}

	koord3d release = cnv->get_home_depot();
	if (release == koord3d::invalid  &&  cnv->get_schedule() != NULL)
	{
		for (const schedule_entry_t &entry : cnv->get_schedule()->entries)
		{
			const grund_t *gr = world()->lookup(entry.pos);
			if (gr != NULL  &&  gr->get_depot() != NULL)
			{
				release = entry.pos;
				break;
			}
		}
	}
	depot_t *receiving_depot = NULL;
	if (receiving != koord3d::invalid)
	{
		const grund_t *gr = world()->lookup(receiving);
		receiving_depot = gr != NULL ? gr->get_depot() : NULL;
	}
	for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
	{
		if (consumed[i])
		{
			continue;
		}
		vehicle_t *const old = cnv->get_vehicle(i);
		if (retain)
		{
			if (receiving_depot != NULL  &&  receiving_depot->get_owner_nr() == player->get_player_nr()
				&&  receiving_depot->is_suitable_for(old)  &&  receiving != release
				&&  player->can_afford(old->calc_delivery_cost(release, receiving)))
			{
				result.delivery += old->calc_delivery_cost(release, receiving);
			}
		}
		else if (disposal == replace_data_t::disposal_scrap)
		{
			result.proceeds += old->calc_scrap_value();
			result.fixed_delta -= old->get_fixed_cost(world());
		}
		else
		{
			// A listed vehicle remains owned until it sells, so the replacement
			// books no proceeds and the fixed cost stays for now.
		}
	}
	return result;
}

// The sum of the raw vehicle lengths of a descriptor list, the same total that
// convoi_t::get_length() reports for a running consist of those vehicles.
static uint32 desc_list_length(const vector_tpl<const vehicle_desc_t*> &descs)
{
	uint32 length = 0;
	for (const vehicle_desc_t *desc : descs)
	{
		length += desc->get_length();
	}
	return length;
}

// The station tiles a descriptor list occupies, by the same rule as
// convoi_t::get_tile_length(): every vehicle but the last counts its full
// length, and the last counts at least half a tile of margin.
static uint16 desc_list_tile_length(const vector_tpl<const vehicle_desc_t*> &descs)
{
	if (descs.empty())
	{
		return 0;
	}
	uint32 carunits = 0;
	for (uint32 i = 0; i < descs.get_count() - 1; i++)
	{
		carunits += descs[i]->get_length();
	}
	carunits += max(CARUNITS_PER_TILE / 2, descs[descs.get_count() - 1]->get_length());
	return (uint16)((carunits + CARUNITS_PER_TILE - 1) / CARUNITS_PER_TILE);
}

void send_fleet_action(player_t *player, uint8 action, const fleet_action_settings_t &settings)
{
	tool_t *tool = create_tool(TOOL_FLEET_ACTION | SIMPLE_TOOL);
	cbuffer_t line_scope;
	if (!settings.line_ids.empty())
	{
		for (uint32 i = 0; i < settings.line_ids.get_count(); i++)
		{
			line_scope.printf(i == 0 ? "%u" : ",%u", settings.line_ids[i]);
		}
	}
	else if (settings.line_id != 0)
	{
		line_scope.printf("%u", settings.line_id);
	}
	else
	{
		line_scope.append("0");
	}
	cbuffer_t param;
	param.printf("%u|%u|%s|%s|%s|%i,%i,%i|%u|%u|%u|%s|%s|%u|%s|%s|%s|%u",
		action, player->get_player_nr(),
		settings.source != NULL ? settings.source->get_name() : "",
		settings.target != NULL ? settings.target->get_name() : "",
		line_scope.get_str(),
		settings.depot_pos.x, settings.depot_pos.y, settings.depot_pos.z,
		settings.flags, settings.timing, settings.recipient_line, settings.extra,
		settings.target != NULL ? settings.target->get_name() : "", settings.convoy_id,
		settings.composition, settings.policy_type, settings.policy_lines, settings.policy_all_lines);
	tool->set_default_param(param);
	world()->set_tool(tool, player);
	delete tool;
}

/** Sends one policy definition, used by both the editor and the policy rows. */
static void send_policy_action(player_t *player, uint8 policy_nr, const player_t::fleet_policy_t &policy, const vehicle_desc_t *target)
{
	fleet_action_settings_t settings;
	settings.target = target;
	snprintf(settings.extra, lengthof(settings.extra),
		"%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
		policy_nr, policy.mode, policy.least_busy_depot, policy.prefer_new_stock,
		policy.retirement_type_months_enabled, policy.retirement_type_months,
		policy.service_maintenance, policy.service_overhaul, policy.service_any,
		policy.condition_availability, policy.availability_threshold,
		policy.condition_mileage, policy.mileage_threshold, policy.condition_any,
		policy.retirement_action, policy.overhaul_option, policy.automatic_confirmed);
	strncpy(settings.policy_type, policy.type_name, lengthof(settings.policy_type) - 1);
	settings.policy_type[lengthof(settings.policy_type) - 1] = 0;
	settings.policy_all_lines = policy.all_lines ? 1 : 0;
	settings.policy_lines[0] = 0;
	if (!policy.all_lines)
	{
		cbuffer_t lines;
		for (uint32 i = 0; i < policy.line_ids.get_count(); i++)
		{
			lines.printf(i == 0 ? "%u" : ",%u", policy.line_ids[i]);
		}
		strncpy(settings.policy_lines, lines.get_str(), lengthof(settings.policy_lines) - 1);
		settings.policy_lines[lengthof(settings.policy_lines) - 1] = 0;
	}
	send_fleet_action(player, 11, settings);
}

fleet_policy_advice_t::fleet_policy_advice_t(const char *text, const fleet_plan_draft_t &draft) :
	news_window(text, env_t::default_window_title_color), draft(draft)
{
	set_table_layout(1, 0);
	if (!draft.convoys.empty())
	{
		bt_review.init(button_t::roundbox, "Review plan...");
		bt_review.add_listener(this);
		add_component(&bt_review);
	}
	reset_min_windowsize();
}

bool fleet_policy_advice_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component != &bt_review)
	{
		return false;
	}
	create_win(new fleet_plan_frame_t(welt->get_active_player(), draft), w_info, magic_none);
	destroy_win(this);
	return true;
}

static fleet_plan_draft_t evaluate_policy(player_t *player, const player_t::fleet_policy_t &policy, uint8 policy_nr)
{
	fleet_plan_draft_t draft;
	draft.source = vehicle_builder_t::get_info(policy.target_type_name);
	draft.target = draft.source;
	const sint32 month = world()->get_current_month();
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player  ||  cnv->get_vehicle_count() == 0
			||  cnv->get_state() == convoi_t::INITIAL)
		{
			continue;
		}
		if (policy.all_lines == 0  &&  (!cnv->get_line().is_bound()
			||  !policy.line_ids.is_contained(cnv->get_line().get_id())))
		{
			continue;
		}
		bool matched = false;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			vehicle_t *const v = cnv->get_vehicle(i);
			if (v->has_depot_job())
			{
				continue;
			}
			if (policy.type_name[0] != 0  &&  strcmp(v->get_desc()->get_name(), policy.type_name) != 0)
			{
				continue;
			}
			bool type_group = true;
			if (policy.retirement_type_months_enabled)
			{
				const sint32 retire = v->get_desc()->get_retire_year_month();
				type_group = retire > 0  &&  retire - month <= policy.retirement_type_months;
			}
			const bool maintenance = v->is_maintenance_needed();
			const bool overhaul = v->is_overhaul_due();
			bool service_group = true;
			if (policy.service_maintenance  ||  policy.service_overhaul)
			{
				service_group = policy.service_any
					? (policy.service_maintenance && maintenance) || (policy.service_overhaul && overhaul)
					: (!policy.service_maintenance || maintenance) && (!policy.service_overhaul || overhaul);
			}
			const bool availability = v->get_availability() < policy.availability_threshold;
			const bool mileage = v->get_km_since_new() > policy.mileage_threshold;
			bool condition_group = true;
			if (policy.condition_availability  ||  policy.condition_mileage)
			{
				condition_group = policy.condition_any
					? (policy.condition_availability && availability) || (policy.condition_mileage && mileage)
					: (!policy.condition_availability || availability) && (!policy.condition_mileage || mileage);
			}
			if (type_group  &&  service_group  &&  condition_group)
			{
				matched = true;
				break;
			}
		}
		if (matched)
		{
			draft.convoys.append(cnv);
		}
	}
	draft.row_action = policy.retirement_action == player_t::fleet_policy_t::action_retire ? 3 : 0;
	snprintf(draft.reason, lengthof(draft.reason), "%s: %u Consists matched",
		translator::translate(player_t::fleet_policy_names[policy_nr]), draft.convoys.get_count());
	return draft;
}

void open_fleet_substitution(player_t *player, const vehicle_desc_t *source, uint32 convoy_id, uint16 line_id)
{
	if (player == NULL)
	{
		return;
	}
	fleet_action_settings_t settings;
	settings.source = source;
	settings.target = source;
	settings.convoy_id = convoy_id;
	settings.line_id = line_id;
	// A replacement starts as soon as the player confirms it. Immediate is the
	// expected default: the selected Consists go to a depot when empty and are
	// replaced there. The player can choose another timing in the window.
	settings.timing = replace_data_t::immediate;
	// The graphical substitution dialogue is the action window. It carries the
	// source Consist or line preset, so no Fleet Management window is opened.
	// A Consist or line preset opens the composition tab, which is the old
	// replacement window's whole-composition editing. The Fleet tab's
	// Replace type... action opens the type tab instead.
	create_win(scr_coord(0, 0), new fleet_replace_frame_t(player, 1, settings), w_info, magic_none, true);
}

fleet_action_frame_t::fleet_action_frame_t(player_t *player, uint8 action, const fleet_action_settings_t &settings) :
	gui_frame_t(translator::translate("Confirm fleet action"), player),
	player(player), action(action), settings(settings),
	sel_line(fleet_picker_line, player->get_player_nr(), "All lines"),
	sel_depot(fleet_picker_depot, player->get_player_nr(), "No depot chosen"),
	sel_recipient(fleet_picker_line, player->get_player_nr(), "No recipient line")
{
	instance_id = ++next_action_frame_instance;
	register_fleet_picker_host(this);

	for (depot_t *const depot : depot_t::get_depot_list())
	{
		if (depot->get_owner_nr() == player->get_player_nr())
		{
			depots.append(depot);
		}
	}
	for (const linehandle_t line : player->simlinemgmt.get_line_list())
	{
		if (settings.line_id != 0  &&  line.get_id() == settings.line_id)
		{
			action_lines.append(line);
			action_all_lines = false;
			break;
		}
	}
	if (settings.depot_pos != koord3d::invalid)
	{
		const grund_t *const gr = world()->lookup(settings.depot_pos);
		action_depot = gr != NULL ? gr->get_depot() : NULL;
	}
	for (const linehandle_t line : player->simlinemgmt.get_line_list())
	{
		if (settings.recipient_line != 0  &&  line.get_id() == settings.recipient_line)
		{
			action_recipient = line;
			break;
		}
	}

	set_table_layout(1, 0);

	add_component(&lb_summary);
	lb_summary.buf().printf(translator::translate("%s on %s."),
		translator::translate(fleet_action_summary_names[action < fleet_management_frame_t::max_actions ? action : 0]),
		settings.source != NULL ? translator::translate(settings.source->get_name()) : translator::translate("the whole Fleet"));
	lb_summary.update();

	// Only the fields that the action uses are added. A Withdraw or Scrap
	// action, for example, needs no replacement type, timing or disposal
	// option, so the dialogue does not offer them.
	const bool uses_line = action == 2 || action == 3 || action == 5 || action == 6
		|| action == 8 || action == 9 || action == 10;
	const bool uses_depot = action == 6;
	const bool uses_recipient = action == 6;
	const bool uses_timing = action == 10;
	const bool uses_disposal = action == 10;
	const bool uses_home_depot = action == 9 || action == 10;

	gui_aligned_container_t *form = add_table(2, 0);
	form->set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	form->set_shrink_to_min(true);

	if (uses_line)
	{
		form->new_component<gui_label_t>("Line");
		sel_line.add_listener(this);
		sel_line.set_tooltip("Choose the line whose Consists this action changes. All lines covers the whole company.");
		form->add_component(&sel_line);
	}
	if (uses_depot)
	{
		form->new_component<gui_label_t>("Receiving depot");
		sel_depot.add_listener(this);
		sel_depot.set_tooltip("The depot that receives the released vehicles.");
		form->add_component(&sel_depot);
	}
	if (uses_recipient)
	{
		form->new_component<gui_label_t>("Recipient line");
		sel_recipient.add_listener(this);
		sel_recipient.set_tooltip("The line that receives the vehicles of the released Consists.");
		form->add_component(&sel_recipient);
	}
	if (uses_timing)
	{
		form->new_component<gui_label_t>("When");
		gui_aligned_container_t *timing = form->add_table(3, 1);
		timing->set_spacing(scr_size(D_H_SPACE, 0));
		init_option_button(bt_timing_manual, "Manually");
		bt_timing_manual.set_tooltip("Apply the upgrade when each selected Consist is next manually sent to a depot.");
		bt_timing_manual.add_listener(this);
		timing->add_component(&bt_timing_manual);
		init_option_button(bt_timing_maintenance, "On maintenance");
		bt_timing_maintenance.set_tooltip("Apply the upgrade when each selected Consist next visits a depot for maintenance.");
		bt_timing_maintenance.add_listener(this);
		timing->add_component(&bt_timing_maintenance);
		init_option_button(bt_timing_overhaul, "On overhaul");
		bt_timing_overhaul.set_tooltip("Apply the upgrade when each selected Consist next visits a depot for an overhaul.");
		bt_timing_overhaul.add_listener(this);
		timing->add_component(&bt_timing_overhaul);
		form->end_table();
	}
	if (uses_disposal)
	{
		form->new_component<gui_label_t>("Removed vehicles");
		gui_aligned_container_t *disposal = form->add_table(3, 1);
		disposal->set_spacing(scr_size(D_H_SPACE, 0));
		init_option_button(bt_disposal_retain, "Retain in depot");
		bt_disposal_retain.set_tooltip("Keep the removed vehicles in the depot for future use.");
		bt_disposal_retain.add_listener(this);
		disposal->add_component(&bt_disposal_retain);
		init_option_button(bt_disposal_sale, "Put up for sale");
		bt_disposal_sale.set_tooltip("List the removed vehicles on the second-hand market at their sale value.");
		bt_disposal_sale.add_listener(this);
		disposal->add_component(&bt_disposal_sale);
		init_option_button(bt_disposal_scrap, "Scrap");
		bt_disposal_scrap.set_tooltip("Scrap the removed vehicles and book their scrap value.");
		bt_disposal_scrap.add_listener(this);
		disposal->add_component(&bt_disposal_scrap);
		form->end_table();
	}
	if (uses_home_depot)
	{
		form->new_component<gui_label_t>("Options");
		bt_home_depot.init(button_t::square_automatic, "Use home depot", scr_coord(0, 0),
			scr_size(180, D_BUTTON_HEIGHT));
		bt_home_depot.pressed = (settings.flags & fleet_flag_home_depot) != 0;
		bt_home_depot.set_tooltip(action == 9
			? "Send each Consist to its home depot rather than the nearest depot."
			: "Apply the upgrade at the home depot rather than the nearest depot.");
		bt_home_depot.add_listener(this);
		form->add_component(&bt_home_depot);
	}
	end_table();

	// Show the current scope choice in the selectors.
	if (uses_line)
	{
		sel_line.set_lines(action_lines, action_all_lines, "All lines");
	}
	if (uses_depot)
	{
		if (action_depot != NULL)
		{
			sel_depot.set_depot(action_depot);
		}
		else
		{
			sel_depot.set_empty("No depot chosen");
		}
	}
	if (uses_recipient)
	{
		if (action_recipient.is_bound())
		{
			sel_recipient.set_line(action_recipient);
		}
		else
		{
			sel_recipient.set_empty("No recipient line");
		}
	}

	add_component(&lb_cost);
	add_component(&lb_warnings);

	gui_aligned_container_t *buttons = add_table(2, 1);
	bt_confirm.init(button_t::roundbox, translator::translate("Confirm"));
	bt_confirm.add_listener(this);
	buttons->add_component(&bt_confirm);
	bt_cancel.init(button_t::roundbox, translator::translate("Cancel"));
	bt_cancel.add_listener(this);
	buttons->add_component(&bt_cancel);
	end_table();

	update_timing_buttons();
	update_disposal_buttons();
	update_preview();
	reset_min_windowsize();
}

fleet_action_frame_t::~fleet_action_frame_t()
{
	unregister_fleet_picker_host(this);
}

void fleet_action_frame_t::update_timing_buttons()
{
	bt_timing_manual.pressed = settings.timing == replace_data_t::manual;
	bt_timing_maintenance.pressed = settings.timing == replace_data_t::on_maintenance;
	bt_timing_overhaul.pressed = settings.timing == replace_data_t::on_overhaul;
}

void fleet_action_frame_t::update_disposal_buttons()
{
	bt_disposal_retain.pressed = (settings.flags & (fleet_flag_sell | fleet_flag_scrap)) == 0;
	bt_disposal_sale.pressed = (settings.flags & fleet_flag_sell) != 0;
	bt_disposal_scrap.pressed = (settings.flags & fleet_flag_scrap) != 0;
}

void fleet_action_frame_t::picker_lines_chosen(const vector_tpl<linehandle_t> &lines, bool all_lines, sint32 purpose)
{
	if (purpose == fleet_purpose_action_line)
	{
		action_lines = lines;
		action_all_lines = all_lines;
		sel_line.set_lines(action_lines, action_all_lines, "All lines");
	}
	else if (purpose == fleet_purpose_action_recipient)
	{
		action_recipient = lines.empty() ? linehandle_t() : lines[0];
		if (action_recipient.is_bound())
		{
			sel_recipient.set_line(action_recipient);
		}
		else
		{
			sel_recipient.set_empty("No recipient line");
		}
	}
	update_preview();
}

void fleet_action_frame_t::picker_depot_chosen(depot_t *depot, sint32 purpose)
{
	if (purpose == fleet_purpose_action_depot)
	{
		action_depot = depot;
		if (depot != NULL)
		{
			sel_depot.set_depot(depot);
		}
		else
		{
			sel_depot.set_empty("No depot chosen");
		}
	}
	update_preview();
}

bool fleet_action_frame_t::is_active() const
{
	return settings.source != NULL;
}

bool fleet_action_frame_t::accepts(linehandle_t line) const
{
	if (settings.source == NULL  ||  !line.is_bound())
	{
		return true;
	}
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player
			||  !cnv->get_line().is_bound()  ||  cnv->get_line().get_id() != line.get_id())
		{
			continue;
		}
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			if (cnv->get_vehicle(i)->get_desc() == settings.source)
			{
				return true;
			}
		}
	}
	return false;
}

void fleet_action_frame_t::picker_current_lines(sint32 purpose, vector_tpl<linehandle_t> &lines, bool &all_lines) const
{
	lines.clear();
	all_lines = false;
	if (purpose == fleet_purpose_action_line)
	{
		lines = action_lines;
		all_lines = action_all_lines;
	}
	else if (purpose == fleet_purpose_action_recipient  &&  action_recipient.is_bound())
	{
		lines.append(action_recipient);
	}
}

depot_t *fleet_action_frame_t::picker_current_depot(sint32 purpose) const
{
	return purpose == fleet_purpose_action_depot ? action_depot : NULL;
}

uint8 fleet_action_frame_t::selected_timing()
{
	if (action == 10)
	{
		if (bt_timing_manual.pressed)
		{
			return replace_data_t::manual;
		}
		if (bt_timing_overhaul.pressed)
		{
			return replace_data_t::on_overhaul;
		}
		if (bt_timing_maintenance.pressed)
		{
			return replace_data_t::on_maintenance;
		}
	}
	return settings.timing;
}

uint8 fleet_action_frame_t::selected_flags()
{
	uint8 flags = 0;
	if (action == 10)
	{
		if (bt_disposal_sale.pressed)
		{
			flags |= fleet_flag_sell;
		}
		else if (bt_disposal_scrap.pressed)
		{
			flags |= fleet_flag_scrap;
		}
		else
		{
			flags |= fleet_flag_retain;
		}
	}
	if ((action == 9 || action == 10)  &&  bt_home_depot.pressed)
	{
		flags |= fleet_flag_home_depot;
	}
	return flags;
}

koord3d fleet_action_frame_t::selected_depot()
{
	return action_depot != NULL ? action_depot->get_pos() : koord3d::invalid;
}

bool fleet_action_frame_t::line_matches(convoihandle_t cnv) const
{
	if (action_all_lines)
	{
		return true;
	}
	if (!cnv.is_bound()  ||  !cnv->get_line().is_bound())
	{
		return false;
	}
	for (const linehandle_t line : action_lines)
	{
		if (line.is_bound()  &&  line.get_id() == cnv->get_line().get_id())
		{
			return true;
		}
	}
	return false;
}

uint16 fleet_action_frame_t::selected_recipient()
{
	return action_recipient.is_bound() ? action_recipient.get_id() : 0;
}

void fleet_action_frame_t::update_preview()
{
	const uint8 preview_flags = selected_flags();
	uint32 affected_convoys = 0, affected_vehicles = 0;
	fleet_cost_estimate_t totals;
	uint32 invalid = 0, affordability = 0;
	const koord3d receiving = action == 6 ? selected_depot() : koord3d::invalid;

	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player  ||  !line_matches(cnv))
		{
			continue;
		}
		bool contains_source = settings.source == NULL;
		for (uint8 i = 0; i < cnv->get_vehicle_count()  &&  !contains_source; i++)
		{
			contains_source = cnv->get_vehicle(i)->get_desc() == settings.source;
		}
		if (!contains_source)
		{
			continue;
		}
		affected_convoys++;
		affected_vehicles += cnv->get_vehicle_count();
		if (action == 10)
		{
			const vehicle_desc_t *upgrade = settings.source != NULL  &&  settings.source->get_upgrades_count() > 0
				? settings.source->get_upgrades(0) : NULL;
			vector_tpl<const vehicle_desc_t*> recipe;
			bool changed = false;
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				const vehicle_desc_t *const desc = cnv->get_vehicle(i)->get_desc();
				if (desc == settings.source  ||  desc->get_upgrades_count() > 0)
				{
					if (upgrade != NULL)
					{
						recipe.append(upgrade);
						changed = true;
					}
					else
					{
						recipe.append(desc);
					}
				}
				else
				{
					recipe.append(desc);
				}
			}
			if (!changed  ||  recipe.empty())
			{
				continue;
			}
			const uint8 disposal = (preview_flags & fleet_flag_sell) != 0 ? replace_data_t::disposal_sale
				: (preview_flags & fleet_flag_scrap) != 0 ? replace_data_t::disposal_scrap
				: replace_data_t::disposal_retain;
			const fleet_cost_estimate_t estimate = estimate_recipe(player, cnv, recipe, disposal,
				false, false, koord3d::invalid);
			totals.purchase += estimate.purchase;
			totals.upgrade += estimate.upgrade;
			totals.proceeds += estimate.proceeds;
			totals.delivery += estimate.delivery;
			totals.fixed_delta += estimate.fixed_delta;
		}
	}

	for (depot_t *const dep : depot_t::get_depot_list())
	{
		if (dep->get_owner_nr() != player->get_player_nr())
		{
			continue;
		}
		for (vehicle_t *const v : dep->get_vehicle_list())
		{
			if (settings.source == NULL  ||  v->get_desc() == settings.source)
			{
				affected_vehicles++;
				if (action == 3)
				{
					totals.proceeds += v->calc_scrap_value();
					totals.fixed_delta -= v->get_fixed_cost(world());
				}
			}
		}
	}

	char purchase[128], upgrade_cost[128], proceeds[128], delivery_cost[128], fixed[128], net[128];
	money_to_string(purchase, (double)totals.purchase / 100.0, false);
	money_to_string(upgrade_cost, (double)totals.upgrade / 100.0, false);
	money_to_string(proceeds, (double)totals.proceeds / 100.0, false);
	money_to_string(delivery_cost, (double)totals.delivery / 100.0, false);
	money_to_string(fixed, (double)world()->calc_adjusted_monthly_figure(totals.fixed_delta) / 100.0, false);
	money_to_string(net, (double)totals.net() / 100.0, false);
	if (action == 3)
	{
		lb_cost.buf().printf(translator::translate("Affected: %u Consists, %u vehicles. Scrap/listing: %s; monthly fixed change: %s; net: %s."),
			affected_convoys, affected_vehicles, proceeds, fixed, net);
	}
	else if (action == 10)
	{
		lb_cost.buf().printf(translator::translate("Affected: %u Consists, %u vehicles. Purchase: %s; upgrades: %s; delivery: %s; scrap/listing: %s; monthly fixed change: %s; net: %s."),
			affected_convoys, affected_vehicles, purchase, upgrade_cost, delivery_cost, proceeds, fixed, net);
	}
	else
	{
		lb_cost.buf().printf(translator::translate("Affected: %u Consists, %u vehicles."),
			affected_convoys, affected_vehicles);
	}
	lb_cost.update();

	cbuffer_t warnings;
	if (action == 6  &&  receiving == koord3d::invalid)
	{
		warnings.append(translator::translate("Choose a receiving depot before releasing vehicles."));
		warnings.append("\n");
		invalid++;
	}
	if (action == 10  &&  settings.source != NULL  &&  settings.source->get_upgrades_count() > 0
		&&  (preview_flags & fleet_flag_retain) != 0)
	{
		warnings.append(translator::translate("Retaining vehicles prevents in-place upgrades."));
		warnings.append("\n");
	}
	if (action == 10  &&  totals.net() > 0  &&  !player->can_afford(totals.net()))
	{
		warnings.append(translator::translate("The company cannot afford the purchases."));
		warnings.append("\n");
		affordability++;
	}
	bt_confirm.enable(invalid + affordability == 0);
	lb_warnings.buf().clear();
	lb_warnings.buf().append(warnings);
	lb_warnings.update();
}

bool fleet_action_frame_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	if (component == &bt_confirm)
	{
		settings.line_ids.clear();
		settings.line_id = 0;
		if (!action_all_lines)
		{
			for (const linehandle_t line : action_lines)
			{
				if (line.is_bound())
				{
					settings.line_ids.append(line.get_id());
				}
			}
			if (action_lines.get_count() == 1  &&  action_lines[0].is_bound())
			{
				settings.line_id = action_lines[0].get_id();
			}
		}
		settings.depot_pos = selected_depot();
		settings.flags = selected_flags();
		settings.timing = selected_timing();
		settings.recipient_line = selected_recipient();
		send_fleet_action(player, action, settings);
		destroy_win(this);
		return true;
	}
	if (component == sel_line.get_choose_button())
	{
		create_win(new fleet_picker_frame_t(
			new fleet_line_picker_model_t(this, fleet_purpose_action_line,
				translator::translate("Choose lines"), true, true, this, false, "Choose", 520),
			true), w_info, magic_none);
		return true;
	}
	if (component == sel_depot.get_choose_button())
	{
		create_win(new fleet_picker_frame_t(
			new fleet_depot_picker_model_t(this, fleet_purpose_action_depot,
				translator::translate("Choose a depot"), depots, false),
			false), w_info, magic_none);
		return true;
	}
	if (component == sel_recipient.get_choose_button())
	{
		create_win(new fleet_picker_frame_t(
			new fleet_line_picker_model_t(this, fleet_purpose_action_recipient,
				translator::translate("Choose a recipient line"), true, false, NULL, false, "Choose", 520),
			false), w_info, magic_none);
		return true;
	}
	if (component == &bt_timing_manual)
	{
		settings.timing = replace_data_t::manual;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_timing_maintenance)
	{
		settings.timing = replace_data_t::on_maintenance;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_timing_overhaul)
	{
		settings.timing = replace_data_t::on_overhaul;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_disposal_retain)
	{
		settings.flags &= ~(fleet_flag_sell | fleet_flag_scrap);
		settings.flags |= fleet_flag_retain;
		update_disposal_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_disposal_sale)
	{
		settings.flags &= ~(fleet_flag_retain | fleet_flag_scrap);
		settings.flags |= fleet_flag_sell;
		update_disposal_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_disposal_scrap)
	{
		settings.flags &= ~(fleet_flag_retain | fleet_flag_sell);
		settings.flags |= fleet_flag_scrap;
		update_disposal_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_home_depot)
	{
		settings.flags = selected_flags();
		update_preview();
		return true;
	}
	return false;
}

fleet_replace_frame_t::fleet_replace_frame_t(player_t *player, uint8 initial_mode, const fleet_action_settings_t &settings) :
	gui_frame_t(translator::translate("Replace"), player),
	player(player), settings(settings), convoy_assembler(this), type_assembler(this),
	sel_line(fleet_picker_line, player->get_player_nr(), "No line chosen"),
	sel_consist(fleet_picker_consist, player->get_player_nr(), "No consist chosen"),
	current_convoi(&current_convoi_pics), scrollx_convoi(&current_convoi),
	replace_convoi(&replace_convoi_pics), scrollx_replace(&replace_convoi)
{
	instance_id = ++next_replace_frame_instance;
	register_fleet_picker_host(this);

	// One representative Consist provides the current images and the arranger
	// preset. The replacement itself still applies to every Consist in scope.
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player
			||  (settings.convoy_id != 0 && cnv.get_id() != settings.convoy_id)
			||  (settings.line_id != 0 && (!cnv->get_line().is_bound() || cnv->get_line().get_id() != settings.line_id)))
		{
			continue;
		}
		bool matches = settings.source == NULL;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			if (cnv->get_vehicle(i)->get_desc() == settings.source)
			{
				matches = true;
				break;
			}
		}
		if (matches)
		{
			source_cnv = cnv;
			break;
		}
	}

	// Maintenance and overhaul visits cannot happen while simplified
	// maintenance mode suppresses them, and that mode has no replenishment
	// event at a stop, so a default that names any of those timings falls back
	// to the manual timing. The window then opens with a usable choice instead
	// of a disabled one.
	if (world()->get_settings().get_simplified_maintenance()
		&& (this->settings.timing == replace_data_t::on_maintenance
			|| this->settings.timing == replace_data_t::on_overhaul
			|| this->settings.timing == replace_data_t::on_replenish))
	{
		this->settings.timing = replace_data_t::manual;
	}

	set_table_layout(1, 0);
	set_resizemode(diagonal_resize);

	title_buf.printf(translator::translate("Replace %s"),
		settings.source != NULL ? translator::translate(settings.source->get_name()) : translator::translate("the whole Fleet"));
	set_name(title_buf);

	waytype = source_cnv.is_bound()  &&  source_cnv->get_vehicle_count() > 0
		? source_cnv->front()->get_waytype()
		: settings.source != NULL ? settings.source->get_waytype() : road_wt;
	if (source_cnv.is_bound())
	{
		const grund_t *gr = world()->lookup(source_cnv->get_pos());
		const weg_t *weg = gr != NULL ? gr->get_weg(waytype) : NULL;
		way_electrified = weg == NULL || weg->is_electrified();
	}
	init_traction_types();

	// The target list holds every type of the window's waytype that is not
	// still in the future. The Replace type tab opens a chooser dialogue over
	// this list instead of a dropdown.
	const sint32 month = world()->get_current_month();
	for (const vehicle_desc_t *desc : vehicle_builder_t::get_info(waytype))
	{
		if (desc != NULL  &&  !desc->is_future(month))
		{
			target_types.append(desc);
		}
	}

	// The line chooser lists each line that the player has a Consist on.
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (cnv.is_bound()  &&  cnv->get_owner() == player  &&  cnv->get_line().is_bound()
			&&  !lines.is_contained(cnv->get_line()))
		{
			lines.append(cnv->get_line());
		}
	}
	if (settings.convoy_id != 0)
	{
		scope_mode = scope_this_consist;
	}
	else if (settings.line_id != 0)
	{
		scope_mode = scope_specific_line;
		for (const linehandle_t line : lines)
		{
			if (line.get_id() == settings.line_id)
			{
				scope_line = line;
				break;
			}
		}
		scope_line_cnv = source_cnv;
	}
	else
	{
		scope_mode = scope_all_lines;
	}

	// [PREVIEW] The current consist and the replacement consist side by side.
	// Each column carries its own heading, images, counts and tile bar, so
	// every number sits under the images it describes and appears once in the
	// window. While no replacement is chosen the replacement column's
	// contents are hidden, so it collapses to zero width and its note spans
	// the full width below the current strip, giving the current consist the
	// whole window width. A consist longer than its strip scrolls horizontally
	// inside the strip. On the Replace composition tab a click on a vehicle in
	// the replacement strip removes it from the composition.
	const bool have_current = source_cnv.is_bound()  &&  source_cnv->get_vehicle_count() > 0;
	scr_coord preview_grid = gui_convoy_assembler_t::get_grid(waytype);
	preview_grid.x = preview_grid.x >> 1;
	preview_grid.y = (preview_grid.y * 3) >> 2;
	// The current preview is always built, so a specific Consist chosen later
	// in the window can be shown without rebuilding the layout. While no
	// Consist is in scope the strip is empty and the counts are blank.
	current_convoi.set_max_rows(1);
	current_convoi.set_grid(preview_grid);
	current_convoi.set_player_nr(player->get_player_nr());
	current_convoi.add_listener(this);
	scrollx_convoi.set_maximize(true);
	scrollx_convoi.set_component(&current_convoi);
	replace_convoi.set_max_rows(1);
	replace_convoi.set_grid(preview_grid);
	replace_convoi.set_player_nr(player->get_player_nr());
	replace_convoi.add_listener(this);
	scrollx_replace.set_maximize(true);
	scrollx_replace.set_component(&replace_convoi);

	preview_table = add_table(2, 0);
	preview_table->set_spacing(scr_size(D_MARGIN_LEFT, 0));
	preview_table->set_force_equal_columns(true);
	{
		current_column = preview_table->add_table(1, 0);
		current_column->set_alignment(ALIGN_TOP);
		current_column->set_spacing(scr_size(0, D_V_SPACE));
		current_column->new_component<gui_label_t>("Current consist:");
		current_column->add_component(&scrollx_convoi);
		gui_aligned_container_t *counts = current_column->add_table(3, 1);
		counts->set_spacing(scr_size(D_H_SPACE, 0));
		counts->add_component(&lb_vehicle_count);
		counts->add_component(&lb_station_tiles);
		counts->add_component(&current_tile_bar);
		current_column->end_table();
		preview_table->end_table();

		replace_column = preview_table->add_table(1, 0);
		replace_column->set_alignment(ALIGN_TOP);
		replace_column->set_spacing(scr_size(0, D_V_SPACE));
		lb_replace_heading = replace_column->new_component<gui_label_t>("Replacement consist:");
		replace_column->add_component(&scrollx_replace);
		gui_aligned_container_t *replace_counts = replace_column->add_table(3, 1);
		replace_counts->set_spacing(scr_size(D_H_SPACE, 0));
		replace_counts->add_component(&lb_replace_count);
		replace_counts->add_component(&lb_replace_tiles);
		replace_counts->add_component(&replace_tile_bar);
		replace_column->end_table();
		preview_table->end_table();
		// While no replacement is shown the replacement column's contents are
		// hidden, so it collapses to zero width and this note spans both
		// columns on its own row, giving the current strip the full window
		// width instead of half of it.
		preview_table->add_component(&lb_replace_note, 2);
	}
	end_table();
	set_current_convoy();

	// [REPLACE TYPE] one source type to one target type, keeping the rest.
	page_type.set_table_layout(1, 0);
	page_type.set_spacing(scr_size(0, D_V_SPACE));
	page_type.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	lb_type_selection_note.init(SYSCOL_TEXT_STRONG);
	lb_type_selection_note.set_visible(false);
	page_type.add_component(&lb_type_selection_note);

	init_option_button(bt_replace_type, "Replace with a type", true);
	bt_replace_type.set_tooltip("Replace the source type with the chosen type in each selected consist.");
	bt_replace_type.add_listener(this);
	init_option_button(bt_remove_type, "Remove this type");
	bt_remove_type.set_tooltip("Remove the source type from each selected consist. The other vehicles stay.");
	bt_remove_type.add_listener(this);

	gui_aligned_container_t *type_row = page_type.add_table(3, 1);
	type_row->set_spacing(scr_size(D_H_SPACE, 0));
	type_row->add_component(&lb_target_type);
	type_row->add_component(&bt_replace_type);
	type_row->add_component(&bt_remove_type);
	page_type.end_table();
	page_type.new_component<gui_label_t>("Click a vehicle below to choose the replacement type. The other vehicles in each consist stay as they are.");

	// The type page uses the same depot interface as the composition page,
	// in single-type mode. A click on a vehicle chooses the replacement type.
	type_assembler.set_single_type_mode(true);
	type_assembler.init(waytype, player->get_player_nr(), way_electrified);
	page_type.add_component(&type_assembler);

	// [REPLACE COMPOSITION] the whole target consist. The page hosts the
	// vehicle purchase list directly; the list is the window's only unbounded
	// scrolling region and takes the spare height. The formation itself
	// appears once, in the Replacement consist column above, and a click on a
	// vehicle there removes it.
	page_composition.set_table_layout(1, 0);
	page_composition.set_spacing(scr_size(0, D_V_SPACE));
	page_composition.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE, 0));
	gui_aligned_container_t *composition_actions = page_composition.add_table(3, 1);
	composition_actions->set_spacing(scr_size(D_H_SPACE, 0));
	composition_actions->new_component<gui_label_t>("Replacement consist:");
	bt_clear_composition.init(button_t::roundbox, "Clear", scr_coord(0, 0), scr_size(D_BUTTON_WIDTH, D_BUTTON_HEIGHT));
	bt_clear_composition.set_tooltip("Remove every vehicle from the replacement composition.");
	bt_clear_composition.add_listener(this);
	composition_actions->add_component(&bt_clear_composition);
	bt_reinstate_composition.init(button_t::roundbox, "Reinstate current consist", scr_coord(0, 0), scr_size(D_BUTTON_WIDTH * 2, D_BUTTON_HEIGHT));
	bt_reinstate_composition.set_tooltip("Replace the composition with the current consist.");
	bt_reinstate_composition.add_listener(this);
	composition_actions->add_component(&bt_reinstate_composition);
	page_composition.end_table();
	convoy_assembler.init(waytype, player->get_player_nr(), way_electrified);
	page_composition.add_component(&convoy_assembler);

	// Preset the replacement composition from the entry point: an explicit
	// composition string, or the representative consist.
	vector_tpl<const vehicle_desc_t*> preset;
	if (settings.composition[0] != 0)
	{
		const char *cursor = settings.composition;
		while (*cursor != 0)
		{
			const char *separator = strchr(cursor, ';');
			const size_t length = separator != NULL ? (size_t)(separator - cursor) : strlen(cursor);
			char name[256];
			const size_t copied = min(length, sizeof(name) - 1);
			memcpy(name, cursor, copied);
			name[copied] = 0;
			if (const vehicle_desc_t *desc = vehicle_builder_t::get_info(name))
			{
				preset.append(desc);
			}
			if (separator == NULL)
			{
				break;
			}
			cursor = separator + 1;
		}
	}
	else if (have_current)
	{
		for (uint8 i = 0; i < source_cnv->get_vehicle_count(); i++)
		{
			preset.append(source_cnv->get_vehicle(i)->get_desc());
		}
	}

	replace_tabs.add_tab(&page_type, translator::translate("Replace type"));
	replace_tabs.add_tab(&page_composition, translator::translate("Replace composition"));
	replace_tabs.add_listener(this);
	replace_tabs.set_active_tab_index(initial_mode == 1 ? 1 : 0);
	add_component(&replace_tabs);

	// [SCOPE] Five mutually exclusive choices. The line and Consist that the
	// two named scopes use each have a selector below the choice row: the
	// selected object's glyph or image, its name and a button that opens the
	// matching picker.
	gui_aligned_container_t *scope = add_table(6, 1);
	scope->set_spacing(scr_size(D_H_SPACE, 0));
	scope->set_shrink_to_min(true);
	scope->new_component<gui_label_t>("Apply to:");
	init_option_button(bt_scope_this, "This consist");
	bt_scope_this.set_tooltip("Apply the replacement only to the consist shown above.");
	bt_scope_this.add_listener(this);
	scope->add_component(&bt_scope_this);

	init_option_button(bt_scope_current_line, "Current line");
	bt_scope_current_line.set_tooltip("Apply the replacement to every consist on the line of the consist that the window opened with.");
	bt_scope_current_line.add_listener(this);
	scope->add_component(&bt_scope_current_line);

	init_option_button(bt_scope_all, "All lines");
	bt_scope_all.set_tooltip("Apply the replacement to every consist of the company.");
	bt_scope_all.add_listener(this);
	scope->add_component(&bt_scope_all);

	init_option_button(bt_scope_line, "Specific line");
	bt_scope_line.set_tooltip("Apply the replacement to every consist of one line.");
	bt_scope_line.add_listener(this);
	scope->add_component(&bt_scope_line);

	init_option_button(bt_scope_consist, "Specific consist");
	bt_scope_consist.set_tooltip("Apply the replacement to one other consist.");
	bt_scope_consist.add_listener(this);
	scope->add_component(&bt_scope_consist);
	end_table();

	gui_aligned_container_t *scope_choices = add_table(2, 1);
	scope_choices->set_spacing(scr_size(D_H_SPACE, 0));
	sel_line.add_listener(this);
	sel_line.set_tooltip("Choose the line to apply the replacement to.");
	scope_choices->add_component(&sel_line);
	sel_consist.add_listener(this);
	sel_consist.set_tooltip("Choose the consist to apply the replacement to.");
	scope_choices->add_component(&sel_consist);
	end_table();

	lb_scope_choice.init(SYSCOL_TEXT_STRONG);
	add_component(&lb_scope_choice);

	// [WHEN] The five mutually exclusive timings in one row.
	gui_aligned_container_t *when = add_table(6, 1);
	when->set_spacing(scr_size(D_H_SPACE, 0));
	when->new_component<gui_label_t>("When:");
	{
		init_option_button(bt_when_immediate, "Immediately");
		bt_when_immediate.set_tooltip("Send the selected consists to a depot now and replace them there.");
		bt_when_immediate.add_listener(this);
		when->add_component(&bt_when_immediate);

		init_option_button(bt_when_manual, "Manually");
		bt_when_manual.set_tooltip("Replace when each selected consist is next manually sent to a depot.");
		bt_when_manual.add_listener(this);
		when->add_component(&bt_when_manual);

		init_option_button(bt_when_maintenance, "On maintenance");
		bt_when_maintenance.set_tooltip("Replace when each selected consist next visits a depot for maintenance.");
		bt_when_maintenance.add_listener(this);
		when->add_component(&bt_when_maintenance);

		init_option_button(bt_when_overhaul, "On overhaul");
		bt_when_overhaul.set_tooltip("Replace when each selected consist next visits a depot for an overhaul.");
		bt_when_overhaul.add_listener(this);
		when->add_component(&bt_when_overhaul);

		init_option_button(bt_when_replenish, "On replenishment");
		bt_when_replenish.set_tooltip("Replace at the next replenishment point. At a stop, the consist continues to the next depot.");
		bt_when_replenish.add_listener(this);
		when->add_component(&bt_when_replenish);
	}
	end_table();

	// [DISPOSAL] What happens to a vehicle that the replacement removes.
	gui_aligned_container_t *disposal_row = add_table(4, 1);
	disposal_row->set_spacing(scr_size(D_H_SPACE, 0));
	disposal_row->new_component<gui_label_t>("Disposal options:");
	init_option_button(bt_disposal_retain, "Retain");
	bt_disposal_retain.set_tooltip("Keep the removed vehicles in the depot for future use.");
	bt_disposal_retain.add_listener(this);
	disposal_row->add_component(&bt_disposal_retain);
	init_option_button(bt_disposal_sale, "Put up for sale");
	bt_disposal_sale.set_tooltip("List the removed vehicles on the second-hand market at their sale value. They remain your property until another company buys them.");
	bt_disposal_sale.add_listener(this);
	disposal_row->add_component(&bt_disposal_sale);
	init_option_button(bt_disposal_scrap, "Scrap");
	bt_disposal_scrap.set_tooltip("Scrap the removed vehicles and book their scrap value.");
	bt_disposal_scrap.add_listener(this);
	disposal_row->add_component(&bt_disposal_scrap);
	end_table();

	// [OPTIONS] Where the replacement vehicles come from, as three mutually
	// exclusive choices, then the independent home-depot option.
	gui_aligned_container_t *options = add_table(6, 1);
	options->set_spacing(scr_size(D_H_SPACE, 0));
	options->new_component<gui_label_t>("Vehicle source:");
	init_option_button(bt_buy_stock, "Use depot stock first",
		(settings.flags & (fleet_flag_force_new | fleet_flag_second_hand)) == 0);
	bt_buy_stock.set_tooltip("Use matching loose vehicles in your depots before buying new ones.");
	bt_buy_stock.add_listener(this);
	options->add_component(&bt_buy_stock);

	init_option_button(bt_buy_new, "Buy new first", (settings.flags & fleet_flag_force_new) != 0);
	bt_buy_new.set_tooltip("Leave matching loose vehicles unused and buy new vehicles.");
	bt_buy_new.add_listener(this);
	options->add_component(&bt_buy_new);

	init_option_button(bt_buy_second_hand, "Buy second-hand first",
		(settings.flags & fleet_flag_second_hand) != 0);
	bt_buy_second_hand.set_tooltip("Buy matching second-hand vehicles from another company before buying new ones.");
	bt_buy_second_hand.add_listener(this);
	options->add_component(&bt_buy_second_hand);

	bt_home_depot.init(button_t::square_automatic, "Use home depot", scr_coord(0, 0), scr_size(200, D_BUTTON_HEIGHT));
	bt_home_depot.pressed = (settings.flags & fleet_flag_home_depot) != 0;
	bt_home_depot.set_tooltip("Replace at the home depot rather than the nearest depot.");
	bt_home_depot.add_listener(this);
	options->add_component(&bt_home_depot);
	options->add_component(&lb_home_depot);
	end_table();

	add_component(&lb_cost);
	add_component(&lb_warnings);

	gui_aligned_container_t *buttons = add_table(2, 1);
	bt_confirm.init(button_t::roundbox, translator::translate("Replace"));
	bt_confirm.add_listener(this);
	buttons->add_component(&bt_confirm);
	bt_cancel.init(button_t::roundbox, translator::translate("Cancel"));
	bt_cancel.add_listener(this);
	buttons->add_component(&bt_cancel);
	end_table();

	// set_vehicles refreshes the arranger and, through update_data(), this
	// window's replacement column.
	convoy_assembler.set_vehicles(&preset);
	type_assembler.build_vehicle_lists();

	// The source selection is a vehicle position in the Current consist, so a
	// source type named by an entry point is resolved to its first occurrence
	// there. Without one, the player selects a vehicle on the type tab.
	selected_source_positions.clear();
	const convoihandle_t cnv = current_convoy();
	if (cnv.is_bound()  &&  settings.source != NULL)
	{
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			if (cnv->get_vehicle(i)->get_desc() == settings.source)
			{
				select_source_vehicle(i);
				break;
			}
		}
	}

	// An entry point that names a target overrides the upgrade default.
	if (this->settings.target != NULL  &&  this->settings.target != this->settings.source)
	{
		for (const vehicle_desc_t *desc : target_types)
		{
			if (desc == this->settings.target)
			{
				selected_target = this->settings.target;
				break;
			}
		}
	}
	if (selected_target == NULL  &&  this->settings.source != NULL)
	{
		for (uint8 u = 0; u < this->settings.source->get_upgrades_count(); u++)
		{
			const vehicle_desc_t *const upgrade = this->settings.source->get_upgrades(u);
			for (const vehicle_desc_t *desc : target_types)
			{
				if (desc == upgrade)
				{
					selected_target = upgrade;
					break;
				}
			}
			if (selected_target != NULL)
			{
				break;
			}
		}
	}

	const uint8 default_disposal = (this->settings.flags & fleet_flag_sell) != 0 ? replace_data_t::disposal_sale
		: (this->settings.flags & fleet_flag_scrap) != 0 ? replace_data_t::disposal_scrap : replace_data_t::disposal_retain;
	set_disposal(default_disposal);

	update_timing_buttons();
	update_type_selection();
	update_scope_hint();
	update_scope_controls();
	update_composition_buttons();
	update_home_depot_label();
	update_replace_preview();
	update_preview();
	// Both pages open at their content minimum, the same rule as the depot
	// window: each fits its specification viewport to the screen height its
	// controls leave, and the purchase list opens at its minimum height and
	// grows when the player resizes the frame. The frame remains resizable in
	// both directions.
	reset_min_windowsize();
	fit_assembler_to_screen(type_mode() ? type_assembler : convoy_assembler);
	set_windowsize(scr_size(
		min(max(get_min_windowsize().w, 940), display_get_width() - 20),
		fitted_tab_height()));
	fitted_height = get_windowsize().h;
}

fleet_replace_frame_t::~fleet_replace_frame_t()
{
	unregister_fleet_picker_host(this);
	clear_ptr_vector(current_convoi_pics);
	clear_ptr_vector(replace_convoi_pics);
}

void fleet_replace_frame_t::set_windowsize(scr_size size)
{
	convoy_assembler.set_panel_width();
	type_assembler.set_panel_width();
	gui_frame_t::set_windowsize(size);
}

void fleet_replace_frame_t::update_data()
{
	set_replacement_composition(convoy_assembler.get_vehicles(), convoy_assembler.get_convoi_pics());
	update_preview();
	update_composition_buttons();
}

void fleet_replace_frame_t::init_traction_types()
{
	traction_types = 0;
	for (depot_t *const depot : depot_t::get_depot_list())
	{
		if (depot->get_owner_nr() == player->get_player_nr()  &&  depot->get_waytype() == waytype)
		{
			traction_types |= depot->get_traction_types();
		}
	}
}

void fleet_replace_frame_t::set_current_convoy()
{
	const convoihandle_t cnv = current_convoy();
	clear_ptr_vector(current_convoi_pics);
	if (!cnv.is_bound()  ||  cnv->get_vehicle_count() == 0)
	{
		lb_vehicle_count.buf().clear();
		lb_vehicle_count.update();
		lb_station_tiles.buf().clear();
		lb_station_tiles.update();
		return;
	}
	vector_tpl<const vehicle_desc_t*> descs;
	for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
	{
		descs.append(cnv->get_vehicle(i)->get_desc());
	}
	build_convoi_pics(current_convoi_pics, descs, cnv,
		type_mode() ? &selected_source_positions : NULL);
	lb_vehicle_count.buf().printf("%s %u", translator::translate("Fahrzeuge:"), cnv->get_vehicle_count());
	lb_vehicle_count.update();
	lb_station_tiles.buf().printf("%s %u", translator::translate("Station tiles:"), cnv->get_tile_length());
	lb_station_tiles.update();
	current_tile_bar.set_base_convoy_length(cnv->get_length(), cnv->back()->get_desc()->get_length());
}

convoihandle_t fleet_replace_frame_t::current_convoy() const
{
	if (scope_mode == scope_specific_consist)
	{
		return scope_cnv;
	}
	if (scope_mode == scope_specific_line)
	{
		return scope_line_cnv;
	}
	return source_cnv;
}


linehandle_t fleet_replace_frame_t::current_line() const
{
	return source_cnv.is_bound() ? source_cnv->get_line() : linehandle_t();
}


vector_tpl<const vehicle_desc_t*> fleet_replace_frame_t::current_recipe(bool *changed)
{
	if (!type_mode())
	{
		if (changed != NULL)
		{
			*changed = !replacement_composition.empty();
		}
		return replacement_composition;
	}
	return build_type_replacement_recipe(current_convoy().get_rep(), settings.source,
		bt_remove_type.pressed ? NULL : selected_target, changed);
}


bool fleet_replace_frame_t::has_replacement_selection() const
{
	if (type_mode())
	{
		return settings.source != NULL  &&  (bt_remove_type.pressed  ||  selected_target != NULL);
	}
	return !replacement_composition.empty();
}


bool fleet_replace_frame_t::replacement_affects(convoihandle_t cnv) const
{
	if (!cnv.is_bound()  ||  cnv->get_owner() != player  ||  cnv->in_depot())
	{
		return false;
	}
	if (!type_mode())
	{
		return !replacement_composition.empty();
	}
	if (settings.source == NULL)
	{
		return false;
	}
	const vehicle_desc_t *const target = bt_remove_type.pressed ? NULL : selected_target;
	if (!bt_remove_type.pressed  &&  target == NULL)
	{
		return false;
	}
	bool changed = false;
	build_type_replacement_recipe(cnv.get_rep(), settings.source, target, &changed);
	return changed;
}


bool fleet_replace_frame_t::replacement_affects_line(linehandle_t line) const
{
	if (!line.is_bound())
	{
		return false;
	}
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (cnv.is_bound()  &&  cnv->get_owner() == player
			&&  cnv->get_line().is_bound()  &&  cnv->get_line().get_id() == line.get_id()
			&&  replacement_affects(cnv))
		{
			return true;
		}
	}
	return false;
}


void fleet_replace_frame_t::select_source_vehicle(uint8 index)
{
	const convoihandle_t cnv = current_convoy();
	if (!cnv.is_bound()  ||  index >= cnv->get_vehicle_count())
	{
		return;
	}
	get_compulsory_coupling_positions(cnv.get_rep(), index, selected_source_positions);
	settings.source = cnv->get_vehicle(index)->get_desc();
	bt_remove_type.pressed = false;

	// The front member of the set chooses the default target, so a click on a
	// tender still offers the locomotive's upgrade rather than the tender's.
	const uint8 front = selected_source_positions.empty() ? index : selected_source_positions[0];
	const vehicle_desc_t *const front_desc = cnv->get_vehicle(front)->get_desc();
	selected_target = NULL;
	for (uint8 u = 0; u < front_desc->get_upgrades_count()  &&  selected_target == NULL; u++)
	{
		const vehicle_desc_t *const upgrade = front_desc->get_upgrades(u);
		for (const vehicle_desc_t *desc : target_types)
		{
			if (desc == upgrade)
			{
				selected_target = upgrade;
				break;
			}
		}
	}

	set_current_convoy();
	update_type_selection();
}


void fleet_replace_frame_t::select_source_positions_for_preview(convoihandle_t cnv)
{
	selected_source_positions.clear();
	if (!cnv.is_bound()  ||  settings.source == NULL)
	{
		return;
	}
	for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
	{
		if (cnv->get_vehicle(i)->get_desc() == settings.source)
		{
			get_compulsory_coupling_positions(cnv.get_rep(), i, selected_source_positions);
			break;
		}
	}
}


void fleet_replace_frame_t::update_type_selection()
{
	const bool have_source = settings.source != NULL;
	bt_remove_type.enable(have_source);
	bt_replace_type.enable(have_source);
	if (bt_remove_type.pressed)
	{
		bt_replace_type.pressed = false;
	}
	else
	{
		bt_replace_type.pressed = true;
	}

	if (!have_source)
	{
		lb_type_selection_note.buf().printf("%s", translator::translate("Select the vehicle to replace in the Current consist above."));
		lb_target_type.buf().printf("%s %s", translator::translate("Replacement type:"), translator::translate("choose a source vehicle first"));
	}
	else
	{
		cbuffer_t selection;
		selection.append(translator::translate("Selected:"));
		const convoihandle_t cnv = current_convoy();
		if (selected_source_positions.empty())
		{
			// The chosen type may be absent from the current preview: every
			// vehicle of a type chosen from the Fleet tab can be in a depot,
			// and the representative Consist of a specific line need not
			// contain the type.
			selection.append(" ");
			selection.append(translator::translate(settings.source->get_name()));
			selection.append(".");
		}
		else
		{
			for (const uint8 position : selected_source_positions)
			{
				if (cnv.is_bound()  &&  position < cnv->get_vehicle_count())
				{
					selection.append(" ");
					selection.append(translator::translate(cnv->get_vehicle(position)->get_desc()->get_name()));
				}
			}
			selection.append(selected_source_positions.get_count() > 1
				? translator::translate(" (replaced as one coupled set)") : ".");
		}
		lb_type_selection_note.buf().append(selection.get_str());
		lb_target_type.buf().printf("%s %s", translator::translate("Replacement type:"),
			bt_remove_type.pressed ? translator::translate("none (remove this type)")
			: selected_target != NULL ? translator::translate(selected_target->get_name())
			: translator::translate("choose a vehicle below"));
	}
	lb_type_selection_note.update();
	lb_type_selection_note.set_visible(true);
	lb_target_type.update();

	title_buf.clear();
	if (settings.source != NULL)
	{
		title_buf.printf(translator::translate("Replace %s"), translator::translate(settings.source->get_name()));
	}
	else
	{
		title_buf.printf("%s", translator::translate("Replace"));
	}
	set_name(title_buf);
}


void fleet_replace_frame_t::set_target_type(const vehicle_desc_t *target)
{
	if (target == NULL)
	{
		return;
	}
	selected_target = target;
	bt_remove_type.pressed = false;
	bt_replace_type.pressed = true;
	update_type_selection();
	update_replace_preview();
	update_preview();
}


void fleet_replace_frame_t::update_scope_controls()
{
	const linehandle_t line = current_line();
	if ((!source_cnv.is_bound()  &&  scope_mode == scope_this_consist)
		||  (!line.is_bound()  &&  scope_mode == scope_current_line))
	{
		scope_mode = scope_all_lines;
	}
	bt_scope_this.pressed = scope_mode == scope_this_consist;
	bt_scope_current_line.pressed = scope_mode == scope_current_line;
	bt_scope_all.pressed = scope_mode == scope_all_lines;
	bt_scope_line.pressed = scope_mode == scope_specific_line;
	bt_scope_consist.pressed = scope_mode == scope_specific_consist;
	bt_scope_this.enable(source_cnv.is_bound());
	bt_scope_current_line.enable(line.is_bound());
	sel_line.set_enabled(scope_mode == scope_specific_line);
	sel_consist.set_enabled(scope_mode == scope_specific_consist);
	if (scope_line.is_bound())
	{
		sel_line.set_line(scope_line);
	}
	else
	{
		sel_line.set_empty("No line chosen");
	}
	if (scope_cnv.is_bound())
	{
		sel_consist.set_consist(scope_cnv);
	}
	else
	{
		sel_consist.set_empty("No consist chosen");
	}

	lb_scope_choice.buf().clear();
	switch (scope_mode)
	{
		case scope_this_consist:
			lb_scope_choice.buf().printf("%s %s", translator::translate("Consist:"),
				source_cnv.is_bound() ? source_cnv->get_name() : translator::translate("Not set"));
			break;
		case scope_current_line:
			lb_scope_choice.buf().printf("%s %s", translator::translate("Line:"),
				line.is_bound() ? line->get_name() : translator::translate("Not set"));
			break;
		case scope_all_lines:
			lb_scope_choice.buf().append(translator::translate("All lines"));
			break;
		case scope_specific_line:
			lb_scope_choice.buf().printf("%s %s", translator::translate("Line:"),
				scope_line.is_bound() ? scope_line->get_name() : translator::translate("Not set"));
			break;
		case scope_specific_consist:
			lb_scope_choice.buf().printf("%s %s", translator::translate("Consist:"),
				scope_cnv.is_bound() ? scope_cnv->get_name() : translator::translate("Not set"));
			break;
	}
	lb_scope_choice.update();
	// Keep this row present for every scope, so a newly chosen line or Consist
	// becomes visible without the window layout changing first.
	lb_scope_choice.set_visible(true);
}


void fleet_replace_frame_t::set_scope_consist(convoihandle_t cnv)
{
	if (!cnv.is_bound()  ||  cnv->get_owner() != player)
	{
		return;
	}
	scope_mode = scope_specific_consist;
	scope_cnv = cnv;

	// The chosen source and target types, the disposal options and the
	// replacement composition belong to the replacement, not to the scope.
	// Only the Consist whose composition the window shows changes here.
	select_source_positions_for_preview(cnv);
	set_current_convoy();
	update_type_selection();
	update_scope_controls();
	update_composition_buttons();
	update_home_depot_label();
	update_replace_preview();
	update_preview();
}


void fleet_replace_frame_t::set_scope_line(linehandle_t line)
{
	if (!line.is_bound())
	{
		return;
	}
	scope_mode = scope_specific_line;
	scope_line = line;

	// The current preview must be a Consist of the chosen line. Prefer one
	// that contains the chosen source type so the selection highlight is
	// visible; otherwise use the first Consist on the line.
	convoihandle_t first_on_line;
	convoihandle_t containing_source;
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player  ||  !cnv->get_line().is_bound()
			||  cnv->get_line().get_id() != line.get_id())
		{
			continue;
		}
		if (!first_on_line.is_bound())
		{
			first_on_line = cnv;
		}
		if (settings.source != NULL)
		{
			for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
			{
				if (cnv->get_vehicle(i)->get_desc() == settings.source)
				{
					containing_source = cnv;
					break;
				}
			}
		}
		if (containing_source.is_bound())
		{
			break;
		}
	}
	scope_line_cnv = containing_source.is_bound() ? containing_source : first_on_line;

	// The chosen source and target types, the disposal options and the
	// replacement composition belong to the replacement, not to the scope.
	// Only the Consist whose composition the window shows changes here.
	select_source_positions_for_preview(scope_line_cnv);
	set_current_convoy();
	update_type_selection();
	update_scope_controls();
	update_composition_buttons();
	update_home_depot_label();
	update_replace_preview();
	update_preview();
}

void fleet_replace_frame_t::picker_lines_chosen(const vector_tpl<linehandle_t> &lines, bool, sint32 purpose)
{
	if (purpose == fleet_purpose_scope_line  &&  !lines.empty()  &&  lines[0].is_bound())
	{
		set_scope_line(lines[0]);
	}
}

void fleet_replace_frame_t::picker_consist_chosen(convoihandle_t cnv, sint32 purpose)
{
	if (purpose == fleet_purpose_scope_consist  &&  cnv.is_bound())
	{
		set_scope_consist(cnv);
	}
}

void fleet_replace_frame_t::picker_current_lines(sint32 purpose, vector_tpl<linehandle_t> &lines, bool &all_lines) const
{
	lines.clear();
	all_lines = false;
	if (purpose == fleet_purpose_scope_line  &&  scope_line.is_bound())
	{
		lines.append(scope_line);
	}
}

convoihandle_t fleet_replace_frame_t::picker_current_consist(sint32 purpose) const
{
	return purpose == fleet_purpose_scope_consist ? scope_cnv : convoihandle_t();
}


void fleet_replace_frame_t::update_composition_buttons()
{
	const bool have_current = current_convoy().is_bound();
	bt_reinstate_composition.enable(have_current);
	bt_clear_composition.enable(!convoy_assembler.get_vehicles()->empty());
}


void fleet_replace_frame_t::update_home_depot_label()
{
	const convoihandle_t cnv = current_convoy();
	lb_home_depot.buf().clear();
	if (!cnv.is_bound()  ||  cnv->get_home_depot() == koord3d::invalid)
	{
		lb_home_depot.buf().printf("%s %s", translator::translate("Home depot:"), translator::translate("not set"));
	}
	else
	{
		const koord3d &home = cnv->get_home_depot();
		const grund_t *const gr = world()->lookup(home);
		const depot_t *const dep = gr != NULL ? gr->get_depot() : NULL;
		lb_home_depot.buf().printf("%s %s %s", translator::translate("Home depot:"),
			dep != NULL ? dep->get_name() : translator::translate("unknown"),
			home.get_2d().get_fullstr());
	}
	lb_home_depot.update();
}


bool fleet_replace_frame_t::can_buy_second_hand(const vector_tpl<const vehicle_desc_t*> &recipe) const
{
	second_hand_market_t *const market = world()->get_second_hand_market();
	if (market == NULL  ||  recipe.empty())
	{
		return false;
	}
	for (const second_hand_listing_t *const listing : market->get_listings())
	{
		if (listing->vehicle == NULL  ||  listing->seller_nr == player->get_player_nr()
			||  world()->get_player(listing->seller_nr) == NULL)
		{
			continue;
		}
		vector_tpl<second_hand_listing_t *> coupled;
		if (!market->get_coupled_listings(listing, coupled)  ||  coupled.empty())
		{
			continue;
		}
		bool valid = true;
		for (const second_hand_listing_t *const coupled_listing : coupled)
		{
			const vehicle_desc_t *const desc = coupled_listing->vehicle != NULL
				? coupled_listing->vehicle->get_desc() : NULL;
			if (desc == NULL  ||  desc->get_waytype() != waytype
				||  (desc->get_power() > 0  &&  (desc->get_traction_type() & traction_types) == 0)
				||  !recipe.is_contained(desc))
			{
				valid = false;
				break;
			}
		}
		if (valid)
		{
			return true;
		}
	}
	return false;
}


void fleet_replace_frame_t::update_second_hand_availability()
{
	const bool was_pressed = bt_buy_second_hand.pressed;
	bt_buy_second_hand.enable(false);
	bool available = false;

	if (bt_buy_new.pressed)
	{
		bt_buy_second_hand.set_tooltip("Buy new first is selected, so second-hand vehicles cannot be bought.");
		bt_buy_second_hand.pressed = false;
		return;
	}

	if (type_mode())
	{
		if (settings.source == NULL)
		{
			bt_buy_second_hand.set_tooltip("Select a vehicle to replace first.");
		}
		else if (!bt_remove_type.pressed  &&  selected_target == NULL)
		{
			bt_buy_second_hand.set_tooltip("Choose a replacement type first.");
		}
		else
		{
			bool changed = false;
			const vector_tpl<const vehicle_desc_t*> recipe = current_recipe(&changed);
			if (!changed)
			{
				bt_buy_second_hand.set_tooltip("The replacement does not buy any vehicles.");
			}
			else
			{
				available = can_buy_second_hand(recipe);
				bt_buy_second_hand.set_tooltip(available
					? "Buy matching second-hand vehicles before new ones."
					: "No other company offers a suitable second-hand vehicle for this replacement.");
			}
		}
	}
	else if (replacement_composition.empty())
	{
		bt_buy_second_hand.set_tooltip("Choose a replacement composition first.");
	}
	else
	{
		available = can_buy_second_hand(replacement_composition);
		bt_buy_second_hand.set_tooltip(available
			? "Buy matching second-hand vehicles before new ones."
			: "No other company offers a suitable second-hand vehicle for this replacement.");
	}

	bt_buy_second_hand.enable(available);
	if (!available)
	{
		bt_buy_second_hand.pressed = false;
		if (!bt_buy_new.pressed)
		{
			bt_buy_stock.pressed = true;
		}
	}
	else
	{
		bt_buy_second_hand.pressed = was_pressed;
	}
}


uint8 fleet_replace_frame_t::selected_disposal()
{
	if (bt_disposal_retain.pressed)
	{
		return replace_data_t::disposal_retain;
	}
	if (bt_disposal_sale.pressed)
	{
		return replace_data_t::disposal_sale;
	}
	return replace_data_t::disposal_scrap;
}


void fleet_replace_frame_t::set_disposal(uint8 disposal)
{
	bt_disposal_retain.pressed = disposal == replace_data_t::disposal_retain;
	bt_disposal_sale.pressed = disposal == replace_data_t::disposal_sale;
	bt_disposal_scrap.pressed = disposal == replace_data_t::disposal_scrap;
}

void fleet_replace_frame_t::build_convoi_pics(vector_tpl<gui_image_list_t::image_data_t*> &pics,
	const vector_tpl<const vehicle_desc_t*> &descs, convoihandle_t livery_source,
	const vector_tpl<uint8> *selected)
{
	clear_ptr_vector(pics);
	if (descs.empty())
	{
		return;
	}
	const uint8 vehicle_count = (uint8)descs.get_count();
	array_tpl<vehicle_t*> veh_tmp_list;
	veh_tmp_list.resize(vehicle_count, NULL);
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		vehicle_t *dummy = vehicle_builder_t::build(koord3d(), world()->get_public_player(), NULL, descs[i]);
		dummy->set_flag(obj_t::not_on_map);
		// A vehicle that keeps its slot and its type keeps the livery and the
		// orientation of the vehicle it replaces; a new type shows its default.
		if (livery_source.is_bound()  &&  i < livery_source->get_vehicle_count()
			&&  livery_source->get_vehicle(i)->get_desc() == descs[i])
		{
			dummy->set_current_livery(livery_source->get_vehicle(i)->get_current_livery());
			dummy->set_reversed(livery_source->get_vehicle(i)->is_reversed());
		}
		veh_tmp_list[i] = dummy;
	}
	if (livery_source.is_bound()  &&  livery_source->is_reversed())
	{
		const bool reversable = convoi_t::get_terminal_shunt_mode(veh_tmp_list, vehicle_count) == convoi_t::change_direction;
		convoi_t::execute_reverse_order(veh_tmp_list, vehicle_count, reversable);
	}
	const uint16 month_now = world()->get_timeline_year_month();
	for (uint8 i = 0; i < vehicle_count; i++)
	{
		const vehicle_desc_t *desc = veh_tmp_list[i]->get_desc();
		gui_image_list_t::image_data_t *img_data = new gui_image_list_t::image_data_t(desc->get_name(), veh_tmp_list[i]->get_base_image());
		img_data->selected = selected != NULL  &&  selected->is_contained(i);
		pics.append(img_data);
		const PIXVAL base_col = (!desc->is_future(month_now)  &&  !desc->is_retired(month_now)) ? COL_SAFETY :
			(desc->is_obsolete(month_now) ? SYSCOL_OBSOLETE : SYSCOL_OUT_OF_PRODUCTION);
		if (i > 0)
		{
			const vehicle_desc_t *prev = veh_tmp_list[i - 1]->get_desc();
			pics[i - 1]->rcolor = prev->can_lead(desc, veh_tmp_list[i - 1]->is_reversed(), veh_tmp_list[i]->is_reversed()) ? base_col : COL_DANGER;
			img_data->lcolor = desc->can_follow(prev, veh_tmp_list[i]->is_reversed(), veh_tmp_list[i - 1]->is_reversed()) ? base_col : COL_DANGER;
		}
		else
		{
			img_data->lcolor = desc->can_follow(NULL, veh_tmp_list[i]->is_reversed()) ? base_col : COL_CAUTION;
		}
		if (i == vehicle_count - 1)
		{
			img_data->rcolor = desc->can_lead(NULL, veh_tmp_list[i]->is_reversed()) ? base_col : COL_CAUTION;
		}
		img_data->basic_coupling_constraint_prev = desc->get_basic_constraint_prev(veh_tmp_list[i]->is_reversed());
		img_data->basic_coupling_constraint_next = desc->get_basic_constraint_next(veh_tmp_list[i]->is_reversed());
		img_data->interactivity = desc->get_interactivity();
		if (desc->has_available_upgrade(month_now))
		{
			img_data->has_upgrade = 2;
		}
	}
	for (uint32 i = 0; i < veh_tmp_list.get_count(); i++)
	{
		vehicle_t *const dummy = veh_tmp_list[i];
		world()->get_public_player()->book_vehicle_number(-1, dummy->get_desc()->get_waytype());
		world()->get_public_player()->book_new_vehicle(dummy->get_desc()->get_value(), koord::invalid, dummy->get_desc()->get_waytype());
		delete dummy;
	}
}

void fleet_replace_frame_t::set_replace_counts(const vector_tpl<const vehicle_desc_t*> &descs)
{
	lb_replace_count.buf().printf("%s %u", translator::translate("Fahrzeuge:"), descs.get_count());
	lb_replace_count.update();
	lb_replace_tiles.buf().printf("%s %u", translator::translate("Station tiles:"), desc_list_tile_length(descs));
	lb_replace_tiles.update();
	if (!descs.empty())
	{
		replace_tile_bar.set_base_convoy_length(desc_list_length(descs), descs[descs.get_count() - 1]->get_length());
	}
	scrollx_replace.set_visible(true);
	lb_replace_count.set_visible(true);
	lb_replace_tiles.set_visible(true);
	replace_tile_bar.set_visible(true);
	lb_replace_note.set_visible(false);
	lb_replace_heading->set_visible(true);
	// Two image strips compare side by side, each in half the window width.
	preview_table->set_force_equal_columns(true);
}

void fleet_replace_frame_t::update_replace_preview()
{
	if (!type_mode())
	{
		set_replacement_composition(convoy_assembler.get_vehicles(), convoy_assembler.get_convoi_pics());
		return;
	}
	vector_tpl<const vehicle_desc_t*> descs;
	const char *note = NULL;
	const convoihandle_t cnv = current_convoy();
	if (cnv.is_bound()  &&  cnv->get_vehicle_count() > 0)
	{
		if (settings.source == NULL)
		{
			note = "Select the vehicle to replace in the Current consist above.";
		}
		else if (bt_remove_type.pressed  ||  selected_target != NULL)
		{
			descs = build_type_replacement_recipe(cnv.get_rep(), settings.source,
				bt_remove_type.pressed ? NULL : selected_target);
		}
		else
		{
			note = "Choose a target type to see the replacement consist.";
		}
	}
	else
	{
		note = "No consist in scope to preview.";
	}
	if (note != NULL)
	{
		show_replace_note(note);
	}
	else
	{
		replacement_type_mapping = descs;
		build_convoi_pics(replace_convoi_pics, descs, cnv);
		set_replace_counts(descs);
	}
}

void fleet_replace_frame_t::show_replace_note(const char *note)
{
	clear_ptr_vector(replace_convoi_pics);
	replacement_type_mapping.clear();
	scrollx_replace.set_visible(false);
	lb_replace_count.set_visible(false);
	lb_replace_tiles.set_visible(false);
	replace_tile_bar.set_visible(false);
	lb_replace_note.buf().printf("%s", translator::translate(note));
	lb_replace_note.update();
	lb_replace_note.set_visible(true);
	// Nothing to compare yet: hide the replacement column's contents so the
	// column collapses to zero width and the current strip takes the full
	// window width, with the note spanning it below.
	lb_replace_heading->set_visible(false);
	preview_table->set_force_equal_columns(false);
}

void fleet_replace_frame_t::set_replacement_composition(const vector_tpl<const vehicle_desc_t*> *order,
	const vector_tpl<gui_image_list_t::image_data_t*> *pics)
{
	replacement_composition.clear();
	for (const vehicle_desc_t *desc : *order)
	{
		if (desc != NULL)
		{
			replacement_composition.append(desc);
		}
	}
	if (type_mode())
	{
		return;
	}
	if (replacement_composition.empty())
	{
		show_replace_note("The composition is empty. Click a vehicle below to add it.");
		return;
	}
	// The arranger's own composition preview carries the liveries and the
	// coupling colours of the edited consist; copy it entry by entry rather
	// than rebuild the images from the descriptors. The entry text points at
	// descriptor name strings, which outlive this window.
	clear_ptr_vector(replace_convoi_pics);
	for (gui_image_list_t::image_data_t *const src : *pics)
	{
		gui_image_list_t::image_data_t *copy = new gui_image_list_t::image_data_t(src->text, src->image, src->count,
			src->lcolor, src->rcolor, src->basic_coupling_constraint_prev, src->basic_coupling_constraint_next,
			src->interactivity, src->has_upgrade);
		copy->second_hand = src->second_hand;
		copy->selected = src->selected;
		replace_convoi_pics.append(copy);
	}
	set_replace_counts(replacement_composition);
}

scr_coord_val fleet_replace_frame_t::fitted_tab_height()
{
	// The same usable screen height that gui_frame_t::get_limited_min_windowsize
	// and create_win enforce, so the height requested here is the height the
	// window actually gets and the fitted-height bookkeeping stays exact.
	const scr_coord_val available = display_get_height() - env_t::iconsize.h - win_get_statusbar_height();
	// The depot window opens at its content minimum, independent of the screen
	// height (depot_frame_t constructor). Both Replace pages follow the same
	// rule: the fit functions shrink the specification viewport on a screen too
	// short for the full reserve, and the purchase list opens at its minimum
	// height and grows when the player resizes the frame.
	return min(get_min_windowsize().h, available);
}

void fleet_replace_frame_t::fit_assembler_to_screen(gui_convoy_assembler_t &assembler)
{
	// The window minimum covers all fixed controls plus the assembler at its
	// current specification viewport height. The difference is the height of
	// everything outside the assembler; the assembler gets the rest of the
	// usable screen height.
	const scr_coord_val available = display_get_height() - env_t::iconsize.h - win_get_statusbar_height();
	assembler.fit_spec_viewport(available - (get_min_windowsize().h - assembler.get_min_size().h));
	reset_min_windowsize();
}

void fleet_replace_frame_t::draw(scr_coord pos, scr_size size)
{
	// Resolve the hovered preview vehicle before the pages draw, so the
	// specification pane of the active page shows it in this same frame.
	update_hover_spec(pos);
	gui_frame_t::draw(pos, size);
}

void fleet_replace_frame_t::update_hover_spec(scr_coord offset)
{
	const scr_coord mouse = get_mouse_pos();
	// The frame container's own position is the titlebar offset; the draw
	// chain adds it before the preview table's position.
	const scr_coord preview_origin = offset + get_pos() + preview_table->get_pos();
	const scr_coord current_view_origin = preview_origin + current_column->get_pos() + scrollx_convoi.get_pos();
	const scr_coord replace_view_origin = preview_origin + replace_column->get_pos() + scrollx_replace.get_pos();
	const scr_coord current_origin = current_view_origin - scr_coord(scrollx_convoi.get_scroll_x(), 0);
	const scr_coord replace_origin = replace_view_origin - scr_coord(scrollx_replace.get_scroll_x(), 0);
	const convoihandle_t cnv = current_convoy();
	const vehicle_desc_t *desc = NULL;
	const vehicle_t *veh = NULL;
	uint8 availability = 255;
	uint16 livery = 65535;
	sint8 current_focus = -1;
	sint8 replace_focus = -1;
	// index_at() measures against the image list's full content width, which
	// extends past the scroll pane's viewport when the consist overflows it.
	// Restrict each hit test to its viewport, or an overflowing current consist
	// would claim hovers that lie over the replacement column beside it.
	int index = -1;
	if (scr_rect(current_view_origin, scrollx_convoi.get_size()).contains(mouse)) {
		index = current_convoi.index_at(current_origin, mouse.x, mouse.y);
	}
	if (index >= 0  &&  cnv.is_bound()  &&  index < cnv->get_vehicle_count()) {
		// An existing vehicle: its instance supplies the condition rows.
		veh = cnv->get_vehicle(index);
		desc = veh->get_desc();
		availability = veh->get_availability();
		livery = cnv->get_livery_scheme_index();
		current_focus = (sint8)index;
	}
	else {
		index = -1;
		if (scr_rect(replace_view_origin, scrollx_replace.get_size()).contains(mouse)) {
			index = replace_convoi.index_at(replace_origin, mouse.x, mouse.y);
		}
		const vector_tpl<const vehicle_desc_t*> &mapped = type_mode() ? replacement_type_mapping : replacement_composition;
		if (index >= 0  &&  index < (int)mapped.get_count()) {
			desc = mapped[index];
			replace_focus = (sint8)index;
		}
	}
	current_convoi.set_focus(current_focus);
	replace_convoi.set_focus(replace_focus);
	if (type_mode()) {
		type_assembler.set_host_strip_hover(desc, veh, availability, livery);
	}
	else {
		convoy_assembler.set_host_strip_hover(desc, veh, availability, livery);
	}
}

void fleet_replace_frame_t::refit_height()
{
	reset_min_windowsize();
	fit_assembler_to_screen(type_mode() ? type_assembler : convoy_assembler);
	// A window the player has resized keeps the chosen height; only a window
	// still at its fitted height follows its content, so a change in the
	// warning line count neither leaves empty space nor clips the buttons.
	if (fitted_height == 0  ||  get_windowsize().h == fitted_height)
	{
		set_windowsize(scr_size(get_windowsize().w, fitted_tab_height()));
		// Record the height the frame actually took: it may raise a requested
		// height to its content minimum.
		fitted_height = get_windowsize().h;
	}
	else
	{
		// A window the player made shorter than the active page needs grows to
		// that page's minimum, so switching from the Replace type tab to the
		// taller Replace composition tab never clips its content. The player's
		// height is otherwise kept.
		const scr_size min_size = get_limited_min_windowsize();
		if (get_windowsize().h < min_size.h)
		{
			set_windowsize(scr_size(get_windowsize().w, min_size.h));
		}
	}
}

void fleet_replace_frame_t::update_timing_buttons()
{
	bt_when_immediate.pressed = settings.timing == replace_data_t::immediate;
	bt_when_manual.pressed = settings.timing == replace_data_t::manual;
	bt_when_maintenance.pressed = settings.timing == replace_data_t::on_maintenance;
	bt_when_overhaul.pressed = settings.timing == replace_data_t::on_overhaul;
	bt_when_replenish.pressed = settings.timing == replace_data_t::on_replenish;

	const bool simplified_maintenance = world()->get_settings().get_simplified_maintenance();
	bt_when_maintenance.enable(!simplified_maintenance);
	bt_when_overhaul.enable(!simplified_maintenance);
	bt_when_replenish.enable(!simplified_maintenance);
	if (simplified_maintenance)
	{
		bt_when_maintenance.set_tooltip("Disabled in simplified maintenance mode.");
		bt_when_overhaul.set_tooltip("Disabled in simplified maintenance mode.");
		bt_when_replenish.set_tooltip("Disabled in simplified maintenance mode.");
	}
	else
	{
		bt_when_maintenance.set_tooltip("Replace when each selected consist next visits a depot for maintenance.");
		bt_when_overhaul.set_tooltip("Replace when each selected consist next visits a depot for an overhaul.");
		bt_when_replenish.set_tooltip("Replace at the next replenishment point. At a stop, the consist continues to the next depot.");
	}
}

void fleet_replace_frame_t::update_scope_hint()
{
	bt_scope_this.set_tooltip(translator::translate(type_mode()
		? "Apply the replacement to every type match in the consist shown above."
		: "Replace the consist shown above."));
	bt_scope_current_line.set_tooltip(translator::translate(type_mode()
		? "Apply the replacement to every type match in every consist on the line of the consist that the window opened with."
		: "Replace every consist on the line of the consist that the window opened with."));
	bt_scope_all.set_tooltip(translator::translate(type_mode()
		? "Apply the replacement to every consist of the company that contains the source type."
		: "Apply the replacement to every consist of the company."));
	bt_scope_line.set_tooltip(translator::translate(type_mode()
		? "Apply the replacement to every consist of the chosen line that contains the source type."
		: "Apply the replacement to every consist of the chosen line."));
	bt_scope_consist.set_tooltip(translator::translate(type_mode()
		? "Apply the replacement to every type match in the chosen consist."
		: "Replace the chosen consist."));
}

uint8 fleet_replace_frame_t::selected_timing()
{
	const bool simplified_maintenance = world()->get_settings().get_simplified_maintenance();
	if (bt_when_immediate.pressed) return replace_data_t::immediate;
	if (bt_when_manual.pressed) return replace_data_t::manual;
	if (bt_when_overhaul.pressed && !simplified_maintenance) return replace_data_t::on_overhaul;
	if (bt_when_replenish.pressed) return simplified_maintenance ? replace_data_t::manual : replace_data_t::on_replenish;
	return simplified_maintenance ? replace_data_t::manual : replace_data_t::on_maintenance;
}

uint8 fleet_replace_frame_t::selected_flags()
{
	uint8 flags = 0;
	if (bt_disposal_retain.pressed) flags |= fleet_flag_retain;
	if (bt_disposal_sale.pressed) flags |= fleet_flag_sell;
	if (bt_disposal_scrap.pressed) flags |= fleet_flag_scrap;
	if (bt_buy_new.pressed) flags |= fleet_flag_force_new;
	if (bt_buy_second_hand.pressed) flags |= fleet_flag_second_hand;
	if (bt_home_depot.pressed) flags |= fleet_flag_home_depot;
	return flags;
}

uint16 fleet_replace_frame_t::selected_line()
{
	if (scope_mode == scope_current_line)
	{
		const linehandle_t line = current_line();
		return line.is_bound() ? line.get_id() : 0;
	}
	return scope_mode == scope_specific_line  &&  scope_line.is_bound() ? scope_line.get_id() : 0;
}

uint32 fleet_replace_frame_t::selected_convoy()
{
	if (scope_mode == scope_this_consist  &&  source_cnv.is_bound())
	{
		return source_cnv.get_id();
	}
	if (scope_mode == scope_specific_consist  &&  scope_cnv.is_bound())
	{
		return scope_cnv.get_id();
	}
	return 0;
}

void fleet_replace_frame_t::update_preview()
{
	const bool type_tab = type_mode();
	const bool remove_type = type_tab  &&  bt_remove_type.pressed;
	const bool have_source = !type_tab  ||  settings.source != NULL;
	const vehicle_desc_t *target = type_tab  &&  !remove_type ? selected_target : NULL;
	const uint16 line_id = selected_line();
	const uint32 scope_convoy = selected_convoy();
	const uint8 flags = selected_flags();
	const uint8 disposal = selected_disposal();
	const bool force_new = (flags & fleet_flag_force_new) != 0;
	const bool second_hand = (flags & fleet_flag_second_hand) != 0;

	// The composition tab prices the composition the arranger holds; the
	// type tab prices the type mapping instead.
	const vector_tpl<const vehicle_desc_t*> &composition = replacement_composition;

	fleet_cost_estimate_t totals;
	uint32 affected_convoys = 0, affected_vehicles = 0, invalid_consists = 0, empty_recipes = 0, affordability = 0;
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player  ||  cnv->in_depot()
			||  (line_id != 0 && (!cnv->get_line().is_bound() || cnv->get_line().get_id() != line_id))
			||  (scope_convoy != 0 && cnv.get_id() != scope_convoy))
		{
			continue;
		}
		vector_tpl<const vehicle_desc_t*> recipe;
		uint32 changed = 0;
		if (type_tab)
		{
			if (!have_source  ||  (!remove_type  &&  target == NULL))
			{
				continue;
			}
			bool recipe_changed = false;
			recipe = build_type_replacement_recipe(cnv.get_rep(), settings.source, target, &recipe_changed);
			if (recipe.empty())
			{
				invalid_consists++;
				empty_recipes++;
				continue;
			}
			if (!recipe_changed)
			{
				// The source type belongs to a compulsory set that is not
				// complete in this Consist, so nothing is replaced.
				continue;
			}
			const uint8 common = min((uint8)recipe.get_count(), cnv->get_vehicle_count());
			for (uint8 i = 0; i < common; i++)
			{
				if (recipe[i] != cnv->get_vehicle(i)->get_desc())
				{
					changed++;
				}
			}
			changed += recipe.get_count() > cnv->get_vehicle_count()
				? recipe.get_count() - cnv->get_vehicle_count()
				: cnv->get_vehicle_count() - recipe.get_count();
			if (changed == 0)
			{
				continue;
			}
		}
		else
		{
			if (composition.empty())
			{
				continue;
			}
			recipe = composition;
			changed = cnv->get_vehicle_count();
		}
		affected_convoys++;
		affected_vehicles += changed;
		const fleet_cost_estimate_t estimate = estimate_recipe(player, cnv, recipe, disposal,
			force_new, second_hand, koord3d::invalid);
		totals.purchase += estimate.purchase;
		totals.upgrade += estimate.upgrade;
		totals.proceeds += estimate.proceeds;
		totals.delivery += estimate.delivery;
		totals.fixed_delta += estimate.fixed_delta;
	}

	char cost[128], upgrade_cost[128], proceeds[128], fixed[128], net[128];
	money_to_string(cost, (double)totals.purchase / 100.0, false);
	money_to_string(upgrade_cost, (double)totals.upgrade / 100.0, false);
	money_to_string(proceeds, (double)totals.proceeds / 100.0, false);
	money_to_string(fixed, (double)world()->calc_adjusted_monthly_figure(totals.fixed_delta) / 100.0, false);
	money_to_string(net, (double)totals.net() / 100.0, false);
	if (type_tab  &&  !remove_type  &&  target == NULL)
	{
		// The warning below names the missing choice; repeating it in the cost
		// line would show the same sentence twice.
		lb_cost.buf().clear();
	}
	else if (type_tab  &&  remove_type)
	{
		lb_cost.buf().printf(translator::translate("Remove %u vehicles from %u Consists. Sales: %s; monthly fixed change: %s; net: %s."),
			affected_vehicles, affected_convoys, proceeds, fixed, net);
	}
	else
	{
		lb_cost.buf().printf(translator::translate("Replace %u vehicles in %u Consists. Purchase: %s; upgrades: %s; sales: %s; monthly fixed change: %s; net: %s."),
			affected_vehicles, affected_convoys, cost, upgrade_cost, proceeds, fixed, net);
	}
	lb_cost.update();

	cbuffer_t warnings;
	if (type_tab  &&  !have_source)
	{
		warnings.append(translator::translate("Select the vehicle to replace in the Current consist above."));
		warnings.append("\n");
		invalid_consists++;
	}
	else if (type_tab  &&  !remove_type  &&  target == NULL)
	{
		warnings.append(translator::translate("Choose a replacement type."));
		warnings.append("\n");
		invalid_consists++;
	}
	else if (type_tab  &&  remove_type)
	{
		warnings.append(translator::translate("The selected type is removed from every selected consist."));
		warnings.append("\n");
	}
	if (type_tab  &&  !remove_type  &&  target != NULL  &&  target == settings.source)
	{
		warnings.append(translator::translate("The target type is the same as the source type."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (scope_mode == scope_specific_line  &&  !scope_line.is_bound())
	{
		warnings.append(translator::translate("Choose a line to apply the replacement to."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (scope_mode == scope_specific_consist  &&  !scope_cnv.is_bound())
	{
		warnings.append(translator::translate("Choose a consist to apply the replacement to."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (type_tab  &&  have_source  &&  affected_convoys == 0  &&  invalid_consists == 0)
	{
		warnings.append(translator::translate("No selected consist contains a complete set of this type."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (!type_tab  &&  composition.empty())
	{
		warnings.append(translator::translate("Choose a replacement composition."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (!type_tab  &&  affected_convoys == 0  &&  !composition.empty())
	{
		warnings.append(translator::translate("No consist matches the selected scope."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (empty_recipes != 0  &&  type_tab  &&  remove_type)
	{
		warnings.append(translator::translate("Removing the type would leave a consist with no vehicles."));
		warnings.append("\n");
	}
	if (settings.source != NULL  &&  settings.source->get_upgrades_count() > 0
		&&  disposal == replace_data_t::disposal_retain)
	{
		warnings.append(translator::translate("Retaining vehicles prevents in-place upgrades."));
		warnings.append("\n");
	}
	if (disposal == replace_data_t::disposal_sale)
	{
		warnings.append(translator::translate("Removed vehicles are listed for sale; their proceeds arrive when another company buys them."));
		warnings.append("\n");
	}
	if (world()->get_settings().get_simplified_maintenance()
		&& (settings.timing == replace_data_t::on_maintenance
			|| settings.timing == replace_data_t::on_overhaul
			|| settings.timing == replace_data_t::on_replenish))
	{
		warnings.append(translator::translate("Choose a timing other than maintenance, overhaul or replenishment."));
		warnings.append("\n");
		invalid_consists++;
	}
	if (!player->can_afford(totals.net()))
	{
		warnings.append(translator::translate("The company cannot afford the purchases."));
		warnings.append("\n");
		affordability++;
	}
	bt_confirm.enable(invalid_consists + affordability == 0);
	lb_warnings.buf().append(warnings);
	lb_warnings.update();
	update_second_hand_availability();
	update_composition_buttons();
	refit_height();
}

bool fleet_replace_frame_t::action_triggered(gui_action_creator_t *component, value_t extra)
{
	if (component == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	if (component == &bt_confirm)
	{
		settings.line_id = selected_line();
		settings.convoy_id = selected_convoy();
		settings.timing = selected_timing();
		settings.flags = selected_flags();
		if (type_mode())
		{
			if (bt_remove_type.pressed)
			{
				settings.target = NULL;
			}
			else
			{
				if (selected_target == NULL)
				{
					return true;
				}
				settings.target = selected_target;
			}
			send_fleet_action(player, 0, settings);
		}
		else
		{
			settings.target = NULL;
			settings.composition[0] = 0;
			for (const vehicle_desc_t *desc : replacement_composition)
			{
				if (desc == NULL)
				{
					continue;
				}
				if (settings.composition[0] != 0)
				{
					strncat(settings.composition, ";", lengthof(settings.composition) - strlen(settings.composition) - 1);
				}
				strncat(settings.composition, desc->get_name(), lengthof(settings.composition) - strlen(settings.composition) - 1);
			}
			send_fleet_action(player, 12, settings);
		}
		destroy_win(this);
		return true;
	}
	if (component == &replace_tabs)
	{
		update_scope_hint();
		update_type_selection();
		update_composition_buttons();
		update_home_depot_label();
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == &current_convoi)
	{
		// A click on a vehicle in the Current consist selects the vehicle to
		// replace and highlights its whole compulsory coupled set.
		if (type_mode())
		{
			select_source_vehicle((uint8)extra.i);
			update_replace_preview();
			update_preview();
		}
		return true;
	}
	if (component == &replace_convoi)
	{
		// A click on the replacement strip removes that vehicle, exactly as a
		// click on the depot window's formation strip does. In type mode the
		// strip is a computed preview, so the click does nothing.
		if (!type_mode())
		{
			convoy_assembler.image_from_convoi_list(extra.i);
		}
		return true;
	}
	if (component == &bt_remove_type)
	{
		bt_remove_type.pressed = true;
		bt_replace_type.pressed = false;
		update_type_selection();
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == &bt_replace_type)
	{
		bt_replace_type.pressed = true;
		bt_remove_type.pressed = false;
		update_type_selection();
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == &bt_clear_composition)
	{
		vector_tpl<const vehicle_desc_t*> empty;
		convoy_assembler.set_vehicles(&empty);
		return true;
	}
	if (component == &bt_reinstate_composition)
	{
		if (current_convoy().is_bound())
		{
			convoy_assembler.set_vehicles(current_convoy());
		}
		return true;
	}
	if (component == &bt_scope_this)
	{
		scope_mode = scope_this_consist;
		select_source_positions_for_preview(current_convoy());
		set_current_convoy();
		update_scope_controls();
		update_home_depot_label();
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == &bt_scope_current_line)
	{
		scope_mode = scope_current_line;
		select_source_positions_for_preview(current_convoy());
		set_current_convoy();
		update_scope_controls();
		update_home_depot_label();
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == &bt_scope_all)
	{
		scope_mode = scope_all_lines;
		select_source_positions_for_preview(current_convoy());
		set_current_convoy();
		update_scope_controls();
		update_home_depot_label();
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == &bt_scope_line)
	{
		scope_mode = scope_specific_line;
		select_source_positions_for_preview(current_convoy());
		set_current_convoy();
		update_scope_controls();
		update_home_depot_label();
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == &bt_scope_consist)
	{
		scope_mode = scope_specific_consist;
		select_source_positions_for_preview(current_convoy());
		set_current_convoy();
		update_scope_controls();
		update_home_depot_label();
		update_replace_preview();
		update_preview();
		return true;
	}
	if (component == sel_line.get_choose_button())
	{
		create_win(new fleet_picker_frame_t(
			new fleet_line_picker_model_t(this, fleet_purpose_scope_line,
				translator::translate("Choose a line"), false, false, this, false, "Choose", 520),
			false), w_info, magic_none);
		return true;
	}
	if (component == sel_consist.get_choose_button())
	{
		create_win(new fleet_picker_frame_t(
			new fleet_consist_picker_model_t(this, fleet_purpose_scope_consist,
				translator::translate("Choose a consist"), source_cnv, this),
			false), w_info, magic_none);
		return true;
	}
	if (component == &bt_buy_stock)
	{
		bt_buy_stock.pressed = true;
		bt_buy_new.pressed = false;
		bt_buy_second_hand.pressed = false;
		settings.flags = selected_flags();
		update_second_hand_availability();
		update_preview();
		return true;
	}
	if (component == &bt_buy_new)
	{
		bt_buy_stock.pressed = false;
		bt_buy_new.pressed = true;
		bt_buy_second_hand.pressed = false;
		settings.flags = selected_flags();
		update_second_hand_availability();
		update_preview();
		return true;
	}
	if (component == &bt_buy_second_hand)
	{
		bt_buy_stock.pressed = false;
		bt_buy_new.pressed = false;
		bt_buy_second_hand.pressed = true;
		settings.flags = selected_flags();
		update_preview();
		return true;
	}
	if (component == &bt_disposal_retain)
	{
		set_disposal(replace_data_t::disposal_retain);
		update_preview();
		return true;
	}
	if (component == &bt_disposal_sale)
	{
		set_disposal(replace_data_t::disposal_sale);
		update_preview();
		return true;
	}
	if (component == &bt_disposal_scrap)
	{
		set_disposal(replace_data_t::disposal_scrap);
		update_preview();
		return true;
	}
	if (component == &bt_when_immediate)
	{
		settings.timing = replace_data_t::immediate;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_when_manual)
	{
		settings.timing = replace_data_t::manual;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_when_maintenance)
	{
		settings.timing = replace_data_t::on_maintenance;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_when_overhaul)
	{
		settings.timing = replace_data_t::on_overhaul;
		update_timing_buttons();
		update_preview();
		return true;
	}
	if (component == &bt_when_replenish)
	{
		settings.timing = replace_data_t::on_replenish;
		update_timing_buttons();
		update_preview();
		return true;
	}
	update_preview();
	return true;
}

fleet_management_frame_t::fleet_management_frame_t() : fleet_management_frame_t(welt->get_active_player())
{
}

fleet_management_frame_t::fleet_management_frame_t(player_t *player) :
	gui_frame_t(translator::translate("Fleet Management"), player),
	player(player),
	type_detail_scroll(&type_detail, false, true),
	policy_scroll(&type_policies, false, true),
	line_detail_scroll(&line_detail, false, true)
{
	// The frame's root container needs a layout before components are added;
	// without it the tab panel keeps zero size and the window draws blank.
	set_table_layout(1, 0);
	for (uint8 i = 0; i < LABEL_COLUMNS; i++)
	{
		fleet_sort_headers[i].add_listener(this);
	}
	for (uint8 i = 0; i < 6; i++)
	{
		item_sort_headers[i].add_listener(this);
		maintenance_sort_headers[i].add_listener(this);
		maintenance_column_widths[i] = maintenance_default_widths[i];
		fleet_column_widths[i] = fleet_type_default_widths[i];
		item_column_widths[i] = fleet_item_default_widths[i];
	}
	for (uint8 i = 0; i < 4; i++)
	{
		for_sale_column_widths[i] = max(for_sale_default_widths[i],
			table_sort_button_t::get_text_width(for_sale_column_titles[i]));
	}
	for (uint8 i = 0; i < 7; i++)
	{
		recent_disposal_column_widths[i] = max(recent_disposal_default_widths[i],
			table_sort_button_t::get_text_width(recent_disposal_column_titles[i]));
	}
	for (uint8 i = 0; i < 5; i++)
	{
		line_sort_headers[i].add_listener(this);
		line_column_widths[i] = line_default_widths[i];
	}

	type_list.set_skin_type(gui_scrolled_list_t::listskin);
	maintenance_list.set_skin_type(gui_scrolled_list_t::listskin);
	lines_list.set_skin_type(gui_scrolled_list_t::listskin);
	for_sale_list.set_skin_type(gui_scrolled_list_t::listskin);
	recent_disposals_list.set_skin_type(gui_scrolled_list_t::listskin);

	// gui_textinput_t holds a pointer to the caller's buffer and starts with a
	// null pointer. Give the name filter its buffer before any refresh reads it.
	name_filter.set_text(name_filter_buffer, lengthof(name_filter_buffer));

	// Fleet page.
	page_fleet.set_table_layout(1, 0);
	page_fleet.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	gui_aligned_container_t *filter_row = page_fleet.add_table(3, 1);
	filter_row->set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	filter_row->add_component(&name_filter);
	bt_filter.init(button_t::roundbox, translator::translate("Apply filter"));
	bt_filter.set_tooltip(translator::translate("Apply the name and status filters"));
	bt_filter.add_listener(this);
	filter_row->add_component(&bt_filter);
	for (uint8 i = 0; i <= fleet_status_count; i++)
	{
		status_filter.new_component<gui_scrolled_list_t::const_text_scrollitem_t>(
			i == fleet_status_count ? translator::translate("All statuses") : fleet_status_name(i), SYSCOL_TEXT);
	}
	status_filter.set_selection(fleet_status_count);
	status_filter.set_tooltip(translator::translate("Filter by Fleet Status"));
	status_filter.add_listener(this);
	filter_row->add_component(&status_filter);
	page_fleet.end_table();
	page_fleet.add_component(&lb_fleet_summary);
	lb_fleet_summary.set_tooltip("Fixed and staff cost is the monthly fixed maintenance charge plus staff wages. Running and fuel cost is maintenance plus fuel, including fuel duty, per kilometre. Both are totals for every owned vehicle of the type.");

	// The type list and the selected type's detail sit side by side. The left
	// side is the waytype tab strip and the type table; the right side is the
	// detail pane, which scrolls independently.
	fleet_split.set_table_layout(2, 0);
	fleet_split.set_spacing(scr_size(D_H_SPACE, 0));

	fleet_list_page.set_table_layout(1, 0);
	fleet_list_page.set_spacing(scr_size(0, 0));
	// The type list is marginless: it starts at the page's left edge and its
	// rows carry the list container's own D_H_SPACE inset. The header must
	// start at the same origin, so the page keeps its vertical margins but
	// drops the horizontal ones; otherwise the header sits D_MARGIN_LEFT to
	// the right of every row and the columns do not line up.
	fleet_list_page.set_margin(scr_size(0, D_MARGIN_TOP), scr_size(0, D_MARGIN_BOTTOM));
	fleet_list_page.add_component(&fleet_header);
	type_list.set_maximize(true);
	type_list.set_checkered(true);
	// The type table fits the pane; a horizontal scrollbar would only cover
	// the bottom row.
	type_list.set_show_scroll_x(false);
	type_list.add_listener(this);
	fleet_list_page.add_component(&type_list);
	build_fleet_header();
	waytype_tabs.init_tabs(&fleet_list_page);
	waytype_tabs.add_listener(this);
	fleet_left.set_table_layout(1, 0);
	fleet_left.add_component(&waytype_tabs);

	fleet_split.add_component(&fleet_left);

	// The right pane is split into the selected type's existing details in the
	// upper half and that type's policies in the lower half. The eleven fleet
	// actions sit in a fixed grid at the very bottom.
	fleet_right.set_table_layout(1, 0);
	fleet_right.set_spacing(scr_size(0, D_V_SPACE));

	type_detail.set_table_layout(1, 0);
	type_detail.set_alignment(ALIGN_TOP | ALIGN_LEFT);
	type_detail.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	type_detail.new_component<gui_label_t>(translator::translate("Select a vehicle type to see its details."));
	type_detail.new_component<gui_fill_t>(true, true);
	type_detail_scroll.set_component(&type_detail);
	fleet_right.add_component(&type_detail_scroll);

	type_policies.set_table_layout(1, 0);
	type_policies.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	// The policy pane keeps its content height and the type detail takes the
	// remaining height. A half-and-half split left most of the policy pane
	// empty.
	type_policies.set_shrink_to_min(true);
	lb_type_policies.buf().append(translator::translate("Policies for this type"));
	lb_type_policies.update();
	type_policies.add_component(&lb_type_policies);
	policy_table.set_table_layout(4, 0);
	policy_table.set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	policy_table.set_shrink_to_min(true);
	type_policies.add_component(&policy_table);
	policy_scroll.set_component(&type_policies);
	fleet_right.add_component(&policy_scroll);

	action_grid.set_table_layout(4, 0);
	action_grid.set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	action_grid.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE, D_V_SPACE));
	for (uint8 action = 0; action < max_actions; action++)
	{
		action_buttons[action].init(button_t::roundbox | button_t::flexible, fleet_action_names[action]);
		action_buttons[action].set_tooltip(fleet_action_tooltips[action]);
		action_buttons[action].add_listener(this);
		action_buttons[action].enable(false);
		action_grid.add_component(&action_buttons[action]);
	}
	fleet_right.add_component(&action_grid);
	fleet_split.add_component(&fleet_right);
	page_fleet.add_component(&fleet_split);



	// Maintenance tab: summary, job list and the two queue-order controls.
	page_maintenance.set_table_layout(1, 0);
	page_maintenance.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	gui_aligned_container_t *maintenance_head = page_maintenance.add_table(1, 0);
	maintenance_head->add_component(&lb_maintenance_summary);
	maintenance_head->add_component(&lb_maintenance_cost);
	page_maintenance.end_table();
	maintenance_list.set_maximize(true);
	maintenance_list.set_checkered(true);
	maintenance_list.add_listener(this);
	// fill_maintenance() sets the column widths from the data and builds the
	// header from them, so the header container starts empty.
	page_maintenance.add_component(&maintenance_header);
	page_maintenance.add_component(&maintenance_list);
	gui_aligned_container_t *maintenance_buttons = page_maintenance.add_table(2, 1);
	bt_prioritise.init(button_t::roundbox, translator::translate("Prioritise"));
	bt_prioritise.set_tooltip(translator::translate("Move the selected Consist's job to the front of its depot queue"));
	bt_prioritise.add_listener(this);
	maintenance_buttons->add_component(&bt_prioritise);
	bt_deprioritise.init(button_t::roundbox, translator::translate("Deprioritise"));
	bt_deprioritise.set_tooltip(translator::translate("Move the selected Consist's job to the back of its depot queue"));
	bt_deprioritise.add_listener(this);
	maintenance_buttons->add_component(&bt_deprioritise);
	page_maintenance.end_table();

	page_lines.set_table_layout(1, 0);
	page_lines.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	page_lines.add_component(&lb_lines_summary);

	lines_split.set_table_layout(2, 0);
	lines_split.set_spacing(scr_size(D_H_SPACE, 0));
	lines_left.set_table_layout(1, 0);
	lines_list.set_maximize(true);
	lines_list.set_checkered(true);
	lines_list.add_listener(this);
	// fill_lines() sets the column widths from the data and builds the header
	// from them, so the header container starts empty.
	lines_left.add_component(&lines_header);
	lines_left.add_component(&lines_list);
	// The header and the rows size the pane: each column is as wide as its
	// content, so the left pane keeps exactly the width that the five columns
	// need and the right pane takes the spare width.
	lines_split.add_component(&lines_left);

	line_detail.set_table_layout(1, 0);
	line_detail.set_alignment(ALIGN_TOP | ALIGN_LEFT);
	line_detail.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	line_detail.new_component<gui_label_t>(translator::translate("Select a line to see its Depot Consist Orders."));
	line_detail.new_component<gui_fill_t>(true, true);
	line_detail_scroll.set_component(&line_detail);
	lines_split.add_component(&line_detail_scroll);
	page_lines.add_component(&lines_split);

	page_disposals.set_table_layout(1, 0);
	page_disposals.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	page_disposals.add_component(&lb_disposals_summary);
	page_disposals.new_component<gui_label_t>("For sale", SYSCOL_TEXT_TITLE);
	for_sale_list.set_maximize(true);
	for_sale_list.set_checkered(true);
	for_sale_header.set_table_layout(4, 1);
	for_sale_header.set_spacing(scr_size(0, 0));
	for_sale_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	for_sale_header.set_shrink_to_min(true);
	for (uint8 i = 0; i < 4; i++)
	{
		configure_fleet_sort_header(for_sale_sort_headers[i], for_sale_column_titles[i], for_sale_column_widths[i]);
		for_sale_sort_headers[i].add_listener(this);
		for_sale_header.add_component(&for_sale_sort_headers[i]);
	}
	page_disposals.add_component(&for_sale_header);
	page_disposals.add_component(&for_sale_list);
	page_disposals.new_component<gui_divider_t>();
	page_disposals.new_component<gui_label_t>("Recent disposals", SYSCOL_TEXT_TITLE);
	recent_disposals_list.set_maximize(true);
	recent_disposals_list.set_checkered(true);
	recent_disposals_header.set_table_layout(7, 1);
	recent_disposals_header.set_spacing(scr_size(0, 0));
	recent_disposals_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	recent_disposals_header.set_shrink_to_min(true);
	for (uint8 i = 0; i < 7; i++)
	{
		configure_fleet_sort_header(recent_disposal_sort_headers[i], recent_disposal_column_titles[i], recent_disposal_column_widths[i]);
		recent_disposal_sort_headers[i].add_listener(this);
		recent_disposals_header.add_component(&recent_disposal_sort_headers[i]);
	}
	page_disposals.add_component(&recent_disposals_header);
	page_disposals.add_component(&recent_disposals_list);

	// Per-type policies in the lower half of the right pane. Each row names the
	// policy and carries its description as a tooltip, so the description no
	// longer uses the width that the scope and setting controls need.
	static const char *const policy_column_titles[4] = { "Policy", "Applies to", "Current setting", "" };
	for (uint8 i = 0; i < 4; i++)
	{
		gui_table_header_t *header = policy_table.new_component<gui_table_header_t>(
			policy_column_titles[i], SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
		header->set_flexible(false, false);
		set_fleet_header_width(*header, i == 0 ? 300 : (i == 1 ? 130 : (i == 2 ? 300 : 180)));
		if (i == 1)
		{
			header->set_tooltip("Whether the policy applies to every line or only to the lines selected for this type.");
		}
		else if (i == 2)
		{
			header->set_tooltip("The policy's current mode or preference. Change it with the checkbox or the Configure... button on the same row.");
		}
	}
	for (uint8 i = 0; i < player_t::fleet_policy_count; i++)
	{
		gui_label_t *name = policy_table.new_component<gui_label_t>(player_t::fleet_policy_names[i]);
		name->set_tooltip(translator::translate(fleet_policy_descriptions[i]));
		name->set_padding(scr_size(0, 0));
		name->set_fixed_width(300);

		policy_scope[i].init(button_t::roundbox | button_t::flexible, "All lines");
		policy_scope[i].set_tooltip("Choose whether this policy applies to every line or only to selected lines.");
		policy_scope[i].add_listener(this);
		policy_table.add_component(&policy_scope[i]);

		policy_mode_labels[i].init(SYSCOL_TEXT);
		policy_mode_labels[i].set_padding(scr_size(0, 0));
		policy_mode_labels[i].set_fixed_width(230);
		policy_table.add_component(&policy_mode_labels[i]);

		if (i < toggled_policy_count)
		{
			policy_toggle[i].init(button_t::square_automatic, i == 0 ? "Automatic" : "Buy new first");
			policy_toggle[i].set_tooltip(i == 0
				? "Tick to enable this policy in Automatic mode. Clear the tick to turn the policy off. The selected line scope is kept."
				: "Tick to buy new vehicles first. Clear the tick to use matching depot stock first.");
			policy_toggle[i].add_listener(this);
			policy_table.add_component(&policy_toggle[i]);
		}
		else
		{
			policy_config[i].init(button_t::roundbox, "Configure...");
			policy_config[i].set_tooltip("Edit the settings of this policy for the selected vehicle type.");
			policy_config[i].add_listener(this);
			policy_table.add_component(&policy_config[i]);
		}
	}
	bt_policy_log.init(button_t::roundbox, "Policy log...");
	bt_policy_log.set_tooltip("Show the recorded runs of the fleet policies.");
	bt_policy_log.add_listener(this);
	type_policies.add_component(&bt_policy_log);

	tabs.add_tab(&page_fleet, translator::translate("Fleet"));
	// The plain "Maintenance" translation belongs to the finance window and
	// reads "Inf. maintenance". fleet_maintenance_label() uses the same
	// workaround as the tooltip in simtool.cc.
	tabs.add_tab(&page_maintenance, fleet_maintenance_label());
	tabs.add_tab(&page_lines, translator::translate("Lines"));
	tabs.add_tab(&page_disposals, translator::translate("Disposals"));
	tabs.add_listener(this);
	add_component(&tabs);

	set_resizemode(diagonal_resize);
	fill_all();
	reset_min_windowsize();
	const scr_size min_size = get_min_windowsize();
	// The list and the detail pane are side by side, so open wide enough for
	// both. The display bounds keep the window on screen.
	set_windowsize(scr_size(
		min(display_get_width(), max(min_size.w, (scr_coord_val)1600)),
		min(display_get_height() - 100, max(min_size.h, (scr_coord_val)900))));
}

void fleet_management_frame_t::build_fleet_header()
{
	// fill_fleet() sets every column width from the default, the sort header
	// title and the type image before it calls this function, so the header
	// row and the type rows share one column geometry.
	fleet_header.remove_all();
	fleet_header.set_table_layout(LABEL_COLUMNS, 1);
	fleet_header.set_spacing(scr_size(0, 0));
	// The scrolled list adds D_H_SPACE around its rows, so the header uses the
	// same left inset and reserves the list's vertical scrollbar on the right.
	fleet_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	fleet_header.set_shrink_to_min(true);
	for (uint8 i = 0; i < LABEL_COLUMNS; i++)
	{
		configure_fleet_sort_header(fleet_sort_headers[i], fleet_column_titles[i], fleet_column_widths[i]);
		fleet_sort_headers[i].set_tooltip(fleet_column_tooltips[i]);
		fleet_header.add_component(&fleet_sort_headers[i]);
	}
	// Lay the rebuilt header out now. The page is not resized when the header
	// is rebuilt, so without this the new cells keep their construction
	// positions and all draw at the left edge.
	fleet_header.set_size(fleet_header.get_min_size());
}

void fleet_management_frame_t::fill_fleet()
{
	const bool preserve_selection = type_list.get_selected_item() != NULL
		&&  type_list.get_selected_item() == win_get_focus();
	type_list.clear_elements();

	vector_tpl<fleet_type_data_t> types;
	collect_fleet_types(player, types);

	const waytype_t active_waytype = waytype_tabs.get_active_tab_index() == 0 ? ignore_wt : waytype_tabs.get_active_tab_waytype();
	const int status_selection = status_filter.get_selection();
	const uint8 status_limit = status_selection < 0 || status_selection >= fleet_status_count ? (uint8)fleet_status_count : (uint8)status_selection;
	char name_filter_text[256];
	name_filter_text[0] = 0;
	if (name_filter.get_text()[0] != 0)
	{
		strncpy(name_filter_text, name_filter.get_text(), lengthof(name_filter_text) - 1);
		name_filter_text[lengthof(name_filter_text) - 1] = 0;
	}

	// Remove the types that the filters exclude before sorting, so that the
	// sort covers exactly the visible rows.
	vector_tpl<fleet_type_data_t> visible;
	for (uint32 t = 0; t < types.get_count(); t++)
	{
		fleet_type_data_t &data = types[t];
		if (active_waytype != ignore_wt  &&  data.desc->get_waytype() != active_waytype)
		{
			continue;
		}
		if (status_limit < fleet_status_count  &&  data.status[status_limit] == 0)
		{
			continue;
		}
		if (name_filter_text[0] != 0  &&  strstr(translator::translate(data.desc->get_name()), name_filter_text) == NULL)
		{
			continue;
		}
		visible.append(data);
	}

	// One sort key per Fleet tab column. Insertion sort keeps the code local
	// and the type list is small.
	for (uint32 i = 1; i < visible.get_count(); i++)
	{
		fleet_type_data_t current = visible[i];
		uint32 j = i;
		while (j > 0)
		{
			const fleet_type_data_t &previous = visible[j - 1];
			sint32 compare = 0;
			switch (fleet_sort_column)
			{
				case 1: compare = (sint32)previous.count - (sint32)current.count; break;
				case 2: compare = (sint32)previous.status[7] - (sint32)current.status[7]; break;
				case 3:
					compare = (sint32)(previous.due_maintenance + previous.due_overhaul)
						- (sint32)(current.due_maintenance + current.due_overhaul);
					break;
				case 4:
				{
					const sint64 previous_monthly = previous.fixed_cost + previous.staff_cost;
					const sint64 current_monthly = current.fixed_cost + current.staff_cost;
					compare = previous_monthly < current_monthly ? -1 : (previous_monthly > current_monthly ? 1 : 0);
					break;
				}
				case 5:
				{
					const sint64 previous_km = previous.running_cost + previous.fuel_cost;
					const sint64 current_km = current.running_cost + current.fuel_cost;
					compare = previous_km < current_km ? -1 : (previous_km > current_km ? 1 : 0);
					break;
				}
				default:
					compare = strcmp(translator::translate(previous.desc->get_name()), translator::translate(current.desc->get_name()));
					break;
			}
			if (fleet_sort_reverse)
			{
				compare = -compare;
			}
			if (compare <= 0)
			{
				break;
			}
			visible[j] = previous;
			j--;
		}
		visible[j] = current;
	}

	// Each column takes the largest of its default width and the width that
	// its sort header needs, so a translated header title is never clipped.
	// The Type column is also at least as wide as the widest visible type
	// image, because that column draws only the image; a filter change that
	// hides the widest type therefore narrows it again.
	scr_coord_val widest_type_image = 0;
	for (const fleet_type_data_t &data : visible)
	{
		const image_id img = data.desc->get_base_image();
		if (img != IMG_EMPTY)
		{
			scr_coord_val x = 0, y = 0, w = 0, h = 0;
			display_get_base_image_offset(img, &x, &y, &w, &h);
			widest_type_image = max(widest_type_image, w);
		}
	}
	for (uint8 i = 0; i < LABEL_COLUMNS; i++)
	{
		fleet_column_widths[i] = max(fleet_type_default_widths[i],
			table_sort_button_t::get_text_width(fleet_column_titles[i]));
	}
	if (widest_type_image > 0)
	{
		fleet_column_widths[0] = max(fleet_column_widths[0], widest_type_image + D_H_SPACE);
	}
	build_fleet_header();

	sint64 total_fixed = 0, total_staff = 0, total_running = 0, total_fuel = 0;
	uint32 total_vehicles = 0;
	for (uint32 t = 0; t < visible.get_count(); t++)
	{
		fleet_type_data_t &data = visible[t];
		total_fixed += data.fixed_cost;
		total_staff += data.staff_cost;
		total_running += data.running_cost;
		total_fuel += data.fuel_cost;
		total_vehicles += data.count;

		fleet_row_t *row = new fleet_row_t(LABEL_COLUMNS);
		row->desc = data.desc;
		row->set_column_widths(fleet_column_widths, LABEL_COLUMNS);
		row->set_icon_cell(translator::translate(data.desc->get_name()), data.desc->get_base_image(), player->get_player_nr());
		row->set_cell(1, data.count);
		row->set_cell(2, data.status[7], data.status[7] == 0 ? SYSCOL_TEXT_INACTIVE : SYSCOL_TEXT);
		const uint16 attention = data.due_maintenance + data.due_overhaul;
		row->set_cell(3, attention, attention == 0 ? SYSCOL_TEXT_INACTIVE : COL_DANGER);
		char monthly_text[64];
		money_to_string(monthly_text,
			(double)(welt->calc_adjusted_monthly_figure(data.fixed_cost) + data.staff_cost) / 100.0, false);
		row->set_cell(4, monthly_text);
		char per_km_text[64];
		money_to_string(per_km_text, (double)(data.running_cost + data.fuel_cost) / 100.0, true);
		row->set_cell(5, per_km_text);
		type_list.take_component(row);
	}

	char monthly_text[64], per_km_text[64];
	money_to_string(monthly_text,
		(double)(welt->calc_adjusted_monthly_figure(total_fixed) + total_staff) / 100.0, false);
	money_to_string(per_km_text, (double)(total_running + total_fuel) / 100.0, true);
	lb_fleet_summary.buf().printf(translator::translate("Owned vehicles: %u; fixed and staff cost: %s/month; running and fuel cost: %s/km"),
		total_vehicles, monthly_text, per_km_text);
	lb_fleet_summary.update();
	for (uint8 i = 0; i < LABEL_COLUMNS; i++)
	{
		fleet_sort_headers[i].pressed = i == fleet_sort_column;
		fleet_sort_headers[i].set_reverse(!fleet_sort_reverse);
	}
	// Lay the new rows out before the next draw. The list only resizes its
	// container when the container's minimum size changes during a draw, so a
	// list that is refilled between draws must recalculate the container itself.
	type_list.sort(0);
	// Re-select the type after the rebuild so its row stays highlighted, but
	// only when the list held the window focus. Restoring the selection
	// otherwise would take focus back from a text input every second.
	if (preserve_selection  &&  selected_type != NULL)
	{
		for (uint32 i = 0; i < type_list.get_count(); i++)
		{
			const fleet_row_t *row = dynamic_cast<const fleet_row_t *>(type_list.get_element(i));
			if (row != NULL  &&  row->desc == selected_type)
			{
				type_list.set_selection(i);
				break;
			}
		}
	}
	if (selected_type != NULL)
	{
		fill_type_detail();
		fill_type_policies();
	}
}

void fleet_management_frame_t::fill_type_detail()
{
	const sint32 old_scroll = type_detail_scroll.get_scroll_y();
	type_detail.remove_all();
	type_detail.set_table_layout(1, 0);
	type_detail.set_alignment(ALIGN_TOP | ALIGN_LEFT);
	type_detail.set_spacing(scr_size(0, D_V_SPACE));
	type_detail.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));

	if (selected_type == NULL  ||  player == NULL)
	{
		type_detail.new_component<gui_label_t>(translator::translate("Select a vehicle type to see its details."));
		type_detail.new_component<gui_fill_t>(true, true);
		for (uint8 i = 0; i < max_actions; i++)
		{
			action_buttons[i].enable(false);
		}
		return;
	}

	vector_tpl<fleet_type_data_t> types;
	collect_fleet_types(player, types);
	fleet_type_data_t *data = NULL;
	for (uint32 t = 0; t < types.get_count(); t++)
	{
		if (types[t].desc == selected_type)
		{
			data = &types[t];
			break;
		}
	}
	if (data == NULL)
	{
		selected_type = NULL;
		type_detail.new_component<gui_label_t>(translator::translate("The selected type is no longer in the fleet."));
		for (uint8 i = 0; i < max_actions; i++)
		{
			action_buttons[i].enable(false);
		}
		return;
	}

	for (uint8 i = 0; i < max_actions; i++)
	{
		action_buttons[i].enable(true);
	}

	// List all for sale and Mothball stored run without a dialogue (see
	// send_action), so their tooltips carry the number of loose depot
	// vehicles they would change. Both actions iterate the loose vehicle
	// lists of the player's depots, as tool_fleet_action_t does.
	uint32 loose_vehicles = 0;
	uint32 not_mothballed = 0;
	for (depot_t *const depot : depot_t::get_depot_list())
	{
		if (depot->get_owner_nr() != player->get_player_nr())
		{
			continue;
		}
		for (vehicle_t *const v : depot->get_vehicle_list())
		{
			if (v->get_desc() == selected_type)
			{
				loose_vehicles++;
				if (!v->get_is_mothballed())
				{
					not_mothballed++;
				}
			}
		}
	}
	// Each key is translated once, here, before the count is formatted in.
	// button_t::set_tooltip() looks its argument up again, but the formatted
	// sentence matches no translation key and passes through unchanged.
	depot_action_tooltips[0].clear();
	depot_action_tooltips[0].printf(translator::translate("List loose vehicles of the type on the second-hand market. Another company must buy them. Currently %u loose vehicles of this type."),
		loose_vehicles);
	action_buttons[4].set_tooltip(depot_action_tooltips[0].get_str());
	depot_action_tooltips[1].clear();
	depot_action_tooltips[1].printf(translator::translate("Mothball every loose vehicle of the type. Currently %u loose vehicles of this type are not mothballed."),
		not_mothballed);
	action_buttons[7].set_tooltip(depot_action_tooltips[1].get_str());

	// Sort the Vehicles table by the selected column. The type list is small,
	// so insertion sort keeps the code local. Sorting before the specification
	// is rebuilt makes the specification's condition rows use the first row
	// that the player sees.
	for (uint32 i = 1; i < data->vehicles.get_count(); i++)
	{
		vehicle_t *const current = data->vehicles[i];
		uint32 j = i;
		while (j > 0)
		{
			sint32 compare = compare_fleet_items(data->vehicles[j - 1], current, item_sort_column);
			if (item_sort_reverse)
			{
				compare = -compare;
			}
			if (compare <= 0)
			{
				break;
			}
			data->vehicles[j] = data->vehicles[j - 1];
			j--;
		}
		data->vehicles[j] = current;
	}

	// The type's icon and name head the detail pane. The same type is named
	// again inside the depot specification below.
	gui_aligned_container_t *title_row = type_detail.add_table(2, 1);
	title_row->set_spacing(scr_size(D_H_SPACE, 0));
	title_row->new_component<gui_image_t>(data->desc->get_base_image(), player->get_player_nr(), ALIGN_TOP, true);
	gui_label_t *title = title_row->new_component<gui_label_t>(translator::translate(data->desc->get_name()));
	title->set_color(SYSCOL_TEXT_TITLE);
	title->set_tooltip(translator::translate(data->desc->get_name()));
	type_detail.end_table();

	// The specification is added at its full height. The detail pane scrolls as
	// a whole, so the specification never has an inner scrollbar of its own.
	// Add it before rebuilding it: the table clears the child's margins when it
	// is added, and set_vehicle() then applies the specification's own margins.
	type_detail.add_component(&type_vehicle_spec);
	type_vehicle_spec.apply_margins();
	// The specification is rebuilt from the depot's own component and sits at
	// the top of the detail, so power, weight, staff and the other figures are
	// visible without scrolling past the vehicle list.
	const vehicle_t *const first_vehicle = data->vehicles.empty() ? NULL : data->vehicles[0];
	if (data->desc != detail_spec_desc  ||  first_vehicle != detail_spec_vehicle)
	{
		type_vehicle_spec.set_compact_width(true);
		type_vehicle_spec.set_vehicle(data->desc, 0, 65535, 0, 255, first_vehicle);
		detail_spec_desc = data->desc;
		detail_spec_vehicle = first_vehicle;
	}
	type_detail.new_component<gui_divider_t>();
	// The individual vehicles of the type.
	type_detail.new_component<gui_label_t>(translator::translate("Vehicles"), SYSCOL_TEXT_TITLE);
	// The header row is the member container item_header, cleared and
	// refilled here rather than created as an owned table: this function
	// also runs from a click on one of the sort headers, and deleting the
	// container that holds the clicked button during event dispatch would
	// crash gui_container_t::infowin_event after it returns.
	item_header.remove_all();
	item_header.set_table_layout(6, 1);
	item_header.set_spacing(scr_size(0, 0));
	item_header.set_shrink_to_min(true);
	static const char *const item_tooltips[6] = {
		"The Consist this vehicle is in, or Stored if it is loose in a depot. Click to sort.",
		"The vehicle's Fleet status: in service, stored, under overhaul, in maintenance, replenishing, laid over, mothballed or for sale. Click to sort.",
		"Time since the vehicle was purchased, in months up to one year and in years and months thereafter. Click to sort.",
		"Kilometres travelled since the vehicle was new. Click to sort.",
		"Kilometres or months since the last overhaul, whichever interval the type uses. Click to sort.",
		"The depot job's queue position and time remaining. Empty when the vehicle has no depot job. Click to sort."
	};
	// Measure every cell before the header is built, so a column fits its
	// widest value as well as its title. Age can use two lines, and both are
	// measured.
	struct fleet_item_text_t
	{
		char age_years[32], age_months[32], odometer[64], since[64], job[128];
	};
	vector_tpl<fleet_item_text_t> item_texts;
	for (uint8 i = 0; i < 6; i++)
	{
		item_column_widths[i] = max(fleet_item_default_widths[i],
			table_sort_button_t::get_text_width(fleet_item_titles[i]));
	}
	for (vehicle_t *const v : data->vehicles)
	{
		fleet_item_text_t text;
		fleet_format_age(text.age_years, lengthof(text.age_years), text.age_months, lengthof(text.age_months),
			welt->get_current_month() - v->get_purchase_time());
		snprintf(text.odometer, lengthof(text.odometer), translator::translate("%u km"), v->get_km_since_new());
		fleet_format_since_overhaul(text.since, lengthof(text.since), v);
		if (v->has_depot_job())
		{
			snprintf(text.job, lengthof(text.job), "%s %u %i", translator::translate("Depot job"),
				v->get_depot_queue_index(), (sint32)(v->get_depot_release_time() - welt->get_ticks()));
		}
		else
		{
			text.job[0] = 0;
		}
		item_texts.append(text);
		item_column_widths[0] = max(item_column_widths[0], fleet_text_cell_width(fleet_item_where(v)));
		item_column_widths[1] = max(item_column_widths[1], fleet_text_cell_width(fleet_status_name(fleet_status_of(v))));
		item_column_widths[2] = max(item_column_widths[2], fleet_text_cell_width(text.age_years));
		item_column_widths[2] = max(item_column_widths[2], fleet_text_cell_width(text.age_months));
		item_column_widths[3] = max(item_column_widths[3], fleet_text_cell_width(text.odometer));
		item_column_widths[4] = max(item_column_widths[4], fleet_text_cell_width(text.since));
		item_column_widths[5] = max(item_column_widths[5], fleet_text_cell_width(text.job));
	}
	for (uint8 i = 0; i < 6; i++)
	{
		configure_fleet_sort_header(item_sort_headers[i], fleet_item_titles[i], item_column_widths[i]);
		item_sort_headers[i].set_tooltip(item_tooltips[i]);
		item_sort_headers[i].pressed = i == item_sort_column;
		item_sort_headers[i].set_reverse(!item_sort_reverse);
		item_header.add_component(&item_sort_headers[i]);
	}
	type_detail.add_component(&item_header);
	if (data->vehicles.empty())
	{
		type_detail.new_component<gui_label_t>(translator::translate("No vehicles of this type."));
	}
	for (uint32 r = 0; r < item_texts.get_count(); r++)
	{
		const fleet_item_text_t &text = item_texts[r];
		const vehicle_t *const v = data->vehicles[r];
		fleet_item_row_t *row = new fleet_item_row_t((r & 1) ? SYSCOL_TD_BACKGROUND_SUM : SYSCOL_TD_BACKGROUND);
		row->set_column_widths(item_column_widths);
		row->cell(0).set_cell_text(fleet_item_where(v));
		row->cell(1).set_cell_text(fleet_status_name(fleet_status_of(v)));
		row->cell(2).set_cell_text(text.age_years, text.age_months[0] ? text.age_months : NULL);
		row->cell(3).set_cell_text(text.odometer);
		row->cell(4).set_cell_text(text.since);
		row->cell(5).set_cell_text(text.job);
		type_detail.take_component(row);
	}


	gui_label_buf_t *summary = type_detail.new_component<gui_label_buf_t>();
	summary->buf().printf(translator::translate("%u owned:"), data->count);
	bool first_status = true;
	for (uint8 s = 0; s < fleet_status_count; s++)
	{
		if (data->status[s] == 0)
		{
			continue;
		}
		summary->buf().append(first_status ? " " : ", ");
		summary->buf().printf("%u %s", data->status[s], fleet_status_name(s));
		first_status = false;
	}
	summary->update();

	// The fleet-level values.
	gui_aligned_container_t *values = type_detail.add_table(2, 0);
	values->set_spacing(scr_size(D_H_SPACE, 1));
	const auto add_value = [&](const char *name, const char *value) {
		values->new_component<gui_label_t>(translator::translate(name));
		gui_label_buf_t *label = values->new_component<gui_label_buf_t>();
		label->buf().append(value);
		label->update();
	};
	char value_text[64], fixed_text[64], staff_text[64], age_text[64], upgrade_text[256];
	money_to_string(value_text, (double)data->value / 100.0, false);
	money_to_string(fixed_text, (double)welt->calc_adjusted_monthly_figure(data->fixed_cost) / 100.0, false);
	money_to_string(staff_text, (double)data->staff_cost / 100.0, false);
	const double average_age = data->count > 0 ? (double)data->age_sum / data->count : 0.0;
	if (average_age > 12.0)
	{
		const sint32 months = (sint32)(average_age + 0.5);
		const sint32 years = months / 12;
		const sint32 remainder = months % 12;
		if (remainder == 0)
		{
			snprintf(age_text, lengthof(age_text), translator::translate(years == 1 ? "%i year" : "%i years"), years);
		}
		else
		{
			snprintf(age_text, lengthof(age_text), translator::translate("%i years %i months"), years, remainder);
		}
	}
	else
	{
		snprintf(age_text, lengthof(age_text), translator::translate("%.1f months"), average_age);
	}
	if (data->desc->get_upgrades_count() > 0)
	{
		const vehicle_desc_t *upgrade = data->desc->get_upgrades(0);
		snprintf(upgrade_text, lengthof(upgrade_text),
			data->count == 1 ? translator::translate("%s (1 vehicle)") : translator::translate("%s (%u vehicles)"),
			upgrade != NULL ? translator::translate(upgrade->get_name()) : translator::translate("None"),
			data->count);
	}
	else
	{
		strcpy(upgrade_text, translator::translate("None"));
	}
	add_value("Owned value", value_text);
	add_value("Monthly fixed cost", fixed_text);
	add_value("Monthly staff cost", staff_text);
	add_value("Average age", age_text);
	add_value("Upgrade", upgrade_text);
	type_detail.end_table();

	// The complete status breakdown in two rows, so the horizontal space is
	// used instead of eight separate lines.
	type_detail.new_component<gui_label_t>("Fleet status", SYSCOL_TEXT_TITLE);
	gui_aligned_container_t *status_table = type_detail.add_table(4, 0);
	status_table->set_spacing(scr_size(D_H_SPACE, 1));
	status_table->set_shrink_to_min(true);
	for (uint8 s = 0; s < fleet_status_count; s++)
	{
		gui_label_buf_t *cell = status_table->new_component<gui_label_buf_t>(
			data->status[s] == 0 ? SYSCOL_TEXT_INACTIVE : SYSCOL_TEXT);
		cell->buf().printf("%s: %u", fleet_status_name(s), data->status[s]);
		cell->update();
	}
	type_detail.end_table();

	// The lines and depots that use the type.
	gui_label_buf_t *lines_label = type_detail.new_component<gui_label_buf_t>();
	lines_label->buf().append(translator::translate("Lines: "));
	if (data->lines.empty())
	{
		lines_label->buf().append(translator::translate("none"));
	}
	else
	{
		for (uint32 i = 0; i < data->lines.get_count(); i++)
		{
			lines_label->buf().append(i == 0 ? "" : ", ");
			lines_label->buf().append(data->lines[i]->get_name());
		}
	}
	lines_label->update();

	gui_label_buf_t *depots_label = type_detail.new_component<gui_label_buf_t>();
	depots_label->buf().append(translator::translate("Depots: "));
	if (data->depots.empty())
	{
		depots_label->buf().append(translator::translate("none"));
	}
	else
	{
		for (uint32 i = 0; i < data->depots.get_count(); i++)
		{
			depots_label->buf().append(i == 0 ? "" : ", ");
			depots_label->buf().append(data->depots[i]->get_name());
		}
	}
	depots_label->update();

	type_detail.new_component<gui_fill_t>(true, true);

	// The detail is rebuilt between draws, so lay it out now. The scrollpane
	// supplies the available client width.
	scr_size detail_size = type_detail_scroll.get_client().get_size();
	if (detail_size.w <= 0)
	{
		detail_size = type_detail.get_min_size();
	}
	detail_size.w = max(detail_size.w, type_detail.get_min_size().w);
	detail_size.h = type_detail.get_min_size().h;
	type_detail.set_size(detail_size);
	type_detail_scroll.set_scroll_position(0, old_scroll);
}


// One row of the Maintenance tab before it is turned into a fleet_row_t. The
// sort keys and the job reference travel together, so sorting the rows keeps
// the Prioritise button pointing at the selected job.
struct maintenance_row_t
{
	depot_t *depot = NULL;
	convoihandle_t cnv;
	char type[128] = { 0 };
	char depot_name[128] = { 0 };
	char job[64] = { 0 };
	uint32 queue = 0;
	sint32 remaining = 0;
	char consist[128] = { 0 };
	bool summary = false;
};

static int compare_maintenance_rows(const maintenance_row_t &a, const maintenance_row_t &b, uint8 column)
{
	switch (column)
	{
		case 1: return strcmp(a.depot_name, b.depot_name);
		case 2: return strcmp(a.job, b.job);
		case 3: return a.queue < b.queue ? -1 : (a.queue > b.queue ? 1 : 0);
		case 4: return a.remaining < b.remaining ? -1 : (a.remaining > b.remaining ? 1 : 0);
		case 5: return strcmp(a.consist, b.consist);
		default: return strcmp(a.type, b.type);
	}
}

void fleet_management_frame_t::fill_maintenance()
{
	// Keep the selected job across the once-per-second rebuild so that the
	// Prioritise and Deprioritise buttons act on it.
	const int old_selection = maintenance_list.get_selection();
	const bool preserve_selection = old_selection >= 0
		&&  maintenance_list.get_selected_item() == win_get_focus();
	job_ref_t old_ref;
	const bool had_selection = old_selection >= 0  &&  old_selection < (int)job_refs.get_count();
	if (had_selection)
	{
		old_ref = job_refs[old_selection];
	}
	maintenance_list.clear_elements();
	job_refs.clear();
	uint32 waiting = 0, in_progress = 0, complete = 0;
	const bool simplified = welt->get_settings().get_simplified_maintenance();

	// The capital cost that simplified maintenance adds is the difference
	// between the two valuations: the normal model values a vehicle at its
	// purchase price, while the simplified model values it at 100 / starting
	// availability of that price, because the normal model buys cover for the
	// time a vehicle spends being maintained. The Maintenance tab always
	// reports the figure; in simplified mode it replaces the queue message.
	sint64 normal_value = 0, simplified_value = 0;
	vector_tpl<vehicle_t*> owned;
	collect_owned_vehicles(player, owned);
	for (vehicle_t *const v : owned)
	{
		normal_value += v->get_desc()->get_value_without_simplified_maintenance();
		simplified_value += v->get_desc()->get_value();
	}
	const sint64 capital_difference = simplified_value - normal_value;
	char capital_money[64];
	money_to_string(capital_money, (double)capital_difference / 100.0, false);
	lb_maintenance_cost.buf().printf(translator::translate(simplified
		? "Simplified maintenance adds %s to the capital cost of the fleet."
		: "Normal maintenance: simplified maintenance would add %s to the capital cost of the fleet."), capital_money);
	lb_maintenance_cost.set_tooltip(translator::translate(
		"Normal maintenance values a vehicle at its purchase price. Simplified maintenance values it at 100 / availability percent of that price, because the normal model buys cover for the time a vehicle spends in maintenance."));
	lb_maintenance_cost.update();

	vector_tpl<maintenance_row_t> rows;
	if (simplified)
	{
		maintenance_row_t row;
		snprintf(row.type, lengthof(row.type), "%s", translator::translate("Capital cost difference"));
		snprintf(row.depot_name, lengthof(row.depot_name), "%s", translator::translate("Simplified maintenance"));
		snprintf(row.job, lengthof(row.job), "%s", capital_money);
		row.queue = owned.get_count();
		row.remaining = 0;
		snprintf(row.consist, lengthof(row.consist), "%s", translator::translate("Normal maintenance is not simulated"));
		rows.append(row);
	}
	else
	{
		for (depot_t *const dep : depot_t::get_depot_list())
		{
			if (dep->get_owner_nr() != player->get_player_nr())
			{
				continue;
			}
			maintenance_row_t summary;
			summary.depot = dep;
			summary.summary = true;
			snprintf(summary.type, lengthof(summary.type), "%s", dep->get_name());
			snprintf(summary.depot_name, lengthof(summary.depot_name), "%s", translator::translate("Depot summary"));
			snprintf(summary.job, lengthof(summary.job), "%u/%u", dep->count_in_progress_depot_jobs(),
				dep->get_tile()->get_desc()->get_max_vehicles_under_maintenance());
			summary.queue = dep->get_maintenance_queue().get_count();
			summary.remaining = dep->get_vehicle_list().get_count();
			rows.append(summary);

			for (vehicle_t *const v : dep->get_maintenance_queue())
			{
				maintenance_row_t row;
				row.depot = dep;
				snprintf(row.type, lengthof(row.type), "%s", translator::translate(v->get_desc()->get_name()));
				snprintf(row.depot_name, lengthof(row.depot_name), "%s", dep->get_name());
				snprintf(row.job, lengthof(row.job), "%s",
					v->get_depot_job_type() == vehicle_t::depot_job_type_overhaul
						? translator::translate("Under overhaul") : translator::translate("In maintenance"));
				row.queue = v->get_depot_queue_index();
				row.remaining = (sint32)(v->get_depot_release_time() - welt->get_ticks());
				snprintf(row.consist, lengthof(row.consist), "%s",
					v->get_convoi() != NULL ? v->get_convoi()->get_name() : translator::translate("Loose"));
				for (const convoihandle_t cnv : welt->convoys())
				{
					if (cnv.is_bound()  &&  &*cnv == v->get_convoi())
					{
						row.cnv = cnv;
						break;
					}
				}
				rows.append(row);
				switch (v->get_depot_job_state())
				{
					case vehicle_t::depot_job_waiting: waiting++; break;
					case vehicle_t::depot_job_in_progress: in_progress++; break;
					case vehicle_t::depot_job_complete: complete++; break;
					default: break;
				}
			}
		}
	}

	// Stable insertion sort by the selected column.
	for (uint32 i = 1; i < rows.get_count(); i++)
	{
		maintenance_row_t current = rows[i];
		uint32 j = i;
		while (j > 0)
		{
			sint32 compare = compare_maintenance_rows(rows[j - 1], current, maintenance_sort_column);
			if (maintenance_sort_reverse)
			{
				compare = -compare;
			}
			if (compare <= 0)
			{
				break;
			}
			rows[j] = rows[j - 1];
			j--;
		}
		rows[j] = current;
	}

	// Fit each column to its widest cell text and to the width that its sort
	// header needs, so neither a header title nor a cell text is clipped. A
	// column never shrinks below its default, so the table keeps its shape
	// when every value in it is short.
	for (uint8 c = 0; c < 6; c++)
	{
		maintenance_column_widths[c] = max(maintenance_default_widths[c],
			table_sort_button_t::get_text_width(maintenance_column_titles[c]));
	}
	char number[64];
	for (const maintenance_row_t &data : rows)
	{
		maintenance_column_widths[0] = max(maintenance_column_widths[0], fleet_text_cell_width(data.type));
		maintenance_column_widths[1] = max(maintenance_column_widths[1], fleet_text_cell_width(data.depot_name));
		maintenance_column_widths[2] = max(maintenance_column_widths[2], fleet_text_cell_width(data.job));
		maintenance_column_widths[3] = max(maintenance_column_widths[3],
			fleet_text_cell_width(fleet_number_text(number, data.queue)));
		maintenance_column_widths[4] = max(maintenance_column_widths[4],
			fleet_text_cell_width(fleet_number_text(number, data.remaining)));
		maintenance_column_widths[5] = max(maintenance_column_widths[5], fleet_text_cell_width(data.consist));
	}

	// Rebuild the header only when a column width changes, so a sort click
	// does not replace the header row that is dispatching it.
	bool rebuild_header = false;
	for (uint8 c = 0; c < 6; c++)
	{
		rebuild_header = rebuild_header || maintenance_column_widths[c] != maintenance_header_widths[c];
	}
	if (rebuild_header)
	{
		build_maintenance_header();
	}

	for (uint32 i = 0; i < rows.get_count(); i++)
	{
		const maintenance_row_t &data = rows[i];
		fleet_row_t *row = new fleet_row_t(6);
		row->set_column_widths(maintenance_column_widths, 6);
		row->set_cell(0, data.type);
		row->set_cell(1, data.depot_name);
		row->set_cell(2, data.job);
		row->set_cell(3, data.queue);
		row->set_cell(4, data.remaining);
		row->set_cell(5, data.consist);
		maintenance_list.take_component(row);
		job_ref_t ref;
		ref.depot = data.depot;
		ref.cnv = data.cnv;
		job_refs.append(ref);
	}

	lb_maintenance_summary.buf().printf(translator::translate("Waiting: %u; in progress: %u; completed: %u"), waiting, in_progress, complete);
	lb_maintenance_summary.update();
	bt_prioritise.enable(!simplified  &&  !job_refs.empty());
	bt_deprioritise.enable(!simplified  &&  !job_refs.empty());
	if (maintenance_list.get_count() == 0)
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("No depot jobs."));
		maintenance_list.take_component(row);
	}
	for (uint8 i = 0; i < 6; i++)
	{
		maintenance_sort_headers[i].pressed = i == maintenance_sort_column;
		maintenance_sort_headers[i].set_reverse(!maintenance_sort_reverse);
	}
	maintenance_list.sort(0);
	if (had_selection  &&  preserve_selection)
	{
		for (uint32 i = 0; i < job_refs.get_count(); i++)
		{
			const job_ref_t &ref = job_refs[i];
			if (ref.depot == old_ref.depot
				&&  ((old_ref.cnv.is_bound() && ref.cnv == old_ref.cnv)
					|| (!old_ref.cnv.is_bound() && !ref.cnv.is_bound())))
			{
				maintenance_list.set_selection(i);
				break;
			}
		}
	}
	// A new column width changes the window's minimum width, and the page
	// keeps the width that it was last laid out with. Lay the whole window out
	// again at the new minimum so that the header and the rows keep the same
	// left edges and the table cannot draw over the neighbouring pane.
	if (rebuild_header)
	{
		reset_min_windowsize();
	}
}

void fleet_management_frame_t::build_maintenance_header()
{
	maintenance_header.remove_all();
	maintenance_header.set_table_layout(6, 1);
	maintenance_header.set_spacing(scr_size(0, 0));
	maintenance_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	maintenance_header.set_shrink_to_min(true);
	for (uint8 i = 0; i < 6; i++)
	{
		configure_fleet_sort_header(maintenance_sort_headers[i], maintenance_column_titles[i], maintenance_column_widths[i]);
		maintenance_header.add_component(&maintenance_sort_headers[i]);
		maintenance_header_widths[i] = maintenance_column_widths[i];
	}
	// Lay the rebuilt header out now: the page is not resized when the header
	// is rebuilt, so without this the new cells keep their construction
	// positions and all draw at the left edge.
	maintenance_header.set_size(maintenance_header.get_min_size());
}

static bool fleet_slot_matches(const vehicle_t *v, const consist_order_element_t &element)
{
	for (uint32 a = 0; a < element.get_count(); a++)
	{
		const vehicle_description_element &description = element.get_vehicle_description(a);
		if (description.specific_vehicle != NULL)
		{
			if (v->get_desc() == description.specific_vehicle)
			{
				return true;
			}
		}
		else if (v->matches_consist_order_element(element, 0))
		{
			return true;
		}
	}
	return false;
}

// One line of the Lines tab before it is turned into a fleet_row_t. The sort
// keys and the line handle travel together, so sorting the rows keeps the
// selection and the detail pane pointing at the same line.
struct line_row_t
{
	linehandle_t line;
	char name[256] = { 0 };
	uint32 consists = 0;
	uint32 required_min = 0;
	uint32 required_max = 0;
	uint32 shortfall = 0;
	char note[64] = { 0 };
};

static int compare_line_rows(const line_row_t &a, const line_row_t &b, uint8 column)
{
	switch (column)
	{
		case 1: return a.consists < b.consists ? -1 : (a.consists > b.consists ? 1 : 0);
		case 2:
			if (a.required_min != b.required_min)
			{
				return a.required_min < b.required_min ? -1 : 1;
			}
			return a.required_max < b.required_max ? -1 : (a.required_max > b.required_max ? 1 : 0);
		case 3: return a.shortfall < b.shortfall ? -1 : (a.shortfall > b.shortfall ? 1 : 0);
		// The Note column is sorted by the text that it displays, so the
		// order follows the current language rather than an internal flag.
		case 4: return strcmp(a.note, b.note);
		default: return strcmp(a.name, b.name);
	}
}

void fleet_management_frame_t::build_lines_header()
{
	lines_header.remove_all();
	lines_header.set_table_layout(5, 1);
	lines_header.set_spacing(scr_size(0, 0));
	// The scrolled list adds D_H_SPACE around its rows, so the header uses the
	// same left inset and reserves the list's vertical scrollbar on the right.
	lines_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	lines_header.set_shrink_to_min(true);
	for (uint8 i = 0; i < 5; i++)
	{
		configure_fleet_sort_header(line_sort_headers[i], line_column_titles[i], line_column_widths[i]);
		lines_header.add_component(&line_sort_headers[i]);
		line_header_widths[i] = line_column_widths[i];
	}
	// Lay the rebuilt header out now: the page is not resized when the header
	// is rebuilt, so without this the new cells keep their construction
	// positions and all draw at the left edge.
	lines_header.set_size(lines_header.get_min_size());
}

void fleet_management_frame_t::fill_lines()
{
	const bool preserve_selection = lines_list.get_selected_item() != NULL
		&&  lines_list.get_selected_item() == win_get_focus();
	lines_list.clear_elements();
	line_refs.clear();

	vector_tpl<vehicle_t*> owned;
	collect_owned_vehicles(player, owned);

	vector_tpl<linehandle_t> lines;
	vector_tpl<line_row_t> rows;
	player->simlinemgmt.get_lines(simline_t::line, &lines, 0, true);
	for (const linehandle_t line : lines)
	{
		line_row_t row;
		row.line = line;
		// sprintf_s (the MSVC snprintf macro in simworld.h) fails when the text
		// does not fit, so copy a long line name with explicit truncation.
		const char *const line_name = line->get_name();
		strncpy(row.name, line_name != NULL ? line_name : "", lengthof(row.name) - 1);
		row.name[lengthof(row.name) - 1] = 0;
		row.consists = line->get_target_convoy_count() != 0 ? line->get_target_convoy_count() : line->count_convoys();
		schedule_t *schedule = line->get_schedule();
		uint32 mandatory_slots = 0, all_slots = 0, order_entries = 0;
		vector_tpl<vehicle_t*> matches;
		if (schedule != NULL)
		{
			for (const schedule_entry_t &entry : schedule->entries)
			{
				if (!schedule->entry_has_consist_order(entry.unique_entry_id))
				{
					continue;
				}
				const consist_order_t &order = schedule->get_consist_order(entry.unique_entry_id);
				order_entries++;
				for (uint32 s = 0; s < order.get_count(); s++)
				{
					const consist_order_element_t &element = order.get_order(s);
					if (!element.is_optional())
					{
						mandatory_slots++;
					}
					all_slots++;
					for (vehicle_t *const v : owned)
					{
						if (!matches.is_contained(v)  &&  fleet_slot_matches(v, element))
						{
							matches.append(v);
						}
					}
				}
			}
		}
		row.required_min = mandatory_slots * row.consists;
		row.required_max = all_slots * row.consists;
		row.shortfall = matches.get_count() < row.required_min ? row.required_min - matches.get_count() : 0;
		snprintf(row.note, lengthof(row.note), "%s", translator::translate(order_entries > 0
			? "Depot order"
			: "Uses its existing consists"));
		rows.append(row);
	}

	// Stable insertion sort by the selected column.
	for (uint32 i = 1; i < rows.get_count(); i++)
	{
		line_row_t current = rows[i];
		uint32 j = i;
		while (j > 0)
		{
			sint32 compare = compare_line_rows(rows[j - 1], current, line_sort_column);
			if (line_sort_reverse)
			{
				compare = -compare;
			}
			if (compare <= 0)
			{
				break;
			}
			rows[j] = rows[j - 1];
			j--;
		}
		rows[j] = current;
	}

	// Fit each column to its widest cell text and to the width that its sort
	// header needs, so neither a header title nor the line name is clipped. A
	// column never shrinks below its default, so the table keeps its shape
	// when every value in it is short.
	for (uint8 c = 0; c < 5; c++)
	{
		line_column_widths[c] = max(line_default_widths[c],
			table_sort_button_t::get_text_width(line_column_titles[c]));
	}
	char number[64];
	char requirement[64];
	for (const line_row_t &data : rows)
	{
		line_column_widths[0] = max(line_column_widths[0], fleet_text_cell_width(data.name));
		line_column_widths[1] = max(line_column_widths[1],
			fleet_text_cell_width(fleet_number_text(number, data.consists)));
		if (data.required_min == data.required_max)
		{
			snprintf(requirement, lengthof(requirement), "%u", data.required_min);
		}
		else
		{
			snprintf(requirement, lengthof(requirement), "%u-%u", data.required_min, data.required_max);
		}
		line_column_widths[2] = max(line_column_widths[2], fleet_text_cell_width(requirement));
		line_column_widths[3] = max(line_column_widths[3],
			fleet_text_cell_width(fleet_number_text(number, data.shortfall)));
		line_column_widths[4] = max(line_column_widths[4], fleet_text_cell_width(data.note));
	}

	// Rebuild the header only when a column width changes, so a sort click
	// does not replace the header row that is dispatching it.
	bool rebuild_header = false;
	for (uint8 c = 0; c < 5; c++)
	{
		rebuild_header = rebuild_header || line_column_widths[c] != line_header_widths[c];
	}
	if (rebuild_header)
	{
		build_lines_header();
	}

	for (const line_row_t &data : rows)
	{
		fleet_row_t *row = new fleet_row_t(5);
		row->set_column_widths(line_column_widths, 5);
		row->set_cell(0, data.name, data.line->get_line_color());
		row->set_cell(1, data.consists);
		if (data.required_min == data.required_max)
		{
			snprintf(requirement, lengthof(requirement), "%u", data.required_min);
		}
		else
		{
			snprintf(requirement, lengthof(requirement), "%u-%u", data.required_min, data.required_max);
		}
		row->set_cell(2, requirement);
		row->set_cell(3, data.shortfall, data.shortfall == 0 ? SYSCOL_TEXT_INACTIVE : COL_DANGER);
		row->set_cell(4, data.note);
		lines_list.take_component(row);
		line_refs.append(data.line);
	}

	lb_lines_summary.buf().printf(translator::translate("Lines: %u"), lines.get_count());
	lb_lines_summary.update();
	if (rows.get_count() == 0)
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("No lines."));
		lines_list.take_component(row);
	}
	for (uint8 i = 0; i < 5; i++)
	{
		line_sort_headers[i].pressed = i == line_sort_column;
		line_sort_headers[i].set_reverse(!line_sort_reverse);
	}
	lines_list.sort(0);
	if (selected_line.is_bound())
	{
		bool found = false;
		for (uint32 i = 0; i < line_refs.get_count(); i++)
		{
			if (line_refs[i] == selected_line)
			{
				if (preserve_selection)
				{
					lines_list.set_selection(i);
				}
				found = true;
				break;
			}
		}
		if (!found)
		{
			selected_line = linehandle_t();
		}
	}
	// A new column width changes the window's minimum width, and the split
	// keeps the width that it was last laid out with. Lay the whole window out
	// again at the new minimum so that the header and the rows keep the same
	// left edges and the line list cannot draw over the detail pane.
	if (rebuild_header)
	{
		reset_min_windowsize();
	}
	fill_line_detail();
}

void fleet_management_frame_t::fill_line_detail()
{
	const sint32 old_scroll = line_detail_scroll.get_scroll_y();
	line_detail.remove_all();
	line_detail.set_table_layout(1, 0);
	line_detail.set_spacing(scr_size(0, D_V_SPACE));
	line_detail.set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));

	const auto layout_detail = [&]() {
		line_detail.new_component<gui_fill_t>(true, true);
		scr_size detail_size = line_detail_scroll.get_client().get_size();
		if (detail_size.w <= 0)
		{
			detail_size = line_detail.get_min_size();
		}
		detail_size.w = max(detail_size.w, line_detail.get_min_size().w);
		detail_size.h = line_detail.get_min_size().h;
		line_detail.set_size(detail_size);
		// Refresh the scroll pane so its scrollbar visibility (and so the width
		// left for the detail) matches the new content before it is measured.
		line_detail_scroll.set_size(line_detail_scroll.get_size());
		line_detail_scroll.set_scroll_position(0, old_scroll);
	};
	// The scroll pane does not report its content's minimum width, so the
	// window minimum does not include the detail pane; grow the minimum when
	// the selected line's detail is wider than the pane.
	const auto fit_detail_width = [&]() {
		const scr_size client_size = line_detail_scroll.get_client().get_size();
		const scr_size needed = line_detail.get_min_size();
		if (client_size.w > 0  &&  needed.w > client_size.w)
		{
			const scr_size min_win = get_min_windowsize();
			const scr_size new_min(min_win.w + (needed.w - client_size.w), min_win.h);
			set_min_windowsize(new_min);
			const scr_size current = get_windowsize();
			if (current.w < new_min.w)
			{
				set_windowsize(scr_size(new_min.w, current.h));
			}
			layout_detail();
		}
	};

	if (!selected_line.is_bound()  ||  !line_refs.is_contained(selected_line))
	{
		line_detail.new_component<gui_label_t>(translator::translate("Select a line to see its Depot Consist Orders."));
		layout_detail();
		return;
	}

	const linehandle_t line = selected_line;
	schedule_t *schedule = line->get_schedule();
	uint32 order_entries = 0;
	if (schedule != NULL)
	{
		for (const schedule_entry_t &entry : schedule->entries)
		{
			if (schedule->entry_has_consist_order(entry.unique_entry_id))
			{
				order_entries++;
			}
		}
	}

	gui_label_t *title = line_detail.new_component<gui_label_t>(line->get_name());
	title->set_color(line->get_line_color());
	// The staff the line's consists need. It sits above the depot consist orders so
	// that it appears whether or not the line has an order.
	line_detail.new_component<gui_label_t>("Staff", SYSCOL_TEXT_TITLE);
	line_detail.new_component<gui_line_staff_table_t>(line)->update();
	line_detail.new_component<gui_divider_t>();
	if (order_entries == 0)
	{
		line_detail.new_component<gui_label_t>(translator::translate("This line has no Depot Consist Order. It re-uses its existing consists."));
		layout_detail();
		fit_detail_width();
		return;
	}

	line_detail.new_component<gui_label_t>(translator::translate("Depot Consist Orders"), SYSCOL_TEXT_TITLE);
	gui_aligned_container_t *head = line_detail.add_table(8, 1);
	head->set_spacing(scr_size(0, 0));
	head->set_shrink_to_min(true);
	static const char *const detail_titles[8] = { "Slot", "Required", "Per Consist", "Required total", "Owned", "In service", "In depots", "Shortfall" };
	for (uint8 i = 0; i < 8; i++)
	{
		gui_table_header_t *header = head->new_component<gui_table_header_t>(
			translator::translate(detail_titles[i]), SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
		header->set_flexible(false, false);
		set_fleet_header_width(*header, line_detail_widths[i]);
	}
	line_detail.end_table();

	vector_tpl<vehicle_t*> owned;
	collect_owned_vehicles(player, owned);
	const uint32 consists = line->get_target_convoy_count() != 0 ? line->get_target_convoy_count() : line->count_convoys();

	if (schedule != NULL)
	{
		for (const schedule_entry_t &entry : schedule->entries)
		{
			if (!schedule->entry_has_consist_order(entry.unique_entry_id))
			{
				continue;
			}
			const consist_order_t &order = schedule->get_consist_order(entry.unique_entry_id);
			if (order.get_count() == 0)
			{
				continue;
			}
			const grund_t *gr = welt->lookup(entry.pos);
			depot_t *dep = gr != NULL ? gr->get_depot() : NULL;
			gui_label_buf_t *depot_label = line_detail.new_component<gui_label_buf_t>(SYSCOL_TEXT_TITLE);
			depot_label->buf().printf("%s: %s", translator::translate("Depot"),
				dep != NULL ? dep->get_name() : entry.pos.get_str());
			depot_label->update();

			for (uint32 s = 0; s < order.get_count(); s++)
			{
				const consist_order_element_t &element = order.get_order(s);
				cbuffer_t required;
				bool any_rule = false;
				for (uint32 a = 0; a < element.get_count(); a++)
				{
					const vehicle_desc_t *desc = element.get_vehicle_description(a).specific_vehicle;
					if (desc == NULL)
					{
						any_rule = true;
					}
					else
					{
						if (a > 0)
						{
							required.append(", ");
						}
						required.append(translator::translate(desc->get_name()));
					}
				}
				if (any_rule)
				{
					if (required.get_str()[0] != 0)
					{
						required.append(", ");
					}
					required.append(translator::translate("Any vehicle matching the rule"));
				}

				uint32 slot_owned = 0, slot_in_service = 0, slot_in_depots = 0;
				for (vehicle_t *const v : owned)
				{
					if (!fleet_slot_matches(v, element))
					{
						continue;
					}
					slot_owned++;
					if (v->get_convoi() != NULL)
					{
						if (v->get_convoi()->get_line().is_bound()  &&  v->get_convoi()->get_line() == line)
						{
							slot_in_service++;
						}
					}
					else if (v->get_depot_release_time() <= welt->get_ticks()
						&&  (!v->has_depot_job() || v->is_depot_job_complete()))
					{
						slot_in_depots++;
					}
				}

				fleet_row_t *row = new fleet_row_t(8);
				row->set_column_widths(line_detail_widths, 8);
				char slot[32], per_consist[16], total[32];
				snprintf(slot, lengthof(slot), element.is_optional() ? translator::translate("Optional slot") : "%u", s + 1);
				strcpy(per_consist, element.is_optional() ? "0-1" : "1");
				snprintf(total, lengthof(total), element.is_optional() ? "0-%u" : "%u", consists);
				row->set_cell(0, slot);
				row->set_cell(1, required.get_str());
				row->set_cell(2, per_consist);
				row->set_cell(3, total);
				row->set_cell(4, slot_owned, slot_owned == 0 ? COL_DANGER : SYSCOL_TEXT);
				row->set_cell(5, slot_in_service);
				row->set_cell(6, slot_in_depots);
				const uint32 required_count = element.is_optional() ? 0 : consists;
				row->set_cell(7, slot_owned < required_count ? required_count - slot_owned : 0,
					slot_owned < required_count ? COL_DANGER : SYSCOL_TEXT);
				line_detail.take_component(row);
			}
			line_detail.new_component<gui_divider_t>();
		}
	}

	layout_detail();
	fit_detail_width();
}

static const char *disposal_outcome_name(uint8 outcome)
{
	return outcome == player_t::disposal_record_t::outcome_sold ? translator::translate("Sold")
		: (outcome == player_t::disposal_record_t::outcome_refunded
			? translator::translate("Refunded") : translator::translate("Scrapped"));
}

void fleet_management_frame_t::fill_disposals()
{
	for_sale_list.clear_elements();
	recent_disposals_list.clear_elements();
	uint32 listing_count = 0;

	vector_tpl<const second_hand_listing_t*> listings;
	if (welt->get_second_hand_market() != NULL)
	{
		for (const second_hand_listing_t *listing : welt->get_second_hand_market()->get_listings())
		{
			if (listing->seller_nr == player->get_player_nr()  &&  listing->vehicle != NULL)
			{
				listings.append(listing);
			}
		}
	}
	for (uint32 i = 1; i < listings.get_count(); i++)
	{
		const second_hand_listing_t *current = listings[i];
		uint32 j = i;
		while (j > 0)
		{
			const second_hand_listing_t *previous = listings[j - 1];
			sint32 compare = 0;
			switch (for_sale_sort_column)
			{
				case 1: compare = strcmp(translator::translate(previous->vehicle->get_desc()->get_name()),
					translator::translate(current->vehicle->get_desc()->get_name())); break;
				case 2: compare = previous->price < current->price ? -1 : (previous->price > current->price ? 1 : 0); break;
				case 3: compare = strcmp(previous->origin_depot.get_str(), current->origin_depot.get_str()); break;
				default: compare = previous->start_month < current->start_month ? -1
					: (previous->start_month > current->start_month ? 1 : 0); break;
			}
			if (for_sale_sort_reverse)
			{
				compare = -compare;
			}
			if (compare <= 0)
			{
				break;
			}
			listings[j] = listings[j - 1];
			j--;
		}
		listings[j] = current;
	}
	for (const second_hand_listing_t *listing : listings)
	{
		fleet_row_t *row = new fleet_row_t(4);
		row->set_column_widths(for_sale_column_widths, 4);
		char price[64], month[32], depot[128];
		money_to_string(price, (double)listing->price / 100.0);
		snprintf(month, lengthof(month), "%i", listing->start_month);
		snprintf(depot, lengthof(depot), "%s", listing->origin_depot.get_str());
		row->set_cell(0, month);
		row->set_cell(1, translator::translate(listing->vehicle->get_desc()->get_name()));
		row->set_cell(2, price);
		row->set_cell(3, depot);
		for_sale_list.take_component(row);
		listing_count++;
	}
	if (for_sale_list.get_count() == 0)
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("No vehicles are offered for sale."));
		for_sale_list.take_component(row);
	}
	for (uint8 i = 0; i < 4; i++)
	{
		for_sale_sort_headers[i].pressed = i == for_sale_sort_column;
		for_sale_sort_headers[i].set_reverse(!for_sale_sort_reverse);
	}
	for_sale_list.sort(0);

	vector_tpl<const player_t::disposal_record_t*> records;
	for (const player_t::disposal_record_t &record : player->get_disposal_records())
	{
		records.append(&record);
	}
	for (uint32 i = 1; i < records.get_count(); i++)
	{
		const player_t::disposal_record_t *current = records[i];
		uint32 j = i;
		while (j > 0)
		{
			const player_t::disposal_record_t *previous = records[j - 1];
			sint32 compare = 0;
			switch (recent_disposal_sort_column)
			{
				case 1: compare = strcmp(previous->desc_name, current->desc_name); break;
				case 2: compare = (sint32)previous->count - (sint32)current->count; break;
				case 3: compare = strcmp(disposal_outcome_name(previous->outcome), disposal_outcome_name(current->outcome)); break;
				case 4: compare = previous->amount < current->amount ? -1 : (previous->amount > current->amount ? 1 : 0); break;
				case 5: compare = strcmp(previous->depot_pos.get_str(), current->depot_pos.get_str()); break;
				case 6:
				{
					const char *a = previous->buyer_nr == 0 ? "" : welt->get_player(previous->buyer_nr)->get_name();
					const char *b = current->buyer_nr == 0 ? "" : welt->get_player(current->buyer_nr)->get_name();
					compare = strcmp(a, b);
					break;
				}
				default: compare = previous->month < current->month ? -1
					: (previous->month > current->month ? 1 : 0); break;
			}
			if (recent_disposal_sort_reverse)
			{
				compare = -compare;
			}
			if (compare <= 0)
			{
				break;
			}
			records[j] = records[j - 1];
			j--;
		}
		records[j] = current;
	}
	for (const player_t::disposal_record_t *record : records)
	{
		fleet_row_t *row = new fleet_row_t(7);
		row->set_column_widths(recent_disposal_column_widths, 7);
		char amount[64], depot[128], month[32];
		money_to_string(amount, (double)record->amount / 100.0);
		snprintf(depot, lengthof(depot), "%s", record->depot_pos.get_str());
		snprintf(month, lengthof(month), "%i", record->month);
		row->set_cell(0, month);
		row->set_cell(1, record->desc_name);
		row->set_cell(2, record->count);
		row->set_cell(3, disposal_outcome_name(record->outcome));
		row->set_cell(4, amount);
		row->set_cell(5, depot);
		row->set_cell(6, record->buyer_nr == 0 ? "" : welt->get_player(record->buyer_nr)->get_name());
		recent_disposals_list.take_component(row);
	}
	if (recent_disposals_list.get_count() == 0)
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("No vehicles have been disposed of recently."));
		recent_disposals_list.take_component(row);
	}
	for (uint8 i = 0; i < 7; i++)
	{
		recent_disposal_sort_headers[i].pressed = i == recent_disposal_sort_column;
		recent_disposal_sort_headers[i].set_reverse(!recent_disposal_sort_reverse);
	}
	recent_disposals_list.sort(0);

	lb_disposals_summary.buf().printf(translator::translate("For sale: %u; recent disposals: %u"),
		listing_count, player->get_disposal_records().get_count());
	lb_disposals_summary.update();
}

void fleet_management_frame_t::fill_type_policies()
{
	static const char *const modes[] = { "Off", "Advise", "Draft", "Automatic" };
	const bool has_type = selected_type != NULL  &&  player != NULL;
	if (has_type)
	{
		lb_type_policies.buf().printf(translator::translate("Policies for %s"),
			translator::translate(selected_type->get_name()));
	}
	else
	{
		lb_type_policies.buf().append(translator::translate("Policies for the selected type"));
	}
	lb_type_policies.update();

	for (uint8 i = 0; i < player_t::fleet_policy_count; i++)
	{
		const player_t::fleet_policy_t *policy = has_type
			? player->find_fleet_policy(i, selected_type->get_name()) : NULL;
		if (policy == NULL  &&  player != NULL)
		{
			// A type that has not been edited yet uses the global default.
			policy = player->find_fleet_policy(i, "");
		}
		if (i < toggled_policy_count)
		{
			const bool active = policy != NULL  &&  policy->mode != player_t::fleet_policy_t::mode_off
				&&  (i == 0 ? policy->least_busy_depot != 0 : policy->prefer_new_stock != 0);
			policy_toggle[i].pressed = active;
			policy_toggle[i].enable(has_type);
			policy_mode_labels[i].init((i == 1 || active) ? SYSCOL_TEXT : SYSCOL_TEXT_INACTIVE);
			policy_mode_labels[i].buf().append(translator::translate(i == 0
				? (active ? "Automatic" : "Off")
				: (active ? "New first" : "Stock first")));
			policy_mode_labels[i].set_tooltip(translator::translate(i == 0
				? (active
					? "Automatic: this policy acts without asking. Clear the Automatic tick to turn it off."
					: "Off: this policy does nothing. Tick Automatic to enable it.")
				: (active
					? "New first: replacements buy new vehicles before using matching depot stock."
					: "Stock first: replacements use matching depot stock before buying new vehicles.")));
		}
		else
		{
			const uint8 mode = policy != NULL  &&  policy->mode <= player_t::fleet_policy_t::mode_automatic
				? policy->mode : (uint8)player_t::fleet_policy_t::mode_off;
			policy_mode_labels[i].init(mode == 0 ? SYSCOL_TEXT_INACTIVE : SYSCOL_TEXT);
			policy_mode_labels[i].buf().printf("%s", translator::translate(modes[mode]));
			static const char *const mode_tooltips[4] = {
				"Off: this policy does nothing.",
				"Advise: this policy reports what it would do and changes nothing.",
				"Draft: this policy prepares a plan for review and changes nothing until the plan is confirmed.",
				"Automatic: this policy acts without asking."
			};
			policy_mode_labels[i].set_tooltip(translator::translate(mode_tooltips[mode <= 3 ? mode : 0]));
			policy_config[i].enable(has_type);
		}
		policy_mode_labels[i].update();

		const bool all_lines = policy == NULL  ||  policy->all_lines != 0;
		policy_scope[i].set_text(all_lines ? "All lines" : "Selected lines");
		policy_scope[i].enable(has_type);
	}
}

void open_fleet_policy_scope(player_t *player, uint8 policy_nr, const vehicle_desc_t *policy_type)
{
	if (player == NULL  ||  policy_type == NULL)
	{
		return;
	}
	fleet_policy_scope_host_t *const host =
		new fleet_policy_scope_host_t(player, policy_nr, policy_type);
	cbuffer_t title;
	title.printf(translator::translate("Choose lines for %s"), translator::translate(policy_type->get_name()));
	create_win(new fleet_picker_frame_t(
		new fleet_line_picker_model_t(host, fleet_purpose_policy_lines, title.get_str(),
			true, true, host, true, "Save", 460, true),
		true), w_info, magic_none);
}

void fleet_management_frame_t::open_policy_scope(uint8 policy_nr)
{
	if (selected_type == NULL)
	{
		return;
	}
	open_fleet_policy_scope(player, policy_nr, selected_type);
}

void fleet_management_frame_t::fill_all()
{
	fill_fleet();
	fill_maintenance();
	fill_lines();
	fill_disposals();
	fill_type_policies();
}

void fleet_management_frame_t::select_type(const vehicle_desc_t *desc)
{
	selected_type = desc;
	fill_fleet();
	if (desc == NULL)
	{
		fill_type_detail();
		fill_type_policies();
	}
	reset_min_windowsize();
	set_windowsize(scr_size(max(get_windowsize().w, get_min_windowsize().w),
		min(display_get_height() - 100, max(get_windowsize().h, get_min_windowsize().h))));
}

void fleet_management_frame_t::open_plan(const vehicle_desc_t *source)
{
	create_win(new fleet_plan_frame_t(player, source, 0), w_info, magic_none);
}

void fleet_management_frame_t::open_policy_editor(uint8 policy_nr)
{
	create_win(new fleet_policy_frame_t(player, policy_nr, selected_type), w_info, magic_none);
}

void fleet_management_frame_t::prioritise(bool up)
{
	const int selection = maintenance_list.get_selection();
	if (selection < 0  ||  selection >= (int)job_refs.get_count())
	{
		return;
	}
	const job_ref_t &ref = job_refs[selection];
	if (ref.depot == NULL  ||  !ref.cnv.is_bound())
	{
		return;
	}
	ref.depot->call_depot_tool(up ? 'p' : 'P', ref.cnv, NULL);
	fill_maintenance();
}

void fleet_management_frame_t::send_action(uint8 action)
{
	fleet_action_settings_t settings;
	settings.source = selected_type;
	if (action == 1)
	{
		open_plan(selected_type);
		return;
	}
	// List all for sale and Mothball stored act only on loose depot vehicles,
	// which belong to no line, and offer no other option. They run at once
	// instead of opening a confirmation dialogue; their button tooltips
	// report how many vehicles they would change.
	if (action == 4  ||  action == 7)
	{
		send_fleet_action(player, action, settings);
		return;
	}
	// The action window is separate from the Fleet Management window. The
	// Fleet Management window stays open if the player already has it open.
	if (action == 0)
	{
		settings.timing = replace_data_t::immediate;
		create_win(scr_coord(0, 0), new fleet_replace_frame_t(player, 0, settings), w_info, magic_none, true);
	}
	else
	{
		create_win(new fleet_action_frame_t(player, action, settings), w_info, magic_none);
	}
}

bool fleet_management_frame_t::action_triggered(gui_action_creator_t *component, value_t)
{
	for (uint8 i = 0; i < LABEL_COLUMNS; i++)
	{
		if (component == &fleet_sort_headers[i])
		{
			if (fleet_sort_column == i)
			{
				fleet_sort_reverse = !fleet_sort_reverse;
			}
			else
			{
				fleet_sort_column = i;
				fleet_sort_reverse = false;
			}
			fill_fleet();
			return true;
		}
	}
	for (uint8 i = 0; i < 6; i++)
	{
		if (component == &item_sort_headers[i])
		{
			if (item_sort_column == i)
			{
				item_sort_reverse = !item_sort_reverse;
			}
			else
			{
				item_sort_column = i;
				item_sort_reverse = false;
			}
			fill_type_detail();
			return true;
		}
	}
	for (uint8 i = 0; i < 6; i++)
	{
		if (component == &maintenance_sort_headers[i])
		{
			if (maintenance_sort_column == i)
			{
				maintenance_sort_reverse = !maintenance_sort_reverse;
			}
			else
			{
				maintenance_sort_column = i;
				maintenance_sort_reverse = false;
			}
			fill_maintenance();
			return true;
		}
	}
	for (uint8 i = 0; i < 5; i++)
	{
		if (component == &line_sort_headers[i])
		{
			if (line_sort_column == i)
			{
				line_sort_reverse = !line_sort_reverse;
			}
			else
			{
				line_sort_column = i;
				line_sort_reverse = false;
			}
			fill_lines();
			return true;
		}
	}
	for (uint8 i = 0; i < 4; i++)
	{
		if (component == &for_sale_sort_headers[i])
		{
			if (for_sale_sort_column == i)
			{
				for_sale_sort_reverse = !for_sale_sort_reverse;
			}
			else
			{
				for_sale_sort_column = i;
				for_sale_sort_reverse = false;
			}
			fill_disposals();
			return true;
		}
	}
	for (uint8 i = 0; i < 7; i++)
	{
		if (component == &recent_disposal_sort_headers[i])
		{
			if (recent_disposal_sort_column == i)
			{
				recent_disposal_sort_reverse = !recent_disposal_sort_reverse;
			}
			else
			{
				recent_disposal_sort_column = i;
				recent_disposal_sort_reverse = false;
			}
			fill_disposals();
			return true;
		}
	}
	if (component == &bt_filter  ||  component == &status_filter  ||  component == &waytype_tabs)
	{
		fill_fleet();
		return true;
	}
	if (component == &type_list)
	{
		const fleet_row_t *row = dynamic_cast<const fleet_row_t *>(type_list.get_selected_item());
		if (row != NULL)
		{
			select_type(row->desc);
		}
		return true;
	}
	if (component == &bt_prioritise)
	{
		prioritise(true);
		return true;
	}
	if (component == &bt_deprioritise)
	{
		prioritise(false);
		return true;
	}
	if (component == &lines_list)
	{
		const int selection = lines_list.get_selection();
		if (selection >= 0  &&  selection < (int)line_refs.get_count())
		{
			selected_line = line_refs[selection];
			fill_line_detail();
		}
		return true;
	}
	for (uint8 i = 0; i < toggled_policy_count; i++)
	{
		if (component == &policy_toggle[i])
		{
			if (selected_type == NULL)
			{
				return true;
			}
			const player_t::fleet_policy_t *saved = player->find_fleet_policy(i, selected_type->get_name());
			if (saved == NULL)
			{
				saved = player->find_fleet_policy(i, "");
			}
			player_t::fleet_policy_t policy = saved != NULL ? *saved : player_t::fleet_policy_t();
			policy.policy_nr = i;
			policy.type_name[0] = 0;
			if (selected_type != NULL)
			{
				strncpy(policy.type_name, selected_type->get_name(), lengthof(policy.type_name) - 1);
				policy.type_name[lengthof(policy.type_name) - 1] = 0;
			}
			const bool active = policy_toggle[i].pressed;
			policy.mode = active ? player_t::fleet_policy_t::mode_automatic : player_t::fleet_policy_t::mode_off;
			if (i == 0)
			{
				policy.least_busy_depot = active ? 1 : 0;
			}
			else
			{
				policy.prefer_new_stock = active ? 1 : 0;
			}
			policy.automatic_confirmed = active ? 1 : 0;
			send_policy_action(player, i, policy, NULL);
			return true;
		}
	}
	for (uint8 i = 0; i < player_t::fleet_policy_count; i++)
	{
		if (component == &policy_config[i])
		{
			open_policy_editor(i);
			return true;
		}
		if (component == &policy_scope[i])
		{
			open_policy_scope(i);
			return true;
		}
	}
	if (component == &bt_policy_log)
	{
		create_win(new fleet_policy_log_frame_t(player), w_info, magic_none);
		return true;
	}
	for (uint8 i = 0; i < max_actions; i++)
	{
		if (component == &action_buttons[i])
		{
			send_action(i);
			return true;
		}
	}
	return false;
}

void fleet_management_frame_t::draw(scr_coord pos, scr_size size)
{
	if (last_refresh < 0  ||  welt->get_ticks() / 1000 > last_refresh)
	{
		last_refresh = welt->get_ticks() / 1000;
		fill_all();
	}
	gui_frame_t::draw(pos, size);
}

void fleet_management_frame_t::resize(scr_coord delta)
{
	gui_frame_t::resize(delta);
}

void fleet_management_frame_t::rdwr(loadsave_t *file)
{
	scr_size size = get_windowsize();
	uint8 tab = tabs.get_active_tab_index();
	uint8 waytype_tab = waytype_tabs.get_active_tab_index();
	uint8 status = status_filter.get_selection() < 0 ? (uint8)fleet_status_count : (uint8)status_filter.get_selection();
	char filter[256];
	strncpy(filter, name_filter.get_text(), lengthof(filter) - 1);
	filter[lengthof(filter) - 1] = 0;

	size.rdwr(file);
	file->rdwr_byte(tab);
	file->rdwr_byte(waytype_tab);
	file->rdwr_byte(status);
	file->rdwr_str(filter, (sint32)lengthof(filter));
	type_list.rdwr(file);

	if (file->is_loading())
	{
		tabs.set_active_tab_index(tab < tabs.get_count() ? tab : 0);
		waytype_tabs.set_active_tab_index(waytype_tab);
		status_filter.set_selection(status);
		strncpy(name_filter_buffer, filter, lengthof(name_filter_buffer) - 1);
		name_filter_buffer[lengthof(name_filter_buffer) - 1] = 0;
		set_windowsize(size);
		fill_all();
		resize(scr_coord(0, 0));
	}
}

static uint32 next_plan_frame_instance = 0;

/**
 * One side of the Consist plan's list area. The side keeps the width that its
 * columns need and accepts any height, so the two lists take the height that a
 * resized window has above the fixed controls.
 */
class fleet_plan_side_t : public gui_aligned_container_t
{
	scr_coord_val minimum_height;
public:
	explicit fleet_plan_side_t(scr_coord_val minimum_height) : minimum_height(minimum_height) {}
	scr_size get_min_size() const OVERRIDE
	{
		const scr_size base = gui_aligned_container_t::get_min_size();
		return scr_size(base.w, max(base.h, minimum_height));
	}
	scr_size get_max_size() const OVERRIDE { return scr_size(get_min_size().w, scr_size::inf.h); }
};


// Column widths of the step list and the Consist row list. The header and
// every row use the same arrays, so the two cannot drift apart.
static const scr_coord_val plan_step_widths[4] = { 36, 120, 166, 166 };
static const scr_coord_val plan_row_widths[5] = { 40, 190, 68, 92, 150 };

fleet_plan_frame_t::fleet_plan_frame_t(player_t *player, const vehicle_desc_t *source, uint16 line_id) :
	gui_frame_t(translator::translate("Consist plan"), player), player(player),
	instance_id(next_plan_frame_instance++),
	sel_line(fleet_picker_line, player->get_player_nr(), "All lines"),
	sel_source(fleet_picker_vehicle_type, player->get_player_nr(), "Any type"),
	sel_target(fleet_picker_vehicle_type, player->get_player_nr(), "Nothing"),
	sel_depot(fleet_picker_depot, player->get_player_nr(), "No depot chosen"),
	sel_recipient(fleet_picker_line, player->get_player_nr(), "No recipient line"),
	spec_scroll(&spec)
{
	register_fleet_picker_host(this);
	set_table_layout(1, 0);
	// The fixed controls and the two lists fit the opening height when the
	// root rows do not add theme spacing between every section.
	set_spacing(scr_size(0, 0));
	set_spacing(scr_size(D_H_SPACE, D_V_SPACE));

	// The flow summary names each step, and the warning states whether every
	// cascade flow shares a depot.
	gui_aligned_container_t *flow = add_table(1, 0);
	flow->set_spacing(scr_size(0, 1));
	flow->set_shrink_to_min(true);
	flow->add_component(&lb_flow);
	flow->add_component(&lb_flow_warning);
	end_table();

	// The two lists share the space that the window has above the fixed
	// controls. Each side keeps its column width and accepts any height.
	fleet_plan_lists_t *lists = new_component<fleet_plan_lists_t>();
	lists->set_table_layout(2, 0);
	lists->set_margin(scr_size(0, 0), scr_size(0, 0));
	lists->set_spacing(scr_size(D_H_SPACE, D_V_SPACE));

	gui_aligned_container_t *step_side = lists->new_component<fleet_plan_side_t>((scr_coord_val)190);
	step_side->set_table_layout(1, 0);
	step_side->set_spacing(scr_size(0, 2));
	step_header.set_table_layout(4, 1);
	step_header.set_spacing(scr_size(0, 0));
	step_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	step_header.set_shrink_to_min(true);
	static const char *const step_titles[4] = { "Step", "Source line", "Source type", "Replacement" };
	for (uint8 i = 0; i < 4; i++)
	{
		gui_table_header_t *header = step_header.new_component<gui_table_header_t>(
			step_titles[i], SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
		header->set_flexible(false, false);
		set_fleet_header_width(*header, plan_step_widths[i]);
	}
	step_side->add_component(&step_header);
	// add_component() resets a child container's margin, so set the header's
	// inset after it is added. The left inset matches the list's row inset; the
	// right inset reserves the list's second horizontal inset and its vertical
	// scrollbar, so the list needs no horizontal scrollbar.
	step_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(2 * D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	step_list.set_skin_type(gui_scrolled_list_t::listskin);
	step_list.set_checkered(true);
	step_list.set_maximize(true);
	step_list.set_min_height(120);
	step_list.add_listener(this);
	step_side->add_component(&step_list);
	gui_aligned_container_t *step_buttons = step_side->add_table(4, 1);
	bt_add_step.init(button_t::roundbox, "Add step");
	bt_add_step.add_listener(this);
	step_buttons->add_component(&bt_add_step);
	bt_remove_step.init(button_t::roundbox, "Remove step");
	bt_remove_step.add_listener(this);
	step_buttons->add_component(&bt_remove_step);
	bt_move_up.init(button_t::roundbox, "Move up");
	bt_move_up.add_listener(this);
	step_buttons->add_component(&bt_move_up);
	bt_move_down.init(button_t::roundbox, "Move down");
	bt_move_down.add_listener(this);
	step_buttons->add_component(&bt_move_down);
	step_side->end_table();

	gui_aligned_container_t *row_side = lists->new_component<fleet_plan_side_t>((scr_coord_val)190);
	row_side->set_table_layout(1, 0);
	row_side->set_spacing(scr_size(0, 2));
	row_header.set_table_layout(5, 1);
	row_header.set_spacing(scr_size(0, 0));
	row_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	row_header.set_shrink_to_min(true);
	static const char *const row_titles[5] = { "Row", "Consist", "Vehicles", "Action", "Old vehicles go to" };
	for (uint8 i = 0; i < 5; i++)
	{
		gui_table_header_t *header = row_header.new_component<gui_table_header_t>(
			row_titles[i], SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
		header->set_flexible(false, false);
		set_fleet_header_width(*header, plan_row_widths[i]);
	}
	row_side->add_component(&row_header);
	row_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(2 * D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	row_list.set_skin_type(gui_scrolled_list_t::listskin);
	row_list.set_checkered(true);
	row_list.set_maximize(true);
	row_list.set_min_height(120);
	row_list.add_listener(this);
	row_side->add_component(&row_list);
	row_side->add_component(&lb_hint);

	// One step editor block: a label over each control. Each object that can
	// have many candidates is a selector with its own picker button; the fixed
	// choices are mutually exclusive buttons rather than dropdowns.
	add_component(&lb_step_title);
	gui_aligned_container_t *editor = add_table(2, 0);
	editor->set_spacing(scr_size(D_H_SPACE, D_V_SPACE));
	editor->set_shrink_to_min(true);

	editor->new_component<gui_label_t>("Source line");
	sel_line.add_listener(this);
	sel_line.set_tooltip("Choose the line whose Consists this step changes. All lines covers every line.");
	editor->add_component(&sel_line);

	editor->new_component<gui_label_t>("Source type");
	sel_source.add_listener(this);
	sel_source.set_tooltip("Choose the type that this step removes. Any type replaces each Consist's whole composition.");
	editor->add_component(&sel_source);

	editor->new_component<gui_label_t>("Replacement type");
	sel_target.add_listener(this);
	sel_target.set_tooltip("Choose the type that this step puts in place. Nothing means that the source type is removed.");
	editor->add_component(&sel_target);

	editor->new_component<gui_label_t>("Receiving depot");
	sel_depot.add_listener(this);
	sel_depot.set_tooltip("The depot that the next step searches for the vehicles that this step retains. It must be one of the next step's depots.");
	editor->add_component(&sel_depot);

	editor->new_component<gui_label_t>("Recipient line");
	sel_recipient.add_listener(this);
	sel_recipient.set_tooltip("The line that receives the vehicles of a Release to pool row. A Cascade row takes the next step's line.");
	editor->add_component(&sel_recipient);

	editor->new_component<gui_label_t>("Timing");
	gui_aligned_container_t *timing_row = editor->add_table(3, 1);
	timing_row->set_spacing(scr_size(D_H_SPACE, 0));
	init_option_button(bt_timing_manual, "Manually");
	bt_timing_manual.set_tooltip("Replace when each selected Consist is next manually sent to a depot.");
	bt_timing_manual.add_listener(this);
	timing_row->add_component(&bt_timing_manual);
	init_option_button(bt_timing_maintenance, "On maintenance");
	bt_timing_maintenance.set_tooltip("Replace when each selected Consist next visits a depot for maintenance.");
	bt_timing_maintenance.add_listener(this);
	timing_row->add_component(&bt_timing_maintenance);
	init_option_button(bt_timing_overhaul, "On overhaul");
	bt_timing_overhaul.set_tooltip("Replace when each selected Consist next visits a depot for an overhaul.");
	bt_timing_overhaul.add_listener(this);
	timing_row->add_component(&bt_timing_overhaul);
	editor->end_table();

	editor->new_component<gui_label_t>("Removed vehicles");
	gui_aligned_container_t *disposal_row = editor->add_table(3, 1);
	disposal_row->set_spacing(scr_size(D_H_SPACE, 0));
	init_option_button(bt_disposal_scrap, "Scrap");
	bt_disposal_scrap.set_tooltip("Scrap the removed vehicles and book their scrap value.");
	bt_disposal_scrap.add_listener(this);
	disposal_row->add_component(&bt_disposal_scrap);
	init_option_button(bt_disposal_retain, "Retain in depot");
	bt_disposal_retain.set_tooltip("Keep the removed vehicles in the depot for the next step.");
	bt_disposal_retain.add_listener(this);
	disposal_row->add_component(&bt_disposal_retain);
	init_option_button(bt_disposal_sale, "Put up for sale");
	bt_disposal_sale.set_tooltip("List the removed vehicles on the second-hand market at their sale value.");
	bt_disposal_sale.add_listener(this);
	disposal_row->add_component(&bt_disposal_sale);
	editor->end_table();

	editor->new_component<gui_label_t>("Replacement vehicle source");
	gui_aligned_container_t *purchase_row = editor->add_table(3, 1);
	purchase_row->set_spacing(scr_size(D_H_SPACE, 0));
	init_option_button(bt_buy_stock, "Use depot stock first", true);
	bt_buy_stock.set_tooltip("Use matching loose vehicles in your depots before buying new ones.");
	bt_buy_stock.add_listener(this);
	purchase_row->add_component(&bt_buy_stock);
	init_option_button(bt_buy_new, "Buy new first");
	bt_buy_new.set_tooltip("Buy the replacement vehicles new instead of taking matching vehicles from a depot.");
	bt_buy_new.add_listener(this);
	purchase_row->add_component(&bt_buy_new);
	init_option_button(bt_buy_second_hand, "Buy second-hand first");
	bt_buy_second_hand.set_tooltip("Replace rows buy a matching second-hand vehicle from another company before buying a new one.");
	bt_buy_second_hand.add_listener(this);
	purchase_row->add_component(&bt_buy_second_hand);
	editor->end_table();

	editor->new_component<gui_label_t>("Row action");
	gui_aligned_container_t *action_row = editor->add_table(3, 2);
	action_row->set_spacing(scr_size(D_H_SPACE, 0));
	button_t *const action_buttons[5] = {
		&bt_row_replace, &bt_row_cascade, &bt_row_release, &bt_row_retire, &bt_row_keep
	};
	for (uint8 i = 0; i < 5; i++)
	{
		init_option_button(*action_buttons[i], fleet_plan_action_names[i]);
		action_buttons[i]->set_tooltip("The action of the selected Consist row.");
		action_buttons[i]->add_listener(this);
		action_row->add_component(action_buttons[i]);
	}
	editor->end_table();
	end_table();

	// The selected source or replacement vehicle, shown by the depot's own
	// specification component. The pane has a fixed height so a tall
	// specification scrolls inside it and cannot push the buttons off screen.
	add_component(&lb_spec_title);
	spec.set_compact_width(true);
	spec_scroll.set_fixed_height(260);
	add_component(&spec_scroll);

	gui_aligned_container_t *all_buttons = add_table(5, 1);
	bt_all_replace.init(button_t::roundbox, "All Replace");
	bt_all_replace.add_listener(this);
	all_buttons->add_component(&bt_all_replace);
	bt_all_cascade.init(button_t::roundbox, "All Cascade");
	bt_all_cascade.add_listener(this);
	all_buttons->add_component(&bt_all_cascade);
	bt_all_release.init(button_t::roundbox, "All Release to pool");
	bt_all_release.add_listener(this);
	all_buttons->add_component(&bt_all_release);
	bt_all_retire.init(button_t::roundbox, "All Retire to depot");
	bt_all_retire.add_listener(this);
	all_buttons->add_component(&bt_all_retire);
	bt_all_keep.init(button_t::roundbox, "All Keep");
	bt_all_keep.add_listener(this);
	all_buttons->add_component(&bt_all_keep);
	end_table();

	// The cost line and the confirm buttons share one row, so the fixed
	// controls stay inside the window at its opening height.
	gui_aligned_container_t *bottom = add_table(3, 1);
	bottom->set_spacing(scr_size(D_H_SPACE, 0));
	bottom->add_component(&lb_cost);
	bt_confirm.init(button_t::roundbox, "Confirm plan", scr_coord(0, 0), scr_size(D_BUTTON_WIDTH * 2, D_BUTTON_HEIGHT));
	bt_confirm.add_listener(this);
	bottom->add_component(&bt_confirm);
	bt_cancel.init(button_t::roundbox, "Cancel", scr_coord(0, 0), scr_size(D_BUTTON_WIDTH * 2, D_BUTTON_HEIGHT));
	bt_cancel.add_listener(this);
	bottom->add_component(&bt_cancel);
	end_table();

	player->simlinemgmt.get_lines(simline_t::line, &lines, 0, true);

	// The first step is the Consist or line that the player started from.
	plan_step_t step;
	step.source = source;
	step.timing = replace_data_t::on_maintenance;
	if (line_id != 0)
	{
		for (uint32 i = 0; i < lines.get_count(); i++)
		{
			if (lines[i].get_id() == line_id)
			{
				step.line = lines[i];
				break;
			}
		}
	}
	fill_step_rows(step);
	steps.append(step);
	selected_step = 0;
	selected_row = -1;
	rebuild_lists();

	set_resizemode(diagonal_resize);
	reset_min_windowsize();
	const scr_size min_size = get_min_windowsize();
	set_windowsize(scr_size(
		min(display_get_width() - 40, max(min_size.w, (scr_coord_val)1500)),
		min(display_get_height() - 40, max(min_size.h, (scr_coord_val)960))));
}

fleet_plan_frame_t::~fleet_plan_frame_t()
{
	unregister_fleet_picker_host(this);
}

fleet_plan_frame_t::fleet_plan_frame_t(player_t *player, const fleet_plan_draft_t &draft) :
	fleet_plan_frame_t(player, draft.source, 0)
{
	steps.clear();
	plan_step_t step;
	step.source = draft.source;
	step.target = draft.target;
	step.timing = replace_data_t::on_maintenance;
	for (const convoihandle_t cnv : draft.convoys)
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player)
		{
			continue;
		}
		plan_row_t row;
		row.cnv = cnv;
		row.action = draft.row_action;
		step.rows.append(row);
	}
	steps.append(step);
	selected_step = 0;
	selected_row = -1;
	rebuild_lists();
	lb_cost.buf().append("\n");
	lb_cost.buf().append(draft.reason);
	lb_cost.update();
}

void fleet_plan_frame_t::collect_depots(const plan_step_t &step, vector_tpl<depot_t*> &out) const
{
	out.clear();
	if (step.line.is_bound()  &&  step.line->get_schedule() != NULL)
	{
		for (const schedule_entry_t &entry : step.line->get_schedule()->entries)
		{
			const grund_t *gr = world()->lookup(entry.pos);
			depot_t *dep = gr != NULL ? gr->get_depot() : NULL;
			if (dep != NULL  &&  !out.is_contained(dep))
			{
				out.append(dep);
			}
		}
	}
	for (const plan_row_t &row : step.rows)
	{
		if (!row.cnv.is_bound()  ||  row.cnv->get_home_depot() == koord3d::invalid)
		{
			continue;
		}
		const grund_t *gr = world()->lookup(row.cnv->get_home_depot());
		depot_t *dep = gr != NULL ? gr->get_depot() : NULL;
		if (dep != NULL  &&  !out.is_contained(dep))
		{
			out.append(dep);
		}
	}
}

const char *fleet_plan_frame_t::line_name(uint16 id) const
{
	if (id == 0)
	{
		return translator::translate("no recipient line");
	}
	for (const linehandle_t &line : lines)
	{
		if (line.get_id() == id)
		{
			return line->get_name();
		}
	}
	return translator::translate("unknown line");
}

void fleet_plan_frame_t::fill_step_rows(plan_step_t &step)
{
	const vector_tpl<plan_row_t> previous(step.rows);
	step.rows.clear();
	// A step with neither a line nor a source type has no scope yet. Listing
	// every Consist of the company at that point would suggest a plan the
	// player has not made.
	if (!step.line.is_bound()  &&  step.source == NULL)
	{
		return;
	}
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player)
		{
			continue;
		}
		if (step.line.is_bound()  &&  cnv->get_line() != step.line)
		{
			continue;
		}
		bool contains_source = step.source == NULL;
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			if (cnv->get_vehicle(i)->get_desc() == step.source)
			{
				contains_source = true;
				break;
			}
		}
		if (!contains_source)
		{
			continue;
		}
		plan_row_t row;
		row.cnv = cnv;
		// Keep the action that the player set before the scope changed.
		for (const plan_row_t &old_row : previous)
		{
			if (old_row.cnv == cnv)
			{
				row.action = old_row.action;
				break;
			}
		}
		step.rows.append(row);
	}
}

void fleet_plan_frame_t::normalize_actions()
{
	for (uint8 s = 0; s < steps.get_count(); s++)
	{
		const bool cascade_allowed = s + 1 < steps.get_count();
		for (plan_row_t &row : steps[s].rows)
		{
			if (row.action > 4  ||  (!cascade_allowed  &&  row.action == 1))
			{
				row.action = 0;
			}
		}
	}
}

void fleet_plan_frame_t::set_step_line(linehandle_t line)
{
	if (selected_step < 0  ||  selected_step >= (sint8)steps.get_count())
	{
		return;
	}
	steps[selected_step].line = line;
	fill_step_rows(steps[selected_step]);
	// A changed source line changes the Consists that the step covers and the
	// depots that the next step can use.
	rebuild_lists();
}

void fleet_plan_frame_t::set_step_source(const vehicle_desc_t *source)
{
	if (selected_step < 0  ||  selected_step >= (sint8)steps.get_count())
	{
		return;
	}
	plan_step_t &step = steps[selected_step];
	step.source = source;
	if (step.target != NULL  &&  source != NULL  &&  step.target->get_waytype() != source->get_waytype())
	{
		// A replacement of another waytype cannot couple to the Consist.
		step.target = NULL;
	}
	fill_step_rows(step);
	rebuild_lists();
}

void fleet_plan_frame_t::set_step_target(const vehicle_desc_t *target)
{
	if (selected_step < 0  ||  selected_step >= (sint8)steps.get_count())
	{
		return;
	}
	steps[selected_step].target = target;
	rebuild_lists();
}

void fleet_plan_frame_t::set_step_depot(koord3d depot)
{
	if (selected_step < 0  ||  selected_step >= (sint8)steps.get_count())
	{
		return;
	}
	steps[selected_step].receiving_depot = depot;
	rebuild_lists();
}

void fleet_plan_frame_t::set_step_recipient(uint16 line_id)
{
	if (selected_step < 0  ||  selected_step >= (sint8)steps.get_count())
	{
		return;
	}
	steps[selected_step].recipient_line = line_id;
	rebuild_lists();
}

linehandle_t fleet_plan_frame_t::get_step_line() const
{
	return selected_step >= 0  &&  selected_step < (sint8)steps.get_count()
		? steps[selected_step].line : linehandle_t();
}

const vehicle_desc_t *fleet_plan_frame_t::get_step_source() const
{
	return selected_step >= 0  &&  selected_step < (sint8)steps.get_count()
		? steps[selected_step].source : NULL;
}

const vehicle_desc_t *fleet_plan_frame_t::get_step_target() const
{
	return selected_step >= 0  &&  selected_step < (sint8)steps.get_count()
		? steps[selected_step].target : NULL;
}

koord3d fleet_plan_frame_t::get_step_depot() const
{
	return selected_step >= 0  &&  selected_step < (sint8)steps.get_count()
		? steps[selected_step].receiving_depot : koord3d::invalid;
}

uint16 fleet_plan_frame_t::get_step_recipient() const
{
	return selected_step >= 0  &&  selected_step < (sint8)steps.get_count()
		? steps[selected_step].recipient_line : 0;
}

void fleet_plan_frame_t::picker_lines_chosen(const vector_tpl<linehandle_t> &lines, bool all_lines, sint32 purpose)
{
	if (purpose == fleet_purpose_plan_line)
	{
		set_step_line(all_lines  ||  lines.empty() ? linehandle_t() : lines[0]);
	}
	else if (purpose == fleet_purpose_plan_recipient)
	{
		set_step_recipient(lines.empty() ? 0 : lines[0].get_id());
	}
}

void fleet_plan_frame_t::picker_vehicle_type_chosen(const vehicle_desc_t *desc, sint32 purpose)
{
	if (purpose == fleet_purpose_plan_source_type)
	{
		set_step_source(desc);
	}
	else if (purpose == fleet_purpose_plan_target_type)
	{
		set_step_target(desc);
	}
}

void fleet_plan_frame_t::picker_depot_chosen(depot_t *depot, sint32 purpose)
{
	if (purpose == fleet_purpose_plan_depot)
	{
		set_step_depot(depot != NULL ? depot->get_pos() : koord3d::invalid);
	}
}

void fleet_plan_frame_t::picker_current_lines(sint32 purpose, vector_tpl<linehandle_t> &current, bool &all_lines) const
{
	current.clear();
	all_lines = false;
	if (purpose == fleet_purpose_plan_line)
	{
		if (get_step_line().is_bound())
		{
			current.append(get_step_line());
		}
		else
		{
			all_lines = true;
		}
	}
	else if (purpose == fleet_purpose_plan_recipient)
	{
		const uint16 recipient = get_step_recipient();
		for (const linehandle_t &line : lines)
		{
			if (line.get_id() == recipient)
			{
				current.append(line);
				break;
			}
		}
	}
}

const vehicle_desc_t *fleet_plan_frame_t::picker_current_type(sint32 purpose) const
{
	if (purpose == fleet_purpose_plan_source_type)
	{
		return get_step_source();
	}
	if (purpose == fleet_purpose_plan_target_type)
	{
		return get_step_target();
	}
	return NULL;
}

depot_t *fleet_plan_frame_t::picker_current_depot(sint32 purpose) const
{
	if (purpose != fleet_purpose_plan_depot)
	{
		return NULL;
	}
	const koord3d pos = get_step_depot();
	const grund_t *const gr = pos != koord3d::invalid ? world()->lookup(pos) : NULL;
	return gr != NULL ? gr->get_depot() : NULL;
}

bool fleet_plan_frame_t::step_is_last() const
{
	return selected_step < 0  ||  selected_step + 1 >= (sint8)steps.get_count();
}

void fleet_plan_frame_t::get_source_type_choices(vector_tpl<const vehicle_desc_t*> &out) const
{
	out.clear();
	for (const convoihandle_t cnv : world()->convoys())
	{
		if (!cnv.is_bound()  ||  cnv->get_owner() != player)
		{
			continue;
		}
		for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
		{
			const vehicle_desc_t *const desc = cnv->get_vehicle(i)->get_desc();
			if (desc != NULL  &&  !out.is_contained(desc))
			{
				out.append(desc);
			}
		}
	}
	for (depot_t *const dep : depot_t::get_depot_list())
	{
		if (dep->get_owner_nr() != player->get_player_nr())
		{
			continue;
		}
		for (vehicle_t *const v : dep->get_vehicle_list())
		{
			if (!out.is_contained(v->get_desc()))
			{
				out.append(v->get_desc());
			}
		}
	}
}

void fleet_plan_frame_t::get_target_type_choices(vector_tpl<const vehicle_desc_t*> &out) const
{
	out.clear();
	const sint32 month = world()->get_current_month();
	const vehicle_desc_t *const source = get_step_source();
	const uint8 count = source != NULL ? 1 : (uint8)lengthof(fleet_waytypes);
	for (uint8 w = 0; w < count; w++)
	{
		const waytype_t wt = source != NULL ? source->get_waytype() : fleet_waytypes[w];
		for (const vehicle_desc_t *desc : vehicle_builder_t::get_info(wt))
		{
			if (desc == NULL  ||  desc->is_future(month))
			{
				continue;
			}
			out.append(desc);
		}
	}
}

// The name and position of a depot coordinate, or an empty string when no
// depot stands there.
static const char *plan_depot_text(const koord3d &pos, char *buf, size_t size)
{
	const grund_t *const gr = pos != koord3d::invalid ? world()->lookup(pos) : NULL;
	const depot_t *const dep = gr != NULL ? gr->get_depot() : NULL;
	if (dep != NULL)
	{
		snprintf(buf, size, "%s %s", dep->get_name(), pos.get_2d().get_fullstr());
	}
	else if (pos != koord3d::invalid)
	{
		snprintf(buf, size, "%s", pos.get_2d().get_fullstr());
	}
	else
	{
		buf[0] = 0;
	}
	return buf;
}

static const char *plan_disposal_name(uint8 disposal)
{
	switch (disposal)
	{
		case replace_data_t::disposal_retain: return translator::translate("Retain in depot");
		case replace_data_t::disposal_sale: return translator::translate("Put up for sale");
		default: return translator::translate("Scrap");
	}
}

void fleet_plan_frame_t::check_flows()
{
	cbuffer_t warning;
	for (uint8 i = 0; i + 1 < steps.get_count(); i++)
	{
		vector_tpl<depot_t*> release, use;
		collect_depots(steps[i], release);
		collect_depots(steps[i + 1], use);
		bool direct = false;
		for (depot_t *const dep : release)
		{
			direct = direct || use.is_contained(dep);
		}
		steps[i].detached = !direct;
		if (direct)
		{
			continue;
		}
		warning.printf(translator::translate("Step %u has a detached flow: its release depots and the next step's use depots do not share a depot."), i + 1);
		warning.append("\n");
		warning.append(translator::translate("Choose a receiving depot from the next step's depots, or leave the vehicles in place."));
		warning.append("\n");
	}
	lb_flow_warning.init(warning.get_str()[0] == 0 ? SYSCOL_TEXT : COL_DANGER, gui_label_t::left);
	lb_flow_warning.buf().append(warning);
	if (warning.get_str()[0] == 0)
	{
		lb_flow_warning.buf().append(translator::translate("All cascade flows share a depot."));
	}
	lb_flow_warning.update();
}

void fleet_plan_frame_t::rebuild_step_rows()
{
	step_list.clear_elements();
	for (uint8 i = 0; i < steps.get_count(); i++)
	{
		fleet_row_t *const row = new fleet_row_t(4);
		row->set_column_widths(plan_step_widths, 4);
		char number[32];
		snprintf(number, lengthof(number), "%u", i + 1);
		row->set_cell(0, number);
		row->set_cell(1, steps[i].line.is_bound() ? steps[i].line->get_name() : translator::translate("All lines"));
		row->set_image_cell(2,
			steps[i].source != NULL ? translator::translate(steps[i].source->get_name()) : translator::translate("Any type"),
			steps[i].source != NULL ? steps[i].source->get_base_image() : IMG_EMPTY,
			player->get_player_nr());
		row->set_image_cell(3,
			steps[i].target != NULL ? translator::translate(steps[i].target->get_name()) : translator::translate("Nothing"),
			steps[i].target != NULL ? steps[i].target->get_base_image() : IMG_EMPTY,
			player->get_player_nr());
		step_list.take_component(row);
		// The list resets an added container's margin, so restore the small
		// top inset that keeps the row off the list's top border.
		row->set_margin(scr_size(0, D_V_SPACE), scr_size(0, 0));
	}
	if (selected_step >= 0  &&  selected_step < (sint8)steps.get_count())
	{
		step_list.set_selection(selected_step);
	}
}

void fleet_plan_frame_t::rebuild_row_rows()
{
	row_list.clear_elements();
	if (selected_step < 0  ||  selected_step >= (sint8)steps.get_count())
	{
		return;
	}
	const plan_step_t &step = steps[selected_step];
	for (uint32 i = 0; i < step.rows.get_count(); i++)
	{
		const plan_row_t &row = step.rows[i];
		fleet_row_t *const item = new fleet_row_t(5);
		item->set_column_widths(plan_row_widths, 5);
		char number[32], vehicles[32];
		snprintf(number, lengthof(number), "%u", i + 1);
		snprintf(vehicles, lengthof(vehicles), "%u", row.cnv.is_bound() ? row.cnv->get_vehicle_count() : 0);
		item->set_cell(0, number);
		if (row.cnv.is_bound())
		{
			// Column 1, so use the general image cell: set_name_cell() fills
			// column 0, which already holds the row number.
			item->set_image_cell(1, row.cnv->get_name(),
				row.cnv->get_vehicle_count() > 0 ? row.cnv->front()->get_desc()->get_base_image() : IMG_EMPTY,
				player->get_player_nr());
		}
		else
		{
			item->set_cell(1, translator::translate("Consist no longer exists"));
		}
		item->set_cell(2, vehicles);
		item->set_cell(3, translator::translate(fleet_plan_action_names[row.action < 5 ? row.action : 4]));

		// Where the vehicles that this row removes go. The text is the same
		// choice that confirm_plan() sends.
		cbuffer_t destination;
		switch (row.action)
		{
			case 1: // Cascade
			{
				char depot_text[192];
				const bool has_depot = step.receiving_depot != koord3d::invalid;
				destination.printf(translator::translate(has_depot ? "Step %u at %s" : "Step %u: no receiving depot chosen"),
					(unsigned)(selected_step + 2), plan_depot_text(step.receiving_depot, depot_text, sizeof(depot_text)));
				break;
			}
			case 2: // Release to pool
			{
				char depot_text[192];
				const char *const depot_name = plan_depot_text(step.receiving_depot, depot_text, sizeof(depot_text));
				destination.printf(translator::translate("%s to %s"),
					depot_name[0] != 0 ? depot_name : translator::translate("No depot"),
					line_name(step.recipient_line));
				break;
			}
			case 3: // Retire to depot
				destination.append(translator::translate("A depot"));
				break;
			case 0: // Replace
				destination.append(plan_disposal_name(step.disposal));
				break;
			default:
				destination.append(translator::translate("No change"));
				break;
		}
		item->set_cell(4, destination.get_str());
		row_list.take_component(item);
		item->set_margin(scr_size(0, D_V_SPACE), scr_size(0, 0));
	}
	if (selected_row >= row_list.get_count())
	{
		selected_row = -1;
	}
	if (selected_row >= 0)
	{
		row_list.set_selection(selected_row);
	}
}

void fleet_plan_frame_t::rebuild_lists()
{
	normalize_actions();
	rebuild_step_rows();
	rebuild_row_rows();
	check_flows();
	refresh_editor();
	update_preview();
	refresh_spec();
	// The rows and the specification were rebuilt between draws, so lay the
	// window out again with their new sizes.
	set_windowsize(get_windowsize());
}

void fleet_plan_frame_t::refresh_editor()
{
	// The player's lines can change while the window is open.
	player->simlinemgmt.get_lines(simline_t::line, &lines, 0, true);

	const bool has_step = selected_step >= 0  &&  selected_step < (sint8)steps.get_count();
	plan_step_t *const step = has_step ? &steps[selected_step] : NULL;

	lb_step_title.buf().clear();
	if (step == NULL)
	{
		lb_step_title.buf().append(translator::translate("No step selected"));
	}
	else
	{
		lb_step_title.buf().printf(translator::translate("Step %u of %u"),
			selected_step + 1, steps.get_count());
	}
	lb_step_title.update();

	// The source line. A step with no line covers every line of the player.
	if (step != NULL  &&  step->line.is_bound())
	{
		sel_line.set_line(step->line);
	}
	else
	{
		sel_line.set_empty("All lines");
	}
	sel_line.set_enabled(step != NULL);

	// The source and replacement types. Both carry the type's base image.
	if (step != NULL  &&  step->source != NULL)
	{
		sel_source.set_type(step->source);
	}
	else
	{
		sel_source.set_empty("Any type");
	}
	sel_source.set_enabled(step != NULL);

	if (step != NULL  &&  step->target != NULL)
	{
		sel_target.set_type(step->target);
	}
	else
	{
		sel_target.set_empty("Nothing");
	}
	sel_target.set_enabled(step != NULL);

	// The receiving depot belongs to a Cascade step, and the last step has no
	// later step, so its depot control is disabled with the reason.
	depot_t *receiving_depot = NULL;
	if (step != NULL  &&  step->receiving_depot != koord3d::invalid)
	{
		const grund_t *const gr = world()->lookup(step->receiving_depot);
		receiving_depot = gr != NULL ? gr->get_depot() : NULL;
	}
	if (receiving_depot != NULL)
	{
		sel_depot.set_depot(receiving_depot);
	}
	else
	{
		sel_depot.set_empty("No depot chosen");
	}
	sel_depot.set_enabled(step != NULL  &&  !step_is_last());
	sel_depot.set_tooltip(step != NULL  &&  step_is_last()
		? "The last step has no later step, so no Cascade row uses a receiving depot."
		: "The depot that the next step searches for the vehicles that this step retains. It must be one of the next step's depots.");

	// The recipient line is used by Release to pool rows.
	linehandle_t recipient;
	if (step != NULL  &&  step->recipient_line != 0)
	{
		for (const linehandle_t &line : lines)
		{
			if (line.get_id() == step->recipient_line)
			{
				recipient = line;
				break;
			}
		}
	}
	if (recipient.is_bound())
	{
		sel_recipient.set_line(recipient);
	}
	else
	{
		sel_recipient.set_empty("No recipient line");
	}
	sel_recipient.set_enabled(step != NULL);

	const bool has_timing = step != NULL;
	bt_timing_manual.pressed = has_timing  &&  step->timing == replace_data_t::manual;
	bt_timing_maintenance.pressed = has_timing  &&  step->timing == replace_data_t::on_maintenance;
	bt_timing_overhaul.pressed = has_timing  &&  step->timing == replace_data_t::on_overhaul;
	bt_timing_manual.enable(has_timing);
	bt_timing_maintenance.enable(has_timing);
	bt_timing_overhaul.enable(has_timing);

	// A step's rows decide which purchase and disposal controls can act. A
	// Cascade row always retains its vehicles and never buys second-hand ones,
	// so those two controls apply only while the step has a Replace row.
	bool has_replace_row = false;
	if (step != NULL)
	{
		for (const plan_row_t &row : step->rows)
		{
			has_replace_row = has_replace_row || row.action == 0;
		}
	}

	const bool disposal_enabled = step != NULL  &&  has_replace_row;
	bt_disposal_scrap.pressed = step != NULL  &&  step->disposal == replace_data_t::disposal_scrap;
	bt_disposal_retain.pressed = step != NULL  &&  step->disposal == replace_data_t::disposal_retain;
	bt_disposal_sale.pressed = step != NULL  &&  step->disposal == replace_data_t::disposal_sale;
	bt_disposal_scrap.enable(disposal_enabled);
	bt_disposal_retain.enable(disposal_enabled);
	bt_disposal_sale.enable(disposal_enabled);
	const char *const disposal_tooltip = step != NULL  &&  !has_replace_row
		? "The step has no Replace row, so no vehicle is disposed of here. A Cascade row retains its vehicles for the next step."
		: "What a Replace row does with the vehicles that it removes. A Cascade row always retains them for the next step; a Retire to depot row decides at the depot.";
	bt_disposal_scrap.set_tooltip(disposal_tooltip);
	bt_disposal_retain.set_tooltip(disposal_tooltip);
	bt_disposal_sale.set_tooltip(disposal_tooltip);

	bt_buy_stock.pressed = step != NULL  &&  !step->buy_new_vehicles  &&  !step->buy_second_hand;
	bt_buy_new.pressed = step != NULL  &&  step->buy_new_vehicles;
	bt_buy_second_hand.pressed = step != NULL  &&  step->buy_second_hand  &&  !step->buy_new_vehicles;
	bt_buy_stock.enable(step != NULL);
	bt_buy_new.enable(step != NULL);
	bt_buy_second_hand.enable(step != NULL  &&  has_replace_row);
	bt_buy_second_hand.set_tooltip(step != NULL  &&  !has_replace_row
		? "The step has no Replace row. A Cascade row never buys second-hand vehicles."
		: "Replace rows buy a matching second-hand vehicle from another company before buying a new one. Cascade rows never buy second-hand vehicles.");

	// The row action applies to the selected Consist row.
	const bool has_row = step != NULL  &&  selected_row >= 0
		&&  selected_row < (sint8)step->rows.get_count();
	const uint8 row_action = has_row ? min(step->rows[selected_row].action, (uint8)4) : (uint8)4;
	button_t *const action_buttons[5] = {
		&bt_row_replace, &bt_row_cascade, &bt_row_release, &bt_row_retire, &bt_row_keep
	};
	for (uint8 i = 0; i < 5; i++)
	{
		action_buttons[i]->pressed = has_row  &&  row_action == i;
		action_buttons[i]->enable(has_row);
	}
	bt_row_cascade.enable(has_row  &&  !step_is_last());

	bt_add_step.enable(true);
	bt_remove_step.enable(steps.get_count() > 1);
	bt_move_up.enable(has_step  &&  selected_step > 0);
	bt_move_down.enable(has_step  &&  selected_step + 1 < (sint8)steps.get_count());
	bt_all_replace.enable(step != NULL);
	bt_all_cascade.enable(step != NULL  &&  !step_is_last());
	bt_all_release.enable(step != NULL);
	bt_all_retire.enable(step != NULL);
	bt_all_keep.enable(step != NULL);

	lb_hint.buf().clear();
	if (step == NULL)
	{
		lb_hint.buf().append(translator::translate("Select a step to edit it."));
	}
	else if (step->rows.empty())
	{
		lb_hint.buf().append(translator::translate("No Consist matches this step. Choose a source line or a source type."));
	}
	else if (step->source == NULL)
	{
		lb_hint.buf().append(translator::translate("A step with no source type replaces every vehicle in each Consist."));
	}
	else if (step_is_last())
	{
		lb_hint.buf().append(translator::translate("The last step has no later step, so it cannot use Cascade."));
	}
	lb_hint.update();

	// A receiving depot must be one of the next step's depots, because the
	// replacement searches only the depot where the next replacement happens.
	receiving_depots.clear();
	if (step != NULL  &&  !step_is_last())
	{
		vector_tpl<depot_t*> use_depots;
		collect_depots(steps[selected_step + 1], use_depots);
		for (depot_t *const dep : use_depots)
		{
			if (dep->get_owner_nr() == player->get_player_nr()  &&  !receiving_depots.is_contained(dep))
			{
				receiving_depots.append(dep);
			}
		}
	}
}

void fleet_plan_frame_t::refresh_spec()
{
	const plan_step_t *const step = selected_step >= 0  &&  selected_step < (sint8)steps.get_count()
		? &steps[selected_step] : NULL;
	const vehicle_desc_t *desc = NULL;
	const vehicle_t *veh = NULL;

	// A selected row supplies a vehicle in service, so the specification shows
	// its condition. Otherwise the replacement type is shown as a purchase.
	if (step != NULL  &&  selected_row >= 0  &&  selected_row < (sint8)step->rows.get_count())
	{
		const plan_row_t &row = step->rows[selected_row];
		if (row.cnv.is_bound())
		{
			for (uint8 i = 0; i < row.cnv->get_vehicle_count(); i++)
			{
				if (step->source != NULL  &&  row.cnv->get_vehicle(i)->get_desc() == step->source)
				{
					veh = row.cnv->get_vehicle(i);
					break;
				}
			}
			// A step with no source type replaces the whole composition, so
			// the Consist's first vehicle is the vehicle being replaced.
			if (veh == NULL  &&  step->source == NULL  &&  row.cnv->get_vehicle_count() > 0)
			{
				veh = row.cnv->front();
			}
		}
	}
	if (veh != NULL)
	{
		desc = veh->get_desc();
	}
	if (desc == NULL  &&  step != NULL)
	{
		desc = step->target;
	}

	if (desc != spec_desc  ||  veh != spec_vehicle)
	{
		spec.set_vehicle(desc, gui_convoy_assembler_t::va_append, 65535, 0, 255, veh);
		spec_desc = desc;
		spec_vehicle = veh;
	}
	// The specification component carries the depot's view switch and legend
	// even when it has no vehicle, so hide the pane rather than show an empty
	// legend.
	spec_scroll.set_visible(desc != NULL);

	lb_spec_title.buf().clear();
	if (desc == NULL)
	{
		lb_spec_title.buf().append(translator::translate("Select a Consist row to see its vehicles, or choose a replacement type."));
	}
	else
	{
		lb_spec_title.buf().append(veh != NULL
			? translator::translate("Vehicle in service:") : translator::translate("Vehicle to buy:"));
		lb_spec_title.buf().append(" ");
		lb_spec_title.buf().append(translator::translate(desc->get_name()));
	}
	lb_spec_title.update();
}

void fleet_plan_frame_t::set_all_rows(uint8 action)
{
	if (selected_step < 0  ||  selected_step >= (sint8)steps.get_count())
	{
		return;
	}
	for (uint32 i = 0; i < steps[selected_step].rows.get_count(); i++)
	{
		steps[selected_step].rows[i].action = action;
	}
	rebuild_lists();
}

void fleet_plan_frame_t::update_preview()
{
	uint32 counts[5] = { 0, 0, 0, 0, 0 };
	fleet_cost_estimate_t totals;
	cbuffer_t flow;
	uint32 changing_rows = 0;
	uint32 missing_consists = 0;
	uint32 pointless_steps = 0;
	bool second_hand_on_cascade = false;
	bool lists_for_sale = false;
	for (uint8 s = 0; s < steps.get_count(); s++)
	{
		const plan_step_t &step = steps[s];
		bool step_has_replacement_row = false;
		fleet_cost_estimate_t step_total;
		for (const plan_row_t &row : step.rows)
		{
			const uint8 action = row.action < 5 ? row.action : 4;
			counts[action]++;
			if (action == 4)
			{
				continue;
			}
			if (!row.cnv.is_bound())
			{
				missing_consists++;
				continue;
			}
			changing_rows++;
			if (action == 0  ||  action == 1)
			{
				step_has_replacement_row = true;
			}
			if (action != 0  &&  action != 1)
			{
				continue;
			}
			const vector_tpl<const vehicle_desc_t*> recipe = build_type_replacement_recipe(row.cnv.get_rep(), step.source, step.target);
			if (recipe.empty())
			{
				continue;
			}
			// A Cascade row always retains its old vehicles, and never buys
			// second-hand vehicles: simtool.cc fixes both for action 1.
			const bool cascade = action == 1;
			if (cascade  &&  step.buy_second_hand)
			{
				second_hand_on_cascade = true;
			}
			if (!cascade  &&  step.disposal == replace_data_t::disposal_sale)
			{
				lists_for_sale = true;
			}
			const fleet_cost_estimate_t estimate = estimate_recipe(player, row.cnv, recipe,
				cascade ? replace_data_t::disposal_retain : step.disposal,
				step.buy_new_vehicles, step.buy_second_hand && !cascade,
				cascade ? step.receiving_depot : koord3d::invalid);
			step_total.purchase += estimate.purchase;
			step_total.upgrade += estimate.upgrade;
			step_total.proceeds += estimate.proceeds;
			step_total.delivery += estimate.delivery;
			step_total.fixed_delta += estimate.fixed_delta;
		}
		totals.purchase += step_total.purchase;
		totals.upgrade += step_total.upgrade;
		totals.proceeds += step_total.proceeds;
		totals.delivery += step_total.delivery;
		totals.fixed_delta += step_total.fixed_delta;

		char net_text[64], depot_text[192];
		money_to_string(net_text, (double)step_total.net() / 100.0, false);
		flow.printf(translator::translate("Step %u: %s -> %s -> %s (%u Consists; %s; net %s)."), s + 1,
			step.line.is_bound() ? step.line->get_name() : translator::translate("All lines"),
			step.receiving_depot != koord3d::invalid
				? plan_depot_text(step.receiving_depot, depot_text, sizeof(depot_text))
				: translator::translate("no receiving depot"),
			step.recipient_line != 0 ? line_name(step.recipient_line) : translator::translate("no recipient line"),
			step.rows.get_count(),
			step.detached ? translator::translate("detached") : translator::translate("direct"),
			net_text);
		flow.append("\n");
		// A Replace or Cascade row on a step with neither a source nor a
		// replacement type builds an empty recipe, so it changes nothing.
		if (step_has_replacement_row  &&  step.source == NULL  &&  step.target == NULL)
		{
			pointless_steps++;
		}
	}
	lb_flow.buf().clear();
	lb_flow.buf().append(flow);
	lb_flow.update();

	char net_text[64], delivery_text[64], purchase_text[64], proceeds_text[64], fixed_text[64];
	money_to_string(net_text, (double)totals.net() / 100.0, false);
	money_to_string(delivery_text, (double)totals.delivery / 100.0, false);
	money_to_string(purchase_text, (double)(totals.purchase + totals.upgrade) / 100.0, false);
	money_to_string(proceeds_text, (double)totals.proceeds / 100.0, false);
	money_to_string(fixed_text, (double)world()->calc_adjusted_monthly_figure(totals.fixed_delta) / 100.0, false);
	lb_cost.buf().printf(translator::translate("Steps: %u; Replace %u, Cascade %u, Release %u, Retire %u, Keep %u. Buy: %s; delivery: %s; scrap: %s; monthly fixed change: %s; total net: %s."),
		steps.get_count(), counts[0], counts[1], counts[2], counts[3], counts[4],
		purchase_text, delivery_text, proceeds_text, fixed_text, net_text);

	bool other_buyer = false;
	for (uint8 p = 0; p < MAX_PLAYER_COUNT; p++)
	{
		player_t *const other = world()->get_player(p);
		if (other != NULL  &&  other != player  &&  !other->is_public_service())
		{
			other_buyer = true;
			break;
		}
	}
	if (missing_consists > 0)
	{
		lb_cost.buf().printf("\n");
		lb_cost.buf().printf(translator::translate("%u Consist rows no longer exist and will be skipped."), missing_consists);
	}
	if (pointless_steps > 0)
	{
		lb_cost.buf().printf("\n");
		lb_cost.buf().printf(translator::translate("%u steps have a Replace or Cascade row but neither a source type nor a replacement type, so they change nothing."), pointless_steps);
	}
	if (second_hand_on_cascade)
	{
		lb_cost.buf().printf("\n");
		lb_cost.buf().append(translator::translate("Cascade rows never buy second-hand vehicles; Buy second-hand first applies to the step's Replace rows."));
	}
	if (lists_for_sale  &&  !other_buyer)
	{
		lb_cost.buf().printf("\n");
		lb_cost.buf().append(translator::translate("No other company can buy a listed vehicle, so a vehicle put up for sale stays owned and keeps its fixed cost."));
	}
	const bool unaffordable = totals.net() > 0  &&  !player->can_afford(totals.net());
	if (unaffordable)
	{
		lb_cost.buf().printf("\n");
		lb_cost.buf().append(translator::translate("The company cannot afford the purchases."));
	}
	if (changing_rows == 0)
	{
		lb_cost.buf().printf("\n");
		lb_cost.buf().append(translator::translate("The plan changes nothing."));
	}
	lb_cost.update();
	bt_confirm.enable(changing_rows > 0  &&  !unaffordable  &&  pointless_steps == 0);
}

void fleet_plan_frame_t::confirm_plan()
{
	for (const plan_step_t &step : steps)
	{
		for (const plan_row_t &row : step.rows)
		{
			if (!row.cnv.is_bound()  ||  row.action == 4)
			{
				continue;
			}
			fleet_action_settings_t settings;
			settings.source = step.source;
			settings.target = step.target;
			settings.depot_pos = step.receiving_depot;
			settings.recipient_line = step.recipient_line;
			settings.timing = step.timing;
			if (row.action == 1)
			{
				// A Cascade row retains its old vehicles for the next step.
				settings.flags = fleet_flag_retain;
			}
			else
			{
				settings.flags = step.disposal == replace_data_t::disposal_retain ? fleet_flag_retain
					: step.disposal == replace_data_t::disposal_sale ? fleet_flag_sell
					: fleet_flag_scrap;
			}
			if (step.buy_new_vehicles)
			{
				settings.flags |= fleet_flag_force_new;
			}
			// The tool ignores the second-hand flag for a Cascade row.
			if (step.buy_second_hand  &&  row.action == 0)
			{
				settings.flags |= fleet_flag_second_hand;
			}
			settings.convoy_id = row.cnv.get_id();
			static const uint8 plan_actions[4] = { 0, 1, 6, 5 };
			send_fleet_action(player, plan_actions[row.action < 4 ? row.action : 3], settings);
		}
	}
	destroy_win(this);
}

bool fleet_plan_frame_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	if (component == &bt_confirm)
	{
		confirm_plan();
		return true;
	}
	if (component == &bt_add_step)
	{
		plan_step_t step;
		step.timing = replace_data_t::on_maintenance;
		steps.append(step);
		selected_step = steps.get_count() - 1;
		selected_row = -1;
		rebuild_lists();
		return true;
	}
	if (component == &bt_remove_step  &&  steps.get_count() > 1  &&  selected_step >= 0)
	{
		steps.remove_at(selected_step);
		selected_step = max(0, min(selected_step, (sint8)steps.get_count() - 1));
		selected_row = -1;
		rebuild_lists();
		return true;
	}
	if ((component == &bt_move_up || component == &bt_move_down)  &&  steps.get_count() > 1)
	{
		const sint8 other = component == &bt_move_up ? selected_step - 1 : selected_step + 1;
		if (other >= 0  &&  other < (sint8)steps.get_count())
		{
			const plan_step_t moved = steps[selected_step];
			steps[selected_step] = steps[other];
			steps[other] = moved;
			selected_step = other;
			selected_row = -1;
			rebuild_lists();
		}
		return true;
	}
	if (component == &bt_all_replace) { set_all_rows(0); return true; }
	if (component == &bt_all_cascade) { set_all_rows(1); return true; }
	if (component == &bt_all_release) { set_all_rows(2); return true; }
	if (component == &bt_all_retire) { set_all_rows(3); return true; }
	if (component == &bt_all_keep) { set_all_rows(4); return true; }

	if (component == sel_line.get_choose_button())
	{
		if (selected_step >= 0  &&  selected_step < (sint8)steps.get_count())
		{
			create_win(new fleet_picker_frame_t(
				new fleet_line_picker_model_t(this, fleet_purpose_plan_line,
					translator::translate("Choose a source line"), false, true, NULL, false, "Choose", 520),
				false), w_info, magic_none);
		}
		return true;
	}
	if (component == sel_source.get_choose_button())
	{
		if (selected_step >= 0  &&  selected_step < (sint8)steps.get_count())
		{
			create_win(new fleet_picker_frame_t(
				new fleet_type_picker_model_t(this, fleet_purpose_plan_source_type,
					translator::translate("Choose a source type"), false, true, invalid_wt,
					false, NULL, "Any type"),
				false), w_info, magic_none);
		}
		return true;
	}
	if (component == sel_target.get_choose_button())
	{
		if (selected_step >= 0  &&  selected_step < (sint8)steps.get_count())
		{
			const vehicle_desc_t *const source = get_step_source();
			create_win(new fleet_picker_frame_t(
				new fleet_type_picker_model_t(this, fleet_purpose_plan_target_type,
					translator::translate("Choose a replacement type"), true, source == NULL,
					source != NULL ? source->get_waytype() : invalid_wt,
					false, NULL, "Nothing"),
				false), w_info, magic_none);
		}
		return true;
	}
	if (component == sel_depot.get_choose_button())
	{
		if (selected_step >= 0  &&  selected_step < (sint8)steps.get_count()  &&  !step_is_last())
		{
			create_win(new fleet_picker_frame_t(
				new fleet_depot_picker_model_t(this, fleet_purpose_plan_depot,
					translator::translate("Choose a receiving depot"), receiving_depots, false),
				false), w_info, magic_none);
		}
		return true;
	}
	if (component == sel_recipient.get_choose_button())
	{
		if (selected_step >= 0  &&  selected_step < (sint8)steps.get_count())
		{
			create_win(new fleet_picker_frame_t(
				new fleet_line_picker_model_t(this, fleet_purpose_plan_recipient,
					translator::translate("Choose a recipient line"), true, false, NULL, false, "Choose", 520),
				false), w_info, magic_none);
		}
		return true;
	}

	if (component == &step_list)
	{
		selected_step = step_list.get_selection();
		selected_row = -1;
		rebuild_lists();
		return true;
	}
	if (component == &row_list)
	{
		selected_row = row_list.get_selection();
		refresh_editor();
		refresh_spec();
		set_windowsize(get_windowsize());
		return true;
	}

	if (selected_step >= 0  &&  selected_step < (sint8)steps.get_count())
	{
		plan_step_t &step = steps[selected_step];
		if (component == &bt_timing_manual)
		{
			step.timing = replace_data_t::manual;
		}
		else if (component == &bt_timing_maintenance)
		{
			step.timing = replace_data_t::on_maintenance;
		}
		else if (component == &bt_timing_overhaul)
		{
			step.timing = replace_data_t::on_overhaul;
		}
		else if (component == &bt_disposal_scrap)
		{
			step.disposal = replace_data_t::disposal_scrap;
		}
		else if (component == &bt_disposal_retain)
		{
			step.disposal = replace_data_t::disposal_retain;
		}
		else if (component == &bt_disposal_sale)
		{
			step.disposal = replace_data_t::disposal_sale;
		}
		else if (component == &bt_buy_stock)
		{
			step.buy_new_vehicles = false;
			step.buy_second_hand = false;
		}
		else if (component == &bt_buy_new)
		{
			step.buy_new_vehicles = true;
			step.buy_second_hand = false;
		}
		else if (component == &bt_buy_second_hand)
		{
			step.buy_new_vehicles = false;
			step.buy_second_hand = true;
		}
		else if (selected_row >= 0  &&  selected_row < (sint8)step.rows.get_count()
			&&  (component == &bt_row_replace  ||  component == &bt_row_cascade
				||  component == &bt_row_release  ||  component == &bt_row_retire
				||  component == &bt_row_keep))
		{
			step.rows[selected_row].action = component == &bt_row_replace ? 0
				: component == &bt_row_cascade ? 1
				: component == &bt_row_release ? 2
				: component == &bt_row_retire ? 3 : 4;
			// The last step has no later step, so its rows cannot cascade.
			if (step_is_last()  &&  step.rows[selected_row].action == 1)
			{
				step.rows[selected_row].action = 0;
			}
		}
		else
		{
			return false;
		}
		rebuild_lists();
		return true;
	}
	return false;
}

fleet_policy_frame_t::fleet_policy_frame_t(player_t *player, uint8 policy_nr, const vehicle_desc_t *policy_type) :
	gui_frame_t(translator::translate("Edit fleet policy"), player),
	player(player), policy_nr(policy_nr), policy_type(policy_type), instance_id(++next_policy_frame_instance),
	sel_target(fleet_picker_vehicle_type, player->get_player_nr(), "No type selected"),
	description_text(&description_buf), summary_text(&summary_buf), mode_hint_text(&mode_hint_buf)
{
	register_fleet_picker_host(this);
	set_table_layout(1, 0);

	// All controls are created here. Each policy adds only the controls that
	// its rule uses to the window below.
	bt_type_months.init(button_t::square_automatic, "Type is near its retirement date");
	bt_type_months.set_tooltip("Uses the retirement date stored in the vehicle type.");
	bt_maintenance.init(button_t::square_automatic, "Routine maintenance due");
	bt_maintenance.set_tooltip("Matches a vehicle that is due for routine maintenance.");
	bt_overhaul.init(button_t::square_automatic, "Overhaul due");
	bt_overhaul.set_tooltip("Matches a vehicle that is due for an overhaul.");
	bt_availability.init(button_t::square_automatic, "Availability below");
	bt_availability.set_tooltip("Matches a vehicle whose current availability is below the percentage shown.");
	bt_mileage.init(button_t::square_automatic, "Mileage above");
	bt_mileage.set_tooltip("Matches a vehicle whose total distance since new is above the figure shown.");
	bt_apply_automatic.init(button_t::square_automatic, "Apply this rule automatically");
	bt_apply_automatic.set_tooltip("The policy will change the world during the simulation without asking.");
	bt_confirm_automatic.init(button_t::square_automatic, "I understand that Automatic mode changes the world without asking");
	bt_confirm_automatic.set_tooltip("Automatic policies act during the simulation; tick this box to confirm that you want that.");
	bt_preview.init(button_t::roundbox, "Preview now...");
	bt_preview.set_tooltip("Evaluate the current settings against the world and show the matching Consists. Nothing is changed.");
	bt_save.init(button_t::roundbox, "Save");
	bt_save.set_tooltip("Save this policy. The change is sent to every player in the game.");
	bt_cancel.init(button_t::roundbox, "Cancel");
	bt_cancel.set_tooltip("Close this window without saving the policy.");

	ni_type_months.init(0, 0, 2400, gui_numberinput_t::PLAIN, false, 6, true);
	ni_availability.init(0, 0, 100, gui_numberinput_t::PLAIN, false, 3, true);
	ni_mileage.init(0, 0, 2000000, gui_numberinput_t::PLAIN, false, 8, true);

	init_option_button(bt_mode_off, "Off");
	bt_mode_off.set_tooltip("Off: this policy does nothing.");
	bt_mode_off.add_listener(this);
	init_option_button(bt_mode_advise, "Advise");
	bt_mode_advise.set_tooltip("Advise: this policy reports what it would do and changes nothing.");
	bt_mode_advise.add_listener(this);
	init_option_button(bt_mode_draft, "Draft");
	bt_mode_draft.set_tooltip("Draft: this policy prepares a plan for review and changes nothing until the plan is confirmed.");
	bt_mode_draft.add_listener(this);
	init_option_button(bt_mode_automatic, "Automatic");
	bt_mode_automatic.set_tooltip("Automatic: this policy acts without asking.");
	bt_mode_automatic.add_listener(this);

	init_option_button(bt_retire_replace, "Replace vehicles");
	bt_retire_replace.set_tooltip("Replace the Consist's vehicles when it next enters a depot.");
	bt_retire_replace.add_listener(this);
	init_option_button(bt_retire_depot, "Send to a depot");
	bt_retire_depot.set_tooltip("Send the Consist to a depot and stop it loading so that its vehicles can be retired, scrapped or sold.");
	bt_retire_depot.add_listener(this);

	init_option_button(bt_service_any, "Any one");
	bt_service_any.set_tooltip("A vehicle matches when either routine maintenance or an overhaul is due.");
	bt_service_any.add_listener(this);
	init_option_button(bt_service_all, "All");
	bt_service_all.set_tooltip("A vehicle matches only when routine maintenance and an overhaul are both due.");
	bt_service_all.add_listener(this);
	init_option_button(bt_condition_any, "Any one");
	bt_condition_any.set_tooltip("A vehicle matches when either enabled condition is met.");
	bt_condition_any.add_listener(this);
	init_option_button(bt_condition_all, "All");
	bt_condition_all.set_tooltip("A vehicle matches only when every enabled condition is met.");
	bt_condition_all.add_listener(this);

	init_option_button(bt_overhaul_always, "Always overhaul");
	bt_overhaul_always.set_tooltip("When a vehicle is due for an overhaul, overhaul it normally.");
	bt_overhaul_always.add_listener(this);
	init_option_button(bt_overhaul_upgrade, "Upgrade in place");
	bt_overhaul_upgrade.set_tooltip("Upgrade the vehicle in place when its type has an upgrade; otherwise overhaul it normally.");
	bt_overhaul_upgrade.add_listener(this);
	init_option_button(bt_overhaul_replace_costly, "Replace if costlier");
	bt_overhaul_replace_costly.set_tooltip("Compare the overhaul cost with the vehicle's value and set a replacement recipe when the overhaul costs more.");
	bt_overhaul_replace_costly.add_listener(this);
	init_option_button(bt_overhaul_best_value, "Cheapest option");
	bt_overhaul_best_value.set_tooltip("Compare the overhaul cost, the upgrade price and the replacement cost, and set the cheapest recipe.");
	bt_overhaul_best_value.add_listener(this);

	sel_target.add_listener(this);

	// Header: the policy's name and a plain-language statement of its rule.
	new_component<gui_label_t>(player_t::fleet_policy_names[policy_nr], SYSCOL_TEXT_TITLE);
	if (policy_type != NULL)
	{
		gui_label_buf_t *type_label = new_component<gui_label_buf_t>();
		type_label->buf().printf(translator::translate("Vehicle type: %s"),
			translator::translate(policy_type->get_name()));
		type_label->update();
	}
	switch (policy_nr)
	{
	case 2:
		description_buf.append(translator::translate(
			"Finds Consists that contain a vehicle meeting every enabled condition group.\n"
			"Within a group, choose whether one condition or all conditions must match.\n"
			"Availability is the vehicle's condition percentage; mileage is its total\n"
			"distance since new. The action applies to the whole Consist."));
		break;
	case 3:
		description_buf.append(translator::translate(
			"When a vehicle is due for an overhaul, the policy can set a replacement\n"
			"or in-place upgrade recipe for its Consist. The recipe is applied when\n"
			"the vehicle next enters a depot."));
		break;
	}
	description_text.recalc_size();
	add_component(&description_text);
	new_component<gui_divider_t>();

	// Policy-specific settings.
	switch (policy_nr)
	{
	case 2:
	{
		new_component<gui_label_t>("Type age");
		gui_aligned_container_t *type_row = add_table(3, 1);
		bt_type_months.add_listener(this);
		type_row->add_component(&bt_type_months);
		type_row->add_component(&ni_type_months);
		type_row->new_component<gui_label_t>("months before the retirement date");
		end_table();

		new_component<gui_label_t>("Service due");
		bt_maintenance.add_listener(this);
		add_component(&bt_maintenance);
		bt_overhaul.add_listener(this);
		add_component(&bt_overhaul);
		service_match_row = add_table(3, 1);
		service_match_row->new_component<gui_label_t>("Service due: match");
		service_match_row->add_component(&bt_service_any);
		service_match_row->add_component(&bt_service_all);
		end_table();

		new_component<gui_label_t>("Vehicle condition");
		gui_aligned_container_t *availability_row = add_table(3, 1);
		bt_availability.add_listener(this);
		availability_row->add_component(&bt_availability);
		availability_row->add_component(&ni_availability);
		availability_row->new_component<gui_label_t>("% availability");
		end_table();
		gui_aligned_container_t *mileage_row = add_table(3, 1);
		bt_mileage.add_listener(this);
		mileage_row->add_component(&bt_mileage);
		mileage_row->add_component(&ni_mileage);
		mileage_row->new_component<gui_label_t>("km since new");
		end_table();
		condition_match_row = add_table(3, 1);
		condition_match_row->new_component<gui_label_t>("Vehicle condition: match");
		condition_match_row->add_component(&bt_condition_any);
		condition_match_row->add_component(&bt_condition_all);
		end_table();

		new_component<gui_label_t>("Action for a matching Consist", SYSCOL_TEXT_TITLE);
		gui_aligned_container_t *retirement_row = add_table(2, 1);
		retirement_row->add_component(&bt_retire_replace);
		retirement_row->add_component(&bt_retire_depot);
		end_table();
		replacement_row = add_table(2, 1);
		replacement_row->new_component<gui_label_t>("Replacement vehicle type");
		replacement_row->add_component(&sel_target);
		end_table();

		gui_aligned_container_t *mode_row = add_table(5, 1);
		mode_row->new_component<gui_label_t>("Mode");
		mode_row->add_component(&bt_mode_off);
		mode_row->add_component(&bt_mode_advise);
		mode_row->add_component(&bt_mode_draft);
		mode_row->add_component(&bt_mode_automatic);
		end_table();
		automatic_row = add_table(1, 1);
		bt_confirm_automatic.add_listener(this);
		automatic_row->add_component(&bt_confirm_automatic);
		end_table();
		break;
	}
	case 3:
		new_component<gui_label_t>("When a vehicle is due for an overhaul", SYSCOL_TEXT_TITLE);
		gui_aligned_container_t *overhaul_row = add_table(2, 2);
		overhaul_row->add_component(&bt_overhaul_always);
		overhaul_row->add_component(&bt_overhaul_upgrade);
		overhaul_row->add_component(&bt_overhaul_replace_costly);
		overhaul_row->add_component(&bt_overhaul_best_value);
		end_table();
		replacement_row = add_table(2, 1);
		replacement_row->new_component<gui_label_t>("Replacement vehicle type");
		replacement_row->add_component(&sel_target);
		end_table();
		bt_apply_automatic.add_listener(this);
		add_component(&bt_apply_automatic);
		break;
	}

	add_component(&mode_hint_text);

	// The live summary restates the rule with the current values filled in.
	new_component<gui_label_t>("Policy summary", SYSCOL_TEXT_TITLE);
	gui_aligned_container_t *summary_box = add_table(1, 0);
	summary_box->set_table_frame(true, true);
	summary_box->set_margin(scr_size(D_H_SPACE, D_V_SPACE), scr_size(D_H_SPACE, D_V_SPACE));
	summary_box->add_component(&summary_text);
	end_table();

	gui_aligned_container_t *buttons = add_table(policy_nr == 2 ? 3 : 2, 1);
	if (policy_nr == 2)
	{
		bt_preview.add_listener(this);
		buttons->add_component(&bt_preview);
	}
	bt_save.add_listener(this);
	buttons->add_component(&bt_save);
	bt_cancel.add_listener(this);
	buttons->add_component(&bt_cancel);
	end_table();

	load_policy();
	refresh_ui();
	reset_min_windowsize();
}

fleet_policy_frame_t::~fleet_policy_frame_t()
{
	unregister_fleet_picker_host(this);
}

void fleet_policy_frame_t::picker_vehicle_type_chosen(const vehicle_desc_t *desc, sint32 purpose)
{
	if (purpose != fleet_purpose_policy_target)
	{
		return;
	}
	policy_target = desc;
	if (desc != NULL)
	{
		sel_target.set_type(desc);
	}
	else
	{
		sel_target.set_empty("No type selected");
	}
	refresh_ui();
}

const vehicle_desc_t *fleet_policy_frame_t::picker_current_type(sint32 purpose) const
{
	return purpose == fleet_purpose_policy_target ? policy_target : NULL;
}

void fleet_policy_frame_t::load_policy()
{
	const player_t::fleet_policy_t *saved = player->find_fleet_policy(policy_nr,
		policy_type != NULL ? policy_type->get_name() : "");
	if (saved == NULL)
	{
		saved = player->find_fleet_policy(policy_nr, "");
	}
	const player_t::fleet_policy_t default_policy;
	const player_t::fleet_policy_t &policy = saved != NULL ? *saved : default_policy;
	switch (policy_nr)
	{
	case 2:
	{
		const uint8 mode = policy.mode <= (uint8)player_t::fleet_policy_t::mode_automatic
			? policy.mode : (uint8)player_t::fleet_policy_t::mode_off;
		bt_mode_off.pressed = mode == player_t::fleet_policy_t::mode_off;
		bt_mode_advise.pressed = mode == player_t::fleet_policy_t::mode_advise;
		bt_mode_draft.pressed = mode == player_t::fleet_policy_t::mode_draft;
		bt_mode_automatic.pressed = mode == player_t::fleet_policy_t::mode_automatic;
		bt_type_months.pressed = policy.retirement_type_months_enabled != 0;
		ni_type_months.set_value(policy.retirement_type_months);
		bt_maintenance.pressed = policy.service_maintenance != 0;
		bt_overhaul.pressed = policy.service_overhaul != 0;
		bt_service_any.pressed = policy.service_any != 0;
		bt_service_all.pressed = policy.service_any == 0;
		bt_availability.pressed = policy.condition_availability != 0;
		ni_availability.set_value(policy.availability_threshold);
		bt_mileage.pressed = policy.condition_mileage != 0;
		ni_mileage.set_value(policy.mileage_threshold);
		bt_condition_any.pressed = policy.condition_any != 0;
		bt_condition_all.pressed = policy.condition_any == 0;
		bt_retire_replace.pressed = policy.retirement_action == player_t::fleet_policy_t::action_replace;
		bt_retire_depot.pressed = policy.retirement_action != player_t::fleet_policy_t::action_replace;
		bt_confirm_automatic.pressed = policy.automatic_confirmed != 0;
		break;
	}
	case 3:
	{
		const uint8 option = policy.overhaul_option <= (uint8)player_t::fleet_policy_t::overhaul_best_value
			? policy.overhaul_option : (uint8)player_t::fleet_policy_t::overhaul_prefer;
		bt_overhaul_always.pressed = option == player_t::fleet_policy_t::overhaul_prefer;
		bt_overhaul_upgrade.pressed = option == player_t::fleet_policy_t::overhaul_upgrade;
		bt_overhaul_replace_costly.pressed = option == player_t::fleet_policy_t::overhaul_replace_if_costly;
		bt_overhaul_best_value.pressed = option == player_t::fleet_policy_t::overhaul_best_value;
		bt_apply_automatic.pressed = policy.mode == player_t::fleet_policy_t::mode_automatic;
		break;
	}
	}
	policy_target = policy.target_type_name[0] != 0
		? vehicle_builder_t::get_info(policy.target_type_name) : NULL;
	if (policy_target != NULL)
	{
		sel_target.set_type(policy_target);
	}
	else
	{
		sel_target.set_empty("No type selected");
	}
}

uint8 fleet_policy_frame_t::selected_mode()
{
	switch (policy_nr)
	{
	case 3:
		return bt_apply_automatic.pressed ? player_t::fleet_policy_t::mode_automatic : player_t::fleet_policy_t::mode_off;
	case 2:
	default:
		if (bt_mode_advise.pressed)
		{
			return player_t::fleet_policy_t::mode_advise;
		}
		if (bt_mode_draft.pressed)
		{
			return player_t::fleet_policy_t::mode_draft;
		}
		if (bt_mode_automatic.pressed)
		{
			return player_t::fleet_policy_t::mode_automatic;
		}
		return player_t::fleet_policy_t::mode_off;
	}
}

uint8 fleet_policy_frame_t::selected_retirement_action()
{
	return bt_retire_depot.pressed
		? player_t::fleet_policy_t::action_retire : player_t::fleet_policy_t::action_replace;
}

uint8 fleet_policy_frame_t::selected_overhaul_option()
{
	if (bt_overhaul_upgrade.pressed)
	{
		return player_t::fleet_policy_t::overhaul_upgrade;
	}
	if (bt_overhaul_replace_costly.pressed)
	{
		return player_t::fleet_policy_t::overhaul_replace_if_costly;
	}
	if (bt_overhaul_best_value.pressed)
	{
		return player_t::fleet_policy_t::overhaul_best_value;
	}
	return player_t::fleet_policy_t::overhaul_prefer;
}

bool fleet_policy_frame_t::has_condition()
{
	return bt_type_months.pressed  ||  bt_maintenance.pressed  ||  bt_overhaul.pressed
		||  bt_availability.pressed  ||  bt_mileage.pressed;
}

bool fleet_policy_frame_t::needs_replacement_type()
{
	if (policy_nr == 2)
	{
		return selected_retirement_action() == player_t::fleet_policy_t::action_replace;
	}
	if (policy_nr == 3)
	{
		const uint8 option = selected_overhaul_option();
		return option == player_t::fleet_policy_t::overhaul_replace_if_costly
			||  option == player_t::fleet_policy_t::overhaul_best_value;
	}
	return false;
}

void fleet_policy_frame_t::collect_policy(player_t::fleet_policy_t &policy)
{
	policy.mode = selected_mode();
	switch (policy_nr)
	{
	case 2:
		policy.retirement_type_months_enabled = bt_type_months.pressed;
		policy.retirement_type_months = ni_type_months.get_value();
		policy.service_maintenance = bt_maintenance.pressed;
		policy.service_overhaul = bt_overhaul.pressed;
		policy.service_any = bt_service_any.pressed;
		policy.condition_availability = bt_availability.pressed;
		policy.availability_threshold = ni_availability.get_value();
		policy.condition_mileage = bt_mileage.pressed;
		policy.mileage_threshold = ni_mileage.get_value();
		policy.condition_any = bt_condition_any.pressed;
		policy.retirement_action = selected_retirement_action();
		policy.automatic_confirmed = bt_confirm_automatic.pressed;
		break;
	case 3:
		policy.overhaul_option = selected_overhaul_option();
		policy.automatic_confirmed = bt_apply_automatic.pressed;
		break;
	}

	if (needs_replacement_type()  &&  policy_target != NULL)
	{
		strncpy(policy.target_type_name, policy_target->get_name(), lengthof(policy.target_type_name) - 1);
		policy.target_type_name[lengthof(policy.target_type_name) - 1] = 0;
	}
}

bool fleet_policy_frame_t::set_row_visible(gui_aligned_container_t *row, bool visible)
{
	if (row != NULL  &&  row->is_visible() != visible)
	{
		row->set_visible(visible);
		return true;
	}
	return false;
}

void fleet_policy_frame_t::refresh_ui()
{
	if (policy_nr == 2)
	{
		set_row_visible(replacement_row, selected_retirement_action() == player_t::fleet_policy_t::action_replace);
		set_row_visible(automatic_row, selected_mode() == player_t::fleet_policy_t::mode_automatic);
		set_row_visible(service_match_row, bt_maintenance.pressed  &&  bt_overhaul.pressed);
		set_row_visible(condition_match_row, bt_availability.pressed  &&  bt_mileage.pressed);
	}
	else if (policy_nr == 3)
	{
		const uint8 option = selected_overhaul_option();
		set_row_visible(replacement_row, option == player_t::fleet_policy_t::overhaul_replace_if_costly
			||  option == player_t::fleet_policy_t::overhaul_best_value);
	}
	update_summary();
	reset_min_windowsize();
}

void fleet_policy_frame_t::update_summary()
{
	summary_buf.clear();
	mode_hint_buf.clear();

	switch (policy_nr)
	{
	case 2:
	{
		if (!has_condition())
		{
			summary_buf.append(translator::translate(
				"No condition is enabled. Enable at least one condition before\n"
				"saving this policy.\n"));
		}
		else
		{
			summary_buf.append(translator::translate("A Consist is affected when one of its vehicles matches:\n"));
			if (bt_type_months.pressed)
			{
				summary_buf.printf(translator::translate("  - the type is within %u months of its retirement date\n"),
					ni_type_months.get_value());
			}
			if (bt_maintenance.pressed  ||  bt_overhaul.pressed)
			{
				if (bt_maintenance.pressed  &&  bt_overhaul.pressed)
				{
					summary_buf.append(bt_service_any.pressed
						? translator::translate("  - routine maintenance or an overhaul is due\n")
						: translator::translate("  - routine maintenance and an overhaul are both due\n"));
				}
				else
				{
					summary_buf.append(bt_maintenance.pressed
						? translator::translate("  - routine maintenance is due\n")
						: translator::translate("  - an overhaul is due\n"));
				}
			}
			if (bt_availability.pressed  &&  bt_mileage.pressed)
			{
				if (bt_condition_any.pressed)
				{
					summary_buf.printf(translator::translate("  - availability is below %u%% or mileage is above %u km\n"),
						ni_availability.get_value(), ni_mileage.get_value());
				}
				else
				{
					summary_buf.printf(translator::translate("  - availability is below %u%% and mileage is above %u km\n"),
						ni_availability.get_value(), ni_mileage.get_value());
				}
			}
			else if (bt_availability.pressed)
			{
				summary_buf.printf(translator::translate("  - availability is below %u%%\n"), ni_availability.get_value());
			}
			else if (bt_mileage.pressed)
			{
				summary_buf.printf(translator::translate("  - mileage is above %u km\n"), ni_mileage.get_value());
			}
		}

		if (selected_retirement_action() == player_t::fleet_policy_t::action_replace)
		{
			if (policy_target != NULL)
			{
				summary_buf.printf(translator::translate(
					"Action: replace the Consist's vehicles with %s when it next\n"
					"enters a depot for maintenance.\n"),
					translator::translate(policy_target->get_name()));
			}
			else
			{
				summary_buf.append(translator::translate(
					"Action: choose a replacement vehicle type before saving.\n"));
			}
		}
		else
		{
			summary_buf.append(translator::translate(
				"Action: send the Consist to a depot and stop it loading so that\n"
				"its vehicles can be retired, scrapped or sold.\n"));
		}

		switch (selected_mode())
		{
		case player_t::fleet_policy_t::mode_advise:
			mode_hint_buf.append(translator::translate(
				"Advise: Preview now reports the matching Consists. Nothing changes\n"
				"until you act on the report."));
			break;
		case player_t::fleet_policy_t::mode_draft:
			mode_hint_buf.append(translator::translate(
				"Draft: Preview now opens a plan of the matching Consists. Nothing\n"
				"changes until you confirm the plan."));
			break;
		case player_t::fleet_policy_t::mode_automatic:
			mode_hint_buf.append(translator::translate(
				"Automatic: the policy acts during the simulation without asking.\n"
				"Tick the confirmation below."));
			break;
		default:
			mode_hint_buf.append(translator::translate("Off: the policy does nothing."));
			break;
		}
		break;
	}

	case 3:
	{
		if (!bt_apply_automatic.pressed)
		{
			summary_buf.append(translator::translate("The policy is off. No recipe will be set.\n"));
			mode_hint_buf.append(translator::translate("The rule is off."));
		}
		else
		{
			mode_hint_buf.append(translator::translate("The rule runs automatically during the simulation."));
		}

		switch (selected_overhaul_option())
		{
		case player_t::fleet_policy_t::overhaul_upgrade:
			summary_buf.append(translator::translate(
				"When a vehicle is due for an overhaul, it is upgraded in place if\n"
				"its type has an upgrade. Otherwise it is overhauled normally."));
			break;
		case player_t::fleet_policy_t::overhaul_replace_if_costly:
		{
			if (policy_target != NULL)
			{
				summary_buf.printf(translator::translate(
					"When a vehicle is due for an overhaul, its overhaul cost is compared\n"
					"with its value. If the overhaul costs more, a replacement recipe for\n"
					"%s is set.\n"),
					translator::translate(policy_target->get_name()));
			}
			else
			{
				summary_buf.append(translator::translate(
					"When a vehicle is due for an overhaul, its overhaul cost is compared\n"
					"with its value. Choose a replacement vehicle type before saving."));
			}
			break;
		}
		case player_t::fleet_policy_t::overhaul_best_value:
		{
			if (policy_target != NULL)
			{
				summary_buf.printf(translator::translate(
					"When a vehicle is due for an overhaul, the overhaul cost, upgrade\n"
					"price and replacement cost for %s are compared. The cheapest\n"
					"recipe is set; if overhauling is cheapest, no recipe is set.\n"),
					translator::translate(policy_target->get_name()));
			}
			else
			{
				summary_buf.append(translator::translate(
					"When a vehicle is due for an overhaul, the overhaul cost, upgrade\n"
					"price and replacement cost are compared. Choose a replacement\n"
					"vehicle type before saving."));
			}
			break;
		}
		default:
			summary_buf.append(translator::translate(
				"When a vehicle is due for an overhaul, it is overhauled normally.\n"
				"No upgrade or replacement recipe is set."));
			break;
		}
		break;
	}
	}

	summary_text.recalc_size();
	mode_hint_text.recalc_size();
}

void fleet_policy_frame_t::show_warning(const char *text)
{
	create_win(new fleet_policy_warning_t(text), w_info, magic_none);
}

void fleet_policy_frame_t::evaluate()
{
	if (policy_nr != 2)
	{
		return;
	}
	if (!has_condition())
	{
		show_warning("Choose at least one condition before previewing this policy.");
		return;
	}
	if (selected_retirement_action() == player_t::fleet_policy_t::action_replace  &&  policy_target == NULL)
	{
		show_warning("Choose a replacement vehicle type before previewing this policy.");
		return;
	}
	const player_t::fleet_policy_t *saved = player->find_fleet_policy(policy_nr,
		policy_type != NULL ? policy_type->get_name() : "");
	if (saved == NULL)
	{
		saved = player->find_fleet_policy(policy_nr, "");
	}
	player_t::fleet_policy_t preview = saved != NULL ? *saved : player_t::fleet_policy_t();
	preview.policy_nr = policy_nr;
	if (policy_type != NULL)
	{
		strncpy(preview.type_name, policy_type->get_name(), lengthof(preview.type_name) - 1);
		preview.type_name[lengthof(preview.type_name) - 1] = 0;
	}
	collect_policy(preview);
	const fleet_plan_draft_t draft = evaluate_policy(player, preview, policy_nr);
	if (draft.convoys.empty())
	{
		cbuffer_t message;
		message.printf(translator::translate("%s matches no Consists."),
			translator::translate(player_t::fleet_policy_names[policy_nr]));
		create_win(new fleet_policy_advice_t(message, draft), w_info, magic_none);
		return;
	}
	if (preview.mode == player_t::fleet_policy_t::mode_draft)
	{
		create_win(new fleet_plan_frame_t(player, draft), w_info, magic_none);
		destroy_win(this);
		return;
	}
	cbuffer_t message;
	message.append(draft.reason);
	create_win(new fleet_policy_advice_t(message, draft), w_info, magic_none);
}

void fleet_policy_frame_t::apply()
{
	if (policy_nr == 2)
	{
		if (!has_condition())
		{
			show_warning("Choose at least one condition before saving this policy.");
			return;
		}
		if (selected_retirement_action() == player_t::fleet_policy_t::action_replace  &&  policy_target == NULL)
		{
			show_warning("Choose a replacement vehicle type before saving this policy.");
			return;
		}
		if (selected_mode() == player_t::fleet_policy_t::mode_automatic  &&  !bt_confirm_automatic.pressed)
		{
			show_warning("Automatic mode changes the world without asking. Tick the confirmation box, or choose another mode.");
			return;
		}
	}
	if (policy_nr == 3  &&  needs_replacement_type()  &&  policy_target == NULL)
	{
		show_warning("Choose a replacement vehicle type before saving this policy.");
		return;
	}

	const player_t::fleet_policy_t *saved = player->find_fleet_policy(policy_nr,
		policy_type != NULL ? policy_type->get_name() : "");
	if (saved == NULL)
	{
		saved = player->find_fleet_policy(policy_nr, "");
	}
	player_t::fleet_policy_t edited = saved != NULL ? *saved : player_t::fleet_policy_t();
	edited.policy_nr = policy_nr;
	if (policy_type != NULL)
	{
		strncpy(edited.type_name, policy_type->get_name(), lengthof(edited.type_name) - 1);
		edited.type_name[lengthof(edited.type_name) - 1] = 0;
	}
	collect_policy(edited);

	send_policy_action(player, policy_nr, edited, policy_target);
	destroy_win(this);
}

bool fleet_policy_frame_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component == &bt_cancel)
	{
		destroy_win(this);
		return true;
	}
	if (component == &bt_save)
	{
		apply();
		return true;
	}
	if (component == &bt_preview)
	{
		evaluate();
		return true;
	}
	if (component == sel_target.get_choose_button())
	{
		create_win(new fleet_picker_frame_t(
			new fleet_type_picker_model_t(this, fleet_purpose_policy_target,
				translator::translate("Choose a replacement vehicle type"), true, true, invalid_wt,
				true, policy_target != NULL ? policy_target->get_name() : NULL, "No type selected"),
			false), w_info, magic_none);
		return true;
	}
	button_t *const mode_buttons[4] = {
		&bt_mode_off, &bt_mode_advise, &bt_mode_draft, &bt_mode_automatic
	};
	for (uint8 i = 0; i < 4; i++)
	{
		if (component == mode_buttons[i])
		{
			set_exclusive_button(mode_buttons, 4, i);
			refresh_ui();
			return true;
		}
	}
	button_t *const retirement_buttons[2] = { &bt_retire_replace, &bt_retire_depot };
	for (uint8 i = 0; i < 2; i++)
	{
		if (component == retirement_buttons[i])
		{
			set_exclusive_button(retirement_buttons, 2, i);
			refresh_ui();
			return true;
		}
	}
	button_t *const service_buttons[2] = { &bt_service_any, &bt_service_all };
	for (uint8 i = 0; i < 2; i++)
	{
		if (component == service_buttons[i])
		{
			set_exclusive_button(service_buttons, 2, i);
			refresh_ui();
			return true;
		}
	}
	button_t *const condition_buttons[2] = { &bt_condition_any, &bt_condition_all };
	for (uint8 i = 0; i < 2; i++)
	{
		if (component == condition_buttons[i])
		{
			set_exclusive_button(condition_buttons, 2, i);
			refresh_ui();
			return true;
		}
	}
	button_t *const overhaul_buttons[4] = {
		&bt_overhaul_always, &bt_overhaul_upgrade, &bt_overhaul_replace_costly, &bt_overhaul_best_value
	};
	for (uint8 i = 0; i < 4; i++)
	{
		if (component == overhaul_buttons[i])
		{
			set_exclusive_button(overhaul_buttons, 4, i);
			refresh_ui();
			return true;
		}
	}
	if (component == &bt_type_months  ||  component == &bt_maintenance  ||  component == &bt_overhaul
		||  component == &bt_availability  ||  component == &bt_mileage
		||  component == &bt_apply_automatic  ||  component == &bt_confirm_automatic)
	{
		refresh_ui();
		return true;
	}
	return false;
}

fleet_policy_log_frame_t::fleet_policy_log_frame_t(player_t *player) :
	gui_frame_t(translator::translate("Policy log"), player)
{
	set_table_layout(1, 0);
	static const scr_coord_val widths[5] = { 70, 220, 360, 220, 80 };
	static const char *const titles[5] = { "Month", "Policy", "Reason", "Result", "Affected" };
	log_header.set_table_layout(5, 1);
	log_header.set_spacing(scr_size(0, 0));
	log_header.set_margin(scr_size(D_H_SPACE, 0), scr_size(D_H_SPACE + D_SCROLLBAR_WIDTH, 0));
	log_header.set_shrink_to_min(true);
	for (uint8 i = 0; i < 5; i++)
	{
		gui_table_header_t *header = log_header.new_component<gui_table_header_t>(
			titles[i], SYSCOL_TH_BACKGROUND_LEFT, gui_label_t::left);
		header->set_flexible(false, false);
		set_fleet_header_width(*header, widths[i]);
	}
	add_component(&log_header);
	log_list.set_skin_type(gui_scrolled_list_t::listskin);
	log_list.set_maximize(true);
	log_list.set_checkered(true);
	for (const player_t::policy_log_t &entry : player->get_policy_log())
	{
		fleet_row_t *row = new fleet_row_t(5);
		row->set_column_widths(widths, 5);
		char month[32], affected[32];
		snprintf(month, lengthof(month), "%i", entry.month);
		snprintf(affected, lengthof(affected), "%u", entry.affected);
		row->set_cell(0, month);
		row->set_cell(1, entry.policy_nr < player_t::fleet_policy_count
			? translator::translate(player_t::fleet_policy_names[entry.policy_nr]) : "");
		row->set_cell(2, entry.reason);
		row->set_cell(3, entry.result);
		row->set_cell(4, affected);
		log_list.take_component(row);
	}
	if (log_list.get_count() == 0)
	{
		fleet_row_t *row = new fleet_row_t(1);
		row->set_cell(0, translator::translate("No policy runs recorded."));
		log_list.take_component(row);
	}
	log_list.sort(0);
	add_component(&log_list);
	bt_close.init(button_t::roundbox, "Close");
	bt_close.add_listener(this);
	add_component(&bt_close);
	reset_min_windowsize();
	set_windowsize(scr_size(max(get_min_windowsize().w, (scr_coord_val)1050),
		max(get_min_windowsize().h, (scr_coord_val)500)));
}

bool fleet_policy_log_frame_t::action_triggered(gui_action_creator_t *component, value_t)
{
	if (component == &bt_close)
	{
		destroy_win(this);
		return true;
	}
	return false;
}
