/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_SCHEDULE_GUI_H
#define GUI_SCHEDULE_GUI_H


#include "simwin.h"
#include "gui_frame.h"

#include "components/action_listener.h"
#include "components/gui_numberinput.h"
#include "components/gui_colorbox.h"
#include "components/gui_combobox.h"
#include "components/gui_button.h"
#include "components/gui_image.h"
#include "components/gui_tab_panel.h"

#include "components/gui_scrollpane.h"
#include "components/gui_schedule_item.h"
#include "components/gui_line_lettercode.h"
#include "components/gui_fixedwidth_textarea.h"

#include "schedule_leg_evaluator.h"

#include "../convoihandle_t.h"
#include "../linehandle_t.h"
#include "../halthandle_t.h"
#include "../tpl/vector_tpl.h"


class schedule_t;
struct schedule_entry_t;
class player_t;
class cbuffer_t;
class loadsave_t;
class gui_schedule_entry_t;
class fleet_selector_t;

#define DELETE_FLAG (0x8000)
//#define UP_FLAG (0x4000)
#define DOWN_FLAG (0x2000)

/**
 * Wrapping text area whose maximum size equals its current wrapped size, so
 * trailing row badges sit tightly beside the stop name while the row's fill
 * pushes the coordinate column to the right edge.
 */
class gui_schedule_stop_label_t : public gui_fixedwidth_textarea_t
{
public:
	gui_schedule_stop_label_t(cbuffer_t *buf_, const sint16 width) :
		gui_fixedwidth_textarea_t(buf_, width) {}

	scr_size get_max_size() const OVERRIDE { return get_min_size(); }

	void draw(scr_coord offset) OVERRIDE {
		const scr_coord_val text_h = get_min_size().h;
		const scr_coord_val y_pad = (size.h > text_h) ? (size.h - text_h) / 2 : 0;
		const scr_size saved_size = size;
		gui_fixedwidth_textarea_t::draw(offset + scr_coord(0, y_pad));
		size = saved_size;
	}
};

class gui_wait_loading_schedule_t : public gui_component_t
{
	uint16 val = 0;
	uint32 flags;
public:
	gui_wait_loading_schedule_t(uint32 flags, uint16 val=0);

	void draw(scr_coord offset);

	void init_data(uint32 flags_, uint16 v = 0) { flags = flags_, val = v; };

	scr_size get_min_size() const OVERRIDE { return size; }
	scr_size get_max_size() const OVERRIDE { return get_min_size(); }
};


class gui_schedule_couple_order_t : public gui_container_t
{
	uint16 join = 0;
	uint16 leave = 0;
	gui_label_buf_t lb_join, lb_leave;

public:
	gui_schedule_couple_order_t(uint16 leave=0, uint16 join=0);

	void draw(scr_coord offset);

	void set_value(const uint16 j, const uint16 l) { join = j; leave = l; };

	scr_size get_min_size() const OVERRIDE { return size; }
	scr_size get_max_size() const OVERRIDE { return get_min_size(); }
};


/**
 * One stop's referring-schedule marker data. The first referring object supplies
 * the line plate or colour shown in the row; the tooltip lists every reference.
 */
struct schedule_reference_summary_t
{
	cbuffer_t tooltip;
	uint16 count = 0;
	linehandle_t first_line;
	convoihandle_t first_convoy;
};

/**
 * Physical and schedule facts for a row's replenishment sub-row and dynamic
 * tooltip. Filled by schedule_gui_stats_t from the consist(s) and schedule.
 */
struct schedule_range_stop_info_t
{
	bool automatic = false;
	bool forced = false;
	bool is_depot = false;
	bool conditional_depot = false;
	bool halt_replenishes = false;
	uint32 wait_seconds = 0;
	// Full unreplaced replenishment wait in seconds (used for the fallback
	// sentence when every range-limited vehicle is covered by a consist order).
	uint32 full_wait_seconds = 0;
	bool wait_covered = false;
	uint8 replaced_positions = 0;
	waytype_t waytype = road_wt;
	// Physical properties of the unreplaced range-limited vehicle(s).
	bool has_bio_limiting = false;
	bool has_electric_rechargeable_limiting = false;
	bool is_multi_vehicle = false;

	bool operator==(const schedule_range_stop_info_t &o) const {
		return automatic == o.automatic && forced == o.forced
			&& is_depot == o.is_depot && conditional_depot == o.conditional_depot
			&& halt_replenishes == o.halt_replenishes
			&& wait_seconds == o.wait_seconds && full_wait_seconds == o.full_wait_seconds
			&& wait_covered == o.wait_covered && replaced_positions == o.replaced_positions
			&& waytype == o.waytype && has_bio_limiting == o.has_bio_limiting
			&& has_electric_rechargeable_limiting == o.has_electric_rechargeable_limiting
			&& is_multi_vehicle == o.is_multi_vehicle;
	}
};

/**
 * One entry in the list of schedule entries.
 */
class gui_schedule_entry_t : public gui_aligned_container_t, public gui_action_creator_t, public action_listener_t
{
	schedule_entry_t entry;
	bool is_current;
	bool is_air_wt;
	schedule_range_stop_info_t range_info;
	uint number;
	player_t* player;
	gui_image_t img_hourglass, img_nc_alert, img_layover, img_refuel, img_ignore_choose;
	gui_aligned_container_t referring_marker;
	gui_line_lettercode_t referring_plate;
	gui_label_buf_t lb_referring_more;
	cbuffer_t referring_tooltip;
	cbuffer_t stop_buf;
	gui_schedule_stop_label_t stop;
	gui_label_buf_t lb_reverse, lb_distance, lb_pos, lb_speed_limit;
	gui_schedule_entry_number_t entry_no;
	gui_waypoint_box_t wpbox;
	gui_colored_route_bar_t *route_bar;
	gui_schedule_couple_order_t *couple_order;
	// Display-only marker letter (R, C, D or !) shown only when this entry
	// has a consist order or couple/uncouple flag; hidden otherwise.
	gui_colored_label_t reformation_badge;
	// Replenishment wait sub-row shown underneath the stop name when this stop
	// replenishes the consist: fuel-pump glyph beside the wait duration text.
	gui_label_buf_t lb_refuel_wait;
	cbuffer_t refuel_tooltip;
	// Leg compatibility state applied to route_bar (jagged break for blocked,
	// amber highlight for weight-slow, with hover tooltip on the bar).
	cbuffer_t leg_warning_tooltip;
	uint32 leg_marker_revision = 0xFFFFFFFFu;
	uint8 leg_marker_grade = 0;
	cbuffer_t reformation_tooltip;
	gui_wait_loading_schedule_t *wait_loading;
	button_t bt_del;
	button_t bt_pos;
	gui_aligned_container_t *cont_entry_no = NULL;
	gui_aligned_container_t *cont_stop_block = NULL;
	gui_aligned_container_t *cont_stop_row = NULL;
	gui_aligned_container_t *cont_refuel_row = NULL;
	gui_aligned_container_t *cont_pos = NULL;
	scr_coord_val available_row_width = 0;

	void update_range_stop_marker();
	void update_refuel_color();
	void update_stop_wrap();

public:
	gui_schedule_entry_t(player_t* pl, schedule_entry_t e, uint n, bool air_wt = false, uint8 line_color_index = 254);

	void update_label();
	void set_available_width(scr_coord_val row_width);
	void set_pos_text_width(scr_coord_val width);
	void set_distance(koord3d next_pos, uint32 distance_to_next_halt = 0, uint16 range_limit = 0);
	void set_speed_limit(uint32 speed);
	void set_line_style(uint8 s);
	void set_active(bool yesno);
	void set_referring(const schedule_reference_summary_t &summary);
	void set_reformation_marker(schedule_t *schedule, uint32 index);

	/**
	 * Sets the range-stop marker and dynamic tooltip inputs for this row.
	 */
	void set_range_stop_marker(const schedule_range_stop_info_t &info);

	/**
	 * Applies the leg evaluator's published result to this row's route_bar:
	 * grade 3 (leg_blocked) draws a jagged craze-shaped break across the route
	 * bar, grade 2 (leg_slow) highlights it amber, and both attach tooltip.
	 */
	void set_leg_marker(uint8 grade, uint32 revision, const char *tooltip);

	void update_entry(schedule_entry_t e) {
		entry = e;
		update_label();
	}

	// Removal button is meaningless in display-only uses (picker list):
	// hidden button collapses (invisible + non-rigid takes no space).
	void hide_action_buttons() { bt_del.set_visible(false); }

	void draw(scr_coord offset) OVERRIDE;
	bool infowin_event(const event_t *ev) OVERRIDE;

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
};


/**
 * One schedule-entry row with press/release commit semantics for the
 * uncouple-target-entry picker: highlight on left press, commit the entry's
 * unique id on release only if the cursor is still inside the row, cancel
 * otherwise. Release events route by press position, so a press here and a
 * release elsewhere can neither commit nor leave a stale highlight: this row
 * always sees its own release.
 * The del/swap child buttons keep working (handled before the row itself);
 * their actions are swallowed by the picker window.
 */
class gui_pickable_schedule_entry_t : public gui_schedule_entry_t
{
	// The schedule entry's stable identity, committed on valid release.
	uint16 target_unique_id;
	bool press_armed = false;

public:
	gui_pickable_schedule_entry_t(player_t* pl, schedule_entry_t e, uint n) :
		gui_schedule_entry_t(pl, e, n, false), target_unique_id(e.unique_entry_id) { hide_action_buttons(); }

	bool infowin_event(const event_t *ev) OVERRIDE;
	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
};


/**
 * Picker window for a schedule-entry target: shows the target line/convoy
 * schedule's entries at the dividing/coupling halt as full schedule-entry rows
 * (the same visual presentation as the schedule window's stop list). Used for
 * both the uncouple target entry and the couple target entry (for_couple).
 * Built over a snapshot copy owned by the window. Commits the picked entry's
 * unique id to its listeners, then closes itself (self-destroy is
 * kill-list-deferred while inside event handling, so closing on commit is
 * safe). Transient: default get_rdwr_id (magic_reserved) keeps it out of
 * savegames.
 */
class uncouple_entry_picker_t : public gui_frame_t, public action_listener_t, public gui_action_creator_t
{
	schedule_t *target_schedule; // snapshot copy, owned
	player_t *player;
	cbuffer_t title;
	// True when this instance picks the couple target entry rather than the
	// uncouple one; the commit is routed to the matching schedule-entry field.
	bool for_couple;

	gui_aligned_container_t rows;
	gui_scrollpane_t scroll;

public:
	uncouple_entry_picker_t(player_t *pl, schedule_t *target_snapshot, halthandle_t halt, const char *target_name, bool for_couple = false);
	~uncouple_entry_picker_t() { delete target_schedule; }

	uint32 get_geometry_id() const OVERRIDE { return gui_geom_uncouple_picker; }
	const char *get_help_filename() const OVERRIDE { return "couple_divide.txt"; }

	bool is_for_couple() const { return for_couple; }

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
};

class schedule_gui_stats_t : public gui_aligned_container_t, action_listener_t, public gui_action_creator_t
{
private:
	static cbuffer_t buf;

	vector_tpl<gui_schedule_entry_t*> entries;
	schedule_t *last_schedule;
	zeiger_t *current_stop_mark;

	uint8 line_color_index = 254;

	// Referring-schedule summaries keyed by the target entry's stable id, so a
	// row rebuild after an edit can reapply them without rescanning the world.
	vector_tpl<uint16> referring_ids;
	vector_tpl<schedule_reference_summary_t> referring_summaries;

	// Inputs of the automatic range-stop calculation. The range values are in
	// kilometres; the remaining range is the range left at
	// range_stop_start_index, travelling in the direction given by
	// range_stop_start_reversed. range_stop_traction_types is the Traction
	// Type mask used to identify replenishment facilities.
	uint16 range_stop_full_km = 0;
	uint16 range_stop_remaining_km = 0;
	uint16 range_stop_traction_types = 0;
	uint8 range_stop_start_index = 0;
	bool range_stop_start_reversed = false;

	// The consists the per-entry displays read: either one consist (consist
	// view) or every consist of a line (line view, the worst or longest
	// value over the consists, as for the range inputs above). Feeds the
	// Replenishment Wait Labels and the leg compatibility evaluation.
	// Both NULL: no wait labels, no leg markers. Set beside
	// set_range_stop_state.
	convoi_t *display_convoy = NULL;
	const simline_t *display_line = NULL;

	// Client-side leg compatibility evaluation for the Route Compatibility
	// Markers; see gui/schedule_leg_evaluator.h for the safety contract.
	schedule_leg_evaluator_t leg_evaluator;

	/**
	 * Populates the replenishment timing and consist-category flags in info
	 * for schedule entry e from the display consist(s).
	 */
	void fill_replenishment_info(const schedule_entry_t &e, schedule_range_stop_info_t &info);

	/**
	 * Recomputes the range-stop marker of every row from the inputs above and
	 * the entries of the current schedule. A replenishment point is a depot
	 * entry that is not conditionally skipped, or a halt whose buildings can
	 * replenish the schedule's waytype. The cycle starts at
	 * range_stop_start_index in the direction range_stop_start_reversed, and
	 * automatic range stops are marked at the replenishment points where it has
	 * to replenish: where the distance to the next replenishment point exceeds
	 * the remaining range, or where no next replenishment point exists. A zero
	 * full range shows only the forced markers.
	 */
	void update_range_stop_markers();
	void apply_referring_summaries();

public:
	schedule_t* schedule;
	player_t* player;
	uint16 range_limit;

	schedule_gui_stats_t();
	~schedule_gui_stats_t();

	void set_schedule( schedule_t* f ) { schedule = f; }

	/**
	 * Sets the range used by the automatic range-stop markers. full_km is the
	 * range of a fully replenished consist and remaining_km the range left when
	 * the consist is at start_index. Both are in kilometres. traction_types is
	 * the consist's Traction Type mask. start_reversed is the direction of
	 * travel at start_index: true travels towards lower indices. A zero full_km
	 * shows no automatic markers.
	 */
	void set_range_stop_state(uint16 full_km, uint16 remaining_km, uint16 traction_types, uint8 start_index, bool start_reversed = false) {
		range_stop_full_km = full_km;
		range_stop_remaining_km = remaining_km;
		range_stop_traction_types = traction_types;
		range_stop_start_index = start_index;
		range_stop_start_reversed = start_reversed;
	}

	// Sets the consists the per-entry displays read (Replenishment Wait
	// Labels, leg compatibility markers): convoy in a consist view, line in
	// a line view, both NULL for neither.
	void set_display_source(convoi_t *convoy, const simline_t *line) {
		display_convoy = convoy;
		display_line = line;
	}

	void set_line_color_index(uint8 idx = 254) { line_color_index = idx; }

	void set_referring_summaries(const vector_tpl<schedule_reference_summary_t> &summaries, const schedule_t *target);

	void highlight_schedule( schedule_t *markschedule, bool marking );

	// Draw the component
	void draw(scr_coord offset) OVERRIDE;

	void set_size(scr_size size) OVERRIDE;
	scr_size get_min_size() const OVERRIDE;

	void update_schedule();

	void update_current_entry() { entries[schedule->get_current_stop()]->update_entry(schedule->get_current_entry()); }

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;

	scr_size get_max_size() const OVERRIDE { return scr_size::inf; }
};



/**
 * GUI for Schedule dialog
 */
class schedule_gui_t : public gui_frame_t, public action_listener_t
{
	enum mode_t {
		adding,
		inserting,
		removing,
		undefined_mode
	};

	mode_t mode;

	// only active with lines
	button_t bt_promote_to_line;
	gui_combobox_t line_selector;
	gui_label_buf_t lb_load, lb_wait, lb_waitlevel_as_clock, lb_spacing_as_clock;

	// UI TODO: Make the below features work with the new UI (ignore choose, layover, range stop, consist order)
	// always needed
	button_t bt_add, bt_insert, bt_move_up, bt_move_down, bt_consist_order; // stop management
	gui_aligned_container_t cont_depot_order;
	button_t bt_depot_consist_order;
	gui_label_buf_t lb_depot_order_status;
	cbuffer_t depot_order_explanation_buf;
	gui_schedule_stop_label_t depot_order_explanation;
	button_t bt_bidirectional, bt_mirror, bt_same_spacing_shift;
	button_t bt_wait_for_time, bt_discharge_payload, bt_setdown_only, bt_pickup_only;
	button_t bt_conditional_skip;
	button_t bt_ignore_choose, bt_lay_over, bt_range_stop, bt_speed_limit;
	button_t filter_btn_all_pas, filter_btn_all_mails, filter_btn_all_freights;

	button_t bt_wait_prev, bt_wait_next;	// waiting in parts of month

	gui_numberinput_t numimp_load;

	gui_label_t lb_spacing, lb_shift, lb_plus;
	gui_numberinput_t numimp_spacing;

	gui_numberinput_t conditional_depart, condition_broadcast, numimp_speed_limit;

	gui_label_t lb_spacing_shift;
	gui_numberinput_t numimp_spacing_shift;
	gui_label_t lb_spacing_shift_as_clock;

	gui_schedule_entry_number_t *entry_no;
	gui_label_buf_t lb_entry_pos;

	gui_label_t lb_speed_limit, lb_speed_limit_kmh;
	gui_label_t lb_consist_order_modified;

	char str_parts_month[32];
	char str_parts_month_as_clock[32];

	char str_spacing_as_clock[32];
	char str_spacing_shift_as_clock[32];

	schedule_gui_stats_t *stats;
	gui_scrollpane_t scroll;

	button_t bt_couple, bt_uncouple;
	button_t bt_couple_is_line, bt_couple_is_cnv;
	button_t bt_uncouple_is_line, bt_uncouple_is_cnv;
	button_t bt_send_trigger, bt_cond_before_wait, bt_cond_after_wait;
	button_t bt_trigger_is_line, bt_trigger_is_cnv;
	button_t bt_clear_triggers_on_dep, bt_trigger_one_only;
	fleet_selector_t *condition_line_selector = NULL;
	fleet_selector_t *condition_consist_selector = NULL;
	fleet_selector_t *couple_line_selector = NULL;
	fleet_selector_t *couple_consist_selector = NULL;
	fleet_selector_t *uncouple_line_selector = NULL;
	fleet_selector_t *uncouple_consist_selector = NULL;
	friend class schedule_target_picker_model_t;
	// Radio default for one Line/Consist pair: line mode if any eligible
	// line calls at this halt, consist mode otherwise. Only used for the
	// no-target-yet state; stored targets restore their own mode.
	void default_target_mode(bool &line_pressed, bool &cnv_pressed);
	// Greys controls whose data the runtime never reads while disarmed:
	// receiver number and clear-on-departure need Before/After; broadcaster
	// number, trigger target controls and one-only need Send (one-only also
	// needs a line target); couple/uncouple targets need their arm flag.
	// Stored values are preserved while greyed. Called from
	// update_selection() and from the arm checkbox handlers so checking
	// takes effect immediately.
	void update_arm_gating();
	// Refreshes the six line/Consist selectors from the selected entry: shows
	// the selector for the active Line/Consist mode, displays the stored
	// target, and enables the Choose button only while its order is armed.
	void refresh_target_selectors();
	void open_target_picker(bool consist_mode, sint32 purpose, uint16 current_id);
	void apply_picked_target(sint32 purpose, linehandle_t line, convoihandle_t cnv);
	ptrdiff_t get_window_magic() const;
	bool is_window_open() const;

	// Opens the target-entry picker; text follows the Line/Convoy toggle
	// mode ("Use this target line/consist/schedule from..."). The couple and
	// uncouple pickers share one window id (magic_uncouple_entry_picker), so
	// opening either closes the other first.
	button_t bt_uncouple_entry_picker;
	button_t bt_couple_entry_picker;
	// Inline display of the selected target entry (one schedule-entry row).
	// The red X clears the selection; plain clicks on the row are ignored.
	// Rebuilds are draw-deferred (see request_uncouple_entry_display):
	// handlers that run inside this container's own dispatch must never
	// remove its rows synchronously (use-after-free of the dispatch's
	// comp pointer, observed as 0xC00000FD in gui_container_t).
	gui_aligned_container_t cont_uncouple_entry;
	gui_aligned_container_t cont_couple_entry;
	gui_schedule_entry_t *uncouple_entry_row = NULL;
	gui_schedule_entry_t *couple_entry_row = NULL;
	bool uncouple_display_dirty = false;
	bool couple_display_dirty = false;
	void request_uncouple_entry_display() { uncouple_display_dirty = true; }
	void request_couple_entry_display() { couple_display_dirty = true; }
	// Live target schedule of the current entry, or NULL if none/invalid.
	schedule_t* get_uncouple_target_schedule();
	schedule_t* get_couple_target_schedule();
	void update_uncouple_entry_button();
	void update_couple_entry_button();
	void update_uncouple_entry_display();
	void update_couple_entry_display();
	void close_entry_picker() { destroy_win(magic_uncouple_entry_picker); }

	// Sets the matching *_target_sch_is_reversed flag. A button is enabled
	// only while its target schedule resolves and is mirrored; a non-mirrored
	// target's flag is cleared. Stored values are preserved while the
	// couple/uncouple flag is disarmed, like the other gated controls.
	button_t bt_couple_sch_reversed, bt_uncouple_sch_reversed;
	void update_direction_controls();

	gui_aligned_container_t cont_settings_1, cont_settings_2, cont_settings_3;
	gui_tab_panel_t tabs;

	// to add new lines automatically
	uint32 old_line_count;
	uint32 last_schedule_count;

	// Tracks for which schedule entry the couple/uncouple/trigger toggle
	// modes were last set: update_selection() preserves the user's
	// Line/Consist mode within an entry (it rebuilds the selectors after
	// every action) and resets it when another entry is shown.
	uint8 last_toggle_stop = 255;

	// set the correct tool now ...
	void update_tool(bool set);

	// changes the waiting/loading levels if allowed
	void update_selection();

	// pas=1, mail=2, freight=3
	uint8 line_type_flags = 0;

	void update_current_entry() { stats->update_current_entry(); }

protected:
	schedule_t *schedule;
	schedule_t* old_schedule;
	player_t *player;
	convoihandle_t cnv;
	cbuffer_t title;

	linehandle_t new_line, old_line;

	gui_image_t img_electric, img_refuel;

	uint16 min_range = UINT16_MAX;
	gui_label_buf_t lb_min_range;
	// Note beside lb_min_range in the line view: whether the automatic range
	// stops are absent (no consist on the line) or an advisory (the line's
	// consists have different minimum ranges).
	gui_label_t lb_range_stop_note;

	void init_components();
	void build_table();

	/**
	 * Applies the state that depends on the selected line:
	 * the line colour used for the map marker, the electrification indicator
	 * and the minimum range (the range of the line, limited by the range of the convoy)
	 * together with its label.
	 * @param line the line to apply; must be bound
	 */
	void apply_line_state(linehandle_t line);

	/**
	 * Updates lb_range_stop_note, the label beside lb_min_range. A line view is
	 * a schedule window bound to a line; a consist view is a schedule window
	 * bound to a consist. In a line view the note reports that a line with no
	 * consist shows no automatic range stops, and marks the automatic range
	 * stops of a line whose consists have different minimum ranges as an
	 * advisory for the most restrictive consist. The note is hidden in a
	 * consist view and when every consist on the line has the same minimum
	 * range.
	 */
	void update_range_stop_note();
	// Opens (or retargets) the consist order window on the selected entry.
	// Shared by the "Modify consist at this stop" buttons and the row's
	// Change consist button (REFORM_FLAG).
	void open_consist_order();
	void update_referring_markers();
	// Fills one summary per entry of this schedule for the live line or convoy
	// schedules whose couple or uncouple target names that entry.
	void collect_referring_schedules(vector_tpl<schedule_reference_summary_t> &summaries) const;

	inline void set_min_range(uint16 range) { stats->range_limit = range; };

public:
	schedule_gui_t(schedule_t* schedule = NULL, player_t* player = NULL, convoihandle_t cnv = convoihandle_t());
	// for convoi
	void init(schedule_t* schedule, player_t* player, convoihandle_t cnv = convoihandle_t());
	// for line
	void init(linehandle_t line);

	virtual ~schedule_gui_t();

	virtual uint16 get_min_top_speed_kmh() { return cnv.is_bound() ? speed_to_kmh(cnv->get_min_top_speed()) : 65535; }

	// The schedule being edited (a working copy, not the live one). The
	// consist-order window edits consist orders in it and re-finds it through
	// this accessor when restoring.
	schedule_t *get_edit_schedule() const { return schedule; }

	// Identity of this window's target among live objects (the key of this
	// window's magic number). The consist-order window records it so that it
	// can re-find its owner window after loading.
	virtual convoihandle_t get_cnv() const { return cnv; }
	virtual linehandle_t get_line() const { return linehandle_t(); }

	// Refresh the entry-dependent controls and the "(*)" marker after the
	// consist-order window has written its working copy into this window's
	// schedule.
	void refresh_consist_order_state() { update_selection(); }

	// for updating info ...
	void init_line_selector(bool keep_current_line = false);
	void set_new_line(linehandle_t line);

	bool infowin_event(event_t const*) OVERRIDE;

	const char *get_help_filename() const OVERRIDE {return "schedule.txt";}

	/**
	 * Draw the Frame
	 */
	void draw(scr_coord pos, scr_size size) OVERRIDE;

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;

	/**
	 * Map rotated, rotate schedules too
	 */
	void map_rotate90( sint16 ) OVERRIDE;

	void rdwr( loadsave_t *file ) OVERRIDE;

	uint32 get_rdwr_id() OVERRIDE { return magic_schedule_rdwr_dummy; }
};

#endif
