/*
 * This file is part of the Simutrans-Extended project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "api.h"

/** @file api_map_objects.cc exports all map-objects. */

#include "api_obj_desc_base.h"
#include "api_simple.h"
#include "../api_class.h"
#include "../api_function.h"

#include "../../obj/simobj.h"
#include "../../simdepot.h"
#include "../../simworld.h"
#include "../../dataobj/environment.h"
#include "../../network/network_socket_list.h"
#include "../../boden/grund.h"
#include "../../dataobj/scenario.h"
#include "../../descriptor/ground_desc.h"
#include "../../obj/baum.h"
#include "../../obj/gebaeude.h"
#include "../../obj/field.h"
#include "../../obj/label.h"
#include "../../obj/leitung2.h"
#include "../../obj/roadsign.h"
#include "../../obj/signal.h"
#include "../../obj/wayobj.h"
#include "../../player/simplay.h"
#include "../../simsignalbox.h"
#include "../../boden/wege/schiene.h"
#include "../../vehicle/rail_vehicle.h"

// for depot tools
#include "../../simconvoi.h"
#include "../../simmenu.h"
#include "../../descriptor/building_desc.h"
#include "../../descriptor/vehicle_desc.h"


using namespace script_api;

// use pointers to obj_t_tag[ <type> ] to tag the obj_t classes
static uint8 obj_t_tag[256];

/*
 * template struct to bind obj_t::typ to obj_t classes
 */
template<class D> struct bind_code;

/*
 * Class to templatify access of obj_t objects
 */
template<class D> struct access_objs {

	/*
	 * Access object: check whether object is still on this tile.
	 */
	static D* get_by_pos(HSQUIRRELVM vm, SQInteger index)
	{
		SQUserPointer tag = obj_t_tag + (uint8)bind_code<D>::objtype;
		SQUserPointer p = NULL;
		if (SQ_SUCCEEDED(sq_getinstanceup(vm, index, &p, tag))  &&  p) {
			D *obj = static_cast<D*>(p);
			koord3d pos = param<koord3d>::get(vm, index);
			grund_t *gr = welt->lookup(pos);
			if (gr  &&  gr->obj_ist_da(obj)) {
				return obj;
			}
			else {
				// object or tile disappeared: clear userpointer
				sq_setinstanceup(vm, index, NULL);
			}
			sq_raise_error(vm, "Object of type %s vanished from (%s).", param<D*>::squirrel_type(), pos.get_str());
		}
		else {
			sq_raise_error(vm, "Object is not of type %s.", param<D*>::squirrel_type);
		}
		return NULL;
	}

	/*
	 * Create instance: call constructor with coordinates.
	 */
	static SQInteger push_with_pos(HSQUIRRELVM vm, D* const& obj)
	{
		if (obj == NULL) {
			sq_pushnull(vm);
			return 1;
		}
		koord pos = obj->get_pos().get_2d();
		coordinate_transform_t::koord_w2sq(pos);
		sint16 x = pos.x;
		sint16 y = pos.y;
		sint8  z = obj->get_pos().z;
		if (bind_code<D>::objtype == obj_t::obj) {
			// generic object, object type as fourth parameter
			if (!SQ_SUCCEEDED(push_instance(vm, script_api::param<D*>::squirrel_type(), x, y, z, obj->get_typ()))) {
				return SQ_ERROR;
			}
		}
		else if (bind_code<D>::objtype != obj->get_typ()) {
			// obj is instance of derived class
			return script_api::param<obj_t*>::push(vm, obj);
		}
		else {
			// specific object with its own constructor, type already preset as default parameter
			if (!SQ_SUCCEEDED(push_instance(vm, script_api::param<D*>::squirrel_type(), x, y, z))) {
				return SQ_ERROR;
			}
		}
		sq_setinstanceup(vm, -1, obj);
		return 1;
	}

};


SQInteger exp_obj_pos_constructor(HSQUIRRELVM vm) // parameters: sint16 x, sint16 y, sint8 z, obj_t::typ type
{
	// get coordinates
	sint16 x = param<sint16>::get(vm, 2);
	sint16 y = param<sint16>::get(vm, 3);
	sint8  z = param<sint16>::get(vm, 4);
	// set coordinates
	set_slot(vm, "x", x, 1);
	set_slot(vm, "y", y, 1);
	koord pos(x,y);
	coordinate_transform_t::koord_sq2w(pos);
	// find tile - some objects have larger z-coordinate (e.g., on foundations)
	grund_t *gr = welt->lookup(koord3d(pos, z));
	for(uint8 i=1, end = ground_desc_t::double_grounds ? 2 : 1; gr == NULL  &&  i<=end; i++) {
		gr = welt->lookup(koord3d(pos, z-i));
	}
	// find object and set instance up
	if (gr) {
		// correct z-coordinate
		set_slot(vm, "z", gr->get_pos().z, 1);
		// search for object
		obj_t::typ type = (obj_t::typ)param<sint32>::get(vm, 5);
		obj_t *obj = NULL;
		if (type == obj_t::roadsign  ||  type == obj_t::signal) {
			// special treatment of signals/roadsigns
			obj = gr->suche_obj(obj_t::roadsign);
			if (obj == NULL) {
				obj = gr->suche_obj(obj_t::signal);
			}
		}
		else if (type == obj_t::pumpe  ||  type == obj_t::senke) {
			obj = gr->suche_obj(obj_t::pumpe);
			if (obj == NULL) {
				obj = gr->suche_obj(obj_t::senke);
			}
		}
		else if (type != obj_t::old_airdepot) { // special treatment of depots
			obj = gr->suche_obj(type);
		}
		else {
			obj = gr->get_depot();
		}
		if (obj) {
			sq_setinstanceup(vm, 1, obj);
			return SQ_OK;
		}
	}
	return sq_raise_error(vm, "No object of requested type on tile (or no tile at this position)");
}

template<> struct bind_code<obj_t> { static const obj_t::typ objtype = obj_t::obj; };

// macro to implement get and push for obj_t's with position
#define getpush_obj_pos(D, type) \
	D* script_api::param<D*>::get(HSQUIRRELVM vm, SQInteger index) \
	{ \
		return access_objs<D>::get_by_pos(vm, index); \
	} \
	SQInteger script_api::param<D*>::push(HSQUIRRELVM vm, D* const& obj) \
	{ \
		return access_objs<D>::push_with_pos(vm, obj); \
	} \
	template<> struct bind_code<D> { static const obj_t::typ objtype = type; };

// implementation of get and push by macros
getpush_obj_pos(baum_t, obj_t::baum);
getpush_obj_pos(gebaeude_t, obj_t::gebaeude);
getpush_obj_pos(label_t, obj_t::label);
getpush_obj_pos(weg_t, obj_t::way);
getpush_obj_pos(leitung_t, obj_t::leitung);
getpush_obj_pos(field_t, obj_t::field);
getpush_obj_pos(wayobj_t, obj_t::wayobj);

namespace script_api {
	// each depot has its own class
	declare_specialized_param(depot_t*, "t|x|y", "depot_x");
	declare_specialized_param(airdepot_t*, "t|x|y", "depot_x");
	declare_specialized_param(narrowgaugedepot_t*, "t|x|y", "depot_x");
	declare_specialized_param(bahndepot_t*, "t|x|y", "depot_x");
	declare_specialized_param(strassendepot_t*, "t|x|y", "depot_x");
	declare_specialized_param(schiffdepot_t*, "t|x|y", "depot_x");
	declare_specialized_param(monoraildepot_t*, "t|x|y", "depot_x");
	declare_specialized_param(tramdepot_t*, "t|x|y", "depot_x");
	declare_specialized_param(maglevdepot_t*, "t|x|y", "depot_x");

	// map roadsign_t and signal_t to the same class
	declare_specialized_param(roadsign_t*, "t|x|y", "sign_x");
	declare_specialized_param(signal_t*, "t|x|y", "sign_x");

	declare_enum_param(roadsign_t::signal_aspects, uint8, "signal_aspects");
	declare_enum_param(schiene_t::reservation_type, uint8, "reservation_types");

	//  map all to one transformer class
	declare_specialized_param(pumpe_t*,  "t|x|y", "transformer_x");
	declare_specialized_param(senke_t*,  "t|x|y", "transformer_x");
};

// base depot class, use old_airdepot as identifier here
getpush_obj_pos(depot_t, obj_t::old_airdepot);
// now all the derived classes
getpush_obj_pos(airdepot_t, obj_t::airdepot);
getpush_obj_pos(narrowgaugedepot_t, obj_t::narrowgaugedepot);
getpush_obj_pos(bahndepot_t, obj_t::bahndepot);
getpush_obj_pos(strassendepot_t, obj_t::strassendepot);
getpush_obj_pos(schiffdepot_t, obj_t::schiffdepot);
getpush_obj_pos(monoraildepot_t, obj_t::monoraildepot);
getpush_obj_pos(tramdepot_t, obj_t::tramdepot);
getpush_obj_pos(maglevdepot_t, obj_t::maglevdepot);
// roadsigns/signals
getpush_obj_pos(roadsign_t, obj_t::roadsign);
getpush_obj_pos(signal_t, obj_t::signal);
// signalboxes
getpush_obj_pos(signalbox_t, obj_t::signalbox);
//  powerlines
getpush_obj_pos(pumpe_t, obj_t::pumpe);
getpush_obj_pos(senke_t, obj_t::senke);


#define case_resolve_obj(D) \
	case bind_code<D>::objtype: \
		return script_api::param<D*>::push(vm, (D*)obj);

// we have to resolve instances of derived classes here...
SQInteger script_api::param<obj_t*>::push(HSQUIRRELVM vm, obj_t* const& obj)
{
	if (obj == NULL) {
		sq_pushnull(vm);
		return 1;
	}
	obj_t::typ type = obj->get_typ();
	switch(type) {
		case_resolve_obj(baum_t);
		case_resolve_obj(gebaeude_t);
		case_resolve_obj(label_t);
		case_resolve_obj(weg_t);
		case_resolve_obj(roadsign_t);
		case_resolve_obj(signal_t);
		case_resolve_obj(signalbox_t);
		case_resolve_obj(field_t);

		case_resolve_obj(airdepot_t);
		case_resolve_obj(narrowgaugedepot_t);
		case_resolve_obj(bahndepot_t);
		case_resolve_obj(strassendepot_t);
		case_resolve_obj(schiffdepot_t);
		case_resolve_obj(monoraildepot_t);
		case_resolve_obj(tramdepot_t);
		case_resolve_obj(maglevdepot_t);

		case_resolve_obj(leitung_t);
		case_resolve_obj(pumpe_t);
		case_resolve_obj(senke_t);

		case_resolve_obj(wayobj_t);
		default:
			return access_objs<obj_t>::push_with_pos(vm, obj);
	}
}

obj_t* script_api::param<obj_t*>::get(HSQUIRRELVM vm, SQInteger index)
{
	return access_objs<obj_t>::get_by_pos(vm, index);
}

// return way ribis, have to implement a wrapper, to correctly rotate ribi
static SQInteger get_way_ribi(HSQUIRRELVM vm)
{
	weg_t *w = param<weg_t*>::get(vm, 1);
	bool masked = param<bool>::get(vm, 2);

	ribi_t::ribi ribi = w ? (masked ? w->get_ribi() : w->get_ribi_unmasked() ) : 0;

	return param<my_ribi_t>::push(vm, ribi);
}

// create class
template<class D>
void begin_obj_class(HSQUIRRELVM vm, const char* name, const char* base = NULL)
{
	SQInteger res = create_class(vm, name, base);
	if(  !SQ_SUCCEEDED(res)  ) {
		// base class not found: maybe script_base.nut is not up-to-date
		dbg->error( "begin_obj_class()", "Create class failed for %s. Base class %s missing. Please update simutrans (or just script/script_base.nut)!", name, base );
		sq_raise_error(vm, "Create class failed for %s. Base class %s missing. Please update simutrans (or just script/script_base.nut)!", name, base);
	}
	obj_t::typ objtype = bind_code<D>::objtype;
	// store typetag to identify pointers
	sq_settypetag(vm, -1, obj_t_tag + (uint8)objtype);
	// export constructor
	register_function_fv(vm, exp_obj_pos_constructor, "constructor", 4, "xiiii", freevariable<sint32>((sint32)objtype));
	// now functions can be registered
}

// mark objects
void mark_object(obj_t* obj)
{
	obj->set_flag(obj_t::highlight);
	obj->set_flag(obj_t::dirty);
}
void unmark_object(obj_t* obj)
{
	obj->clear_flag(obj_t::highlight);
	obj->set_flag(obj_t::dirty);
}
bool object_is_marked(obj_t* obj)
{
	return obj->get_flag(obj_t::highlight);
}

// markers / labels
call_tool_work create_marker(koord pos, player_t* player, const char* text)
{
	if (text == NULL) {
		return "Cannot create label with text == null";
	}
	return call_tool_work(TOOL_MARKER | GENERAL_TOOL, text, 0, player, koord3d(pos, 0));
}

call_tool_init label_set_text(label_t *l, const char* text)
{
	return command_rename(l->get_owner(), 'm', l->get_pos(), text);
}

const char* label_get_text(label_t* l)
{
	if (l) {
		if (grund_t *gr = welt->lookup(l->get_pos())) {
			return gr->get_text();
		}
	}
	return NULL;
}

// roadsign
bool roadsign_can_pass(const roadsign_t* rs, player_t* player)
{
	return player  &&  rs->get_desc()->is_private_way()  ?  (rs->get_player_mask() & (1<<player->get_player_nr()))!=0 : true;
}

// depot
call_tool_init depot_append_vehicle(depot_t *depot, player_t *player, convoihandle_t cnv, const vehicle_desc_t *desc)
{
	if (desc == NULL) {
		return "Invalid vehicle_desc_x provided";
	}
	// see depot_frame_t::image_from_storage_list: tool = 'a'
	// see depot_t::call_depot_tool for command string composition
	cbuffer_t buf;
	buf.printf( "%c,%s,%hu,%hu,%s", 'a', depot->get_pos().get_str(), cnv.get_id(), cnv.is_bound() ? cnv->get_livery_scheme_index() : 0, desc->get_name());

	return call_tool_init(TOOL_CHANGE_DEPOT | SIMPLE_TOOL, buf, 0, player);
}

call_tool_init depot_start_convoy(depot_t *depot, player_t *player, convoihandle_t cnv)
{
	// see depot_frame_t::action_triggered: tool = 'b'
	// see depot_t::call_depot_tool for command string composition
	cbuffer_t buf;
	if (cnv.is_bound()) {
		buf.printf( "%c,%s,%hu,%hu", 'b', depot->get_pos().get_str(), cnv->self.get_id(), 0);
	}
	else {
		buf.printf( "%c,%s,%hu,%hu", 'B', depot->get_pos().get_str(), 0, 0);
	}

	return call_tool_init(TOOL_CHANGE_DEPOT | SIMPLE_TOOL, buf, 0, player);
}

vector_tpl<convoihandle_t> const& depot_get_convoy_list(depot_t *depot)
{
	static vector_tpl<convoihandle_t> list;
	list.clear();
	if (depot==NULL) {
		return list;
	}
	// fill list
	const slist_tpl<convoihandle_t>& slist = depot->get_convoy_list();

	for(slist_tpl<convoihandle_t>::const_iterator i = slist.begin(), end = slist.end(); i!=end; ++i) {
		list.append(*i);
	}
	return list;
}

// A scenario script runs on the server only. These test hooks mutate simulation
// state directly instead of travelling as a network command, so a connected
// client would not apply the change and would desynchronise. Refuse the call
// rather than create a silent desync. A client that joins later receives the
// server's complete saved state, so mutating the world is safe while no client
// is connected.
static bool script_may_change_for_testing()
{
	return !env_t::networkmode
		|| (env_t::server
			&& socket_list_t::get_connected_clients() == 0
			&& socket_list_t::get_playing_clients() == 0);
}

// Scenario-only test hook. Creates a normal loose vehicle in the Depot Vehicle
// Pool and mothballs it. The purchase is not booked, so the test can create the
// state under test without depending on prices. Returns true when the vehicle
// was created and is mothballed.
bool depot_add_mothballed_vehicle_for_testing(depot_t *depot, player_t *player, const vehicle_desc_t *desc)
{
	if (depot == NULL || player == NULL || desc == NULL || !script_may_change_for_testing())
	{
		return false;
	}
	vehicle_t *v = depot->buy_vehicle(desc, 0);
	if (v == NULL)
	{
		return false;
	}
	v->mothball();
	return v->get_is_mothballed();
}

// Scenario-only test hook. Number of loose vehicles in the Depot Vehicle Pool.
sint32 depot_get_vehicle_count(depot_t *depot)
{
	return depot != NULL ? (sint32)depot->get_vehicle_list().get_count() : -1;
}

// Scenario-only test hook. Whether the loose vehicle at this index is mothballed.
bool depot_is_vehicle_mothballed(depot_t *depot, sint32 index)
{
	if (depot == NULL || index < 0 || (uint32)index >= depot->get_vehicle_list().get_count())
	{
		return false;
	}
	const vehicle_t *v = depot->get_vehicle_list().at((uint32)index);
	return v != NULL && v->get_is_mothballed();
}

// Scenario-only test hook. Mothballs or unmothballs the loose vehicle at this
// index. Returns true when the vehicle's state matches the requested value.
bool depot_set_vehicle_mothballed_for_testing(depot_t *depot, sint32 index, bool mothballed)
{
	if (depot == NULL || index < 0 || (uint32)index >= depot->get_vehicle_list().get_count() || !script_may_change_for_testing())
	{
		return false;
	}
	vehicle_t *v = depot->get_vehicle_list().at((uint32)index);
	if (v == NULL)
	{
		return false;
	}
	if (mothballed)
	{
		v->mothball();
	}
	else
	{
		v->un_mothball();
	}
	return v->get_is_mothballed() == mothballed;
}

vector_tpl<depot_t*> const& get_depot_list(player_t *player, waytype_t wt)
{
	static vector_tpl<depot_t*> list;
	list.clear();
	// do the conversion of waytype_t to depot-type by linetype
	simline_t::linetype line_type = simline_t::waytype_to_linetype(wt);
	if (player == NULL  ||  line_type == simline_t::MAX_LINE_TYPE) {
		return list;
	}
	// fill list
	const slist_tpl<depot_t*> &depot_list = depot_t::get_depot_list();

	for(depot_t* d : depot_list) {
		if(d->get_line_type()==line_type  &&  d->get_owner()==player) {
			list.append(d);
		}
	}
	return list;
}


const fabrik_t* transformer_get_factory(leitung_t *lt)
{
	if (pumpe_t *p = dynamic_cast<pumpe_t*>(lt)) {
		return p->get_factory();
	}
	if (senke_t *s = dynamic_cast<senke_t*>(lt)) {
		return s->get_factory();
	}
	return NULL;
}

bool leitung_is_connected(leitung_t* lt1, leitung_t* lt2)
{
	return lt2 != NULL  &&  lt1->get_net() == lt2->get_net();
}

bool field_is_deleteable(field_t* f)
{
	return f->is_deletable( welt->get_player(1) ) == NULL;
}


vector_tpl<sint64> const& get_way_stat(weg_t* weg, sint32 INDEX)
{
	static vector_tpl<sint64> v;
	v.clear();
	if (weg  &&  0<=INDEX  &&  INDEX<MAX_WAY_STATISTICS) {
		for(uint16 i = 0; i < MAX_WAY_STAT_MONTHS; i++) {
			v.append( weg->get_statistics((way_stat_months)i, (way_statistics)INDEX) );
		}
	}
	return v;
}

vector_tpl<grund_t*> const& get_tile_list( gebaeude_t *gb )
{
	static vector_tpl<grund_t*> list;
	gb->get_tile_list( list );
	return list;
}

const slist_tpl<koord3d>& signalbox_get_signal_list(signalbox_t* sb)
{
	static slist_tpl<koord3d> empty;
	return sb ? sb->get_signal_list() : empty;
}

bool signalbox_can_add_signal(signalbox_t* sb, const roadsign_desc_t* desc)
{
	return sb && desc ? sb->can_add_signal(desc) : false;
}

koord3d sign_get_signalbox(roadsign_t* rs)
{
	signal_t* sig = dynamic_cast<signal_t*>(rs);
	if (sig == NULL  ||  sig->get_desc()->get_signal_group() == 0) {
		return koord3d::invalid;
	}
	return sig->get_signalbox();
}

bool sign_get_no_junctions_to_next_signal(roadsign_t* rs)
{
	signal_t* sig = dynamic_cast<signal_t*>(rs);
	return sig ? sig->get_no_junctions_to_next_signal() : false;
}

convoihandle_t way_get_reserved_convoi(weg_t* w)
{
	schiene_t* sch = dynamic_cast<schiene_t*>(w);
	return sch ? sch->get_reserved_convoi() : convoihandle_t();
}

bool way_can_reserve(weg_t* w, convoi_t* cnv, my_ribi_t dir)
{
	schiene_t* sch = dynamic_cast<schiene_t*>(w);
	return sch && cnv ? sch->can_reserve(cnv->self, dir.data) : false;
}

SQInteger way_can_reserve_dispatch(HSQUIRRELVM vm)
{
	weg_t* w = param<weg_t*>::get(vm, 1);
	convoi_t* cnv = param<convoi_t*>::get(vm, 2);
	my_ribi_t dir = sq_gettop(vm) >= 3 ? param<my_ribi_t>::get(vm, 3) : my_ribi_t((ribi_t::ribi)ribi_t::all);
	return param<bool>::push(vm, way_can_reserve(w, cnv, dir));
}

sint32 way_get_reservation_type(weg_t* w)
{
	schiene_t* sch = dynamic_cast<schiene_t*>(w);
	return sch ? (sint32)sch->get_reservation_type() : -1;
}

my_ribi_t way_get_reserved_direction(weg_t* w)
{
	schiene_t* sch = dynamic_cast<schiene_t*>(w);
	return my_ribi_t(sch ? sch->get_reserved_direction() : (ribi_t::ribi)ribi_t::none);
}

void export_map_objects(HSQUIRRELVM vm, bool scenario)
{
	/**
	 * Class to access objects on the map
	 * These classes cannot modify anything.
	 */
	begin_class(vm, "map_object_x", "extend_get,coord3d,ingame_object");
	obj_t::typ objtype = bind_code<obj_t>::objtype;
	sq_settypetag(vm, -1, obj_t_tag + (uint8)objtype);
	/**
	 * Constructor. Implemented by derived classes.
	 * Fails if no object of precisely the requested type is on the tile.
	 * If there is more than one object of this type on the tile then it will return the first.
	 * @param x
	 * @param y
	 * @param z
	 * @param type of the map object
	 * @typemask void(integer,integer,integer,map_objects)
	 */
	register_function(vm, exp_obj_pos_constructor, "constructor", 5, "xiiii");
	/**
	 * @returns if object is still valid.
	 */
	export_is_valid<obj_t*>(vm); //register_function("is_valid")
	/**
	 * @returns owner of the object.
	 */
	register_method(vm, &obj_t::get_owner, "get_owner");
	/**
	 * @returns raw name.
	 */
	register_method(vm, &obj_t::get_name, "get_name");
	/**
	 * @returns way type, can be @ref wt_invalid.
	 */
	register_method(vm, &obj_t::get_waytype, "get_waytype");
	/**
	 * @returns position.
	 */
	register_method(vm, &obj_t::get_pos, "get_pos");
	/**
	 * Checks whether player can remove this object.
	 * @returns error message or null if object can be removed.
	 */
	register_method(vm, &obj_t::is_deletable, "is_removable");
	/**
	 * @returns type of object.
	 */
	register_method(vm, &obj_t::get_typ, "get_type");
	/**
	 * Marks the object for highlighting. Use with care.
	 */
	register_method(vm, &mark_object, "mark", true);
	/**
	 * Unmarks the object for highlighting.
	 */
	register_method(vm, &unmark_object, "unmark", true);
	/**
	 * @returns whether object is highlighted.
	 */
	register_method(vm, &object_is_marked, "is_marked", true);
	end_class(vm);


	/**
	 * Trees on the map.
	 */
	begin_obj_class<baum_t>(vm, "tree_x", "map_object_x");
	/**
	 * @returns age of tree in months.
	 */
	register_method(vm, &baum_t::get_age, "get_age");
	/**
	 * @returns object descriptor.
	 */
	register_method(vm, &baum_t::get_desc, "get_desc");

	end_class(vm);

	/**
	 * Buildings.
	 */
	begin_obj_class<gebaeude_t>(vm, "building_x", "map_object_x");
	/**
	 * @returns factory if building belongs to one, otherwise null
	 */
	register_method(vm, &gebaeude_t::get_fabrik, "get_factory");
	/**
	 * @returns city if building belongs to one, otherwise null
	 */
	register_method(vm, &gebaeude_t::get_stadt, "get_city");
	/**
	 * @returns whether building is townhall
	 */
	register_method(vm, &gebaeude_t::is_townhall, "is_townhall");
	/**
	 * @returns whether building is headquarters
	 */
	register_method(vm, &gebaeude_t::is_headquarter, "is_headquarter");
	/**
	 * @returns whether building is a monument
	 */
	register_method(vm, &gebaeude_t::is_monument, "is_monument");
// 	/**
// 	 * Passenger level controls how many passengers will be generated by this building.
// 	 * @returns passenger level
// 	 */
// 	register_method(vm, &gebaeude_t::get_passagier_level, "get_passenger_level");
// 	/**
// 	 * Mail level controls how many mail will be generated by this building.
// 	 * @returns mail level
// 	 */
// 	register_method(vm, &gebaeude_t::get_mail_level, "get_mail_level");
	/**
	 * @returns object descriptor.
	 */
	register_method(vm, &gebaeude_t::get_tile, "get_desc");
	/**
	 * @returns coord for all tiles
	 */
	register_method( vm, &get_tile_list, "get_tile_list", true );
	/**
	 * @returns true if both building tiles are part of one (multi-tile) building
	 */
	register_method(vm, &gebaeude_t::is_same_building, "is_same_building");

	end_class(vm);

	/**
	 * Signalboxes.
	 */
	begin_obj_class<signalbox_t>(vm, "signalbox_x", "building_x");
	/**
	 * @returns the number of signals this signalbox can control
	 */
	register_method(vm, &signalbox_t::get_capacity, "get_capacity");
	/**
	 * @returns the number of signals currently controlled by this signalbox
	 */
	register_method(vm, &signalbox_t::get_number_of_signals_controlled_from_this_box, "get_signal_count");
	/**
	 * @returns array of signal positions controlled by this signalbox
	 * @typemask array<coord3d>()
	 */
	register_method(vm, &signalbox_get_signal_list, "get_signal_list", true);
	/**
	 * @returns true if this signalbox can accept another signal
	 */
	register_method(vm, &signalbox_t::can_add_more_signals, "can_add_more_signals");
	/**
	 * @param desc signal descriptor
	 * @returns true if this signalbox can accept the given signal
	 */
	register_method(vm, &signalbox_can_add_signal, "can_add_signal", true);

	end_class(vm);

	/**
	 * Class to access depots.
	 * Main purpose is the manipulation of convoys in depots.
	 */
	begin_obj_class<depot_t>(vm, "depot_x", "building_x");
	/**
	 * Append a car to the convoy in this depot. If the convoy does not exist, a new one is created first.
	 * @param pl player owns the convoy
	 * @param cnv the convoy
	 * @param desc decriptor of the vehicle
	 * @ingroup game_cmd
	 */
	register_method(vm, depot_append_vehicle, "append_vehicle", true);
	/**
	 * Start the convoy in this depot.
	 * @ingroup game_cmd
	 */
	register_method(vm, depot_start_convoy, "start_convoy", true);
	/**
	 * Start all convoys in this depot.
	 * @ingroup game_cmd
	 */
	register_method_fv(vm, depot_start_convoy, "start_all_convoys", freevariable<convoihandle_t>(convoihandle_t()), true);
	/**
	 * @returns list of convoys sitting in this depot
	 */
	register_method(vm, &depot_get_convoy_list, "get_convoy_list", true);
	if (scenario) {
		/**
		 * Scenario-only test hook. Creates a loose vehicle in the Depot Vehicle
		 * Pool and mothballs it, without booking the purchase. Returns true when
		 * the vehicle was created and is mothballed.
		 * @param pl owner of the vehicle
		 * @param desc vehicle descriptor
		 * @returns true on success
		 * @note Only available in scenario mode.
		 * @ingroup scen_only
		 */
		register_method(vm, &depot_add_mothballed_vehicle_for_testing, "add_mothballed_vehicle_for_testing", true);
		/**
		 * Scenario-only test hook. Number of loose vehicles in the Depot Vehicle
		 * Pool.
		 * @returns vehicle count, or -1 for an invalid depot
		 * @note Only available in scenario mode.
		 * @ingroup scen_only
		 */
		register_method(vm, &depot_get_vehicle_count, "get_vehicle_count", true);
		/**
		 * Scenario-only test hook. Whether the loose vehicle at this index is
		 * mothballed.
		 * @param index position in the Depot Vehicle Pool
		 * @returns true when the vehicle is mothballed
		 * @note Only available in scenario mode.
		 * @ingroup scen_only
		 */
		register_method(vm, &depot_is_vehicle_mothballed, "is_vehicle_mothballed", true);
		/**
		 * Scenario-only test hook. Mothballs or unmothballs the loose vehicle at
		 * this index.
		 * @param index position in the Depot Vehicle Pool
		 * @param mothballed requested state
		 * @returns true when the vehicle's state matches the request
		 * @note Only available in scenario mode.
		 * @ingroup scen_only
		 */
		register_method(vm, &depot_set_vehicle_mothballed_for_testing, "set_vehicle_mothballed_for_testing", true);
	}
	/**
	 * List of all depots of player @p pl of way-type @p wt
	 * @param pl
	 * @param wt
	 * @returns depot list of player
	 */
	STATIC register_method(vm, &get_depot_list, "get_depot_list", false, true);
	end_class(vm);

	/**
	 * Ways.
	 */
	begin_obj_class<weg_t>(vm, "way_x", "map_object_x");
	/**
	 * @return if this way has sidewalk - only meaningful for roads
	 */
	register_method(vm, &weg_t::hat_gehweg, "has_sidewalk");
	/**
	 * @return whether way is electrified by some way-object
	 */
	register_method(vm, &weg_t::is_electrified, "is_electrified");
	/**
	 * @return whether there is a road-sign associated to the way on the tile
	 */
	register_method(vm, &weg_t::has_sign, "has_sign");
	/**
	 * @return whether there is a signal associated to the way on the tile
	 */
	register_method(vm, &weg_t::has_signal, "has_signal");
	/**
	 * @return whether there is a way-object associated to the way on the tile
	 */
	register_method(vm, &weg_t::has_wayobj, "has_wayobj");
	/**
	 * @return whether there is a crossing associated to the way on the tile
	 */
	register_method(vm, &weg_t::is_crossing, "is_crossing");
	/**
	 * Return directions of this way. One-way signs are ignored here.
	 * @returns direction
	 * @typemask dir()
	 */
	register_function_fv(vm, &get_way_ribi, "get_dirs", 1, "x", freevariable<bool>(false) );
	/**
	 * Return directions of this way. Some signs restrict available directions.
	 * @returns direction
	 * @typemask dir()
	 */
	register_function_fv(vm, &get_way_ribi, "get_dirs_masked", 1, "x", freevariable<bool>(true) );
	/**
	 * @returns object descriptor.
	 */
	register_method(vm, &weg_t::get_desc, "get_desc");
	/**
	 * Returns maximal allowed speed on this way.
	 * Takes limits from crossings, overhead-wires, bridges, etc, into account.
	 * @returns max speed in kmh.
	 */
	register_method(vm, &weg_t::get_max_speed, "get_max_speed");
	/**
	 * Get monthly statistics of goods transported on this way.
	 * @returns array, index [0] corresponds to current month
	 */
	register_method_fv(vm, &get_way_stat, "get_transported_goods", freevariable<sint32>(WAY_STAT_GOODS), true);
	/**
	 * Get monthly statistics of convoys that used this way.
	 * @returns array, index [0] corresponds to current month
	 */
	register_method_fv(vm, &get_way_stat, "get_convoys_passed",    freevariable<sint32>(WAY_STAT_CONVOIS), true);
	/**
	 * @returns the convoy holding the reservation on this way, or null
	 */
	register_method(vm, &way_get_reserved_convoi, "get_reserved_convoi", true);
	/**
	 * @param cnv convoy to test
	 * @param dir optional direction of travel
	 * @returns true if the convoy could reserve this way
	 */
	register_function(vm, way_can_reserve_dispatch, "can_reserve", -2, "x o|i");
	/**
	 * @returns reservation type as a value of the reservation_types enum, or -1 for a non-rail way
	 */
	register_method(vm, &way_get_reservation_type, "get_reservation_type", true);
	/**
	 * @returns reserved direction as a value of the dir enum
	 */
	register_method(vm, &way_get_reserved_direction, "get_reserved_direction", true);
	end_class(vm);


	/**
	 * Labels.
	 */
	begin_obj_class<label_t>(vm, "label_x", "map_object_x");
	/**
	 * Creates a new marker.
	 * @param pos  position
	 * @param pl   owner
	 * @param text text
	 * @ingroup game_cmd
	 */
	STATIC register_method(vm, &create_marker, "create", false, true);
	/**
	 * Set text of marker.
	 * @param text text
	 * @ingroup rename_func
	 */
	register_method(vm, &label_set_text, "set_text", true);
	/**
	 * Get text of marker.
	 * @see tile_x::get_text
	 */
	register_method(vm, &label_get_text, "get_text", true);

	end_class(vm);

	/**
	 * Roadsigns and railway signals.
	 */
	begin_obj_class<roadsign_t>(vm, "sign_x", "map_object_x");
	/**
	 * @returns object descriptor.
	 */
	register_method(vm, &roadsign_t::get_desc, "get_desc");

	/**
	 * Test whether @p player 's vehicles can pass private-way sign.
	 * Returns true if this is not a private-way sign.
	 * @param player
	 */
	register_method(vm, &roadsign_can_pass, "can_pass", true);
	/**
	 * @returns current signal aspect as a value of the signal_aspects enum
	 */
	register_method(vm, &roadsign_t::get_state, "get_state");
	/**
	 * @returns position of the controlling signalbox, or an invalid coordinate for a signal not controlled by a box
	 */
	register_method(vm, &sign_get_signalbox, "get_signalbox_pos", true);
	/**
	 * @returns whether there is no junction between this signal and the next signal
	 */
	register_method(vm, &sign_get_no_junctions_to_next_signal, "get_no_junctions_to_next_signal", true);
	end_class(vm);

	/**
	 * Powerlines.
	 * (Including transformers. Can be differentiated by @ref obj_x::get_type.
	 */
	begin_obj_class<leitung_t>(vm, "powerline_x", "map_object_x");

	/**
	 * Checkes whether powerline (or transformer) is connected to @p pl are connected.
	 * @param pl other powerline/transformer
	 */
	register_method(vm, &leitung_is_connected, "is_connected", true);
	end_class(vm);

	/**
	 * Transformers.
	 * Sink and source can be differentiated by @ref obj_x::get_type.
	 */
	begin_obj_class<pumpe_t>(vm, "transformer_x", "powerline_x");

	/**
	 * Get factory connected to this transformer.
	 */
	register_method(vm, &transformer_get_factory, "get_factory", true);
	end_class(vm);

	/**
	 * Fields
	 */
	begin_obj_class<field_t>(vm, "field_x", "map_object_x");
	/**
	 * Fields can only be deleted if enough are present.
	 * @see factory_x::get_field_count, factory_x::get_min_field_count
	 * @return whether this one can be deleted
	 */
	register_method(vm, &field_is_deleteable, "is_deletable", true);
// 	/**
// 	 * @returns factory this field belongs to
// 	 * @see factory_x::get_field_count, factory_x::get_min_field_count
// 	 */
// 	register_method(vm, &field_t::get_factory, "get_factory");
	end_class(vm);

	/**
	 * Way-objects: overhead-wires, fences, etc. Only one such object can exist on a tile.
	 */
	begin_obj_class<wayobj_t>(vm, "wayobj_x", "map_object_x");
	/**
	 * @returns object descriptor.
	 */
	register_method(vm, &wayobj_t::get_desc, "get_desc");
	end_class(vm);
}
