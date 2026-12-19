/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_FLEET_MANAGEMENT_FRAME_H
#define GUI_FLEET_MANAGEMENT_FRAME_H


#include "simwin.h"
#include "gui_frame.h"
#include "components/action_listener.h"
#include "components/gui_aligned_container.h"
#include "components/gui_button.h"
#include "components/gui_colorbox.h"
#include "components/gui_combobox.h"
#include "components/gui_convoy_assembler.h"
#include "components/gui_image.h"
#include "components/gui_label.h"
#include "components/gui_line_lettercode.h"
#include "components/gui_numberinput.h"
#include "components/gui_scrolled_list.h"
#include "components/gui_tab_panel.h"
#include "components/gui_table.h"
#include "components/gui_textarea.h"
#include "components/gui_textinput.h"
#include "components/gui_waytype_tab_panel.h"
#include "messagebox.h"

#include "../linehandle_t.h"
#include "../player/simplay.h"
#include "../simconvoi.h"
#include "../simtypes.h"
#include "../tpl/vector_tpl.h"
#include "../utils/cbuffer_t.h"

class vehicle_desc_t;
class vehicle_t;
class depot_t;
class loadsave_t;

/**
 * One row in a Fleet Management table. The row owns its text buffers, because
 * the labels keep pointers to them. Rows are rebuilt on refresh, so a row
 * never keeps a vehicle pointer across refreshes.
 */
class fleet_row_t : public gui_aligned_container_t, public gui_scrolled_list_t::scrollitem_t

{
	enum { max_columns = 16 };
	gui_label_buf_t labels[max_columns];
	cbuffer_t cell_tooltips[max_columns];
	cbuffer_t sort_text;
	uint8 column_count;
	const scr_coord_val *custom_widths = NULL;
	uint8 custom_count = 0;
	// Width that each cell's full text needs, image included. Unlike the
	// labels' minimum size, this stays the natural text width even when the
	// column has a smaller fixed width, so the picker can detect clipping.
	scr_coord_val natural_widths[max_columns] = {};

public:
	fleet_row_t(uint8 columns);

	void set_cell(uint8 column, const char *value, PIXVAL color = SYSCOL_TEXT);
	void set_cell(uint8 column, sint64 value, PIXVAL color = SYSCOL_TEXT);
	// Attach a tooltip to an existing cell. The row copies the text, so a
	// caller may pass a local buffer.
	void set_cell_tooltip(uint8 column, const char *text)
	{
		if (column < column_count)
		{
			cell_tooltips[column].clear();
			cell_tooltips[column].append(text);
			labels[column].set_tooltip(cell_tooltips[column].get_str());
		}
	}

	// Width that this cell's full text needs, image included, regardless of
	// the column's fixed width. The picker compares it with the column width
	// to decide whether the column must grow.
	scr_coord_val get_natural_cell_width(uint8 column) const
	{
		return column < column_count ? natural_widths[column] : 0;
	}

	// Use one shared width array for the columns of a table, so that its
	// header row and its data rows line up. The Fleet tab and every other tab
	// with a fixed column geometry use it. The scrolled list already supplies
	// the left margin, so the row itself has none, and the columns have no
	// spacing so that every column starts at the same offset as the header
	// cell above it.
	void set_column_widths(const scr_coord_val *widths, uint8 count) { custom_widths = widths; custom_count = min(count, (uint8)max_columns); set_margin(scr_size(0, D_V_SPACE), scr_size(0, 0)); set_spacing(scr_size(0, 0)); }

	// Build the first Fleet tab column as the type's side-view image followed
	// by its name. The image is omitted when the pakset has none.
	void set_name_cell(const char *name, image_id img, uint8 owner);

	// Build the first Fleet tab column as the type's side-view image alone.
	// The name is not drawn; it becomes the tooltip of the image and of the
	// cell. The Fleet tab type list uses this because the column is too narrow
	// for both the image and a readable name. If the pakset has no image for
	// the type, the name is drawn instead so that the row is not blank.
	void set_icon_cell(const char *name, image_id img, uint8 owner);

	// Build any column as a vehicle type's side-view image followed by its
	// name, the same cell that set_name_cell builds for the first column. A
	// table that names a vehicle type in more than one column uses this so
	// that every type reference carries its image. Call the cells in column
	// order: a cell with an image adds one nested table in place of one label.
	void set_image_cell(uint8 column, const char *name, image_id img, uint8 owner);

	char const* get_text() const OVERRIDE { return sort_text.get_str(); }
	// A list row is itself the focusable item, not a container of focusable
	// children. gui_container_t::is_focusable() reports whether any child can
	// take focus; the row's children are labels, which cannot, so that
	// implementation reports false and gui_scrolled_list_t never records the
	// row as selected. Use the focusable flag that gui_scrolled_list_t sets on
	// a list row instead. A disabled row cannot take focus.
	bool is_focusable() OVERRIDE { return !disabled  &&  gui_component_t::is_focusable(); }
	gui_component_t *get_focus() OVERRIDE { return is_visible() ? this : NULL; }
	void draw(scr_coord pos) OVERRIDE;

	void set_checked(bool yesno) { checked = yesno; }
	bool is_checked() const { return checked; }
	void set_disabled(bool yesno);
	bool is_disabled() const { return disabled; }

	// Set for a Fleet Type row so that selecting a translated name resolves
	// the descriptor without a name lookup.
	const vehicle_desc_t *desc = NULL;
	// Set for a line row in the policy line-scope dialogue.
	uint16 line_id = 0;

private:
	// Shared implementation of set_name_cell(), set_icon_cell() and
	// set_image_cell().
	void add_image_label_cell(uint8 column, const char *name, image_id img, uint8 owner, bool sort_key, bool show_text);
	// Text shown as the tooltip anywhere over the row. set_icon_cell() sets
	// it so that the type name remains available when the type cell shows
	// only the image. The key is the row's vehicle descriptor, which survives
	// the row rebuilds that happen on every window refresh; using the row
	// object itself as the key would restart the tooltip delay each time.
	const char *row_tooltip = NULL;
	const void *row_tooltip_key = NULL;
	// Persistent highlight used by the policy line-scope dialogue, where
	// several rows are selected at once.
	bool checked = false;
	// Greyed out and not selectable. Used by a picker's empty placeholder row
	// and by candidate rows that the picker's filter criterion rejects while
	// Show all is off.
	bool disabled = false;
};


/** The player-owned object classes that a fleet picker can choose. */
enum fleet_picker_kind_t
{
	fleet_picker_vehicle_type,
	fleet_picker_consist,
	fleet_picker_line,
	fleet_picker_depot
};


/**
 * The purpose for which a picker window was opened. A host can use one picker
 * class for several fields and tells them apart by this value.
 */
enum fleet_picker_purpose_t
{
	fleet_purpose_none = 0,
	fleet_purpose_scope_line,
	fleet_purpose_scope_consist,
	fleet_purpose_plan_line,
	fleet_purpose_plan_source_type,
	fleet_purpose_plan_target_type,
	fleet_purpose_plan_depot,
	fleet_purpose_plan_recipient,
	fleet_purpose_policy_target,
	fleet_purpose_policy_lines,
	fleet_purpose_action_line,
	fleet_purpose_action_depot,
	fleet_purpose_action_recipient
};


/**
 * A predicate that decides which lines a picker treats as applicable while
 * its Show all control is off. Rejected lines stay listed but are greyed out
 * and cannot be chosen. Each caller supplies its own criterion: the Replace
 * window accepts the lines that its replacement affects, the action window
 * accepts the lines whose Consists contain the action's vehicle type, and the
 * policy line scope accepts the lines that contain the policy's vehicle type.
 */
class fleet_line_filter_t
{
public:
	virtual ~fleet_line_filter_t() {}
	virtual bool is_active() const = 0;
	virtual bool accepts(linehandle_t line) const = 0;
};


/** The same predicate interface for Consist pickers. */
class fleet_consist_filter_t
{
public:
	virtual ~fleet_consist_filter_t() {}
	virtual bool is_active() const = 0;
	virtual bool accepts(convoihandle_t cnv) const = 0;
};


/**
 * Host of a fleet picker window. A picker reports the chosen object through
 * the matching method, together with the purpose that the host supplied when
 * it opened the picker. The default methods ignore a choice, so a host only
 * implements the object classes that its windows use.
 */
class fleet_picker_host_t
{
public:
	virtual ~fleet_picker_host_t() {}

	virtual player_t *get_picker_player() const = 0;
	virtual uint32 get_picker_instance_id() const = 0;

	virtual void picker_vehicle_type_chosen(const vehicle_desc_t *, sint32) {}
	virtual void picker_consist_chosen(convoihandle_t, sint32) {}
	virtual void picker_depot_chosen(depot_t *, sint32) {}
	// Lines are reported as a set because one line picker serves both
	// single-line and multiple-line choices. all_lines means the picker's
	// All lines row was chosen.
	virtual void picker_lines_chosen(const vector_tpl<linehandle_t> &, bool, sint32) {}

	// The current choice for one field, which the picker marks and selects.
	virtual const vehicle_desc_t *picker_current_type(sint32) const { return NULL; }
	virtual convoihandle_t picker_current_consist(sint32) const { return convoihandle_t(); }
	virtual depot_t *picker_current_depot(sint32) const { return NULL; }
	virtual void picker_current_lines(sint32, vector_tpl<linehandle_t> &, bool &) const {}
};


/**
 * Everything that a fleet picker needs to know about the object class that it
 * is choosing. There is one picker frame class; a model supplies the columns,
 * the candidate rows, the current selection, the filter criterion and the
 * report back to the host. The four models in gui/fleet_management_frame.cc
 * cover vehicle types, Consists, lines and depots.
 */
class fleet_picker_model_t
{
public:
	virtual ~fleet_picker_model_t() {}

	virtual player_t *get_player() const = 0;
	virtual const char *get_title() const = 0;
	virtual const char *get_choose_text() const { return "Choose"; }
	virtual uint8 get_column_count() const = 0;
	virtual const char *get_column_title(uint8 column) const = 0;
	virtual scr_coord_val get_column_width(uint8 column) const = 0;
	virtual scr_coord_val get_minimum_width() const = 0;

	// Show the Show all control when the model has a filter criterion.
	virtual bool has_filter() const { return false; }
	virtual const char *get_filter_tooltip() const { return "Tick to make every candidate selectable. Clear to allow only the applicable candidates; the others stay listed but are greyed out."; }
	// Show the waytype tab strip above the list.
	virtual bool has_waytype_tabs() const { return false; }
	// False when the host window that receives the choice has closed.
	virtual bool is_host_live() const { return true; }

	// Collect and sort the candidates for the current Show all state and
	// active waytype (invalid_wt when the picker has no waytype tabs).
	// A model with a filter criterion keeps every candidate listed while
	// Show all is off and greys the rejected rows out instead of hiding
	// them; the waytype tabs, where present, still restrict the list.
	virtual void collect_candidates(bool show_all, waytype_t active_waytype) = 0;
	virtual void sort_candidates(uint8 column, bool reverse) = 0;
	// Fill one row per candidate and set each row's selected flag for the
	// current choice. The picker supplies the shared column widths.
	virtual void fill_rows(gui_scrolled_list_t &list, const scr_coord_val *widths) = 0;
	// Append one identity value per listed row, in the same order as
	// fill_rows(). The picker keeps the chosen rows' identities across a
	// list rebuild and restores the selection from them, so choices that
	// the player has not yet confirmed survive Show all, waytype-tab and
	// sort changes. Special rows use small constants (0, or 0 and 1);
	// candidate keys must not collide with those constants.
	virtual void append_row_keys(vector_tpl<uint64> &keys) const = 0;
	// Report the selected row indices in the order that the list displays.
	virtual void report(const vector_tpl<sint32> &selection) = 0;
};


/**
 * The fleet picker's candidate list. gui_scrolled_list_t inherits a maximum
 * size equal to its row content: fixed-height rows give the list no spare
 * height, so the table layout cannot enlarge it. Reporting an unlimited
 * maximum lets the list take all the height the window has above its fixed
 * controls, and take more when the window is resized.
 */
class fleet_picker_list_t : public gui_scrolled_list_t
{
public:
	scr_size get_max_size() const OVERRIDE { return scr_size::inf; }
};


/**
 * The one fleet picker window. It owns the fixed column header, the optional
 * Show all control, the optional waytype tab strip, the selectable list and
 * the Choose and Cancel buttons. Multi-select is a parameter: when it is true
 * the list accepts Ctrl+click and Shift+click and reports every selected row;
 * when it is false a plain click selects one row and reports that row.
 *
 * The picker never dereferences a dead host: the model answers
 * is_host_live() from the liveness record that the host registered when it
 * opened the picker.
 */
class fleet_picker_frame_t : public gui_frame_t, protected action_listener_t
{
	fleet_picker_model_t *model;
	gui_aligned_container_t list_page;
	gui_waytype_tab_panel_t waytype_tabs;
	fleet_picker_list_t list;
	gui_aligned_container_t header;
	button_t bt_show_all, bt_choose, bt_cancel;
	table_sort_button_t sort_headers[6];
	scr_coord_val column_widths[6];
	uint8 column_count = 0;
	sint8 sort_column = -1;
	bool sort_reverse = false;
	bool show_all = false;
	bool filter_available = false;
	bool multi_select = false;
	bool use_waytype_tabs = false;
	// Window size produced by the last refit_size(). While the window still
	// has this size, the player has not resized it and a list rebuild refits
	// it to the content; once the player resizes it, the chosen size is kept.
	scr_coord_val fitted_width = 0;
	scr_coord_val fitted_height = 0;
	// False until the first draw. create_win() enlarges a window without a
	// stored size to the default window size after the constructor's fit, so
	// the first draw fits again from the content and records that baseline.
	bool shown = false;

	void update_sort_headers();
	void refresh_list();
	void refit_size();

public:
	fleet_picker_frame_t(fleet_picker_model_t *model, bool multi_select);
	~fleet_picker_frame_t();

	uint32 get_geometry_id() const OVERRIDE { return gui_geom_fleet_picker; }
	void draw(scr_coord pos, scr_size size) OVERRIDE;
	bool action_triggered(gui_action_creator_t *, value_t) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "fleet_management.txt"; }
};


/**
 * The home-depot cell text of a Consist row: the depot's name and map
 * coordinates, or the translated "Not set" when the Consist records no home
 * depot. Every picker that lists Consists uses this function, so the same
 * value appears wherever a Consist is chosen.
 */
void fleet_consist_home_depot_text(convoihandle_t cnv, char *buf, size_t size);


/**
 * One selected player-owned object in a fleet dialogue: a vehicle type or
 * consist shows its image, a line shows its letter-code plate and a depot
 * shows the depot glyph, followed by the object's name and a button that
 * opens the matching picker. The frame owns the component; the button text
 * names the object class that the picker chooses.
 *
 * The horizontal form is image, name and button in one row. The stacked form
 * puts the image above the name and the button below both, for a form whose
 * selected object needs a whole block of its own; choose_text replaces the
 * default button text in either form.
 */
class fleet_selector_t : public gui_aligned_container_t
{
	fleet_picker_kind_t kind;
	gui_aligned_container_t glyphs;
	gui_image_t image;
	gui_line_lettercode_t line_code;
	gui_depotbox_t depot_box;
	gui_label_buf_t name;
	cbuffer_t name_tooltip;
	button_t bt_choose;

	void set_name_text(const char *text);
	void set_empty_text(const char *text);

public:
	fleet_selector_t(fleet_picker_kind_t kind, uint8 player_nr, const char *empty_text,
		bool stacked = false, const char *choose_text = NULL);

	void add_listener(action_listener_t *listener) { bt_choose.add_listener(listener); }
	gui_action_creator_t *get_choose_button() { return &bt_choose; }

	void set_type(const vehicle_desc_t *desc);
	void set_consist(convoihandle_t cnv);
	void set_line(linehandle_t line);
	void set_lines(const vector_tpl<linehandle_t> &lines, bool all_lines, const char *all_text);
	void set_depot(depot_t *depot);
	void set_empty(const char *text) { set_empty_text(text); }
	void set_enabled(bool yesno) { bt_choose.enable(yesno); }
	void set_tooltip(const char *text) { bt_choose.set_tooltip(text); }
};

/** Selectors and options for one synchronised fleet action. */
struct fleet_action_settings_t
{
	const vehicle_desc_t *source = NULL;
	const vehicle_desc_t *target = NULL;
	uint16 line_id = 0;
	vector_tpl<uint16> line_ids; // Action window line scope; empty means all lines.
	koord3d depot_pos = koord3d::invalid;
	uint8 flags = 0;
	uint8 timing = 2; // replace_data_t::on_maintenance
	uint16 recipient_line = 0;
	uint32 convoy_id = 0; // Restricts a plan row to one Consist.
	char extra[64] = { 0 }; // Policy settings, used by action 11.
	char composition[512] = { 0 }; // Semicolon-separated vehicle names, action 12.
	char policy_type[256] = { 0 }; // Vehicle-type scope of a policy, action 11. Empty means every type.
	char policy_lines[2048] = { 0 }; // Comma-separated line ids of a policy, action 11. Empty means every line.
	uint8 policy_all_lines = 1; // A policy with this set applies to every line.
};

/** A plan drafted by a policy for the player to review. It is client-local UI state. */
struct fleet_plan_draft_t
{
	vector_tpl<convoihandle_t> convoys;
	const vehicle_desc_t *source = NULL;
	const vehicle_desc_t *target = NULL;
	uint8 row_action = 0;
	char reason[256] = { 0 };
};

/** Sends one Fleet Management action through the synchronised tool system. */
void send_fleet_action(player_t *player, uint8 action, const fleet_action_settings_t &settings);

/** Advice from a policy, with a button that opens the drafted plan for review. */
class fleet_policy_advice_t : public news_window, private action_listener_t
{
	button_t bt_review;
	fleet_plan_draft_t draft;

public:
	fleet_policy_advice_t(const char *text, const fleet_plan_draft_t &draft);
	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
};

/**
 * Opens the graphical Fleet Substitution dialogue with a preset. This is the
 * entry point used by the Consist information and Line Management windows in
 * place of the old replacement window.
 */
void open_fleet_substitution(player_t *player, const vehicle_desc_t *source, uint32 convoy_id, uint16 line_id);

/** Opens the line-scope picker for one policy and vehicle type. */
void open_fleet_policy_scope(player_t *player, uint8 policy_nr, const vehicle_desc_t *policy_type);

/**
 * Horizontal scroll pane for a consist preview image strip. The base class
 * sizes itself to the image list alone, so the horizontal scrollbar would be
 * drawn over the bottom row of the images, the vehicle bars. This pane adds
 * the scrollbar height below the images, so the scrollbar has its own row
 * and a strip keeps the same height whether or not it scrolls.
 */
class fleet_consist_strip_scrollpane_t : public gui_scrollpane_t
{
public:
	fleet_consist_strip_scrollpane_t(gui_component_t *comp) : gui_scrollpane_t(comp, true, false) {}

	scr_size get_min_size() const OVERRIDE
	{
		scr_size size = gui_scrollpane_t::get_min_size();
		size.h += D_SCROLLBAR_HEIGHT;
		return size;
	}
	scr_size get_max_size() const OVERRIDE
	{
		scr_size size = gui_scrollpane_t::get_max_size();
		size.h += D_SCROLLBAR_HEIGHT;
		return size;
	}
};

/**
 * Confirmation dialogue for one Fleet Management action. It states what
 * changes, how many objects are affected, the cost and any warnings. The form
 * is built for the action: a Consist action has a line selector, Release to
 * pool adds receiving-depot and recipient-line selectors, Send to depot adds
 * Use home depot, and Upgrade where possible adds the timing, removal-disposal
 * and home-depot controls. The selectors use fleet_selector_t and
 * fleet_picker_frame_t with its line or depot model.
 */
class fleet_action_frame_t : public gui_frame_t, public fleet_picker_host_t, public fleet_line_filter_t, private action_listener_t
{
	player_t *player;
	uint8 action;
	fleet_action_settings_t settings;
	uint32 instance_id;

	vector_tpl<depot_t *> depots;
	vector_tpl<linehandle_t> action_lines;
	bool action_all_lines = true;
	linehandle_t action_recipient;
	depot_t *action_depot = NULL;

	fleet_selector_t sel_line, sel_depot, sel_recipient;
	button_t bt_timing_manual, bt_timing_maintenance, bt_timing_overhaul;
	button_t bt_disposal_retain, bt_disposal_sale, bt_disposal_scrap;
	button_t bt_home_depot;
	gui_label_buf_t lb_summary, lb_cost, lb_warnings;
	button_t bt_confirm, bt_cancel;

	void update_preview();
	void update_timing_buttons();
	void update_disposal_buttons();
	uint8 selected_timing();
	uint8 selected_flags();
	koord3d selected_depot();
	uint16 selected_recipient();
	bool line_matches(convoihandle_t cnv) const;

public:
	fleet_action_frame_t(player_t *player, uint8 action, const fleet_action_settings_t &settings);
	~fleet_action_frame_t();

	uint32 get_geometry_id() const OVERRIDE { return gui_geom_fleet_action; }
	player_t *get_picker_player() const OVERRIDE { return player; }
	uint32 get_picker_instance_id() const OVERRIDE { return instance_id; }
	void picker_lines_chosen(const vector_tpl<linehandle_t> &lines, bool all_lines, sint32 purpose) OVERRIDE;
	void picker_depot_chosen(depot_t *depot, sint32 purpose) OVERRIDE;
	bool is_active() const OVERRIDE;
	bool accepts(linehandle_t line) const OVERRIDE;
	void picker_current_lines(sint32 purpose, vector_tpl<linehandle_t> &lines, bool &all_lines) const OVERRIDE;
	depot_t *picker_current_depot(sint32 purpose) const OVERRIDE;

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "fleet_management.txt"; }
};

/**
 * Tab panel whose minimum size covers only the active page, for the Replace
 * window. Its two pages have very different heights: the Replace type page is
 * one control row and a hint, while the Replace composition page holds the
 * vehicle purchase list. A minimum covering both pages, as gui_tab_panel_t
 * computes, would leave the Replace type page's window mostly empty. The
 * frame refits its height on every tab change, so this minimum is always
 * recomputed for the page being shown.
 */
class fleet_replace_tab_panel_t : public gui_tab_panel_t
{
public:
	scr_size get_min_size() const OVERRIDE
	{
		const scr_size page = get_aktives_tab()->get_min_size();
		// The tab titles together are much narrower than either page, so the
		// page alone sets the width and only the tab row height is added.
		return scr_size(page.w, max(get_required_size().h, (scr_coord_val)(LINESPACE + D_V_SPACE)) + page.h);
	}
};

/**
 * The graphical Replace window, a single window. It shows the current consist
 * and the replacement consist side by side, each with its own counts, then
 * the mode tabs, the scope, the timing, the options, the cost, the warnings
 * and the action buttons. Replace type maps one source type to one target
 * type inside each consist and keeps the other vehicles; its replacement
 * preview is that mapping applied to the representative consist. Replace
 * composition replaces the whole consist: its tab hosts the vehicle purchase
 * list (gui_convoy_assembler_t) directly, the vehicle list is the window's
 * only unbounded scrolling region, and a click on a vehicle in the
 * Replacement consist strip removes it from the composition. The window
 * carries the scope, timing and transport options into the same synchronised
 * fleet tool command as the other fleet actions.
 */
class fleet_replace_frame_t : public gui_frame_t, public gui_convoy_assembler_host_t, public fleet_picker_host_t, public fleet_line_filter_t, public fleet_consist_filter_t, private action_listener_t
{
	player_t *player;
	fleet_action_settings_t settings;
	convoihandle_t source_cnv;
	uint32 instance_id = 0;
	uint16 traction_types = 0;
	waytype_t waytype = road_wt;
	bool way_electrified = true;

	vector_tpl<const vehicle_desc_t *> target_types;
	vector_tpl<linehandle_t> lines;

	// The replacement composition as edited on the Replace composition tab,
	// or preset from the entry point. Type mode derives its preview from the
	// source consist and the chosen target instead.
	vector_tpl<const vehicle_desc_t *> replacement_composition;
	// The type mapping shown in the replacement strip on the Replace type tab,
	// in strip order, so a hovered image can be resolved to its descriptor.
	vector_tpl<const vehicle_desc_t *> replacement_type_mapping;

	fleet_replace_tab_panel_t replace_tabs;
	gui_aligned_container_t page_type, page_composition;

	// The vehicle purchase list, hosted directly on the Replace composition
	// tab. It leaves out its own formation strip and counts because this
	// window's Replacement consist column shows them.
	gui_convoy_assembler_t convoy_assembler;

	// The same depot interface on the Replace type tab, in single-type mode.
	// A click on a vehicle chooses it as the replacement type.
	gui_convoy_assembler_t type_assembler;

	// The scope choices are mutually exclusive buttons rather than a
	// dropdown. The two named scopes each have a fleet_selector_t below the
	// button row: a line plate or Consist image, the name and a Choose button
	// that opens the shared line or Consist picker.
	enum scope_mode_t
	{
		scope_this_consist = 0,
		scope_current_line,
		scope_all_lines,
		scope_specific_line,
		scope_specific_consist
	};
	scope_mode_t scope_mode = scope_all_lines;
	linehandle_t scope_line;
	convoihandle_t scope_cnv;
	// The Consist whose composition the window shows while the scope names a
	// line. The specific-consist scope shows scope_cnv, and every other scope
	// shows source_cnv.
	convoihandle_t scope_line_cnv;

	button_t bt_scope_this, bt_scope_current_line, bt_scope_all, bt_scope_line, bt_scope_consist;
	fleet_selector_t sel_line, sel_consist;
	gui_label_buf_t lb_scope_choice;

	// The type tab replaces one type chosen from the Current consist strip.
	// The selection is the whole compulsory coupled set that contains the
	// clicked vehicle, highlighted in that strip.
	const vehicle_desc_t *selected_target = NULL;
	vector_tpl<uint8> selected_source_positions;
	gui_label_buf_t lb_type_selection_note;
	gui_label_buf_t lb_target_type;

	// The current consist preview: images, counts and tile bar, in that order.
	vector_tpl<gui_image_list_t::image_data_t*> current_convoi_pics;
	gui_image_list_t current_convoi;
	fleet_consist_strip_scrollpane_t scrollx_convoi;
	gui_label_buf_t lb_vehicle_count, lb_station_tiles;
	gui_tile_occupancybar_t current_tile_bar;

	// The side-by-side preview table and its replacement column. While the
	// replacement column has no images its contents are hidden, so it
	// collapses to zero width and the note spans both columns below the
	// current strip, which then uses the full window width.
	gui_aligned_container_t *preview_table = NULL;
	gui_aligned_container_t *current_column = NULL;
	gui_aligned_container_t *replace_column = NULL;
	gui_label_t *lb_replace_heading = NULL;

	// Replacement consist preview: images, counts, tile bar and the note that
	// replaces them while no replacement is chosen.
	vector_tpl<gui_image_list_t::image_data_t*> replace_convoi_pics;
	gui_image_list_t replace_convoi;
	fleet_consist_strip_scrollpane_t scrollx_replace;
	gui_label_buf_t lb_replace_count, lb_replace_tiles;
	gui_tile_occupancybar_t replace_tile_bar;
	gui_label_buf_t lb_replace_note;

	button_t bt_replace_type, bt_remove_type;
	button_t bt_when_immediate, bt_when_manual, bt_when_maintenance, bt_when_overhaul, bt_when_replenish;
	button_t bt_clear_composition, bt_reinstate_composition;
	button_t bt_disposal_retain, bt_disposal_sale, bt_disposal_scrap;
	button_t bt_buy_stock, bt_buy_new, bt_buy_second_hand;
	button_t bt_home_depot;
	gui_label_buf_t lb_home_depot;
	gui_label_buf_t lb_cost, lb_warnings;
	button_t bt_confirm, bt_cancel;
	cbuffer_t title_buf;

	// The content height the window was last fitted to. Zero until the first
	// fit. A window the player has resized keeps its height.
	scr_coord_val fitted_height = 0;

	void set_current_convoy();
	// Build one image strip with coupling colours and upgrade markers from a
	// descriptor list. Livery and reversal are copied from the consist at the
	// same position where its vehicle has the same descriptor.
	void build_convoi_pics(vector_tpl<gui_image_list_t::image_data_t*> &pics,
		const vector_tpl<const vehicle_desc_t*> &descs, convoihandle_t livery_source,
		const vector_tpl<uint8> *selected = NULL);
	// Rebuild the replacement preview images, counts and tile bar for the
	// active tab, or show the note that names what is missing.
	void update_replace_preview();
	// Write the replacement column's counts and tile bar from a descriptor
	// list and show the column's images and counts in place of its note.
	void set_replace_counts(const vector_tpl<const vehicle_desc_t*> &descs);
	// Hide the replacement column's images and counts and show the note,
	// translated once, naming what is missing.
	void show_replace_note(const char *note);
	// Copy the composition the arranger holds into this window's replacement
	// column. The arranger's own composition preview carries the liveries and
	// coupling colours, so its images are copied entry by entry rather than
	// rebuilt from the descriptors. While the composition is empty, the column
	// shows its note instead.
	void set_replacement_composition(const vector_tpl<const vehicle_desc_t*> *descs,
		const vector_tpl<gui_image_list_t::image_data_t*> *pics);
	void init_traction_types();
	void update_timing_buttons();
	void update_scope_hint();
	void update_scope_controls();
	void update_preview();
	// The Consist whose composition the window shows and edits: the chosen
	// specific Consist, or the representative Consist of the scope.
	convoihandle_t current_convoy() const;
	// The line of the Consist the window was opened with. Unbound when that
	// Consist has no line.
	linehandle_t current_line() const;
	// Build the recipe for the active tab from the current Consist, the
	// selected source type and the selected target type.
	vector_tpl<const vehicle_desc_t*> current_recipe(bool *changed = NULL);
	// Select the compulsory coupled set that contains the vehicle at `index`
	// in the Current consist strip and make its type the source type.
	void select_source_vehicle(uint8 index);
	// Rebuild selected_source_positions from settings.source in the given
	// Consist without changing the chosen source or target type.
	void select_source_positions_for_preview(convoihandle_t cnv);
	// Rebuild the target controls, the selection note and the target default
	// for the selected source type.
	void update_type_selection();
	void update_composition_buttons();
	void update_home_depot_label();
	// Disable the second-hand option and explain why when no matching listing
	// is available.
	void update_second_hand_availability();
	bool can_buy_second_hand(const vector_tpl<const vehicle_desc_t*> &recipe) const;
	uint8 selected_disposal();
	void set_disposal(uint8 disposal);
	// The height the window is fitted to: the active page's content minimum,
	// clamped to the usable screen height, the same rule as the depot window.
	// The active assembler's specification viewport is fitted to the screen
	// beforehand by fit_assembler_to_screen().
	scr_coord_val fitted_tab_height();
	// Fit the window height to its content unless the player has resized it.
	void refit_height();
	// Fit the specification viewport of one assembler into the height that the
	// window's fixed controls leave. Used for the composition assembler and
	// the type assembler, which share the same depot list and specification
	// pane.
	void fit_assembler_to_screen(gui_convoy_assembler_t &assembler);
	// Resolve the vehicle under the mouse in the two preview strips, mark it
	// in its strip, and feed it to the specification pane of the active page:
	// the composition assembler's pane or the type assembler's pane.
	// Called from draw() before the pages draw, so the pane shows the hovered
	// vehicle in the same frame.
	void update_hover_spec(scr_coord offset);
	uint8 selected_timing();
	uint8 selected_flags();
	uint16 selected_line();
	uint32 selected_convoy();
	bool type_mode() const { return replace_tabs.get_active_tab_index() == 0; }

public:
	fleet_replace_frame_t(player_t *player, uint8 initial_mode, const fleet_action_settings_t &settings);
	~fleet_replace_frame_t();

	uint32 get_geometry_id() const OVERRIDE { return gui_geom_fleet_replace; }
	player_t *get_player() const { return player; }
	uint32 get_instance_id() const { return instance_id; }
	player_t *get_picker_player() const OVERRIDE { return player; }
	uint32 get_picker_instance_id() const OVERRIDE { return instance_id; }
	void picker_lines_chosen(const vector_tpl<linehandle_t> &lines, bool all_lines, sint32 purpose) OVERRIDE;
	void picker_consist_chosen(convoihandle_t cnv, sint32 purpose) OVERRIDE;
	bool is_active() const OVERRIDE { return has_replacement_selection(); }
	bool accepts(linehandle_t line) const OVERRIDE { return replacement_affects_line(line); }
	bool accepts(convoihandle_t cnv) const OVERRIDE { return replacement_affects(cnv); }
	convoihandle_t picker_current_consist(sint32 purpose) const OVERRIDE;
	void picker_current_lines(sint32 purpose, vector_tpl<linehandle_t> &lines, bool &all_lines) const OVERRIDE;
	convoihandle_t get_convoy() const OVERRIDE { return current_convoy(); }
	uint16 get_traction_types() const OVERRIDE { return traction_types; }
	uint8 get_player_nr() const OVERRIDE { return player->get_player_nr(); }
	// Set the target type chosen in the Replace type tab's assembler.
	void set_target_type(const vehicle_desc_t *target);
	void single_type_selected(const vehicle_desc_t *target) OVERRIDE { set_target_type(target); }
	void set_scope_consist(convoihandle_t cnv);
	void set_scope_line(linehandle_t line);
	// True when the window holds a replacement that can affect a Consist. The
	// scope choosers use it to decide whether to filter their lists.
	bool has_replacement_selection() const;
	// True when the current replacement would change this Consist. The scope
	// choosers filter their lists with this and replacement_affects_line().
	bool replacement_affects(convoihandle_t cnv) const;
	bool replacement_affects_line(linehandle_t line) const;
	// Called by the arranger after every composition change.
	void update_data() OVERRIDE;
	bool show_composition_preview() const OVERRIDE { return false; }

	void set_windowsize(scr_size size) OVERRIDE;
	void draw(scr_coord pos, scr_size size) OVERRIDE;
	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "replace.txt"; }
};

/**
 * The two lists of the Consist plan window. The container accepts any width and
 * height, so the lists take the space that the window has above its fixed
 * controls and grow when the window is resized.
 */
class fleet_plan_lists_t : public gui_aligned_container_t
{
public:
	scr_size get_max_size() const OVERRIDE { return scr_size::inf; }
};

/**
 * The Consist plan table. A plan is an ordered list of steps; each step has a
 * source line, a source type, a target, a timing, a disposal for the vehicles
 * that a Replace row removes and one action per Consist. Confirming the table
 * sends one tool command per row, in display order.
 *
 * The window opens fleet_picker_frame_t with the line, vehicle-type or depot
 * fleet_picker_model_t for the long selections, so a picker reports a choice
 * through the picker_* methods and the set_step_* methods below. The step's
 * fixed choices are mutually exclusive button groups.
 */
class fleet_plan_frame_t : public gui_frame_t, public fleet_picker_host_t, private action_listener_t
{
	struct plan_row_t
	{
		convoihandle_t cnv;
		uint8 action = 0; // Replace, Cascade, Release to pool, Retire to depot, Keep.
	};

	struct plan_step_t
	{
		linehandle_t line;
		const vehicle_desc_t *source = NULL;
		const vehicle_desc_t *target = NULL;
		koord3d receiving_depot = koord3d::invalid;
		uint16 recipient_line = 0;
		uint8 timing = 2; // replace_data_t::on_maintenance
		// What a Replace row does with the vehicles it removes. A Cascade row
		// always retains them for the next step; simtool.cc fixes that.
		uint8 disposal = 2; // replace_data_t::disposal_scrap
		bool buy_new_vehicles = false; // Do not use matching depot stock.
		bool buy_second_hand = false; // Replace rows buy stock from another company first.
		bool detached = false;
		vector_tpl<plan_row_t> rows;
	};

	player_t *player;
	uint32 instance_id;
	vector_tpl<plan_step_t> steps;
	vector_tpl<linehandle_t> lines;
	vector_tpl<depot_t *> receiving_depots;

	gui_scrolled_list_t step_list, row_list;
	gui_aligned_container_t step_header, row_header;

	fleet_selector_t sel_line, sel_source, sel_target, sel_depot, sel_recipient;
	button_t bt_timing_manual, bt_timing_maintenance, bt_timing_overhaul;
	button_t bt_disposal_scrap, bt_disposal_retain, bt_disposal_sale;
	button_t bt_row_replace, bt_row_cascade, bt_row_release, bt_row_retire, bt_row_keep;
	button_t bt_buy_stock, bt_buy_new, bt_buy_second_hand;

	button_t bt_add_step, bt_remove_step, bt_move_up, bt_move_down;
	button_t bt_all_replace, bt_all_cascade, bt_all_release, bt_all_retire, bt_all_keep;
	button_t bt_confirm, bt_cancel;

	gui_label_buf_t lb_step_title, lb_flow, lb_flow_warning, lb_cost, lb_spec_title, lb_hint;
	gui_vehicle_spec_t spec;
	gui_vehicle_spec_scrollpane_t spec_scroll;

	sint8 selected_step = -1;
	sint8 selected_row = -1;
	// The descriptor and vehicle instance that spec currently describes, so
	// that the specification is rebuilt only when the selection changes.
	const vehicle_desc_t *spec_desc = NULL;
	const vehicle_t *spec_vehicle = NULL;

	void collect_depots(const plan_step_t &step, vector_tpl<depot_t*> &out) const;
	// Fill one step's rows from the player's Consists that match the step's
	// line and source type. Actions of Consists that are already rows are kept.
	void fill_step_rows(plan_step_t &step);
	// A Cascade row needs a later step. Convert one to Replace when its step
	// has become the last step, and clamp an unknown action.
	void normalize_actions();
	void check_flows();
	void rebuild_lists();
	void rebuild_step_rows();
	void rebuild_row_rows();
	// Write the step editor controls from the selected step: chooser button
	// texts and images, timing and disposal selections, and the enabled state
	// of every control that depends on the selection.
	void refresh_editor();
	void refresh_spec();
	void update_preview();
	void confirm_plan();
	void set_all_rows(uint8 action);
	const char *line_name(uint16 id) const;

public:
	fleet_plan_frame_t(player_t *player, const vehicle_desc_t *source, uint16 line_id);
	fleet_plan_frame_t(player_t *player, const fleet_plan_draft_t &draft);
	~fleet_plan_frame_t();

	uint32 get_geometry_id() const OVERRIDE { return gui_geom_fleet_plan; }
	player_t *get_player() const { return player; }
	uint32 get_instance_id() const { return instance_id; }
	player_t *get_picker_player() const OVERRIDE { return player; }
	uint32 get_picker_instance_id() const OVERRIDE { return instance_id; }
	void picker_lines_chosen(const vector_tpl<linehandle_t> &lines, bool all_lines, sint32 purpose) OVERRIDE;
	void picker_vehicle_type_chosen(const vehicle_desc_t *desc, sint32 purpose) OVERRIDE;
	void picker_depot_chosen(depot_t *depot, sint32 purpose) OVERRIDE;
	void picker_current_lines(sint32 purpose, vector_tpl<linehandle_t> &lines, bool &all_lines) const OVERRIDE;
	const vehicle_desc_t *picker_current_type(sint32 purpose) const OVERRIDE;
	depot_t *picker_current_depot(sint32 purpose) const OVERRIDE;

	// Choices reported by the chooser windows for the selected step.
	void set_step_line(linehandle_t line);
	void set_step_source(const vehicle_desc_t *source);
	void set_step_target(const vehicle_desc_t *target);
	void set_step_depot(koord3d depot);
	void set_step_recipient(uint16 line_id);

	// The selected step's current choices, for a chooser to mark its row.
	linehandle_t get_step_line() const;
	const vehicle_desc_t *get_step_source() const;
	const vehicle_desc_t *get_step_target() const;
	koord3d get_step_depot() const;
	uint16 get_step_recipient() const;
	bool step_is_last() const;
	// Candidate lists for the chooser windows.
	void get_source_type_choices(vector_tpl<const vehicle_desc_t*> &out) const;
	void get_target_type_choices(vector_tpl<const vehicle_desc_t*> &out) const;
	const vector_tpl<depot_t *> &get_receiving_depot_choices() const { return receiving_depots; }

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "fleet_management.txt"; }
};

/**
 * Editor for one user-set fleet policy that has settings beyond on and off.
 * The window is built for the policy it edits: it shows that policy's
 * description, only the settings the policy uses, and a live summary of the
 * rule that the current settings describe.
 */
class fleet_policy_frame_t : public gui_frame_t, public fleet_picker_host_t, private action_listener_t
{
	player_t *player;
	uint8 policy_nr = 0;
	const vehicle_desc_t *policy_type = NULL;
	const vehicle_desc_t *policy_target = NULL;
	uint32 instance_id;

	fleet_selector_t sel_target;
	button_t bt_mode_off, bt_mode_advise, bt_mode_draft, bt_mode_automatic;
	button_t bt_retire_replace, bt_retire_depot;
	button_t bt_service_any, bt_service_all;
	button_t bt_condition_any, bt_condition_all;
	button_t bt_overhaul_always, bt_overhaul_upgrade;
	button_t bt_overhaul_replace_costly, bt_overhaul_best_value;
	gui_numberinput_t ni_type_months, ni_availability, ni_mileage;
	button_t bt_type_months, bt_maintenance, bt_overhaul;
	button_t bt_availability, bt_mileage;
	button_t bt_apply_automatic, bt_confirm_automatic;
	button_t bt_preview, bt_save, bt_cancel;

	// Rows that only apply to some choices, shown and hidden by refresh_ui().
	gui_aligned_container_t *replacement_row = NULL;
	gui_aligned_container_t *automatic_row = NULL;
	gui_aligned_container_t *service_match_row = NULL;
	gui_aligned_container_t *condition_match_row = NULL;

	cbuffer_t description_buf, summary_buf, mode_hint_buf;
	gui_textarea_t description_text, summary_text, mode_hint_text;

	void load_policy();
	void collect_policy(player_t::fleet_policy_t &policy);
	void refresh_ui();
	void update_summary();
	void evaluate();
	void apply();
	void show_warning(const char *text);
	bool set_row_visible(gui_aligned_container_t *row, bool visible);
	uint8 selected_mode();
	uint8 selected_retirement_action();
	uint8 selected_overhaul_option();
	bool has_condition();
	bool needs_replacement_type();

public:
	fleet_policy_frame_t(player_t *player, uint8 policy_nr, const vehicle_desc_t *policy_type);
	~fleet_policy_frame_t();

	uint32 get_geometry_id() const OVERRIDE { return gui_geom_fleet_policy; }
	player_t *get_picker_player() const OVERRIDE { return player; }
	uint32 get_picker_instance_id() const OVERRIDE { return instance_id; }
	void picker_vehicle_type_chosen(const vehicle_desc_t *desc, sint32 purpose) OVERRIDE;
	const vehicle_desc_t *picker_current_type(sint32 purpose) const OVERRIDE;

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "fleet_management.txt"; }
};

/** The saved policy log, shown in its own window after the Policies tab was removed. */
class fleet_policy_log_frame_t : public gui_frame_t, private action_listener_t
{
	gui_scrolled_list_t log_list;
	gui_aligned_container_t log_header;
	button_t bt_close;

public:
	fleet_policy_log_frame_t(player_t *player);

	uint32 get_geometry_id() const OVERRIDE { return gui_geom_fleet_policy_log; }
	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "fleet_management.txt"; }
};

/**
 * The left column of the Fleet page. It keeps its natural width and takes any
 * spare height, so the type list keeps one column and the right pane receives
 * the spare width.
 */
class fleet_left_pane_t : public gui_aligned_container_t
{
public:
	scr_size get_max_size() const OVERRIDE { return scr_size(get_min_size().w, scr_size::inf.h); }
};

/**
 * The Fleet Management window is a per-player primary window. It derives the
 * Fleet from the world on each refresh, and sends a tool command for every
 * action that changes the world.
 */
class fleet_management_frame_t : public gui_frame_t, private action_listener_t
{
public:
	enum { fleet_status_count = 8, max_actions = 11 };

private:
	// The first two policies have only a two-state choice, so their row carries
	// a checkbox instead of a Configure button.
	enum { toggled_policy_count = 2 };

	struct job_ref_t
	{
		depot_t *depot = NULL;
		convoihandle_t cnv;
	};

	player_t *player;

	// Tabs and pages. The Policies tab was removed; the four policies for the
	// selected vehicle type sit in the lower half of the Fleet tab's right pane.
	gui_tab_panel_t tabs;
	gui_aligned_container_t page_fleet, page_maintenance, page_lines, page_disposals;

	// Fleet page: filters, the type list and the selected type's detail.
	gui_waytype_tab_panel_t waytype_tabs;
	gui_textinput_t name_filter;
	char name_filter_buffer[256] = { 0 };
	button_t bt_filter;
	gui_combobox_t status_filter;
	gui_aligned_container_t fleet_list_page, fleet_header;
	gui_scrolled_list_t type_list;
	gui_aligned_container_t fleet_split, type_detail;
	gui_vehicle_spec_t type_vehicle_spec;
	fleet_left_pane_t fleet_left;
	gui_aligned_container_t fleet_right, type_policies, policy_table, action_grid;
	gui_scrollpane_t type_detail_scroll, policy_scroll;
	gui_label_buf_t lb_fleet_summary, lb_type_policies;
	button_t action_buttons[max_actions];
	// Tooltip text for the two actions that run without a dialogue, List all
	// for sale and Mothball stored. The text carries the number of affected
	// vehicles, is rebuilt on every fleet refresh, and must outlive the
	// set_tooltip() call because the button stores only the pointer.
	cbuffer_t depot_action_tooltips[2];

	// Column sorting. Each table has one selected column and a direction.
	table_sort_button_t fleet_sort_headers[6];
	// The Vehicles table's header row is a member container, rebuilt in place
	// by fill_type_detail(). Clicking one of item_sort_headers triggers that
	// rebuild while the click event is still being dispatched through the
	// header row, so the row must not be a table owned by type_detail: an
	// owned table would be deleted by type_detail.remove_all() mid-dispatch
	// and gui_container_t::infowin_event would continue on freed memory.
	gui_aligned_container_t item_header;
	table_sort_button_t item_sort_headers[6];
	// Column widths of the Fleet tab's type table, the Fleet Item table and
	// the two Disposals tables. Each fill raises a column to the width that
	// its sort header needs, so a translated header title is never clipped.
	// The Fleet tab's Type column is also at least as wide as the widest
	// visible type image.
	scr_coord_val fleet_column_widths[6];
	scr_coord_val item_column_widths[6];
	scr_coord_val for_sale_column_widths[4];
	scr_coord_val recent_disposal_column_widths[7];
	table_sort_button_t maintenance_sort_headers[6];
	table_sort_button_t line_sort_headers[5];
	table_sort_button_t for_sale_sort_headers[4];
	table_sort_button_t recent_disposal_sort_headers[7];
	uint8 fleet_sort_column = 0;
	uint8 item_sort_column = 0;
	uint8 maintenance_sort_column = 0;
	uint8 line_sort_column = 0;
	uint8 for_sale_sort_column = 0;
	uint8 recent_disposal_sort_column = 0;
	bool fleet_sort_reverse = false;
	bool item_sort_reverse = false;
	bool maintenance_sort_reverse = false;
	bool line_sort_reverse = false;
	bool for_sale_sort_reverse = false;
	bool recent_disposal_sort_reverse = false;

	// Column widths of the Maintenance and Lines tables. fill_maintenance()
	// and fill_lines() set each width to the widest cell text in its column
	// and to the width that the column's sort header needs, so neither the
	// header title nor the cell text is clipped. The header container and the
	// row cells read the same array, so the two stay aligned. The header
	// arrays record the widths of the header that is currently built, so a
	// fill rebuilds the header only when a width changes and never while a
	// header click is being dispatched.
	scr_coord_val maintenance_column_widths[6];
	scr_coord_val maintenance_header_widths[6] = { 0 };
	scr_coord_val line_column_widths[5];
	scr_coord_val line_header_widths[5] = { 0 };

	// Lower half of the right pane: one row per policy for the selected type.
	button_t policy_toggle[toggled_policy_count];
	button_t policy_config[player_t::fleet_policy_count];
	button_t policy_scope[player_t::fleet_policy_count];
	gui_label_buf_t policy_mode_labels[player_t::fleet_policy_count];
	button_t bt_policy_log;

	// Other tabs.
	gui_scrolled_list_t maintenance_list, lines_list, for_sale_list, recent_disposals_list;
	gui_aligned_container_t maintenance_header, lines_header, for_sale_header, recent_disposals_header;
	gui_label_buf_t lb_maintenance_summary, lb_maintenance_cost, lb_lines_summary, lb_disposals_summary;
	button_t bt_prioritise, bt_deprioritise;
	vector_tpl<job_ref_t> job_refs;
	vector_tpl<linehandle_t> line_refs;
	linehandle_t selected_line;
	gui_aligned_container_t lines_split, line_detail;
	fleet_left_pane_t lines_left;
	gui_scrollpane_t line_detail_scroll;

	// Refresh timing. The inventory is recomputed at most once per second.
	sint32 last_refresh = -1;
	const vehicle_desc_t *selected_type = NULL;
	// The descriptor and vehicle instance currently shown by type_vehicle_spec,
	// so a once-per-second rebuild does not reset its view controls.
	const vehicle_desc_t *detail_spec_desc = NULL;
	const vehicle_t *detail_spec_vehicle = NULL;

	void fill_fleet();
	void build_fleet_header();
	void fill_type_detail();
	void fill_type_policies();
	void fill_line_detail();
	void fill_maintenance();
	void build_maintenance_header();
	void fill_lines();
	void build_lines_header();
	void fill_disposals();
	void fill_all();
	void select_type(const vehicle_desc_t *desc);
	void send_action(uint8 action);
	void open_plan(const vehicle_desc_t *source);
	void open_policy_editor(uint8 policy_nr);
	void open_policy_scope(uint8 policy_nr);
	void prioritise(bool up);

public:
	fleet_management_frame_t();
	fleet_management_frame_t(player_t *player);

	const char *get_help_filename() const OVERRIDE { return "fleet_management.txt"; }

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;

	void draw(scr_coord pos, scr_size size) OVERRIDE;
	void resize(scr_coord delta) OVERRIDE;

	uint32 get_rdwr_id() OVERRIDE { return magic_fleet_management + (player ? player->get_player_nr() : 0); }
	void rdwr(loadsave_t *file) OVERRIDE;

	void map_rotate90(sint16) OVERRIDE { fill_all(); }
};

#endif
