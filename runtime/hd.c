/* The remastered picture: what is known about single games. */
#include <string.h>
#include "hd_int.h"

void hd_profile(const char *code, HdSettings *s) {
    static const struct { char code[4]; float sun[3], crease, strength; int blobs, indoors; float roll[3], tile[2]; } P[] = {
        {"", {-.55f, .6f, .6f}, .62f, .35f, 0, 0, {0}, {0}},              /* any game */
        {"ADM", {-.6f, .37f, .69f}, .62f, .42f, 1, 1, {-25.4f, -40.0f, 31.34f}, {32, 32}},          /* Animal Crossing: Wild World: the camera always looks north */
    };
    u32 k = 0;
    for (u32 i = 1; i < sizeof P / sizeof *P; i++) if (code && !strncmp(code, P[i].code, 3)) k = i;
    memcpy(s->sun, P[k].sun, sizeof s->sun); s->crease = P[k].crease; s->strength = P[k].strength; s->blobs = P[k].blobs; s->indoors = P[k].indoors;
    memcpy(s->roll, P[k].roll, sizeof s->roll); memcpy(s->tile, P[k].tile, sizeof s->tile);
}
void hd_set_dir(const char *dir) { hd_tex_dir(dir); }
u32 hd_textures(void) { return hd_tex_made; }
void hd_stop(void) { hd_tex_shutdown(); }
