# Window Color Scheme

A KDE Plasma 6 KWin plugin that colors each server-side titlebar from the
window beneath it.

The plugin samples a thin strip of client pixels directly below the titlebar,
picks its dominant color, and assigns a per-window KDE header palette. Surface
damage triggers updates, so idle windows are not captured or polled. See
[design](docs/design.md) for the implementation details.

## Install on NixOS

Add the flake input and module to your configuration:

```nix
{
  inputs.windowcolorscheme = {
    url = "github:tarik02/windowcolorscheme";
    inputs.nixpkgs.follows = "nixpkgs";
  };

  outputs = { windowcolorscheme, ... }@inputs: {
    nixosConfigurations.your-host = inputs.nixpkgs.lib.nixosSystem {
      system = "x86_64-linux";
      modules = [ windowcolorscheme.nixosModules.default ];
    };
  };
}
```

Rebuild the system, then restart the Plasma session. The plugin must be built
against the same KWin version that loads it. Following the host's `nixpkgs`
input takes care of that.

## Configure

The defaults should suit most desktops. See [configuration](docs/config.md) to
change the sample area or update limits.

## Build

```sh
nix build
nix flake check
```

The plugin affects normal windows with server-side decorations. Applications
that draw their own titlebars are outside KWin's control.
