# SPDX-License-Identifier: GPL-3.0-only
# One node per ground material. Distances are in metres on Godot's x,z plane.
extends Node

@export var ground: ShaderMaterial

const WIDTH := 512
const DENSITY := 32.0
const DURATION := 15.0
const INTERVAL := 0.12

class Stride:
	var last: Vector2
	var remaining := INTERVAL
	var count := 0

class Impression:
	var place: Vector2
	var axis: Vector2
	var born: float

var _paths: Dictionary[int, Stride] = {}
var _trail: Array[Impression] = []
var _clock := 0.0
var _map := Image.create(WIDTH, WIDTH, false, Image.FORMAT_R8)
var _texture := ImageTexture.create_from_image(_map)


# Call every frame, even when empty. Omit anyone off the ground.
func advance(delta: float, centre: Vector3, grounded: Dictionary) -> void:
	_clock += delta
	var focus := Vector2(centre.x, centre.z)
	var active: Dictionary[int, Stride] = {}
	for id in grounded:
		var feet: Vector3 = grounded[id]
		var point := Vector2(feet.x, feet.z)
		if not feet.is_finite() or point.distance_to(focus) > 8.0:
			continue
		var path: Stride = _paths.get(id)
		if path == null or path.last.distance_to(point) > 2.0:
			path = Stride.new()
		else:
			_follow(path, point)
		path.last = point
		active[id] = path
	_paths = active

	if _trail.is_empty():
		return
	while not _trail.is_empty() and _clock - _trail.front().born >= DURATION:
		_trail.pop_front()
	if _trail.is_empty():
		_disable()
		return

	# Move by whole texels so a stationary footprint stays still.
	var corner := (focus * DENSITY).floor() - Vector2.ONE * (WIDTH / 2)
	var pixels := PackedByteArray()
	pixels.resize(WIDTH * WIDTH)
	for impression in _trail:
		_stamp(pixels, impression, impression.place * DENSITY - corner)
	_map.set_data(WIDTH, WIDTH, false, Image.FORMAT_R8, pixels)
	_texture.update(_map)
	ground.set_shader_parameter("track_map", _texture)
	ground.set_shader_parameter("track_corner", corner / DENSITY)
	ground.set_shader_parameter("track_width", WIDTH / DENSITY)


func _disable() -> void:
	if ground:
		ground.set_shader_parameter("track_width", 0.0)
		ground.set_shader_parameter("track_map", null)


func _exit_tree() -> void:
	_disable()


# Carry the unused part of a step around corners.
func _follow(path: Stride, point: Vector2) -> void:
	var length := path.last.distance_to(point)
	var heading := path.last.direction_to(point)
	while path.remaining <= length:
		var contact := path.last + heading * path.remaining
		_record(contact, Vector2.ZERO)
		path.count += 1
		if path.count % 5 == 0:
			var side := 0.105 if path.count % 10 == 0 else -0.105
			_record(contact + heading.orthogonal() * side, heading)
		path.remaining += INTERVAL
	path.remaining -= length


func _record(place: Vector2, axis: Vector2) -> void:
	var impression := Impression.new()
	impression.place = place
	impression.axis = axis
	impression.born = _clock
	_trail.append(impression)
	if _trail.size() > 1024:
		_trail.pop_front()


# A shallow furrow between steps. Each sole is two ellipses, wider at the toes.
func _stamp(pixels: PackedByteArray, impression: Impression, at: Vector2) -> void:
	var peak := 255.0 * smoothstep(0.0, DURATION, DURATION - (_clock - impression.born))
	var axis := impression.axis
	var cell := Vector2i(at.floor())
	for row in range(maxi(0, cell.y - 8), mini(WIDTH, cell.y + 9)):
		for column in range(maxi(0, cell.x - 8), mini(WIDTH, cell.x + 9)):
			var offset := Vector2(column, row) + Vector2(0.5, 0.5) - at
			var depth := 0.22 * (1.0 - offset.length_squared() / 64.0)
			if axis != Vector2.ZERO:
				var local := Vector2(offset.dot(axis.orthogonal()), offset.dot(axis))
				var front := (local - Vector2(0, 2)) / Vector2(2.45, 3.32)
				var back := (local + Vector2(0, 3.5)) / Vector2(2, 1.87)
				var radius := minf(front.length_squared(), back.length_squared())
				depth = 1.0 - smoothstep(0.55, 1.6, radius)
			var index := row * WIDTH + column
			pixels[index] = maxi(pixels[index], roundi(peak * depth))
