// Daniel DOOM: the 0.4 alpha's view drawn by 0.5's renderer (r_bridge04.c).
// Plain C types only: the recompiled 0.4 side includes this.
#ifndef R_BRIDGE04_H
#define R_BRIDGE04_H

typedef struct
{
	int sector, x, y, z, angle;     // fixed point; angle 0..8191
} nb_view_t;

int nb_startup(const char* wadpath, char** spritenames);
int nb_key(void);
void nb_layout(int outw, int outh);
int nb_loadmap(const char* name);
int nb_numsectors(void);
int nb_numsides(void);
int nb_numlines(void);
void nb_side_textures(int i, int* top, int* mid, int* bottom);
void nb_sector_textures(int i, int* floorpic, int* ceilpic);
void nb_tic_begin(void);
void nb_set_sector(int i, int floor, int ceil, int floorpic, int ceilpic, int light);
void nb_set_side(int i, int top, int mid, int bottom);
void nb_set_extralight(int light);
void nb_add_thing(unsigned key, int sector, int x, int y, int z, int angle, int sprite, int frame);
const unsigned char* nb_render(int frac, const nb_view_t* from, const nb_view_t* to, int* w, int* h);
void nb_view_rect(int* vx, int* vy, int* vw, int* vh);

void nb_args(int argc, char** argv);
void* nb_create_window(const char* title, int w, int h, unsigned flags);
void nb_resize(void);
void nb_present(const unsigned char* idx, const unsigned char* pal, int has3d);
void nb_set_gamma(float g);
void nb_set_flat(int flat, int pic);

// provided by the other side
void nb_error(const char* msg);

#endif
