#include "scene.h"
#include "server.h"
static void destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct scene_tree_ref *ref = wl_container_of(listener, ref, destroy);
    rw_unlisten(&ref->destroy);
    ref->tree = NULL;
}
void scene_tree_ref_init(struct scene_tree_ref *ref, struct wlr_scene_tree *tree) {
    *ref = (struct scene_tree_ref){.tree = tree};
    if (tree)
        rw_listen(&tree->node.events.destroy, &ref->destroy, destroyed);
}
void scene_tree_ref_finish(struct scene_tree_ref *ref) {
    if (ref->tree)
        wlr_scene_node_destroy(&ref->tree->node);
    rw_unlisten(&ref->destroy);
    ref->tree = NULL;
}
