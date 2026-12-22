/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_COMPONENTS_GUI_CONVOY_ASSEMBLER_H
#define GUI_COMPONENTS_GUI_CONVOY_ASSEMBLER_H


#include "action_listener.h"
#include "gui_aligned_container.h"
#include "gui_button.h"
#include "gui_combobox.h"
#include "gui_divider.h"
#include "gui_image.h"
#include "gui_image_list.h"
#include "gui_label.h"
#include "gui_scrollpane.h"
#include "gui_tab_panel.h"
#include "gui_table.h"
#include "gui_speedbar.h"
#include "../gui_theme.h"
#include "../vehicle_class_manager.h"

#include "gui_container.h"
#include "gui_vehicle_capacitybar.h"

#include "../../convoihandle_t.h"

#include "../../descriptor/vehicle_desc.h"

#include "gui_action_creator.h"

#include "../../tpl/ptrhashtable_tpl.h"
#include "../../tpl/vector_tpl.h"
#include "../../utils/cbuffer_t.h"

#define VEHICLE_FILTER_RELEVANT 1
#define VEHICLE_FILTER_GOODS_OFFSET 2

class vehicle_t;
class second_hand_listing_t;

// Append the names of the categories in a coupling-constraint set, separated by ", ".
void append_coupling_category_names(cbuffer_t &buf, coupling_constraints_mask set);


// Append the coupling constraint rows of both faces to a table laid out in
// three columns: an icon column and a two-column label area. Face headings,
// the Requires/Requires one of/Provides sub-headings and one row per category
// carry the pakset glyphs and short names; the long description is the row
// tooltip. The table is hidden by the caller when the type declares none.
void add_coupling_constraint_rows(gui_aligned_container_t *table, const vehicle_desc_t *veh_type);


/**
 * Append the coupling conditions of both faces to a specification as a
 * full-width block. The block is a two-column table with one row per face: the
 * face heading with its glyph, then that face's groups table. The groups table
 * has a label column and three item columns, so one row for each group
 * (Requires, Requires one of, Provides) puts the group heading in the label
 * column and carries up to three categories along the row; a group costs one row
 * per three categories instead of one row per category, and the item columns
 * share the window width. Categories carry the pakset glyph and short name, and
 * the pakset description is the row tooltip. The caller adds the block only
 * when the type declares a coupling condition.
 */
void add_coupling_constraint_columns(gui_aligned_container_t *spec, const vehicle_desc_t *veh_type);

class gui_vehicle_spec_t : public gui_aligned_container_t, private action_listener_t
{
	const vehicle_desc_t *veh_type;
	// The vehicle instance whose condition is shown, or NULL for a purchase-list
	// vehicle that has no instance yet.
	const vehicle_t *vehicle = NULL;
	const second_hand_listing_t *second_hand_listing = NULL;
	sint64 second_hand_delivery_cost = 0;
	sint64 second_hand_coupled_cost = 0;
	uint8 second_hand_coupled_count = 0;
	// True when the specification describes a loose vehicle already in the
	// depot's stock rather than a new purchase.
	bool stock_vehicle = false;

	// Text of the Fuel rate tooltip, which names the reference speed and
	// reference mass of the shown vehicle. A component holds only a pointer to
	// its tooltip, so the buffer must outlive the components built by update().
	cbuffer_t fuel_rate_tooltip;

	bool is_secondary_view = false;
	// A host with a constrained width, such as the Fleet Management detail
	// pane, can omit the depot's extra minimum-width margin.
	bool compact_width = false;
	button_t bt_main_view, bt_secondary_view;
	void build_secondary_view(uint16 current_livery);

	// update spac
	// current_livery=65535 means not convoy vehicle => use depot's value
	// availability=255 means use the descriptor's starting availability
	void update(uint8 action, sint64 value, uint16 current_livery=65535, uint8 availability=255);
public:
	gui_vehicle_spec_t(const vehicle_desc_t* v=NULL);

	// NULL=clear, resale value is used only in va_sell mode. A non-NULL
	// vehicle instance supplies the condition rows for an existing vehicle.
	// A non-NULL listing supplies the market price, seller and listing date.
	void set_vehicle(const vehicle_desc_t* v = NULL, uint8 action = 0, uint16 current_livery = 65535, sint64 resale_value=0, uint8 availability=255, const vehicle_t *veh = NULL, const second_hand_listing_t *listing = NULL, sint64 delivery_cost = 0, sint64 coupled_cost = 0, uint8 coupled_count = 0, bool stock = false)
	{
		veh_type = v; vehicle = veh; second_hand_listing = listing; second_hand_delivery_cost = delivery_cost;
		second_hand_coupled_cost = coupled_cost; second_hand_coupled_count = coupled_count; stock_vehicle = stock;
		update(action, resale_value, current_livery, availability);
	}

	// Omit the extra D_BUTTON_WIDTH minimum-width margin. The three-column
	// layout and all content are unchanged; a constrained host fits without a
	// horizontal scrollbar.
	void set_compact_width(bool yesno) { compact_width = yesno; }

	// Apply the margins for the current compact_width setting. A table layout
	// clears a child's margins when the child is added, so a host that adds the
	// specification directly to a table calls this after add_component().
	void apply_margins();

	bool action_triggered(gui_action_creator_t *comp, value_t) OVERRIDE;

	scr_size get_max_size() const OVERRIDE;
};


class gui_vehicles_capacity_info_t : public gui_aligned_container_t
{
	accommodation_summary_t accommodations;
	uint8 old_vehicle_count = 0;
	vector_tpl<const vehicle_desc_t *> *vehicles;

public:
	gui_vehicles_capacity_info_t(vector_tpl<const vehicle_desc_t *> *vehicles);

	void update_accommodations();

	void init_table();

	void draw(scr_coord offset) OVERRIDE;

	using gui_aligned_container_t::get_min_size;
	scr_size get_max_size() const OVERRIDE { return scr_size::inf; }
};


class gui_vehicle_bar_legends_t : public gui_aligned_container_t
{
public:
	gui_vehicle_bar_legends_t();
};


/**
 * Host pane for the vehicle specification.
 *
 * The pane keeps a viewport whose height is the larger of half the theme's
 * default window height and 30 label rows plus the bottom margin. A
 * specification taller than that viewport scrolls vertically inside it, so the
 * pane's height never changes with the hovered vehicle and the layout stays
 * still while the pointer moves across the vehicle list. Horizontal scrolling is
 * disabled; the frame's minimum width is derived from the specification content
 * so the three columns fit instead of scrolling sideways.
 *
 * The depot window uses this mode with the reserve height. Its specification
 * includes the full-width coupling block, so a type with many coupling
 * categories can exceed the reserve; the vertical bar then appears and the
 * pointer over the pane keeps the specification in place, which makes the bar
 * usable. A host with more fixed controls around the arranger, such as the
 * Replace window, calls `gui_convoy_assembler_t::fit_spec_viewport()` instead,
 * so the vehicle list receives the height that remains.
 */
class gui_vehicle_spec_scrollpane_t : public gui_scrollpane_t
{
	scr_coord_val fixed_height;
	scr_coord_val reserve_height;

public:
	gui_vehicle_spec_scrollpane_t(gui_component_t *comp) : gui_scrollpane_t(comp, false, true)
	{
		// Reserve one more line than the common three-column specification plus
		// its bottom margin. Without that line, a vehicle with an overcrowded
		// capacity row is a few pixels taller than the viewport and the
		// scrollpane shows a vertical scrollbar at the default window size.
		// The reserve includes one overhaul interval row per configured limit
		// (distance, time and flight cycles) and the overhaul cost row.
		reserve_height = max(D_DEFAULT_HEIGHT / 2, D_LABEL_HEIGHT * 30 + D_MARGIN_BOTTOM);
		fixed_height = reserve_height;
	}

	scr_size get_min_size() const OVERRIDE { return scr_size(comp->get_min_size().w + D_H_SPACE, fixed_height); }
	scr_size get_max_size() const OVERRIDE { return scr_size(gui_scrollpane_t::get_max_size().w, fixed_height); }

	/// The height the specification content needs, including the three
	/// columns, the coupling block and the legend.
	scr_coord_val get_content_height() const { return comp->get_min_size().h; }

	/// Set the fixed viewport height. A host that surrounds the arranger with
	/// its own controls uses this to size the pane to the specification
	/// content, so the pane does not reserve space that the vehicle list can
	/// use. A taller specification scrolls inside the fixed viewport.
	void set_fixed_height(scr_coord_val height) { fixed_height = height; }

	/// Recompute the child size and the bar state after the specification
	/// content has been rebuilt.
	void update_content_size() { set_size(get_size()); }
};

/**
 * Host for the replacement-mode assembler. The assembler uses these methods to
 * read the source Consist, the player's depot traction types and the owner
 * number, to ask the host to refresh its cost preview, and to report a vehicle
 * chosen in single-type mode.
 */
class gui_convoy_assembler_host_t
{
public:
	virtual ~gui_convoy_assembler_host_t() {}
	virtual convoihandle_t get_convoy() const = 0;
	virtual uint16 get_traction_types() const = 0;
	virtual uint8 get_player_nr() const = 0;
	virtual void update_data() = 0;

	/**
	 * False when the host shows the edited composition in its own image strip,
	 * as the Replace window does in its Replacement consist column. The
	 * arranger then leaves out its formation strip, vehicle counts, summary
	 * and capacity pane, so the composition appears once in the host window
	 * and the vehicle list has more height. The host forwards clicks on its
	 * own strip to image_from_convoi_list() to keep the remove interaction.
	 */
	virtual bool show_composition_preview() const { return true; }

	/**
	 * Called instead of adding a vehicle to the composition when the assembler
	 * runs in single-type mode. The Replace type tab uses this mode so that a
	 * click on a vehicle in the depot-style list chooses that type.
	 */
	virtual void single_type_selected(const vehicle_desc_t *) {}

	/**
	 * False for a type that the host cannot use as the single chosen type.
	 * The assembler then leaves the type out of the vehicle list. This filter
	 * applies only to the list of types to choose from; it never removes a
	 * vehicle from a composition.
	 */
	virtual bool single_type_accepts(const vehicle_desc_t *) const { return true; }
};

/**
 * Tab panel for the assembler's vehicle lists. Its minimum height uses the
 * active page's content height, not the tallest page's, so a tab with fewer
 * listed vehicles leaves the spare height to the specification pane and the
 * host window instead of padding the list with empty space.
 */
class convoy_assembler_tab_panel_t : public gui_tab_panel_t
{
public:
	scr_size get_min_size() const OVERRIDE
	{
		const scr_size base = gui_tab_panel_t::get_min_size();
		gui_component_t *const page = get_aktives_tab();
		if (page == NULL)
		{
			return base;
		}
		const scr_size page_min = page->get_min_size();
		// The vehicle tabs are text tabs, so their title row is one line.
		const scr_coord_val title = max(gui_tab_panel_t::header_vsize,
			(scr_coord_val)(LINESPACE + D_V_SPACE));
		return scr_size(max(base.w, page_min.w), title + page_min.h);
	}
};

/**
 * This class allows the player to assemble a convoy from vehicles.
 * The code was extracted from depot_frame_t and adapted by isidoro
 *   in order to be used elsewhere if needed (Jan-09).
 * The author markers of the original code have been preserved when
 *   possible.
 */
class gui_convoy_assembler_t : public gui_aligned_container_t, public gui_action_creator_t, private action_listener_t
{
public:
	/**
	 * Parameters to determine layout and behaviour of convoy images.
	 * Originally in simdepot.h.  Based in the code of:
	 */
	static scr_coord get_placement(waytype_t wt);
	static scr_coord get_grid(waytype_t wt);

	static bool show_all;               // show available vehicles (same for all depot)
	static bool show_new;               // show new vehicles in the purchase list
	static bool show_second_hand;       // show second-hand vehicles in the purchase list
	static bool show_outdated_vehicles; // shoe vehicled that production is stopped but not increase maintenance yet.
	static bool show_obsolete_vehicles; // (same for all depot)

	static sint16 sort_by_action;
	static bool sort_reverse;

	uint8 veh_action = va_append;

private:
	waytype_t way_type;
	bool way_electrified;

	uint16 livery_scheme_index=UINT16_MAX;

	// The selected convoy so far...
	vector_tpl<const vehicle_desc_t *> vehicles;

	// If this is used for a depot, which depot_frame manages, else NULL
	class depot_frame_t *depot_frame;
	gui_convoy_assembler_host_t *replace_frame;

	// True when a click chooses one vehicle type instead of adding a vehicle to
	// a composition. The Replace type tab uses this mode.
	bool single_type_mode = false;
	// Label of the vehicle action selector, hidden in single-type mode.
	gui_label_t lb_action;

	// [CONVOI]
	vector_tpl<gui_image_list_t::image_data_t*> convoi_pics;
	gui_image_list_t convoi;
	gui_label_t lb_makeup;

	gui_aligned_container_t cont_convoi, cont_convoi_capacity;
	gui_scrollpane_t scrollx_convoi, scrolly_convoi_capacity;

	button_t bt_class_management;
	gui_convoy_loading_info_t capacity_info;

	gui_label_buf_t lb_convoi_count;
	gui_label_buf_t lb_convoi_count_fluctuation;
	gui_label_buf_t lb_convoi_tiles;
	gui_tile_occupancybar_t tile_occupancy;
	sint8 new_vehicle_length;

	// convoy spec
	gui_image_t img_alert_speed, img_alert_power;
	gui_aligned_container_t cont_convoi_spec;
	// The four-column consist summary table. The staff rows are rows of this
	// table, appended and removed by update_convoi_staff().
	gui_aligned_container_t *convoi_spec_table = NULL;
	// The dynamic components of the staff rows, owned by convoi_spec_table.
	vector_tpl<gui_component_t*> convoi_staff_components;
	// The staff figures last shown, so rows are rebuilt only when they change;
	// update_convoi() also runs from a draw path.
	cbuffer_t staff_summary_signature;
	void update_convoi_staff();
	gui_table_cell_buf_t lb_convoi_speed;
	gui_table_cell_buf_t lb_convoi_cost;
	gui_table_cell_buf_t lb_convoi_maintenance;
	gui_table_cell_buf_t lb_convoi_power;
	gui_table_cell_buf_t lb_convoi_weight;
	gui_table_cell_buf_t lb_convoi_brake_force;
	gui_table_cell_buf_t lb_convoi_brake_distance;
	gui_table_cell_buf_t lb_convoi_axle_load;
	gui_table_cell_buf_t lb_convoi_rolling_resistance;
	gui_table_cell_buf_t lb_convoi_way_wear;
	gui_table_cell_buf_t lb_convoi_range;
	gui_table_cell_buf_t lb_convoi_replenishment;
	gui_table_cell_buf_t lb_convoi_accel_time;
	// The staff heading cells sit in the summary table row with the
	// replenishment cells; update_convoi_staff() refreshes their values.
	gui_table_cell_buf_t *convoi_staff_total = NULL;
	gui_table_cell_buf_t *convoi_staff_cost_total = NULL;


	// [VEHICLE LIST]
	convoy_assembler_tab_panel_t tabs;
	vector_tpl<gui_image_list_t::image_data_t*> pas_vec;
	vector_tpl<gui_image_list_t::image_data_t*> pas2_vec;
	vector_tpl<gui_image_list_t::image_data_t*> electrics_vec;
	vector_tpl<gui_image_list_t::image_data_t*> locos_vec;
	vector_tpl<gui_image_list_t::image_data_t*> waggons_vec;

	gui_image_list_t pas;
	gui_image_list_t pas2;
	gui_image_list_t electrics;
	gui_image_list_t locos;
	gui_image_list_t waggons;
	gui_scrollpane_t scrolly_pas;
	gui_scrollpane_t scrolly_pas2;
	gui_scrollpane_t scrolly_electrics;
	gui_scrollpane_t scrolly_locos;
	gui_scrollpane_t scrolly_waggons;

	// text for the tabs is defaulted to the train names
	static const char * get_electrics_name(waytype_t wt);
	static const char * get_passenger_name(waytype_t wt);
	static const char * get_zieher_name(waytype_t wt);
	static const char * get_haenger_name(waytype_t wt);
	static const char * get_passenger2_name(waytype_t wt);

	// [FILTER]
	static char name_filter_value[64];
	gui_textinput_t name_filter_input;

	gui_combobox_t vehicle_filter;

	button_t bt_show_all;
	button_t bt_show_new;
	button_t bt_show_second_hand;
	button_t bt_outdated;
	button_t bt_obsolete;

	gui_combobox_t sort_by;
	button_t sort_order;

	// [MODE SELECTOR]
	gui_combobox_t action_selector;

	/**
	 * A helper map to update loks_vec and waggons_Vec. All entries from
	 * loks_vec and waggons_vec are referenced here.
	 */
	typedef ptrhashtable_tpl<vehicle_desc_t const*, gui_image_list_t::image_data_t*, N_BAGS_LARGE> vehicle_image_map;
	vehicle_image_map vehicle_map;

	// Second-hand listing behind each image-list entry.
	ptrhashtable_tpl<gui_image_list_t::image_data_t*, second_hand_listing_t*, N_BAGS_LARGE> second_hand_map;

	// Representative loose vehicle behind each stock entry. One entry is shown
	// per vehicle type; its count badge is the number of loose vehicles.
	ptrhashtable_tpl<gui_image_list_t::image_data_t*, vehicle_t*, N_BAGS_LARGE> stock_map;
	// Changes when the depot's loose vehicle list changes, so the stock entries
	// can be rebuilt after a purchase or disposal.
	uint32 stock_signature = 0xFFFFFFFFu;
	uint32 calc_stock_signature() const;

	/**
	 * Update the info text for the vehicle the mouse is over - if any.
	 */
	void update_vehicle_info_text(scr_coord pos);
	//void update_vehicle_info_text() { update_vehicle_info_text(pos); }

	// cache old values
	const vehicle_desc_t *old_veh_type;
	const vehicle_t *old_vehicle = NULL;
	// A replacement host hides the arranger's own formation strip and shows
	// the composition in its own preview strips instead. The host reports the
	// vehicle under the mouse in those strips here, and the specification
	// follows it exactly as it follows the depot's formation strip.
	const vehicle_desc_t *host_strip_hover_desc = NULL;
	const vehicle_t *host_strip_hover_vehicle = NULL;
	uint8 host_strip_hover_availability = 255;
	uint16 host_strip_hover_livery = 65535;
	const second_hand_listing_t *old_second_hand_listing = NULL;
	uint8 old_availability = 255;

	// add a single vehicle (helper function)
	void add_to_vehicle_list(const vehicle_desc_t *info);
	// Apply the commodity and name filters used by the purchase list.
	bool vehicle_matches_list_filter(const vehicle_desc_t *info) const;
	// Add one second-hand listing to the appropriate vehicle tab.
	void add_second_hand_to_vehicle_list(second_hand_listing_t *listing);
	// Return the tab vector selected by the vehicle type.
	vector_tpl<gui_image_list_t::image_data_t*> *get_vehicle_tab(const vehicle_desc_t *info);
	// Append an image-list entry to the tab selected by the vehicle type.
	void append_to_vehicle_tab(const vehicle_desc_t *info, gui_image_list_t::image_data_t *img_data);
	// Insert a stock or second-hand entry beside the entries of the same type
	// so the new, stock and second-hand versions are visible together.
	void insert_vehicle_tab_entry(const vehicle_desc_t *info, gui_image_list_t::image_data_t *img_data);
	// Add one entry per loose vehicle type, carrying the number in stock.
	void add_stock_to_vehicle_list();

	// Handle a click on a vehicle in the purchase list.
	void image_from_storage_list(gui_image_list_t::image_data_t *image_data);

	// Show, in the one notice row, why the hovered candidate cannot be added.
	void update_candidate_notice(const vehicle_desc_t *candidate, const vehicle_t *candidate_instance, bool axle_load_limited);

	// Whether the vehicle at index in the composition being assembled is turned round.
	bool is_vehicle_reversed(uint8 index) const;
	uint8 last_index() const { return (uint8)(vehicles.get_count() - 1); }

	// [UNDER TABS]
	gui_label_buf_t lb_candidate_notice;
	// Text of lb_candidate_notice, kept so the label's tooltip can point to it
	// after update_candidate_notice returns.
	cbuffer_t candidate_notice_tooltip;

	gui_vehicle_spec_t cont_vspec;
	gui_vehicle_spec_scrollpane_t scroll_vspec;

	vector_tpl<uint16> livery_scheme_indices;
	gui_aligned_container_t cont_livery;
	gui_combobox_t livery_selector;
	gui_label_buf_t lb_livery_counter;

	/* color bars for current convoi: */
	void set_vehicle_bar_shape(gui_image_list_t::image_data_t *pic, const vehicle_desc_t *v);

	// Reflects changes when upgrading to the target vehicle
	void init_convoy_color_bars(vector_tpl<const vehicle_desc_t *>*vehs);

	// Add a consist-summary header with a specification symbol when one exists.
	gui_table_header_t *add_consist_spec_header(const char *text, const skin_desc_t *symbol);

	// returns the image_id of the latest available livery of the vehicle
	image_id get_latest_available_livery_image_id(const vehicle_desc_t *vinfo);

	// helper function for replace dialog since depot dialog is based on convoy but replace dialog is based on vehicles.
	// Execute the same process as depot dialog, automatically remove the continuous vehicles from vehicles.
	// Returns the number of vehicles removed in the case of execute = false for the purpose of using in the UI.
	// Also responsible for processing display changes related to deselect the vehicle.
	int remove_vehicle_at(uint8 car_nr, bool execute=true);

public:
	enum {
		va_append,
		va_insert,
		va_sell,
		va_upgrade
	};

	// Last selected vehicle filter
	static int selected_filter;

	gui_convoy_assembler_t(depot_frame_t *frame);
	gui_convoy_assembler_t(gui_convoy_assembler_host_t *frame);

	void clear_vectors();
	virtual ~gui_convoy_assembler_t();

	void init(waytype_t wt, signed char player_nr, bool electrified = true);

	/**
	 * Choose a single vehicle type instead of building a composition. The
	 * vehicle list, filters, tabs and specification pane remain the depot's
	 * interface; a click on a vehicle reports the type to the host through
	 * gui_convoy_assembler_host_t::single_type_selected(). Call before init().
	 */
	void set_single_type_mode(bool value) { single_type_mode = value; }

	/**
	 * Update texts, image lists and buttons according to the current state.
	 */
	// update [CONVOI] data
	void update_convoi();

private:
	// update vehicles colorbar
	// ** do not call this from depot frame! ** //
	void update_data();
	void update_tabs();
	// Show the first vehicle of the active tab after the lists are rebuilt, so
	// the specification panel always reserves its layout space.
	void set_default_spec();

	// just update vehicle livery image
	void update_livery();

public:
	/**
	 * Create and fill vehicle vectors (for all tabs)
	 */
	void build_vehicle_lists();

	/* Getter/setter methods */

	inline vector_tpl<const vehicle_desc_t *>* get_vehicles() { return &vehicles; }
	inline const vector_tpl<gui_image_list_t::image_data_t* >* get_convoi_pics() const { return &convoi_pics; }
	void set_vehicles(convoihandle_t cnv);
	void set_vehicles(const vector_tpl<const vehicle_desc_t *>* vv);

	/**
	 * Handle a click on position nr of the composition image strip: remove
	 * that vehicle, or in a depot the depot's removal rule. A host that shows
	 * the composition in its own image strip forwards that strip's clicks
	 * here, so the interaction stays the same as in the depot window.
	 */
	void image_from_convoi_list(uint nr);

	void set_panel_width();

	/**
	 * Fit the specification viewport and the vehicle list into the height the
	 * host can give the arranger. The specification keeps its content height
	 * plus D_MARGIN_BOTTOM, capped so the vehicle list keeps one row; the
	 * vehicle list takes the remaining height up to its content height and
	 * scrolls when its content is taller. Call again when the host layout, the
	 * list content or the screen size changes.
	 */
	void fit_spec_viewport(scr_coord_val available_height);

	/**
	 * Widen the depot window so that the specification of the vehicle under the
	 * pointer fits in its viewport, which does not scroll sideways. Call after
	 * the specification content has been rebuilt. The window only grows.
	 */
	void fit_spec_width();

	void draw(scr_coord offset) OVERRIDE;

	bool action_triggered(gui_action_creator_t *comp, value_t extra) OVERRIDE;
	bool infowin_event(const event_t *ev) OVERRIDE;

	void set_electrified(bool ele);

	// update selectors and lists if available
	void check_livery_scheme_index(uint16 test_index);

	uint16 get_livery_scheme_index() { return livery_scheme_index; }

	// for save and reload
	int get_current_tab_index() const { return tabs.get_active_tab_index(); }
	void set_current_tab_index(int idx) { tabs.set_active_tab_index(idx); }

	void set_spec(const vehicle_desc_t *veh_type) { cont_vspec.set_vehicle(veh_type, 0, 0); }

	/**
	 * Omit the extra D_BUTTON_WIDTH minimum-width margin from the
	 * specification pane, so a host with a constrained width fits the pane
	 * without a horizontal scrollbar. The layout and content are unchanged.
	 */
	void set_compact_spec(bool yesno) { cont_vspec.set_compact_width(yesno); }

	/**
	 * Mark the list entry of the given new vehicle type as selected and clear
	 * the selection mark on every other new type in the list. The selected
	 * entry is drawn with a persistent selection background, so the list shows
	 * which type the host has chosen. A NULL desc clears every mark. Stock and
	 * second-hand entries are separate list entries and are not affected.
	 */
	void set_selected_type(const vehicle_desc_t *desc);

	/**
	 * Report the vehicle under the mouse in the host's own preview strip, or
	 * NULL when the mouse is over neither of the host's strips. Only a host
	 * that hides the arranger's formation section calls this; the depot window
	 * reads its own formation strip instead. A non-NULL vehicle instance
	 * supplies the condition rows of an existing vehicle.
	 */
	void set_host_strip_hover(const vehicle_desc_t *desc, const vehicle_t *veh = NULL, uint8 availability = 255, uint16 livery = 65535)
	{
		host_strip_hover_desc = desc;
		host_strip_hover_vehicle = veh;
		host_strip_hover_availability = availability;
		host_strip_hover_livery = livery;
	}
};

/**
 * A picker grid of vehicle types with a specification pane below it.
 *
 * The grid shows one small vehicle picture per type, wrapped into several
 * rows. The specification pane shows the full specification of the type
 * under the mouse, so a host can offer a choice of types without the depot
 * window. The host replaces the types with set_types(), bounds the grid with
 * set_grid_width() and the specification viewport with set_spec_height().
 * The component lays out the grid above the specification in one column.
 */
class gui_vehicle_type_grid_t : public gui_aligned_container_t
{
	vector_tpl<gui_image_list_t::image_data_t*> pics;
	vector_tpl<const vehicle_desc_t*> types;

	gui_image_list_t list;
	gui_scrollpane_t scroll;
	gui_vehicle_spec_t spec;
	gui_vehicle_spec_scrollpane_t scroll_spec;

	// Type whose specification the pane shows, or NULL when the grid is empty.
	const vehicle_desc_t *shown = NULL;

	// Delete the picture entries, empty both lists and clear the pane.
	void clear_types();

public:
	gui_vehicle_type_grid_t();
	~gui_vehicle_type_grid_t();

	/**
	 * Replace the shown types. wt selects the picture grid and placement that
	 * the depot window uses for that waytype, and player_nr selects the player
	 * colour of the pictures. The first type is shown in the specification
	 * pane until the mouse hovers another type. An empty list clears the pane.
	 */
	void set_types(const vector_tpl<const vehicle_desc_t*> &new_types, waytype_t wt, sint8 player_nr);

	/**
	 * Bound the width that gui_image_list_t uses to wrap the picture grid, so
	 * the pictures occupy several rows instead of one long row. The width
	 * includes the list border; the number of columns is
	 * (w - 2 * gui_image_list_t::BORDER) / grid width.
	 */
	void set_grid_width(scr_coord_val w) { list.set_max_width(w); }

	/**
	 * Set the height of the specification viewport. A specification taller
	 * than this height scrolls vertically inside the viewport.
	 */
	void set_spec_height(scr_coord_val h) { scroll_spec.set_fixed_height(h); }

	/// The height the specification currently shown in the pane needs.
	scr_coord_val get_spec_content_height() const { return scroll_spec.get_content_height(); }

	/**
	 * Show the specification of the type under the mouse before drawing.
	 * When the mouse leaves the grid, the pane keeps the last type it showed.
	 */
	void draw(scr_coord offset) OVERRIDE;
};

#endif
