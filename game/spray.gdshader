// SPDX-License-Identifier: GPL-3.0-only
// Draws the spray where waves hit rocks and steep shores. Every instance is one puff that starts at
// a place on the shore. The puffs of one spray source all start together, when a wave crest reaches
// the source's middle, so that each crest throws up one spray there.
//
// INSTANCE_CUSTOM: the source's strength from 0 to 1, a random number, and the way from the puff
// to the source's middle, across x and z.
shader_type spatial;
render_mode cull_disabled, world_vertex_coords, depth_draw_never, shadows_disabled;

#include "res://surf.gdshaderinc"
#include "res://working_colour.gdshaderinc"

// The wind that combs the spray into a veil, in metres per second, until there is weather.
uniform vec2 wind = vec2(3.0, 1.5);
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;

varying float density; // how solid the white water is, falling as it thins into a veil
varying float veil; // 0 while it bursts up as a mass of white water, 1 once the wind has combed it
varying vec2 look; // so that no two puffs look the same

void vertex()
{
	vec3 start = MODEL_MATRIX[3].xyz;
	vec2 source = start.xz + INSTANCE_CUSTOM.zw;
	float one = INSTANCE_CUSTOM.y;
	float two = fract(one * 91.7 + 0.37);
	float phase = wave_phase(source, 0.0);
	float age = fract(phase) * wave_period - two * 0.25; // a burst, not all at the same instant
	float force = wave_size(floor(phase), source) * INSTANCE_CUSTOM.x * wave_height;

	// The wave bursts up the shore as a billowing mass of white water, which swells as it rises,
	// peaks, then hangs as a veil that the wind combs away and that slowly settles.
	float up = sqrt(force) * mix(5.0, 9.0, one);
	float rising = max(up / 9.81, 0.05); // seconds to the top
	float life = rising + mix(2.0, 3.5, two);
	bool visible = age > 0.0 && age < life && force > 0.15
			&& distance(start, CAMERA_POSITION_WORLD) < 500.0;
	float climb = min(age / rising, 1.0);
	float top = up * up / 19.62;
	float settled = max(age - rising, 0.0);
	// Wide from the start, as the wave front is; it swells as it rises, and the wind stretches it.
	// No two are the same size, so that together they billow. A weak hit makes them fainter rather
	// than much smaller, or they would come apart into separate balls.
	veil = smoothstep(0.0, 1.5, settled);
	float own = mix(0.6, 1.4, fract(one * 13.7 + two * 5.3));
	float swell = sqrt(force) * own * mix(1.5, 3.2, climb) * (1.0 + 0.5 * veil);

	// It bursts out from the face of the shore, not from inside it.
	vec2 seaward = seaward_at(start.xz, 2.0);
	vec3 middle = start + vec3(seaward.x, 0.0, seaward.y) * swell * 0.6
			+ vec3(0.0, top * (1.0 - (1.0 - climb) * (1.0 - climb)) - 0.4 * settled, 0.0)
			+ vec3(wind.x, 0.0, wind.y) * settled;
	vec2 size = visible ? vec2(swell * (1.0 + 0.8 * veil), swell * (1.0 - 0.3 * veil)) : vec2(0.0);

	// A puff never goes through a static above it, such as a dock's deck: it shrinks below it.
	float ceiling = sea_at(middle.xz).r + room_at(middle.xz);
	size *= clamp((ceiling - middle.y) / max(size.y, 0.01), 0.0, 1.0);
	vec2 corner = UV * 2.0 - 1.0;
	VERTEX = middle + INV_VIEW_MATRIX[0].xyz * corner.x * size.x - INV_VIEW_MATRIX[1].xyz * corner.y * size.y;
	NORMAL = vec3(0.0, 1.0, 0.0);
	density = smoothstep(0.0, 0.1, age) * (1.0 - smoothstep(rising, life, age))
			* smoothstep(0.1, 0.8, force);
	look = vec2(one, two) * 7.0;
}

void fragment()
{
	vec2 corner = UV * 2.0 - 1.0;
	// Lumpy and dense as it bursts up; smooth and streaked along the wind as a veil.
	vec2 grain = mix(UV * 0.6, vec2(UV.x * 0.25, UV.y * 0.8), veil);
	float lumps = texture(noise, grain + look).r * 0.65 + texture(noise, UV * 1.7 - look).r * 0.35;
	float body = 1.0 - smoothstep(0.35, 1.0, length(corner));
	float cloud = smoothstep(mix(0.15, 0.35, veil), mix(0.55, 0.85, veil), lumps * 0.6 + body * 0.6);
	// The bottom of the mass is in its own shade.
	ALBEDO = working(mix(vec3(0.72, 0.78, 0.8), vec3(0.95), smoothstep(1.0, -0.5, corner.y)));
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
	// Fades out where it nears what is behind it, the rock it bursts from or the sea, so that its
	// flat shape never cuts a hard line through them.
	vec4 behind = INV_PROJECTION_MATRIX
			* vec4(SCREEN_UV * 2.0 - 1.0, texture(scene_depth, SCREEN_UV).r, 1.0);
	float gap = length(behind.xyz / behind.w) - length(VERTEX);
	ALPHA = cloud * body * density * mix(0.6, 0.35, veil) * smoothstep(0.0, 1.5, gap);}
