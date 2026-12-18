/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "../simworld.h"
#include "../simconvoi.h"
#include "../simline.h"
#include "../simhalt.h"
#include "../simintr.h"
#include "../simunits.h"
#include "../sys/simsys.h"

#include "../dataobj/schedule.h"
#include "../dataobj/schedule_entry.h"
#include "../dataobj/consist_order_t.h"
#include "../dataobj/translator.h"

#include "../vehicle/vehicle.h"

#include "../boden/grund.h"
#include "../boden/wege/weg.h"

#include "schedule_leg_evaluator.h"


// One cached entry is re-evaluated per sweep tick even without any edit, so
// map changes (a new bridge, electrification work) reach the display.
static const uint32 LEG_SWEEP_INTERVAL_MS = 1000;


schedule_leg_evaluator_t::~schedule_leg_evaluator_t()
{
	FOR(vector_tpl<entry_cache_t*>, c, cache) {
		delete c;
	}
}


uint32 schedule_leg_evaluator_t::consist_count(convoi_t *convoy, const simline_t *line) const
{
	if (convoy != NULL) {
		return 1;
	}
	return line != NULL ? line->count_convoys() : 0;
}


convoi_t *schedule_leg_evaluator_t::get_consist(convoi_t *convoy, const simline_t *line, uint32 index) const
{
	if (convoy != NULL) {
		return convoy;
	}
	if (line != NULL && index < line->count_convoys()) {
		convoihandle_t h = line->get_convoy(index);
		return h.is_bound() ? h.get_rep() : NULL;
	}
	return NULL;
}


static uint64 leg_hash_mix(uint64 hash, uint64 value)
{
	return (hash ^ value) * 1099511628211ULL;
}


uint64 schedule_leg_evaluator_t::build_consist_signature(convoi_t *convoy, const simline_t *line) const
{
	uint64 sig = 1469598103934665603ULL;
	sig = leg_hash_mix(sig, world()->get_settings().get_enforce_weight_limits());
	const uint32 count = consist_count(convoy, line);
	sig = leg_hash_mix(sig, count);
	for (uint32 c = 0; c < count; c++) {
		// The summary getters lazily revalidate the consist's own derived
		// caches (the consist windows do the same). Safe here because step()
		// has parked the convoy workers before any consist read.
		convoi_t *cnv = get_consist(convoy, line, c);
		if (cnv == NULL || cnv->get_vehicle_count() == 0) {
			sig = leg_hash_mix(sig, 0);
			continue;
		}
		sig = leg_hash_mix(sig, cnv->get_vehicle_count());
		sig = leg_hash_mix(sig, (uint64)cnv->get_weight_summary().weight);
		sig = leg_hash_mix(sig, cnv->get_highest_axle_load());
		sig = leg_hash_mix(sig, (uint64)(uintptr_t)cnv->front()->get_desc());
	}
	return sig;
}


route_t::route_result_t schedule_leg_evaluator_t::search_leg(convoi_t *cnv, const schedule_t *schedule,
	uint8 from_index, uint8 to_index, bool unlimited, leg_result_t &out)
{
	vehicle_t *driver = cnv->front();
	const koord3d from = schedule->entries[from_index].pos;
	const koord3d to = schedule->entries[to_index].pos;
	out.departure_index = from_index;
	out.arrival_index = to_index;

	const uint32 axle_load = unlimited ? 0 : cnv->get_highest_axle_load();
	const uint32 weight_tons = unlimited ? 0 : (uint32)(cnv->get_weight_summary().weight / 1000);
	const sint32 max_kmh = speed_to_kmh(cnv->get_min_top_speed());
	const bool tall = cnv->has_tall_vehicles();
	const sint32 tile_length = cnv->get_true_tile_length();

	route_t::route_result_t result;
	const bool intr_was_enabled = intr_is_enabled();
	intr_disable();
	if (driver->get_waytype() == water_wt
		&& driver->get_desc()->get_way_constraints().get_permissive() == 0
		&& shortest_distance(from.get_2d(), to.get_2d()) >= 512) {
		// Mirror water_vehicle_t::calc_route: ocean-going vessels try the
		// ocean route first on long legs, then the ordinary search.
		const grund_t *start_gr = world()->lookup(from);
		const grund_t *end_gr = world()->lookup(to);
		result = route_t::no_route;
		if (start_gr != NULL && end_gr != NULL && start_gr->is_water() && end_gr->is_water()) {
			result = search_route.calc_ocean_route(world(), from, to, driver, max_kmh, tall);
		}
		if (result != route_t::valid_route) {
			search_route.clear();
			result = search_route.calc_route(world(), from, to, driver, max_kmh, axle_load, tall, tile_length, SINT64_MAX_VALUE, weight_tons);
		}
	}
	else {
		result = search_route.calc_route(world(), from, to, driver, max_kmh, axle_load, tall, tile_length, SINT64_MAX_VALUE, weight_tons);
	}
	if (intr_was_enabled) {
		intr_enable();
	}

	if (result == route_t::valid_route || result == route_t::valid_route_halt_too_short) {
		out.grade = leg_ok;
		const uint8 setting = world()->get_settings().get_enforce_weight_limits();
		if (!unlimited && (setting == 1 || setting == 3)) {
			// Grade with the running consist's own weight classification,
			// per tile of the found route. The consist's whole tile length
			// stands in for the bridge length, as in vehicle_t::calc_speed_limit.
			const uint32 axles = cnv->get_highest_axle_load();
			const uint32 bridge_load = driver->get_bridge_load(cnv->get_tile_length());
			const koord3d_vector_t &tiles = search_route.get_route();
			for (uint32 t = 0; t < tiles.get_count(); t++) {
				const grund_t *gr = world()->lookup(tiles[t]);
				const weg_t *w = gr != NULL ? gr->get_weg(driver->get_waytype()) : NULL;
				if (w == NULL) {
					continue;
				}
				const uint8 divisor = driver->get_overweight_speed_divisor(w, cnv->get_tile_length());
				if (divisor > 1 && (out.grade == leg_ok || divisor > out.slow_factor)) {
					out.grade = leg_slow;
					out.slow_factor = divisor;
					if (axles > w->get_max_axle_load()) {
						out.bridge_limit = false;
						out.consist_tons = axles;
						out.limit_tons = w->get_max_axle_load();
					}
					else {
						out.bridge_limit = true;
						out.consist_tons = bridge_load;
						out.limit_tons = w->get_bridge_weight_limit();
					}
				}
			}
		}
		return result;
	}
	out.grade = leg_blocked;
	out.reason = result == route_t::route_too_complex ? reason_too_complex : reason_none;
	return result;
}


bool schedule_leg_evaluator_t::tile_movement_reason(convoi_t *cnv, const schedule_t *schedule,
	leg_result_t &out)
{
	// The departure tile first, then the arrival tile.
	for (int end = 0; end < 2; end++) {
		const uint8 at = end == 0 ? out.departure_index : out.arrival_index;
		const grund_t *gr = world()->lookup(schedule->entries[at].pos);
		const weg_t *w = gr != NULL ? gr->get_weg(cnv->front()->get_waytype()) : NULL;
		if (w == NULL) {
			continue;
		}
		if (cnv->needs_electrification() && !w->is_electrified()) {
			out.reason = reason_electrification;
			out.at_arrival = end == 1;
			return true;
		}
		if (!cnv->check_way_constraints_for_route_search(*w)) {
			out.reason = reason_way_restriction;
			out.at_arrival = end == 1;
			return true;
		}
	}
	return false;
}


void schedule_leg_evaluator_t::name_weight_limit(convoi_t *cnv, leg_result_t &out)
{
	vehicle_t *driver = cnv->front();
	const uint32 axles = cnv->get_highest_axle_load();
	const uint32 bridge_load = driver->get_bridge_load(cnv->get_tile_length());
	// The most exceeded limit along the unlimited-weight route, using the
	// running consist's adjustment. A zero limit counts as infinitely
	// exceeded.
	uint32 worst_ratio = 0;
	out.reason = reason_weight;
	out.limit_tons = 0;
	const koord3d_vector_t &tiles = search_route.get_route();
	for (uint32 t = 0; t < tiles.get_count(); t++) {
		const grund_t *gr = world()->lookup(tiles[t]);
		const weg_t *w = gr != NULL ? gr->get_weg(driver->get_waytype()) : NULL;
		if (w == NULL) {
			continue;
		}
		if (axles > w->get_max_axle_load()) {
			const uint32 ratio = w->get_max_axle_load() == 0 ? 0xFFFFFFFFu : (axles * 100) / w->get_max_axle_load();
			if (ratio > worst_ratio) {
				worst_ratio = ratio;
				out.bridge_limit = false;
				out.consist_tons = axles;
				out.limit_tons = w->get_max_axle_load();
			}
		}
		if (bridge_load > w->get_bridge_weight_limit()) {
			const uint32 ratio = w->get_bridge_weight_limit() == 0 ? 0xFFFFFFFFu : (bridge_load * 100) / w->get_bridge_weight_limit();
			if (ratio > worst_ratio) {
				worst_ratio = ratio;
				out.bridge_limit = true;
				out.consist_tons = bridge_load;
				out.limit_tons = w->get_bridge_weight_limit();
			}
		}
	}
	if (worst_ratio == 0) {
		// The search blocked on its own contiguous-bridge weight adjustment
		// where the runtime's whole-consist adjustment finds no breach; name
		// the reason without numbers.
		out.consist_tons = 0;
	}
}


static const char *leg_stop_name(const koord3d &pos, const player_t *player)
{
	halthandle_t halt = haltestelle_t::get_halt(pos, player);
	if (halt.is_bound()) {
		return halt->get_name();
	}
	const grund_t *gr = world()->lookup(pos);
	if (gr != NULL && gr->get_depot() != NULL) {
		return translator::translate("Depot");
	}
	return pos.get_str();
}


void schedule_leg_evaluator_t::publish(schedule_t *schedule, player_t *player, uint8 index, entry_cache_t &c)
{
	c.published = c.accum;
	c.tooltip.clear();
	const leg_result_t &r = c.published;
	if (r.grade == leg_slow || r.grade == leg_blocked) {
		if (r.worst_convoy >= 0 && (uint32)r.worst_convoy < world()->convoys().get_count()) {
			convoihandle_t h = world()->convoys()[(uint16)r.worst_convoy];
			if (h.is_bound()) {
				c.tooltip.printf("%s: ", h->get_name());
			}
		}
		const koord3d departure_pos = schedule->entries[r.departure_index].pos;
		const koord3d arrival_pos = schedule->entries[r.arrival_index].pos;
		const koord3d reason_pos = schedule->entries[r.at_arrival ? r.arrival_index : r.departure_index].pos;
		switch (r.grade == leg_slow ? 0 : r.reason) {
			case 0: // leg_slow
			case reason_weight: {
				if (r.grade == leg_slow || r.consist_tons != 0) {
					cbuffer_t part;
					part.printf(translator::translate(r.bridge_limit
						? "This consist's weight on a bridge is %u t; a bridge on the route to %s is limited to %u t."
						: "This consist's axle load is %u t; a way on the route to %s is limited to %u t."),
						r.consist_tons, leg_stop_name(arrival_pos, player), r.limit_tons);
					c.tooltip.append(part);
					c.tooltip.append(" ");
				}
				if (r.grade == leg_slow) {
					c.tooltip.append(translator::translate(r.slow_factor <= 3
						? "It can pass only at reduced speed (a third of the line speed)."
						: "It can pass only at reduced speed (a tenth of the line speed)."));
				}
				else if (r.consist_tons != 0) {
					c.tooltip.append(translator::translate("Under the current weight limit setting the consist cannot route there at all."));
				}
				else {
					c.tooltip.append(translator::translate("Route impassable: this consist is too heavy for a weight limit on the way."));
				}
				break;
			}
			case reason_electrification:
				c.tooltip.printf(translator::translate("Route impassable: the way at %s is not electrified, and this consist needs electrification."),
					leg_stop_name(reason_pos, player));
				break;
			case reason_way_restriction:
				c.tooltip.printf(translator::translate("Route impassable: way restrictions at %s exclude this consist."),
					leg_stop_name(reason_pos, player));
				break;
			case reason_too_complex:
				c.tooltip.append(translator::translate("Route impassable: the leg is too long or complex for the route search."));
				break;
			default:
				if (r.both_blocked) {
					c.tooltip.printf(translator::translate("Route impassable between %s and %s: no valid route for this consist."),
						leg_stop_name(departure_pos, player), leg_stop_name(arrival_pos, player));
				}
				else {
					c.tooltip.printf(translator::translate("Route impassable from %s to %s: no valid route for this consist."),
						leg_stop_name(departure_pos, player), leg_stop_name(arrival_pos, player));
				}
				break;
		}
		// No prediction through orders: the display grades the consist as
		// it stands, and says so where an order may change it.
		if (schedule->entry_has_consist_order(schedule->entries[r.departure_index].unique_entry_id)
			&& schedule->get_consist_order(schedule->entries[r.departure_index].unique_entry_id).get_count() > 0) {
			c.tooltip.append(" ");
			c.tooltip.append(translator::translate("The consist may be different after this stop's order."));
		}
	}
	c.revision++;
	c.dirty = false;
	c.evaluating = false;
}


void schedule_leg_evaluator_t::step(schedule_t *schedule, player_t *player, convoi_t *convoy, const simline_t *line)
{
	if (schedule == NULL) {
		return;
	}
	const uint8 count = schedule->get_count();
	if (schedule != last_schedule || cache.get_count() != count) {
		FOR(vector_tpl<entry_cache_t*>, c, cache) {
			delete c;
		}
		cache.clear();
		for (uint8 i = 0; i < count; i++) {
			cache.append(new entry_cache_t());
		}
		last_schedule = schedule;
		sweep_index = 0;
	}

	// Nothing to grade without a consist: clear the markers.
	const uint32 cnv_count = consist_count(convoy, line);
	if (cnv_count == 0) {
		for (uint8 i = 0; i < count; i++) {
			entry_cache_t &c = *cache[i];
			if (c.published.grade != leg_pending || c.dirty) {
				c.accum = leg_result_t();
				c.dirty = false;
				c.evaluating = false;
				c.signature_valid = false;
				publish(schedule, player, i, c);
			}
		}
		return;
	}

	// The sweep marks one entry per tick even without edits.
	const uint32 now = dr_time();
	if (count > 1 && now - last_sweep_ms >= LEG_SWEEP_INTERVAL_MS) {
		last_sweep_ms = now;
		sweep_index = (uint8)((sweep_index + 1) % count);
		cache[sweep_index]->dirty = true;
	}

	// Schedule-side signatures, checked every frame: the working copy is
	// main-thread state, so edits (a moved stop, the mirror flag, an order)
	// mark their entry dirty without parking the convoy workers.
	for (uint8 i = 0; i < count; i++) {
		entry_cache_t &c = *cache[i];
		const schedule_entry_t &e = schedule->entries[i];
		const uint8 next_i = (i + 1 < count) ? (uint8)(i + 1) : (uint8)0;
		const schedule_entry_t &en = schedule->entries[next_i];
		uint64 sig = 1469598103934665603ULL;
		sig = leg_hash_mix(sig, (uint64)(uint16)e.pos.x + ((uint64)(uint16)e.pos.y << 16) + ((uint64)(uint16)e.pos.z << 32));
		sig = leg_hash_mix(sig, (uint64)(uint16)en.pos.x + ((uint64)(uint16)en.pos.y << 16) + ((uint64)(uint16)en.pos.z << 32));
		sig = leg_hash_mix(sig, e.flags);
		sig = leg_hash_mix(sig, e.unique_entry_id);
		sig = leg_hash_mix(sig, schedule->is_mirrored() ? 1 : 0);
		const uint32 order_count = schedule->entry_has_consist_order(e.unique_entry_id)
			? schedule->get_consist_order(e.unique_entry_id).get_count() : 0;
		sig = leg_hash_mix(sig, order_count);
		if (c.sched_signature != sig) {
			c.sched_signature = sig;
			c.dirty = true;
			c.evaluating = false;
		}
	}

	bool any_dirty = false;
	for (uint8 i = 0; i < count; i++) {
		if (cache[i]->dirty) {
			any_dirty = true;
			break;
		}
	}
	if (!any_dirty) {
		return;
	}

	// Park the convoy workers before reading consist state or searching:
	// their route finding writes convoy fields and schedule reverse flags
	// (ai/threading.md, shared-state mutation inventory). Joining them here
	// changes nothing about their results, only when they finish.
	world()->await_convoy_threads();

	// Consist-side signatures after the await, so every consist read is
	// race-free. Reached only when something is dirty (an edit was seen
	// above, or the sweep ticked), so a formation change is picked up
	// within one sweep interval.
	const uint64 consist_sig = build_consist_signature(convoy, line);
	any_dirty = false;
	for (uint8 i = 0; i < count; i++) {
		entry_cache_t &c = *cache[i];
		if (!c.signature_valid || c.signature != consist_sig) {
			c.signature = consist_sig;
			c.signature_valid = true;
			c.dirty = true;
			c.evaluating = false;
		}
		if (c.dirty) {
			any_dirty = true;
		}
	}
	if (!any_dirty) {
		return;
	}

	// One leg attempt per call. The state machine walks the dirty entry's
	// (consist, direction, attempt) combinations across calls.
	for (uint8 i = 0; i < count; i++) {
		entry_cache_t &c = *cache[i];
		if (!c.dirty) {
			continue;
		}
		if (!c.evaluating) {
			c.evaluating = true;
			c.accum = leg_result_t();
			c.accum.grade = leg_ok;
			c.consist_index = 0;
			c.direction = 0;
			c.retry_unlimited = false;
		}
		// Segment i is the visual route bar between entry i and entry i+1
		// (or the wrap bar from count-1 to 0 when not mirrored). On a mirrored
		// schedule the last entry has only the turnaround icon below it and no
		// segment of its own, because its return leg (count-1 -> count-2) is
		// direction 1 of segment count-2.
		if (count <= 1 || (schedule->is_mirrored() && i == count - 1)) {
			c.accum = leg_result_t();
			c.accum.grade = leg_ok;
			publish(schedule, player, i, c);
			return;
		}
		const uint8 next_i = (i + 1 < count) ? (uint8)(i + 1) : (uint8)0;
		const bool mirrored_segment = schedule->is_mirrored() && (i + 1 < count);
		for (;;) {
			if (c.consist_index >= cnv_count) {
				publish(schedule, player, i, c);
				return;
			}
			convoi_t *cnv = get_consist(convoy, line, c.consist_index);
			if (cnv == NULL || cnv->get_vehicle_count() == 0) {
				// Nothing to grade for this consist.
				c.consist_index++;
				c.direction = 0;
				c.retry_unlimited = false;
				continue;
			}
			const uint8 from_idx = c.direction == 0 ? i : next_i;
			const uint8 to_idx = c.direction == 0 ? next_i : i;
			leg_result_t r;
			const route_t::route_result_t result = search_leg(cnv, schedule, from_idx, to_idx, c.retry_unlimited, r);
			if (result == route_t::valid_route || result == route_t::valid_route_halt_too_short) {
				if (c.retry_unlimited) {
					// The real-weight search failed but the unlimited one
					// found a route: a weight limit blocks the leg.
					r.grade = leg_blocked;
					name_weight_limit(cnv, r);
				}
			}
			else if (!c.retry_unlimited && result != route_t::route_too_complex
				&& world()->get_settings().get_enforce_weight_limits() > 0) {
				// Failed with weight enforced: one unlimited re-run, on the
				// next call, separates a weight cause from a movement cause.
				c.retry_unlimited = true;
				return;
			}
			else {
				if (r.reason == reason_none && !tile_movement_reason(cnv, schedule, r)) {
					r.reason = reason_no_route;
				}
			}
			// Worst-of merge over the combinations.
			if (r.grade == leg_blocked && c.accum.grade == leg_blocked && c.direction == 1) {
				c.accum.both_blocked = true;
			}
			else if (r.grade > c.accum.grade
				|| (r.grade == leg_slow && c.accum.grade == leg_slow && r.slow_factor > c.accum.slow_factor)) {
				c.accum = r;
				c.accum.worst_convoy = convoy == NULL ? (sint32)cnv->self.get_id() : -1;
			}
			// Advance to the next combination; the next attempt, if any,
			// runs on the next call (one attempt per frame).
			if (c.direction == 0 && mirrored_segment) {
				c.direction = 1;
			}
			else {
				c.consist_index++;
				c.direction = 0;
			}
			c.retry_unlimited = false;
			return;
		}
	}
}


const schedule_leg_evaluator_t::leg_result_t &schedule_leg_evaluator_t::get_result(uint8 index) const
{
	static const leg_result_t pending;
	return index < cache.get_count() ? cache[index]->published : pending;
}


uint32 schedule_leg_evaluator_t::get_revision(uint8 index) const
{
	return index < cache.get_count() ? cache[index]->revision : 0;
}


const char *schedule_leg_evaluator_t::get_tooltip(uint8 index) const
{
	return index < cache.get_count() ? (const char *)cache[index]->tooltip : "";
}