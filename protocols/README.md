# Layer-shell protocol

`wlr-layer-shell-unstable-v1.xml` is the standard wlr-protocols layer-shell v4
protocol, with its original permissive copyright/license embedded in the XML.
The local copy was obtained from a local copy of `wlr-layer-shell.xml`;
only the protocol definition is reused, with no Island code or runtime dependency.
Meson generates server and test-client headers; wlroots implements the server
protocol. Rustwood advertises version 4. No network download is needed to build.
