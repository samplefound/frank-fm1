#!/bin/bash
# Double-click to build the FM-1 pages (KB × FM-1 and Frank × FM-1) and show them in Finder.
# It builds both into build/page/ from page/ (see page/build.py). Frank × FM-1 also needs the laptop's
# firmware page, FM1-Official-Open-Source.html, copied to firmware/ in the repo; without it only KB
# × FM-1 is built, and the window says what to get.
here="$(cd "$(dirname "$0")" && pwd)"
if [ ! -f "$here/build.py" ] || [ ! -f "$here/../sdk/manifest.json" ]; then
  echo "This script has to stay in the page folder of the FM-1 repo. Nothing was built."
  read -n 1 -s -r -p "Press any key to close."
  exit 1
fi
if python3 -I "$here/build.py"; then
  open -R "$here/../build/page/KB × FM-1.html"
else
  echo
  read -n 1 -s -r -p "The build stopped (see above). Press any key to close."
  exit 1
fi
