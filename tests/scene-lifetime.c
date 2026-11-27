#include "scene.h"
#include <stdio.h>
#include <stdlib.h>
#include <wlr/types/wlr_scene.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "scene lifetime: %s\n", #x);                                           \
            abort();                                                                               \
        }                                                                                          \
    } while (0)
int main(void) {
    for (int i = 0; i < 3000; i++) {
        struct wlr_scene *scene = wlr_scene_create();
        CHECK(scene);
        struct wlr_scene_tree *tree = wlr_scene_tree_create(&scene->tree);
        CHECK(tree);
        struct scene_tree_ref ref;
        scene_tree_ref_init(&ref, tree);
        switch (i % 3) {
        case 0: /* A surface helper releases the child before dissociate. */
            wlr_scene_node_destroy(&tree->node);
            CHECK(!ref.tree);
            scene_tree_ref_finish(&ref);
            wlr_scene_node_destroy(&scene->tree.node);
            break;
        case 1: /* A parent releases the tree before the role is destroyed. */
            wlr_scene_node_destroy(&scene->tree.node);
            CHECK(!ref.tree);
            scene_tree_ref_finish(&ref);
            break;
        case 2: /* Normal role cleanup precedes the helper/parent. */
            scene_tree_ref_finish(&ref);
            CHECK(!ref.tree);
            wlr_scene_node_destroy(&scene->tree.node);
            break;
        }
        scene_tree_ref_finish(&ref);
        CHECK(!ref.tree);
    }
    puts("PASS: 3000 helper-first, parent-first and role-first scene destruction cycles");
}
