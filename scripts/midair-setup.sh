#!/bin/bash
# Midair runs this in the container of a test run, as root, before it builds
# the suite. The server under test needs a MongoDB beside it, and the
# container has none: start one there.

core="${MIDAIR_PROJECT_DIR:-$(dirname "$0")/../../isabelle-core}"
cd "${core}" || exit 1
./mongo.sh isabelle-ts --native || { echo "midair-setup: MongoDB did not start" >&2; exit 1; }

# The tests read the server's store on the agent with mongosh.
command -v mongosh >/dev/null 2>&1 || {
    echo "midair-setup: mongosh is missing after starting MongoDB" >&2
    exit 1
}
