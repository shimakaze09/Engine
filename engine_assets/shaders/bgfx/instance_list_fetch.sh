// A draw stage's view of a GPU instance set (renderer/src/instance_cull.h):
// instance i of the draw is the set's instance the view's list names at
// slot i, read from the set's Instances buffer (render_device.h's
// kInstanceElements vec4s each: the model's columns, then the instance's
// parameters). Units 14 and 15 sit above every sampler the G-buffer and
// shadow programs using it bind; a forward program, whose image-based light
// samples from those, defines INSTANCE_LIST_FORWARD_UNITS for units 5 and
// 6, which only the deferred lighting samples from (texture_units.h). The
// units are written out in each branch because the HLSL binding pastes
// the register token.

#include "instance_list.sh"

#ifdef INSTANCE_LIST_FORWARD_UNITS
BUFFER_RO(u_listedInstances, vec4, 5);
BUFFER_RO(u_listedWords, uint, 6);
#else
BUFFER_RO(u_listedInstances, vec4, 14);
BUFFER_RO(u_listedWords, uint, 15);
#endif

uniform vec4 u_instanceList;

/// The set's index of the draw's instance `instance` (gl_InstanceID).
uint listed_instance(uint instance)
{
	return u_listedWords[instance_list_base(u_instanceList) + instance];
}

/// Element `element` of set instance `index`: 0 to 3 the model's
/// columns, 4 the parameters (.x the foliage phase).
vec4 listed_instance_column(uint index, uint element)
{
	return u_listedInstances[index * 5u + element];
}

mat4 listed_instance_model(uint index)
{
	return mtxFromCols(listed_instance_column(index, 0u),
	                   listed_instance_column(index, 1u),
	                   listed_instance_column(index, 2u),
	                   listed_instance_column(index, 3u));
}
