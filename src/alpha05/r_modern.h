// Daniel DOOM: the 0.5 alpha's 3D view at the display's own resolution.
#ifndef __R_MODERN_H__
#define __R_MODERN_H__

typedef struct
{
	int x, y, w, h;                 // the 3D view on the display, top-left origin
	int pagex, pagey, pagew, pageh; // the 320x200 screen on the display
	int wx, wy, ww, wh;             // the view's area in the 320x200 screen
} modernrect_t;

typedef struct
{
	int has3d;
	modernrect_t view;
} modernpage_t;

extern int modernvideo;
extern int modern_outw, modern_outh;
extern byte modernkey;

void R_ModernInit(void);
void R_ModernLayout(void);
void R_ModernBeginFrame(void);
void R_ModernBlitPlayScreen(void);
void R_ModernPageDone(void);
modernpage_t* R_ModernShownPage(int startaddress);

void IO_GL_UploadView(const byte* pixels, int w, int h);

#endif
