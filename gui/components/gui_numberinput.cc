/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "gui_numberinput.h"

#include <string.h>

#include "../gui_frame.h"
#include "../simwin.h"
#include "../../display/simgraph.h"
#include "../../macros.h"
#include "../../dataobj/translator.h"
#include "../../utils/simstring.h"


uint32 log10( uint32 ); // simrandom.h


static const sint32 decimal_scales[4] = { 1, 10, 100, 1000 };


static void format_fixed_point(char *buffer, sint32 value, uint8 decimals)
{
	if (decimals == 0) {
		sprintf(buffer, "%d", value);
		return;
	}
	const sint32 scale = decimal_scales[decimals];
	const uint32 absolute = value < 0 ? (uint32)(-value) : (uint32)value;
	char *out = buffer;
	if (value < 0) {
		*out++ = '-';
	}
	sprintf(out, "%u.%0*u", absolute / scale, (int)decimals, absolute % scale);
}


char gui_numberinput_t::tooltip[256];

gui_numberinput_t::gui_numberinput_t() :
	gui_component_t(true)
{
	decimals = 0;

	bt_left.set_typ(button_t::repeatarrowleft );
	bt_left.set_pos( scr_coord(0,2) );
	bt_left.add_listener(this );

	textinp.set_alignment( ALIGN_RIGHT );
	textinp.set_color( SYSCOL_EDIT_TEXT );
	textinp.add_listener( this );

	bt_right.set_typ(button_t::repeatarrowright );
	bt_right.add_listener(this );

	set_limits(0, 9999);
	textbuffer[0] = 0; // start with empty buffer
	value = 0;
	textinp.set_text(textbuffer, 20);
	set_increment_mode( 1 );
	wrap_mode( true );
	b_enabled = true;
	no_tooltip = false;
	has_custom_color = false;
	formatted = false;
	digits = 5;

	set_size( scr_size( D_BUTTON_WIDTH, D_EDIT_HEIGHT ) );
}


void gui_numberinput_t::set_size(scr_size size_par)
{
	gui_component_t::set_size(size_par);

	textinp.set_size( scr_size( size_par.w - bt_left.get_size().w - bt_right.get_size().w - D_H_SPACE, size_par.h) );

	bt_left.set_pos( scr_coord(0,(size.h-D_ARROW_LEFT_HEIGHT)/2) );
	textinp.align_to( &bt_left, scr_coord( D_H_SPACE / 2, 0) );
	bt_right.align_to( &textinp, scr_coord( D_H_SPACE / 2, 0) );
}


scr_size gui_numberinput_t::get_max_size() const
{
	return get_min_size();
}


scr_size gui_numberinput_t::get_min_size() const
{
	// The text field must have room for the widest number plus the theme's
	// edit-field inset. A short maximum (for example a one-digit city cluster
	// count) must not shrink the field until the digits are clipped.
	const scr_coord_val text_width = max( max_numbertext_width + 2 * gui_theme_t::gui_edit_text_padding, textinp.get_min_size().w );
	return scr_size(text_width + D_ARROW_LEFT_WIDTH + D_ARROW_RIGHT_WIDTH + D_H_SPACE,
					max(LINESPACE+4, max( max(D_ARROW_LEFT_HEIGHT, D_ARROW_RIGHT_HEIGHT), D_EDIT_HEIGHT)) );
}


void gui_numberinput_t::apply_color()
{
	if( !b_enabled ) {
		textinp.set_color( SYSCOL_EDIT_TEXT_DISABLED );
	}
	else if( has_custom_color ) {
		textinp.set_color( custom_color );
	}
	else {
		textinp.set_color( SYSCOL_EDIT_TEXT );
	}
}


void gui_numberinput_t::set_value(sint32 new_value)
{
	// range check
	value = clamp( new_value, min_value, max_value );

	gui_frame_t *win = win_get_top();
	const bool editing = win != NULL && win->get_focus() == this;
	if(  win  &&  !editing  ) {
		// final value should be correct, but during editing wrong values are allowed
		new_value = value;
	}
	// To preserve cursor position if text was edited, only set new text if changed (or empty before)
	if (decimals > 0) {
		char formatted_text[20];
		format_fixed_point(formatted_text, new_value, decimals);
		if (strcmp(textinp.get_text(), formatted_text) != 0) {
			if (editing) {
				textinp.set_text_preserving_caret(formatted_text, textbuffer, 20);
			}
			else {
				strcpy(textbuffer, formatted_text);
				textinp.set_text(textbuffer, 20);
			}
		}
	}
	else if (formatted) {
		char formatted_text[20];
		number_to_string(formatted_text, (double)new_value, 0);
		if (strcmp(textinp.get_text(), formatted_text) != 0) {
			if (editing) {
				textinp.set_text_preserving_caret(formatted_text, textbuffer, 20);
			}
			else {
				strcpy(textbuffer, formatted_text);
				textinp.set_text(textbuffer, 20);
			}
		}
	}
	else if(  textbuffer[0]<32  ||  new_value != get_text_value()  ) {
		sprintf(textbuffer, "%d", new_value);
		textinp.set_text(textbuffer, 20);
	}
	if( value != new_value ) {
		// value was clamped: out of the editable range
		textinp.set_color( color_idx_to_rgb(COL_RED) );
	}
	else {
		apply_color();
	}
	value = new_value;
}


sint32 gui_numberinput_t::get_text_value()
{
	if (decimals > 0) {
		const char *text = textinp.get_text();
		sint64 parsed = 0;
		uint8 fraction_digits = 0;
		bool negative = false;
		bool after_point = false;
		for ( ; *text != 0; text++) {
			if (*text == '-') {
				negative = true;
			}
			else if (*text >= '0'  &&  *text <= '9') {
				if (after_point) {
					if (fraction_digits < decimals) {
						parsed = parsed * 10 + (*text - '0');
						fraction_digits++;
					}
				}
				else {
					parsed = parsed * 10 + (*text - '0');
				}
			}
			else if ((*text == '.' || *text == ',') && !after_point) {
				after_point = true;
			}
		}
		while (fraction_digits < decimals) {
			parsed *= 10;
			fraction_digits++;
		}
		return (sint32)(negative ? -parsed : parsed);
	}
	if (!formatted) {
		return (sint32)atol( textinp.get_text() );
	}
	// Accept the language's thousand separators (and any other non-digits)
	// while the user is editing the field.
	const char* text = textinp.get_text();
	sint64 parsed = 0;
	bool negative = false;
	for ( ; *text != 0; text++) {
		if (*text == '-') {
			negative = true;
		}
		else if (*text >= '0'  &&  *text <= '9') {
			parsed = parsed * 10 + (*text - '0');
		}
	}
	return (sint32)(negative ? -parsed : parsed);
}


sint32 gui_numberinput_t::get_value()
{
	return clamp( value, min_value, max_value );
}


bool gui_numberinput_t::check_value(sint32 _value)
{
	return (_value >= min_value)  &&  (_value <= max_value);
}


void gui_numberinput_t::set_limits(sint32 _min, sint32 _max)
{
	min_value = _min;
	max_value = _max;
	// guess max width of numbers
	const char* digits = "-0123456789";
	uint8 bytes, pixel;
	// minus sign
	if (min_value > 0) {
		get_next_char_with_metrics(digits, bytes, pixel);
		max_numbertext_width = pixel;
	}
	else {
		digits++;
		max_numbertext_width = 0;
	}
	// count digits
	uint32 max_abs = max_value > 0 ? max_value : -max_value;
	if (min_value < 0  &&  (uint32) (-min_value) > max_abs) {
		max_abs = -min_value;
	}
	const uint32 max_abs_value = max_abs;
	// width of digits
	uint8 digit_width = 0;
	while (*digits) {
		get_next_char_with_metrics(digits, bytes, pixel);
		if (pixel > digit_width) {
			digit_width =  pixel;
		}
	}
	while (max_abs) {
		max_numbertext_width += digit_width;
		max_abs /= 10;
	}
	if (decimals > 0) {
		max_numbertext_width += proportional_string_width(".") + decimals * digit_width;
	}
	if (formatted) {
		// Measure the grouped representation, including separators.
		char buffer[32];
		number_to_string(buffer, (double)max_abs_value, 0);
		max_numbertext_width = proportional_string_width(buffer);
		if (min_value < 0) {
			max_numbertext_width += proportional_string_width("-");
		}
	}
}


void gui_numberinput_t::set_formatted(bool yesno)
{
	formatted = yesno;
	// Force set_value() to rewrite the text in the new format.
	textbuffer[0] = 0;
	set_limits(min_value, max_value);
	set_value(value);
}


bool gui_numberinput_t::action_triggered( gui_action_creator_t *comp, value_t /* */)
{
	if(  comp == &textinp  ) {
		// .. if enter / esc pressed
		set_value( get_text_value() );
		if(check_value(value)) {
			call_listeners(value_t(value));
		}
	}
	else if(  comp == &bt_left  ||  comp == &bt_right  ) {
		// value changed and feasible
		sint32 new_value = (comp == &bt_left) ? get_prev_value() : get_next_value();
		if(  new_value!=value  ) {
			set_value( new_value );
			if(check_value(new_value)) {
				// check for valid change - call listeners
				call_listeners(value_t(value));
			}
		}
	}
	return false;
}


static const sint8 load_percents[7] = { 0, 1, 5, 10, 20, 50, 100 };

sint32 gui_numberinput_t::get_next_value()
{
	if(  value>=max_value  ) {
		// turn over
		return (wrapping  &&  value==max_value) ? min_value : max_value;
	}

	switch( step_mode ) {
		// automatic linear
		case AUTOLINEAR:
		{
			sint64 diff = (sint64)max_value - (sint64)min_value;
			sint32 one_percent = (sint32) (diff / 100l);
			return clamp( value+max(1,one_percent), min_value, max_value );
		}
		// power of 2
		case POWER2:
		{
			sint32 new_value=1;
			for( int i=0;  i<32;  i++  ) {
				if(  value<(new_value<<i)  ) {
					return clamp( (new_value<<i), min_value, max_value );
				}
			}
			return max_value;
		}
		// progressive (used for loading bars)
		case PROGRESS:
		{
			sint64 diff = (sint64)max_value - (sint64)min_value;
			for( size_t i=0;  i<lengthof(load_percents);  i++  ) {
				if(  value-min_value < ((diff*(sint64)load_percents[i])/100l)  ) {
					return min_value+(sint32)((diff*load_percents[i])/100l);
				}
			}
			return max_value;
		}
		// default value is step size
		default:
			return clamp( ((value+step_mode)/step_mode)*step_mode, min_value, max_value );
	}
}


sint32 gui_numberinput_t::get_prev_value()
{
	if(  value<=min_value  ) {
		// turn over
		return (wrapping  &&  value==min_value) ? max_value : min_value;
	}

	switch( step_mode ) {
		// automatic linear
		case AUTOLINEAR:
		{
			sint64 diff = (sint64)max_value - (sint64)min_value;
			sint32 one_percent = (sint32) (diff / 100ll);
			return clamp( value-max(1,one_percent), min_value, max_value );
		}
		// power of 2
		case POWER2:
		{
			sint32 new_value=1;
			for( int i=30;  i>=0;  i--  ) {
				if(  value>(new_value<<i)  ) {
					return clamp( (new_value<<i), min_value, max_value );
				}
			}
			return min_value;
		}
		// progressive (used for loading bars)
		case PROGRESS:
		{
			sint64 diff = (sint64)max_value-(sint64)min_value;
			for( int i = (int)lengthof(load_percents)-1;  i>=0;  i--  ) {
				if(  value-min_value > ((diff*load_percents[i])/100l)  ) {
					return min_value+(sint32)((diff*load_percents[i])/100l);
				}
			}
			return min_value;
		}
		// default value is step size
		default:
			return clamp( value-step_mode, min_value, max_value );
	}
}


// all init in one ...
void gui_numberinput_t::init( sint32 value, sint32 min, sint32 max, sint32 mode, bool wrap,  uint16 digits_, bool tooltip, uint8 decimals_ )
{
	decimals = decimals_ > 3 ? 3 : decimals_;
	set_limits( min, max );
	set_value( value );
	set_increment_mode( mode );
	wrap_mode( wrap );
	allow_tooltip(tooltip);
	digits = digits_;
}


bool gui_numberinput_t::infowin_event(const event_t *ev)
{
	if (!b_enabled) {
		return false;
	}
	// buttons pressed
	if(  bt_left.getroffen( ev->click_pos)  &&  ev->ev_code == MOUSE_LEFTBUTTON  ) {
		event_t ev2 = *ev;
		ev2.move_origin(bt_left.get_pos());
		return bt_left.infowin_event(&ev2);
	}
	else if(  bt_right.getroffen( ev->click_pos)  &&  ev->ev_code == MOUSE_LEFTBUTTON  ) {
		event_t ev2 = *ev;
		ev2.move_origin(bt_right.get_pos());
		return bt_right.infowin_event(&ev2);
	}
	else if(  ev->ev_class == INFOWIN  &&  ev->ev_code == WIN_UNTOP  ) {
		// losing focus
		set_value( get_text_value() );
		// just to be sure, value may be the same
		call_listeners(value_t(value));
		return false;
	}
	else {
		// since button have different callback ...
		bool result = false;
		sint32 new_value = value;

		// mouse wheel -> fast increase / decrease
		if (getroffen(ev->mouse_pos + this->pos)) {
			if(IS_WHEELUP(ev)) {
				new_value = get_next_value();
				result = true;
			}
			else if(IS_WHEELDOWN(ev)){
				new_value = get_prev_value();
				result = true;
			}
		}
		// catch non-number keys
		if(  ev->ev_class == EVENT_KEYBOARD  ||  value==new_value  ) {
			// assume false input
			bool call_textinp = ev->ev_class != EVENT_KEYBOARD;
			// editing keys, arrows, hom/end
			switch (ev->ev_code) {
				case '-':
					call_textinp = min_value <0;
					break;
				case '.':
				case ',':
					call_textinp = decimals > 0;
					break;
				case 1:   // allow Ctrl-A (select all text) to function
				case 3:   // allow Ctrl-C (copy text to clipboard)
				case 8:
				case 9:   // allow text input to handle unfocus event
				case 22:  // allow Ctrl-V (paste text from clipboard)
				case 24:  // allow Ctrl-X (cut text and copy to clipboard)
				case 127:
				case '0':
				case '1':
				case '2':
				case '3':
				case '4':
				case '5':
				case '6':
				case '7':
				case '8':
				case '9':
				case SIM_KEY_LEFT:
				case SIM_KEY_RIGHT:
				case SIM_KEY_HOME:
				case SIM_KEY_END:
					call_textinp = true;
					break;
				case SIM_KEY_UP:
				case SIM_KEY_DOWN:
						// next/previous choice
						new_value = (ev->ev_code==SIM_KEY_DOWN) ? get_prev_value() : get_next_value();
			}
			if(  call_textinp  ) {
				event_t ev2 = *ev;
				ev2.move_origin(textinp.get_pos());
				result = textinp.infowin_event(&ev2);
				new_value = get_text_value();
			}
		}

		// value changed and feasible
		if(  new_value!=value  ) {
			set_value( new_value );
			if(check_value(new_value)) {
				// check for valid change - call listeners
				call_listeners(value_t(value));
				result = true;
			}
		}

		return result;
	}
}


/**
 * Draw the component
 */
void gui_numberinput_t::draw(scr_coord offset)
{
	scr_coord new_offset = pos+offset;

	bt_left.draw(new_offset);
	textinp.display_with_focus( new_offset, (win_get_focus()==this) );
	bt_right.draw(new_offset);

	if(!no_tooltip  &&  getroffen( get_mouse_pos() - offset )) {
		if (formatted || decimals > 0) {
			char min_buffer[32], max_buffer[32];
			if (decimals > 0) {
				format_fixed_point(min_buffer, min_value, decimals);
				format_fixed_point(max_buffer, max_value, decimals);
			}
			else {
				number_to_string(min_buffer, (double)min_value, 0);
				number_to_string(max_buffer, (double)max_value, 0);
			}
			sprintf( tooltip, translator::translate("enter a value between %s and %s"), min_buffer, max_buffer );
		}
		else {
			sprintf( tooltip, translator::translate("enter a value between %i and %i"), min_value, max_value );
		}
		const scr_coord tooltip_base_pos{ get_mouse_pos().x, new_offset.y + size.h };
		win_set_tooltip(tooltip_base_pos + TOOLTIP_MOUSE_OFFSET, tooltip, this);
	}
}
