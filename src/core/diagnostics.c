#include "server.h"
#include <drm_fourcc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_output.h>

/* Immutable CPU buffers: scene/renderer retain their own locks. No font library
 * or global font cache, and no mutation of a buffer still being scanned out. */
struct diagnostic_buffer {
    struct wlr_buffer base;
    uint32_t pixels[];
};
static void destroy_buffer(struct wlr_buffer *base) { free(base); }
static bool access_buffer(struct wlr_buffer *base, uint32_t flags, void **data, uint32_t *format,
                          size_t *stride) {
    if (flags & WLR_BUFFER_DATA_PTR_ACCESS_WRITE)
        return false;
    struct diagnostic_buffer *b = wl_container_of(base, b, base);
    *data = b->pixels;
    *format = DRM_FORMAT_ARGB8888;
    *stride = (size_t)base->width * 4;
    return true;
}
static void end_access(struct wlr_buffer *base) { (void)base; }
static const struct wlr_buffer_impl impl = {.destroy = destroy_buffer,
                                            .begin_data_ptr_access = access_buffer,
                                            .end_data_ptr_access = end_access};
static struct diagnostic_buffer *buffer_new(int width, int height) {
    if (width <= 0 || height <= 0 || (size_t)width * height > 64000000)
        return NULL;
    struct diagnostic_buffer *b = calloc(1, sizeof(*b) + (size_t)width * height * 4);
    if (b)
        wlr_buffer_init(&b->base, &impl, width, height);
    return b;
}
static void dot(struct diagnostic_buffer *b, int x, int y, int size, uint32_t color) {
    for (int dy = 0; dy < size; dy++)
        for (int dx = 0; dx < size; dx++)
            if (x + dx >= 0 && y + dy >= 0 && x + dx < b->base.width && y + dy < b->base.height)
                b->pixels[(y + dy) * b->base.width + x + dx] = color;
}
/* 3x5 glyphs, row-major bits; large, dependency-free diagnostic text. */
static unsigned glyph(char ch) {
    const char *chars = "0123456789.-:CAMERZO WNDXY=TVFPSI";
    const unsigned shapes[] = {
        0x7b6f, 0x2492, 0x73e7, 0x73cf, 0x5bc9, 0x79cf, 0x79ef, 0x7249, 0x7bef, 0x7bcf, 0x0002,
        0x01c0, 0x0410, 0x7927, 0x2bed, 0x5fed, 0x79e7, 0x7bea, 0x72a7, 0x7b6f, 0,      0x5b7f,
        0x5f6d, 0x6b6e, 0x5aad, 0x5a92, 0x0e38, 0x7492, 0x5b6a, 0x79a4, 0x7be4, 0x79cf, 0x7497};
    const char *p = strchr(chars, ch);
    return p ? shapes[p - chars] : 0;
}
static void text(struct diagnostic_buffer *b, int y, const char *value) {
    for (int i = 0; value[i]; i++) {
        unsigned bits = glyph(value[i]);
        for (int row = 0; row < 5; row++)
            for (int col = 0; col < 3; col++)
                if (bits & (1u << (14 - row * 3 - col)))
                    dot(b, 8 + i * 8 + col * 2, y + row * 2, 2, 0xfff1dcc0);
    }
}
static void present(struct wlr_scene_buffer *node, struct diagnostic_buffer *b) {
    wlr_scene_buffer_set_buffer(node, &b->base);
    wlr_buffer_drop(&b->base);
}
void diagnostics_refresh(struct server *s) {
    struct output *o;
    wl_list_for_each(o, &s->outputs, link) {
        if (!s->config.diagnostics) {
            if (o->grid) {
                wlr_scene_node_destroy(&o->grid->node);
                wlr_scene_node_destroy(&o->hud->node);
                o->grid = o->hud = NULL;
                o->grid_generation = 0;
            }
            continue;
        }
        struct wlr_box box;
        wlr_output_layout_get_box(s->layout, o->wlr, &box);
        if (box.width <= 0 || box.height <= 0)
            continue;
        char label[192];
        if (s->focused)
            snprintf(label, sizeof(label), "WINDOW X=%.2f Y=%.2f", s->focused->world.x,
                     s->focused->world.y);
        else
            snprintf(label, sizeof(label), "WINDOW NONE");
        char metrics[192];
        snprintf(metrics, sizeof(metrics), "TARGET X=%.2f Y=%.2f ZOOM=%.4f", s->camera_target.x,
                 s->camera_target.y, s->camera_target.zoom);
        bool same_camera = o->diag_camera.x == s->camera.x && o->diag_camera.y == s->camera.y &&
                           o->diag_camera.zoom == s->camera.zoom;
        if (o->grid && same_camera && !memcmp(&o->diag_box, &box, sizeof(box)) &&
            !strcmp(label, o->diag_label) && !strcmp(metrics, o->diag_metrics) &&
            o->diag_active == s->camera_animating && o->diag_velocity.x == s->camera_velocity.x &&
            o->diag_velocity.y == s->camera_velocity.y)
            continue;
        if (!o->grid) {
            o->grid = wlr_scene_buffer_create(s->diagnostic_grid, NULL);
            o->hud = wlr_scene_buffer_create(s->diagnostic_hud, NULL);
            if (!o->grid || !o->hud) {
                server_fail(s, "diagnostic scene allocation failed");
                return;
            }
        }
        /* Cache the periodic raster during pan. Crop its phase in texture
         * coordinates instead of allocating/uploading a full output per frame.
         * Zoom and output-size changes still need a new immutable raster. */
        double step = 100;
        while (step * s->camera.zoom < 8)
            step *= 10;
        double gap = step * s->camera.zoom;
        if (!o->grid_generation || o->diag_camera.zoom != s->camera.zoom ||
            o->diag_box.width != box.width || o->diag_box.height != box.height) {
            int margin = (int)ceil(gap) + (int)fmax(1, round(2 * s->camera.zoom));
            struct diagnostic_buffer *grid = buffer_new(box.width + margin, box.height + margin);
            if (!grid) {
                server_fail(s, "diagnostic grid allocation failed");
                return;
            }
            int size = (int)fmax(1, round(2 * s->camera.zoom));
            for (double y = 0; y < grid->base.height; y += gap)
                for (double x = 0; x < grid->base.width; x += gap)
                    dot(grid, (int)round(x), (int)round(y), size, 0xff756957);
            present(o->grid, grid);
            o->grid_generation++;
        }
        double phase_x = fmod(s->camera.x * s->camera.zoom + box.x, gap);
        double phase_y = fmod(s->camera.y * s->camera.zoom + box.y, gap);
        if (phase_x < 0)
            phase_x += gap;
        if (phase_y < 0)
            phase_y += gap;
        struct wlr_fbox crop = {phase_x, phase_y, box.width, box.height};
        wlr_scene_buffer_set_source_box(o->grid, &crop);
        wlr_scene_buffer_set_dest_size(o->grid, box.width, box.height);
        struct diagnostic_buffer *hud = buffer_new(box.width < 900 ? box.width : 900, 88);
        if (!hud) {
            server_fail(s, "diagnostic HUD allocation failed");
            return;
        }
        for (int i = 0; i < hud->base.width * hud->base.height; i++)
            hud->pixels[i] = 0xff211e1a;
        char camera[192];
        snprintf(camera, sizeof(camera), "CAMERA X=%.2f Y=%.2f ZOOM=%.4f", s->camera.x, s->camera.y,
                 s->camera.zoom);
        text(hud, 8, camera);
        text(hud, 28, metrics);
        snprintf(camera, sizeof(camera), "V X=%.2f Y=%.2f FRAME=%.2f FPS=%.1f ANIM=%d",
                 s->camera_velocity.x, s->camera_velocity.y, o->frame_ms,
                 o->frame_ms > 0 ? 1000 / o->frame_ms : 0, s->camera_animating);
        text(hud, 48, camera);
        text(hud, 68, label);
        wlr_scene_node_set_position(&o->grid->node, box.x, box.y);
        wlr_scene_node_set_position(&o->hud->node, box.x, box.y);
        present(o->hud, hud);
        o->diag_camera = s->camera;
        o->diag_velocity = s->camera_velocity;
        o->diag_box = box;
        strcpy(o->diag_label, label);
        strcpy(o->diag_metrics, metrics);
        o->diag_active = s->camera_animating;
    }
}
