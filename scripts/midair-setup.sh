#!/bin/bash
# Midair runs this in the container of a test run, as root, before it builds
# the suite. The server under test needs a MongoDB beside it, and the
# container has none: start one there.

core="${MIDAIR_PROJECT_DIR:-$(dirname "$0")/../../isabelle-core}"
cd "${core}" || exit 1
exec ./mongo.sh isabelle-ts --native
