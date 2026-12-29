# SPDX-License-Identifier: GPL-3.0-only
# One node per ground material. Distances are in metres on Godot's x,z plane.
extends Node

@export var ground: ShaderMaterial
@export_range(1, 64) var radius := 8.0
@export_range(64, 4096) var resolution := 512
@export_range(0.1, 120) var lifetime := 15.0

# Each group lands together. Offsets are right and forward from the body.
const WALK := [[Vector2(0.105, 0)], [Vector2(-0.105, 0)]]
const TROT := [
	[Vector2(0.21, 0.46), Vector2(-0.21, -0.46)],
	[Vector2(-0.21, 0.46), Vector2(0.21, -0.46)],
]
const SCURRY := [
	[Vector2(0.08, 0.19), Vector2(-0.08, -0.19)],
	[Vector2(-0.08, 0.19), Vector2(0.08, -0.19)],
]
const TRIPOD := [
	[Vector2(0.24, 0.25), Vector2(-0.31, 0), Vector2(0.24, -0.25)],
	[Vector2(-0.24, 0.25), Vector2(0.31, 0), Vector2(-0.24, -0.25)],
]
const SPIDER := [
	[Vector2(0.51, 0.63), Vector2(-0.77, 0.23), Vector2(0.72, -0.23), Vector2(-0.46, -0.63)],
	[Vector2(-0.51, 0.63), Vector2(0.77, 0.23), Vector2(-0.72, -0.23), Vector2(0.46, -0.63)],
]
const CENTRE := [[Vector2.ZERO]]

# Distance between groups, depth, sole size and ellipses (centre and radii
# in 1/32 metre units). Draw the right foot with toes up. Mirror for the left.
# A negative last radius squares the corners for machinery.
const KINDS := {
	"boot": {gait=WALK, step=0.6, depth=1.0, size=1.0, sole=[
		Vector4(0, 2, 2.45, 3.32), Vector4(0, -3.5, 2, 1.87)]},
	"slim": {gait=[[Vector2(0.07, 0)], [Vector2(-0.07, 0)]], step=0.52, depth=0.92, size=0.92, sole=[
		Vector4(0, 1.3, 1.75, 2.5), Vector4(-0.25, 3.3, 1.05, 1.9), Vector4(0.15, -3.9, 0.95, 1.05)]},
	"bare": {gait=WALK, step=0.54, depth=0.81, size=0.95, sole=[
		Vector4(0, 1.4, 2.5, 1.8), Vector4(0.8, -1, 1.25, 2.45), Vector4(0, -3.6, 1.7, 1.8),
		Vector4(-1.85, 4.45, 0.87, 1.07), Vector4(-0.26, 4.5, 0.56, 0.83),
		Vector4(1, 4.2, 0.49, 0.73), Vector4(2.1, 3.7, 0.43, 0.6), Vector4(2.91, 3, 0.37, 0.49)]},
	"paw": {gait=TROT, step=0.44, depth=0.76, size=0.79, sole=[
		Vector4(0, -1.4, 2.5, 2), Vector4(-1.8, -2.35, 1.35, 1.21), Vector4(1.8, -2.35, 1.35, 1.21),
		Vector4(-3.35, 0.94, 1, 1.39), Vector4(-1.22, 2.9, 1, 1.53),
		Vector4(1.22, 2.9, 1, 1.53), Vector4(3.35, 0.94, 1, 1.39)]},
	"claw": {gait=WALK, step=0.39, depth=0.69, size=0.87, sole=[
		Vector4(0, -1, 1.52, 1.4), Vector4(0, 2.3, 0.74, 3.46), Vector4(-0.49, -3, 0.57, 2.3),
		Vector4(-1.7, 0.15, 1.03, 1.49), Vector4(-3, 1.8, 0.71, 1.64),
		Vector4(1.7, 0.15, 1.03, 1.49), Vector4(3, 1.8, 0.71, 1.64)]},
	"hoof": {gait=TROT, step=0.51, depth=1.0, size=0.88, sole=[
		Vector4(-1.85, -0.6, 1.54, 3.45), Vector4(1.85, -0.6, 1.54, 3.45),
		Vector4(-1.46, 2, 1, 2.4), Vector4(1.46, 2, 1, 2.4)]},
	"pad": {gait=TROT, step=0.46, depth=0.94, size=1.19, sole=[Vector4(0, 0, 4.7, 4.7)]},
	"rodent": {gait=SCURRY, step=0.23, depth=0.48, size=0.48, sole=[
		Vector4(0, -1.8, 1.5, 2.9), Vector4(-2, 1.6, 0.65, 1.67),
		Vector4(-0.59, 2.76, 0.55, 2.14), Vector4(0.82, 2.6, 0.55, 1.94), Vector4(2.18, 1.4, 0.58, 1.45)]},
	"insect": {gait=TRIPOD, step=0.34, depth=0.6, size=0.53, sole=[
		Vector4(0, -0.6, 1.5, 2.8), Vector4(-1, 2.61, 0.64, 1.6), Vector4(1, 2.61, 0.64, 1.6)]},
	"spider": {gait=SPIDER, step=0.72, depth=0.91, size=0.9, sole=[
		Vector4(0, -1, 1.66, 2.57), Vector4(0.57, 1.73, 0.92, 2.62)]},
	"drag": {gait=CENTRE, step=0.1, depth=0.64, size=1.26, sole=[Vector4(0, 0, 3.4, 5.6)]},
	"tread": {gait=CENTRE, step=0.115, depth=0.95, size=1.1, sole=[
		Vector4(-2.6, 0.6, 2.32, -1.1), Vector4(2.6, -0.6, 2.32, -1.1)]},
	"mech": {gait=[[Vector2(0.32, 0)], [Vector2(-0.32, 0)]], step=0.74, depth=1.0, size=1.52, sole=[
		Vector4(0, 3.7, 5.2, -1.38), Vector4(0, 0, 5.2, -1.38), Vector4(0, -3.7, 5.2, -1.38)]},
}

const LIMIT := 16384

class Stride:
	var last: Vector2
	var remaining: float
	var count := 0
	var furrows := 0
	var kind: String
	var size: float

var _paths: Dictionary[int, Stride] = {}
var _clock := 0.0
var _latest := -INF
var _next := 0
var _view: SubViewport
var _camera: Camera3D
var _prints := MultiMesh.new()
var _paint := ShaderMaterial.new()
var _starts: Dictionary[String, int] = {}


# Call every frame, even when empty. Omit anyone off the ground.
# Give each id a Vector3 or {position, kind, scale, contacts}. Supply contacts
# only for real steps: an array of new {position, direction, left} landings.
func advance(delta: float, centre: Vector3, grounded: Dictionary) -> void:
	_clock += delta
	var focus := Vector2(centre.x, centre.z)
	var active: Dictionary[int, Stride] = {}
	for id in grounded:
		var walker = grounded[id]
		var simple: bool = walker is Vector3
		var feet: Vector3 = walker if simple else walker.position
		var point := Vector2(feet.x, feet.z)
		if not feet.is_finite() or point.distance_to(focus) > radius:
			continue
		var kind: String = "boot" if simple else walker.get("kind", "boot")
		var size: float = 1.0 if simple else walker.get("scale", 1.0)
		if kind == "none" or not KINDS.has(kind) or not is_finite(size) or size <= 0.0:
			continue
		size = clampf(size, 0.1, 10.0)
		var foot: Dictionary = KINDS[kind]
		if not simple and walker.has("contacts"):
			for hit in walker.contacts:
				var at := Vector2(hit.position.x, hit.position.z)
				var axis := Vector2(hit.direction.x, hit.direction.z)
				if at.is_finite() and axis.is_finite() and not axis.is_zero_approx():
					_record(at, axis.normalized(), kind, size, hit.get("left", false))
			continue
		var path: Stride = _paths.get(id)
		if path == null or path.kind != kind or path.size != size or path.last.distance_to(point) > 2.0:
			path = Stride.new()
			path.kind = kind
			path.size = size
			path.remaining = _interval(foot, path)
		else:
			_follow(path, point, foot)
		path.last = point
		active[id] = path
	_paths = active

	if _view == null:
		return
	if _clock - _latest >= lifetime:
		if _prints.visible_instance_count:
			_disable()
		return

	# Move by whole texels so a stationary footprint stays still.
	var width := radius * 2.0
	var pixel := width / resolution
	var middle := (focus / pixel).floor() * pixel
	_camera.position = Vector3(middle.x, -middle.y, 1)
	_camera.size = width
	_view.size = Vector2i(resolution, resolution)
	_paint.set_shader_parameter("now", _clock)
	_paint.set_shader_parameter("lifetime", lifetime)
	ground.set_shader_parameter("track_corner", middle - Vector2.ONE * radius)
	ground.set_shader_parameter("track_width", width)
	ground.set_shader_parameter("track_map", _view.get_texture())


func _disable() -> void:
	if _view:
		_view.render_target_update_mode = SubViewport.UPDATE_DISABLED
		_prints.visible_instance_count = 0
		_next = 0
		_latest = -INF
	if ground:
		ground.set_shader_parameter("track_width", 0.0)
		ground.set_shader_parameter("track_map", null)


func _exit_tree() -> void:
	_disable()


func _interval(foot: Dictionary, path: Stride) -> float:
	return foot.step * path.size / (5 if path.kind == "boot" else 1)


# Carry the unused part of a step around corners.
func _follow(path: Stride, point: Vector2, foot: Dictionary) -> void:
	var length := path.last.distance_to(point)
	var heading := path.last.direction_to(point)
	while path.remaining <= length:
		var contact := path.last + heading * path.remaining
		path.remaining += _interval(foot, path)
		if path.kind == "boot":
			_record(contact, heading, "", path.size, false)
			path.furrows += 1
			if path.furrows % 5:
				continue
		for offset: Vector2 in foot.gait[path.count % foot.gait.size()]:
			var shift := heading * offset.y - heading.orthogonal() * offset.x
			_record(contact + shift * path.size, heading, path.kind, path.size, offset.x < 0)
		path.count += 1
	path.remaining -= length


# A ring of quads. Only new impressions cross to the renderer.
func _record(at: Vector2, axis: Vector2, kind: String, size: float, left: bool) -> void:
	if not _view:
		_prepare()
	# Birth time, depth, first ellipse and signed number of ellipses.
	var data := Color(_clock, 0.22, 0, 0)
	if kind != "":
		var foot: Dictionary = KINDS[kind]
		size *= foot.size
		data.g = foot.depth
		data.b = _starts[kind]
		data.a = foot.sole.size() * (-1 if left else 1)
	var forward := Vector3(axis.x, -axis.y, 0)
	var basis := Basis(forward.cross(Vector3.BACK) * size, forward * size, Vector3.BACK)
	_prints.set_instance_transform(_next, Transform3D(basis, Vector3(at.x, -at.y, 0)))
	_prints.set_instance_custom_data(_next, data)
	_next = (_next + 1) % LIMIT
	if _prints.visible_instance_count < LIMIT:
		_prints.visible_instance_count += 1
	_view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	_latest = _clock


# Use the depth buffer to keep the deepest impression where prints overlap.
func _prepare() -> void:
	_view = SubViewport.new()
	_view.world_3d = World3D.new()
	_view.transparent_bg = true
	add_child(_view)
	_camera = Camera3D.new()
	_camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	_view.add_child(_camera)
	var shapes := PackedVector4Array()
	for kind in KINDS:
		_starts[kind] = shapes.size()
		shapes.append_array(PackedVector4Array(KINDS[kind].sole))
	assert(shapes.size() <= 128)
	shapes.resize(128)
	_paint.shader = preload("res://sole.gdshader")
	_paint.set_shader_parameter("shapes", shapes)
	var quad := QuadMesh.new()
	quad.size = Vector2.ONE * 0.625
	quad.material = _paint
	_prints.transform_format = MultiMesh.TRANSFORM_3D
	_prints.use_custom_data = true
	_prints.mesh = quad
	_prints.instance_count = LIMIT
	_prints.visible_instance_count = 0
	var batch := MultiMeshInstance3D.new()
	batch.multimesh = _prints
	batch.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_view.add_child(batch)
