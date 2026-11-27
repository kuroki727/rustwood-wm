#ifndef RW_SCENE_H
#define RW_SCENE_H
#include <wayland-server-core.h>
struct wlr_scene_tree;
/* Helpers can destroy their tree on surface destruction, before role callbacks. */
struct scene_tree_ref {
    struct wlr_scene_tree *tree;
    struct wl_listener destroy;
};
void scene_tree_ref_init(struct scene_tree_ref *ref, struct wlr_scene_tree *tree);
void scene_tree_ref_finish(struct scene_tree_ref *ref);
#endif
