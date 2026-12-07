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
#include "components/gui_combobox.h"
#include "components/gui_convoy_assembler.h"
#include "components/gui_label.h"
#include "components/gui_numberinput.h"
#include "components/gui_scrolled_list.h"
#include "components/gui_tab_panel.h"
#include "components/gui_textarea.h"
#include "components/gui_textinput.h"
#include "components/gui_waytype_tab_panel.h"
#include "messagebox.h"

#include "../player/simplay.h"
#include "../simconvoi.h"
#include "../simtypes.h"
#include "../tpl/vector_tpl.h"
#include "../utils/cbuffer_t.h"

class vehicle_desc_t;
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
	cbuffer_t sort_text;
	uint8 column_count;
	bool fleet_columns = false;
	scr_coord_val type_width = 0;
	const scr_coord_val *custom_widths = NULL;
	uint8 custom_count = 0;

public:
	fleet_row_t(uint8 columns);

	void set_cell(uint8 column, const char *value, PIXVAL color = SYSCOL_TEXT);
	void set_cell(uint8 column, sint64 value, PIXVAL color = SYSCOL_TEXT);

	// The Fleet tab uses one shared width per column so that its rows line up
	// with the header row. Other tabs keep their natural widths. The scrolled
	// list already supplies the left margin, so the row itself has none.
	void set_fleet_columns(scr_coord_val name_width) { fleet_columns = true; type_width = name_width; set_margin(scr_size(0, 0), scr_size(0, 0)); }

	// Use a shared width array for the columns of a non-Fleet-tab table, so
	// that its header row and its data rows line up.
	void set_column_widths(const scr_coord_val *widths, uint8 count) { custom_widths = widths; custom_count = min(count, (uint8)max_columns); set_margin(scr_size(0, 0), scr_size(0, 0)); }

	// Build the first Fleet tab column as the type's side-view image followed
	// by its name. The image is omitted when the pakset has none.
	void set_name_cell(const char *name, image_id img, uint8 owner);

	char const* get_text() const OVERRIDE { return sort_text.get_str(); }
	void draw(scr_coord pos) OVERRIDE { gui_aligned_container_t::draw(pos); }

	// Set for a Fleet Type row so that selecting a translated name resolves
	// the descriptor without a name lookup.
	const vehicle_desc_t *desc = NULL;
};

/** Selectors and options for one synchronised fleet action. */
struct fleet_action_settings_t
{
	const vehicle_desc_t *source = NULL;
	const vehicle_desc_t *target = NULL;
	uint16 line_id = 0;
	koord3d depot_pos = koord3d::invalid;
	uint8 flags = 0;
	uint8 timing = 2; // replace_data_t::on_maintenance
	uint16 recipient_line = 0;
	uint32 convoy_id = 0; // Restricts a plan row to one Consist.
	char extra[64] = { 0 }; // Policy settings, used by action 11.
	char composition[512] = { 0 }; // Semicolon-separated vehicle names, action 12.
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
 * Opens the Fleet Management window and its substitution dialogue with a
 * preset. This is the entry point used by the Consist information and Line
 * Management windows in place of the old replacement window.
 */
void open_fleet_substitution(player_t *player, const vehicle_desc_t *source, uint32 convoy_id, uint16 line_id);

/**
 * Confirmation dialogue for one Fleet Management action. It states what
 * changes, how many objects are affected, the cost and any warnings, and
 * carries the target type, scope, timing and transport options into the tool
 * command.
 */
class fleet_action_frame_t : public gui_frame_t, public gui_convoy_assembler_host_t, private action_listener_t
{
	player_t *player;
	uint8 action;
	fleet_action_settings_t settings;
	convoihandle_t source_cnv;
	uint16 traction_types = 0;

	vector_tpl<const vehicle_desc_t *> target_types;
	vector_tpl<linehandle_t> lines;
	vector_tpl<depot_t *> depots;

	gui_combobox_t cb_mode, cb_target, cb_line, cb_depot, cb_timing, cb_receiving, cb_recipient;
	gui_label_t *lb_target_option = NULL;
	gui_label_t *lb_receiving_option = NULL;
	gui_label_t *lb_recipient_option = NULL;
	gui_convoy_assembler_t convoy_assembler;
	gui_scrollpane_t convoy_assembler_scroll;
	vector_tpl<gui_image_list_t::image_data_t*> current_convoi_pics;
	gui_image_list_t current_convoi;
	gui_scrollpane_t scrollx_convoi;
	gui_label_buf_t lb_vehicle_count, lb_station_tiles;
	gui_tile_occupancybar_t *current_tile_bar = NULL;
	button_t bt_retain, bt_force_new, bt_home_depot;
	gui_label_buf_t lb_summary, lb_cost, lb_warnings;
	button_t bt_confirm, bt_cancel;

	void set_current_convoy();
	void init_traction_types();
	void update_mode_visibility();
	void update_preview();
	uint8 selected_timing();
	uint8 selected_flags();
	koord3d selected_depot();
	uint16 selected_line();
	uint16 selected_recipient();

public:
	fleet_action_frame_t(player_t *player, uint8 action, const fleet_action_settings_t &settings);
	~fleet_action_frame_t();

	convoihandle_t get_convoy() const OVERRIDE { return source_cnv; }
	uint16 get_traction_types() const OVERRIDE { return traction_types; }
	uint8 get_player_nr() const OVERRIDE { return player->get_player_nr(); }
	void update_data() OVERRIDE { update_preview(); }

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "fleet_management.txt"; }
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
 * source line, a target, a timing and one action per Consist. Confirming the
 * table sends one tool command per row, in display order.
 */
class fleet_plan_frame_t : public gui_frame_t, private action_listener_t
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
		uint8 timing = 2;
		bool detached = false;
		vector_tpl<plan_row_t> rows;
	};

	player_t *player;
	vector_tpl<plan_step_t> steps;
	vector_tpl<const vehicle_desc_t *> target_types;
	vector_tpl<const vehicle_desc_t *> step_target_types;
	vector_tpl<linehandle_t> lines;
	vector_tpl<depot_t *> depots;
	vector_tpl<depot_t *> receiving_depots;

	gui_scrolled_list_t step_list, row_list;
	gui_combobox_t cb_step_line, cb_step_source, cb_step_target, cb_step_timing;
	gui_combobox_t cb_receiving, cb_recipient, cb_row_action;
	button_t bt_add_step, bt_remove_step, bt_move_up, bt_move_down;
	button_t bt_all_replace, bt_all_cascade, bt_all_release, bt_all_retire, bt_all_keep;
	button_t bt_confirm, bt_cancel;
	gui_label_buf_t lb_flow, lb_flow_warning, lb_cost;

	sint8 selected_step = -1;
	sint8 selected_row = -1;

	void collect_depots(const plan_step_t &step, vector_tpl<depot_t*> &out) const;
	void check_flows();
	void rebuild_lists();
	void update_step_fields();
	void set_all_rows(uint8 action);
	void update_preview();
	void confirm_plan();

public:
	fleet_plan_frame_t(player_t *player, const vehicle_desc_t *source, uint16 line_id);
	fleet_plan_frame_t(player_t *player, const fleet_plan_draft_t &draft);

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "fleet_management.txt"; }
};

/**
 * Editor for one user-set fleet policy that has settings beyond on and off.
 * The window is built for the policy it edits: it shows that policy's
 * description, only the settings the policy uses, and a live summary of the
 * rule that the current settings describe.
 */
class fleet_policy_frame_t : public gui_frame_t, private action_listener_t
{
	player_t *player;
	uint8 policy_nr = 0;
	vector_tpl<const vehicle_desc_t *> target_types;

	gui_combobox_t cb_mode, cb_target, cb_retirement_action;
	gui_combobox_t cb_service_match, cb_condition_match, cb_overhaul_option;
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
	fleet_policy_frame_t(player_t *player, uint8 policy_nr);

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
	const char *get_help_filename() const OVERRIDE { return "fleet_management.txt"; }
};

/**
 * The left column of the Fleet page. It keeps its natural width and takes any
 * spare height, so the type list and the action buttons stay in one column and
 * the detail pane receives the spare width.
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

	// Tabs and pages.
	gui_tab_panel_t tabs;
	gui_aligned_container_t page_fleet, page_maintenance, page_lines, page_disposals, page_policies;

	// Fleet page: filters, the type list and the selected type's detail.
	gui_waytype_tab_panel_t waytype_tabs;
	gui_textinput_t name_filter;
	char name_filter_buffer[256] = { 0 };
	button_t bt_filter;
	gui_combobox_t status_filter;
	gui_aligned_container_t fleet_list_page, fleet_header;
	gui_scrolled_list_t type_list;
	gui_aligned_container_t fleet_split, type_detail, type_spec;
	fleet_left_pane_t fleet_left;
	gui_scrollpane_t type_detail_scroll;
	gui_label_buf_t lb_fleet_summary;
	button_t bt_replace, bt_send_depot, bt_scrap, bt_spec_toggle, bt_more_go;
	gui_combobox_t more_actions;
	bool show_spec = false;
	scr_coord_val fleet_type_width = 220;

	// Other tabs.
	gui_scrolled_list_t maintenance_list, lines_list, for_sale_list, recent_disposals_list, policy_log_list;
	gui_aligned_container_t maintenance_header, lines_header, for_sale_header, recent_disposals_header, policy_log_header;
	gui_label_buf_t lb_maintenance_summary, lb_lines_summary, lb_disposals_summary, lb_policies_summary;
	gui_aligned_container_t policies_table;
	button_t policy_toggle[toggled_policy_count];
	button_t policy_config[player_t::fleet_policy_count];
	gui_label_buf_t policy_mode_labels[player_t::fleet_policy_count];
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

	void fill_fleet();
	void build_fleet_header();
	void fill_type_detail();
	void fill_type_spec(const vehicle_desc_t *desc);
	void fill_line_detail();
	void fill_maintenance();
	void fill_lines();
	void fill_disposals();
	void fill_policies();
	void fill_all();
	void select_type(const vehicle_desc_t *desc);
	void send_action(uint8 action);
	void open_plan(const vehicle_desc_t *source);
	void open_policy_editor(uint8 policy_nr);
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
