// Varying table the packer requires beside every manifest. The compute
// stages pass nothing; the solid-colour and words probes read a position,
// and the instanced one its instance stream, and hand their fragment stage
// no varyings.
vec3 a_position  : POSITION;
vec4 i_data0     : TEXCOORD31;
vec4 i_data1     : TEXCOORD30;
vec4 i_data2     : TEXCOORD29;
vec4 i_data3     : TEXCOORD28;
vec4 i_data4     : TEXCOORD27;
