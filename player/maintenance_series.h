/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef PLAYER_MAINTENANCE_SERIES_H
#define PLAYER_MAINTENANCE_SERIES_H


#include "../simtypes.h"

/**
 * The prices.tab series used for recurring map-object maintenance.
 *
 * The finance_t accumulator stores a nominal total for each series. The month
 * change applies the buildings index to the buildings total and the
 * infrastructure index to the infrastructure total, once each.
 *
 * Every building uses MS_BUILDINGS, including bus stops, station platforms,
 * bus terminals, docks, station extensions, depots, headquarters and
 * signalboxes. Transformers also use MS_BUILDINGS. Ways, bridges, tunnels,
 * wayobjects, roadsigns, piers and powerlines use MS_INFRASTRUCTURE.
 */
enum maintenance_series : uint8 {
	MS_BUILDINGS = 0,
	MS_INFRASTRUCTURE,
	MS_COUNT
};

#endif
