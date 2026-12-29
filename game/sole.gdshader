// SPDX-License-Identifier: GPL-3.0-only
// Red is pressed snow, green is the lip just outside the sole.
shader_type spatial;
render_mode unshaded, fog_disabled;

uniform vec4 shapes[128];
uniform float now;
uniform float lifetime;

varying flat vec3 sole;
varying vec2 local;

void vertex()
{
	float age = now - INSTANCE_CUSTOM.r;
	sole = INSTANCE_CUSTOM.gba;
	sole.x *= 1.0 - smoothstep(0.0, lifetime, age);
	local = VERTEX.xy * 32.0;
	if (sole.z < 0.0)
		local.x = -local.x;
	if (age >= lifetime)
		VERTEX.xy = vec2(0.0);
}

void fragment()
{
	float dent;
	float rim = 0.0;
	if (sole.z == 0.0) {
		// Shallow furrow between boots.
		dent = max(0.0, 1.0 - dot(local, local) / 64.0);
	} else {
		float radius = 4.0;
		int first = int(sole.y);
		for (int i = first; i < first + int(abs(sole.z)); ++i) {
			vec4 part = shapes[i];
			vec2 offset = (local - part.xy) / part.zw;
			vec2 squared = offset * offset;
			float distance2 = part.w < 0.0 ? max(squared.x, squared.y) : squared.x + squared.y;
			radius = min(radius, distance2);
		}
		if (first != 0) {
			vec2 cell = floor(local * 3.0);
			float grain = fract(sin(dot(cell, vec2(12.9898, 78.233))) * 43758.5453);
			radius += (grain - 0.5) * 0.28;
			rim = smoothstep(1.1, 1.6, radius) * (1.0 - smoothstep(1.6, 2.2, radius));
		}
		dent = 1.0 - smoothstep(0.55, 1.6, radius);
	}
	ALBEDO = vec3(dent, rim * 0.23, 0.0) * sole.x;
	DEPTH = (dent + rim * 0.001) * sole.x;
}
