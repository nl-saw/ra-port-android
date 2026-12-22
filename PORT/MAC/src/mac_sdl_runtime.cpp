#include "mac_sdl.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../include/mac_sdl_runtime.h"
#include "mobile_camera.h"
#include "mobile_key_message.h"
#include "mobile_pan.h"
#include "mobile_touch_gesture.h"
#include "mobile_zoom.h"
#include "ra_mobile_bridge.h"
#include "ra_aspect_viewport.h"
#include <mmsystem.h>

static SDL_Window *MacWindow = 0;
static SDL_Renderer *MacRenderer = 0;
static SDL_Texture *MacTexture = 0;
static uint32_t *MacFrame = 0;
static int MacFramePixels = 0;
static unsigned char *MacUploadedFrame = 0;
static size_t MacUploadedFrameBytes = 0;
static int MacUploadedFrameWidth = 0;
static int MacUploadedFrameHeight = 0;
static int MacUploadedFramePitch = 0;
static bool MacUploadedFrameValid = false;
static int MacWidth = 0;
static int MacHeight = 0;
static bool MacSDLReady = false;
static bool MacQuitRequested = false;
static bool MacFullscreen = false;
static bool MacPresenting = false;
static bool MacInTimerPump = false;
static bool MacPresentPending = false;
static unsigned char *MacPendingFrame = 0;
static size_t MacPendingFrameBytes = 0;
static int MacPendingWidth = 0;
static int MacPendingHeight = 0;
static int MacPendingPitch = 0;
static DWORD MacLastPresentMs = 0;
#define MAC_PRESENT_MIN_INTERVAL_MS 15
static void mac_flush_pending_present(void);

/*
**	Message/reminder overlay: the game reports the tactical page just before
**	and just after drawing Session.Messages. The changed pixels form a
**	transparent 8-bit text layer that is drawn on top of the zoomed tactical
**	view, so reminders stay at the top-left in their original size.
*/
static unsigned char *MacOverlaySnapshot = 0;
static size_t MacOverlaySnapshotBytes = 0;
static int MacOverlaySnapshotWidth = 0;
static int MacOverlaySnapshotHeight = 0;
static unsigned char *MacOverlayPixels = 0;
static size_t MacOverlayPixelsBytes = 0;
static int MacOverlayWidth = 0;
static int MacOverlayHeight = 0;
static uint32_t *MacOverlayARGB = 0;
static size_t MacOverlayARGBPixels = 0;
static SDL_Texture *MacOverlayTexture = 0;
static bool MacOverlayActive = false;
static bool MacOverlayDirty = false;
static int MacOverlayMinX = 0;
static int MacOverlayMinY = 0;
static int MacOverlayMaxX = -1;
static int MacOverlayMaxY = -1;
static void mac_destroy_overlay_texture(void);
static SDL_threadID MacMainThread = 0;
static uint32_t MacPalette[256];
static MSG MacMessageQueue[512];
static int MacMessageHead = 0;
static int MacMessageTail = 0;
static unsigned char MacKeyState[256];
static unsigned char MacToggleState[256];
static POINT MacMousePoint = {0, 0};
static bool MacUnmodifiedKeyDispatch = false;

#if defined(RA_MOBILE_TOUCH)
extern bool InMovie;
#endif

#if defined(RA_MOBILE_TOUCH)
static float MacTacticalZoom = 1.0f;
static float MacZoomOffsetX = 0.0f;
static float MacZoomOffsetY = 0.0f;
static bool MacMobileTextInputActive = false;

static void mac_mobile_show_text_input(void)
{
	SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "1");
	SDL_SetHint(SDL_HINT_RETURN_KEY_HIDES_IME, "0");
	SDL_StartTextInput();
}

static MobileTouchGesture MobileTouch;
static MobilePanState MobilePan;
static MobilePinchState MobilePinch;
static bool MobileTouchCursorHidden = true;
static bool MobilePointerDragCandidate = false;
static int MobilePointerDragStartX = 0;
static int MobilePointerDragStartY = 0;
static bool MobilePlainMoveCandidate = false;

#define MOBILE_CAMERA_MAX_FINGERS 4
struct MobileCameraFinger {
	long long id;
	float x;
	float y;
	float start_x;
	float start_y;
	unsigned long down_ms;
	int active;
	int started_in_map;
};
static MobileCameraFinger MobileCameraFingers[MOBILE_CAMERA_MAX_FINGERS];
static int MobileCameraFingerCount = 0;
static long long MobileCameraPrimaryId = 0;
static bool MobileCameraPrimaryStartedInMap = false;
static bool MobileCameraCameraOnly = false;
static bool MobileCameraMultiTouchUsed = false;
static bool MobileCameraPinchActive = false;
static float MobileCameraPinchStartDistance = 1.0f;
static float MobileCameraPinchStartZoom = 1.0f;
static float MobileCameraLastMidX = 0.0f;
static float MobileCameraLastMidY = 0.0f;
static bool MobileCameraLastMidValid = false;
static Uint32 MobileCameraLastUpdate = 0;
static float MobileCameraPendingPanX = 0.0f;
static float MobileCameraPendingPanY = 0.0f;
#endif

LRESULT FAR PASCAL _export Windows_Procedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

static uint32_t mac_argb(unsigned char red, unsigned char green, unsigned char blue)
{
	return 0xFF000000U | ((uint32_t)red << 16) | ((uint32_t)green << 8) | (uint32_t)blue;
}

static void mac_default_palette(void)
{
	for (int index = 0; index < 256; ++index) {
		MacPalette[index] = mac_argb((unsigned char)index, (unsigned char)index, (unsigned char)index);
	}
	MacUploadedFrameValid = false;
}

static void mac_forget_uploaded_frame(void)
{
	free(MacUploadedFrame);
	MacUploadedFrame = 0;
	MacUploadedFrameBytes = 0;
	MacUploadedFrameWidth = 0;
	MacUploadedFrameHeight = 0;
	MacUploadedFramePitch = 0;
	MacUploadedFrameValid = false;
}

static bool mac_frame_matches_uploaded(unsigned char const *pixels, int width, int height, int pitch)
{
	if (!MacUploadedFrameValid || !MacUploadedFrame) {
		return false;
	}
	if (width != MacUploadedFrameWidth || height != MacUploadedFrameHeight ||
			pitch != MacUploadedFramePitch) {
		return false;
	}
	for (int y = 0; y < height; ++y) {
		unsigned char const *row = pixels + (size_t)y * (size_t)pitch;
		unsigned char const *cached = MacUploadedFrame + (size_t)y * (size_t)width;
		if (memcmp(row, cached, (size_t)width) != 0) {
			return false;
		}
	}
	return true;
}

static void mac_remember_uploaded_frame(unsigned char const *pixels, int width, int height, int pitch)
{
	size_t needed = (size_t)width * (size_t)height;
	if (needed > MacUploadedFrameBytes) {
		unsigned char *new_frame = (unsigned char *)realloc(MacUploadedFrame, needed);
		if (!new_frame) {
			MacUploadedFrameValid = false;
			return;
		}
		MacUploadedFrame = new_frame;
		MacUploadedFrameBytes = needed;
	}
	if (!MacUploadedFrame) {
		MacUploadedFrameValid = false;
		return;
	}
	for (int y = 0; y < height; ++y) {
		memcpy(MacUploadedFrame + (size_t)y * (size_t)width,
			pixels + (size_t)y * (size_t)pitch, (size_t)width);
	}
	MacUploadedFrameWidth = width;
	MacUploadedFrameHeight = height;
	MacUploadedFramePitch = pitch;
	MacUploadedFrameValid = true;
}

static DWORD mac_now_ms(void)
{
	return (DWORD)SDL_GetTicks();
}

static bool mac_fullscreen_env_requested(void)
{
	char const *value = getenv("RA_FULLSCREEN");
	if (!value || !value[0]) {
		return false;
	}
	return strcmp(value, "0") != 0 && strcmp(value, "false") != 0 && strcmp(value, "FALSE") != 0 &&
		strcmp(value, "no") != 0 && strcmp(value, "NO") != 0;
}

static LPARAM mac_pack_xy(int x, int y)
{
	return (LPARAM)(((y & 0xFFFF) << 16) | (x & 0xFFFF));
}

static RAAspectViewport mac_window_viewport(void)
{
	int window_w = MacWidth;
	int window_h = MacHeight;
	if (MacWindow) {
		SDL_GetWindowSize(MacWindow, &window_w, &window_h);
	}
	return RA_CalculateAspectViewport(MacWidth, MacHeight, window_w, window_h);
}

static RAAspectViewport mac_renderer_viewport(int source_w, int source_h)
{
	int output_w = source_w;
	int output_h = source_h;
	if (MacRenderer) {
		SDL_GetRendererOutputSize(MacRenderer, &output_w, &output_h);
	}
	return RA_CalculateAspectViewport(source_w, source_h, output_w, output_h);
}

#if defined(RA_MOBILE_TOUCH)
static bool mac_tactical_map_rect(int *x, int *y, int *w, int *h)
{
	if (InMovie) {
		return false;
	}
	return RA95_GetTacticalViewport(x, y, w, h) != 0;
}

static void mac_zoom_crop_dimensions(int map_w, int map_h, int *crop_w, int *crop_h,
		float *range_x, float *range_y)
{
	int width = map_w;
	int height = map_h;
	if (MacTacticalZoom > MOBILE_CAMERA_MIN_ZOOM + 0.0001f) {
		width = (int)((float)map_w / MacTacticalZoom);
		height = (int)((float)map_h / MacTacticalZoom);
		if (width < 1) width = 1;
		if (height < 1) height = 1;
		if (width > map_w) width = map_w;
		if (height > map_h) height = map_h;
	}
	if (crop_w) *crop_w = width;
	if (crop_h) *crop_h = height;
	if (range_x) *range_x = (float)(map_w - width) * 0.5f;
	if (range_y) *range_y = (float)(map_h - height) * 0.5f;
}

/*
**	The visible portion of the tactical map. It is normally centred, but the
**	crop can slide toward the map edge after the engine's full view has hit
**	its own pan limit.
*/
static bool mac_visible_map_rect(int *x, int *y, int *w, int *h)
{
	int left = 0;
	int top = 0;
	int width = 0;
	int height = 0;
	if (!mac_tactical_map_rect(&left, &top, &width, &height)) {
		return false;
	}

	int crop_width = width;
	int crop_height = height;
	float range_x = 0.0f;
	float range_y = 0.0f;
	mac_zoom_crop_dimensions(width, height, &crop_width, &crop_height, &range_x, &range_y);

	float offset_x = MacZoomOffsetX;
	float offset_y = MacZoomOffsetY;
	if (offset_x < -range_x) offset_x = -range_x;
	if (offset_x > range_x) offset_x = range_x;
	if (offset_y < -range_y) offset_y = -range_y;
	if (offset_y > range_y) offset_y = range_y;
	MacZoomOffsetX = offset_x;
	MacZoomOffsetY = offset_y;

	int shift_x = (int)(offset_x >= 0.0f ? offset_x + 0.5f : offset_x - 0.5f);
	int shift_y = (int)(offset_y >= 0.0f ? offset_y + 0.5f : offset_y - 0.5f);
	int crop_left = left + (width - crop_width) / 2 + shift_x;
	int crop_top = top + (height - crop_height) / 2 + shift_y;
	if (crop_left < left) crop_left = left;
	if (crop_left > left + width - crop_width) crop_left = left + width - crop_width;
	if (crop_top < top) crop_top = top;
	if (crop_top > top + height - crop_height) crop_top = top + height - crop_height;

	if (x) *x = crop_left;
	if (y) *y = crop_top;
	if (w) *w = crop_width;
	if (h) *h = crop_height;
	return true;
}

static void mac_apply_tactical_zoom(int *x, int *y, bool preserve_screen_edges)
{
	if (!x || !y || MacTacticalZoom <= MOBILE_CAMERA_MIN_ZOOM + 0.0001f) {
		return;
	}

	int left = 0;
	int top = 0;
	int width = 0;
	int height = 0;
	if (!mac_tactical_map_rect(&left, &top, &width, &height)) {
		return;
	}
	if (preserve_screen_edges &&
			(*x == 0 || *x == MacWidth - 1 || *y == 0 || *y == MacHeight - 1)) {
		return;
	}
	if (*x < left || *x >= left + width || *y < top || *y >= top + height) {
		return;
	}

	int crop_x = 0;
	int crop_y = 0;
	int crop_w = 0;
	int crop_h = 0;
	if (!mac_visible_map_rect(&crop_x, &crop_y, &crop_w, &crop_h)) {
		return;
	}

	int source_x = crop_x + (int)((long long)(*x - left) * crop_w / width);
	int source_y = crop_y + (int)((long long)(*y - top) * crop_h / height);
	if (source_x < crop_x) source_x = crop_x;
	if (source_x >= crop_x + crop_w) source_x = crop_x + crop_w - 1;
	if (source_y < crop_y) source_y = crop_y;
	if (source_y >= crop_y + crop_h) source_y = crop_y + crop_h - 1;
	*x = source_x;
	*y = source_y;
}
#endif

static bool mac_to_logical_point(int *x, int *y)
{
	if (!x || !y || !MacWindow || MacWidth <= 0 || MacHeight <= 0) {
		return false;
	}
	RAAspectViewport viewport = mac_window_viewport();
	bool inside = RA_MapViewportPoint(viewport, MacWidth, MacHeight, *x, *y, x, y) != 0;
#if defined(RA_MOBILE_TOUCH)
	mac_apply_tactical_zoom(x, y, true);
#endif
	return inside;
}

static BOOL mac_queue_message(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
	int next = (MacMessageTail + 1) % (int)(sizeof(MacMessageQueue) / sizeof(MacMessageQueue[0]));
	if (next == MacMessageHead) {
		return FALSE;
	}
	MSG *msg = &MacMessageQueue[MacMessageTail];
	memset(msg, 0, sizeof(*msg));
	msg->hwnd = hwnd;
	msg->message = message;
	msg->wParam = wparam;
	msg->lParam = lparam;
	msg->time = mac_now_ms();
	msg->pt = MacMousePoint;
	MacMessageTail = next;
	return TRUE;
}

static void mac_update_mouse_position(int x, int y)
{
#if defined(RA_MOBILE_TOUCH)
	MobileTouchCursorHidden = false;
#endif
	MacMousePoint.x = x;
	MacMousePoint.y = y;
}

/*
**	Mouse motion from SDL also posts WM_MOUSEMOVE, matching the CnC-Port
**	Android layer. The legacy menu/input code wakes on the posted message and
**	redraws its software cursor. Only one motion message is kept pending, so a
**	fast mouse cannot fill the 512-entry queue; later positions are folded into
**	MacMousePoint and picked up by GetCursorPos(). Touch motion keeps using the
**	queue-free position update above.
*/
static bool MacMouseMoveQueued = false;

static void mac_queue_mouse_motion(int x, int y)
{
#if defined(RA_MOBILE_TOUCH)
	MobileTouchCursorHidden = false;
#endif
	MacMousePoint.x = x;
	MacMousePoint.y = y;
	if (!MacMouseMoveQueued &&
			mac_queue_message((HWND)(intptr_t)1, WM_MOUSEMOVE, 0, mac_pack_xy(x, y))) {
		MacMouseMoveQueued = true;
	}
}

static void mac_queue_mouse_button_with_cursor(int vk, bool down, int x, int y, bool update_cursor)
{
	MacMousePoint.x = x;
	MacMousePoint.y = y;
#if defined(RA_MOBILE_TOUCH)
	if (vk == VK_LBUTTON && down) {
		MobilePointerDragCandidate = true;
		MobilePointerDragStartX = x;
		MobilePointerDragStartY = y;
	} else if (vk != VK_LBUTTON && down) {
		MobilePointerDragCandidate = false;
	}
#endif
	if (update_cursor) {
#if defined(RA_MOBILE_TOUCH)
		MobileTouchCursorHidden = false;
#endif
	}
	MacKeyState[vk & 0xFF] = down ? 1 : 0;
	UINT message = down ? WM_LBUTTONDOWN : WM_LBUTTONUP;
	if (vk == VK_RBUTTON) {
		message = down ? WM_RBUTTONDOWN : WM_RBUTTONUP;
	} else if (vk == VK_MBUTTON) {
		message = down ? WM_MBUTTONDOWN : WM_MBUTTONUP;
	}
	mac_queue_message((HWND)(intptr_t)1, message, (WPARAM)vk, mac_pack_xy(x, y));
#if defined(RA_MOBILE_TOUCH)
	if (!update_cursor && !down) {
		MobileTouchCursorHidden = true;
	}
#endif
}

static void mac_queue_mouse_button(int vk, bool down, int x, int y)
{
	mac_queue_mouse_button_with_cursor(vk, down, x, y, true);
}

static void mac_queue_key_pulse(int vk)
{
	MacKeyState[vk & 0xFF] = 1;
	mac_queue_message((HWND)(intptr_t)1, WM_KEYDOWN, (WPARAM)vk, 0);
	MacKeyState[vk & 0xFF] = 0;
	mac_queue_message((HWND)(intptr_t)1, WM_KEYUP, (WPARAM)vk, 0);
}

static void mac_queue_unmodified_key_pulse(int vk)
{
	MacKeyState[vk & 0xFF] = 1;
	mac_queue_message((HWND)(intptr_t)1, WM_KEYDOWN, (WPARAM)vk, MOBILE_KEY_UNMODIFIED_LPARAM);
	MacKeyState[vk & 0xFF] = 0;
	mac_queue_message((HWND)(intptr_t)1, WM_KEYUP, (WPARAM)vk, MOBILE_KEY_UNMODIFIED_LPARAM);
}

static int mac_pop_message(MSG *msg, bool remove)
{
	if (MacMessageHead == MacMessageTail) {
		return FALSE;
	}
	if (msg) {
		*msg = MacMessageQueue[MacMessageHead];
	}
	if (remove && MacMessageQueue[MacMessageHead].message == WM_MOUSEMOVE) {
		MacMouseMoveQueued = false;
	}
	if (remove) {
		MacMessageHead = (MacMessageHead + 1) % (int)(sizeof(MacMessageQueue) / sizeof(MacMessageQueue[0]));
	}
	return TRUE;
}

static bool mac_has_pending_messages(void)
{
	return MacMessageHead != MacMessageTail;
}

#if defined(RA_MOBILE_TOUCH)
static void mobile_idle_delay(bool allow_idle_delay, bool saw_sdl_event)
{
	if (allow_idle_delay && !saw_sdl_event && !mac_has_pending_messages()) {
		SDL_Delay(1);
	}
}
#endif

static int mac_vk_from_sdl(SDL_Keycode key)
{
	if (key >= SDLK_a && key <= SDLK_z) {
		return 'A' + (int)(key - SDLK_a);
	}
	if (key >= SDLK_0 && key <= SDLK_9) {
		return '0' + (int)(key - SDLK_0);
	}
	if (key >= SDLK_F1 && key <= SDLK_F12) {
		return VK_F1 + (int)(key - SDLK_F1);
	}

	switch (key) {
		case SDLK_RETURN: return VK_RETURN;
		case SDLK_KP_ENTER: return VK_RETURN;
		case SDLK_ESCAPE: return VK_ESCAPE;
		case SDLK_SPACE: return VK_SPACE;
		case SDLK_BACKSPACE: return VK_BACK;
		case SDLK_TAB: return VK_TAB;
		case SDLK_INSERT: return VK_INSERT;
		case SDLK_DELETE: return VK_DELETE;
		case SDLK_HOME: return VK_HOME;
		case SDLK_END: return VK_END;
		case SDLK_PAGEUP: return VK_PRIOR;
		case SDLK_PAGEDOWN: return VK_NEXT;
		case SDLK_LEFT: return VK_LEFT;
		case SDLK_RIGHT: return VK_RIGHT;
		case SDLK_UP: return VK_UP;
		case SDLK_DOWN: return VK_DOWN;
		case SDLK_PAUSE: return VK_PAUSE;
		case SDLK_CAPSLOCK: return VK_CAPITAL;
		case SDLK_NUMLOCKCLEAR: return VK_NUMLOCK;
		case SDLK_KP_0: return VK_NUMPAD0;
		case SDLK_KP_1: return VK_NUMPAD1;
		case SDLK_KP_2: return VK_NUMPAD2;
		case SDLK_KP_3: return VK_NUMPAD3;
		case SDLK_KP_4: return VK_NUMPAD4;
		case SDLK_KP_5: return VK_NUMPAD5;
		case SDLK_KP_6: return VK_NUMPAD6;
		case SDLK_KP_7: return VK_NUMPAD7;
		case SDLK_KP_8: return VK_NUMPAD8;
		case SDLK_KP_9: return VK_NUMPAD9;
		case SDLK_KP_MULTIPLY: return VK_MULTIPLY;
		case SDLK_KP_PLUS: return VK_ADD;
		case SDLK_KP_MINUS: return VK_SUBTRACT;
		case SDLK_KP_PERIOD: return VK_DECIMAL;
		case SDLK_KP_DIVIDE: return VK_DIVIDE;
		case SDLK_SEMICOLON: return VK_NONE_BA;
		case SDLK_EQUALS: return VK_NONE_BB;
		case SDLK_COMMA: return VK_NONE_BC;
		case SDLK_MINUS: return VK_NONE_BD;
		case SDLK_PERIOD: return VK_NONE_BE;
		case SDLK_SLASH: return VK_NONE_BF;
		case SDLK_BACKQUOTE: return VK_NONE_C0;
		case SDLK_LEFTBRACKET: return VK_NONE_DB;
		case SDLK_BACKSLASH: return VK_NONE_DC;
		case SDLK_RIGHTBRACKET: return VK_NONE_DD;
		case SDLK_QUOTE: return VK_NONE_DE;
		case SDLK_LSHIFT:
		case SDLK_RSHIFT: return VK_SHIFT;
		case SDLK_LCTRL:
		case SDLK_RCTRL: return VK_CONTROL;
		case SDLK_LALT:
		case SDLK_RALT:
		case SDLK_LGUI:
		case SDLK_RGUI: return VK_MENU;
		default: break;
	}
	return 0;
}

static void mac_update_modifier_state(void)
{
	SDL_Keymod mods = SDL_GetModState();
	MacKeyState[VK_SHIFT] = (mods & KMOD_SHIFT) ? 1 : 0;
	MacKeyState[VK_CONTROL] = (mods & KMOD_CTRL) ? 1 : 0;
	MacKeyState[VK_MENU] = (mods & KMOD_ALT) ? 1 : 0;
	MacToggleState[VK_CAPITAL] = (mods & KMOD_CAPS) ? 1 : 0;
	MacToggleState[VK_NUMLOCK] = (mods & KMOD_NUM) ? 1 : 0;
}

static bool mac_state_down(BYTE const *state, int key)
{
	if (state) {
		return (state[key & 0xFF] & 0x80) != 0;
	}
	return MacKeyState[key & 0xFF] != 0;
}

static bool mac_state_toggled(BYTE const *state, int key)
{
	if (state) {
		return (state[key & 0xFF] & 0x09) != 0;
	}
	return MacToggleState[key & 0xFF] != 0;
}

static int mac_write_ascii(LPWORD out, unsigned char ch)
{
	if (!out) {
		return 0;
	}
	*out = (WORD)ch;
	return 1;
}

static int mac_ascii_from_vk(UINT virt_key, BYTE const *state, LPWORD out)
{
	virt_key &= 0xFF;
	bool shift = mac_state_down(state, VK_SHIFT);
	bool caps = mac_state_toggled(state, VK_CAPITAL);

	if (virt_key >= 'A' && virt_key <= 'Z') {
		unsigned char base = (unsigned char)('a' + (virt_key - 'A'));
		if (shift ^ caps) {
			base = (unsigned char)('A' + (virt_key - 'A'));
		}
		return mac_write_ascii(out, base);
	}

	if (virt_key >= '0' && virt_key <= '9') {
		static const char shifted[] = ")!@#$%^&*(";
		unsigned char ch = shift ? (unsigned char)shifted[virt_key - '0'] : (unsigned char)virt_key;
		return mac_write_ascii(out, ch);
	}

	if (virt_key >= VK_NUMPAD0 && virt_key <= VK_NUMPAD9) {
		return mac_write_ascii(out, (unsigned char)('0' + (virt_key - VK_NUMPAD0)));
	}

	switch (virt_key) {
		case VK_SPACE: return mac_write_ascii(out, ' ');
		case VK_TAB: return mac_write_ascii(out, '\t');
		case VK_RETURN: return mac_write_ascii(out, '\r');
		case VK_BACK: return mac_write_ascii(out, '\b');
		case VK_MULTIPLY: return mac_write_ascii(out, '*');
		case VK_ADD: return mac_write_ascii(out, '+');
		case VK_SEPARATOR: return mac_write_ascii(out, ',');
		case VK_SUBTRACT: return mac_write_ascii(out, '-');
		case VK_DECIMAL: return mac_write_ascii(out, '.');
		case VK_DIVIDE: return mac_write_ascii(out, '/');
		case VK_NONE_BA: return mac_write_ascii(out, shift ? ':' : ';');
		case VK_NONE_BB: return mac_write_ascii(out, shift ? '+' : '=');
		case VK_NONE_BC: return mac_write_ascii(out, shift ? '<' : ',');
		case VK_NONE_BD: return mac_write_ascii(out, shift ? '_' : '-');
		case VK_NONE_BE: return mac_write_ascii(out, shift ? '>' : '.');
		case VK_NONE_BF: return mac_write_ascii(out, shift ? '?' : '/');
		case VK_NONE_C0: return mac_write_ascii(out, shift ? '~' : '`');
		case VK_NONE_DB: return mac_write_ascii(out, shift ? '{' : '[');
		case VK_NONE_DC: return mac_write_ascii(out, shift ? '|' : '\\');
		case VK_NONE_DD: return mac_write_ascii(out, shift ? '}' : ']');
		case VK_NONE_DE: return mac_write_ascii(out, shift ? '"' : '\'');
		default: return 0;
	}
}

static int mac_vk_from_button(unsigned char button)
{
	switch (button) {
		case SDL_BUTTON_LEFT: return VK_LBUTTON;
		case SDL_BUTTON_RIGHT: return VK_RBUTTON;
		case SDL_BUTTON_MIDDLE: return VK_MBUTTON;
		default: return 0;
	}
}

#if defined(RA_MOBILE_TOUCH)
static bool mobile_ime_key_is_text(int vk)
{
	if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
		return true;
	}
	if (vk == VK_SPACE) {
		return true;
	}
	switch (vk) {
		case VK_NONE_BA:
		case VK_NONE_BB:
		case VK_NONE_BC:
		case VK_NONE_BD:
		case VK_NONE_BE:
		case VK_NONE_BF:
		case VK_NONE_C0:
		case VK_NONE_DB:
		case VK_NONE_DC:
		case VK_NONE_DD:
		case VK_NONE_DE:
			return true;
		default:
			break;
	}
	return false;
}

static bool mobile_ime_key_is_modifier(int vk)
{
	return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_CAPITAL;
}

static bool mobile_text_char_to_key(unsigned char ch, int *vk, int *shift)
{
	int code = 0;
	int shifted = 0;

	if (ch >= 'a' && ch <= 'z') {
		code = 'A' + (ch - 'a');
	} else if (ch >= 'A' && ch <= 'Z') {
		code = 'A' + (ch - 'A');
		shifted = 1;
	} else if (ch >= '0' && ch <= '9') {
		code = ch;
	} else {
		switch (ch) {
			case ' ': code = VK_SPACE; break;
			case '!': code = '1'; shifted = 1; break;
			case '@': code = '2'; shifted = 1; break;
			case '#': code = '3'; shifted = 1; break;
			case '$': code = '4'; shifted = 1; break;
			case '%': code = '5'; shifted = 1; break;
			case '^': code = '6'; shifted = 1; break;
			case '&': code = '7'; shifted = 1; break;
			case '*': code = '8'; shifted = 1; break;
			case '(': code = '9'; shifted = 1; break;
			case ')': code = '0'; shifted = 1; break;
			case ';': code = VK_NONE_BA; break;
			case ':': code = VK_NONE_BA; shifted = 1; break;
			case '=': code = VK_NONE_BB; break;
			case '+': code = VK_NONE_BB; shifted = 1; break;
			case ',': code = VK_NONE_BC; break;
			case '<': code = VK_NONE_BC; shifted = 1; break;
			case '-': code = VK_NONE_BD; break;
			case '_': code = VK_NONE_BD; shifted = 1; break;
			case '.': code = VK_NONE_BE; break;
			case '>': code = VK_NONE_BE; shifted = 1; break;
			case '/': code = VK_NONE_BF; break;
			case '?': code = VK_NONE_BF; shifted = 1; break;
			case '`': code = VK_NONE_C0; break;
			case '~': code = VK_NONE_C0; shifted = 1; break;
			case '[': code = VK_NONE_DB; break;
			case '{': code = VK_NONE_DB; shifted = 1; break;
			case '\\': code = VK_NONE_DC; break;
			case '|': code = VK_NONE_DC; shifted = 1; break;
			case ']': code = VK_NONE_DD; break;
			case '}': code = VK_NONE_DD; shifted = 1; break;
			case '\'': code = VK_NONE_DE; break;
			case '"': code = VK_NONE_DE; shifted = 1; break;
			default: return false;
		}
	}

	if (vk) *vk = code;
	if (shift) *shift = shifted;
	return true;
}

static void mobile_inject_text_event(char const *text)
{
	if (!text) {
		return;
	}
	for (unsigned char const *cursor = (unsigned char const *)text; *cursor; ++cursor) {
		unsigned char ch = *cursor;
		if (ch < 0x20 || ch > 0x7E) {
			continue;
		}
		int vk = 0;
		int shift = 0;
		if (mobile_text_char_to_key(ch, &vk, &shift)) {
			RA95_MobileInjectKey((unsigned int)vk, shift);
		}
	}
}

static bool mobile_zoom_applies(void)
{
	return !InMovie;
}

static bool mobile_logical_point(float normalized_x, float normalized_y, int *logical_x, int *logical_y)
{
	if (!MacWindow || MacWidth <= 0 || MacHeight <= 0) {
		if (logical_x) *logical_x = 0;
		if (logical_y) *logical_y = 0;
		return false;
	}

	int window_w = MacWidth;
	int window_h = MacHeight;
	SDL_GetWindowSize(MacWindow, &window_w, &window_h);
	if (window_w <= 0 || window_h <= 0) {
		if (logical_x) *logical_x = 0;
		if (logical_y) *logical_y = 0;
		return false;
	}

	int screen_x = (int)(normalized_x * (float)window_w);
	int screen_y = (int)(normalized_y * (float)window_h);
	screen_x = RA_ClampInt(screen_x, 0, window_w - 1);
	screen_y = RA_ClampInt(screen_y, 0, window_h - 1);

	RAAspectViewport viewport = RA_CalculateAspectViewport(MacWidth, MacHeight, window_w, window_h);
	bool inside = RA_MapViewportPoint(viewport, MacWidth, MacHeight, screen_x, screen_y, logical_x, logical_y) != 0;
	if (mobile_zoom_applies() && logical_x && logical_y) {
		mac_apply_tactical_zoom(logical_x, logical_y, false);
	}
	return inside;
}

static void mobile_window_size(int *width, int *height)
{
	int window_w = MacWidth;
	int window_h = MacHeight;
	if (MacWindow) {
		SDL_GetWindowSize(MacWindow, &window_w, &window_h);
	}
	if (window_w <= 0) window_w = MacWidth;
	if (window_h <= 0) window_h = MacHeight;
	if (width) *width = window_w;
	if (height) *height = window_h;
}

static void mobile_touch_window_point(SDL_TouchFingerEvent const *event, float *x, float *y)
{
	int window_w = 0;
	int window_h = 0;
	mobile_window_size(&window_w, &window_h);
	float normalized_x = event ? event->x : 0.0f;
	float normalized_y = event ? event->y : 0.0f;
	if (normalized_x < 0.0f) normalized_x = 0.0f;
	if (normalized_x > 1.0f) normalized_x = 1.0f;
	if (normalized_y < 0.0f) normalized_y = 0.0f;
	if (normalized_y > 1.0f) normalized_y = 1.0f;
	if (x) *x = normalized_x * (float)window_w;
	if (y) *y = normalized_y * (float)window_h;
}

static bool mobile_window_to_base_logical(float window_x, float window_y, int *logical_x, int *logical_y)
{
	if (!MacWindow || MacWidth <= 0 || MacHeight <= 0) {
		if (logical_x) *logical_x = 0;
		if (logical_y) *logical_y = 0;
		return false;
	}

	int window_w = 0;
	int window_h = 0;
	mobile_window_size(&window_w, &window_h);
	if (window_w <= 0 || window_h <= 0) {
		if (logical_x) *logical_x = 0;
		if (logical_y) *logical_y = 0;
		return false;
	}

	int screen_x = (int)window_x;
	int screen_y = (int)window_y;
	screen_x = RA_ClampInt(screen_x, 0, window_w - 1);
	screen_y = RA_ClampInt(screen_y, 0, window_h - 1);
	RAAspectViewport viewport = RA_CalculateAspectViewport(MacWidth, MacHeight, window_w, window_h);
	return RA_MapViewportPoint(viewport, MacWidth, MacHeight, screen_x, screen_y, logical_x, logical_y) != 0;
}

static bool mobile_window_to_base_logical_float(float window_x, float window_y,
		float *logical_x, float *logical_y)
{
	if (!MacWindow || MacWidth <= 0 || MacHeight <= 0) {
		if (logical_x) *logical_x = 0.0f;
		if (logical_y) *logical_y = 0.0f;
		return false;
	}

	int window_w = 0;
	int window_h = 0;
	mobile_window_size(&window_w, &window_h);
	if (window_w <= 0 || window_h <= 0) {
		if (logical_x) *logical_x = 0.0f;
		if (logical_y) *logical_y = 0.0f;
		return false;
	}

	RAAspectViewport viewport = RA_CalculateAspectViewport(MacWidth, MacHeight, window_w, window_h);
	float left = (float)viewport.x;
	float top = (float)viewport.y;
	float right = (float)(viewport.x + viewport.w);
	float bottom = (float)(viewport.y + viewport.h);
	bool inside = window_x >= left && window_x < right &&
		window_y >= top && window_y < bottom;

	float clamped_x = window_x;
	float clamped_y = window_y;
	if (clamped_x < left) clamped_x = left;
	if (clamped_x > right - 1.0f) clamped_x = right - 1.0f;
	if (clamped_y < top) clamped_y = top;
	if (clamped_y > bottom - 1.0f) clamped_y = bottom - 1.0f;

	if (logical_x) {
		*logical_x = (clamped_x - left) * (float)MacWidth / (float)viewport.w;
	}
	if (logical_y) {
		*logical_y = (clamped_y - top) * (float)MacHeight / (float)viewport.h;
	}
	return inside;
}

static void mobile_queue_touch_output(MobileTouchGestureOutput const *out)
{
	if (!out) {
		return;
	}
	for (int index = 0; index < out->count; ++index) {
		MobileTouchGestureEvent const *touch_event = &out->events[index];
		switch (touch_event->type) {
			case MOBILE_TOUCH_MOUSE_MOVE:
				mac_update_mouse_position(touch_event->x, touch_event->y);
				break;
			case MOBILE_TOUCH_LEFT_DOWN:
				MobilePlainMoveCandidate = false;
				mac_queue_mouse_button_with_cursor(VK_LBUTTON, true, touch_event->x, touch_event->y, touch_event->update_cursor != 0);
				break;
			case MOBILE_TOUCH_LEFT_UP:
				mac_queue_mouse_button_with_cursor(VK_LBUTTON, false, touch_event->x, touch_event->y, touch_event->update_cursor != 0);
				break;
			case MOBILE_TOUCH_RIGHT_DOWN:
				mac_queue_mouse_button_with_cursor(VK_RBUTTON, true, touch_event->x, touch_event->y, touch_event->update_cursor != 0);
				break;
			case MOBILE_TOUCH_RIGHT_UP:
				mac_queue_mouse_button_with_cursor(VK_RBUTTON, false, touch_event->x, touch_event->y, touch_event->update_cursor != 0);
				break;
		}
	}
}

/*
**	Emit a left click that the game treats as a plain move (no attack-move
**	auto-engagement). Used by the quick two-finger tap on touch builds.
*/
static void mobile_queue_plain_move_click(int x, int y)
{
	mac_queue_mouse_button_with_cursor(VK_LBUTTON, true, x, y, 0);
	mac_queue_mouse_button_with_cursor(VK_LBUTTON, false, x, y, 0);
	MobilePlainMoveCandidate = true;
}

static bool mobile_tap_fingers_stationary(void)
{
	for (int index = 0; index < MOBILE_CAMERA_MAX_FINGERS; ++index) {
		MobileCameraFinger const * active = &MobileCameraFingers[index];
		if (active->active &&
				(fabs(active->x - active->start_x) > 24.0f ||
				fabs(active->y - active->start_y) > 24.0f)) {
			return false;
		}
	}
	return true;
}

static void mobile_maybe_send_long_press(void)
{
	MobileTouchGestureOutput out;
	MobileTouchGesture_Update(&MobileTouch, mac_now_ms(), &out);
	mobile_queue_touch_output(&out);
}

static void mobile_reset_zoom(void)
{
	MacTacticalZoom = MOBILE_CAMERA_MIN_ZOOM;
	MacZoomOffsetX = 0.0f;
	MacZoomOffsetY = 0.0f;
	RA95_MobileRequestRedraw();
}

static void mobile_snap_zoom_if_nearly_unzoomed(void)
{
	if (MacTacticalZoom < 1.05f) {
		mobile_reset_zoom();
	}
}

static MobileCameraFinger *mobile_camera_find_finger(long long id)
{
	for (int index = 0; index < MOBILE_CAMERA_MAX_FINGERS; ++index) {
		if (MobileCameraFingers[index].active && MobileCameraFingers[index].id == id) {
			return &MobileCameraFingers[index];
		}
	}
	return 0;
}

static MobileCameraFinger *mobile_camera_add_finger(long long id, float x, float y,
		unsigned long down_ms, int started_in_map)
{
	for (int index = 0; index < MOBILE_CAMERA_MAX_FINGERS; ++index) {
		if (!MobileCameraFingers[index].active) {
			MobileCameraFinger *finger = &MobileCameraFingers[index];
			finger->id = id;
			finger->x = x;
			finger->y = y;
			finger->start_x = x;
			finger->start_y = y;
			finger->down_ms = down_ms;
			finger->active = 1;
			finger->started_in_map = started_in_map;
			MobileCameraFingerCount++;
			return finger;
		}
	}
	return 0;
}

static MobileCameraFinger *mobile_camera_remove_finger(long long id)
{
	MobileCameraFinger *finger = mobile_camera_find_finger(id);
	if (finger) {
		finger->active = 0;
		if (MobileCameraFingerCount > 0) {
			MobileCameraFingerCount--;
		}
	}
	return finger;
}

static MobileCameraFinger *mobile_camera_single_finger(void)
{
	for (int index = 0; index < MOBILE_CAMERA_MAX_FINGERS; ++index) {
		if (MobileCameraFingers[index].active) {
			return &MobileCameraFingers[index];
		}
	}
	return 0;
}

static bool mobile_camera_collect_two(MobileCameraFinger **first, MobileCameraFinger **second)
{
	MobileCameraFinger *a = 0;
	MobileCameraFinger *b = 0;
	for (int index = 0; index < MOBILE_CAMERA_MAX_FINGERS; ++index) {
		if (!MobileCameraFingers[index].active) {
			continue;
		}
		if (!a) {
			a = &MobileCameraFingers[index];
		} else if (!b) {
			b = &MobileCameraFingers[index];
			break;
		}
	}
	if (first) *first = a;
	if (second) *second = b;
	return a != 0 && b != 0;
}

static bool mobile_camera_midpoint(MobileCameraFinger const *first, MobileCameraFinger const *second,
		float *mid_x, float *mid_y)
{
	float window_x = (first->x + second->x) * 0.5f;
	float window_y = (first->y + second->y) * 0.5f;
	float logical_x = 0.0f;
	float logical_y = 0.0f;
	bool inside = mobile_window_to_base_logical_float(window_x, window_y, &logical_x, &logical_y);
	if (mid_x) *mid_x = logical_x;
	if (mid_y) *mid_y = logical_y;
	return inside;
}

static void mobile_camera_queue_pan(float dx, float dy)
{
	MobileCameraPendingPanX += dx;
	MobileCameraPendingPanY += dy;
}

/*
**	Move the visible view. The crop window moves first; only once it reaches
**	its own limit does the engine's full map view move. This lets a zoomed
**	view reach the real map edges even though the underlying legacy viewport
**	has hit its normal pan limit.
*/
static void mobile_camera_apply_view_pan(float dx, float dy)
{
	int map_x = 0;
	int map_y = 0;
	int map_w = 0;
	int map_h = 0;
	if (!mac_tactical_map_rect(&map_x, &map_y, &map_w, &map_h)) {
		return;
	}

	int crop_w = map_w;
	int crop_h = map_h;
	float range_x = 0.0f;
	float range_y = 0.0f;
	mac_zoom_crop_dimensions(map_w, map_h, &crop_w, &crop_h, &range_x, &range_y);

	float old_x = MacZoomOffsetX;
	float old_y = MacZoomOffsetY;
	if (old_x < -range_x) old_x = -range_x;
	if (old_x > range_x) old_x = range_x;
	if (old_y < -range_y) old_y = -range_y;
	if (old_y > range_y) old_y = range_y;

	float target_x = old_x + dx;
	float target_y = old_y + dy;
	if (target_x < -range_x) target_x = -range_x;
	if (target_x > range_x) target_x = range_x;
	if (target_y < -range_y) target_y = -range_y;
	if (target_y > range_y) target_y = range_y;

	float remaining_x = dx - (target_x - old_x);
	float remaining_y = dy - (target_y - old_y);
	MacZoomOffsetX = target_x;
	MacZoomOffsetY = target_y;

	if (target_x != old_x || target_y != old_y || remaining_x != 0.0f || remaining_y != 0.0f) {
		RA95_MobileRequestRedraw();
	}
	if (remaining_x != 0.0f || remaining_y != 0.0f) {
		RA95_MobilePanView(remaining_x, remaining_y);
	}
}

static void mobile_camera_flush_pan(bool force)
{
	if (MobileCameraPendingPanX == 0.0f && MobileCameraPendingPanY == 0.0f) {
		return;
	}
	if (!force) {
		float magnitude = sqrtf(MobileCameraPendingPanX * MobileCameraPendingPanX +
			MobileCameraPendingPanY * MobileCameraPendingPanY);
		if (magnitude < 0.15f) {
			return;
		}
	}
	mobile_camera_apply_view_pan(MobileCameraPendingPanX, MobileCameraPendingPanY);
	MobileCameraPendingPanX = 0.0f;
	MobileCameraPendingPanY = 0.0f;
}

static void mobile_camera_begin_pinch(void)
{
	MobileCameraFinger *first = 0;
	MobileCameraFinger *second = 0;
	if (!mobile_camera_collect_two(&first, &second)) {
		return;
	}

	float dx = first->x - second->x;
	float dy = first->y - second->y;
	MobileCameraPinchStartDistance = sqrtf(dx * dx + dy * dy);
	if (MobileCameraPinchStartDistance < 1.0f) {
		MobileCameraPinchStartDistance = 1.0f;
	}
	MobileCameraPinchStartZoom = MacTacticalZoom;
	MobileCameraPinchActive = true;
	MobileCameraLastMidValid = false;
	float mid_x = 0.0f;
	float mid_y = 0.0f;
	if (mobile_camera_midpoint(first, second, &mid_x, &mid_y)) {
		MobileCameraLastMidX = mid_x;
		MobileCameraLastMidY = mid_y;
		MobileCameraLastMidValid = true;
	}
}

static void mobile_camera_end_pinch(void)
{
	MobileCameraPinchActive = false;
	MobileCameraLastMidValid = false;
}

static void mobile_camera_apply_pinch(void)
{
	if (!MobileCameraPinchActive) {
		return;
	}

	int map_x = 0;
	int map_y = 0;
	int map_w = 0;
	int map_h = 0;
	if (!mac_tactical_map_rect(&map_x, &map_y, &map_w, &map_h)) {
		return;
	}

	MobileCameraFinger *first = 0;
	MobileCameraFinger *second = 0;
	if (!mobile_camera_collect_two(&first, &second)) {
		return;
	}

	float dx = first->x - second->x;
	float dy = first->y - second->y;
	float distance = sqrtf(dx * dx + dy * dy);
	if (distance < 1.0f) {
		distance = 1.0f;
	}
	float next_zoom = MobileCamera_PinchZoom(MobileCameraPinchStartZoom, MobileCameraPinchStartDistance, distance);
	next_zoom = MobileCamera_ZoomDeadband(MacTacticalZoom, next_zoom);

	float mid_x = 0.0f;
	float mid_y = 0.0f;
	if (!mobile_camera_midpoint(first, second, &mid_x, &mid_y)) {
		return;
	}

	float pan_x = 0.0f;
	float pan_y = 0.0f;
	if (MobileCameraLastMidValid) {
		pan_x = -(mid_x - MobileCameraLastMidX) * MOBILE_CAMERA_PAN_FACTOR / MacTacticalZoom;
		pan_y = -(mid_y - MobileCameraLastMidY) * MOBILE_CAMERA_PAN_FACTOR / MacTacticalZoom;
	}

	float center_x = (float)map_x + (float)map_w * 0.5f;
	float center_y = (float)map_y + (float)map_h * 0.5f;
	float anchor_x = MobileCamera_Clamp(mid_x, (float)map_x, (float)(map_x + map_w)) - center_x;
	float anchor_y = MobileCamera_Clamp(mid_y, (float)map_y, (float)(map_y + map_h)) - center_y;
	pan_x += MobileCamera_ZoomAnchor(anchor_x, MacTacticalZoom, next_zoom);
	pan_y += MobileCamera_ZoomAnchor(anchor_y, MacTacticalZoom, next_zoom);

	float old_offset_x = MacZoomOffsetX;
	float old_offset_y = MacZoomOffsetY;
	bool zoom_changed = next_zoom != MacTacticalZoom;
	MacTacticalZoom = next_zoom;

	/*
	**	Zooming changes the crop's allowable travel. If the crop was already
	**	offset, clamp it for the new zoom and move the engine view by the
	**	same amount so the visible centre stays fixed.
	*/
	int clamped_x = 0;
	int clamped_y = 0;
	int clamped_w = 0;
	int clamped_h = 0;
	mac_visible_map_rect(&clamped_x, &clamped_y, &clamped_w, &clamped_h);
	float recenter_x = old_offset_x - MacZoomOffsetX;
	float recenter_y = old_offset_y - MacZoomOffsetY;
	if (recenter_x != 0.0f || recenter_y != 0.0f) {
		RA95_MobilePanView(recenter_x, recenter_y);
	}
	if (zoom_changed || recenter_x != 0.0f || recenter_y != 0.0f) {
		RA95_MobileRequestRedraw();
	}

	MobileCameraLastMidX = mid_x;
	MobileCameraLastMidY = mid_y;
	MobileCameraLastMidValid = true;

	mobile_camera_queue_pan(pan_x, pan_y);
}

static void mobile_camera_clamp_drag_point(long long finger_id, int *x, int *y)
{
	if (!MobileCameraPrimaryStartedInMap || MobileCameraCameraOnly ||
			finger_id != MobileCameraPrimaryId) {
		return;
	}

	int crop_x = 0;
	int crop_y = 0;
	int crop_w = 0;
	int crop_h = 0;
	if (!mac_visible_map_rect(&crop_x, &crop_y, &crop_w, &crop_h)) {
		return;
	}

	if (*x < crop_x) *x = crop_x;
	if (*x >= crop_x + crop_w) *x = crop_x + crop_w - 1;
	if (*y < crop_y) *y = crop_y;
	if (*y >= crop_y + crop_h) *y = crop_y + crop_h - 1;
}

static void mobile_camera_update_edge_pan(float seconds)
{
	if (seconds <= 0.0f || MobileCameraFingerCount != 1 ||
			MobileCameraPinchActive || MobileCameraMultiTouchUsed) {
		return;
	}
	if (!MobileCameraCameraOnly && !MobileCameraPrimaryStartedInMap) {
		return;
	}
	/*
	**	Once a one-finger drag has become a selection box, do not also run
	**	the edge camera. The two gestures fight over the same drag and cause
	**	constant map redraws while the rubber band is active.
	*/
	if (!MobileCameraCameraOnly && MobileTouch.primary_active && MobileTouch.left_down) {
		return;
	}

	MobileCameraFinger *finger = mobile_camera_single_finger();
	if (!finger) {
		return;
	}

	int map_x = 0;
	int map_y = 0;
	int map_w = 0;
	int map_h = 0;
	if (!mac_tactical_map_rect(&map_x, &map_y, &map_w, &map_h)) {
		return;
	}

	int base_x = 0;
	int base_y = 0;
	mobile_window_to_base_logical(finger->x, finger->y, &base_x, &base_y);

	float edge_x = MobileCamera_EdgeAxis((float)base_x, (float)map_x,
			(float)(map_x + map_w), MOBILE_CAMERA_EDGE_ZONE);
	float edge_y = MobileCamera_EdgeAxis((float)base_y, (float)map_y,
			(float)(map_y + map_h), MOBILE_CAMERA_EDGE_ZONE);
	float length = sqrtf(edge_x * edge_x + edge_y * edge_y);
	if (length <= 0.0f) {
		return;
	}
	if (length > 1.0f) {
		edge_x /= length;
		edge_y /= length;
	}

	unsigned long edge_elapsed = (unsigned long)mac_now_ms() - finger->down_ms;
	if (edge_elapsed < MOBILE_CAMERA_EDGE_DELAY_MS) {
		return;
	}

	if (!MobileCameraCameraOnly) {
		/* Holding in the edge zone is a camera gesture, not a tap. */
		MobileTouch.tap_cancelled = 1;
	}

	float speed = MOBILE_CAMERA_EDGE_SPEED / MacTacticalZoom;
	mobile_camera_queue_pan(edge_x * speed * seconds, edge_y * speed * seconds);
}

static void mobile_camera_update(void)
{
	Uint32 now = mac_now_ms();
	if (MobileCameraLastUpdate == 0) {
		MobileCameraLastUpdate = now;
	}
	Uint32 elapsed = now - MobileCameraLastUpdate;
	MobileCameraLastUpdate = now;
	if (elapsed > 250) {
		elapsed = 250;
	}
	if (elapsed > 0) {
		mobile_camera_update_edge_pan((float)elapsed / 1000.0f);
	}
	mobile_camera_flush_pan(false);
}
#endif


static void mac_destroy_video_objects(void)
{
	mac_forget_uploaded_frame();
	mac_destroy_overlay_texture();
	if (MacTexture) {
		SDL_DestroyTexture(MacTexture);
		MacTexture = 0;
	}
	if (MacRenderer) {
		SDL_DestroyRenderer(MacRenderer);
		MacRenderer = 0;
	}
	if (MacWindow) {
		SDL_DestroyWindow(MacWindow);
		MacWindow = 0;
	}
}

bool MacSDL_SetFullscreen(bool enabled)
{
	MacFullscreen = enabled;
	if (!MacWindow) {
		return true;
	}
	if (SDL_SetWindowFullscreen(MacWindow, enabled ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) != 0) {
		return false;
	}
	MacFullscreen = enabled;
	return true;
}

bool MacSDL_GetFullscreen(void)
{
	return MacFullscreen;
}

/* Create the SDL renderer and its streaming frame texture for the current window. */
static bool mac_create_renderer_and_texture(void)
{
	Uint32 renderer_flags = SDL_RENDERER_ACCELERATED;
#if defined(RA_MOBILE_TOUCH)
	renderer_flags |= SDL_RENDERER_PRESENTVSYNC;
#endif
	MacRenderer = SDL_CreateRenderer(MacWindow, -1, renderer_flags);
#if defined(RA_MOBILE_TOUCH)
	if (!MacRenderer) {
		/*
		**	Some Android EGL stacks reject the vsync flag outright; retry
		**	uncapped so the game still starts rather than failing.
		*/
		SDL_Log("Red Alert: vsync renderer unavailable, retrying without vsync");
		MacRenderer = SDL_CreateRenderer(MacWindow, -1, SDL_RENDERER_ACCELERATED);
	}
#endif
	if (!MacRenderer) {
		MacRenderer = SDL_CreateRenderer(MacWindow, -1, SDL_RENDERER_SOFTWARE);
	}
	if (!MacRenderer) {
		return false;
	}

	SDL_RendererInfo renderer_info;
	if (SDL_GetRendererInfo(MacRenderer, &renderer_info) == 0) {
		SDL_Log("Red Alert renderer=%s flags=0x%08x", renderer_info.name ? renderer_info.name : "(unknown)", renderer_info.flags);
	}
	SDL_SetRenderDrawColor(MacRenderer, 0, 0, 0, 255);
	MacTexture = SDL_CreateTexture(MacRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, MacWidth, MacHeight);
	if (!MacTexture) {
		SDL_DestroyRenderer(MacRenderer);
		MacRenderer = 0;
		return false;
	}
	return true;
}

/*
**	SDL delivers SDL_RENDER_DEVICE_RESET when the GL context was lost (for
**	example across a suspend/resume) and had to be recreated. SDL_Texture
**	objects do not survive that; recreate the renderer and texture rather
**	than continuing to update a dead SDL_Texture.
*/
static void mac_recreate_renderer_after_reset(void)
{
	MacUploadedFrameValid = false;
	if (!MacSDLReady || !MacWindow || MacWidth <= 0 || MacHeight <= 0) {
		return;
	}
	SDL_Log("Red Alert: renderer device reset; recreating renderer and texture");
	mac_forget_uploaded_frame();
	mac_destroy_overlay_texture();
	if (MacTexture) {
		SDL_DestroyTexture(MacTexture);
		MacTexture = 0;
	}
	if (MacRenderer) {
		SDL_DestroyRenderer(MacRenderer);
		MacRenderer = 0;
	}
	if (!mac_create_renderer_and_texture()) {
		SDL_Log("Red Alert: failed to recreate renderer after device reset");
	}
}

bool MacSDL_SetMode(int width, int height)
{
	if (width <= 0 || height <= 0) {
		return false;
	}

	if (!MacSDLReady) {
		SDL_SetMainReady();
#if defined(RA_MOBILE_TOUCH)
		SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
#endif
		SDL_SetHint(SDL_HINT_RENDER_LOGICAL_SIZE_MODE, "letterbox");
#if defined(RA_IOS) || defined(RA_ANDROID)
		SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
#if defined(RA_IOS)
		SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "1");
#endif
#if defined(RA_MOBILE_TOUCH)
		SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
		SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
#endif
		if (SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
			return false;
		}
		MacSDLReady = true;
		MacMainThread = SDL_ThreadID();
		mac_update_modifier_state();
		mac_default_palette();
#if defined(RA_MOBILE_TOUCH)
		MobileTouchGesture_Init(&MobileTouch);
		MobilePan_Init(&MobilePan);
		MobilePinch_Init(&MobilePinch);
		memset(MobileCameraFingers, 0, sizeof(MobileCameraFingers));
		MobileCameraFingerCount = 0;
		MobileCameraPrimaryId = 0;
		MobileCameraPrimaryStartedInMap = false;
		MobileCameraCameraOnly = false;
		MobileCameraMultiTouchUsed = false;
		MobileCameraPinchActive = false;
		MobileCameraLastMidValid = false;
		MobileCameraLastUpdate = 0;
		MobileCameraPendingPanX = 0.0f;
		MobileCameraPendingPanY = 0.0f;
		MacTacticalZoom = MOBILE_CAMERA_MIN_ZOOM;
		MacZoomOffsetX = 0.0f;
		MacZoomOffsetY = 0.0f;
		RA95_SetMobileTouchMode(1);
#endif
	}

	if (MacWindow && MacWidth == width && MacHeight == height) {
		if (mac_fullscreen_env_requested() && !MacFullscreen) {
			MacSDL_SetFullscreen(true);
		}
		return true;
	}

	mac_destroy_video_objects();
	MacWidth = width;
	MacHeight = height;

	if (mac_fullscreen_env_requested()) {
		MacFullscreen = true;
	}
	Uint32 window_flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
#if defined(RA_MOBILE_TOUCH)
	window_flags |= SDL_WINDOW_BORDERLESS;
#endif
#if defined(RA_IOS)
	window_flags &= ~SDL_WINDOW_RESIZABLE;
#endif
	if (MacFullscreen) {
		window_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
	}
	MacWindow = SDL_CreateWindow("Command & Conquer: Red Alert", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, window_flags);
	if (!MacWindow) {
		return false;
	}
	SDL_ShowCursor(SDL_DISABLE);

	if (!mac_create_renderer_and_texture()) {
		mac_destroy_video_objects();
		return false;
	}
	return true;
}

void MacSDL_Shutdown(void)
{
	if (MacFrame) {
		free(MacFrame);
		MacFrame = 0;
		MacFramePixels = 0;
	}
	if (MacPendingFrame) {
		free(MacPendingFrame);
		MacPendingFrame = 0;
		MacPendingFrameBytes = 0;
	}
	MacPresentPending = false;
	MacLastPresentMs = 0;
	if (MacOverlaySnapshot) {
		free(MacOverlaySnapshot);
		MacOverlaySnapshot = 0;
		MacOverlaySnapshotBytes = 0;
	}
	if (MacOverlayPixels) {
		free(MacOverlayPixels);
		MacOverlayPixels = 0;
		MacOverlayPixelsBytes = 0;
	}
	if (MacOverlayARGB) {
		free(MacOverlayARGB);
		MacOverlayARGB = 0;
		MacOverlayARGBPixels = 0;
	}
	MacOverlaySnapshotWidth = 0;
	MacOverlaySnapshotHeight = 0;
	MacOverlayWidth = 0;
	MacOverlayHeight = 0;
	MacOverlayActive = false;
	MacOverlayDirty = false;
	mac_forget_uploaded_frame();
	mac_destroy_video_objects();
	if (MacSDLReady) {
		SDL_QuitSubSystem(SDL_INIT_EVENTS | SDL_INIT_VIDEO);
		MacSDLReady = false;
		MacMainThread = 0;
	}
}

void MacSDL_SetPalette(PALETTEENTRY const *entries, int count)
{
	if (!entries) {
		return;
	}
	if (count > 256) {
		count = 256;
	}
	bool changed = false;
	for (int index = 0; index < count; ++index) {
		uint32_t value = mac_argb(entries[index].peRed, entries[index].peGreen, entries[index].peBlue);
		if (MacPalette[index] != value) {
			MacPalette[index] = value;
			changed = true;
		}
	}
	if (changed) {
		MacUploadedFrameValid = false;
		MacOverlayDirty = true;
	}
}

static void mac_sdl_pump_events(bool allow_idle_delay)
{
	if (!MacSDLReady) {
		return;
	}
	if (MacMainThread && SDL_ThreadID() != MacMainThread) {
		return;
	}
	MacInTimerPump = true;
	MacMM_PumpTimers();
	MacInTimerPump = false;
#if defined(RA_MOBILE_TOUCH)
	mobile_maybe_send_long_press();
#endif
	SDL_Event event;
	bool saw_sdl_event = false;
	while (SDL_PollEvent(&event)) {
		saw_sdl_event = true;
		switch (event.type) {
			case SDL_WINDOWEVENT:
				switch (event.window.event) {
					case SDL_WINDOWEVENT_FOCUS_GAINED:
						MacUploadedFrameValid = false;
						mac_queue_message((HWND)(intptr_t)1, WM_ACTIVATEAPP, TRUE, 0);
						break;
					case SDL_WINDOWEVENT_FOCUS_LOST:
						mac_queue_message((HWND)(intptr_t)1, WM_ACTIVATEAPP, FALSE, 0);
						break;
					case SDL_WINDOWEVENT_SHOWN:
					case SDL_WINDOWEVENT_RESTORED:
					case SDL_WINDOWEVENT_SIZE_CHANGED:
					case SDL_WINDOWEVENT_RESIZED:
						MacUploadedFrameValid = false;
						break;
					default:
						break;
				}
				break;

			case SDL_APP_WILLENTERFOREGROUND:
			case SDL_APP_DIDENTERFOREGROUND:
			case SDL_RENDER_TARGETS_RESET:
				MacUploadedFrameValid = false;
				break;

			case SDL_RENDER_DEVICE_RESET:
				mac_recreate_renderer_after_reset();
				break;

			case SDL_QUIT:
				MacQuitRequested = true;
				mac_queue_message((HWND)(intptr_t)1, WM_DESTROY, 0, 0);
				break;

			case SDL_MOUSEMOTION: {
#if defined(RA_MOBILE_TOUCH)
				RA95_SetMobileTouchMode(0);
#endif
				int x = event.motion.x;
				int y = event.motion.y;
				mac_to_logical_point(&x, &y);
				mac_queue_mouse_motion(x, y);
				break;
			}

			case SDL_MOUSEBUTTONDOWN:
			case SDL_MOUSEBUTTONUP: {
#if defined(RA_MOBILE_TOUCH)
				RA95_SetMobileTouchMode(0);
#endif
				int vk = mac_vk_from_button(event.button.button);
				if (!vk) {
					break;
				}
				int x = event.button.x;
				int y = event.button.y;
				mac_to_logical_point(&x, &y);
				mac_queue_mouse_button(vk, event.type == SDL_MOUSEBUTTONDOWN, x, y);
				break;
			}

#if defined(RA_MOBILE_TOUCH)
			case SDL_FINGERDOWN: {
				RA95_SetMobileTouchMode(1);
				/*
				**	If the IME was dismissed while a name/save prompt is still
				**	waiting (for example after minimizing the app), let a tap
				**	bring the keyboard back.
				*/
				if (MacMobileTextInputActive && MacWindow && !SDL_IsScreenKeyboardShown(MacWindow)) {
					mac_mobile_show_text_input();
				}
				float window_x = 0.0f;
				float window_y = 0.0f;
				mobile_touch_window_point(&event.tfinger, &window_x, &window_y);
				int x = 0;
				int y = 0;
				bool inside = mobile_logical_point(event.tfinger.x, event.tfinger.y, &x, &y);
				int map_x = 0;
				int map_y = 0;
				int map_w = 0;
				int map_h = 0;
				bool map_active = mac_tactical_map_rect(&map_x, &map_y, &map_w, &map_h);
				int started_in_map = map_active && x >= map_x && x < map_x + map_w &&
					y >= map_y && y < map_y + map_h;
				bool first_finger = MobileCameraFingerCount == 0;
				unsigned long now = (unsigned long)mac_now_ms();
				/*
				**	Track every finger for multi-finger tap detection, including
				**	fingers ignored by the camera while a selection drag is active,
				**	so the matching FINGERUP always balances the count.
				*/
				MobilePinch_Down(&MobilePinch, (long long)event.tfinger.fingerId, window_x, window_y, now, MacTacticalZoom);
				/*
				**	While a one-finger drag is selecting, additional fingers
				**	must not turn it into a pinch or cancel the rubber band.
				*/
				if (!first_finger && MobileTouch.primary_active && MobileTouch.left_down) {
					break;
				}
				MobileCameraFinger *finger = mobile_camera_add_finger((long long)event.tfinger.fingerId,
					window_x, window_y, now, started_in_map);
				if (!finger) {
					break;
				}
				if (first_finger) {
					MobileCameraPrimaryId = finger->id;
					MobileCameraPrimaryStartedInMap = started_in_map != 0;
					MobileCameraCameraOnly = !inside;
					MobileCameraMultiTouchUsed = false;
					MobileCameraPinchActive = false;
					MobileCameraLastMidValid = false;
					if (inside) {
						MobileTouchGestureOutput out;
						MobileTouchGesture_Begin(&MobileTouch, finger->id, x, y, now, &out);
						mobile_queue_touch_output(&out);
					}
				} else {
					if (!MobileCameraCameraOnly) {
						MobileTouchGestureOutput out;
						MobileTouchGesture_Begin(&MobileTouch, finger->id, x, y, now, &out);
						mobile_queue_touch_output(&out);
					}
					MobileCameraMultiTouchUsed = true;
					if (MobileCameraFingerCount == 2) {
						mobile_camera_begin_pinch();
					}
				}
				break;
			}

			case SDL_FINGERMOTION: {
				RA95_SetMobileTouchMode(1);
				float window_x = 0.0f;
				float window_y = 0.0f;
				mobile_touch_window_point(&event.tfinger, &window_x, &window_y);
				MobileCameraFinger *finger = mobile_camera_find_finger((long long)event.tfinger.fingerId);
				if (!finger) {
					break;
				}
				finger->x = window_x;
				finger->y = window_y;

				/* Keep the tap tracker's travel accounting current. */
				float pinch_scale = MacTacticalZoom;
				float pinch_mid_x = 0.0f;
				float pinch_mid_y = 0.0f;
				float pinch_mid_dx = 0.0f;
				float pinch_mid_dy = 0.0f;
				MobilePinch_Move(&MobilePinch, (long long)event.tfinger.fingerId, window_x, window_y,
					&pinch_scale, &pinch_mid_x, &pinch_mid_y, &pinch_mid_dx, &pinch_mid_dy);

				if (MobileCameraFingerCount >= 2) {
					mobile_camera_apply_pinch();
					break;
				}
				if (MobileCameraCameraOnly || MobileCameraMultiTouchUsed) {
					break;
				}
				if (!MobileTouch.primary_active || finger->id != MobileTouch.primary_finger) {
					break;
				}

				int x = 0;
				int y = 0;
				mobile_logical_point(event.tfinger.x, event.tfinger.y, &x, &y);
				mobile_camera_clamp_drag_point(finger->id, &x, &y);
				MobileTouchGestureOutput out;
				MobileTouchGesture_Move(&MobileTouch, (long long)event.tfinger.fingerId, x, y, &out);
				mobile_queue_touch_output(&out);
				break;
			}

			case SDL_FINGERUP: {
				RA95_SetMobileTouchMode(1);
				int x = 0;
				int y = 0;
				mobile_logical_point(event.tfinger.x, event.tfinger.y, &x, &y);
				MobileCameraFinger *finger = mobile_camera_find_finger((long long)event.tfinger.fingerId);
				/*
				**	Quick multi-finger taps: two fingers = right click (deselect),
				**	two quick two-finger taps = show the whole frame again.
				*/
				if (MobilePinch_BothActive(&MobilePinch)) {
					unsigned long now = (unsigned long)mac_now_ms();
					int tap_fingers = MobilePinch_EndTapFingers(&MobilePinch, now);
					if (tap_fingers == 3) {
						/* A quick three-finger tap shows the whole frame again. */
						mobile_reset_zoom();
					} else if (tap_fingers == 2 && MobileTouch.primary_active &&
							MobileCameraPrimaryStartedInMap) {
						/*
						**	A quick two-finger tap is a plain move (matching the
						**	CnC-Port Android gesture). Long press remains the
						**	right-click/deselect gesture.
						*/
						if (mobile_tap_fingers_stationary()) {
							mobile_queue_plain_move_click(MobileTouch.start_x, MobileTouch.start_y);
						}
					} else {
						mobile_snap_zoom_if_nearly_unzoomed();
					}
				}
				if (MobilePinch.max_down == 1) MobilePinch.had_tap = 0;
				MobilePinch_Up(&MobilePinch, (long long)event.tfinger.fingerId);

				bool movie_tap = InMovie && MobileTouchGesture_IsTapEnd(&MobileTouch,
					(long long)event.tfinger.fingerId, x, y);
				if (movie_tap) {
					MobileTouchGesture_Init(&MobileTouch);
					mac_queue_key_pulse(VK_ESCAPE);
				} else if (!MobileCameraCameraOnly) {
					if (finger && MobileTouch.primary_active && finger->id == MobileTouch.primary_finger) {
						mobile_camera_clamp_drag_point(finger->id, &x, &y);
					}
					MobileTouchGestureOutput out;
					MobileTouchGesture_End(&MobileTouch, (long long)event.tfinger.fingerId, x, y, &out);
					mobile_queue_touch_output(&out);
				}
				if (finger) {
					mobile_camera_remove_finger((long long)event.tfinger.fingerId);
				}
				if (MobileCameraFingerCount < 2) {
					mobile_camera_end_pinch();
					mobile_snap_zoom_if_nearly_unzoomed();
				}
				if (MobileCameraFingerCount == 0) {
					MobileCameraPrimaryId = 0;
					MobileCameraPrimaryStartedInMap = false;
					MobileCameraCameraOnly = false;
					MobileCameraMultiTouchUsed = false;
				}
				break;
			}

			case SDL_MULTIGESTURE:
				if (MobileTouch.secondary_active) {
					MobilePan_IgnoreMultiGestureCenter(&MobilePan, event.mgesture.x, event.mgesture.y, MacWidth, MacHeight, 0, 0);
				}
				break;
#endif

			case SDL_TEXTINPUT:
#if defined(RA_MOBILE_TOUCH)
				if (MacMobileTextInputActive) {
					mobile_inject_text_event(event.text.text);
				}
#endif
				break;

			case SDL_KEYDOWN:
			case SDL_KEYUP: {
				if (event.type == SDL_KEYDOWN && !event.key.repeat &&
						(event.key.keysym.sym == SDLK_RETURN || event.key.keysym.sym == SDLK_KP_ENTER) &&
						(event.key.keysym.mod & (KMOD_GUI | KMOD_ALT))) {
					MacSDL_SetFullscreen(!MacFullscreen);
					break;
				}
				int vk = mac_vk_from_sdl(event.key.keysym.sym);
				if (!vk) {
					break;
				}
#if defined(RA_MOBILE_TOUCH)
				/*
				**	Android's IME delivers both low-level key events and
				**	SDL_TEXTINPUT for committed text. Use the text event for
				**	printable characters so shift state and case survive, and
				**	ignore the duplicate virtual key events.
				*/
				if (MacMobileTextInputActive &&
						(mobile_ime_key_is_text(vk) || mobile_ime_key_is_modifier(vk))) {
					break;
				}
#endif
				MacKeyState[vk & 0xFF] = (event.type == SDL_KEYDOWN) ? 1 : 0;
				mac_update_modifier_state();
				mac_queue_message((HWND)(intptr_t)1, event.type == SDL_KEYDOWN ? WM_KEYDOWN : WM_KEYUP, (WPARAM)vk, 0);
				break;
			}

			default:
				break;
		}
	}
#if defined(RA_MOBILE_TOUCH)
	mobile_camera_update();
#endif
	if (!MacPresenting) {
		mac_flush_pending_present();
	}
#if defined(RA_MOBILE_TOUCH)
	mobile_idle_delay(allow_idle_delay, saw_sdl_event);
#endif
}

void MacSDL_PumpEvents(void)
{
	mac_sdl_pump_events(true);
}

bool MacSDL_QuitRequested(void)
{
	return MacQuitRequested;
}

bool MacSDL_TouchCursorHidden(void)
{
#if defined(RA_MOBILE_TOUCH)
	return MobileTouchCursorHidden;
#else
	return false;
#endif
}

bool MacSDL_InTimerPump(void)
{
	return MacInTimerPump;
}

int MacSDL_ConsumeMobilePointerDrag(int *x, int *y)
{
#if defined(RA_MOBILE_TOUCH)
	if (!MobilePointerDragCandidate) {
		return 0;
	}
	MobilePointerDragCandidate = false;
	if (x) {
		*x = MobilePointerDragStartX;
	}
	if (y) {
		*y = MobilePointerDragStartY;
	}
	return 1;
#else
	(void)x;
	(void)y;
	return 0;
#endif
}

int MacSDL_ConsumeMobilePlainMove(void)
{
#if defined(RA_MOBILE_TOUCH)
	if (!MobilePlainMoveCandidate) {
		return 0;
	}
	MobilePlainMoveCandidate = false;
	return 1;
#else
	return 0;
#endif
}

static void mac_destroy_overlay_texture(void)
{
	if (MacOverlayTexture) {
		SDL_DestroyTexture(MacOverlayTexture);
		MacOverlayTexture = 0;
	}
	MacOverlayDirty = true;
}

/*
**	Draw the captured message/reminder pixels over the current frame at their
**	original pixel size and position (transparent where no message was drawn).
*/
static void mac_draw_message_overlay(SDL_Rect const &destination, int width, int height)
{
	if (!MacOverlayActive || MacOverlayWidth != width || MacOverlayHeight != height ||
			!MacOverlayPixels || MacOverlayMaxX < MacOverlayMinX ||
			MacOverlayMaxY < MacOverlayMinY) {
		return;
	}
	int needed = width * height;
	if (!MacOverlayTexture) {
		MacOverlayTexture = SDL_CreateTexture(MacRenderer, SDL_PIXELFORMAT_ARGB8888,
			SDL_TEXTUREACCESS_STREAMING, width, height);
		if (!MacOverlayTexture) {
			return;
		}
		SDL_SetTextureBlendMode(MacOverlayTexture, SDL_BLENDMODE_BLEND);
		MacOverlayDirty = true;
	}
	if ((size_t)needed > MacOverlayARGBPixels) {
		uint32_t *new_argb = (uint32_t *)realloc(MacOverlayARGB,
			(size_t)needed * sizeof(uint32_t));
		if (!new_argb) {
			return;
		}
		MacOverlayARGB = new_argb;
		MacOverlayARGBPixels = (size_t)needed;
	}
	if (MacOverlayDirty) {
		for (int index = 0; index < needed; ++index) {
			unsigned char value = MacOverlayPixels[index];
			MacOverlayARGB[index] = value ? MacPalette[value] : 0;
		}
		if (SDL_UpdateTexture(MacOverlayTexture, 0, MacOverlayARGB,
				width * (int)sizeof(uint32_t)) == 0) {
			MacOverlayDirty = false;
		}
	}
	SDL_Rect source;
	source.x = MacOverlayMinX;
	source.y = MacOverlayMinY;
	source.w = MacOverlayMaxX - MacOverlayMinX + 1;
	source.h = MacOverlayMaxY - MacOverlayMinY + 1;
	SDL_Rect overlay_destination;
	overlay_destination.x = destination.x +
		(int)((long long)MacOverlayMinX * destination.w / width);
	overlay_destination.y = destination.y +
		(int)((long long)MacOverlayMinY * destination.h / height);
	overlay_destination.w = (int)((long long)source.w * destination.w / width);
	overlay_destination.h = (int)((long long)source.h * destination.h / height);
	if (overlay_destination.w < 1) overlay_destination.w = 1;
	if (overlay_destination.h < 1) overlay_destination.h = 1;
	SDL_RenderCopy(MacRenderer, MacOverlayTexture, &source, &overlay_destination);
}

/*
**	Draw one frame into the renderer. Returns false when the frame cannot be
**	rendered. The caller owns the MacPresenting guard, has already verified the
**	renderer and texture are available, and calls SDL_RenderPresent itself.
*/
static bool mac_render_frame_now(unsigned char const *pixels, int width, int height, int pitch)
{
#if defined(RA_MOBILE_TOUCH)
	bool apply_zoom = false;
	bool map_view = false;
	int map_x = 0;
	int map_y = 0;
	int map_w = 0;
	int map_h = 0;
	int crop_x = 0;
	int crop_y = 0;
	int crop_w = 0;
	int crop_h = 0;
	map_view = mobile_zoom_applies() && width == MacWidth && height == MacHeight &&
		mac_tactical_map_rect(&map_x, &map_y, &map_w, &map_h);
	apply_zoom = map_view && MacTacticalZoom > MOBILE_CAMERA_MIN_ZOOM + 0.0001f;
	if (apply_zoom && !mac_visible_map_rect(&crop_x, &crop_y, &crop_w, &crop_h)) {
		apply_zoom = false;
	}
#endif

	RAAspectViewport viewport = mac_renderer_viewport(width, height);
	SDL_Rect destination;
	destination.x = viewport.x;
	destination.y = viewport.y;
	destination.w = viewport.w;
	destination.h = viewport.h;
	if (destination.w <= 0 || destination.h <= 0) {
		return false;
	}

	/*
	**	Reuse the texture when the palette-indexed frame and palette have not
	**	changed. The draw and present below still run every call, so game
	**	timing and presentation cadence are unaffected.
	*/
	if (!MacUploadedFrameValid ||
			!mac_frame_matches_uploaded(pixels, width, height, pitch)) {
		int needed = width * height;
		if (needed > MacFramePixels) {
			uint32_t *new_frame = (uint32_t *)realloc(MacFrame, (size_t)needed * sizeof(uint32_t));
			if (!new_frame) {
				return false;
			}
			MacFrame = new_frame;
			MacFramePixels = needed;
		}
		for (int y = 0; y < height; ++y) {
			unsigned char const *src = pixels + (y * pitch);
			uint32_t *dst = MacFrame + (y * width);
			for (int x = 0; x < width; ++x) {
				dst[x] = MacPalette[src[x]];
			}
		}
		if (SDL_UpdateTexture(MacTexture, 0, MacFrame, width * (int)sizeof(uint32_t)) == 0) {
			mac_remember_uploaded_frame(pixels, width, height, pitch);
		} else {
			MacUploadedFrameValid = false;
		}
	}

	SDL_SetRenderDrawColor(MacRenderer, 0, 0, 0, 255);
	SDL_RenderClear(MacRenderer);
	SDL_RenderCopy(MacRenderer, MacTexture, 0, &destination);
#if defined(RA_MOBILE_TOUCH)
	/*
	**	The full frame is already on the GPU. Draw the zoomed tactical crop as
	**	one GPU-scaled overlay instead of remapping pixels on the CPU, and only
	**	inside the tactical viewport so the sidebar/HUD stay unscaled.
	*/
	if (apply_zoom &&
			map_x >= 0 && map_y >= 0 && map_w > 0 && map_h > 0 &&
			map_x + map_w <= width && map_y + map_h <= height &&
			crop_x >= 0 && crop_y >= 0 && crop_w > 0 && crop_h > 0 &&
			crop_x + crop_w <= width && crop_y + crop_h <= height) {
		SDL_Rect source;
		source.x = crop_x;
		source.y = crop_y;
		source.w = crop_w;
		source.h = crop_h;
		SDL_FRect map_destination;
		map_destination.x = destination.x +
			(float)map_x * (float)destination.w / (float)width;
		map_destination.y = destination.y +
			(float)map_y * (float)destination.h / (float)height;
		map_destination.w = (float)map_w * (float)destination.w / (float)width;
		map_destination.h = (float)map_h * (float)destination.h / (float)height;
		SDL_RenderCopyF(MacRenderer, MacTexture, &source, &map_destination);
	}
	/*
	**	The message text was removed from the tactical page, so draw the
	**	captured overlay at its original position/size for every live
	**	tactical view (zoomed or not). It is hidden while dialogs or movies
	**	are active because those are not a live tactical view.
	*/
	if (map_view) {
		mac_draw_message_overlay(destination, width, height);
	}
#endif
	return true;
}

/*
**	Remember the newest frame when a present is coalesced. The legacy engine
**	draws to the primary surface through many small Lock/Unlock/Blt calls (for
**	example every letter on the score screen); presenting each one would block
**	on vsync per operation. Keep a copy of the latest frame instead; it is
**	presented once the refresh interval has elapsed.
*/
static bool mac_remember_pending_present(unsigned char const *pixels, int width, int height, int pitch)
{
	size_t needed = (size_t)width * (size_t)height;
	if (needed > MacPendingFrameBytes) {
		unsigned char *new_frame = (unsigned char *)realloc(MacPendingFrame, needed);
		if (!new_frame) {
			MacPresentPending = false;
			return false;
		}
		MacPendingFrame = new_frame;
		MacPendingFrameBytes = needed;
	}
	if (!MacPendingFrame) {
		MacPresentPending = false;
		return false;
	}
	for (int y = 0; y < height; ++y) {
		memcpy(MacPendingFrame + (size_t)y * (size_t)width,
			pixels + (size_t)y * (size_t)pitch, (size_t)width);
	}
	MacPendingWidth = width;
	MacPendingHeight = height;
	MacPendingPitch = width;
	MacPresentPending = true;
	return true;
}

/*
**	Present the coalesced frame once enough time has passed since the last
**	present. Runs from the event/message pump so a deferred final frame still
**	reaches the screen while the engine waits for input.
*/
static void mac_flush_pending_present(void)
{
	if (!MacPresentPending || MacPresenting || !MacRenderer || !MacTexture) {
		return;
	}
	if (MacMainThread && SDL_ThreadID() != MacMainThread) {
		return;
	}
	DWORD now = mac_now_ms();
	if (MacLastPresentMs != 0 && (DWORD)(now - MacLastPresentMs) < MAC_PRESENT_MIN_INTERVAL_MS) {
		return;
	}
	MacPresenting = true;
	if (mac_render_frame_now(MacPendingFrame, MacPendingWidth, MacPendingHeight, MacPendingPitch)) {
		SDL_RenderPresent(MacRenderer);
		MacPresentPending = false;
		MacLastPresentMs = now;
	}
	MacPresenting = false;
}

void MacSDL_Present8(unsigned char const *pixels, int width, int height, int pitch)
{
	if (!pixels || width <= 0 || height <= 0) {
		return;
	}
	if (MacMainThread && SDL_ThreadID() != MacMainThread) {
		return;
	}
	if (MacPresenting) {
		return;
	}

	MacPresenting = true;
	mac_sdl_pump_events(false);
	if (!MacRenderer || !MacTexture) {
		MacPresenting = false;
		return;
	}

	/*
	**	Coalesce presents. The legacy engine draws directly to the primary
	**	surface in many small Lock/Unlock/Blt operations. Presenting on every
	**	operation blocks on vsync once per operation and turns score-screen
	**	animations (and any other direct-to-screen drawing) into a crawl.
	**	Keep only the newest frame and present at most once per refresh.
	*/
	DWORD now = mac_now_ms();
	if (MacLastPresentMs != 0 &&
			(DWORD)(now - MacLastPresentMs) < MAC_PRESENT_MIN_INTERVAL_MS) {
		if (mac_remember_pending_present(pixels, width, height, pitch)) {
			MacPresenting = false;
			return;
		}
	}
	if (!mac_render_frame_now(pixels, width, height, pitch)) {
		MacPresenting = false;
		return;
	}
	SDL_RenderPresent(MacRenderer);
	MacPresentPending = false;
	MacLastPresentMs = now;
	MacPresenting = false;
}

/*
**	Message/reminder overlay capture. Called by GScreenClass::Render around
**	Session.Messages.Draw(). The diff between the two frames is the message
**	text layer (0 = transparent).
*/
extern "C" void RA95_MobileMessageOverlayBegin(unsigned char const *pixels, int width, int height, int pitch)
{
	if (!pixels || width <= 0 || height <= 0 || pitch < width) {
		MacOverlaySnapshotWidth = 0;
		MacOverlaySnapshotHeight = 0;
		return;
	}
	size_t needed = (size_t)width * (size_t)height;
	if (needed > MacOverlaySnapshotBytes) {
		unsigned char *new_snapshot = (unsigned char *)realloc(MacOverlaySnapshot, needed);
		if (!new_snapshot) {
			MacOverlaySnapshotWidth = 0;
			MacOverlaySnapshotHeight = 0;
			return;
		}
		MacOverlaySnapshot = new_snapshot;
		MacOverlaySnapshotBytes = needed;
	}
	for (int y = 0; y < height; ++y) {
		memcpy(MacOverlaySnapshot + (size_t)y * (size_t)width,
			pixels + (size_t)y * (size_t)pitch, (size_t)width);
	}
	MacOverlaySnapshotWidth = width;
	MacOverlaySnapshotHeight = height;
}

extern "C" void RA95_MobileMessageOverlayEnd(unsigned char *pixels, int width, int height, int pitch)
{
	if (!pixels || width <= 0 || height <= 0 || pitch < width ||
			width != MacOverlaySnapshotWidth || height != MacOverlaySnapshotHeight ||
			!MacOverlaySnapshot) {
		MacOverlayActive = false;
		MacOverlayDirty = true;
		return;
	}
	size_t needed = (size_t)width * (size_t)height;
	if (needed > MacOverlayPixelsBytes) {
		unsigned char *new_pixels = (unsigned char *)realloc(MacOverlayPixels, needed);
		if (!new_pixels) {
			MacOverlayActive = false;
			MacOverlayDirty = true;
			return;
		}
		MacOverlayPixels = new_pixels;
		MacOverlayPixelsBytes = needed;
	}
	bool changed = (MacOverlayWidth != width || MacOverlayHeight != height);
	if (changed) {
		memset(MacOverlayPixels, 0, needed);
	}
	int min_x = width;
	int min_y = height;
	int max_x = -1;
	int max_y = -1;
	for (int y = 0; y < height; ++y) {
		unsigned char const *after_row = pixels + (size_t)y * (size_t)pitch;
		unsigned char const *before_row = MacOverlaySnapshot + (size_t)y * (size_t)width;
		unsigned char *overlay_row = MacOverlayPixels + (size_t)y * (size_t)width;
		for (int x = 0; x < width; ++x) {
			unsigned char value = 0;
			if (after_row[x] != before_row[x]) {
				value = after_row[x];
			}
			if (overlay_row[x] != value) {
				overlay_row[x] = value;
				changed = true;
			}
			if (value) {
				if (x < min_x) min_x = x;
				if (x > max_x) max_x = x;
				if (y < min_y) min_y = y;
				if (y > max_y) max_y = y;
			}
		}
	}
	MacOverlayWidth = width;
	MacOverlayHeight = height;
	bool active = (max_x >= min_x && max_y >= min_y);
	if (active) {
		MacOverlayMinX = min_x;
		MacOverlayMinY = min_y;
		MacOverlayMaxX = max_x;
		MacOverlayMaxY = max_y;
	}
	if (changed || active != MacOverlayActive) {
		MacOverlayActive = active;
		MacOverlayDirty = true;
	}
	/*
	**	Remove the message text from the tactical page. The overlay is the only
	**	place the text is drawn now, so the zoomed crop of the page cannot show
	**	a second, scaled copy of it.
	*/
	for (int y = 0; y < height; ++y) {
		memcpy(pixels + (size_t)y * (size_t)pitch,
			MacOverlaySnapshot + (size_t)y * (size_t)width, (size_t)width);
	}
}

extern "C" void RA95_MobileStartTextInput(void)
{
#if defined(RA_MOBILE_TOUCH)
	if (MacMobileTextInputActive) {
		return;
	}
	MacMobileTextInputActive = true;
	mac_mobile_show_text_input();
#endif
}

extern "C" void RA95_MobileStopTextInput(void)
{
#if defined(RA_MOBILE_TOUCH)
	if (!MacMobileTextInputActive) {
		return;
	}
	MacMobileTextInputActive = false;
	SDL_StopTextInput();
	SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "0");
#endif
}

extern "C" BOOL MacWin_PeekMessage(MSG *msg, HWND, UINT, UINT, UINT remove)
{
	mac_sdl_pump_events(true);
	return mac_pop_message(msg, (remove & PM_REMOVE) != 0);
}

extern "C" BOOL MacWin_GetMessage(MSG *msg, HWND, UINT, UINT)
{
	mac_sdl_pump_events(true);
	if (!mac_pop_message(msg, true)) {
		return FALSE;
	}
	return msg && msg->message == WM_QUIT ? FALSE : TRUE;
}

extern "C" BOOL MacWin_TranslateMessage(MSG const *)
{
	return TRUE;
}

extern "C" LRESULT MacWin_DispatchMessage(MSG const *msg)
{
	if (!msg) {
		return 0;
	}
	bool previous = MacUnmodifiedKeyDispatch;
	MacUnmodifiedKeyDispatch = MobileKeyMessage_IsUnmodified(msg->message, msg->lParam) != 0;
	LRESULT result = Windows_Procedure(msg->hwnd, msg->message, msg->wParam, msg->lParam);
	MacUnmodifiedKeyDispatch = previous;
	return result;
}

extern "C" BOOL MacWin_PostMessage(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
	return mac_queue_message(hwnd, message, wparam, lparam);
}

extern "C" void MacWin_PostQuitMessage(int code)
{
	mac_queue_message((HWND)(intptr_t)1, WM_QUIT, (WPARAM)code, 0);
}

extern "C" short MacWin_GetAsyncKeyState(int key)
{
	key &= 0xFF;
	return MacKeyState[key] ? (short)0x8000 : 0;
}

extern "C" short MacWin_GetKeyState(int key)
{
	key &= 0xFF;
	short state = MacKeyState[key] ? (short)0x8000 : 0;
	if (MacToggleState[key]) {
		state |= (short)0x0009;
	}
	return MobileKeyMessage_FilterKeyState(MacUnmodifiedKeyDispatch, key, state);
}

extern "C" int MacWin_ToAscii(UINT virt_key, UINT, BYTE const *key_state, LPWORD trans_key, UINT)
{
	if (mac_state_down(key_state, VK_CONTROL) || mac_state_down(key_state, VK_MENU)) {
		return 0;
	}
	return mac_ascii_from_vk(virt_key, key_state, trans_key);
}

extern "C" BOOL MacWin_GetCursorPos(LPPOINT point)
{
	if (point) {
		*point = MacMousePoint;
	}
	return TRUE;
}
