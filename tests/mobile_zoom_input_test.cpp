// Send SDL touch events through the same handler used by Android and iOS.
#define RA_MOBILE_TOUCH 1
#include "../PORT/MAC/src/mac_sdl_runtime.cpp"
#include <assert.h>

bool InMovie = false;
LRESULT FAR PASCAL _export Windows_Procedure(HWND, UINT, WPARAM, LPARAM) { return 0; }

/*
**	The runtime talks to the game through the mobile bridge. This test feeds
**	touch events directly, so provide a full-frame tactical viewport and
**	record camera requests instead of running the real game.
*/
static int CameraPans = 0;
static int CameraRedraws = 0;
static int TestMapX = 0;
static int TestMapY = 0;
static int TestMapW = 640;
static int TestMapH = 400;

extern "C" int RA95_GetTacticalViewport(int *x, int *y, int *w, int *h)
{
	if (x) *x = TestMapX;
	if (y) *y = TestMapY;
	if (w) *w = TestMapW;
	if (h) *h = TestMapH;
	return 1;
}

extern "C" void RA95_SetMobileTouchMode(int) {}

extern "C" void RA95_MobilePanView(float, float)
{
	CameraPans++;
}

extern "C" void RA95_MobileRequestRedraw(void)
{
	CameraRedraws++;
}

extern "C" void RA95_MobileInjectKey(unsigned int, int) {}

static void touch(Uint32 type, SDL_FingerID id, float x, float y)
{
	SDL_Event event;
	memset(&event, 0, sizeof(event));
	event.type = type;
	event.tfinger.fingerId = id;
	event.tfinger.x = x;
	event.tfinger.y = y;
	assert(SDL_PushEvent(&event) == 1);
	MacSDL_PumpEvents();
}

static int right_clicks()
{
	MSG message;
	int count = 0;
	while (PeekMessage(&message, 0, 0, 0, PM_REMOVE))
		if (message.message == WM_RBUTTONDOWN) ++count;
	return count;
}

static void pair_tap()
{
	touch(SDL_FINGERDOWN, 1, .4f, .5f);
	touch(SDL_FINGERDOWN, 2, .6f, .5f);
	touch(SDL_FINGERUP, 1, .4f, .5f);
	touch(SDL_FINGERUP, 2, .6f, .5f);
}

static void triple_tap()
{
	touch(SDL_FINGERDOWN, 1, .4f, .5f);
	touch(SDL_FINGERDOWN, 2, .5f, .5f);
	touch(SDL_FINGERDOWN, 3, .6f, .5f);
	touch(SDL_FINGERUP, 1, .4f, .5f);
	touch(SDL_FINGERUP, 2, .5f, .5f);
	touch(SDL_FINGERUP, 3, .6f, .5f);
}

/*
**	Rendering path: a zoomed tactical viewport is drawn as a GPU crop/scale
**	overlay while the sidebar/HUD outside the tactical rect stay unscaled.
**	Render into a target texture so the frame can be read back after Present.
*/
static void check_zoom_rendering()
{
	static unsigned char frame[640 * 400];
	static uint32_t readback[640 * 400];
	for (int y = 0; y < 400; ++y) {
		for (int x = 0; x < 640; ++x) {
			frame[y * 640 + x] = (unsigned char)((x * 3 + y * 5) & 0xFF);
		}
	}

	SDL_Texture *target = SDL_CreateTexture(MacRenderer, SDL_PIXELFORMAT_ARGB8888,
		SDL_TEXTUREACCESS_TARGET, 640, 400);
	assert(target != 0);
	assert(SDL_SetRenderTarget(MacRenderer, target) == 0);

	TestMapX = 0;
	TestMapY = 0;
	TestMapW = 560;
	TestMapH = 400;
	MacTacticalZoom = 2.0f;
	MacZoomOffsetX = 0.0f;
	MacZoomOffsetY = 0.0f;

	MacSDL_Present8(frame, 640, 400, 640);
	assert(SDL_RenderReadPixels(MacRenderer, 0, SDL_PIXELFORMAT_ARGB8888,
		readback, 640 * (int)sizeof(uint32_t)) == 0);
	assert(SDL_SetRenderTarget(MacRenderer, 0) == 0);

	/* The crop is (140,100)-(420,300) in the source frame. */
	uint32_t map_pixel = readback[0];
	unsigned char expected_map = frame[100 * 640 + 140];
	assert((map_pixel & 0xFF) == expected_map);
	assert(((map_pixel >> 8) & 0xFF) == expected_map);
	assert(((map_pixel >> 16) & 0xFF) == expected_map);

	/* The sidebar starts at x=560 and must still show the unscaled frame. */
	uint32_t sidebar_pixel = readback[200 * 640 + 600];
	unsigned char expected_sidebar = frame[200 * 640 + 600];
	assert((sidebar_pixel & 0xFF) == expected_sidebar);
	assert(((sidebar_pixel >> 8) & 0xFF) == expected_sidebar);

	SDL_DestroyTexture(target);
	TestMapW = 640;
	MacTacticalZoom = 1.0f;
}

/*
**	The legacy engine draws directly to the primary surface in many small
**	operations. Presents inside the refresh interval are coalesced: the newest
**	frame is kept and presented by the next pump after the interval, instead
**	of blocking on vsync for every operation (score-screen animations).
*/
static void check_present_coalescing()
{
	static unsigned char frame_a[640 * 400];
	static unsigned char frame_b[640 * 400];
	static uint32_t readback[640 * 400];
	for (int index = 0; index < 640 * 400; ++index) {
		frame_a[index] = (unsigned char)(index & 0x3F);
		frame_b[index] = (unsigned char)(0x80 | (index & 0x3F));
	}

	SDL_Texture *target = SDL_CreateTexture(MacRenderer, SDL_PIXELFORMAT_ARGB8888,
		SDL_TEXTUREACCESS_TARGET, 640, 400);
	assert(target != 0);
	assert(SDL_SetRenderTarget(MacRenderer, target) == 0);

	MacLastPresentMs = 0;
	MacPresentPending = false;
	MacSDL_Present8(frame_a, 640, 400, 640);
	assert(SDL_RenderReadPixels(MacRenderer, 0, SDL_PIXELFORMAT_ARGB8888,
		readback, 640 * (int)sizeof(uint32_t)) == 0);
	assert((readback[0] & 0xFF) == frame_a[0]);

	/* Inside the interval: newest frame kept, target not presented yet. */
	MacLastPresentMs = mac_now_ms();
	MacSDL_Present8(frame_b, 640, 400, 640);
	assert(MacPresentPending);
	assert(SDL_RenderReadPixels(MacRenderer, 0, SDL_PIXELFORMAT_ARGB8888,
		readback, 640 * (int)sizeof(uint32_t)) == 0);
	assert((readback[0] & 0xFF) == frame_a[0]);

	/* After the interval, the event pump presents the coalesced frame. */
	SDL_Delay(20);
	MacSDL_PumpEvents();
	assert(!MacPresentPending);
	assert(SDL_RenderReadPixels(MacRenderer, 0, SDL_PIXELFORMAT_ARGB8888,
		readback, 640 * (int)sizeof(uint32_t)) == 0);
	assert((readback[0] & 0xFF) == frame_b[0]);

	assert(SDL_SetRenderTarget(MacRenderer, 0) == 0);
	SDL_DestroyTexture(target);
}

/*
**	Mission/message text captured around Session.Messages.Draw() must be
**	composited over the zoomed tactical view at its original screen position
**	and size.
*/
static void check_message_overlay()
{
	static unsigned char before[640 * 400];
	static unsigned char after[640 * 400];
	static uint32_t readback[640 * 400];
	for (int y = 0; y < 400; ++y) {
		for (int x = 0; x < 640; ++x) {
			before[y * 640 + x] = (unsigned char)((x * 3 + y * 5) & 0xFF);
		}
	}
	memcpy(after, before, sizeof(before));
	for (int x = 4; x < 10; ++x) {
		after[2 * 640 + x] = 200;
		after[3 * 640 + x] = 201;
	}

	SDL_Texture *target = SDL_CreateTexture(MacRenderer, SDL_PIXELFORMAT_ARGB8888,
		SDL_TEXTUREACCESS_TARGET, 640, 400);
	assert(target != 0);
	assert(SDL_SetRenderTarget(MacRenderer, target) == 0);

	TestMapX = 0;
	TestMapY = 0;
	TestMapW = 640;
	TestMapH = 400;
	MacTacticalZoom = 2.0f;
	MacZoomOffsetX = 0.0f;
	MacZoomOffsetY = 0.0f;

	RA95_MobileMessageOverlayBegin(before, 640, 400, 640);
	RA95_MobileMessageOverlayEnd(after, 640, 400, 640);
	assert(MacOverlayActive);
	/* The tactical page is restored so the original text is only in the overlay. */
	assert(after[2 * 640 + 4] == before[2 * 640 + 4]);
	assert(after[3 * 640 + 4] == before[3 * 640 + 4]);

	MacLastPresentMs = 0;
	MacSDL_Present8(after, 640, 400, 640);
	assert(SDL_RenderReadPixels(MacRenderer, 0, SDL_PIXELFORMAT_ARGB8888,
		readback, 640 * (int)sizeof(uint32_t)) == 0);

	/* The message pixels stay at their original position, unscaled. */
	assert((readback[2 * 640 + 4] & 0xFF) == 200);
	assert((readback[3 * 640 + 4] & 0xFF) == 201);

	/* Away from the overlay the view is still the zoomed crop. */
	unsigned char expected_zoomed = after[150 * 640 + 210];
	assert((readback[100 * 640 + 100] & 0xFF) == expected_zoomed);

	/* At zoom 1 the overlay is still the only copy of the message text. */
	MacTacticalZoom = 1.0f;
	MacLastPresentMs = 0;
	MacSDL_Present8(after, 640, 400, 640);
	assert(SDL_RenderReadPixels(MacRenderer, 0, SDL_PIXELFORMAT_ARGB8888,
		readback, 640 * (int)sizeof(uint32_t)) == 0);
	assert((readback[2 * 640 + 4] & 0xFF) == 200);
	assert((readback[3 * 640 + 4] & 0xFF) == 201);
	assert((readback[100 * 640 + 100] & 0xFF) == after[100 * 640 + 100]);

	/* An empty message draw clears the overlay. */
	RA95_MobileMessageOverlayBegin(after, 640, 400, 640);
	RA95_MobileMessageOverlayEnd(after, 640, 400, 640);
	assert(!MacOverlayActive);

	assert(SDL_SetRenderTarget(MacRenderer, 0) == 0);
	SDL_DestroyTexture(target);
	MacTacticalZoom = 1.0f;
}

/*
**	Mouse motion posts one WM_MOUSEMOVE at a time; the newest position lives
**	in MacMousePoint for GetCursorPos(), so a fast mouse cannot fill the queue.
*/
static void check_mouse_motion_queue()
{
	SDL_Event event;
	MSG message;
	while (mac_pop_message(&message, true)) {}

	for (int index = 0; index < 100; ++index) {
		memset(&event, 0, sizeof(event));
		event.type = SDL_MOUSEMOTION;
		event.motion.x = 100 + index;
		event.motion.y = 200;
		assert(SDL_PushEvent(&event) == 1);
	}
	MacSDL_PumpEvents();
	assert(MacMousePoint.x == 199);
	assert(MacMousePoint.y == 200);

	int motion_messages = 0;
	while (mac_pop_message(&message, true)) {
		if (message.message == WM_MOUSEMOVE) {
			motion_messages++;
		}
	}
	assert(motion_messages == 1);

	memset(&event, 0, sizeof(event));
	event.type = SDL_MOUSEMOTION;
	event.motion.x = 300;
	event.motion.y = 150;
	assert(SDL_PushEvent(&event) == 1);
	MacSDL_PumpEvents();
	motion_messages = 0;
	while (mac_pop_message(&message, true)) {
		if (message.message == WM_MOUSEMOVE) {
			motion_messages++;
		}
	}
	assert(motion_messages == 1);
}

int main()
{
	SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
	SDL_setenv("RA_FULLSCREEN", "0", 1);
	SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "software", SDL_HINT_OVERRIDE);
	assert(MacSDL_SetMode(640, 400));
	check_mouse_motion_queue();
	touch(SDL_FINGERDOWN, 1, .4f, .5f);
	touch(SDL_FINGERDOWN, 2, .6f, .5f);
	touch(SDL_FINGERMOTION, 1, .3f, .5f);
	touch(SDL_FINGERMOTION, 2, .7f, .5f);
	touch(SDL_FINGERUP, 1, .3f, .5f);
	touch(SDL_FINGERUP, 2, .7f, .5f);
	assert(MacTacticalZoom > 1.9f && MacTacticalZoom < 2.1f);
	assert(right_clicks() == 0);

	/* A quick two-finger tap is a plain move; it does not reset the zoom. */
	pair_tap();
	assert(MacTacticalZoom > 1.9f);
	assert(MacSDL_ConsumeMobilePlainMove() == 1);
	assert(right_clicks() == 0);
	pair_tap();
	assert(MacTacticalZoom > 1.9f);
	assert(MacSDL_ConsumeMobilePlainMove() == 1);
	assert(right_clicks() == 0);

	/* A quick three-finger tap shows the whole frame again. */
	triple_tap();
	assert(MacTacticalZoom == 1.0f);
	assert(MacSDL_ConsumeMobilePlainMove() == 0);

	/* Long press remains the right-click/deselect gesture. */
	touch(SDL_FINGERDOWN, 7, .5f, .5f);
	SDL_Delay(700);
	MacSDL_PumpEvents();
	assert(right_clicks() == 1);
	touch(SDL_FINGERUP, 7, .5f, .5f);
	(void)CameraPans;
	(void)CameraRedraws;
	check_zoom_rendering();
	check_present_coalescing();
	check_message_overlay();
	MacSDL_Shutdown();
	return 0;
}
