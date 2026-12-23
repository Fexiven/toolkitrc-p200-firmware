{
  description = "Open firmware for the ToolkitRC P200 V2";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { nixpkgs, ... }:
    let
      forAll = f: nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ] (system: f nixpkgs.legacyPackages.${system});
    in
    {
      devShells = forAll (pkgs: {
        default = pkgs.mkShell {
          packages = [
            pkgs.gcc-arm-embedded
            pkgs.gnumake
            pkgs.mtools
            (pkgs.python3.withPackages (ps: [ ps.pycryptodome ps.pyserial ps.unicorn ]))
          ];
        };
        font = pkgs.mkShell {
          packages = [ (pkgs.python3.withPackages (ps: [ ps.pillow ])) ];
          FONT = "${pkgs.dejavu_fonts}/share/fonts/truetype/DejaVuSansCondensed-Bold.ttf";
        };
      });
    };
}
