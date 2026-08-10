{
  description = "Surface-sampled per-window titlebar colors for KDE Plasma 6";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = nixpkgs.lib.genAttrs systems;
    in
    {
      packages = forAllSystems (
        system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
        in
        {
          default = pkgs.stdenv.mkDerivation {
            pname = "windowcolorscheme";
            version = "0.1.0";
            src = self;

            nativeBuildInputs = with pkgs; [
              cmake
              kdePackages.extra-cmake-modules
              pkg-config
            ];

            buildInputs = with pkgs; [
              kdePackages.kconfig
              kdePackages.kcoreaddons
              kdePackages.kwin
              libdrm
              libepoxy
              qt6.qtbase
              qt6.qtdeclarative
              wayland
            ];

            cmakeFlags = [
              "-DBUILD_TESTING=ON"
            ];
            doCheck = true;
            dontWrapQtApps = true;

            meta = {
              description = "KWin plugin deriving titlebar colors from client surface pixels";
              homepage = "https://github.com/tarik02/windowcolorscheme";
              license = pkgs.lib.licenses.mit;
              platforms = pkgs.lib.platforms.linux;
            };
          };
        }
      );

      nixosModules.default =
        { pkgs, ... }:
        {
          environment.systemPackages = [
            self.packages.${pkgs.stdenv.hostPlatform.system}.default
          ];
        };

      formatter = forAllSystems (
        system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
        in
        pkgs.writeShellApplication {
          name = "format-windowcolorscheme";
          runtimeInputs = [ pkgs.nixfmt ];
          text = ''
            nixfmt flake.nix
          '';
        }
      );
    };
}
