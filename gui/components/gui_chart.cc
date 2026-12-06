/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <string.h>
#include <cmath>

#include "gui_chart.h"
#include "../gui_frame.h"
#include "../simwin.h"
#include "../../simcolor.h"
#include "../../simworld.h" // sprintf_time_secs
#include "../../utils/simstring.h"
#include "../../dataobj/environment.h"
#include "../../display/simgraph.h"
#include "../gui_theme.h"

static char tooltip[64];

struct chart_value_box_t {
	scr_coord_val x, y;
	sint16 width;
	PIXVAL color;
	char text[128];
};

static slist_tpl<chart_value_box_t> chart_value_boxes;

static int compare_chart_value_boxes(const chart_value_box_t &a, const chart_value_box_t &b)
{
	return a.y - b.y;
}


/**
 * Draws the current-value boxes registered by gui_chart_t::draw. The frame
 * calls this at the end of its draw, after the window border and drop shadow,
 * so neither can cover the boxes.
 */
void draw_chart_value_boxes()
{
	for (chart_value_box_t const &box : chart_value_boxes) {
		display_ddd_proportional(box.x, box.y, box.width, 0, box.color,
			is_dark_color(box.color) ? color_idx_to_rgb(COL_WHITE) : color_idx_to_rgb(COL_BLACK),
			box.text, true);
	}
	chart_value_boxes.clear();
}

/**
 * Set background color. -1 means no background
 */
void gui_chart_t::set_background(FLAGGED_PIXVAL color)
{
	background = color;
}


gui_chart_t::gui_chart_t() : gui_component_t()
{
	// no toolstips at the start
	tooltipcoord = scr_coord::invalid;

	seed = 0;
	show_x_axis = true;
	show_y_axis = true;
	ltr = 1;
	x_elements = 0;
	x_axis_span = 1;
	highlight_x = -1;
	min_size = scr_size(0,0);

	// transparent by default
	background = TRANSPARENT_FLAGS;
}

void gui_chart_t::set_min_size(scr_size s)
{
	min_size = s;
}

scr_size gui_chart_t::get_min_size() const
{
	return min_size;
}

scr_size gui_chart_t::get_max_size() const
{
	return scr_size::inf;
}


uint32 gui_chart_t::add_curve(PIXVAL color, const sint64 *values, int size, int offset, int elements, int type, bool show, bool show_value, int precision, convert_proc proc, chart_marker_t marker_type)
{
	curve_t new_curve;
	new_curve.color = color;
	new_curve.values = values;
	new_curve.size = size;
	new_curve.offset = offset;
	new_curve.elements = elements;
	new_curve.show = show;
	new_curve.show_value = show_value;
	new_curve.type = type;
	switch (type) {
		case MONEY:    new_curve.suffix = MONEY_SYMBOL;    break;
		case PERCENT:  new_curve.suffix = "%";    break;
		case DISTANCE: new_curve.suffix = "km";   break;
		case FORCE:    new_curve.suffix = "kN";   break;
		case KMPH:     new_curve.suffix = "km/h"; break;
		case PAX_KM:   new_curve.suffix = translator::translate("pkm");  break;
		case SEAT_KM:  new_curve.suffix = translator::translate("skm");  break;
		case KG_KM:    new_curve.suffix = translator::translate("kgkm"); break;
		case TON_KM:
		case TON_KM_MAIL:
			           new_curve.suffix = translator::translate("tkm");  break;
		case KW:       new_curve.suffix = "kW";   break;
		case TONNEN:   new_curve.suffix = translator::translate("tonnen");   break;
		default:       new_curve.suffix = NULL;   break;
	}
	new_curve.precision = precision;
	new_curve.convert = proc;
	new_curve.marker_type = marker_type;
	new_curve.band_partner = UINT32_MAX_VALUE;
	new_curve.band_color = 0;
	curves.append(new_curve);
	return curves.get_count()-1;
}


void gui_chart_t::set_band(uint32 upper, uint32 lower)
{
	if (upper < (uint32)curves.get_count() && lower < (uint32)curves.get_count() && upper != lower) {
		const PIXVAL color = curves.at(upper).color;
		curves.at(upper).band_partner = lower;
		curves.at(lower).band_partner = upper;
		curves.at(upper).band_color = color;
		curves.at(lower).band_color = color;
	}
}


void gui_chart_t::hide_curve(unsigned int id)
{
	if (id < curves.get_count()) {
		curves.at(id).show = false;
	}
}


void gui_chart_t::show_curve(unsigned int id)
{
	if (id < curves.get_count()) {
		curves.at(id).show = true;
	}
}


uint32 gui_chart_t::find_band_curve(bool left_to_right_graph, scr_coord_val chart_offset_x, scr_size chart_size, sint64 baseline, double scale) const
{
	if (tooltipcoord == scr_coord::invalid || x_elements < 2 || scale <= 0.0) {
		return UINT32_MAX_VALUE;
	}
	const scr_coord_val ttcx = tooltipcoord.x - chart_offset_x;
	if (ttcx <= 0 || ttcx >= chart_size.w) {
		return UINT32_MAX_VALUE;
	}
	const int temp_x = abort_display_x ? (left_to_right_graph ? abort_display_x : x_elements - abort_display_x) : x_elements;
	const int n = left_to_right_graph
		? x_elements - 1 - (ttcx * temp_x + 4) / (chart_size.w | 1)
		: (ttcx * temp_x + 4) / (chart_size.w | 1);
	if (n < 0 || n >= x_elements) {
		return UINT32_MAX_VALUE;
	}

	uint32 best_curve = UINT32_MAX_VALUE;
	sint64 best_distance = SINT64_MAX_VALUE;
	for (uint32 i = 0; i < (uint32)curves.get_count(); i++) {
		const curve_t &curve = curves.at(i);
		if (!curve.show || curve.band_partner == UINT32_MAX_VALUE || n >= curve.elements) {
			continue;
		}
		const curve_t &partner = curves.at(curve.band_partner);
		if (n >= partner.elements) {
			continue;
		}
		sint64 value = curve.values[n * curve.size + curve.offset];
		const sint64 partner_value = partner.values[n * partner.size + partner.offset];
		if (value == CHART_NO_VALUE || partner_value == CHART_NO_VALUE) {
			continue;
		}
		if (curve.convert) {
			value = curve.convert(value);
		}
		const sint64 y = baseline - (sint64)(value / scale);
		const sint64 distance = y > tooltipcoord.y ? y - tooltipcoord.y : tooltipcoord.y - y;
		if (distance < best_distance) {
			best_distance = distance;
			best_curve = i;
		}
	}
	if (best_curve == UINT32_MAX_VALUE) {
		return UINT32_MAX_VALUE;
	}

	const curve_t &curve = curves.at(best_curve);
	const curve_t &partner = curves.at(curve.band_partner);
	if (n >= partner.elements) {
		return UINT32_MAX_VALUE;
	}
	sint64 value = curve.values[n * curve.size + curve.offset];
	sint64 partner_value = partner.values[n * partner.size + partner.offset];
	if (value == CHART_NO_VALUE || partner_value == CHART_NO_VALUE) {
		return UINT32_MAX_VALUE;
	}
	if (curve.convert) {
		value = curve.convert(value);
	}
	if (partner.convert) {
		partner_value = partner.convert(partner_value);
	}
	const sint64 y = baseline - (sint64)(value / scale);
	const sint64 partner_y = baseline - (sint64)(partner_value / scale);
	const bool inside = tooltipcoord.y >= min(y, partner_y) && tooltipcoord.y <= max(y, partner_y);
	if (!inside && best_distance > 10) {
		return UINT32_MAX_VALUE;
	}
	return best_curve;
}


void gui_chart_t::draw_band(const curve_t &a, const curve_t &b, scr_coord origin, scr_size chart_size, int tmpx, int factor, sint64 baseline, double scale) const
{
	if (abort_display_x != 0 || x_elements < 2 || scale <= 0.0) {
		return;
	}
	const int step = chart_size.w / (x_elements - 1);
	if (step <= 0) {
		return;
	}
	const uint32 elements = min((uint32)x_elements, min((uint32)a.elements, (uint32)b.elements));
	if (elements < 2) {
		return;
	}
	const PIXVAL fill = display_blend_colors(background == TRANSPARENT_FLAGS ? SYSCOL_CHART_BACKGROUND : background, a.band_color, 30);
	const scr_coord_val top_limit = 1;
	const scr_coord_val bottom_limit = chart_size.h - 2;

	for (uint32 i = 0; i + 1 < elements; i++) {
		sint64 a0 = a.values[i * a.size + a.offset];
		sint64 a1 = a.values[(i + 1) * a.size + a.offset];
		sint64 b0 = b.values[i * b.size + b.offset];
		sint64 b1 = b.values[(i + 1) * b.size + b.offset];
		if (a0 == CHART_NO_VALUE || a1 == CHART_NO_VALUE || b0 == CHART_NO_VALUE || b1 == CHART_NO_VALUE) {
			continue;
		}
		if (a.convert) {
			a0 = a.convert(a0);
			a1 = a.convert(a1);
		}
		if (b.convert) {
			b0 = b.convert(b0);
			b1 = b.convert(b1);
		}
		const scr_coord_val x0 = tmpx + factor * step * (int)i;
		const scr_coord_val x1 = tmpx + factor * step * (int)(i + 1);
		const double ya0 = (double)baseline - (double)a0 / scale;
		const double ya1 = (double)baseline - (double)a1 / scale;
		const double yb0 = (double)baseline - (double)b0 / scale;
		const double yb1 = (double)baseline - (double)b1 / scale;
		const scr_coord_val left = min(x0, x1);
		const scr_coord_val right = max(x0, x1);
		for (scr_coord_val x = left; x <= right; x++) {
			const double t = x1 == x0 ? 0.0 : (double)(x - x0) / (double)(x1 - x0);
			const double ya = ya0 + t * (ya1 - ya0);
			const double yb = yb0 + t * (yb1 - yb0);
			const scr_coord_val top = max(top_limit, (scr_coord_val)min(ya, yb));
			const scr_coord_val bottom = min(bottom_limit, (scr_coord_val)max(ya, yb));
			if (bottom >= top) {
				display_vline_wh_clip_rgb(x, origin.y + top, bottom - top + 1, fill, false);
			}
		}
	}
}


void gui_chart_t::draw(scr_coord offset)
{
	scr_coord chart_offset(100,0);
	int maximum_axis_len = 22;

	// The chart's top-left before the internal axis margin is added. The mouse
	// position is sampled here so the band and the value tooltip follow the
	// pointer without requiring a mouse button to be held.
	const scr_coord chart_origin = offset + pos;

	// Only charts with a changeable orientation will follow the env_t::left_to_right_graphs setting.
	const bool left_to_right_graph = (ltr==1) ? env_t::left_to_right_graphs : (ltr==2) ? false : true;

	offset += pos;
	if(  size.w<D_DEFAULT_WIDTH  ) {
		chart_offset.x = size.w/6;
		maximum_axis_len = max(7,chart_offset.x/6);
	}

	const scr_coord mouse = get_mouse_pos() - chart_origin;
	if (mouse.x >= 0 && mouse.y >= 0 && mouse.x < size.w && mouse.y < size.h) {
		tooltipcoord = mouse;
	}
	else {
		tooltipcoord = scr_coord::invalid;
	}

	offset += chart_offset;
	scr_size chart_size = size-chart_offset-scr_size(10,4+LINESPACE);

	slist_tpl<chart_value_box_t> value_boxes;
	sint64 last_year=0, tmp=0;
	char cmin[128] = "0", cmax[128] = "0", digit[11];

	sint64 baseline = 0;
	sint64* pbaseline = &baseline;

	double scale = 0;
	double* pscale = &scale;

	// calc baseline and scale
	calc_gui_chart_values(pbaseline, pscale, cmin, cmax, 18);

	// draw background if desired
	if(background != TRANSPARENT_FLAGS) {
		display_fillbox_wh_clip_rgb(offset.x, offset.y, chart_size.w, chart_size.h, background, false);
	}
	int tmpx, factor;
	if(  left_to_right_graph  ) {
		const int xoff = x_elements>1 ? chart_size.w % (x_elements - 1) : 0;
		tmpx = offset.x + chart_size.w - xoff;
		factor = -1;
	}
	else {
		tmpx = offset.x;
		factor = 1;
	}

	// Fill the band between the two curves of the band pair nearest the pointer.
	const uint32 band_curve = find_band_curve(left_to_right_graph, chart_offset.x, chart_size, baseline, scale);
	if (band_curve != UINT32_MAX_VALUE) {
		const curve_t &curve = curves.at(band_curve);
		draw_band(curve, curves.at(curve.band_partner), offset, chart_size, tmpx, factor, baseline, scale);
	}

	// draw zero line
	display_direct_line_rgb(offset.x+1, offset.y+(scr_coord_val)baseline, offset.x+chart_size.w-2, offset.y+(scr_coord_val)baseline, SYSCOL_CHART_LINES_ZERO);

	if (show_y_axis) {

		// draw zero number only, if it will not disturb any other printed values!
		if ((baseline > 18) && (baseline < chart_size.h -18)) {
			display_proportional_clip_rgb(offset.x - 4, offset.y+(scr_coord_val)baseline-3, "0", ALIGN_RIGHT, SYSCOL_TEXT_HIGHLIGHT, true );
		}

		// display min/max money values
		display_proportional_clip_rgb(offset.x - 4, offset.y-5, cmax, ALIGN_RIGHT, SYSCOL_TEXT_HIGHLIGHT, true );
		display_proportional_clip_rgb(offset.x - 4, offset.y+chart_size.h-5, cmin, ALIGN_RIGHT, SYSCOL_TEXT_HIGHLIGHT, true );
	}

	// draw chart frame
	display_ddd_box_clip_rgb(offset.x, offset.y, chart_size.w, chart_size.h, SYSCOL_SHADOW, SYSCOL_HIGHLIGHT);

	// draw chart lines
	scr_coord_val x_last = 0;  // remember last digit position to avoid overwriting by next label
	for(  int i = 0;  i < x_elements;  i++  ) {
		const int j = left_to_right_graph ? x_elements - 1 - i : i;
		const scr_coord_val x0 = x_elements>1 ? tmpx + factor * (chart_size.w / (x_elements - 1) ) * j : 0;
		const bool highlighted = highlight_x<0 ? false : left_to_right_graph ? highlight_x==x_elements-1-i : highlight_x == i;
		const PIXVAL line_color = highlighted ? SYSCOL_TEXT_STRONG : (i%2) ? SYSCOL_CHART_LINES_ODD : SYSCOL_CHART_LINES_EVEN;
		if(  show_x_axis  ) {
			// display x-axis
			int val = (abort_display_x && left_to_right_graph) ? (abort_display_x - j - 1) * x_axis_span : seed - (j*x_axis_span);
			sprintf(digit, "%i", abs(val));
			scr_coord_val x =  x0 - (seed != j ? (int)(2 * log( (double)abs(seed - j) )) : 0);
			if(  x > x_last  ) {
				x_last = x + display_proportional_clip_rgb( x, offset.y + chart_size.h + 6, digit, ALIGN_LEFT, line_color, true );
			}
		}
		// year's vertical lines
		display_vline_wh_clip_rgb( x0, offset.y + 1, chart_size.h - 2, line_color, false );
	}

	// display current value?
	int tooltip_n=-1;
	int ttcx = tooltipcoord.x-chart_offset.x;
	if(  ttcx>0  &&  ttcx<chart_size.w  ) {
		const uint8 temp_x = abort_display_x ? (left_to_right_graph ? abort_display_x : x_elements-abort_display_x) : x_elements;
		if(  left_to_right_graph  ) {
			tooltip_n = x_elements-1-(ttcx*temp_x+4)/(chart_size.w|1);
		}
		else {
			tooltip_n = (ttcx*temp_x+4)/(chart_size.w|1);
		}
	}

	// draw chart's curves
	for(curve_t const& c : curves) {
		if (c.show) {
			double display_tmp;
			bool has_last = false;
			int start = abort_display_x ? (left_to_right_graph ? c.elements - abort_display_x : 0) : 0;
			int end   = abort_display_x ? (left_to_right_graph ? c.elements : abort_display_x) : c.elements;
			// for each curve iterate through all elements and display curve
			for (int i = start; i < end; i++) {

				tmp = c.values[i*c.size+c.offset];
				// A missing value leaves a gap: draw no marker and no line across it.
				if (tmp == CHART_NO_VALUE) {
					has_last = false;
					last_year = 0;
					continue;
				}
				// convert value where necessary
				if(  c.convert  ) {
					tmp = c.convert(tmp);
					display_tmp = tmp;
				}
				else {
					display_tmp = tmp;
				}

				// display marker(box) for financial value
				if (i < end) {
					scr_coord_val x = x_elements>1 ? tmpx + factor * (chart_size.w / (x_elements-1))*(i - start) - 2 : 0;
					scr_coord_val y = (scr_coord_val)(offset.y + baseline - (long)(tmp / scale) - 2);
					switch (c.marker_type)
					{
						case cross:
							display_direct_line_rgb(x, y, x + 4, y + 4, c.color);
							display_direct_line_rgb(x + 4, y, x, y + 4, c.color);
							break;
						case diamond:
							for (int j = 0; j < 5; j++) {
								display_vline_wh_clip_rgb(x + j, y + abs(2 - j), 5 - 2 * abs(2 - j), c.color, false);
							}
							break;
						case round_box:
							display_filled_roundbox_clip(x, y, 5, 5, c.color, true);
							break;
						case none:
							// display nothing
							break;
						case square:
						default:
							display_fillbox_wh_clip_rgb(x, y, 5, 5, c.color, true);
							break;
					}
				}

				if (c.type == KMPH) {
					display_tmp = (double)speed_to_kmh(tmp*10)/10.0;
				}
				else {
					display_tmp = tmp / pow(10, c.precision);
				}

				// display tooltip?
				if(i==tooltip_n  &&  abs((int)(baseline-(int)(tmp/scale)-tooltipcoord.y))<10) {
					if (c.type == TIME) {
						world()->sprintf_time_secs(tooltip, sizeof(tooltip), display_tmp);
					}
					else {
						number_to_string(tooltip, display_tmp, c.precision);
						if (c.suffix) {
							strcat(tooltip, c.suffix);
						}
					}
					win_set_tooltip(get_mouse_pos() + TOOLTIP_MOUSE_OFFSET, tooltip );
				}

				// draw line between two financial markers; this is only possible from the second value on
				if (has_last) {
					display_direct_line_rgb(tmpx + factor * (chart_size.w / (x_elements - 1))*(i-start-1),
						(scr_coord_val)( offset.y+baseline-(int)(last_year/scale) ),
						tmpx+factor*(chart_size.w / (x_elements - 1))*(i - start),
						(scr_coord_val)( offset.y+baseline-(int)(tmp/scale) ),
						c.color);
				}
				else {
					// for the first element print the current value (optionally)
					// only print value if not too narrow to min/max/zero
					if(  c.show_value  ) {
						if (c.type == TIME) {
							world()->sprintf_time_secs(cmin, sizeof(cmin), (uint32)display_tmp);
						}
						else {
							number_to_string_fit(cmin, display_tmp, c.precision, maximum_axis_len - (c.suffix != NULL) );
							if (c.suffix) {
								strcat(cmin, c.suffix);
							}
						}

						if(  left_to_right_graph  ) {
							chart_value_box_t box;
							box.x = tmpx + 8;
							box.y = (scr_coord_val)(offset.y+baseline-(int)(tmp/scale)-4);
							box.width = proportional_string_width(cmin)+7;
							box.color = c.color;
							strcpy(box.text, cmin);
							value_boxes.append(box);
						}
						else if(  (baseline-tmp/scale-8) > 0  &&  (baseline-tmp/scale+8) < chart_size.h  &&  abs((int)(tmp/scale)) > 9  ) {
							display_proportional_rgb(tmpx - 4, (scr_coord_val)(offset.y+baseline-(int)(tmp/scale)-4), cmin, ALIGN_RIGHT, c.color, true );
						}
					}
				}
				last_year=tmp;
				has_last = true;
			}
		}
		last_year=tmp=0;
	}

	// Sort the value boxes by their natural position and move each one down
	// when it would overlap the box above it. The boxes are queued for
	// drawing after the frame and its shadow.
	value_boxes.sort(compare_chart_value_boxes);
	const scr_coord_val halfheight = LINESPACE/2+1;
	const scr_coord_val box_height = 2*halfheight+2;
	scr_coord_val last_bottom = -0x7FFFFFFF;
	for (chart_value_box_t &box : value_boxes) {
		const scr_coord_val natural_top = box.y - halfheight - 1;
		const scr_coord_val top = max(natural_top, last_bottom + 3);
		box.y += top - natural_top;
		last_bottom = top + box_height - 1;
	}
	// If pushing the boxes down carried the group past the bottom of the
	// chart, move the group back up so that all boxes stay visible.
	const scr_coord_val chart_bottom = offset.y + chart_size.h - 1;
	if (last_bottom > chart_bottom) {
		const scr_coord_val shift = last_bottom - chart_bottom;
		for (chart_value_box_t &box : value_boxes) {
			box.y -= shift;
		}
	}
	for (chart_value_box_t const &box : value_boxes) {
		chart_value_boxes.append(box);
	}
}


void gui_chart_t::calc_gui_chart_values(sint64 *baseline, double *scale, char *cmin, char *cmax, int maximum_axis_len) const
{
	sint64 tmp=0;
	double min = 0, max = 0;
	const char* min_suffix = NULL;
	const char* max_suffix = NULL;
	int precision = 0;

	bool convert_kmph = false; // for speed chart. Converts the scale from simspeed to km/h.
// 	bool convert_n_to_kn = false; // for force chart
	bool convert_time = false; // for comfort chart. dont use this with other units

	for(curve_t const& c : curves) {
		if(  c.show  ) {
			for(  int i=0;  i<c.elements;  i++  ) {
				tmp = c.values[i*c.size+c.offset];
				if (tmp == CHART_NO_VALUE) {
					continue;
				}
				// convert value where necessary
				if(  c.convert  ) {
					tmp = c.convert(tmp);
				}
				else if (  c.type == KMPH  ) {
					convert_kmph = true;
					precision = 0;
				}
				else if (  c.type == TIME  ) {
					convert_time = true;
					precision = 0;
				}
				else if (  c.type == FORCE  ) {
// 					convert_n_to_kn = true;
					// precision does not need to be changed. The running resistance is so small (in kN) that we need to display the decimal point.
				}
				if (min > tmp) {
					min = tmp ;
					precision = c.precision;
					min_suffix = c.suffix;
				}
				if (max < tmp) {
					max = tmp;
					precision = c.precision;
					max_suffix = c.suffix;
				}
			}
		}
	}

	// max happend due to rounding errors
	if( precision == 0   &&  min == max ) {
		max += 1;
	}

	if (convert_time) {
		world()->sprintf_time_secs(cmin, 32, (uint32)min);
		world()->sprintf_time_secs(cmax, 32, (uint32)max);
	}
	else {
		// if accel chart => Drawing accuracy hack: simspeed to integer km/h. (Do not rewrite min max for scaling)
		number_to_string_fit(cmin, convert_kmph ? speed_to_kmh((int)min) : (double)min/pow(10,precision), precision, maximum_axis_len - (min_suffix != 0));
		number_to_string_fit(cmax, convert_kmph ? speed_to_kmh((int)max) : (double)max/pow(10,precision), precision, maximum_axis_len - (max_suffix != 0));

		if(  min_suffix  ) {
			strcat( cmin, min_suffix );
		}
		if(  max_suffix  ) {
			strcat( cmax, max_suffix );
		}
	}

	// scale: factor to calculate money with, to get y-pos offset
	*scale = (double)(max - min) / (size.h-1-4-LINESPACE);
	if(*scale==0.0) {
		*scale = 1.0;
	}

	// baseline: y-pos for the "zero" line in the chart
	*baseline = (sint64)(size.h-1-4-LINESPACE - labs((sint64)(min / *scale )));
}


/**
 * Events are notified to GUI components via this method
 */
bool gui_chart_t::infowin_event(const event_t *ev)
{
	if (ev->ev_class == EVENT_MOVE || ev->ev_class == EVENT_DRAG || ev->button_state == 1) {
		tooltipcoord = ev->mouse_pos;
	}
	return true;
}
