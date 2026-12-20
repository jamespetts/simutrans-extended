/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_SCHEDULE_LIST_H
#define GUI_SCHEDULE_LIST_H


#include "gui_frame.h"
#include "components/gui_container.h"
#include "components/gui_label.h"
#include "components/gui_chart.h"
#include "components/gui_textinput.h"
#include "components/gui_numberinput.h"
#include "components/gui_scrolled_list.h"
#include "components/gui_scrollpane.h"
#include "components/gui_tab_panel.h"
#include "components/gui_table.h"
#include "components/gui_combobox.h"
#include "components/gui_label.h"
#include "components/gui_convoiinfo.h"
#include "../simline.h"

#include "times_history_container.h"
#include "vehicle_class_manager.h"
#include "line_waiting_status.h"
#include "components/gui_vehicle_capacitybar.h"
#include "components/gui_schedule_item.h"
#include "components/gui_line_lettercode.h"
#include "components/gui_waytype_image_box.h"
#include "components/gui_line_network.h"
#include "components/gui_line_staff_table.h"



class player_t;


class schedule_list_gui_t : public gui_frame_t, public action_listener_t
{
public:
	enum sort_mode_t {
		by_name = 0,
		by_schedule,
		by_profit,
		by_loading_lvl,
		by_max_speed,
		by_power,
		by_value,
		by_age,
		by_range,
		by_loadfactor_pax,
		SORT_MODES
	};

private:
	player_t *player, *old_player;

	static const char *sort_text[SORT_MODES];

	button_t bt_new_line, bt_edit_line, bt_delete_line, bt_withdraw_line, bt_mode_convois;
	button_t bt_set_target;
	gui_numberinput_t numimp_target_consists;
	gui_label_t *fleet_label_depot_limit = NULL;
	gui_numberinput_t numimp_depot_limit;
	button_t bt_set_depot_limit;

	enum info_tab_index_t {
		TAB_CONVOYS = 0,
		TAB_FLEET,
		TAB_DEPOTS,
		TAB_CHART,
		TAB_TIMES_HISTORY,
		TAB_WAIT_STATUS,
		TAB_LINE_NETWORK,
		TAB_FARE_MANAGER,
		TAB_STAFF
	};

	// Fleet tab
	gui_aligned_container_t cont_fleet;
	gui_aligned_container_t cont_fleet_depots;
	gui_aligned_container_t cont_fleet_spacing_stops;
	gui_aligned_container_t cont_fleet_overhaul;
	gui_scrollpane_t scroll_fleet;
	bool fleet_tab_disabled = false;
	vector_tpl<gui_label_t *> fleet_labels;
	vector_tpl<PIXVAL> fleet_label_colors;
	vector_tpl<gui_label_buf_t *> fleet_shift_names;
	vector_tpl<gui_label_buf_t *> fleet_depot_rows;
	button_t bt_fleet_policy;
	gui_numberinput_t numimp_fleet_target_min, numimp_fleet_target_max;
	gui_numberinput_t numimp_fleet_add_threshold, numimp_fleet_remove_threshold;
	gui_numberinput_t numimp_fleet_add_months, numimp_fleet_remove_months;
	button_t bt_set_fleet_policy;
	button_t bt_fleet_spacing_sync, bt_same_spacing_shift_fleet;
	gui_numberinput_t numimp_fleet_spacing, numimp_fleet_shift;
	button_t bt_set_fleet_spacing;
	gui_table_cell_buf_t
		fleet_cell_deployed,
		fleet_cell_held,
		fleet_cell_under,
		fleet_cell_total,
		fleet_cell_pool,
		fleet_cell_max,
		fleet_cell_cost,
		fleet_cell_pax_last,
		fleet_cell_pax_two,
		fleet_cell_goods_last,
		fleet_cell_goods_two,
		fleet_cell_load_last,
		fleet_cell_load_two,
		fleet_cell_target_now,
		fleet_cell_change;
	gui_aligned_container_t *fleet_load_table = NULL;
	scr_coord_val fleet_status_width = 0;
	gui_label_t *fleet_label_target = NULL;
	gui_table_cell_buf_t
		*fleet_label_pax = NULL,
		*fleet_label_goods = NULL,
		*fleet_label_used = NULL,
		*fleet_label_target_now = NULL,
		*fleet_label_change = NULL;
	gui_label_buf_t lb_fleet_spacing, lb_fleet_required;
	char str_fleet_spacing_clock[32];
	linehandle_t fleet_controls_line, fleet_spacing_line;
	schedule_t *fleet_spacing_schedule = NULL;
	uint32 fleet_spacing_revision = 0;
	uint32 fleet_last_update_ms = 0;
	uint16 fleet_required_cache = 0;
	uint16 fleet_required_deployed = 0xFFFF;
	vector_tpl<gui_numberinput_t *> fleet_shift_inputs;
	vector_tpl<uint8> fleet_shift_entries;
	void rebuild_fleet_spacing_rows(schedule_t *sch);

	// Depots tab
	gui_aligned_container_t cont_depots;
	gui_aligned_container_t cont_depot_list;
	gui_scrollpane_t scroll_depots;
	bool depots_tab_disabled = false;
	gui_label_t *depots_label_grouping = NULL;
	gui_numberinput_t numimp_overhaul_grouping;
	button_t bt_set_overhaul_grouping;
	linehandle_t depots_controls_line;
	uint32 depots_last_update_ms = 0;
	void update_depots_tab(bool update_controls = false);
	void set_depots_tab_enabled(bool enabled);
	button_t bt_hw_show_halt_name, bt_hw_divided_class, bt_hw_filter_by_line;
	button_t sort_order;
	button_t bt_access_minimap, bt_line_color_editor, bt_replace;
	button_t reset_all_pass_button, reset_all_mail_button;
	gui_line_lettercode_t lc_preview;
	gui_container_t cont, cont_charts, cont_convoys;
	gui_aligned_container_t
		cont_line_name,
		cont_times_history,
		cont_line_info,
		cont_tab_haltlist,
		cont_transport_density,
		cont_load_factor,
		cont_tab_fare_manager;
	gui_line_staff_table_t cont_staff;
	gui_accommodation_fare_manager_t cont_by_accommo;
	gui_line_waiting_status_t cont_haltlist;
	gui_line_network_t cont_line_network;
	gui_convoy_loading_info_t cont_line_capacity_by_catg;
	gui_scrollpane_t scrolly_convois, scroll_halt_waiting, scroll_times_history, scroll_line_info, scroll_fare_manager, scroll_staff;
	gui_scrolled_list_t scl;
	gui_waytype_image_box_t wt_symbol;
	gui_textinput_t inp_name, inp_filter;
	gui_label_t lbl_filter;
	gui_label_buf_t
		lb_line_origin,
		lb_line_destination,
		lb_travel_distance,
		lb_service_frequency,
		lb_convoy_count;
	gui_table_cell_buf_t
		lb_load_factor_pax_year,
		lb_load_factor_pax_last_month;
	gui_chart_t chart;
	button_t filterButtons[MAX_LINE_COST];
	gui_tab_panel_t tabs; // line selector
	gui_tab_panel_t info_tabs;

	// vector of convoy info objects that are being displayed
	vector_tpl<gui_convoiinfo_t *> convoy_infos;
	vector_tpl<convoihandle_t> line_convoys;

	// line info item
	gui_schedule_entry_number_t halt_entry_origin, halt_entry_dest;
	gui_colored_route_bar_t routebar_middle;
	uint8 halt_entry_idx[2];
	halthandle_t origin_halt, destination_halt;
	uint8 line_goods_catg_count;

	sint32 selection;

	uint32 old_line_count;
	schedule_t *last_schedule;
	uint32 last_vehicle_count;

	button_t filter_btn_all_pas, filter_btn_all_mails, filter_btn_all_freights;
	uint8 line_type_flags = simline_t::all_ftype;

	// only show schedules containing ...
	char schedule_filter[512], old_schedule_filter[512];

	// so even japanese can have long enough names ...
	char line_name[512], old_line_name[512];

	// resets textinput to current line name
	// necessary after line was renamed
	void reset_line_name();

	// rename selected line
	// checks if possible / necessary
	void rename_line();

	void display(scr_coord pos);

	void update_lineinfo(linehandle_t new_line);
	void update_fleet_tab(bool update_controls = false);
	void update_fleet_overhaul_view();
	void set_fleet_tab_enabled(bool enabled);
	void register_fleet_label(gui_label_t *label);
	gui_label_t *new_fleet_label(const char *text);
	gui_label_t *new_fleet_label_span(const char *text, uint span);
	gui_table_header_t *new_fleet_table_header(const char *text, PIXVAL bgcolor, gui_label_t::align_t align, bool border_tl, bool border_br);
	gui_table_cell_buf_t *add_fleet_table_row(const char *label, gui_table_cell_buf_t &value, bool shaded, const char *tooltip = NULL);
	gui_table_cell_buf_t *add_fleet_load_row(const char *label, gui_table_cell_buf_t &last_month, gui_table_cell_buf_t &two_months, bool shaded, scr_coord_val label_width, scr_coord_val month_width, scr_coord_val two_month_width, const char *tooltip = NULL);
	void add_fleet_count_row(const char *label, gui_table_cell_buf_t &value, bool shaded, scr_coord_val label_width, scr_coord_val value_width, const char *tooltip = NULL);

	linehandle_t line;

	vector_tpl<linehandle_t> lines;

	void build_line_list(int filter);

	static uint16 livery_scheme_index;
	vector_tpl<uint16> livery_scheme_indices;

	// sort stuff
	static sort_mode_t sortby;
	static bool sortreverse;

	static bool compare_convois(convoihandle_t, convoihandle_t);
	void sort_list();

	gui_combobox_t livery_selector, sortedby;

	// Staff tab
	uint32 staff_last_update_ms = 0;
	void update_staff_tab();

	uint8 get_filter_type_bits() { return line_type_flags; }

public:
	/// last selected line per tab
	static linehandle_t selected_line[MAX_PLAYER_COUNT][simline_t::MAX_LINE_TYPE];


	schedule_list_gui_t(player_t* player_);
	~schedule_list_gui_t();
	/**
	 * in top-level windows the name is displayed in titlebar
	 * @return the non-translated component name
	 */
	const char* get_name() const { return "Line Management"; }

	/**
	 * Set the window associated helptext
	 * @return the filename for the helptext, or NULL
	 */
	const char* get_help_filename() const OVERRIDE { return "linemanagement.txt"; }

	static void set_sortierung(const sort_mode_t sm) { sortby = sm; }

	static bool get_reverse() { return sortreverse; }
	static void set_reverse(bool reverse) { sortreverse = reverse; }

	/**
	* Draw new component. The values to be passed refer to the window
	* i.e. It's the screen coordinates of the window where the
	* component is displayed.
	*/
	void draw(scr_coord pos, scr_size size) OVERRIDE;

	/**
	 * Set window size and adjust component sizes and/or positions accordingly
	 */
	void set_windowsize(scr_size size) OVERRIDE;

	bool infowin_event(event_t const*) OVERRIDE;

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;

	/**
	 * Select line and show its info
	 */
	void show_lineinfo(linehandle_t line);

	/**
	 * called after renaming of line
	 */
	void update_data(linehandle_t changed_line);

	void map_rotate90( sint16 ) OVERRIDE { update_lineinfo( line ); }

	// following: rdwr stuff
	void rdwr( loadsave_t *file ) OVERRIDE;
	uint32 get_rdwr_id() OVERRIDE;
};

#endif
