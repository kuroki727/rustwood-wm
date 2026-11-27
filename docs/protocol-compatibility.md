# Protocol and application compatibility

The compositor delegates protocol mechanics to wlroots 0.20.2. The following
interfaces are created in production:

| Interface | Purpose |
| --- | --- |
| wl_compositor/subcompositor, xdg-shell | Native windows, popups, subsurfaces |
| wlr-layer-shell v4 | Island, external panels, Fuzzel, awww/Chroma surfaces |
| wl_data_device, primary selection, wlr/ext data-control | Clipboard and clipboard managers |
| wlr-output-management, xdg-output | External monitor configuration/logical layout |
| wlr-foreign-toplevel-management | External taskbars and minimize/activate/close |
| viewporter, fractional-scale, single-pixel-buffer | Client scaling and buffer helpers |
| ext-session-lock | External locker; failed client keeps screen locked |
| ext-idle-notify, idle-inhibit | External idle services and visible-client inhibition |
| cursor-shape, presentation-time | Cursor and presentation feedback |
| wlr-screencopy, ext-image-copy-capture/output source | External capture applications |
| linux-dmabuf, when renderer supports it | Accelerated client buffers and scanout feedback |
| XWayland shell/XWM | Lazy X11 server, clipboard and window management |

Protocol creation is not proof of application compatibility. Kitty, Fuzzel,
Firefox, GTK, Qt, XWayland applications, Island, Chroma and awww need explicit
runs on the redesigned compositor. Screen capture through PipeWire also needs a
compatible external xdg-desktop-portal backend; Rustwood does not bundle one.

Not implemented: automatic tiling, integrated portal, touch/tablet gestures,
text-input/input-method integration, relative-pointer/pointer-constraints for
pointer-locked games, drag icons and advanced X11 focus/grab behavior. X11 does
not yet export foreign-toplevel taskbar handles. The system wlroots must include
XWayland support. DRM direct scanout and mixed-refresh operation require hardware
validation; headless/renderer tests cannot certify them.
