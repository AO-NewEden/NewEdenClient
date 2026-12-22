// SPDX-License-Identifier: GPL-3.0-only
// Draws what a hot spot in lava throws up when it bursts: a flame, drops of lava, and smoke that the
// flame lights. Every instance is one of these, and stands at its vent. Where a fall runs into a
// pool, they never stop.
//
// INSTANCE_CUSTOM: 0 for smoke, 1 for a flame and 2 for a drop; a random number; the vent's chance,
// which times its bursts, or below zero at the foot of a fall; and its radius.
shader_type spatial;
render_mode cull_disabled, world_vertex_coords, depth_draw_never, shadows_disabled, unshaded;

#include "res://lava_vents.gdshaderinc"
#include "res://working_colour.gdshaderinc"

uniform sampler2D lava_noise : filter_linear_mipmap, repeat_enable;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform vec2 wind = vec2(0.7, 0.35); // metres a second
uniform float farthest = 500.0; // metres

varying flat int kind;
varying float shown; // how much of it is left, from 1 to 0
varying float age; // of a drop or a puff, from 0 to 1
varying vec2 look; // so that no two are the same

void vertex()
{
	vec3 vent = MODEL_MATRIX[3].xyz;
	kind = int(INSTANCE_CUSTOM.x + 0.5);
	float one = INSTANCE_CUSTOM.y;
	float two = fract(one * 91.7 + 0.37);
	float three = fract(one * 47.3 + 0.71);
	float radius = INSTANCE_CUSTOM.w;
	bool always = INSTANCE_CUSTOM.z < 0.0;
	vec2 burst = always ? vec2(0.0, 0.7) : burst_of(INSTANCE_CUSTOM.z, TIME);
	float since = burst.x;
	float force = burst.y;
	float turn = one * 6.2832;
	vec3 aside = vec3(cos(turn), 0.0, sin(turn));
	vec2 corner = UV * 2.0 - 1.0;
	look = vec2(one, two) * 7.0;
	shown = 0.0;
	age = 0.0;

	vec3 right = INV_VIEW_MATRIX[0].xyz;
	vec3 up = INV_VIEW_MATRIX[1].xyz;
	vec3 middle = vent;
	vec2 size = vec2(0.0);

	if (kind == 1) {
		// It shoots up, flares a few times, and sinks back.
		float life = BURST_LENGTH * mix(0.7, 1.0, two);
		float part = clamp(since / life, 0.0, 1.0);
		float rise = smoothstep(0.0, 0.12, part) * (1.0 - smoothstep(0.55, 1.0, part));
		float flare = 0.8 + 0.2 * sin(since * mix(7.0, 11.0, two) + turn);
		float tall = radius * mix(1.7, 3.6, three) * force * rise * flare;
		right = normalize(vec3(right.x, 0.0, right.z));
		up = vec3(0.0, 1.0, 0.0);
		size = vec2(radius * mix(0.5, 0.85, two) * mix(0.6, 1.0, rise), tall * 0.5);
		middle += aside * radius * 0.4 * two + up * (size.y * 0.94);
		shown = rise * step(0.01, since);
	} else if (kind == 2) {
		// Thrown out of the spot, and falling back into the lava.
		float began = since - fract(one * 13.7) * 1.8;
		vec3 speed = aside * mix(0.4, 4.0, two) + vec3(0.0, mix(4.0, 11.5, three) * sqrt(force), 0.0);
		if (always)
			speed *= vec3(0.9, 0.7, 0.9);
		float life = 2.0 * speed.y / 9.81;
		if (always) { // one after another
			float round_length = life + mix(0.1, 1.6, three);
			began = fract(TIME / round_length + two) * round_length;
		}
		age = clamp(began / life, 0.0, 1.0);
		middle += aside * radius * 0.3 + speed * began - vec3(0.0, 4.905 * began * began, 0.0);
		// Drawn out along the way it flies.
		vec3 now = speed - vec3(0.0, 9.81 * began, 0.0);
		vec3 flat_way = now - INV_VIEW_MATRIX[2].xyz * dot(now, INV_VIEW_MATRIX[2].xyz);
		up = length(flat_way) > 0.2 ? normalize(flat_way) : up;
		right = normalize(cross(up, INV_VIEW_MATRIX[2].xyz));
		// Most are sparks, a few are gobs. A splash throws up more gobs.
		float width = mix(0.035, 0.24, pow(fract(one * 29.3), always ? 2.5 : 5.0))
				* mix(0.7, 1.2, force);
		size = vec2(width, width * (1.0 + length(flat_way) * 0.22));
		shown = step(0.0, began) * step(began, life);
	} else {
		// It billows up around the flame, puff after puff, and drifts off.
		float began = since - 0.1 - three * 2.2;
		float life = mix(3.0, 6.5, two);
		if (always)
			began = fract(TIME / life + one) * life;
		age = clamp(began / life, 0.0, 1.0);
		float climb = began * mix(0.9, 2.9, fract(one * 13.7));
		middle += aside * radius * mix(0.3, 1.0, two) * (1.0 + age)
				+ vec3(0.0, radius * mix(0.3, 1.3, fract(two * 7.9)) + climb, 0.0)
				+ vec3(wind.x, 0.0, wind.y) * began * mix(0.4, 1.8, fract(two * 3.3));
		size = vec2(radius * mix(0.7, 2.1, sqrt(age)) * mix(0.7, 1.3, fract(three * 5.1))
				* mix(0.7, 1.0, force));
		shown = step(0.0, began) * smoothstep(0.0, 0.08, age) * (1.0 - smoothstep(0.3, 1.0, age));
		if (always) { // one soft bank that rolls up the fall, instead of puffs beside it
			middle -= aside * radius * mix(0.3, 1.0, two) * (1.0 + age) * 0.7;
			size *= 1.7;
			shown *= 0.55 * smoothstep(0.0, 0.25, age);
		}
	}
	if (force <= 0.0 || shown <= 0.0 || distance(vent, CAMERA_POSITION_WORLD) > farthest) {
		size = vec2(0.0);
		shown = 0.0;
	}
	VERTEX = middle + right * corner.x * size.x - up * corner.y * size.y;
	NORMAL = vec3(0.0, 1.0, 0.0);
}

void fragment()
{
	vec2 corner = UV * 2.0 - 1.0;
	if (kind == 1) {
		float high = 1.0 - UV.y;
		// Tongues that lick upwards, and whip about more towards the top.
		float sway = texture(lava_noise, vec2(look.x, high * 0.16 - TIME * 0.42) + look).r - 0.5;
		float torn = texture(lava_noise, vec2(corner.x * 0.16, high * 0.3 - TIME * 0.75) + look).r;
		float licks = texture(lava_noise, vec2(corner.x * 0.4, high * 0.5 - TIME * 1.15) - look).r;
		float across = abs(corner.x + sway * 1.5 * high);
		float width = mix(0.72, 0.1, pow(high, 0.8)) + 0.12;
		float body = 1.0 - across / width;
		float fire = body * 0.9 + (torn - 0.5) * 1.3 + (licks - 0.5) * 0.7 - high * high * 0.5;
		// Its foot is torn too, and narrows, or it would stand on a straight line.
		fire -= smoothstep(0.16, 0.0, high - (torn - 0.5) * 0.2 - abs(corner.x) * 0.12) * 1.1;
		vec3 colour = mix(vec3(1.0, 0.13, 0.005), vec3(1.2, 0.62, 0.02), smoothstep(0.05, 0.4, fire));
		ALBEDO = mix(colour, vec3(1.5, 1.35, 0.6), smoothstep(0.45, 0.95, fire));
		ALPHA = smoothstep(0.0, 0.22, fire) * smoothstep(1.0, 0.8, abs(corner.x))
				* smoothstep(0.0, 0.25, shown);
	} else if (kind == 2) {
		float edge = length(corner) + (texture(lava_noise, UV * 0.12 + look).r - 0.5) * 0.6;
		ALBEDO = mix(vec3(1.3, 0.9, 0.12), vec3(1.0, 0.1, 0.005), smoothstep(0.1, 0.8, age + edge * 0.25));
		ALPHA = smoothstep(1.0, 0.7, edge) * shown;
	} else {
		float lumps = texture(lava_noise, UV * 0.3 + look - vec2(0.0, TIME * 0.02)).r * 0.6
				+ texture(lava_noise, UV * 0.8 - look).r * 0.4;
		float body = 1.0 - smoothstep(0.1, 1.0, length(corner));
		// The lumps eat into its edge, so that it never looks round.
		float cloud = smoothstep(0.0, 0.55, body * 1.3 - (1.0 - lumps) * 1.15);
		// Lit from below while it is young, then grey.
		float lit = (1.0 - smoothstep(0.05, 0.55, age)) * mix(0.7, 1.0, UV.y);
		ALBEDO = mix(vec3(0.15, 0.13, 0.13), vec3(1.0, 0.16, 0.035), lit) * mix(0.6, 1.3, lumps);
		vec4 behind = INV_PROJECTION_MATRIX
				* vec4(SCREEN_UV * 2.0 - 1.0, texture(scene_depth, SCREEN_UV).r, 1.0);
		float gap = length(behind.xyz / behind.w) - length(VERTEX);
		ALPHA = cloud * shown * 0.6 * smoothstep(0.0, 1.5, gap);
	}
	ALBEDO = working(ALBEDO);
}
