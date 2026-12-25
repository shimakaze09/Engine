// Varying table the packer requires beside every manifest. The compute
// stages pass nothing; the solid-colour, words and small-triangle probes read
// a position, and the instanced one its instance stream. Only the
// small-triangle one hands its fragment stage anything, a colour.
vec4 v_color0    : COLOR0;

vec3 a_position  : POSITION;
vec4 i_data0     : TEXCOORD31;
vec4 i_data1     : TEXCOORD30;
vec4 i_data2     : TEXCOORD29;
vec4 i_data3     : TEXCOORD28;
vec4 i_data4     : TEXCOORD27;
