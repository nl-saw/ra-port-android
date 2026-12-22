#ifndef RA_MOBILE_BRIDGE_H
#define RA_MOBILE_BRIDGE_H

#ifdef __cplusplus
extern "C" {
#endif

/*
**	Return the current tactical-map rectangle in logical game pixels.
**	Returns false when the game is not showing an interactive tactical view.
*/
int RA95_GetTacticalViewport(int *x, int *y, int *w, int *h);

/*
**	Touch input takes over camera scrolling from the legacy mouse-edge logic.
**	Mouse input switches back to the legacy behavior.
*/
void RA95_SetMobileTouchMode(int enabled);
int RA95_MobileTouchMode(void);

/*
**	Move the tactical camera by the requested view displacement in native
**	game pixels. Positive X/Y move the view east/south.
*/
void RA95_MobilePanView(float dx, float dy);

/*
**	Ask the game to present the current frame even if only the port-side zoom
**	crop/scale changed and no legacy map redraw was flagged.
*/
void RA95_MobileRequestRedraw(void);

/*
**	Show/hide the platform's on-screen keyboard while the game is waiting for
**	a text field (save-game description, hall-of-fame name, etc.).
*/
void RA95_MobileStartTextInput(void);
void RA95_MobileStopTextInput(void);

/*
**	Insert a key, with optional shift state, into the game's keyboard queue.
**	Used for characters committed by the on-screen keyboard.
*/
void RA95_MobileInjectKey(unsigned int vk, int shift);

/*
**	Mission/message overlay. The renderer is told the tactical page just
**	before and just after Session.Messages is drawn; the changed pixels become
**	a text layer shown on top of the zoomed tactical view at original size.
*/
void RA95_MobileMessageOverlayBegin(unsigned char const *pixels, int width, int height, int pitch);
void RA95_MobileMessageOverlayEnd(unsigned char const *pixels, int width, int height, int pitch);

#ifdef __cplusplus
}
#endif

#endif
