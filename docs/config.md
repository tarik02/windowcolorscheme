# Configuration

Window Color Scheme reads `~/.config/windowcolorschemerc` when the plugin loads.
All settings are optional.

```ini
[General]
SampleWidth=768
SampleHeight=3
SampleOffsetY=1
ActivationDelay=120
MinimumInterval=400
BackgroundMinimumInterval=1000
GlobalMinimumInterval=50
LiveUpdates=true
BackgroundUpdates=true
```

## Sample area

| Setting | Default | Meaning |
| --- | ---: | --- |
| `SampleWidth` | `768` | Maximum width of the centered sample strip. |
| `SampleHeight` | `3` | Height of the sample strip. |
| `SampleOffsetY` | `1` | Distance from the top of the client area. |

Widths and heights use logical pixels. The plugin shortens the strip for small
windows.

## Update limits

| Setting | Default | Meaning |
| --- | ---: | --- |
| `ActivationDelay` | `120` | Delay before sampling a newly focused or visible window. |
| `MinimumInterval` | `400` | Minimum time between captures of the active window. |
| `BackgroundMinimumInterval` | `1000` | Minimum time between captures of one background window. |
| `GlobalMinimumInterval` | `50` | Minimum time between any two captures. |
| `LiveUpdates` | `true` | React to client-surface damage. |
| `BackgroundUpdates` | `true` | React to damage from visible unfocused windows. |

Times use milliseconds. These values cap damage-driven work; they do not start
polling. With `LiveUpdates=false`, windows are sampled when first shown or
focused. With `BackgroundUpdates=false`, only the focused window reacts to
surface damage.

Reload the plugin or restart the Plasma session after changing the file.
