#ifndef MOBILE_CAMERA_H
#define MOBILE_CAMERA_H

/*
**	Shared touch-camera math. Kept independent of SDL so it can be covered by
**	the host tests.
*/
#define MOBILE_CAMERA_MIN_ZOOM 1.0f
#define MOBILE_CAMERA_MAX_ZOOM 3.0f
#define MOBILE_CAMERA_EDGE_ZONE 48.0f
#define MOBILE_CAMERA_EDGE_SPEED 300.0f
#define MOBILE_CAMERA_EDGE_DELAY_MS 150
#define MOBILE_CAMERA_ZOOM_DEADBAND 0.01f
#define MOBILE_CAMERA_PAN_FACTOR 1.3f

static inline float MobileCamera_Clamp(float value, float minimum, float maximum)
{
	if (value < minimum) return minimum;
	if (value > maximum) return maximum;
	return value;
}

static inline float MobileCamera_ClampZoom(float zoom)
{
	return MobileCamera_Clamp(zoom, MOBILE_CAMERA_MIN_ZOOM, MOBILE_CAMERA_MAX_ZOOM);
}

static inline float MobileCamera_PinchZoom(float start_zoom, float start_distance, float distance)
{
	if (start_distance < 1.0f) start_distance = 1.0f;
	if (distance < 1.0f) distance = 1.0f;
	return MobileCamera_ClampZoom(start_zoom * distance / start_distance);
}

/*
**	Camera movement that keeps the anchored screen point fixed while the
**	zoom changes. anchor is measured from the zoom centre in screen pixels;
**	the result is in native game pixels.
*/
static inline float MobileCamera_ZoomAnchor(float anchor, float previous_zoom, float next_zoom)
{
	if (previous_zoom <= 0.0f || next_zoom <= 0.0f) {
		return 0.0f;
	}
	return anchor * (1.0f / previous_zoom - 1.0f / next_zoom);
}

/*
**	Ignore small fraction-of-a-zoom changes caused by two fingers drifting
**	apart while the user is only panning. Intentional pinches still apply
**	once the difference exceeds the deadband.
*/
static inline float MobileCamera_ZoomDeadband(float current_zoom, float requested_zoom)
{
	float difference = requested_zoom - current_zoom;
	if (difference < 0.0f) {
		difference = -difference;
	}
	if (difference < current_zoom * MOBILE_CAMERA_ZOOM_DEADBAND) {
		return current_zoom;
	}
	return requested_zoom;
}

/*
**	-1..1 edge strength for one axis. Zero outside the edge zone, one at or
**	beyond the corresponding edge.
*/
static inline float MobileCamera_EdgeAxis(float position, float start, float end, float zone)
{
	if (zone <= 0.0f) {
		return 0.0f;
	}
	if (position < start + zone) {
		return -MobileCamera_Clamp((start + zone - position) / zone, 0.0f, 1.0f);
	}
	if (position > end - zone) {
		return MobileCamera_Clamp((position - (end - zone)) / zone, 0.0f, 1.0f);
	}
	return 0.0f;
}

#endif
