# Doom 0.5 alpha engine (May 22 1993), from InsanityBringer/SaladBadger's
# Doom05RE reverse engineering (GPL v2, see COPYING.txt and
# README-Doom05RE.md), made 64-bit clean and portable for Daniel DOOM.

set(ALPHA05_SOURCES
    d_alphadir.c
    d_demo.c
    d_main.c
    d_misc.c
    g_game.c
    g_world.c
    hmap_c.c
    hmaphc_c.c
    i_sdl.c
    ir_sdl.c
    m_menu.c
    p_enemy.c
    p_play.c
    p_spec.c
    p_status.c
    p_things.c
    p_trace.c
    p_user.c
    r_game.c
    r_init.c
    r_interp.c
    r_lines.c
    r_modern.c
    r_planes.c
    r_sector.c
    r_textur.c
    r_things.c
    s_sound.c
    sdl_gl.c
    states.c
    v_munged.c
    vmaphc_c.c
    vmaph_c.c
    vmapl_c.c
    w_wad.c
    z_zone.c
)

add_executable("${PROGRAM_PREFIX}doom-alpha05" WIN32 ${ALPHA05_SOURCES})
target_include_directories("${PROGRAM_PREFIX}doom-alpha05" PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
# The reverse-engineered code keeps the original's C idioms: tentative
# definitions shared between files, integer overflow and type punning.
target_compile_options("${PROGRAM_PREFIX}doom-alpha05" PRIVATE
    -fcommon -fno-strict-aliasing -fwrapv -w)
find_package(OpenGL REQUIRED)
target_link_libraries("${PROGRAM_PREFIX}doom-alpha05" SDL2::SDL2main SDL2::SDL2 OpenGL::GL m)
