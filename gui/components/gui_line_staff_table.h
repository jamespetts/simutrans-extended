/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_COMPONENTS_GUI_LINE_STAFF_TABLE_H
#define GUI_COMPONENTS_GUI_LINE_STAFF_TABLE_H


#include "gui_aligned_container.h"
#include "../../simline.h"

class gui_line_staff_table_t : public gui_aligned_container_t
{
	linehandle_t line;

public:
	gui_line_staff_table_t(const linehandle_t &l = linehandle_t());
	void set_line(const linehandle_t &l) { line = l; }
	void update();   // rebuilds every row for the current line
};

#endif
