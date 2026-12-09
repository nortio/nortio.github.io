{ pkgs ? import <nixpkgs> {}}:
let
llvmpkgs = pkgs.llvmPackages_23;
in
pkgs.mkShell.override{
	stdenv = llvmpkgs.stdenv;
} {
	nativeBuildInputs = with pkgs.buildPackages; [
		hugo
	];
	buildInputs = with pkgs; [];
}
