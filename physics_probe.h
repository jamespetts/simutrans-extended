/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef PHYSICS_PROBE_H
#define PHYSICS_PROBE_H


class karte_t;

/**
 * The engine-side physics identity harness (see ai/ex-15/physics-identities.md).
 *
 * Builds consists in memory from the loaded pakset descriptors, runs one
 * convoy_t::calc_move() frame for each scenario, and checks the mass, rolling,
 * way-base, drag, force, work, charge, traction-share and sign identities from
 * quantities computed independently of the code under test.
 *
 * Writes physics-probe.csv in the current working directory and prints a
 * pass/fail summary. Returns the number of failed checks (0 = all passed).
 *
 * This runs only from the -physics_probe command line flag, after the world
 * has been created by -generate_map. It does not change simulation behaviour.
 */
int run_physics_probe(karte_t *welt);

#endif
