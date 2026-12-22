//
// Copyright(C) 2026 Daniel DOOM contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//    [Daniel DOOM] On-screen touch controls, drawn over the game.
//
//    Play: a floating stick on the left moves and strafes; dragging
//    anywhere on the right turns and looks (the FIRE button too, so a
//    thumb can fire and aim at once); buttons for fire, use, run,
//    weapons, map and menu.
//    Menus, title, intermission and finale: a d-pad, OK, BACK, Y and N.
//
//    The overlay hides as soon as a controller or keyboard is used and
//    comes back at the next touch.  The buttons send whatever keys the
//    player has bound to the actions.
//

#include <math.h>
#include <string.h>

#include "SDL.h"

#include "d_event.h"
#include "doomkeys.h"
#include "doomtype.h"
#include "i_joystick.h"
#include "i_touch.h"
#include "m_argv.h"
#include "m_controls.h"
#include "m_fixed.h"

// Set by the game: true while menus, title, intermission or finale are up.
int (*I_Touch_MenuMode) (void);
// ... and true on screens a tap moves on from (title, intermission):
// 2 where the game reads use or fire rather than a key (intermission,
// finale).
int (*I_Touch_StartScreen) (void);
int (*I_Touch_Typing) (void);
// A tap in a menu, on none of the buttons.
int (*I_Touch_MenuTap) (float x, float y);

// On Android always; elsewhere with -touch (a Windows tablet, or testing).
static int enabled;

int touch_look = 0;

// Touch controls drawn by someone else (the web page's): they report use
// through I_Touch_External, and the look and aim rules still apply.
static int external;

enum
{
    B_FIRE, B_USE, B_RUN, B_PREV, B_NEXT, B_MAP, B_MENU,
    B_UP, B_DOWN, B_LEFT, B_RIGHT, B_OK, B_BACK, B_YES, B_NO,
    NUM_BUTTONS
};

enum { SHAPE_TEXT, SHAPE_LEFT, SHAPE_RIGHT, SHAPE_UP, SHAPE_DOWN };

typedef struct
{
    const char *label;
    int shape;
    int menu;          // 1: shown in menu mode, 0: in play
    float cx, cy, r;   // pixels, set by Layout()
    int down;          // fingers holding it
    int key;           // the key it pressed, to let go of the same one
} button_t;

static button_t buttons[NUM_BUTTONS] = {
    [B_FIRE]  = {"FIRE", SHAPE_TEXT,  0},
    [B_USE]   = {"USE",  SHAPE_TEXT,  0},
    [B_RUN]   = {"RUN",  SHAPE_TEXT,  0},
    [B_PREV]  = {"",     SHAPE_LEFT,  0},
    [B_NEXT]  = {"",     SHAPE_RIGHT, 0},
    [B_MAP]   = {"MAP",  SHAPE_TEXT,  0},
    [B_MENU]  = {"MENU", SHAPE_TEXT,  0},
    [B_UP]    = {"",     SHAPE_UP,    1},
    [B_DOWN]  = {"",     SHAPE_DOWN,  1},
    [B_LEFT]  = {"",     SHAPE_LEFT,  1},
    [B_RIGHT] = {"",     SHAPE_RIGHT, 1},
    [B_OK]    = {"OK",   SHAPE_TEXT,  1},
    [B_BACK]  = {"BACK", SHAPE_TEXT,  1},
    [B_YES]   = {"Y",    SHAPE_TEXT,  1},
    [B_NO]    = {"N",    SHAPE_TEXT,  1},
};

enum { ROLE_NONE, ROLE_STICK, ROLE_TURN, ROLE_BUTTON, ROLE_TAP };

#define MAX_FINGERS 10

typedef struct
{
    SDL_FingerID id;
    int role;
    int button;        // ROLE_BUTTON
    int turns;         // also turns when dragged (FIRE)
    float x, y;        // last position, pixels
    float moved;       // ROLE_TAP: how far, pixels
} finger_t;

static finger_t fingers[MAX_FINGERS];

static SDL_Renderer *renderer;
// [Daniel DOOM] with Vulkan there is no SDL renderer: the overlay is kept
// as triangles, which the presenter draws over the frame
static SDL_Window *window;
static i_touch_vertex_t *tris;
static int num_tris_verts, max_tris_verts;

static void OutputSize(int *w, int *h)
{
    if (renderer != NULL)
    {
        SDL_GetRendererOutputSize(renderer, w, h);
    }
    else if (window != NULL)
    {
        SDL_GetWindowSizeInPixels(window, w, h);
    }
}

static void AddVertex(float x, float y, SDL_Color c)
{
    i_touch_vertex_t *v;

    if (num_tris_verts == max_tris_verts)
    {
        max_tris_verts = max_tris_verts ? max_tris_verts * 2 : 1024;
        tris = realloc(tris, max_tris_verts * sizeof(*tris));
    }
    v = &tris[num_tris_verts++];
    v->x = x;
    v->y = y;
    v->r = c.r;
    v->g = c.g;
    v->b = c.b;
    v->a = c.a;
}

// SDL_RenderGeometry, or the same triangles kept for the presenter
static void Geometry(const SDL_Vertex *v, int nv, const int *idx, int ni)
{
    int i;

    if (renderer != NULL)
    {
        SDL_RenderGeometry(renderer, NULL, v, nv, idx, ni);
        return;
    }
    if (idx == NULL)
    {
        for (i = 0; i < nv; i++)
        {
            AddVertex(v[i].position.x, v[i].position.y, v[i].color);
        }
        return;
    }
    for (i = 0; i < ni; i++)
    {
        AddVertex(v[idx[i]].position.x, v[idx[i]].position.y, v[idx[i]].color);
    }
}

static void FillRect(const SDL_FRect *r, SDL_Color c)
{
    SDL_Vertex v[4];
    static const int idx[6] = {0, 1, 2, 2, 1, 3};
    int i;

    if (renderer != NULL)
    {
        SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
        SDL_RenderFillRectF(renderer, r);
        return;
    }
    for (i = 0; i < 4; i++)
    {
        v[i].position.x = r->x + (i & 1 ? r->w : 0);
        v[i].position.y = r->y + (i & 2 ? r->h : 0);
        v[i].color = c;
    }
    Geometry(v, 4, idx, 6);
}

int I_Touch_Vertices(const i_touch_vertex_t **v)
{
    *v = tris;
    return num_tris_verts;
}
static int width = 1920, height = 1080;
static float unit;              // a hundredth of the screen's height
static int visible;
static int menumode = -1;
static int running;             // RUN is a toggle
static int stick_finger = -1;
static float stick_x0, stick_y0, stick_dx, stick_dy;
static int stick_was_active;
static float turn_x, turn_y;    // movement since the last tic, pixels

static float StickRadius(void) { return 12 * unit; }

static void Layout(void)
{
    float W = width, H = height, u;

    unit = u = H / 100.0f;

#define PLACE(b, x, y, rad) \
    buttons[b].cx = (x); buttons[b].cy = (y); buttons[b].r = (rad) * u

    PLACE(B_MENU,  12 * u,     11 * u,     8);
    PLACE(B_MAP,   32 * u,     11 * u,     8);
    PLACE(B_PREV,  W - 44 * u, 11 * u,     8);
    PLACE(B_NEXT,  W - 24 * u, 11 * u,     8);
    PLACE(B_RUN,   W - 16 * u, H - 58 * u, 8);
    PLACE(B_USE,   W - 47 * u, H - 15 * u, 10);
    PLACE(B_FIRE,  W - 20 * u, H - 27 * u, 14);

    PLACE(B_UP,    28 * u,     H - 46 * u, 9);
    PLACE(B_DOWN,  28 * u,     H - 14 * u, 9);
    PLACE(B_LEFT,  12 * u,     H - 30 * u, 9);
    PLACE(B_RIGHT, 44 * u,     H - 30 * u, 9);
    PLACE(B_OK,    W - 22 * u, H - 26 * u, 13);
    PLACE(B_BACK,  W - 22 * u, H - 60 * u, 9);
    PLACE(B_YES,   W - 52 * u, H - 14 * u, 8);
    PLACE(B_NO,    W - 52 * u, H - 36 * u, 8);
#undef PLACE
}

int I_Touch_Enabled(void)
{
    return enabled;
}

int I_Touch_Visible(void)
{
    return (enabled || external) && visible;
}

int I_Touch_LookOff(void)
{
    return I_Touch_Visible() && !touch_look;
}

void I_Touch_External(void)
{
    external = 1;
    visible = 1;
}

void I_Touch_Init(SDL_Renderer *r)
{
#ifdef __ANDROID__
    enabled = 1;
#else
    enabled = M_ParmExists("-touch") || M_ParmExists("-touchmouse");
#endif
    if (!enabled)
    {
        return;
    }
    renderer = r;
    window = NULL;
    OutputSize(&width, &height);
    Layout();
    {
        // hidden from the start only for a real controller (a phone's
        // tilt sensor counts as a joystick)
        int i;

        visible = 1;
        for (i = 0; i < SDL_NumJoysticks(); i++)
        {
            if (SDL_IsGameController(i))
            {
                visible = 0;
            }
        }
    }
}

void I_Touch_InitWindow(SDL_Window *w)
{
    I_Touch_Init(NULL);
    if (enabled)
    {
        window = w;
        OutputSize(&width, &height);
        Layout();
    }
}

//
// Sending input to the game
//

static void PostKey(int key, int down)
{
    event_t ev = {0};

    if (key <= 0)
    {
        return;
    }
    ev.type = down ? ev_keydown : ev_keyup;
    ev.data1 = key;
    ev.data2 = key;
    ev.data3 = down ? key : 0;
    D_PostEvent(&ev);
}

static int ButtonKey(int b)
{
    switch (b)
    {
        case B_FIRE:  return key_fire;
        case B_USE:   return key_use;
        case B_RUN:   return key_speed;
        case B_PREV:  return key_prevweapon;
        case B_NEXT:  return key_nextweapon;
        case B_MAP:   return key_map_toggle;
        case B_MENU:  return KEY_ESCAPE;
        case B_UP:    return KEY_UPARROW;
        case B_DOWN:  return KEY_DOWNARROW;
        case B_LEFT:  return KEY_LEFTARROW;
        case B_RIGHT: return KEY_RIGHTARROW;
        case B_OK:
            // An intermission or a finale moves on with use or fire,
            // read from the player's ticcmd, not with Enter.
            if (I_Touch_StartScreen != NULL && I_Touch_StartScreen() == 2)
            {
                return key_use > 0 ? key_use : key_fire;
            }
            return KEY_ENTER;
        case B_BACK:  return KEY_ESCAPE;
        case B_YES:   return 'y';
        case B_NO:    return 'n';
        default:      return 0;
    }
}

static void PressButton(int b)
{
    if (b == B_RUN)
    {
        running = !running;
        PostKey(ButtonKey(b), running);
        return;
    }
    if (buttons[b].down++ == 0)
    {
        buttons[b].key = ButtonKey(b);
        PostKey(buttons[b].key, 1);
    }
}

static void ReleaseButton(int b)
{
    if (b == B_RUN || buttons[b].down == 0)
    {
        return;
    }
    if (--buttons[b].down == 0)
    {
        PostKey(buttons[b].key, 0);
    }
}

// Let go of everything, as when the mode changes under the fingers.
static void ReleaseAll(void)
{
    int i;

    for (i = 0; i < MAX_FINGERS; i++)
    {
        if (fingers[i].role == ROLE_BUTTON)
        {
            ReleaseButton(fingers[i].button);
        }
        fingers[i].role = ROLE_NONE;
    }
    stick_finger = -1;
    stick_dx = stick_dy = 0;
    turn_x = turn_y = 0;
}

static int MenuMode(void)
{
    return I_Touch_MenuMode != NULL ? I_Touch_MenuMode() : 0;
}

static void CheckMode(void)
{
    int m = MenuMode();

    if (m != menumode)
    {
        ReleaseAll();
        menumode = m;
    }
}

//
// Touch events
//

// Which buttons are there: in play, in menus, and in a LAN game's waiting
// room BACK (mode 2) and the host's OK (mode 3).
static int Shown(int b)
{
    if (menumode >= 2)
    {
        return b == B_BACK || (b == B_OK && menumode == 3);
    }
    return buttons[b].menu == menumode;
}

static int ButtonAt(float x, float y)
{
    int i, best = -1;
    float bestd = 0;

    for (i = 0; i < NUM_BUTTONS; i++)
    {
        float dx, dy, d, reach;

        if (!Shown(i))
        {
            continue;
        }
        dx = x - buttons[i].cx;
        dy = y - buttons[i].cy;
        d = dx * dx + dy * dy;
        reach = buttons[i].r * 1.25f;   // a little slack for thumbs
        if (d <= reach * reach && (best < 0 || d < bestd))
        {
            best = i;
            bestd = d;
        }
    }
    return best;
}

static finger_t *FindFinger(SDL_FingerID id)
{
    int i;

    for (i = 0; i < MAX_FINGERS; i++)
    {
        if (fingers[i].role != ROLE_NONE && fingers[i].id == id)
        {
            return &fingers[i];
        }
    }
    return NULL;
}

static void FingerDown(const SDL_TouchFingerEvent *t)
{
    float x = t->x * width, y = t->y * height;
    finger_t *f = NULL;
    int i, b;

    for (i = 0; i < MAX_FINGERS; i++)
    {
        if (fingers[i].role == ROLE_NONE)
        {
            f = &fingers[i];
            break;
        }
    }
    if (f == NULL)
    {
        return;
    }

    f->id = t->fingerId;
    f->x = x;
    f->y = y;
    f->turns = 0;

    b = ButtonAt(x, y);
    if (b >= 0)
    {
        f->role = ROLE_BUTTON;
        f->button = b;
        f->turns = (b == B_FIRE);
        PressButton(b);
    }
    else if (menumode)
    {
        // Elsewhere in a menu: nothing, but brings the phone's keyboard
        // back while text is typed (the console, a save's name), as it
        // may have been put away; on the title screen or an intermission
        // a tap anywhere goes on, like a key.
        if (I_Touch_Typing != NULL && I_Touch_Typing())
        {
            SDL_StartTextInput();
        }
        else if (I_Touch_StartScreen != NULL && I_Touch_StartScreen())
        {
            f->role = ROLE_BUTTON;
            f->button = B_OK;
            PressButton(B_OK);
        }
        else
        {
            f->role = ROLE_TAP;     // on a menu's row, maybe
            f->moved = 0;
        }
    }
    else if (x < width * 0.4f && stick_finger < 0)
    {
        f->role = ROLE_STICK;
        stick_finger = (int) (f - fingers);
        stick_x0 = x;
        stick_y0 = y;
        stick_dx = stick_dy = 0;
    }
    else
    {
        f->role = ROLE_TURN;
    }
}

static void FingerMotion(const SDL_TouchFingerEvent *t)
{
    finger_t *f = FindFinger(t->fingerId);
    float x = t->x * width, y = t->y * height;

    if (f == NULL)
    {
        return;
    }

    if (f->role == ROLE_STICK)
    {
        float dx = x - stick_x0, dy = y - stick_y0;
        float len = sqrtf(dx * dx + dy * dy), r = StickRadius();

        if (len > r)
        {
            // Past the rim the stick follows the thumb, so turning
            // round to run the other way needs no lift.
            stick_x0 += dx * (len - r) / len;
            stick_y0 += dy * (len - r) / len;
            dx *= r / len;
            dy *= r / len;
        }
        stick_dx = dx;
        stick_dy = dy;
    }
    else if (f->role == ROLE_TURN || f->turns)
    {
        turn_x += x - f->x;
        turn_y += y - f->y;
    }
    else if (f->role == ROLE_TAP)
    {
        f->moved += fabsf(x - f->x) + fabsf(y - f->y);
    }

    f->x = x;
    f->y = y;
}

static void FingerUp(const SDL_TouchFingerEvent *t)
{
    finger_t *f = FindFinger(t->fingerId);

    if (f == NULL)
    {
        return;
    }
    if (f->role == ROLE_BUTTON)
    {
        ReleaseButton(f->button);
    }
    if (f->role == ROLE_STICK)
    {
        stick_finger = -1;
        stick_dx = stick_dy = 0;
    }
    if (f->role == ROLE_TAP && f->moved < 4 * unit && I_Touch_MenuTap != NULL
     && I_Touch_MenuTap(f->x / width, f->y / height))
    {
        PostKey(KEY_ENTER, 1);
        PostKey(KEY_ENTER, 0);
    }
    f->role = ROLE_NONE;
}

int I_Touch_Event(const SDL_Event *ev)
{
    if (!enabled)
    {
        // Someone else's touch controls: only notice the other inputs
        // taking over.
        if (external
         && (ev->type == SDL_KEYDOWN || ev->type == SDL_MOUSEBUTTONDOWN
          || ev->type == SDL_CONTROLLERBUTTONDOWN
          || ev->type == SDL_JOYBUTTONDOWN
          || (ev->type == SDL_CONTROLLERAXISMOTION
           && (ev->caxis.value > 16000 || ev->caxis.value < -16000))))
        {
            visible = 0;
        }
        return 0;
    }
    switch (ev->type)
    {
        case SDL_FINGERDOWN:
            visible = 1;
            CheckMode();
            FingerDown(&ev->tfinger);
            return 1;

        case SDL_FINGERMOTION:
            FingerMotion(&ev->tfinger);
            return 1;

        case SDL_FINGERUP:
            FingerUp(&ev->tfinger);
            return 1;

        case SDL_KEYDOWN:
        case SDL_KEYUP:
            // Android's back button (or gesture): the menu key.
            if (ev->key.keysym.scancode == SDL_SCANCODE_AC_BACK)
            {
                PostKey(KEY_ESCAPE, ev->type == SDL_KEYDOWN);
                return 1;
            }
            if (ev->type == SDL_KEYDOWN)
            {
                visible = 0;
            }
            return 0;

        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_JOYBUTTONDOWN:
            visible = 0;
            return 0;

        case SDL_CONTROLLERAXISMOTION:
            if (ev->caxis.value > 16000 || ev->caxis.value < -16000)
            {
                visible = 0;
            }
            return 0;

        case SDL_WINDOWEVENT:
            if (ev->window.event == SDL_WINDOWEVENT_SIZE_CHANGED
             && (renderer != NULL || window != NULL))
            {
                OutputSize(&width, &height);
                Layout();
            }
            if (ev->window.event == SDL_WINDOWEVENT_FOCUS_LOST)
            {
                ReleaseAll();
            }
            return 0;

        default:
            return 0;
    }
}

void I_Touch_Tic(void)
{
    int active;

    if (!enabled)
    {
        return;
    }
    CheckMode();

    if (menumode)
    {
        return;
    }

    active = stick_finger >= 0;
    if (active || stick_was_active)
    {
        event_t ev = {0};
        float r = StickRadius();

        use_analog = 1;
        ev.type = ev_joystick;
        ev.data3 = (int) (stick_dy / r * FRACUNIT);
        ev.data4 = (int) (stick_dx / r * FRACUNIT);
        D_PostEvent(&ev);
    }
    stick_was_active = active;

    if (!touch_look)
    {
        turn_y = 0;
    }
    if (turn_x != 0 || turn_y != 0)
    {
        // Screen heights to mouse units: a drag the height of the screen
        // turns about half way round at the default mouse speed.
        int mx = (int) (turn_x / height * 4000);
        int my = touch_look ? (int) (-turn_y / height * 2500) : 0;

        if (mx != 0 || my != 0)
        {
            event_t ev = {0};

            ev.type = ev_mouse;
            ev.data2 = mx;
            ev.data3 = my;
            D_PostEvent(&ev);
            turn_x -= mx * height / 4000.0f;
            turn_y += my * height / 2500.0f;
        }
    }
}

//
// Drawing
//

// A 5x7 font for the labels.
static const struct { char c; unsigned char rows[7]; } font[] = {
    {'A', {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}},
    {'B', {0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e}},
    {'C', {0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e}},
    {'E', {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f}},
    {'F', {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10}},
    {'I', {0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
    {'M', {0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e}},
    {'P', {0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10}},
    {'R', {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11}},
    {'S', {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e}},
    {'Y', {0x11, 0x11, 0x0a, 0x04, 0x04, 0x04, 0x04}},
};

static void DrawText(const char *s, float cx, float cy, float px, SDL_Color ink)
{
    int n = (int) strlen(s), i, row, col, g;
    float x0 = cx - (n * 6 - 1) * px / 2, y0 = cy - 7 * px / 2;

    for (i = 0; i < n; i++)
    {
        for (g = 0; g < (int) (sizeof(font) / sizeof(font[0])); g++)
        {
            if (font[g].c == s[i])
            {
                break;
            }
        }
        if (g == (int) (sizeof(font) / sizeof(font[0])))
        {
            continue;
        }
        for (row = 0; row < 7; row++)
        {
            for (col = 0; col < 5; col++)
            {
                if (font[g].rows[row] & (0x10 >> col))
                {
                    SDL_FRect r = {x0 + (i * 6 + col) * px, y0 + row * px,
                                   px, px};
                    FillRect(&r, ink);
                }
            }
        }
    }
}

#define SEGMENTS 32

static void DrawDisc(float cx, float cy, float r, SDL_Color c)
{
    SDL_Vertex v[SEGMENTS + 1];
    int idx[SEGMENTS * 3];
    int i;

    v[0].position.x = cx;
    v[0].position.y = cy;
    v[0].color = c;
    for (i = 0; i < SEGMENTS; i++)
    {
        float a = i * 2 * (float) M_PI / SEGMENTS;

        v[i + 1].position.x = cx + r * cosf(a);
        v[i + 1].position.y = cy + r * sinf(a);
        v[i + 1].color = c;
        idx[i * 3] = 0;
        idx[i * 3 + 1] = i + 1;
        idx[i * 3 + 2] = (i + 1) % SEGMENTS + 1;
    }
    Geometry(v, SEGMENTS + 1, idx, SEGMENTS * 3);
}

static void DrawRing(float cx, float cy, float r, float w, SDL_Color c)
{
    SDL_Vertex v[SEGMENTS * 2];
    int idx[SEGMENTS * 6];
    int i;

    for (i = 0; i < SEGMENTS; i++)
    {
        float a = i * 2 * (float) M_PI / SEGMENTS;
        int n = (i + 1) % SEGMENTS;

        v[i * 2].position.x = cx + r * cosf(a);
        v[i * 2].position.y = cy + r * sinf(a);
        v[i * 2 + 1].position.x = cx + (r - w) * cosf(a);
        v[i * 2 + 1].position.y = cy + (r - w) * sinf(a);
        v[i * 2].color = v[i * 2 + 1].color = c;
        idx[i * 6] = i * 2;
        idx[i * 6 + 1] = i * 2 + 1;
        idx[i * 6 + 2] = n * 2;
        idx[i * 6 + 3] = n * 2;
        idx[i * 6 + 4] = i * 2 + 1;
        idx[i * 6 + 5] = n * 2 + 1;
    }
    Geometry(v, SEGMENTS * 2, idx, SEGMENTS * 6);
}

static void DrawArrow(float cx, float cy, float s, int shape, SDL_Color c)
{
    // Pointing right, then turned.
    float pts[3][2] = {{0.6f, 0}, {-0.4f, -0.6f}, {-0.4f, 0.6f}};
    SDL_Vertex v[3];
    int i;

    for (i = 0; i < 3; i++)
    {
        float x = pts[i][0], y = pts[i][1], t;

        switch (shape)
        {
            case SHAPE_LEFT:  x = -x; break;
            case SHAPE_UP:    t = x; x = y; y = -t; break;
            case SHAPE_DOWN:  t = x; x = y; y = t; break;
            default: break;
        }
        v[i].position.x = cx + x * s;
        v[i].position.y = cy + y * s;
        v[i].color = c;
    }
    Geometry(v, 3, NULL, 0);
}

void I_Touch_Draw(void)
{
    static const SDL_Color fill = {0, 0, 0, 70}, lit = {200, 30, 20, 150};
    static const SDL_Color edge = {255, 255, 255, 110};
    static const SDL_Color ink = {255, 255, 255, 170};
    int i, w, h, lw, lh;

    num_tris_verts = 0;
    if (!enabled || !visible || (renderer == NULL && window == NULL))
    {
        return;
    }

    OutputSize(&w, &h);
    if (w != width || h != height)
    {
        width = w;
        height = h;
        Layout();
    }
    CheckMode();

    // The game draws at a logical size; the overlay at the real one.
    lw = lh = 0;
    if (renderer != NULL)
    {
        SDL_RenderGetLogicalSize(renderer, &lw, &lh);
        SDL_RenderSetLogicalSize(renderer, 0, 0);
        SDL_RenderSetViewport(renderer, NULL);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    }

    for (i = 0; i < NUM_BUTTONS; i++)
    {
        button_t *b = &buttons[i];
        int on = b->down || (i == B_RUN && running);

        if (!Shown(i))
        {
            continue;
        }
        DrawDisc(b->cx, b->cy, b->r, on ? lit : fill);
        DrawRing(b->cx, b->cy, b->r, unit * 0.5f, edge);
        if (b->shape == SHAPE_TEXT)
        {
            float px = b->r * 1.5f / (strlen(b->label) * 6.0f);

            if (px > unit * 0.9f)
            {
                px = unit * 0.9f;
            }
            DrawText(b->label, b->cx, b->cy, px, ink);
        }
        else
        {
            DrawArrow(b->cx, b->cy, b->r * 0.55f, b->shape, ink);
        }
    }

    if (!menumode)
    {
        float r = StickRadius();
        float x0 = stick_finger >= 0 ? stick_x0 : 26 * unit;
        float y0 = stick_finger >= 0 ? stick_y0 : height - 30 * unit;

        DrawDisc(x0, y0, r + 4 * unit, fill);
        DrawRing(x0, y0, r + 4 * unit, unit * 0.5f, edge);
        DrawDisc(x0 + stick_dx, y0 + stick_dy, 7 * unit,
                 stick_finger >= 0 ? lit : edge);
    }

    if (renderer != NULL)
    {
        SDL_RenderSetLogicalSize(renderer, lw, lh);
    }
}
