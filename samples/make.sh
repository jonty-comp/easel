#!/bin/sh
# Convert the originals into the pictures in ../bundled. Download them here first, under these
# names: see SOURCES.md.
cd "$(dirname "$0")" || exit 1
mk() { python3 -B ../mkpic.py -o ../bundled "$@"; }

mk --fit crop --gamma 1.4 "The Great Wave.jpg" "Earthrise.jpg" &&
mk --fit crop --gamma 1.0 "Tetons and Snake River.jpg" "The Starry Night.jpg" &&
mk --fit tall --gamma 1.0 "The Rhinoceros.jpg" &&
mk --fit tall --gamma 1.3 "Aldrin on the Moon.jpg" &&
mk --fit pad --gamma 1.4 --format pict "The Blue Marble.jpg"
