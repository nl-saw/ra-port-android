#include "mobile_camera.h"

#include <assert.h>
#include <math.h>

static void test_pinch_zoom_ratio_and_limits(void)
{
	assert(fabs(MobileCamera_PinchZoom(1.0f, 100.0f, 200.0f) - 2.0f) < 0.001f);
	assert(MobileCamera_PinchZoom(2.5f, 100.0f, 100.0f) == 2.5f);
	assert(MobileCamera_PinchZoom(2.5f, 100.0f, 1000.0f) == MOBILE_CAMERA_MAX_ZOOM);
	assert(MobileCamera_PinchZoom(1.2f, 100.0f, 1.0f) == MOBILE_CAMERA_MIN_ZOOM);
}

static void test_zoom_anchor_keeps_offset(void)
{
	/* A point 40 screen pixels from the centre should stay there when zoom
	** changes from 1x to 2x, which means moving the view 20 native pixels. */
	assert(fabs(MobileCamera_ZoomAnchor(40.0f, 1.0f, 2.0f) - 20.0f) < 0.001f);
	assert(fabs(MobileCamera_ZoomAnchor(-40.0f, 1.0f, 2.0f) + 20.0f) < 0.001f);
	assert(fabs(MobileCamera_ZoomAnchor(40.0f, 2.0f, 1.0f) + 20.0f) < 0.001f);
}

static void test_zoom_deadband(void)
{
	assert(MobileCamera_ZoomDeadband(1.0f, 1.005f) == 1.0f);
	assert(fabs(MobileCamera_ZoomDeadband(1.0f, 1.02f) - 1.02f) < 0.001f);
	assert(MobileCamera_ZoomDeadband(2.0f, 2.01f) == 2.0f);
	assert(fabs(MobileCamera_ZoomDeadband(2.0f, 2.05f) - 2.05f) < 0.001f);
}

static void test_edge_zones(void)
{
	assert(MobileCamera_EdgeAxis(-20.0f, 0.0f, 640.0f, 48.0f) == -1.0f);
	assert(MobileCamera_EdgeAxis(0.0f, 0.0f, 640.0f, 48.0f) == -1.0f);
	assert(MobileCamera_EdgeAxis(24.0f, 0.0f, 640.0f, 48.0f) == -0.5f);
	assert(MobileCamera_EdgeAxis(320.0f, 0.0f, 640.0f, 48.0f) == 0.0f);
	assert(MobileCamera_EdgeAxis(616.0f, 0.0f, 640.0f, 48.0f) == 0.5f);
	assert(fabs(MobileCamera_EdgeAxis(639.0f, 0.0f, 640.0f, 48.0f) - 47.0f / 48.0f) < 0.001f);
	assert(MobileCamera_EdgeAxis(640.0f, 0.0f, 640.0f, 48.0f) == 1.0f);
}

int main(void)
{
	test_pinch_zoom_ratio_and_limits();
	test_zoom_anchor_keeps_offset();
	test_zoom_deadband();
	test_edge_zones();
	return 0;
}
