# Design

Window Color Scheme runs inside KWin. It reads the same surface tree KWin uses
to compose a window, then writes the result back as that window's KDE header
palette. It does not use screenshots, PipeWire, window rules, or a separate
daemon.

## Sampling

The plugin samples a centered strip at the top of `clientGeometry`, one logical
pixel below the titlebar by default. It renders only that window into a small GL
texture and skips its decoration and shadow. Other windows and screen occlusion
do not affect the result.

Pixels are grouped into five-bit RGB buckets. The largest bucket determines the
titlebar background. KWin receives a separate runtime palette for every window.
Focused and unfocused titlebars keep the sampled background; only inactive text
and buttons are subdued.

## Updates

The plugin watches `SurfaceItem::damaged` across the client surface and its
subsurfaces. It queues a new sample only when the damaged region intersects the
sample strip. Decoration changes cannot trigger another capture.

One queue covers all windows. The active window has priority. Visible
background windows remain eligible, while minimized, hidden, and off-desktop
windows wait until they become visible. Per-window and global rate limits stop
animated applications from monopolizing compositor time.

The GPU readback uses one pixel buffer and a fence. KWin consumes the result on
a later frame instead of waiting synchronously. When there is no queued damage,
the plugin does not schedule frames.

## Palette files

Palettes live in `$XDG_RUNTIME_DIR/windowcolorscheme`. A relative symlink under
the KDE config directory lets KConfig watch those files without writing them to
persistent storage. The plugin restores the previous color scheme and removes
its runtime files when it unloads.

## Compatibility

This is a binary KWin plugin and uses KWin compositor APIs. It must be rebuilt
for the KWin version that loads it. The Nix package builds it against the KWin
from the same `nixpkgs` package set.
