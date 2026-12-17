/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_CONSIST_ORDER_GUI_H
#define GUI_CONSIST_ORDER_GUI_H


#include "gui_frame.h"
#include "simwin.h"
#include "linelist_stats_t.h"
#include "components/gui_aligned_container.h"
#include "components/gui_button.h"
#include "components/gui_colorbox.h"
#include "components/gui_combobox.h"
#include "components/gui_convoy_formation.h"
#include "components/gui_image.h"
#include "components/gui_image_list.h"
#include "components/gui_label.h"
#include "components/gui_numberinput.h"
#include "components/gui_schedule_item.h"
#include "components/gui_scrollpane.h"
#include "components/gui_scrolled_list.h"
#include "components/gui_tab_panel.h"
#include "components/gui_textinput.h"

#include "../tpl/slist_tpl.h"

#include "../convoihandle_t.h"
#include "../dataobj/koord3d.h"
#include "../halthandle_t.h"
#include "../player/simplay.h"

#include "../dataobj/schedule.h"
#include "../dataobj/consist_order_t.h"

class consist_order_t;
class schedule_gui_t;
class consist_order_frame_t;
class change_traction_frame_t;
class traction_type_picker_t;
class traction_rule_picker_t;
class traction_spare_prompt_t;
class traction_spares_frame_t;


// Scrolled list with a content-driven default size. A plain scrolled list
// reports almost no minimum size, so the table column holding it collapses to
// the width of the sibling rows: items get clipped and a horizontal scrollbar
// appears even at the default window size. This floors the width at the
// widest item and the height at min_rows of the tallest item.
class consist_list_t : public gui_scrolled_list_t
{
	uint8 min_rows;
public:
	consist_list_t(enum type t = windowskin, item_compare_func cmp = 0, uint8 rows = 6) : gui_scrolled_list_t(t, cmp), min_rows(rows) { }
	scr_size get_min_size() const OVERRIDE;
	// Unbounded maximum: the shared table max-height math caps a list row at
	// one row, which strands all vertical surplus as void below the list and
	// pins the pane small. The default size is still governed by the minimum.
	scr_size get_max_size() const OVERRIDE { return scr_size(scr_size::inf.w, scr_size::inf.h); }
	// Refresh after the content was rebuilt: reset the container to the new
	// content, restore row breathing room (sort() zeroes the container
	// margins), and restart at the top so no stale offset survives.
	void refresh();
};

struct own_vehicle_t
{
	uint32 count = 0;
	const vehicle_desc_t* veh_type=nullptr;
};


class vehicle_scrollitem_t : public gui_label_t, public gui_scrolled_list_t::scrollitem_t
{
	own_vehicle_t own_veh;

	gui_label_buf_t label;
	gui_vehicle_bar_t colorbar, colorbar_edge;

public:
	static int sort_mode;
	static bool sortreverse;
	enum sort_mode_t {
		by_name = 0,
		by_own,
		by_power,
		by_max_speed,
		by_intro_date,
		by_role,
		SORT_MODES
	};

	vehicle_scrollitem_t(own_vehicle_t own_veh);

	void draw(scr_coord offset) OVERRIDE;

	char const* get_text() const OVERRIDE { return own_veh.veh_type==nullptr ? "Vehicle not found" : own_veh.veh_type->get_name(); }

	const vehicle_desc_t* get_vehicle() const { return own_veh.veh_type; }

	using gui_component_t::infowin_event;

	scr_size get_min_size() const OVERRIDE;
	scr_size get_max_size() const OVERRIDE { return scr_size(scr_size::inf.w, LINESPACE); }

	static bool compare(const gui_component_t *a, const gui_component_t *b);
};



class gui_vehicle_element_list_t : public gui_image_list_t
{
public:
	gui_vehicle_element_list_t(vector_tpl<image_data_t*> *images) :	gui_image_list_t(images) { }
	bool infowin_event(event_t const*) OVERRIDE;
};

class gui_consist_order_shifter_t : public gui_aligned_container_t, private action_listener_t
{
	consist_order_t *order;
	consist_order_frame_t *frame;
	uint32 slot_index;

	button_t bt_select;
	button_t bt_remove, bt_forward, bt_backward;

public:
	gui_consist_order_shifter_t(consist_order_t *order, uint32 index, consist_order_frame_t *frame);

	bool action_triggered(gui_action_creator_t *comp, value_t) OVERRIDE;
};

// gui_vehicle_description_element_t
class gui_vehicle_description_element_t : public gui_aligned_container_t, private action_listener_t
{
	consist_order_t *order;
	uint32 slot_index = 0;
	waytype_t way_type; // use for grid size and (player favorite) livery scheme
	consist_order_frame_t *frame = nullptr;

	gui_colorbox_t state_prev, state_next;
	button_t bt_can_empty;
	button_t bt_optional;
	button_t bt_replace;
	gui_combobox_t load_selector;
	button_t bt_add_rule;
	gui_label_buf_t lb_catg;
	gui_label_t *rule_header = nullptr;

	// Compact form (design P4): the full control set below is hidden and a
	// badges line (R/O/L) plus an expander button stand in for it. The
	// sub-containers are kept as members so apply_compact() can hide them.
	button_t bt_expand;
	gui_label_buf_t lb_badges;
	// The badge tooltip text: set_tooltip stores the pointer, not a copy,
	// so the text lives here until the next update().
	cbuffer_t badge_tip;
	gui_aligned_container_t *load_row = nullptr;
	gui_aligned_container_t *catg_row = nullptr;
	gui_aligned_container_t *state_tbl = nullptr;
	gui_aligned_container_t *rule_wrap = nullptr;
	void apply_compact();

	// Rule-based alternatives (specific_vehicle == nullptr) in this slot are listed
	// here with an edit/remove row each; rebuilt by update(). rule_alt_indices maps
	// each row to the alternative index within the slot.
	gui_aligned_container_t *rule_table = nullptr;
	vector_tpl<uint32> rule_alt_indices;
	vector_tpl<button_t*> rule_edit_buttons;
	vector_tpl<button_t*> rule_remove_buttons;

	uint32 old_count = 0;
	vector_tpl<gui_image_list_t::image_data_t*> vde_vec;
	gui_vehicle_element_list_t vde;
	void show_vehicle_detail(uint32 index);
	void open_rule_editor(uint32 alt_index);

	gui_scrollpane_t scrolly;

public:
	gui_vehicle_description_element_t(consist_order_t *order, uint32 index, waytype_t wt, consist_order_frame_t *frame);

	void update();

	void draw(scr_coord offset) OVERRIDE;

	bool action_triggered(gui_action_creator_t *comp, value_t p) OVERRIDE;
};


class gui_consist_order_element_t : public gui_aligned_container_t
{
	bool selected;
	consist_order_frame_t *frame;
	uint32 slot_index;
public:
	gui_consist_order_element_t(consist_order_t *order, uint32 index, waytype_t wt, bool selected, consist_order_frame_t *frame);
	void draw(scr_coord offset) OVERRIDE;
	bool infowin_event(const event_t *ev) OVERRIDE;
};


// Clickable strip of the vehicles of the consist that consist_order_frame_t
// fills the order from (its representative consist). The cells are the fixed
// grid of gui_convoy_formation_t's formation mode. A left-button release on a
// cell reports that vehicle position (0-based) to the listeners; hovering a
// cell shows the position number and the vehicle name.
class gui_arriving_formation_t : public gui_convoy_formation_t, public gui_action_creator_t
{
	cbuffer_t tooltip_buf;
	// The vehicle position under a strip-local x coordinate, or -1.
	sint32 position_at(scr_coord_val x) const;
public:
	gui_arriving_formation_t(convoihandle_t cnv) : gui_convoy_formation_t(cnv, false) {}
	void draw(scr_coord offset) OVERRIDE;
	bool infowin_event(const event_t *ev) OVERRIDE;
};


// The container the order pane scrolls. gui_scrollpane_t::get_min_size
// reports only the scrollbar unless the scrolled component claims a minimum
// scroll size, which let the window minimum squeeze the slot cards to a
// sliver once the Departure Preview claimed space under them. Claim it, so
// the pane requests the cards' minimum height, capped by its max_height
// (set in consist_order_frame_t::init_table).
class cont_order_t : public gui_aligned_container_t
{
public:
	scr_size get_min_scroll_size() const OVERRIDE { return scr_size(1, 1); }
};


class cont_order_overview_t : public gui_aligned_container_t
{
	consist_order_t *order;
	waytype_t way_type;
	consist_order_frame_t *frame;

	uint32 old_count=0; // reflesh flag
	uint32 old_mod_count=0; // reflesh flag for changes that keep the element count (slot reorder)

	sint16 selected_index = 0; // target index from consist_order_frame_t
	bool selection_dirty = false;

	cbuffer_t buf;

public:
	cont_order_overview_t(consist_order_t *order, waytype_t wt, consist_order_frame_t *frame);

	void init_table();

	void set_waytype(waytype_t wt) { way_type = wt; }

	void draw(scr_coord offset) OVERRIDE;

	void set_selected_index(sint16 new_index = 0) {
		selected_index = new_index;
		init_table();
	}

	// The operation-bar selection lives in the frame (a set of positions, see
	// consist_order_frame_t::selected_slots); the cards read it at rebuild.
	// Mark dirty so draw() rebuilds rather than rebuilding inside the click
	// that changed the selection.
	void mark_selection_dirty() { selection_dirty = true; }

	// Move the picker's insertion marker without rebuilding inside the click
	// that changed the selection; draw() rebuilds through selection_dirty.
	// The sign convention matches set_selected_index: positive marks an
	// insert position, negative an append-alternative target.
	void set_picker_index(sint16 new_index) {
		selected_index = new_index;
		selection_dirty = true;
	}
};


class consist_order_frame_t : public gui_frame_t , private action_listener_t
{
	uint16 unique_entry_id=65535;
	player_t* player = nullptr;
	// The owning schedule window and its editing copy (never a live schedule).
	// The owner pointer identifies the target for save/restore; the window
	// does not outlive its owner (the owner's close destroys it).
	schedule_gui_t *owner = nullptr;
	schedule_t *schedule = nullptr;

	uint8 old_entry_count = 0;
	sint64 old_vehicle_assets; // init in init_table()

	halthandle_t halt;

	consist_order_t order;

	cbuffer_t leftover_buf; // explanatory sentence for the leftover-vehicles textarea
	gui_schedule_entry_number_t halt_number;
	gui_label_buf_t lb_halt;

	// [LEFTOVER VEHICLES] Who may take vehicles this order leaves at the stop.
	// The pair of mutually exclusive buttons selects Same or Any; the Choose
	// button opens the shared picker for a named line or consist registered at
	// the stop. The stored recipient is order.available_to_id/flags.
	gui_label_t lb_leftover_vehicles;
	button_t bt_leftover_same, bt_leftover_any, bt_leftover_pick;
	gui_label_buf_t lb_leftover_named;
	cbuffer_t leftover_named_tooltip;
	void update_leftover_selection();

	// [ORDER] The list of vehicles the consist must have.
	cont_order_t cont_order;
	cont_order_overview_t cont_order_overview;
	gui_scrollpane_t scroll_order;
	// Floor for the order pane's minimum height: room for a few card rows
	// even with an empty order (set in init_table; draw caps the pane at
	// this floor or the cards' current height, whichever is larger).
	scr_coord_val order_pane_min_floor = 0;
	scr_coord_val order_pane_cap = -1;
	// Whether the horizontal scrollbar was visible when the window minimum
	// was last computed: a visibility flip alone must also refresh the
	// minimum, because reset_order_min_windowsize reserves the scrollbar's
	// height only while it is visible.
	bool order_pane_xbar = false;
	void reset_order_min_windowsize();
	uint32 old_order_count = 0;
	uint32 old_order_mod_count = 0;

	// [DEPARTURE PREVIEW] The formation that leaves this stop when the order
	// runs, read against the arriving formation position by position: kept,
	// exchanged, replaced or added, with a candidate source named per
	// position. Types only: gui_convoy_formation_t shows live vehicles and
	// cannot serve. Rebuilt when the order, the representative consist or the
	// stop's pool changes (departure_signature).
	gui_label_t lb_departure_preview;
	gui_aligned_container_t cont_departure_preview;
	gui_scrollpane_t scrollx_departure;
	cbuffer_t departure_buf; // consequence and alternation sentences under the strip
	// The cell tooltip texts: gui_image_t and gui_label_t store the pointer,
	// not a copy, so the texts live here until the next rebuild.
	vector_tpl<cbuffer_t*> departure_tooltips;
	uint32 departure_signature = UINT32_MAX_VALUE;
	// Returns whether the preview was rebuilt, so the window can resize.
	bool update_departure_preview();

	// [OPERATIONS] The general authoring controls. They compile the player's
	// action into the ordinary end-state list; no operation is stored.
	convoihandle_t representative_convoy;
	gui_label_buf_t lb_representative;
	cbuffer_t representative_tooltip;
	// Line-bound schedules choose the representative consist here; the entry
	// list is rebuilt when the line's consists change (representative_signature).
	gui_combobox_t representative_selector;
	uint32 representative_signature = 0xFFFFFFFF;
	gui_arriving_formation_t arriving_formation;
	gui_scrollpane_t scrollx_arriving;
	button_t bt_fill_from_representative, bt_replace_operation, bt_attach_operation, bt_detach_operation, bt_clear_selection;
	// Shortcut to the simplified locomotive/horse change wizard for the
	// representative consist. Enabled only when the consist has powered
	// traction with no payload followed by unpowered vehicles with payload.
	button_t bt_change_traction;
	cbuffer_t change_traction_tooltip;
	gui_label_buf_t lb_selected_position;
	sint16 selected_operation_slot = -1;
	// Selected Positions (design P3): the set of positions the operation bar
	// acts on. selected_operation_slot is its first element (the primary) and
	// drives the picker position box and the single-slot verbs; selection_anchor
	// is the last position clicked without shift, the base of a shift-click range.
	vector_tpl<uint32> selected_slots;
	sint16 selection_anchor = -1;
	void set_primary_slot(sint16 i);
	// Compact slot cards (design P4): compact by default; a per-card expander
	// reveals the full control set for that one position.
	bool compact_cards = true;
	vector_tpl<bool> expanded_slots;
	void update_representative();
	void update_change_traction_button();
	void update_operation_bar();
	// The picker's insertion marker follows the position box, but only while
	// the Vehicle picker tab is active; the other tabs show no marker (see
	// the tabs handler in action_triggered).
	void sync_picker_marker();
	bool update_replace_warning();

	// [ORDER CHECK] Whether the list describes a consist that can be formed, and,
	// for an entry that divides or joins a consist, which part of the consist the
	// list describes. Recomputed when the order changes.
	gui_label_buf_t lb_order_check;
	cbuffer_t order_check_buf;
	uint32 checked_mod_count = UINT32_MAX_VALUE;
	uint32 checked_alternative_count = UINT32_MAX_VALUE;
	consist_order_check_t order_check;
	// Recomputes the verdict and explanation when the order changes. Returns
	// whether the displayed text changed, so the window can resize.
	bool update_order_check();

	// filter (common)
	uint8 filter_catg=255; // all
	gui_combobox_t freight_type_c;

	// [VEHICLE PICKER]
	const vehicle_desc_t* selected_vehicle = nullptr;
	slist_tpl<own_vehicle_t> own_vehicles;

	gui_numberinput_t numimp_append_target;
	gui_combobox_t edit_action_selector;
	void init_input_value_range();
	button_t bt_add_vehicle;
	button_t bt_add_rule_slot;
	button_t bt_change_to_type;
	void open_rule_editor(consist_order_t *order, uint32 slot_index, uint32 alt_index);

	button_t bt_sort_order_veh, bt_show_hide_vehicle_filter, bt_connectable_vehicle_filter;
	button_t bt_outdated, bt_obsolete, bt_show_unidirectional;
	button_t bt_show_powered, bt_show_unpowered;
	gui_label_t lb_open_vehicle_filter;
	gui_aligned_container_t cont_picker_frame, cont_vehicle_filter;
	gui_combobox_t engine_filter, vp_sortedby;
	consist_list_t scl_vehicles;
	void build_vehicle_list(); // also update convoy list
	// Check if the vehicle is filtered by UI options or cannot be added to the
	// slot currently targeted in the picker
	bool is_filtered(const vehicle_desc_t *veh_type);

	// [CONVOY COPIER]
	convoihandle_t selected_convoy = convoihandle_t();
	slist_tpl<convoihandle_t> own_convoys;
	// filter
	gui_label_t lb_open_convoy_filter;
	button_t bt_filter_halt_convoy, bt_filter_line_convoy, bt_filter_single_vehicle, bt_show_hide_convoy_filter;
	// Name substring and home depot of the consist list; the depot comes from
	// the dropdown (invalid = no depot filter).
	char name_filter[256] = { 0 };
	gui_textinput_t name_filter_input;
	gui_combobox_t depot_filter;
	koord3d filter_home_depot = koord3d::invalid;
	bool is_convoy_filtered(convoihandle_t cnv);
	gui_combobox_t cc_sortedby;
	gui_aligned_container_t cont_convoy_filter;
	//
	button_t bt_sort_order_cnv, bt_copy_convoy, bt_convoy_detail;
	gui_label_buf_t lb_vehicle_count;
	gui_line_label_t line_label;
	gui_convoi_images_t img_convoy;
	gui_convoy_formation_t formation;
	gui_scrollpane_t scrollx_formation;
	gui_aligned_container_t cont_convoy_copier;
	consist_list_t scl_convoys;
	void update_convoy_info();

	// [LOOSE STOCK] The vehicles at this stop that an order may draw on.
	// Ineligible vehicles are greyed with the reason as the tooltip, rows that
	// fit the selected position are highlighted, and the player's own vehicles
	// get an inline Recipient edit (the committed tool command). "Use type" /
	// "Change to this type" fill or retype the selected slot or add a slot.
	// The rows are rebuilt when the pool, load, readiness, recipient,
	// eligibility or selection changes.
	gui_aligned_container_t cont_loose_stock;
	gui_scrollpane_t scroll_loose_stock;
	uint32 loose_stock_signature = 0xFFFFFFFF;
	vector_tpl<const vehicle_desc_t*> loose_stock_types;
	vector_tpl<button_t*> loose_stock_use_buttons;
	vector_tpl<button_t*> loose_stock_change_buttons;
	// Per-row state aligned with loose_stock_types. donor and index address
	// the vehicle for the recipient tool command; recipient_selector is NULL
	// for another player's vehicles, whose Recipient is read-only.
	struct loose_stock_row_t {
		convoihandle_t donor;
		uint8 index = 0;
		gui_combobox_t *recipient_selector = nullptr;
	};
	vector_tpl<loose_stock_row_t> loose_stock_rows;
	// Heap-allocated row texts (reason tooltips and named-recipient combobox
	// entries): the components store pointers, not copies, so the texts live
	// here until the next rebuild.
	vector_tpl<cbuffer_t*> loose_stock_texts;
	button_t *bt_open_stop_vehicles = nullptr;
	void update_loose_stock();
	void use_loose_stock_type(const vehicle_desc_t *desc);
	void change_slot_to_type(const vehicle_desc_t *desc);

	gui_tab_panel_t tabs;

	// place the components
	void init_table();

	// update components
	void update();

	void save_order();

public:
	consist_order_frame_t(player_t* player=NULL, schedule_gui_t *owner=NULL, uint16 unique_entry_id=65535);
	~consist_order_frame_t();

	const char *get_help_filename() const OVERRIDE { return "consist_order.txt"; }

	void init(schedule_gui_t *owner, uint16 unique_entry_id);

	// Rebind to another schedule window/entry (e.g. the button was pressed in
	// a second schedule window): saves unsaved edits to the old target first,
	// then rebuilds the entry-dependent display. Leaves the window untouched
	// when the new entry is a waypoint, which can carry no consist order.
	void retarget(schedule_gui_t *owner, uint16 unique_entry_id);

	// Select positions for the operation bar: a plain click selects one,
	// shift-click selects the range from the anchor, ctrl-click toggles one.
	// Called by the slot cards and by the picker's position controls.
	void select_operation_slot(uint32 index, uint8 key_mod = 0);
	// Selection-set and card-form queries used by the cards and the overview.
	bool is_slot_selected(uint32 i) const;
	bool is_compact_slot(uint32 i) const;
	void set_slot_expanded(uint32 i, bool expanded);
	// Keep the per-position expanded-card flags aligned when the shifter
	// swaps two neighbouring positions or removes one.
	void swap_expanded(uint32 a, uint32 b);
	void remove_expanded(uint32 i);
	// Keep the Selected Positions with their slots through the same shifter
	// edits: the selection must not slide onto another slot when a lower
	// position is removed or two positions exchange places.
	void selection_after_remove(uint32 i);
	void selection_after_swap(uint32 a, uint32 b);
	void fill_from_representative();
	void open_change_traction();
	void toggle_replace_operation();
	void attach_operation();
	void detach_operation();
	void set_leftover_recipient(uint16 recipient_id, bool is_convoy);
	// Send the recipient tool command for one pool vehicle, with the same
	// validation and command shape as gui_halt_loose_vehicles_t::apply_recipient.
	// Public because the fleet picker model reports through it.
	void set_loose_vehicle_recipient(convoihandle_t donor, uint8 index, uint16 recipient_id, uint8 flags);

	void draw(scr_coord pos, scr_size size) OVERRIDE;

	bool infowin_event(event_t const*) OVERRIDE;

	bool action_triggered(gui_action_creator_t*, value_t v) OVERRIDE;

	void open_vehicle_detail(const vehicle_desc_t* veh_type) const;

	// The working copy of the consist order being edited; the rule editor
	// binds to it when restoring.
	consist_order_t &get_edit_order() { return order; }
	const consist_order_t &get_edit_order_const() const { return order; }
	convoihandle_t get_representative_convoy() const { return representative_convoy; }
	halthandle_t get_edit_halt() const { return halt; }
	schedule_t *get_edit_schedule() const { return schedule; }
	player_t *get_edit_player() const { return player; }
	schedule_gui_t *get_schedule_owner() const { return owner; }
	uint16 get_edit_entry_id() const { return unique_entry_id; }
	// Preconfigure the order from the traction change wizard: replaces the
	// working order, selects the replaced positions and refreshes the view.
	void apply_traction_order(const consist_order_t &new_order, const vector_tpl<uint32> &selected);

	uint32 get_rdwr_id() OVERRIDE { return magic_consist_order_rdwr_dummy; }

	void rdwr(loadsave_t *file) OVERRIDE;
};


// Rule editor window (singleton): edits the hard-constraint ranges of one
// rule-based alternative (specific_vehicle == nullptr). All edits go to a
// working copy, committed to the consist window's order only by OK.
class consist_rule_editor_t : public gui_frame_t, private action_listener_t
{
public:
	enum { LINE_COUNT = 15 };

private:
	player_t *player = nullptr;
	consist_order_t *order = nullptr;
	uint32 slot_index = 0;
	uint32 alt_index = 0;
	waytype_t waytype = invalid_wt;

	// Working copy: committed to the order only by OK.
	vehicle_description_element edit_elem;
	uint8 edit_catg = 0;

	gui_combobox_t engine_selector;
	gui_combobox_t catg_selector;
	vector_tpl<uint8> catg_values; // combo selection -> slot catg_index
	gui_combobox_t class_selector;
	vector_tpl<cbuffer_t*> class_numeric_labels; // stable text for unnamed class entries
	gui_label_buf_t lb_pool; // diagnostic: how many vehicles the rule can draw on
	button_t bt_empty;
	button_t bt_ok, bt_cancel;
	cbuffer_t reason_buf; // stable text for the OK-button tooltip
	button_t bt_use[LINE_COUNT];
	gui_numberinput_t num_min[LINE_COUNT], num_max[LINE_COUNT];
	// Explicit per-line "this line constrains" state. Deliberately NOT derived
	// from the stored bounds: a line can be meaningfully constrained while its
	// bounds still read 0/max (catering 0-5 being the obvious case), and
	// deriving state from values made such ticks revert immediately.
	bool line_used[LINE_COUNT] = {};

	bool structured() const;
	bool valid() const;
	void get_line(uint8 line, uint32 &mn, uint32 &mx) const;
	void set_line(uint8 line, uint32 mn, uint32 mx);
	void init_line_used();
	void sanitise_lines();
	void refresh_line(uint8 line);
	// Category whose class names are meaningful for this rule: the slot's own
	// category for passengers/mail, passengers for the Any wildcard, and 255
	// (no class) for a specific non-classed goods category.
	uint8 class_name_catg() const;
	uint8 class_option_count() const;
	void rebuild_class_list();
	// (Re)build the goods-category combo for the current slot: its options
	// depend on the slot's specific vehicles.
	void build_catg_list();
	// The vehicles a rule may draw on: the player's own fleet plus anything of
	// this way type/category currently buyable new (timeline-aware). Empty when
	// nothing matches.
	void collect_pool(vector_tpl<const vehicle_desc_t*> &out) const;
	bool rule_line_matchable(uint8 line) const;
	uint32 count_line_matches(uint8 line) const;
	void build_line_probe(uint8 line, vehicle_description_element &probe) const;
	void validate();
	void refresh();
	// Per-line span (min and max) of the named attribute over all pool vehicles
	// of this slot's way type and category; used for default ticking values and
	// to cap the input range, so all bounds shown are attainable.
	bool pool_attr_bounds(uint8 line, uint32 &mn, uint32 &mx) const;
	// Editable maximum per line (= pool maximum for that attribute, falling back
	// to the static default), so inputs are never wider than the real range.
	uint32 line_edit_max[LINE_COUNT];

public:
	// The default constructor restores a saved window (see rdwr); it builds
	// the GUI but binds to no order.
	consist_rule_editor_t();
	consist_rule_editor_t(player_t *player_, consist_order_t *order_, uint32 slot, uint32 alt, waytype_t wt);

	const char *get_help_filename() const OVERRIDE { return "consist_order.txt"; }

	void retarget(player_t *player_, consist_order_t *order_, uint32 slot, uint32 alt, waytype_t wt);

	void draw(scr_coord pos, scr_size size) OVERRIDE;

	bool action_triggered(gui_action_creator_t*, value_t v) OVERRIDE;

	uint32 get_rdwr_id() OVERRIDE { return magic_consist_rule_editor; }

	void rdwr(loadsave_t *file) OVERRIDE;
};


// One contiguous traction group in the forward consist: powered vehicles with
// no payload and their compulsory coupling companions (a tender, for example).
struct traction_change_group_t
{
	uint32 start = 0;
	uint32 count = 0;
	uint32 powered_units = 0;
};

struct traction_change_analysis_t
{
	vector_tpl<const vehicle_desc_t*> descs;
	vector_tpl<traction_change_group_t> groups;
	vector_tpl<bool> in_group;
	bool eligible = false;
	bool horses = false;
	uint32 powered_units = 0;
};

enum traction_change_choice_t
{
	traction_choice_none = 0,
	traction_choice_same,
	traction_choice_different,
	traction_choice_flexible
};

// The replacement rule or types chosen in the wizard, used both to build the
// consist order and to find suitable vehicles at the stop or in depots.
struct traction_replacement_spec_t
{
	traction_change_choice_t choice = traction_choice_none;
	vector_tpl<const vehicle_desc_t*> same_types;
	const vehicle_desc_t *target_type = nullptr;
	vehicle_description_element rule;
	bool has_rule = false;
	vehicle_description_element companion_rule;
	uint32 companion_slots = 0;
	waytype_t waytype = invalid_wt;
};

struct traction_spare_context_t
{
	player_t *player = nullptr;
	halthandle_t halt;
	koord3d destination = koord3d::invalid;
	waytype_t waytype = invalid_wt;
	traction_replacement_spec_t spec;
	uint32 needed_units = 0;
	uint32 line_consist_count = 1;
	bool horses = false;
};

// Horizontal strip of vehicle sprites drawn from vehicle descriptors. When
// faded is set the strip uses the existing 50 percent blend mode.
class gui_traction_strip_t : public gui_component_t
{
	vector_tpl<const vehicle_desc_t*> descs;
	bool faded = false;
	signed char player_nr = -1;
	scr_size min_reserved = scr_size(0, 0);
public:
	void set_descs(const vector_tpl<const vehicle_desc_t*> &d) { descs = d; }
	void set_faded(bool f) { faded = f; }
	void set_player_nr(signed char p) { player_nr = p; }
	void set_min_reserved(scr_size s) { min_reserved = s; }
	scr_size get_min_size() const OVERRIDE;
	scr_size get_max_size() const OVERRIDE { return get_min_size(); }
	void draw(scr_coord offset) OVERRIDE;
};

// Simplified locomotive/horses change wizard opened from the Modify consist
// window. It builds an end-state order for the selected change and hands it to
// consist_order_frame_t::apply_traction_order on Commit.
class change_traction_frame_t : public gui_frame_t, private action_listener_t
{
	friend class traction_type_picker_t;
	friend class traction_rule_picker_t;

	player_t *player = nullptr;
	consist_order_frame_t *owner = nullptr;
	halthandle_t halt;
	schedule_t *schedule = nullptr;
	uint16 unique_entry_id = 65535;
	uint8 entry_index = 255;
	waytype_t waytype = invalid_wt;
	koord3d destination = koord3d::invalid;
	convoihandle_t representative;
	traction_change_analysis_t analysis;
	bool line_bound = false;
	uint32 line_consist_count = 1;
	bool mirrored = false;
	bool horses = false;
	bool rec_same = false;
	bool rec_different = false;
	bool rec_flexible = false;

	traction_change_choice_t choice = traction_choice_none;
	const vehicle_desc_t *chosen_type = nullptr;
	vehicle_description_element flexible_rule;
	bool has_flexible_rule = false;

	cbuffer_t same_help_buf, different_help_buf, flexible_help_buf;
	cbuffer_t same_tip_buf, different_tip_buf, flexible_tip_buf;
	gui_label_buf_t lb_replaced;
	gui_traction_strip_t strip_source;
	gui_traction_strip_t strip_replacement;
	button_t bt_same, bt_different, bt_flexible, bt_commit, bt_cancel;

	void init_help_texts();
	void compute_recommendations();
	void build_spec_for_choice(traction_replacement_spec_t &spec) const;
	void build_replacement_preview(const traction_replacement_spec_t &spec, vector_tpl<const vehicle_desc_t*> &out) const;
	void refresh_choice();
	void open_type_picker();
	void open_rule_picker();
	void do_commit();
public:
	change_traction_frame_t(player_t *player_, consist_order_frame_t *owner_);
	void set_chosen_type(const vehicle_desc_t *desc);
	void set_flexible_rule(const vehicle_description_element &rule);
	const char *get_help_filename() const OVERRIDE { return "consist_order.txt"; }
	void draw(scr_coord pos, scr_size size) OVERRIDE;
	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
};

// Simplified specific-type picker for a replacement locomotive or horses.
class traction_type_picker_t : public gui_frame_t, private action_listener_t
{
	player_t *player = nullptr;
	change_traction_frame_t *host = nullptr;
	waytype_t waytype = invalid_wt;
	vector_tpl<const vehicle_desc_t*> candidates;
	consist_list_t scl_types;
	gui_image_t img_selected;
	gui_label_buf_t lb_selected;
	button_t bt_choose, bt_cancel;
	void build_candidates();
	void update_selected();
public:
	traction_type_picker_t(player_t *player_, change_traction_frame_t *host_);
	const char *get_help_filename() const OVERRIDE { return "consist_order.txt"; }
	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
};

// Compact rule picker for a flexible replacement. It constrains the traction
// type and the performance bounds relevant to a locomotive or horse.
class traction_rule_picker_t : public gui_frame_t, private action_listener_t
{
public:
	enum { COMPACT_LINE_COUNT = 6 };
private:
	player_t *player = nullptr;
	change_traction_frame_t *host = nullptr;
	waytype_t waytype = invalid_wt;
	gui_combobox_t engine_selector;
	button_t bt_use[COMPACT_LINE_COUNT];
	gui_numberinput_t num_min[COMPACT_LINE_COUNT], num_max[COMPACT_LINE_COUNT];
	bool line_used[COMPACT_LINE_COUNT] = {};
	gui_label_buf_t lb_matches;
	button_t bt_ok, bt_cancel;
	cbuffer_t matches_buf;

	bool build_rule(vehicle_description_element &rule);
	uint32 count_matches(const vehicle_description_element &rule);
	void refresh_lines();
	void validate();
	void init_controls();
public:
	traction_rule_picker_t(player_t *player_, change_traction_frame_t *host_);
	const char *get_help_filename() const OVERRIDE { return "consist_order.txt"; }
	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
};

// Warning that no suitable spare is present, inviting the player to set up
// spare vehicles at the stop. The context is copied so the prompt outlives the
// wizard.
class traction_spare_prompt_t : public gui_frame_t, private action_listener_t
{
	traction_spare_context_t context;
	cbuffer_t message_buf;
	button_t bt_setup, bt_close;
public:
	traction_spare_prompt_t(const traction_spare_context_t &context_);
	const char *get_help_filename() const OVERRIDE { return "consist_order.txt"; }
	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
};

// Helper dialogue listing suitable vehicles in depots connected to the
// destination stop and letting the player select them for a special consignment
// to the stop. It also opens a depot window beside itself for buying stock.
class traction_spares_frame_t : public gui_frame_t, private action_listener_t
{
	struct spare_unit_t
	{
		depot_t *depot = nullptr;
		bool is_convoy = false;
		uint16 convoy_id = 0;
		uintptr_t key = 0;
		uint32 powered_units = 0;
		vector_tpl<vehicle_t*> vehicles;
		vector_tpl<const vehicle_desc_t*> descs;
		cbuffer_t label;
	};
	traction_spare_context_t context;
	gui_aligned_container_t cont_entries;
	gui_scrollpane_t scroll_entries;
	cbuffer_t instruction_buf;
	gui_label_buf_t lb_status;
	button_t bt_send, bt_cancel;
	vector_tpl<spare_unit_t*> units;
	vector_tpl<button_t*> unit_buttons;
	vector_tpl<depot_t*> depot_button_depots;
	vector_tpl<button_t*> depot_buttons;
	vector_tpl<uintptr_t> selected_keys;
	uint32 stock_signature = 0xFFFFFFFF;
	bool rebuild_requested = true;
	cbuffer_t status_buf;

	void update_entries();
	void update_status();
	bool selected_entry(const spare_unit_t *unit) const;
	uint32 selected_units() const;
	void open_depot_beside(depot_t *depot);
	bool dispatch();
public:
	traction_spares_frame_t(const traction_spare_context_t &context_);
	~traction_spares_frame_t();
	const char *get_help_filename() const OVERRIDE { return "consist_order.txt"; }
	void draw(scr_coord pos, scr_size size) OVERRIDE;
	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;
};

#endif
