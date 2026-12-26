#!/bin/sh
# Puts SDL's sources (C and Java) into android/SDL.
set -e
cd "$(dirname "$0")"
[ -d SDL ] && exit 0
curl -fsSL -o SDL.tar.gz https://github.com/libsdl-org/SDL/releases/download/release-2.32.8/SDL2-2.32.8.tar.gz
tar xzf SDL.tar.gz
mv SDL2-2.32.8 SDL
rm SDL.tar.gz
