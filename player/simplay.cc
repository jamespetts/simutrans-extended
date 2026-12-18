/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "../simconvoi.h"
#include "../simdebug.h"
#include "../simdepot.h"
#include "../simhalt.h"
#include "../simintr.h"
#include "../simline.h"
#include "../simmesg.h"
#include "../simsound.h"
#include "../simticker.h"
#include "../simtool.h"
#include "../gui/simwin.h"
#include "../simworld.h"
#include "../simsignalbox.h"

#include "../display/viewport.h"

#include "../bauer/brueckenbauer.h"
#include "../bauer/hausbauer.h"
#include "../bauer/vehikelbauer.h"
#include "../dataobj/replace_data.h"
#include "../bauer/tunnelbauer.h"

#include "../descriptor/tunnel_desc.h"
#include "../descriptor/vehicle_desc.h"
#include "../descriptor/way_desc.h"

#include "../boden/grund.h"

#include "../bauer/wegbauer.h"

#include "../dataobj/settings.h"
#include "../dataobj/scenario.h"
#include "../dataobj/loadsave.h"
#include "../dataobj/translator.h"
#include "../dataobj/environment.h"
#include "../dataobj/schedule.h"

#include "../network/network_socket_list.h"

#include "../obj/bruecke.h"
#include "../obj/gebaeude.h"
#include "../obj/leitung2.h"
#include "../obj/tunnel.h"
#include "../obj/roadsign.h"

#include "../gui/messagebox.h"
#include "../gui/player_frame_t.h"
#include "../gui/player_ranking_frame.h"

#include "../utils/cbuffer_t.h"
#include "../utils/simstring.h"

#include "../vehicle/air_vehicle.h"
#include "../vehicle/vehicle.h"

#include "simplay.h"
#include "finance.h"

karte_ptr_t player_t::welt;

#ifdef MULTI_THREAD
#include "../utils/simthread.h"
static pthread_mutex_t load_mutex = PTHREAD_MUTEX_INITIALIZER;
#endif

player_t::player_t(uint8 nr) :
	simlinemgmt()
{
	finance = new finance_t(this, welt);
	player_nr = nr;
	player_age = 0;
	active = false; // Don't start as an AI player
	locked = false; // allowed to change anything
	unlock_pending = false;
	has_been_warned_about_no_money_for_renewals = false;
	selected_signalbox = NULL;

	headquarter_pos = koord::invalid;
	headquarter_level = 0;

	allow_voluntary_takeover = false;

	welt->get_settings().set_player_color_to_default(this);

	// we have different AI, try to find out our type:
	sprintf(player_name_buf,"player %i",player_nr-1);

	const bool allow_access_by_default = player_nr == 1;

	for(int i = 0; i < MAX_PLAYER_COUNT; i ++)
	{
		access[i] = allow_access_by_default;
	}

	// By default, allow access to the public player.
	// In most cases, the public player can override the absence of
	// access in any event, but this is relevant to whether private
	// cars may use player roads.
	access[1] = true;

	for( uint8 i=0; i < simline_t::MAX_LINE_TYPE; ++i ) {
		favorite_livery_scheme[i]=UINT16_MAX;
	}

	for (uint8 i = 0; i < fleet_policy_count; i++)
	{
		fleet_policy_t policy;
		policy.policy_nr = i;
		fleet_policies.append(policy);
	}
}


player_t::~player_t()
{
	while(  !messages.empty()  ) {
		delete messages.remove_first();
	}
	destroy_win(magic_finances_t + get_player_nr());
	destroy_win(magic_convoi_list + get_player_nr());
	destroy_win(magic_halt_list + get_player_nr());
	destroy_win(magic_line_management_t + get_player_nr());
	destroy_win(magic_convoi_list_filter + get_player_nr());
	destroy_win(magic_line_list + get_player_nr());
	destroy_win(magic_ai_options_t + get_player_nr());
	delete finance;
	finance = NULL;
}


void player_t::book_construction_costs(player_t * const player, const sint64 amount, const koord k, const waytype_t wt)
{
	if(player!=NULL) {
		player->finance->book_construction_costs(amount, wt);
		if(k != koord::invalid) {
			player->add_money_message(amount, k);
		}
	}
}


sint64 player_t::add_maintenance(sint64 change, maintenance_series series, waytype_t const wt)
{
	sint64 tmp = 0;
#ifdef MULTI_THREAD
		pthread_mutex_lock( &load_mutex  );
#endif
	tmp = finance->book_maintenance(change, series, wt);
#ifdef MULTI_THREAD
		pthread_mutex_unlock( &load_mutex  );
#endif
	return tmp;
}


void player_t::add_staff(sint64 change, uint8 staff_type, waytype_t const wt)
{
#ifdef MULTI_THREAD
		pthread_mutex_lock( &load_mutex  );
#endif
	finance->book_staff(change, staff_type, wt);
#ifdef MULTI_THREAD
		pthread_mutex_unlock( &load_mutex  );
#endif
}


void player_t::add_money_message(const sint64 amount, const koord pos)
{
	if(amount != 0  &&  player_nr != 1) {
		if(  koord_distance(welt->get_viewport()->get_world_position(),pos)<2*(uint32)(display_get_width()/get_tile_raster_width())+3  ) {
			// only display, if near the screen ...
			add_message(amount, pos);

			// and same for sound too ...
			if(  amount>=10000  &&  !welt->is_fast_forward()  ) {
				welt->play_sound_area_clipped(pos, SFX_CASH, CASH_SOUND, ignore_wt );
			}
		}
	}
}


void player_t::book_new_vehicle(const sint64 amount, const koord k, const waytype_t wt)
{
	finance->book_new_vehicle(amount, wt);
	add_money_message(amount, k);
}

void player_t::book_vehicle_number(const sint64 count, const waytype_t wt)
{
	finance->book_vehicle_number(count, wt);
}


void player_t::book_revenue(const sint64 amount, const koord k, const waytype_t wt, sint32 index)
{
	finance->book_revenue(amount, wt, index);
	add_money_message(amount, k);
}

void player_t::book_tax(const sint64 amount)
{
	finance->book_tax(amount);
}

void player_t::book_way_renewal(const sint64 amount, const waytype_t wt)
{
	finance->book_way_renewal(-amount, wt);
}

void player_t::book_way_length(const sint64 len, const waytype_t wt)
{
	// weg_t::finish_rd() (which calls this via add_way_length) runs on the
	// world_xy_loop worker threads during savegame loading, so the finance
	// writes must take the same lock as add_maintenance() above.
#ifdef MULTI_THREAD
	pthread_mutex_lock( &load_mutex  );
#endif
	finance->book_way_length(len, wt);
#ifdef MULTI_THREAD
	pthread_mutex_unlock( &load_mutex  );
#endif
}


void player_t::book_running_costs(const sint64 amount, const waytype_t wt)
{
	finance->book_running_costs(amount, wt);
}

void player_t::book_staff_costs(const sint64 amount, const waytype_t wt)
{
	finance->book_staff_costs(amount, wt);
}

void player_t::book_fuel_costs(const sint64 amount, const waytype_t wt)
{
	finance->book_fuel_costs(amount, wt);
}

void player_t::book_fuel_duty(const sint64 amount, const waytype_t wt)
{
	finance->book_fuel_duty(amount, wt);
	// Duty is a transfer to the public player, not a cost that disappears.
	player_t *public_player = welt->get_public_player();
	if (public_player != NULL && public_player != this)
	{
		public_player->book_tax(-amount);
	}
}

void player_t::book_convoy_distance(const sint64 distance, const waytype_t wt, uint8 vehicle_count)
{
	finance->book_convoy_distance(distance, wt, vehicle_count);
}

void player_t::book_vehicle_maintenance(const sint64 amount, const waytype_t wt)
{
	finance->book_vehicle_maintenance_with_bits(amount, wt);
	// Consider putting messages in here
}

void player_t::book_vehicle_maintenance_one_off(const sint64 amount, const waytype_t wt)
{
	finance->book_vehicle_maintenance_one_off(amount, wt);
}


void player_t::book_toll_paid(const sint64 amount, const waytype_t wt)
{
	finance->book_toll_paid(amount, wt);
}


void player_t::book_toll_received(const sint64 amount, const waytype_t wt)
{
	finance->book_toll_received(amount, wt);
}


void player_t::book_transported(const sint64 amount, const waytype_t wt, int index)
{
	finance->book_transported(amount, wt, index);
}

bool player_t::can_afford(const sint64 price) const
{
	return (is_public_service() || finance->can_afford(price));
}

bool player_t::can_afford(player_t* player, sint64 price)
{
	if (!player) {
		// If there is no player involved, it can be afforded
		return true;
	} else {
		return player->can_afford(price);
	}
}

const char* player_t::get_name() const
{
	return translator::translate(player_name_buf);
}


void player_t::set_name(const char *new_name)
{
	if( env_t::networkmode ) {
		cbuffer_t buf;
		buf.printf(translator::translate("%s now known as %s."), player_name_buf, new_name);
		welt->get_message()->add_message(buf, koord::invalid, message_t::ai, color_idx_to_rgb(player_color_1));
	}

	tstrncpy( player_name_buf, new_name, lengthof(player_name_buf) );

	// update player window
	if (ki_kontroll_t *frame = dynamic_cast<ki_kontroll_t *>( win_get_magic(magic_ki_kontroll_t) ) ) {
		frame->update_data();
	}

	// update player ranking window
	if (player_ranking_frame_t *frame = dynamic_cast<player_ranking_frame_t *>( win_get_magic(magic_player_ranking) ) ) {
		frame->update_buttons();
	}

}


player_t::income_message_t::income_message_t( sint64 betrag, koord p )
{
	money_to_string(str, betrag/100.0);
	alter = 127;
	pos = p;
	amount = betrag;
}


void *player_t::income_message_t::operator new(size_t /*s*/)
{
	return freelist_t::gimme_node(sizeof(player_t::income_message_t));
}


void player_t::income_message_t::operator delete(void *p)
{
	freelist_t::putback_node(sizeof(player_t::income_message_t),p);
}


void player_t::display_messages()
{
	const viewport_t *vp = welt->get_viewport();

	for(income_message_t* const m : messages) {

		const scr_coord scr_pos = vp->get_screen_coord(koord3d(m->pos,welt->lookup_hgt(m->pos)),koord(0,m->alter >> 4)) + scr_coord((get_tile_raster_width()-display_calc_proportional_string_len_width(m->str, 0x7FFF))/2,0);

		display_shadow_proportional_rgb( scr_pos.x, scr_pos.y, PLAYER_FLAG|color_idx_to_rgb(player_color_1+3), color_idx_to_rgb(COL_BLACK), m->str, true);
		if(  m->pos.x < 3  ||  m->pos.y < 3  ) {
			// very close to border => renew background
			welt->set_background_dirty();
		}
	}
}


void player_t::age_messages(uint32 /*delta_t*/)
{
	for(slist_tpl<income_message_t *>::iterator iter = messages.begin(); iter != messages.end(); ) {
		income_message_t *m = *iter;
		m->alter -= 5;

		if(m->alter<-80) {
			iter = messages.erase(iter);
			delete m;
		}
		else {
			++iter;
		}
	}
}


void player_t::add_message(sint64 betrag, koord k)
{
	if(  !messages.empty()  &&  messages.back()->pos==k  &&  messages.back()->alter==127  ) {
		// last message exactly at same place, not aged
		messages.back()->amount += betrag;
		money_to_string(messages.back()->str, messages.back()->amount/100.0);
	}
	else {
		// otherwise new message
		income_message_t *m = new income_message_t(betrag,k);
		messages.append( m );
	}
}


void player_t::set_player_color(uint8 col1, uint8 col2)
{
	if(player_color_1 != col1 && welt->get_player(player_nr))
	{
		// Only show a change of colour scheme message if the primary colour changes.
		cbuffer_t message;
		const char* player_name = welt->get_player(player_nr)->get_name();
		message.printf(player_name);
		welt->get_message()->add_message(message, koord::invalid, message_t::ai, color_idx_to_rgb(player_color_1));
		message.clear();
		message.printf(translator::translate("has changed its colour scheme."));
		welt->get_message()->add_message(message, koord::invalid, message_t::ai, color_idx_to_rgb(col1));
	}
	set_player_color_no_message(col1, col2);
}

void player_t::set_player_color_no_message(uint8 col1, uint8 col2)
{
	player_color_1 = col1;
	player_color_2 = col2;
	display_set_player_color_scheme( player_nr, col1, col2 );
	// update player window
	if (ki_kontroll_t* frame = dynamic_cast<ki_kontroll_t*>(win_get_magic(magic_ki_kontroll_t))) {
		frame->update_data();
	}
	// update player ranking window
	if (player_ranking_frame_t *frame = dynamic_cast<player_ranking_frame_t *>( win_get_magic(magic_player_ranking) ) ) {
		frame->update_buttons();
	}
}


void player_t::step_fleet_policies()
{
	// Automatic policies run on every peer from the same saved definitions and
	// world state. A fixed phase keeps the work bounded and deterministic.
	if ((welt->get_steps() & 127) != (player_nr & 127))
	{
		return;
	}

	for (uint32 policy_index = 0; policy_index < fleet_policies.get_count(); policy_index++)
	{
		const fleet_policy_t &policy = fleet_policies[policy_index];
		if (policy.mode != fleet_policy_t::mode_automatic  ||  !policy.automatic_confirmed
			||  policy.policy_nr >= fleet_policy_count)
		{
			continue;
		}
		const uint8 policy_nr = policy.policy_nr;

		if (policy_nr == 0  &&  policy.least_busy_depot)
		{
			// Choose the suitable depot on the Consist's line with the fewest
			// waiting jobs, breaking ties by schedule order.
			vector_tpl<linehandle_t> lines;
			for (const convoihandle_t cnv : welt->convoys())
			{
				if (cnv.is_bound()  &&  cnv->get_owner() == this  &&  cnv->get_line().is_bound()
					&&  !lines.is_contained(cnv->get_line()))
				{
					lines.append(cnv->get_line());
				}
			}
			for (const linehandle_t line : lines)
			{
				if (line->count_convoys() < 2  ||  line->get_schedule() == NULL
					||  (policy.all_lines == 0  &&  !policy.line_ids.is_contained(line.get_id())))
				{
					continue;
				}
				depot_t *best = NULL;
				uint32 best_waiting = 0;
				for (uint32 i = 0; i < line->get_schedule()->get_count(); i++)
				{
					const grund_t *gr = welt->lookup(line->get_schedule()->entries[i].pos);
					depot_t *dep = gr != NULL ? gr->get_depot() : NULL;
					if (dep == NULL  ||  dep->get_owner_nr() != player_nr)
					{
						continue;
					}
					const uint32 waiting = dep->get_maintenance_queue().get_count();
					if (best == NULL  ||  waiting < best_waiting)
					{
						best = dep;
						best_waiting = waiting;
					}
				}
				if (best != NULL)
				{
					for (uint32 i = 0; i < line->count_convoys(); i++)
					{
						convoihandle_t cnv = line->get_convoy(i);
						if (!cnv.is_bound())
						{
							continue;
						}
						bool matches_type = false;
						for (uint8 v = 0; !matches_type  &&  v < cnv->get_vehicle_count(); v++)
						{
							const vehicle_desc_t *const desc = cnv->get_vehicle(v)->get_desc();
							if (policy.type_name[0] == 0)
							{
								// The global default covers only types that have
								// no per-type record for this policy.
								matches_type = find_fleet_policy(policy_nr, desc->get_name()) == NULL;
							}
							else
							{
								matches_type = strcmp(desc->get_name(), policy.type_name) == 0;
							}
						}
						if (cnv->get_vehicle_count() > 0
							&&  matches_type
							&&  !cnv->front()->has_depot_job()
					&&  (cnv->front()->is_maintenance_needed() || cnv->front()->is_overhaul_due())
							&&  best->is_suitable_for(cnv->front()))
						{
							cnv->set_home_depot(best->get_pos());
							char reason[128];
							snprintf(reason, lengthof(reason), "%s: %u waiting jobs at %s",
								translator::translate(fleet_policy_names[0]), best_waiting, best->get_name());
							append_policy_log(0, 1, reason, "Home depot updated");
							break;
						}
					}
				}
			}
		}

		if (policy_nr == 2)
		{
			const vehicle_desc_t *target = vehicle_builder_t::get_info(policy.target_type_name);
			const sint32 month = welt->get_current_month();
			for (const convoihandle_t cnv : welt->convoys())
			{
				if (!cnv.is_bound()  ||  cnv->get_owner() != this  ||  cnv->get_vehicle_count() == 0
					||  cnv->front()->has_depot_job() ||  cnv->get_state() == convoi_t::INITIAL
					||  cnv->get_depot_when_empty() ||  cnv->get_replace() != NULL)
				{
					continue;
				}
				if (policy.all_lines == 0  &&  (!cnv->get_line().is_bound()
					||  !policy.line_ids.is_contained(cnv->get_line().get_id())))
				{
					continue;
				}
				bool matches = false;
				for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
				{
					vehicle_t *const v = cnv->get_vehicle(i);
					if (policy.type_name[0] != 0)
					{
						if (strcmp(v->get_desc()->get_name(), policy.type_name) != 0)
						{
							continue;
						}
					}
					else if (find_fleet_policy(policy_nr, v->get_desc()->get_name()) != NULL)
					{
						// A per-type record replaces the global default.
						continue;
					}
					bool type_group = true;
					if (policy.retirement_type_months_enabled)
					{
						const sint32 retire = v->get_desc()->get_retire_year_month();
						type_group = retire > 0  &&  retire - month <= policy.retirement_type_months;
					}
					const bool maintenance = v->is_maintenance_needed();
					const bool overhaul = v->is_overhaul_due();
					bool service_group = true;
					if (policy.service_maintenance  ||  policy.service_overhaul)
					{
						service_group = policy.service_any
							? (policy.service_maintenance && maintenance) || (policy.service_overhaul && overhaul)
							: (!policy.service_maintenance || maintenance) && (!policy.service_overhaul || overhaul);
					}
					const bool availability = v->get_availability() < policy.availability_threshold;
					const bool mileage = v->get_km_since_new() > policy.mileage_threshold;
					bool condition_group = true;
					if (policy.condition_availability  ||  policy.condition_mileage)
					{
						condition_group = policy.condition_any
							? (policy.condition_availability && availability) || (policy.condition_mileage && mileage)
							: (!policy.condition_availability || availability) && (!policy.condition_mileage || mileage);
					}
					if (type_group  &&  service_group  &&  condition_group)
					{
						matches = true;
						break;
					}
				}
				if (!matches)
				{
					continue;
				}
				if (policy.retirement_action == fleet_policy_t::action_replace  &&  target != NULL)
				{
					replace_data_t *recipe = new replace_data_t();
					for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
					{
						recipe->add_vehicle(target);
					}
					recipe->set_replace_at(replace_data_t::on_maintenance);
					cnv->set_replace(recipe);
					append_policy_log(2, 1, translator::translate(fleet_policy_names[2]), "Replacement recipe set");
				}
				else if (policy.retirement_action == fleet_policy_t::action_retire
					||  policy.retirement_action == fleet_policy_t::action_scrap
					||  policy.retirement_action == fleet_policy_t::action_list)
				{
					cnv->set_depot_when_empty(true);
					cnv->set_no_load(true);
					append_policy_log(2, 1, translator::translate(fleet_policy_names[2]), "Consist held at depot for disposal");
				}
			}
		}

		if (policy_nr == 3)
		{
			const vehicle_desc_t *target = vehicle_builder_t::get_info(policy.target_type_name);
			for (const convoihandle_t cnv : welt->convoys())
			{
				if (!cnv.is_bound()  ||  cnv->get_owner() != this  ||  cnv->get_vehicle_count() == 0
					||  cnv->get_replace() != NULL)
				{
					continue;
				}
				if (policy.all_lines == 0  &&  (!cnv->get_line().is_bound()
					||  !policy.line_ids.is_contained(cnv->get_line().get_id())))
				{
					continue;
				}
				bool due = false;
				for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
				{
					const vehicle_t *const v = cnv->get_vehicle(i);
					if (policy.type_name[0] != 0)
					{
						if (strcmp(v->get_desc()->get_name(), policy.type_name) != 0)
						{
							continue;
						}
					}
					else if (find_fleet_policy(policy_nr, v->get_desc()->get_name()) != NULL)
					{
						// A per-type record replaces the global default.
						continue;
					}
					due = due || v->is_overhaul_due();
				}
				if (!due)
				{
					continue;
				}
				const vehicle_t *const first = cnv->front();
				const sint64 overhaul_cost = first->get_overhaul_cost();
				const sint64 replacement_cost = target != NULL ? target->get_value() - first->calc_scrap_value() : SINT64_MAX_VALUE;
				const vehicle_desc_t *upgrade = first->get_desc()->get_upgrades_count() > 0
					? first->get_desc()->get_upgrades(0) : NULL;
				const sint64 upgrade_cost = upgrade != NULL ? upgrade->get_upgrade_price() : SINT64_MAX_VALUE;
				const vehicle_desc_t *recipe_target = NULL;
				if (policy.overhaul_option == fleet_policy_t::overhaul_upgrade)
				{
					recipe_target = upgrade;
				}
				else if (policy.overhaul_option == fleet_policy_t::overhaul_replace_if_costly
					&&  overhaul_cost > first->get_desc()->get_value())
				{
					recipe_target = target;
				}
				else if (policy.overhaul_option == fleet_policy_t::overhaul_best_value)
				{
					recipe_target = overhaul_cost <= upgrade_cost  &&  overhaul_cost <= replacement_cost ? NULL
						: (upgrade_cost <= replacement_cost ? upgrade : target);
					if (recipe_target == NULL  &&  upgrade_cost == SINT64_MAX_VALUE)
					{
						continue;
					}
				}
				if (recipe_target == NULL  &&  policy.overhaul_option != fleet_policy_t::overhaul_prefer)
				{
					continue;
				}
				if (recipe_target != NULL)
				{
					replace_data_t *recipe = new replace_data_t();
					for (uint8 i = 0; i < cnv->get_vehicle_count(); i++)
					{
						recipe->add_vehicle(recipe_target);
					}
					recipe->set_replace_at(replace_data_t::on_overhaul);
					cnv->set_replace(recipe);
				}
				append_policy_log(3, 1, translator::translate(fleet_policy_names[3]),
					recipe_target != NULL ? "Upgrade or replacement recipe set" : "Overhaul preferred");
			}
		}
	}
}

void player_t::step()
{
	step_fleet_policies();
	/*
	NOTE: This would need updating to the new FOR iterators to work now.
	// die haltestellen m?Esen die Fahrpl?ne rgelmaessig pruefen
	uint8 i = (uint8)(welt->get_steps()+player_nr);
	//slist_iterator_tpl <nearby_halt_t> iter( halt_list );
	//while(iter.next()) {
	for(sint16 j = halt_list.get_count() - 1; j >= 0; j --)
	{
		if( (i & 31) == 0 ) {
			//iter.get_current().halt->step();
			halt_list[j].halt->step();
			INT_CHECK("simplay 280");
		}
	}
	*/
}


bool player_t::new_month()
{
	// since the messages must remain on the screen longer ...
	static cbuffer_t buf;

	// This handles rolling the finance records,
	// interest charges,
	// and infrastructure maintenance
	finance->new_month();

	// new month has started => recalculate vehicle value
	calc_assets();

	// After recalculating the assets, recalculate the credit limits
	// Credit limits are NEGATIVE numbers
	finance->calc_credit_limits();

	// After recalculating the assets, reassess the credit rating, which
	// depends on the credit asset value.
	finance->update_credit_rating();

	// The market rating uses complete years and scans the company's assets,
	// so it is assessed once a year rather than at every month change.
	if (welt->get_last_month() == 0)
	{
		finance->update_market_rating(welt->get_peer_rating_input(this));
	}

	finance->calc_finance_history(); // Recalc after calc_assets

	simlinemgmt.new_month();

	player_t::solvency_status ss = check_solvency();

	// Insolvency and credit settings
	sint64 account_balance = finance->get_account_balance();
	if(account_balance < 0)
	{
		finance->increase_account_overdrawn();
		if(!welt->get_settings().is_freeplay() && player_nr != 1 /* public player*/ )
		{
			// The old, message based bankruptcy system is now abolished.

			if(welt->get_active_player_nr() == player_nr)
			{
				// Warnings about financial problems
				buf.clear();
				enum message_t::msg_typ warning_message_type = message_t::warnings;
				// Plural detection for the months.
				// Different languages pluralise in different ways, so whole string must
				// be re-translated.
				if (ss == player_t::solvent)
				{
					// Overdraft messages for a solvent player
					if (finance->get_account_overdrawn() > 1)
					{
						buf.printf(translator::translate("You have been overdrawn\nfor %i months"), finance->get_account_overdrawn());
					}
					else
					{
						buf.printf("%s", translator::translate("You have been overdrawn\nfor one month"));
					}
					const sint16 overdraft_interest_rate_percent = finance->get_overdraft_rate_percent();
					if (overdraft_interest_rate_percent > 0)
					{
						buf.printf(translator::translate("\n\nInterest on your debt is\naccumulating at %i %%"), overdraft_interest_rate_percent);
					}
				}
				else if(ss == player_t::in_administration)
				{
					buf.printf("%s", translator::translate("in_administration_warning"));
					buf.printf("\n\n");
					buf.printf("%s", translator::translate("administration_duration"));
					buf.printf(" %i ", finance->get_number_of_months_insolvent());
					buf.printf(translator::translate("months"));
					warning_message_type = message_t::problems;
				}
				else if (ss == player_t::in_liquidation)
				{
					buf.printf("%s", translator::translate("in_liquidation_warning"));
					buf.printf("\n\n");
					buf.printf("%s", translator::translate("liquidation_duration_remaining"));
					buf.printf(" %i ", 24 - finance->get_number_of_months_insolvent());
					buf.printf("%s", translator::translate("months"));
					warning_message_type = message_t::problems;
				}
				else if(  account_balance < finance->get_soft_credit_limit()  )
				{
					buf.printf("%s", translator::translate("\n\nYou have exceeded your credit limit!") );
					// This is a more serious problem than the interest
					warning_message_type = message_t::problems;
				}
				welt->get_message()->add_message( buf, koord::invalid, warning_message_type, player_nr, IMG_EMPTY );
			}
		}
	}
	else {
		finance->set_account_overdrawn( 0 );
	}

	if (ss == player_t::in_administration)
	{
		buf.clear();
		enum message_t::msg_typ warning_message_type = message_t::ai;
		buf.printf(get_name());
		buf.printf(" ");
		buf.printf("%s", translator::translate("other_player_in_administration"));
		buf.printf(" \n\n");
		buf.printf("%s", translator::translate("other_player_administration_duration"));
		buf.printf(" %i ", finance->get_number_of_months_insolvent());
		buf.printf("%s", translator::translate("months"));
		welt->get_message()->add_message(buf, koord::invalid, warning_message_type, player_nr, IMG_EMPTY);
	}
	else if (ss == player_t::in_liquidation)
	{
		buf.clear();
		enum message_t::msg_typ warning_message_type = message_t::ai;
		buf.printf(get_name());
		buf.printf(" ");
		buf.printf("%s", translator::translate("other_player_in_liquidation"));
		buf.printf(" \n\n");
		buf.printf("%s", translator::translate("other_player_liquidation_duration"));
		buf.printf(" %i ", finance->get_number_of_months_insolvent() - 12);
		buf.printf("%s", translator::translate("months"));
		welt->get_message()->add_message(buf, koord::invalid, warning_message_type, player_nr, IMG_EMPTY);

		// If the company has been in liquidation for too long, fully liquidate it.
		if (finance->get_number_of_months_insolvent() >= 24)
		{
			// Ready to liquidate fully.
			complete_liquidation();
			return false;
		}
		else
		{
			begin_liquidation();
		}
	}

	if(  env_t::networkmode  &&  player_nr>1  &&  !active  ) {
		// find out dummy companies (i.e. no vehicle running within x months)
		if(  welt->get_settings().get_remove_dummy_player_months()  &&  player_age >= welt->get_settings().get_remove_dummy_player_months()  )  {
			bool no_cnv = true;
			const uint16 months = min( MAX_PLAYER_HISTORY_MONTHS,  welt->get_settings().get_remove_dummy_player_months() );
			for(  uint16 m=0;  m<months  &&  no_cnv;  m++  ) {
				no_cnv &= finance->get_history_veh_month(TT_ALL, m, ATV_CONVOIS)==0;
			}
			const uint16 years = max( MAX_PLAYER_HISTORY_YEARS,  (welt->get_settings().get_remove_dummy_player_months() - 1) / 12 );
			for(  uint16 y=0;  y<years  &&  no_cnv;  y++  ) {
				no_cnv &= finance->get_history_veh_year(TT_ALL, y, ATV_CONVOIS)==0;
			}
			// never run a convoi => dummy
			if(  no_cnv  ) {
				return false; // remove immediately
			}
		}

		// find out abandoned companies (no activity within x months)
		if(  welt->get_settings().get_unprotect_abandoned_player_months()  &&  player_age >= welt->get_settings().get_unprotect_abandoned_player_months()  )  {
			bool abandoned = true;
			const uint16 months = min( MAX_PLAYER_HISTORY_MONTHS,  welt->get_settings().get_unprotect_abandoned_player_months() );
			for(  uint16 m = 0;  m < months  &&  abandoned;  m++  ) {
				abandoned &= finance->get_history_veh_month(TT_ALL, m, ATV_NEW_VEHICLE)==0  &&  finance->get_history_veh_month(TT_ALL, m, ATV_CONSTRUCTION_COST)==0;
			}
			const uint16 years = min( MAX_PLAYER_HISTORY_YEARS, (welt->get_settings().get_unprotect_abandoned_player_months() - 1) / 12);
			for(  uint16 y = 0;  y < years  &&  abandoned;  y++  ) {
				abandoned &= finance->get_history_veh_year(TT_ALL, y, ATV_NEW_VEHICLE)==0  &&  finance->get_history_veh_year(TT_ALL, y, ATV_CONSTRUCTION_COST)==0;
			}
			// never changed convoi, never built => abandoned
			if(  abandoned  ) {
				if (env_t::server) {
					// server: unlock this player for all clients
					socket_list_t::unlock_player_all(player_nr, true);
				}
				// clients: local unlock
				pwd_hash.clear();
				if (ss != player_t::in_liquidation)
				{
					locked = false;
				}
				unlock_pending = false;
			}
		}
	}

	// subtract maintenance and building staff costs after the insolvency check
	finance->book_account( -(finance->get_maintenance_with_bits(TT_ALL)
		+ finance->get_staff_costs_with_bits(TT_ALL)) );

	// company gets older ...
	player_age ++;

	has_been_warned_about_no_money_for_renewals = false;

	return true; // still active
}


void player_t::calc_assets()
{
	sint64 assets[TT_MAX];
	for(int i=0; i < TT_MAX; ++i){
		assets[i] = 0;
	}
	// all convois
	for(convoihandle_t const cnv : welt->convoys()) {
		if(  cnv->get_owner() == this  ) {
			sint64 restwert = cnv->calc_sale_value();
			assets[TT_ALL] += restwert;
			assets[finance->translate_waytype_to_tt(cnv->front()->get_desc()->get_waytype())] += restwert;
		}
	}

	// all vehicles stored in depot not part of a convoi
	for(depot_t* const depot : depot_t::get_depot_list()) {
		if(  depot->get_owner_nr() == player_nr  ) {
			for(vehicle_t* const veh : depot->get_vehicle_list()) {
				sint64 restwert = veh->calc_sale_value();
				assets[TT_ALL] += restwert;
				assets[finance->translate_waytype_to_tt(veh->get_desc()->get_waytype())] += restwert;
			}
		}
	}

	// vehicles offered for sale remain the seller's assets until sold
	if (welt->get_second_hand_market() != NULL) {
		for (second_hand_listing_t *const listing : welt->get_second_hand_market()->get_listings()) {
			if (listing->seller_nr == player_nr && listing->vehicle != NULL && listing->vehicle->get_desc() != NULL) {
				const sint64 restwert = listing->vehicle->calc_sale_value();
				assets[TT_ALL] += restwert;
				assets[finance->translate_waytype_to_tt(listing->vehicle->get_desc()->get_waytype())] += restwert;
			}
		}
	}

	finance->set_assets(assets);
}


void player_t::update_assets(sint64 const delta, const waytype_t wt)
{
	finance->update_assets(delta, wt);
}


sint32 player_t::get_scenario_completion() const
{
	return finance->get_scenario_completed();
}


void player_t::set_scenario_completion(sint32 percent)
{
	finance->set_scenario_completed(percent);
}


bool player_t::check_owner( const player_t *owner, const player_t *test )
{
	return owner == test || owner == NULL || (test != NULL  &&  test->is_public_service());
}

uint32 player_t::count_depots() const
{
	uint32 count = 0;
	for (depot_t *const depot : depot_t::get_depot_list())
	{
		if (depot->get_owner_nr() == player_nr)
		{
			count++;
		}
	}
	return count;
}

void player_t::begin_liquidation()
{
	// Lock the player
	locked = true;

	// Send all convoys to the depot
	for (size_t i = welt->convoys().get_count(); i-- != 0;)
	{
		convoihandle_t const cnv = welt->convoys()[i];
		if (cnv->get_owner() != this)
		{
			continue;
		}

		if (!cnv->in_depot())
		{
			const bool go_to_depot_succeeded = cnv->go_to_depot(false);
			if (!go_to_depot_succeeded)
			{
				cnv->emergency_go_to_depot(false);
			}
		}

		// TODO: Mark all vehicles for sale here, including those not part of convoys.
		// Do this when the secondhand vehicle market is implemented.
	}

	// Allow all players to access ways/ports/etc. to allow earning access revenue
	// for the creditors.
	for (int i = 0; i < MAX_PLAYER_COUNT; i++)
	{
		access[i] = true;
	}

	// Put every vehicle that is already in a depot on the second-hand market.
	// Convoys still on the map are listed when they reach a depot.
	if (welt->get_second_hand_market() != NULL)
	{
		welt->get_second_hand_market()->list_player_vehicles(this);
	}
}

void player_t::complete_liquidation()
{
	DBG_MESSAGE("player_t::complete_liquidation()","Removing convois");

	// Unsold vehicles are presumed scrapped at the end of the liquidation.
	if (welt->get_second_hand_market() != NULL)
	{
		welt->get_second_hand_market()->remove_player_listings(this, true);
	}

	for (size_t i = welt->convoys().get_count(); i-- != 0;) {
		convoihandle_t const cnv = welt->convoys()[i];
		if(cnv->get_owner()!=this) {
			continue;
		}

		linehandle_t line = cnv->get_line();

		if(  cnv->get_state() != convoi_t::INITIAL  ) {
			cnv->self_destruct();
			cnv->step();	// to really get rid of it
		}
		else {
			// convois in depots are directly destroyed
			cnv->self_destruct();
		}

		// last vehicle on that connection (no line => railroad)
		if(  !line.is_bound()  ||  line->count_convoys()==0  ) {
			simlinemgmt.delete_line( line );
		}
	}

	// remove headquarters pos
	headquarter_pos = koord::invalid;

	// remove all stops
	// first generate list of our stops
	slist_tpl<halthandle_t> halt_list;
	for(halthandle_t const halt : haltestelle_t::get_alle_haltestellen()) {
		if(  halt->get_owner()==this  ) {
			halt_list.append(halt);
		}
	}
	// ... and destroy them
	while (!halt_list.empty()) {
		halthandle_t h = halt_list.remove_first();
		haltestelle_t::destroy( h );
	}

	// transfer all ways in public stops belonging to me to no one
	for(halthandle_t const halt : haltestelle_t::get_alle_haltestellen()) {
		if(  halt->get_owner()==welt->get_public_player()  ) {
			// only concerns public stops tiles
			for(haltestelle_t::tile_t const& i : halt->get_tiles()) {
				grund_t const* const gr = i.grund;
				for(  uint8 wnr=0;  wnr<2;  wnr++  )
				{
					weg_t *w = gr->get_weg_nr(wnr);
					if(  w  &&  w->get_owner()==this  )
					{
						// make unowned; the maintenance and way-length
						// bookings move with the ownership change
						w->change_owner(NULL);
					}
				}
			}
		}
	}

	// deactivate active tool (remove dummy grounds)
	welt->set_tool(tool_t::general_tool[TOOL_QUERY], this);

	// next, mothball all ways, depot etc, that are not road or canals if a mothballed type is available, or else convert to unowned
	for( int y=0;  y<welt->get_size().y;  y++  ) {
		for( int x=0;  x<welt->get_size().x;  x++  ) {
			planquadrat_t *plan = welt->access(x,y);
			for (size_t b = plan->get_boden_count(); b-- != 0;) {
				grund_t *gr = plan->get_boden_bei(b);
				for (size_t i = gr->get_top(); i-- != 0;) {
					obj_t *obj = gr->obj_bei(i);
					if(obj->get_owner()==this) {
						switch(obj->get_typ()) {
							case obj_t::roadsign:
							case obj_t::signal:
							case obj_t::airdepot:
							case obj_t::bahndepot:
							case obj_t::monoraildepot:
							case obj_t::tramdepot:
							case obj_t::strassendepot:
							case obj_t::narrowgaugedepot:
							case obj_t::schiffdepot:
							case obj_t::senke:
							case obj_t::pumpe:
							case obj_t::wayobj:
							case obj_t::label:
							case obj_t::signalbox:
								obj->cleanup(this);
								delete obj;
								break;
							case obj_t::leitung:
								if(gr->ist_bruecke()) {
									// do not remove powerline from bridges; the
									// booking transfers with the ownership
									((leitung_t*)obj)->change_owner( welt->get_public_player() );
								}
								else {
									obj->cleanup(this);
									delete obj;
								}
								break;
							case obj_t::gebaeude:
								hausbauer_t::remove( this, (gebaeude_t *)obj, false );
								gr = plan->get_boden_bei(b); // fundament has now been replaced by normal ground
								break;
							case obj_t::way:
							{
								weg_t *w=(weg_t *)obj;
								bool mothball = false;
								if (gr->ist_bruecke() || gr->ist_tunnel())
								{
									// The way's owner changes to NULL, which removes
									// its maintenance booking where it has one. A
									// bridge or tunnel of this waytype books its own
									// maintenance separately in this loop.
									w->change_owner(NULL);
									if (!w->is_public_right_of_way())
									{
										mothball = true;
									}
								}
								else if (w->get_waytype() == road_wt || w->get_waytype() == water_wt) {
									w->change_owner(NULL);
								}
								else
								{
									mothball = true;
								}

								if (mothball)
								{
									weg_t *way = (weg_t *)obj;
									const way_desc_t* mothballed_type = way_builder_t::way_search_mothballed(way->get_waytype(), (systemtype_t)way->get_desc()->get_styp());
									if (mothballed_type && way->get_waytype())
									{
										way->set_desc(mothballed_type);
										// set_desc() changes the descriptor but not the cached image.
										way->calc_image();
									}
									else
									{
										way->degrade();
										// Run this a second time to make sure that this degrades fully - running it once with wear capacity left simply reduces the speed limit.
										way->degrade();
									}
									way->change_owner(NULL);
								}

								break;
							}
							case obj_t::bruecke:
								((bruecke_t*)obj)->change_owner(NULL);
								break;
							case obj_t::tunnel:
								((tunnel_t*)obj)->change_owner(NULL);
								break;

							default:
								obj->set_owner( welt->get_public_player() );
						}
					}
				}
				// remove empty tiles (elevated ways)
				if (!gr->ist_karten_boden()  &&  gr->get_top()==0) {
					plan->boden_entfernen(gr);
				}
			}
		}
	}

	active = false;
	// make account negative
	if (finance->get_account_balance() > 0) {
		finance->book_account( -finance->get_account_balance() -1 );
	}
	if (!available_for_takeover())
	{
		cbuffer_t buf;
		buf.printf(translator::translate("%s\nwas liquidated."), get_name());
		welt->get_message()->add_message(buf, koord::invalid, message_t::ai, PLAYER_FLAG | player_nr);
	}
}


const char* const player_t::fleet_policy_names[player_t::fleet_policy_count] =
{
	"Least-busy depot maintenance",
	"Replacement stock preference",
	"Vehicle retirement",
	"Overhaul, upgrade or replace"
};


const player_t::fleet_policy_t *player_t::find_fleet_policy(uint8 policy_nr, const char *type_name) const
{
	const char *const wanted = type_name != NULL ? type_name : "";
	for (const fleet_policy_t &policy : fleet_policies)
	{
		if (policy.policy_nr == policy_nr  &&  strcmp(policy.type_name, wanted) == 0)
		{
			return &policy;
		}
	}
	return NULL;
}


const player_t::fleet_policy_t *player_t::find_fleet_policy(uint8 policy_nr, const char *type_name, uint16 line_id) const
{
	const char *const wanted = type_name != NULL ? type_name : "";
	const fleet_policy_t *type_universal = NULL;
	const fleet_policy_t *global_line = NULL;
	const fleet_policy_t *global_universal = NULL;
	for (const fleet_policy_t &policy : fleet_policies)
	{
		if (policy.policy_nr != policy_nr)
		{
			continue;
		}
		const bool type_matches = strcmp(policy.type_name, wanted) == 0;
		const bool global = policy.type_name[0] == 0;
		if (policy.all_lines == 0  &&  line_id != 0  &&  policy.line_ids.is_contained(line_id))
		{
			if (type_matches)
			{
				return &policy;
			}
			if (global  &&  global_line == NULL)
			{
				global_line = &policy;
			}
		}
		else if (policy.all_lines != 0)
		{
			if (type_matches)
			{
				type_universal = &policy;
			}
			else if (global)
			{
				global_universal = &policy;
			}
		}
	}
	if (type_universal != NULL)
	{
		return type_universal;
	}
	return global_line != NULL ? global_line : global_universal;
}


player_t::fleet_policy_t *player_t::get_fleet_policy(uint8 policy_nr, const char *type_name, bool create)
{
	const char *const wanted = type_name != NULL ? type_name : "";
	for (fleet_policy_t &policy : fleet_policies)
	{
		if (policy.policy_nr == policy_nr  &&  strcmp(policy.type_name, wanted) == 0)
		{
			return &policy;
		}
	}
	if (!create)
	{
		return NULL;
	}
	const fleet_policy_t *const base = find_fleet_policy(policy_nr, "");
	fleet_policy_t policy = base != NULL ? *base : fleet_policy_t();
	policy.policy_nr = policy_nr;
	policy.all_lines = 1;
	policy.line_ids.clear();
	strncpy(policy.type_name, wanted, lengthof(policy.type_name) - 1);
	policy.type_name[lengthof(policy.type_name) - 1] = 0;
	fleet_policies.append(policy);
	return &fleet_policies.back();
}

void player_t::disposal_record_t::rdwr(loadsave_t *file)
{
	file->rdwr_long(month);
	file->rdwr_str(desc_name, (sint32)lengthof(desc_name));
	file->rdwr_short(count);
	file->rdwr_byte(outcome);
	file->rdwr_byte(buyer_nr);
	file->rdwr_longlong(amount);
	depot_pos.rdwr(file);
	if (file->is_loading())
	{
		desc = vehicle_builder_t::get_info(desc_name);
	}
}


void player_t::fleet_policy_t::rdwr(loadsave_t *file)
{
	file->rdwr_byte(mode);
	file->rdwr_byte(least_busy_depot);
	file->rdwr_byte(prefer_new_stock);
	file->rdwr_byte(retirement_type_months_enabled);
	file->rdwr_short(retirement_type_months);
	file->rdwr_byte(service_maintenance);
	file->rdwr_byte(service_overhaul);
	file->rdwr_byte(service_any);
	file->rdwr_byte(condition_availability);
	file->rdwr_short(availability_threshold);
	file->rdwr_byte(condition_mileage);
	file->rdwr_long(mileage_threshold);
	file->rdwr_byte(condition_any);
	file->rdwr_byte(retirement_action);
	file->rdwr_byte(overhaul_option);
	file->rdwr_byte(automatic_confirmed);
	file->rdwr_str(target_type_name, (sint32)lengthof(target_type_name));

	if (file->is_version_ex_atleast(15, 40))
	{
		file->rdwr_byte(policy_nr);
		file->rdwr_str(type_name, (sint32)lengthof(type_name));
		file->rdwr_byte(all_lines);
		uint32 count = all_lines != 0 ? 0 : line_ids.get_count();
		file->rdwr_long(count);
		if (file->is_loading())
		{
			line_ids.clear();
			for (uint32 i = 0; i < count; i++)
			{
				uint16 line_id = 0;
				file->rdwr_short(line_id);
				line_ids.append(line_id);
			}
		}
		else
		{
			for (uint32 i = 0; i < count; i++)
			{
				uint16 line_id = line_ids[i];
				file->rdwr_short(line_id);
			}
		}
	}
}


void player_t::policy_log_t::rdwr(loadsave_t *file)
{
	file->rdwr_long(month);
	file->rdwr_byte(policy_nr);
	file->rdwr_short(affected);
	file->rdwr_str(reason, (sint32)lengthof(reason));
	file->rdwr_str(result, (sint32)lengthof(result));
}


void player_t::append_disposal_record(const vehicle_desc_t *desc, uint16 count, uint8 outcome, uint8 buyer_nr, sint64 amount, const koord3d &depot_pos)
{
	disposal_record_t record;
	record.month = welt->get_current_month();
	record.desc = desc;
	if (desc != NULL)
	{
		strncpy(record.desc_name, desc->get_name(), lengthof(record.desc_name) - 1);
		record.desc_name[lengthof(record.desc_name) - 1] = 0;
	}
	record.count = count;
	record.outcome = outcome;
	record.buyer_nr = buyer_nr;
	record.amount = amount;
	record.depot_pos = depot_pos;
	if (disposal_records.get_count() == max_disposal_records)
	{
		disposal_records.remove_at(0);
	}
	disposal_records.append(record);
}


void player_t::append_policy_log(uint8 policy_nr, uint16 affected, const char *reason, const char *result)
{
	policy_log_t entry;
	entry.month = welt->get_current_month();
	entry.policy_nr = policy_nr;
	entry.affected = affected;
	if (reason != NULL)
	{
		strncpy(entry.reason, reason, lengthof(entry.reason) - 1);
	}
	if (result != NULL)
	{
		strncpy(entry.result, result, lengthof(entry.result) - 1);
	}
	if (policy_log.get_count() == max_policy_log_records)
	{
		policy_log.remove_at(0);
	}
	policy_log.append(entry);
}


void player_t::rdwr(loadsave_t *file)
{
	xml_tag_t sss( file, "spieler_t" );

	if(file->is_version_less(112, 5)) {
		sint64 konto = finance->get_account_balance();
		file->rdwr_longlong(konto);
		finance->set_account_balance(konto);

		sint32 account_overdrawn = finance->get_account_overdrawn();
		file->rdwr_long(account_overdrawn);
		finance->set_account_overdrawn( account_overdrawn );
	}

	if(file->is_version_less(101, 0)) {
		// ignore steps
		sint32 ldummy=0;
		file->rdwr_long(ldummy);
	}

	if(file->is_version_less(99, 9)) {
		sint32 farbe;
		file->rdwr_long(farbe);
		player_color_1 = (uint8)farbe*2;
		player_color_2 = player_color_1+24;
	}
	else {
		file->rdwr_byte(player_color_1);
		file->rdwr_byte(player_color_2);
	}

	sint32 halt_count=0;
	if(file->is_version_less(99, 8)) {
		file->rdwr_long(halt_count);
	}
	if(file->is_version_less(112, 3)) {
		sint32 haltcount = 0;
		file->rdwr_long(haltcount);
	}

	// save all the financial statistics
	finance->rdwr( file );

	file->rdwr_bool(active);

	// state is not saved anymore
	if(file->is_version_less(99, 14)) {
		sint32 ldummy=0;
		file->rdwr_long(ldummy);
		file->rdwr_long(ldummy);
	}

	// the AI stuff is now saved directly by the different AI
	if(  file->is_version_less(101, 0)) {
		sint32 ldummy = -1;
		file->rdwr_long(ldummy);
		file->rdwr_long(ldummy);
		file->rdwr_long(ldummy);
		file->rdwr_long(ldummy);
		koord k(-1,-1);
		k.rdwr( file );
		k.rdwr( file );
	}

	if(file->is_loading()) {
		if (file->is_version_ex_less(14, 64)) {
			for (convoihandle_t const cnv : world()->convoys()) {
				if (cnv->get_owner() == this) {
					book_convoi_number(1, cnv->front()->get_desc()->get_waytype());
					book_vehicle_number(cnv->get_vehicle_count(), cnv->front()->get_desc()->get_waytype());
				}
			}

			for (depot_t* const depot : depot_t::get_depot_list()) {
				if (depot->get_owner_nr() == player_nr) {
					book_vehicle_number(depot->get_vehicle_list().get_count(), depot->get_waytype());
				}
			}

			sint64 count=0;
			for (halthandle_t const halt : haltestelle_t::get_alle_haltestellen()) {
				if (halt->get_owner() == this) {
					count++;
				}
			}
			book_stop_number(count);
		}

		// halt_count will be zero for newer savegames
DBG_DEBUG("player_t::rdwr()","player %i: loading %i halts.",welt->sp2num( this ),halt_count);
		for(int i=0; i<halt_count; i++) {
			haltestelle_t::create( file );
		}
		// empty undo buffer
		init_undo(road_wt,0);
	}

	// headquarters stuff
	if (file->is_version_less(86, 4))
	{
		headquarter_level = 0;
		headquarter_pos = koord::invalid;
	}
	else {
		file->rdwr_long(headquarter_level);
		headquarter_pos.rdwr( file );
		if(file->is_loading()) {
			if(headquarter_level<0) {
				headquarter_pos = koord::invalid;
				headquarter_level = 0;
			}
		}
	}

	// line management
	if(file->is_version_atleast(88, 3)) {
		simlinemgmt.rdwr(file,this);
	}

	if(file->is_version_atleast(102, 3) && file->get_extended_version() != 7) {
		// password hash
		for(  int i=0;  i<20;  i++  ) {
			file->rdwr_byte(pwd_hash[i]);
		}
		if(  file->is_loading()  ) {
			// disallow all actions, if password set (might be unlocked by password gui )
			if (env_t::networkmode)
			{
				locked = !pwd_hash.empty();
			}
			else
			{
				locked = false;
			}
		}
	}

	// save the name too
	if(  file->is_version_atleast(102, 4) && (file->get_extended_version() >= 9 || file->get_extended_version() == 0)  ) {
		file->rdwr_str( player_name_buf, lengthof(player_name_buf) );
	}

	if(  file->is_version_atleast(110, 7) && file->get_extended_version() >= 10  ) {
		// Save the colour
		file->rdwr_byte(player_color_1);
		file->rdwr_byte(player_color_2);

		// Save access parameters
		uint8 max_players = MAX_PLAYER_COUNT;
		file->rdwr_byte(max_players);
		for(int i = 0; i < max_players; i ++)
		{
			file->rdwr_bool(access[i]);
		}
	}

	// save age
	if(  file->is_version_atleast(112, 2) && (file->get_extended_version() >= 11 || file->get_extended_version() == 0)  ) {
		file->rdwr_short( player_age );
	}

	if (file->get_extended_version() >= 15 || (file->get_extended_revision() >= 26 && file->get_extended_version() == 14))
	{
		file->rdwr_bool(allow_voluntary_takeover);
	}
	else
	{
		allow_voluntary_takeover = false;
	}

	if( file->is_version_ex_atleast(14,58) ) {
		for( uint8 i=0; i < simline_t::MAX_LINE_TYPE; ++i ) {
			file->rdwr_short(favorite_livery_scheme[i]);
		}
	}

	if (file->is_version_ex_atleast(15, 0))
	{
		// Load/save staff costs by time
		if (file->is_saving())
		{
			uint32 staff_cost_count = staff_costs_this_month.get_count();
			file->rdwr_long(staff_cost_count);

			for (auto staff : staff_costs_this_month)
			{
				staff.key;
				file->rdwr_byte(staff.key);
				file->rdwr_longlong(staff.value);
			}
		}

		if (file->is_loading())
		{
			staff_costs_this_month.clear();

			uint32 staff_cost_count = 0;
			file->rdwr_long(staff_cost_count);

			for (uint32 i = 0; i < staff_cost_count; i++)
			{
				uint8 key;
				sint64 value;

				file->rdwr_byte(key);
				file->rdwr_longlong(value);

				staff_costs_this_month.put(key, value);
			}
		}
	}

	// Disposal records, fleet policies and the policy log were added at
	// Extended save revision 34. A revision-30 to 33 save does not contain
	// them; reading them shifts every following player and world field.
	if (file->is_version_ex_atleast(15, 34))
	{
		uint32 count = disposal_records.get_count();
		file->rdwr_long(count);
		if (file->is_loading())
		{
			disposal_records.clear();
			for (uint32 i = 0; i < count; i++)
			{
				disposal_record_t record;
				record.rdwr(file);
				disposal_records.append(record);
			}
		}
		else
		{
			for (uint32 i = 0; i < count; i++)
			{
				disposal_records[i].rdwr(file);
			}
		}

		count = fleet_policies.get_count();
		if (file->is_saving()  &&  !file->is_version_ex_atleast(15, 40))
		{
			// The older format has only the four global definitions and no
			// type or line scope. Per-type records cannot be represented.
			count = min(count, (uint32)fleet_policy_count);
		}
		file->rdwr_long(count);
		if (file->is_loading())
		{
			fleet_policies.clear();
			for (uint32 i = 0; i < count; i++)
			{
				fleet_policy_t policy;
				policy.rdwr(file);
				fleet_policies.append(policy);
			}
			while (fleet_policies.get_count() < fleet_policy_count)
			{
				fleet_policy_t default_policy;
				default_policy.policy_nr = (uint8)fleet_policies.get_count();
				fleet_policies.append(default_policy);
			}
			// A save made before revision 40 stores only the four global
			// definitions, with no policy number or type scope in the record.
			if (!file->is_version_ex_atleast(15, 40))
			{
				for (uint8 i = 0; i < fleet_policy_count  &&  i < fleet_policies.get_count(); i++)
				{
					fleet_policies[i].policy_nr = i;
					fleet_policies[i].type_name[0] = 0;
					fleet_policies[i].all_lines = 1;
					fleet_policies[i].line_ids.clear();
				}
			}
		}
		else
		{
			for (uint32 i = 0; i < count; i++)
			{
				fleet_policies[i].rdwr(file);
			}
		}

		count = policy_log.get_count();
		file->rdwr_long(count);
		if (file->is_loading())
		{
			policy_log.clear();
			for (uint32 i = 0; i < count; i++)
			{
				policy_log_t entry;
				entry.rdwr(file);
				policy_log.append(entry);
			}
		}
		else
		{
			for (uint32 i = 0; i < count; i++)
			{
				policy_log[i].rdwr(file);
			}
		}
	}
}


void player_t::finish_rd()
{
	simlinemgmt.finish_rd();
	display_set_player_color_scheme( player_nr, player_color_1, player_color_2 );

	if (finance->get_asset_ledger_needs_initialisation())
	{
		// A savegame written before the asset ledger existed: approximate the
		// ledger from the way length, which the ways have just rebuilt.
		finance->initialise_legacy_asset_ledger();
	}

	// recalculate vehicle value
	calc_assets();

	if (finance->get_credit_assessment_month() < 0)
	{
		// A savegame written before the credit rating was stored.
		finance->update_credit_rating();
	}

	finance->calc_finance_history();

	locked |= check_solvency() == in_liquidation;
}


void player_t::rotate90( const sint16 y_size )
{
	simlinemgmt.rotate90( y_size );
	headquarter_pos.rotate90( y_size );
}


void player_t::report_vehicle_problem(convoihandle_t cnv,const koord3d position)
{
	switch(cnv->get_state()) {

		case convoi_t::NO_ROUTE_TOO_COMPLEX:
		DBG_MESSAGE("player_t::report_vehicle_problem", "Vehicle %s can't find a route to (%i,%i) because the route is too long/complex", cnv->get_name(), position.x, position.y);
			if (this == welt->get_active_player()) {
				cbuffer_t buf;
				buf.printf("%s ", cnv->get_name());
				buf.printf(translator::translate("no_route_too_complex_message"));
				welt->get_message()->add_message((const char *)buf, cnv->get_pos().get_2d(), message_t::problems, PLAYER_FLAG | player_nr, cnv->front()->get_base_image());
			}
			break;

		case convoi_t::NO_ROUTE:
		DBG_MESSAGE("player_t::report_vehicle_problem","Vehicle %s can't find a route to (%i,%i)!", cnv->get_name(),position.x,position.y);
			if(this==welt->get_active_player()) {
				cbuffer_t buf;
				buf.printf( translator::translate("Vehicle %s can't find a route!"), cnv->get_name());
				const uint32 max_axle_load = cnv->get_route()->get_max_axle_load();
				const uint32 cnv_weight = cnv->get_highest_axle_load();
				if (cnv_weight > max_axle_load) {
					buf.printf(" ");
					buf.printf(translator::translate("Vehicle weighs %it, but max weight is %it"), cnv_weight, max_axle_load);
				}
				welt->get_message()->add_message( (const char *)buf, cnv->get_pos().get_2d(), message_t::problems, PLAYER_FLAG | player_nr, cnv->front()->get_base_image());
			}
			break;

		case convoi_t::WAITING_FOR_LOADING_THREE_MONTHS:
		case convoi_t::WAITING_FOR_LOADING_FOUR_MONTHS:
		DBG_MESSAGE("player_t::report_vehicle_problem", "Vehicle %s wait loading too much!", cnv->get_name(), position.x, position.y);
			{
				cbuffer_t buf;
				buf.printf(translator::translate("Vehicle %s wait loading too much!"), cnv->get_name());
				welt->get_message()->add_message((const char *)buf, cnv->get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | player_nr, cnv->front()->get_base_image());
			}
			break;


		case convoi_t::WAITING_FOR_CLEARANCE_ONE_MONTH:
		case convoi_t::CAN_START_ONE_MONTH:
		case convoi_t::CAN_START_TWO_MONTHS:
		DBG_MESSAGE("player_t::report_vehicle_problem","Vehicle %s stuck!", cnv->get_name(),position.x,position.y);
			{
				cbuffer_t buf;
				buf.printf( translator::translate("Vehicle %s is stucked!"), cnv->get_name());
				welt->get_message()->add_message( (const char *)buf, cnv->get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | player_nr, cnv->front()->get_base_image());
			}
			break;

		case convoi_t::OUT_OF_RANGE:
			{
				schedule_t* const sch = cnv->get_schedule();
				if (sch == NULL || sch->empty())
				{
					// A convoy under construction in a depot has no schedule yet.
					// It can still fail the traction-mode check before one is set.
					DBG_MESSAGE("player_t::report_vehicle_problem", "Vehicle %s is out of range before a schedule was set", cnv->get_name());
					if (this == welt->get_active_player())
					{
						cbuffer_t buf;
						buf.printf("%s %s", cnv->get_name(), translator::translate("out of range"));
						welt->get_message()->add_message((const char *)buf, cnv->get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | player_nr, cnv->front()->get_base_image());
					}
					break;
				}
				// The destination is the next halt or depot from the schedule's
				// current visit. The position supplied by the caller is not used:
				// update_traction_mode() passes the Consist's own tile, and
				// prepare_for_routing() passes the current entry, which may be a
				// waypoint. Advancing the index cumulatively is required; resetting
				// it to the current stop in each iteration would inspect the same
				// waypoint repeatedly.
				uint8 index = sch->get_current_stop();
				bool rev = cnv->get_reverse_schedule();
				koord3d destination = sch->entries[index].pos;
				for (uint8 count = 0; count < sch->get_count(); count++)
				{
					const halthandle_t candidate_halt = haltestelle_t::get_halt(destination, this);
					const grund_t* candidate_ground = welt->lookup(destination);
					if (candidate_halt.is_bound() || (candidate_ground != NULL && candidate_ground->get_depot() != NULL))
					{
						break;
					}
					sch->increment_index(&index, &rev);
					destination = sch->entries[index].pos;
				}
				// Match convoi_t::prepare_for_routing(): the distance it checks
				// is the leg from the last stop to the destination, so the message
				// reports the same distance as the failed check.
				const grund_t* const current_ground = welt->lookup(cnv->get_pos());
				const uint32 distance_from_last_stop_to_here_tiles = (cnv->front()->get_last_stop_pos() != koord3d::invalid
					&& (current_ground == NULL || current_ground->get_depot() == NULL))
					? shortest_distance(cnv->get_pos().get_2d(), cnv->front()->get_last_stop_pos().get_2d())
					: 0;
				const uint32 distance_tiles = distance_from_last_stop_to_here_tiles + shortest_distance(cnv->get_pos().get_2d(), destination.get_2d());
				const double distance = (double)(distance_tiles * (double)welt->get_settings().get_meters_per_tile()) / 1000.0;
				// A convoy can also enter OUT_OF_RANGE when its stored range is
				// exhausted on the active traction mode between stops. In that case
				// the leg distance is not the cause; report the exhausted range.
				const uint16 remaining_range = cnv->get_min_remaining_range();
				if (cnv->has_limited_range() && remaining_range == 0)
				{
					DBG_MESSAGE("player_t::report_vehicle_problem","Vehicle %s has exhausted its range before reaching (%i,%i)", cnv->get_name(), destination.x, destination.y);
					if(this == welt->get_active_player())
					{
						const halthandle_t destination_halt = haltestelle_t::get_halt(destination, welt->get_active_player());
						const grund_t* destination_ground = welt->lookup(destination);
						const bool destination_is_depot = destination_ground != NULL && destination_ground->get_depot() != NULL;
						const char* name = destination_is_depot ? translator::translate(destination_ground->get_depot()->get_name()) : destination_halt.is_bound() ? destination_halt->get_name() : translator::translate("unknown");
						cbuffer_t buf;
						buf.printf( translator::translate("Vehicle %s has exhausted its range before reaching %s."), cnv->get_name(), name);
						welt->get_message()->add_message( (const char *)buf, cnv->get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | player_nr, cnv->front()->get_base_image());
					}
					break;
				}
				// The check that failed is the remaining-range check. The full
				// descriptor range would make the excess negative whenever some
				// range had already been used.
				const double excess = distance - (double)remaining_range;
				DBG_MESSAGE("player_t::report_vehicle_problem","Vehicle %s cannot travel %.2fkm to (%i,%i) because it would exceed its remaining range of %i by %.2fkm", cnv->get_name(), distance, destination.x, destination.y, remaining_range, excess);
				if(this == welt->get_active_player())
				{
					const halthandle_t destination_halt = haltestelle_t::get_halt(destination, welt->get_active_player());
					const grund_t* destination_ground = welt->lookup(destination);
					const bool destination_is_depot = destination_ground != NULL && destination_ground->get_depot() != NULL;
					const char* name = destination_is_depot ? translator::translate(destination_ground->get_depot()->get_name()) : destination_halt.is_bound() ? destination_halt->get_name() : translator::translate("unknown");
					cbuffer_t buf;
					buf.printf( translator::translate("Vehicle %s cannot travel %.2fkm to %s because that would exceed its range of %ikm by %.2fkm"), cnv->get_name(), distance, name, remaining_range, excess);
					welt->get_message()->add_message( (const char *)buf, cnv->get_pos().get_2d(), message_t::warnings, PLAYER_FLAG | player_nr, cnv->front()->get_base_image());
				}
			}
			break;
		default:
		DBG_MESSAGE("player_t::report_vehicle_problem","Vehicle %s, state %i!", cnv->get_name(), cnv->get_state());
	}
	(void)position;
}


void player_t::init_undo( waytype_t wtype, unsigned short max )
{
	// only human player
	// allow for UNDO for real player
DBG_MESSAGE("player_t::int_undo()","undo tiles %i",max);
	last_built.clear();
	last_built.resize(max+1);
	if(max>0) {
		undo_type = wtype;
	}

}


void player_t::add_undo(koord3d k)
{
	if(last_built.get_size()>0) {
//DBG_DEBUG("player_t::add_undo()","tile at (%i,%i)",k.x,k.y);
		last_built.append(k);
	}
}


sint64 player_t::undo()
{
	if (last_built.empty()) {
		// nothing to UNDO
		return false;
	}
	// check, if we can still do undo
	for(koord3d const& i : last_built) {
		grund_t* const gr = welt->lookup(i);
		if(gr==NULL  ||  gr->get_typ()!=grund_t::boden) {
			// well, something was built here ... so no undo
			last_built.clear();
			return false;
		}
		// we allow ways, unimportant stuff but no vehicles, signals, wayobjs etc
		if(gr->obj_count()>0) {
			for( unsigned i=0;  i<gr->get_top();  i++  ) {
				switch(gr->obj_bei(i)->get_typ()) {
					// these are allowed
					case obj_t::zeiger:
					case obj_t::wolke:
					case obj_t::leitung:
					case obj_t::pillar:
					case obj_t::way:
					case obj_t::label:
					case obj_t::crossing:
					case obj_t::pedestrian:
					case obj_t::road_user:
					case obj_t::movingobj:
						break;
					// special case airplane
					// they can be everywhere, so we allow for everything but runway undo
					case obj_t::air_vehicle: {
						if(undo_type!=air_wt) {
							break;
						}
						const air_vehicle_t* aircraft = obj_cast<air_vehicle_t>(gr->obj_bei(i));
						// flying aircrafts are ok
						if(!aircraft->is_on_ground()) {
							break;
						}
					}
					/* FALLTHROUGH */
					// all other are forbidden => no undo any more
					default:
						last_built.clear();
						return false;
				}
			}
		}
	}

	// ok, now remove everything last built
	sint64 cost=0;
	for(koord3d const& i : last_built) {
		grund_t* const gr = welt->lookup(i);
		if(  undo_type != powerline_wt  ) {
			cost += gr->weg_entfernen(undo_type,true);
			cost -= welt->get_land_value(gr->get_pos());
		}
		else {
			if (leitung_t* lt = gr->get_leitung()) {
				cost += lt->get_desc()->get_value();
				lt->cleanup(NULL);
				delete lt;
			}
		}
	}
	last_built.clear();
	return cost;
}


void player_t::tell_tool_result(tool_t *tool, koord3d, const char *err)
{
	/* tools can return three kinds of messages
	 * NULL = success
	 * "" = failure, but just do not try again
	 * "bla" error message, which should be shown
	 */
	if (welt->get_active_player()==this) {
		if(err==NULL) {
			if(tool->ok_sound!=NO_SOUND) {
				sound_play(tool->ok_sound,255,TOOL_SOUND);
			}
		}
		else if(*err!=0) {
			// something went really wrong
			sound_play( SFX_FAILURE, 255, TOOL_SOUND );
			// look for coordinate in error message
			// syntax: either @x,y or (x,y)
			open_error_msg_win(err);
		}
	}
}


void player_t::book_convoi_number(int count, const waytype_t wt)
{
	finance->book_convoi_number(count, wt);
}

void player_t::book_stop_number(int count)
{
	finance->book_stop_number(count);
}


sint64 player_t::get_account_balance() const
{
	return finance->get_account_balance();
}

double player_t::get_account_balance_as_double() const
{
	return finance->get_account_balance() / 100.0;
}


int player_t::get_account_overdrawn() const
{
	return finance->get_account_overdrawn();
}

uint16 player_t::get_age() const
{
	return ((12 + welt->get_last_month() - player_age % 12) % 12 + player_age) / 12;
}

bool player_t::has_money_or_assets() const
{
	return finance->has_money_or_assets();
}

void player_t::set_selected_signalbox(signalbox_t* sb)
{
	signalbox_t* old_selected = get_selected_signalbox();
	gebaeude_t* gb_old = old_selected;
	if (gb_old)
	{
		gb_old->display_coverage_radius(false);
	}

	selected_signalbox = sb ? (signalbox_t*)sb->access_first_tile() : NULL;
	if(!welt->is_destroying())
	{
		if (selected_signalbox)
		{
			selected_signalbox->display_coverage_radius(env_t::signalbox_coverage_show);
		}

		tool_t::update_toolbars();
		welt->set_dirty();
	}
}

sint64 player_t::calc_takeover_cost() const
{
	sint64 cost = 0;

	const bool adopt_liabilities = check_solvency() != player_t::in_liquidation;
	if(adopt_liabilities){
		// Refund the free starting capital on company takeover.
		// This represents a situation in which the starting capital is a non-interest-bearing available to each company only exactly once.
		// The refund is the starting money for the year in which the target company was founded
		// (derived from its age), which is what settings_t::get_starting_money gave it when it
		// was created; that figure already rises with the year through the starting_money[] table.
		// Do not add this cost when the company is in liquidation as discussed in the forums, although this re-enables a free-money-generator exploit.
		// TODO: Reconsider this whenever a more sophisticated loan system is implemented.
		const uint32 founding_month = welt->get_current_month() - player_age;
		cost += welt->get_settings().get_starting_money((sint16)(founding_month / 12));
	}

	if (adopt_liabilities || finance->get_account_balance() > 0) {
		cost -= finance->get_account_balance();
	}

	// The acquirer assumes the target's term instruments, so the price is
	// reduced by their outstanding principal. Instruments of a company in
	// liquidation are written off and not transferred.
	if (adopt_liabilities) {
		cost -= finance->get_total_secured_debt();
	}


	// The price includes both the infrastructure at book value and the
	// vehicles at sale value. Outside ordinary capital is settled from the
	// seller's proceeds and is not assumed by the acquirer.
	cost += finance->get_asset_value(TT_ALL) + finance->get_financial_assets();
	return cost;
}

const char* player_t::can_take_over(player_t* target_player)
{
	if (!target_player->available_for_takeover())
	{
		return "Takeover not permitted."; // TODO: Set this up for translation
	}

	if (!can_afford(target_player->calc_takeover_cost()))
	{
		return NOTICE_INSUFFICIENT_FUNDS;
	}

	return NULL;
}

void player_t::take_over(player_t* target_player)
{
	// Pay for the takeover
	finance->book_account(-target_player->calc_takeover_cost());

	// The taking-over company acquires the target's second-hand listings.
	if (welt->get_second_hand_market() != NULL)
	{
		welt->get_second_hand_market()->transfer_player_listings(target_player, this);
	}
/*
	if (check_solvency() != player_t::in_liquidation)
	{
		// Take the player's account balance, whether negative or not.
		finance->book_account(target_player->get_account_balance());

		// TODO: Add any liability for longer term loans here whenever longer term loans come to be implemented.
	}
*/
	// Transfer finance history of this month. Skip TT_ALL: book_maintenance()
	// and the count methods add to TT_ALL themselves, and
	// translate_tt_to_waytype(TT_ALL) would otherwise map the total to
	// TT_OTHER and count it twice.
	for (uint32 i = TT_ROAD; i < transport_type::TT_MAX; i++)
	{
		transport_type tt = (transport_type)i;
		for (uint8 series = 0; series < MS_COUNT; series++)
		{
			finance->book_maintenance(
				target_player->get_finance()->get_maintenance(tt, (maintenance_series)series),
				(maintenance_series)series,
				finance_t::translate_tt_to_waytype(tt));
		}
		for (uint16 staff_type = 0; staff_type < MAX_STAFF_TYPES; ++staff_type)
		{
			const sint64 staff_hundredths = target_player->get_finance()->get_staff_hundredths(tt, (uint8)staff_type);
			if (staff_hundredths != 0)
			{
				finance->book_staff(staff_hundredths, (uint8)staff_type, finance_t::translate_tt_to_waytype(tt));
			}
		}
		if (i >= TT_MAX_VEH) continue;
		finance->book_convoi_number(
			target_player->get_finance()->get_history_veh_month(tt, 0, ATV_CONVOIS),
			finance_t::translate_tt_to_waytype(tt));
		finance->book_vehicle_number(
			target_player->get_finance()->get_history_veh_month(tt, 0, ATV_VEHICLES),
			finance_t::translate_tt_to_waytype(tt));
	}
	finance->book_stop_number(target_player->get_finance()->get_history_com_month(0, ATC_HALTS));

	// Transfer fixed assets (adopted from the liquidation algorithm)
	for (int y = 0; y < welt->get_size().y; y++)
	{
		for (int x = 0; x < welt->get_size().x; x++)
		{
			planquadrat_t* plan = welt->access(x, y);
			for (size_t b = plan->get_boden_count(); b-- != 0;)
			{
				grund_t* gr = plan->get_boden_bei(b);
				for (size_t i = gr->get_top(); i-- != 0;)
				{
					obj_t* obj = gr->obj_bei(i);
					if (obj->get_typ() == obj_t::roadsign)
					{
						// We must set private way signs of all players to
						// permit the taking over player where the previous
						// player was permitted.
						roadsign_t* sign = (roadsign_t*)obj;
						if (sign->get_desc()->is_private_way())
						{
							uint16 mask = sign->get_player_mask();
							const uint8 player_number_target = target_player->get_player_nr();
							if ((1 << player_number_target & mask) || obj->get_owner() == target_player)
							{
								const uint8 player_number_this = get_player_nr();
								mask ^= 1 << player_number_this;
								sint16 ns = player_number_target < 8 ? 1 : 0;

								if (ns == 1)
								{
									sign->set_ticks_ns((uint8)mask);
								}
								else if (ns == 0)
								{
									sign->set_ticks_ow((uint8)mask);
								}
								else if (ns == 2)
								{
									sign->set_ticks_offset((uint8)mask);
								}
							}
						}
					}
					if (obj->get_owner() == target_player)
					{
						depot_t* dep = NULL;
						switch (obj->get_typ())
						{
						// Fallthrough intended

						case obj_t::airdepot:
						case obj_t::bahndepot:
						case obj_t::monoraildepot:
						case obj_t::tramdepot:
						case obj_t::strassendepot:
						case obj_t::narrowgaugedepot:
						case obj_t::schiffdepot:

							// Transfer vehicles in a depot not in a convoy, then fall through
							dep = (depot_t*)obj;
							for(vehicle_t* vehicle : dep->get_vehicle_list())
							{
								if (vehicle->get_owner() == target_player)
								{
									vehicle->set_owner(this);
								}
							}
							// fallthrough

						case obj_t::roadsign:
						case obj_t::signal:
						case obj_t::senke:
						case obj_t::pumpe:
						case obj_t::wayobj:
						case obj_t::label:
						case obj_t::signalbox:
						case obj_t::leitung:
						case obj_t::way:
						case obj_t::bruecke:
						case obj_t::tunnel:
						default:
							obj->set_owner(this);
							break;
						case obj_t::gebaeude:
							// Do not transfer headquarters
							gebaeude_t* gb = (gebaeude_t*)obj;
							if (gb->is_headquarter())
							{
								hausbauer_t::remove(target_player, gb, false);
							}
							else
							{
								obj->set_owner(this);
							}
							break;
						}
					}
				}
			}
		}
	}

	// Transfer stops
	// Adapted from the liquidation algorithm
	slist_tpl<halthandle_t> halt_list;
	for(halthandle_t const halt :  haltestelle_t::get_alle_haltestellen())
	{
		if (halt->get_owner() == target_player)
		{
			halt->set_owner(this);
		}
	}

	// Transfer vehicles
	// Adapted from the liquidation algorithm
	vector_tpl<linehandle_t> lines_to_transfer;
	for (size_t i = welt->convoys().get_count(); i-- != 0;)
	{
		convoihandle_t const cnv = welt->convoys()[i];

		// A convoy can contain vehicles owned by several players. Transfer
		// only the vehicles that the taken-over player owned, leaving foreign
		// vehicles in a mixed-owner consist with their owners.
		for (uint8 j = 0; j < cnv->get_vehicle_count(); j++)
		{
			vehicle_t* const vehicle = cnv->get_vehicle(j);
			if (vehicle->get_owner() == target_player)
			{
				vehicle->set_owner(this);
			}
		}

		if (cnv->get_owner() != target_player)
		{
			continue;
		}

		cnv->set_owner(this);

		linehandle_t line = cnv->get_line();
		if (line.is_bound())
		{
			lines_to_transfer.append_unique(line);
		}
	}

	// A vehicle owned by the taken-over player can be stored in a depot owned
	// by another player. Transfer those vehicles too, so no vehicle retains a
	// pointer to the removed player.
	for (depot_t* const depot : depot_t::get_depot_list())
	{
		for (vehicle_t* const vehicle : depot->get_vehicle_list())
		{
			if (vehicle->get_owner() == target_player)
			{
				vehicle->set_owner(this);
			}
		}
	}

	for(linehandle_t const line : lines_to_transfer)
	{
		line->set_owner(this);
		target_player->simlinemgmt.deregister_line(line);
		simlinemgmt.add_line(line);
	}

	// Inherit access rights from taken over player
	// Anything else would result in deadlocks with taken over lines
	for (int i = 0; i < MAX_PLAYER_COUNT; i++)
	{
		player_t* player = welt->get_player(i);
		if (player && player != this && player != target_player)
		{
			if (player->allows_access_to(target_player->get_player_nr()))
			{
				player->set_allow_access_to(get_player_nr(), true);
			}
		}
	}

	// Assume the target's term instruments at their fixed rates. The price
	// already allowed for them in calc_takeover_cost().
	if (target_player->check_solvency() != player_t::in_liquidation)
	{
		finance->assume_loans(target_player->get_finance());
	}
	// Outside capital is bought out by the takeover price, not transferred.
	target_player->get_finance()->clear_equity();

	calc_assets();

	// After recalculating the assets, recalculate the credit limits
	// Credit limits are NEGATIVE numbers
	finance->calc_credit_limits();

	finance->update_credit_rating();

	finance->calc_finance_history();

	// TODO: Add record of the takeover to a log that can be displayed in perpetuity for historical interest.

	welt->remove_player(target_player->get_player_nr());
}

player_t::solvency_status player_t::check_solvency() const
{
	if (welt->get_settings().is_freeplay() || !welt->get_settings().insolvency_allowed() || is_public_service())
	{
		return player_t::solvent;
	}

	const uint32 months_insolvent = finance->get_number_of_months_insolvent();

	if (months_insolvent == 0)
	{
		return solvent;
	}
	else if (months_insolvent <= 12)
	{
		return player_t::in_administration;
	}
	else
	{
		return player_t::in_liquidation;
	}
}
