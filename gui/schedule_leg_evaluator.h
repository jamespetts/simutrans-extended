/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_SCHEDULE_LEG_EVALUATOR_H
#define GUI_SCHEDULE_LEG_EVALUATOR_H


#include "../dataobj/route.h"
#include "../tpl/vector_tpl.h"
#include "../utils/cbuffer_t.h"


class schedule_t;
class player_t;
class convoi_t;
class simline_t;


/**
 * Client-side leg compatibility evaluation for the schedule window
 * (Route Compatibility Marker). For each schedule entry it checks the leg
 * to the next visit of the schedule with the game's own route search,
 * using the consists as they stand: red when the consist cannot route
 * there (weight blocking, missing electrification, way restrictions, or no
 * route), amber when it can route but a weight limit forces reduced speed.
 * It reads no consist orders except to add a caveat sentence to the
 * tooltip, and it is display-only: it never writes simulation state, draws
 * no randomness and sends no commands, so each network peer may evaluate
 * at its own cadence.
 *
 * Safety contract (audited against ai/sync-and-determinism.md and
 * ai/threading.md): searches run on the main thread through
 * route_t::calc_route directly, never through the vehicle-level
 * calc_route wrappers, which write live convoy state. Before a frame's
 * work begins, karte_t::await_convoy_threads() parks the convoy workers,
 * whose route finding writes convoy state and schedule reverse flags that
 * this evaluator reads. Searches are wrapped in intr_disable/intr_enable
 * so builds without MULTI_THREAD cannot advance the simulation through
 * the route search's INT_CHECK while the window draws.
 *
 * step() advances one leg attempt per call (one per frame): a long water
 * leg may try the ocean search before the ordinary search within the same
 * attempt, as water_vehicle_t::calc_route does, and the unlimited-weight
 * retry after a failed search takes its own call.
 * Results are cached per entry. Schedule edits (an entry's position or
 * flags, the mirror flag, an order's length) are noticed every frame from
 * the window's working copy; the consists' formation and the weight-limit
 * setting are re-checked whenever an entry is dirty, and a slow
 * round-robin sweep dirties one entry per second so formation changes and
 * map changes (new bridges, electrification) are picked up without any
 * edit.
 */
class schedule_leg_evaluator_t
{
public:
	enum leg_grade_t { leg_pending, leg_ok, leg_slow, leg_blocked };

	enum leg_reason_t {
		reason_none,
		reason_weight,          ///< routing blocked by a weight limit
		reason_electrification, ///< a stop tile's way lacks needed electrification
		reason_way_restriction, ///< a stop tile's way excludes the consist
		reason_too_complex,     ///< route search step limit exceeded
		reason_no_route         ///< no route, no more specific reason found
	};

	struct leg_result_t {
		leg_grade_t grade;
		leg_reason_t reason;
		uint8 slow_factor;      ///< 3 or 10 when grade is leg_slow
		uint32 consist_tons;    ///< the consist's value against the binding limit
		uint32 limit_tons;      ///< the binding weight limit (0 = none named)
		bool bridge_limit;      ///< true: bridge weight limit, false: axle load limit
		bool at_arrival;        ///< the named stop tile is the leg's arrival
		uint8 departure_index;  ///< schedule index of the leg's departure entry
		uint8 arrival_index;    ///< schedule index of the leg's arrival entry
		bool both_blocked;      ///< mirrored segment: both directions are blocked
		sint32 worst_convoy;    ///< line view: id of the consist giving the grade; -1 in consist view

		leg_result_t() : grade(leg_pending), reason(reason_none), slow_factor(0),
			consist_tons(0), limit_tons(0), bridge_limit(false), at_arrival(false),
			departure_index(0), arrival_index(0), both_blocked(false), worst_convoy(-1) {}
	};

private:
	struct entry_cache_t {
		uint64 signature;       ///< consist-side part (needs parked workers)
		uint64 sched_signature; ///< schedule-side part (checked every frame)
		bool signature_valid;
		bool dirty;
		// Evaluation state machine over (consist, direction, attempt).
		bool evaluating;
		uint16 consist_index;
		uint8 direction;       ///< 0 outward, 1 return visit of a mirrored schedule
		bool retry_unlimited;  ///< the failed search is being re-run without weight
		leg_result_t accum;    ///< worst result over the combinations so far
		leg_result_t published;
		uint32 revision;       ///< bumped on every publish; rows cache against it
		cbuffer_t tooltip;

		entry_cache_t() : signature(0), sched_signature(0), signature_valid(false), dirty(true),
			evaluating(false), consist_index(0), direction(0),
			retry_unlimited(false), revision(0) {}
	};

	// Pointers, as elsewhere in the schedule window: the cache owns its
	// elements and frees them on reset and destruction.
	vector_tpl<entry_cache_t*> cache;
	const schedule_t *last_schedule = NULL;
	// One search scratch route reused across legs, never saved.
	route_t search_route;
	uint32 last_sweep_ms = 0;
	uint8 sweep_index = 0;

	uint32 consist_count(convoi_t *convoy, const simline_t *line) const;
	convoi_t *get_consist(convoi_t *convoy, const simline_t *line, uint32 index) const;
	uint64 build_consist_signature(convoi_t *convoy, const simline_t *line) const;

	/**
	 * Searches the leg from entries[index] to the next visit, travelling
	 * in the given direction. unlimited zeroes the weight
	 * parameters so weight limits cannot block the search. On success the
	 * result is graded for weight-slow tiles with
	 * vehicle_t::get_overweight_speed_divisor per route tile, the same
	 * classification vehicle_t::calc_speed_limit applies to a running
	 * consist. Does not diagnose failures beyond reason_too_complex.
	 */
	route_t::route_result_t search_leg(convoi_t *cnv, const schedule_t *schedule,
		uint8 from_index, uint8 to_index, bool unlimited, leg_result_t &out);

	/// Names a movement reason at a stop tile, or returns false.
	bool tile_movement_reason(convoi_t *cnv, const schedule_t *schedule,
		leg_result_t &out);

	/// Finds the binding weight limit along the last found route, for the reason text.
	void name_weight_limit(convoi_t *cnv, leg_result_t &out);

	void publish(schedule_t *schedule, player_t *player, uint8 index, entry_cache_t &c);

public:
	schedule_leg_evaluator_t() {}
	~schedule_leg_evaluator_t();

	/**
	 * Advances the evaluation by at most one route search. convoy is the
	 * consist in a consist-bound view, line the line in a line-bound view
	 * (the worst grade among its consists wins); both NULL clears the
	 * markers. schedule is the window's working copy.
	 */
	void step(schedule_t *schedule, player_t *player, convoi_t *convoy, const simline_t *line);

	const leg_result_t &get_result(uint8 index) const;
	uint32 get_revision(uint8 index) const;
	const char *get_tooltip(uint8 index) const;
};

#endif