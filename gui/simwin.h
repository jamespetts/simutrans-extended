/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

/*
 * The function implements a WindowManager 'Object'
 * There's only one WindowManager
 */

#ifndef GUI_SIMWIN_H
#define GUI_SIMWIN_H


#include "../simtypes.h"
#include "../simconst.h"
#include "../display/scr_coord.h"

#include <stddef.h> // for ptrdiff_t


/*
 * The function implements a WindowManager 'Object'
 */


class karte_t;
class scr_coord;
class loadsave_t;
class gui_frame_t;
class gui_component_t;
class tooltip_t;
struct event_t;

/* Types for the window */
enum wintype {
	w_info          = 1 << 0, // A info window
	w_do_not_delete = 1 << 1, // A window whose GUI object should not be deleted on close
	w_no_overlap    = 1 << 2, // try to place it below a previous window with the same flag
	w_time_delete   = 1 << 3  // deletion after MESG_WAIT has elapsed
};
ENUM_BITSET(wintype)


enum magic_numbers {
	magic_none     = -1,
	magic_reserved = 0,

	// from here on, delete second 'new'-ed object in create_win
	magic_settings_frame_t,
	magic_sprachengui_t,
	magic_themes,
	magic_welt_gui_t,
	magic_climate,
	magic_reliefmap,
	magic_farbengui_t,
	magic_color_gui_t,
	magic_ki_kontroll_t,
	magic_optionen_gui_t,
	magic_sound_kontroll_t,
	magic_load_t,
	magic_save_t,
	magic_railtools,
	magic_monorailtools,
	magic_tramtools, // Dario: Tramway
	magic_roadtools,
	magic_shiptools,
	magic_airtools,
	magic_specialtools,
	magic_listtools,
	magic_edittools,
	magic_slopetools,
	magic_label_frame,
	magic_city_info_t,
	magic_citylist_frame_t,
	magic_mainhelp,

	// player dependent stuff => 16 times present
	magic_finances_t,
	magic_convoi_list        = magic_finances_t         + MAX_PLAYER_COUNT,
	magic_convoi_list_filter = magic_convoi_list        + MAX_PLAYER_COUNT,
	magic_line_list          = magic_convoi_list_filter + MAX_PLAYER_COUNT,
	magic_halt_list          = magic_line_list          + MAX_PLAYER_COUNT,
	magic_line_management_t  = magic_halt_list          + MAX_PLAYER_COUNT,
	magic_ai_options_t       = magic_line_management_t  + MAX_PLAYER_COUNT,
	//magic_ai_selector      = magic_ai_options_t       + MAX_PLAYER_COUNT,
	magic_pwd_t              = magic_ai_options_t       + MAX_PLAYER_COUNT,
	magic_jump               = magic_pwd_t              + MAX_PLAYER_COUNT,
	magic_headquarter        = magic_jump               + MAX_PLAYER_COUNT,

	// normal stuff
	magic_curiositylist,
	magic_factorylist,
	magic_goodslist,
	magic_messageframe,
	magic_message_options,
	magic_scenario_frame,
	magic_scenario_info,
	magic_edit_factory,
	magic_edit_attraction,
	magic_edit_house,
	magic_edit_tree,
	magic_bigger_map,
	magic_labellist,
	magic_station_building_select,
	magic_server_frame_t,
	magic_pakset_info_t,
	magic_schedule_rdwr_dummy, // only used to save/load schedules
	magic_line_schedule_rdwr_dummy, // only used to save/load line schedules
	magic_line_color_gui_t,
	magic_motd,
	magic_factory_info, // only used to load/save
	magic_factory_legend,
	magic_font,
	magic_soundfont, // only with USE_FLUIDSYNTH_MIDI
	magic_edit_groundobj,
	magic_signal_connector_gui_t,
	magic_player_ranking,

	// magic numbers with big jumps between them
	magic_convoi_info,
	magic_convoi_detail       = magic_convoi_info         + 0x10000,
	magic_halt_info           = magic_convoi_detail       + 0x10000,
	magic_halt_detail         = magic_halt_info           + 0x10000,
	magic_replace             = magic_halt_detail         + 0x10000,
	magic_toolbar             = magic_replace             + 0x10000,
	magic_class_manager       = magic_toolbar             + 0x100,
	magic_line_class_manager  = magic_class_manager       + 0x10000,
	magic_depot               = magic_line_class_manager  + 843, // only used to load/save
	magic_depotlist           = magic_depot               + MAX_PLAYER_COUNT,
	magic_vehiclelist         = magic_depotlist           + MAX_PLAYER_COUNT,
	//magic_pakinstall,
	magic_vehicle_detail,
	magic_vehicle_detail_for_consist_order,
	magic_signalboxlist,
	magic_pier_rotation_select,
	magic_replace_line,
	magic_consist_order,
	magic_consist_order_rdwr_dummy, // only used to load/save
	magic_script_error,
	magic_prices_frame,
	magic_uncouple_entry_picker,
	magic_consist_rule_editor, // created on demand; saved/loaded under this id
	//magic_info_pointer, //unused
	magic_halt_route_detail, // not saved; base for the halt/destination pair
	magic_loan_frame,
	magic_depot_stock, // added to the depot's address so each depot has one
	// One Fleet Management window per player. Appended so that the saved
	// numeric values of every earlier magic number stay unchanged.
	magic_fleet_management,
	magic_fleet_management_end = magic_fleet_management + MAX_PLAYER_COUNT,
	magic_lane_use,
	magic_change_traction,
	magic_traction_type_picker,
	magic_traction_rule_picker,
	magic_traction_spare_prompt,
	magic_traction_spares,
	magic_max
};

// Holding time for auto-closing windows
#define MESG_WAIT 80

// windows with a valid id can be saved and restored
void rdwr_all_win(loadsave_t *file);

// save windowsizes in settings
void rdwr_win_settings(loadsave_t *file);

void win_clamp_xywh_position(scr_coord &pos, scr_size wh, bool move_to_full_view);

int create_win(gui_frame_t *gui, wintype type, ptrdiff_t magic);
int create_win(scr_coord pos, gui_frame_t *gui, wintype type, ptrdiff_t magic, bool move_to_show_full=false);

// call to avoid the main menu getting mouse events while dragging
void catch_dragging();

bool check_pos_win(event_t*);


scr_coord const& win_get_pos(gui_frame_t const*);
void win_set_pos(gui_frame_t *window, scr_coord new_pos);
bool win_get_remembered_pos(ptrdiff_t magic, scr_coord &pos);

gui_frame_t *win_get_top();

// returns the focused component of the top window
gui_component_t *win_get_focus();

// true, if the focus is currently in a text field
bool win_is_textinput();

uint32 win_get_open_count();

gui_frame_t* win_get_index(uint32 i);

// returns the window (if open) otherwise zero
gui_frame_t *win_get_magic(ptrdiff_t magic);

// sets the magic of a gui_frame_t (needed during reload of windows)
bool win_set_magic( gui_frame_t *gui, ptrdiff_t magic );

/**
 * Checks if a window is a top level window
 */
bool win_is_top(const gui_frame_t *ig);


// return true if actually window was destroyed (or marked for destruction)
bool destroy_win(const gui_frame_t *ig, bool destroy_locked = true);
bool destroy_win(const ptrdiff_t magic, bool destroy_locked = true);

void destroy_all_win(bool destroy_sticky);

void rollup_all_win();
void rolldown_all_win();

bool top_win(const gui_frame_t *ig, bool keep_rollup=false  );
void display_all_win();
void win_rotate90( sint16 new_size );

void win_display_flush(double konto); // draw the frame and all windows

uint16 win_get_statusbar_height();

void win_poll_event(event_t*);

bool win_change_zoom_factor(bool magnify);

/**
 * Sets the world this window manager is attached to.
 */
void win_set_world(karte_t *world);

/**
 * Forces the redraw of the world on next frame.
 */
void win_redraw_world();

/**
 * Loads new font. Notifies gui's, world.
 */
void win_load_font(const char *fname, uint8 fontsize);

/**
 * Sets the tooltip to display.
 * @param owner : owner==NULL disables timing (initial delay and visible duration)
 */
void win_set_tooltip(scr_coord pos, const char *text, const void *const owner = NULL, const void *const group = NULL);

/**
 * Sets a structured tooltip to display.
 * @param pos placement origin of the bubble
 * @param tip lines to display
 * @param owner owner==NULL disables timing (initial delay and visible duration)
 * @param group group used to reduce the delay when moving within one control group
 * @param anchor position at which the bubble tail points; scr_coord::invalid uses pos
 */
void win_set_tooltip(scr_coord pos, const tooltip_t &tip, const void *const owner = NULL, const void *const group = NULL, scr_coord anchor = scr_coord::invalid);

/**
 * Sets a static tooltip that follows the mouse
 * *MUST* be explicitly unset!
 */
void win_set_static_tooltip(const char *text);

/**
 * Sets a structured static tooltip that follows the mouse.
 * *MUST* be explicitly unset!
 */
void win_set_static_tooltip(const tooltip_t &tip);

// shows a modal dialoge (blocks other interaction)
void modal_dialogue(gui_frame_t* gui, ptrdiff_t magic, karte_t* welt, bool (*quit)(), bool dismissible = false);

#endif
