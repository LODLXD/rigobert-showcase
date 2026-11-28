#!/bin/bash
# Regenerates the README screenshot from the web UI mock server, so it only
# ever shows simulated data. Needs python3, node (>= 22) and Chrome/Chromium.
#   bash scripts/readme-screenshots.sh
set -e
cd "$(dirname "$0")/.."
PORT=18098
python3 - "$PORT" <<'PY' &
import sys
sys.path.insert(0, "docker/webui-preview")
from pathlib import Path
import mock_server as m
from http.server import ThreadingHTTPServer
m.WEBPAGE_DIR = Path("main/webpage")
m.start_background()
ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), m.Handler).serve_forever()
PY
MOCK=$!
trap 'kill $MOCK 2>/dev/null' EXIT
sleep 1
node scripts/readme-screenshots.mjs "http://127.0.0.1:$PORT/" docs/screenshots
