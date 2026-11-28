#!/bin/bash
# Test der Weboberflaeche: startet den Mock-Server und steuert einen echten
# Chrome (headless). Braucht python3, node (>= 22) und Google Chrome/Chromium.
#   bash test/ui/run_ui_test.sh
set -e
cd "$(dirname "$0")/../.."
PORT=18097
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
node test/ui/ui_test.mjs "http://127.0.0.1:$PORT/" test/ui/out
