// Daniel DOOM: frames between the 0.5 alpha's 35 game tics per second.
#ifndef __R_INTERP_H__
#define __R_INTERP_H__

extern int uncapped;

void R_InterpInit(void);
void R_InterpSnapshot(void);
void R_InterpReset(void);
fixed_t R_InterpFrac(void);
void R_InterpRenderView(void);
double IO_TicPosition(void);

#endif
