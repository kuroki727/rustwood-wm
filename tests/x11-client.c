#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xcb/xcb.h>
static xcb_atom_t atom(xcb_connection_t *c, const char *name) {
    xcb_intern_atom_reply_t *reply =
        xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, strlen(name), name), NULL);
    assert(reply);
    xcb_atom_t result = reply->atom;
    free(reply);
    return result;
}
int main(void) {
    alarm(15);
    xcb_connection_t *c = xcb_connect(NULL, NULL);
    assert(c && !xcb_connection_has_error(c));
    xcb_screen_t *screen = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    assert(screen);
    xcb_window_t window = xcb_generate_id(c);
    uint32_t values[] = {screen->black_pixel,
                         XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_FOCUS_CHANGE};
    xcb_void_cookie_t cookie =
        xcb_create_window_checked(c, XCB_COPY_FROM_PARENT, window, screen->root, 0, 0, 320, 240, 0,
                                  XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual,
                                  XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK, values);
    xcb_generic_error_t *error = xcb_request_check(c, cookie);
    assert(!error);
    static const char class[] = "rustwood-test\0RustwoodTest\0";
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, window, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 8,
                        sizeof(class) - 1, class);
    xcb_atom_t protocols = atom(c, "WM_PROTOCOLS"), close = atom(c, "WM_DELETE_WINDOW");
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, window, protocols, XCB_ATOM_ATOM, 32, 1, &close);
    xcb_map_window(c, window);
    xcb_flush(c);
    bool done = false;
    while (!done) {
        xcb_generic_event_t *e = xcb_wait_for_event(c);
        assert(e);
        if ((e->response_type & 0x7f) == XCB_CLIENT_MESSAGE) {
            xcb_client_message_event_t *message = (void *)e;
            done = message->type == protocols && message->data.data32[0] == close;
        }
        free(e);
    }
    xcb_destroy_window(c, window);
    xcb_flush(c);
    xcb_disconnect(c);
    puts("X11 map/configure/focus/close: OK");
    return 0;
}
