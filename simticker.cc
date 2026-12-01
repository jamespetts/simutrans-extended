/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <string.h>
#include <math.h>

#include <algorithm>

#include "dataobj/koord.h"
#include "dataobj/environment.h"
#include "simdebug.h"
#include "simticker.h"
#include "display/simgraph.h"
#include "simcolor.h"
#include "tpl/slist_tpl.h"
#include "utils/simstring.h"
#include "gui/gui_frame.h"


#define X_DIST    (2)   // how much scrolling per update call?
#define X_SPACING (18)  // spacing between messages, in pixels

uint16 win_get_statusbar_height(); // simwin.h

struct node {
	char msg[256];
	koord pos;
	FLAGGED_PIXVAL color;
	sint16 xpos;
	sint32 w;
};


static slist_tpl<node> list;
static koord default_pos = koord::invalid; ///< world position of newest message
static bool redraw_all = false;            ///< true, if also trigger background need redraw
static int next_pos;                       ///< Next x offset of new message. Always greater or equal to display_width
static int dx_since_last_draw = 0;         ///< Increased during update(); positive values move messages to the left


static uint8 expand_5bit(uint8 value)
{
	return (value << 3) | (value >> 2);
}


static double srgb_channel_to_linear(uint8 value)
{
	const double channel = value / 255.0;
	return channel <= 0.03928 ? channel / 12.92 : pow((channel + 0.055) / 1.055, 2.4);
}


static double relative_luminance(PIXVAL color)
{
	return 0.2126 * srgb_channel_to_linear(expand_5bit((color >> 10) & 0x1F))
		+ 0.7152 * srgb_channel_to_linear(expand_5bit((color >> 5) & 0x1F))
		+ 0.0722 * srgb_channel_to_linear(expand_5bit(color & 0x1F));
}


static double contrast_ratio(PIXVAL first, PIXVAL second)
{
	const double first_luminance = relative_luminance(first);
	const double second_luminance = relative_luminance(second);
	return (std::max(first_luminance, second_luminance) + 0.05) / (std::min(first_luminance, second_luminance) + 0.05);
}


/**
 * Message colours carry player and message-type meaning. Blend a colour that
 * is too close to the ticker background towards white or black until normal
 * text reaches the 4.5:1 contrast ratio, keeping the hue where possible.
 */
static PIXVAL get_ticker_text_color(FLAGGED_PIXVAL flagged_color)
{
	const PIXVAL background = SYSCOL_TICKER_BACKGROUND;
	const PIXVAL color = flagged_color & 0xFFFF;
	if (contrast_ratio(color, background) >= 4.5) {
		return color;
	}

	const PIXVAL white = 0x7FFF;
	const PIXVAL black = 0x0000;
	const PIXVAL target = contrast_ratio(white, background) >= contrast_ratio(black, background) ? white : black;
	const int target_r = (target >> 10) & 0x1F;
	const int target_g = (target >> 5) & 0x1F;
	const int target_b = target & 0x1F;
	const int color_r = (color >> 10) & 0x1F;
	const int color_g = (color >> 5) & 0x1F;
	const int color_b = color & 0x1F;

	for (int step = 1; step <= 16; step++) {
		const int r = color_r + (target_r - color_r) * step / 16;
		const int g = color_g + (target_g - color_g) * step / 16;
		const int b = color_b + (target_b - color_b) * step / 16;
		const PIXVAL adjusted = (r << 10) | (g << 5) | b;
		if (contrast_ratio(adjusted, background) >= 4.5) {
			return adjusted;
		}
	}
	return target;
}


bool ticker::empty()
{
	return list.empty();
}


void ticker::clear_messages()
{
	list.clear();
	set_redraw_all(true);
}


void ticker::set_redraw_all(bool redraw)
{
	redraw_all = redraw;
}


void ticker::add_msg(const char* txt, koord pos, FLAGGED_PIXVAL color)
{
	const int count = list.get_count();

	if(count==0) {
		redraw_all = true;
		next_pos = display_get_width();
		default_pos = koord::invalid;
	}

	// don't store more than 4 messages, it's useless.
	if(count >= 4) {
		return;
	}
	// Don't repeat messages
	else if (count == 0 || !strstart(list.back().msg, txt)) {
		node n;
		int i=0;

		// remove breaks
		for(  int j=0;  i<250  &&  txt[j]!=0;  j++ ) {
			if(  txt[j]=='\n'  ) {
				if(  i==0  ||  n.msg[i-1]==' '  ) {
					continue;
				}
				n.msg[i++] = ' ';
			}
			else {
				if(  txt[j]==' '  &&  (i==0  ||  n.msg[i-1]==' ')  ) {
					// avoid double or leading spaces
					continue;
				}
				n.msg[i++] = txt[j];
			}
		}
		n.msg[i++] = 0;

		n.pos = pos;
		n.color = color;
		n.xpos = next_pos;
		n.w = proportional_string_width(n.msg);

		next_pos += n.w + X_SPACING;
		list.append(n);
	}
}


koord ticker::get_welt_pos()
{
	return default_pos;
}


void ticker::update()
{
	const int dx = X_DIST;
	const int display_width = display_get_width();

	for(node & n : list) {
		n.xpos -= dx;

		if (n.xpos < display_width) {
			default_pos = n.pos;
		}
	}

	dx_since_last_draw += dx;
	next_pos = std::max(next_pos - dx, display_width);

	// remove old news
	while (!list.empty()  &&  list.front().xpos + list.front().w < 0) {
		list.remove_first();
	}

	if (list.empty()) {
		set_redraw_all(true);
	}
}


void ticker::draw()
{
	const int start_y = env_t::menupos == MENU_BOTTOM ? win_get_statusbar_height() : display_get_height() - TICKER_HEIGHT - win_get_statusbar_height();
	if (redraw_all) {
		redraw();
		return;
	}
	else if (list.empty()) {
		// ticker not visible

		// mark everything at the bottom as dirty to clear also tooltips and compass
		mark_rect_dirty_wc(0, env_t::menupos == MENU_BOTTOM ? 0 : start_y - 128, display_get_width(), start_y + 128 + TICKER_HEIGHT);
		return;
	}

	const int width = display_get_width();
	if (width <= 0) {
		return;
	}

	// do partial redraw
	display_scroll_band( start_y, dx_since_last_draw, TICKER_HEIGHT );
	const int clear_start = width - dx_since_last_draw - 6;
	const int clear_width = dx_since_last_draw + 6;
	display_fillbox_wh_rgb(clear_start, start_y, clear_width, TICKER_HEIGHT, SYSCOL_TICKER_BACKGROUND, true);

	// display_scroll_band() has already shifted the pixels of the messages that
	// were on screen. Only draw the newly exposed strip: drawing a message
	// again over its shifted pixels would alpha-blend its antialiased edges
	// over the shifted glyph pixels and make the text look coarse. The 4 pixel
	// margin allows for glyph ink that extends beyond the advance width.
	PUSH_CLIP( clear_start, start_y, clear_width, TICKER_HEIGHT );
	for(node & n : list) {
		if (n.xpos < width  &&  n.xpos + n.w + 4 > clear_start) {
			display_proportional_clip_rgb(n.xpos, start_y + TICKER_V_SPACE, n.msg, ALIGN_LEFT, get_ticker_text_color(n.color), true);
		}
	}
	POP_CLIP();

	if(  dx_since_last_draw > 0  ) {
		// display_scroll_band() does not mark the shifted area dirty.
		mark_rect_dirty_wc( 0, start_y, width - 1, start_y + TICKER_HEIGHT - 1 );
	}

	dx_since_last_draw = 0;
}


void ticker::redraw()
{
	set_redraw_all(false);
	dx_since_last_draw = 0;
	const int start_y = env_t::menupos == MENU_BOTTOM ? win_get_statusbar_height() : display_get_height() - TICKER_HEIGHT - win_get_statusbar_height();

	if (list.empty()) {
		// mark everything at the bottom as dirty to clear also tooltips and compass
		mark_rect_dirty_wc(0, env_t::menupos == MENU_BOTTOM ? 0 : start_y - 128, display_get_width(), start_y + 128 + TICKER_HEIGHT);
		return;
	}

	const int width = display_get_width();

	// just draw the ticker in its colour ... (to be sure ... )
	display_fillbox_wh_rgb(0, start_y, width, TICKER_HEIGHT, SYSCOL_TICKER_BACKGROUND, true);
	for(node & n : list) {
		if (n.xpos < width) {
			display_proportional_clip_rgb(n.xpos, start_y + TICKER_V_SPACE, n.msg, ALIGN_LEFT, get_ticker_text_color(n.color), true);
		}
	}
}
