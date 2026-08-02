#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2026 Interpretica Unipessoal Lda
#
# Lifecycle of the server under test.
#
# The Tester itself runs no agents, so the server cannot be started from a
# prologue: a prologue runs inside the build container when the suite is run
# via docker, while the server has to run on the host, next to the MongoDB it
# talks to. This script is therefore driven by run.sh - start before the
# dispatcher, stop after it - and the tests only ever see a URL.
#
# Usage: sut.sh start|stop|status

set -u

TS_TOPDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")"/.. ; pwd -P)"

# Where the core sources live. The suite expects them as a sibling checkout,
# the same way it expects test-environment.
ISABELLE_SRC="${TE_ISABELLE_SRC:-${TS_TOPDIR}/../isabelle-core}"
ISABELLE_BIN="${TE_ISABELLE_BIN:-${ISABELLE_SRC}/target/debug/isabelle-core}"

ISABELLE_HOST="${TE_ISABELLE_HOST:-127.0.0.1}"
ISABELLE_PORT="${TE_ISABELLE_PORT:-8099}"
ISABELLE_DB="${TE_ISABELLE_DB:-isabelle_ts}"
ISABELLE_DB_URL="${TE_ISABELLE_DB_URL:-mongodb://127.0.0.1:27017}"

# Largest request body the server will accept. Deliberately far below the
# stock limit so that the suite can check the guard with a payload that is
# still cheap to build and send.
ISABELLE_MAX_PAYLOAD="${TE_ISABELLE_MAX_PAYLOAD:-4194304}"

# Origins the CORS test expects: the one derived from --pub-url, one passed
# explicitly, and one that was never configured.
ISABELLE_PUB_URL="${TE_ISABELLE_ALLOWED_ORIGIN:-http://localhost:8080}"
ISABELLE_EXTRA_ORIGIN="${TE_ISABELLE_EXTRA_ORIGIN:-http://ts.isabelle.test}"

# Deliberately not under ${TS_TOPDIR}/tmp: that is TE_TMP, which the
# dispatcher empties on shutdown - taking the running server's data directory
# with it.
RUNDIR="${TE_ISABELLE_RUNDIR:-${TS_TOPDIR}/sut}"
DATADIR="${RUNDIR}/data"
PIDFILE="${RUNDIR}/isabelle-core.pid"
LOGFILE="${RUNDIR}/isabelle-core.log"

function fail() {
    echo "sut.sh: $*" >&2
    exit 1
}

function info() {
    echo "sut.sh: $*"
}

# Drop the test database. Without this the server would find data on start
# and skip seeding, so the accounts the tests log in with would be whatever
# the previous run left behind.
function drop_database() {
    if ! command -v mongosh >/dev/null 2>&1 ; then
        info "mongosh not found, leaving database ${ISABELLE_DB} alone"
        return 0
    fi

    info "dropping database ${ISABELLE_DB}"
    mongosh "${ISABELLE_DB_URL}/${ISABELLE_DB}" --quiet \
        --eval 'db.dropDatabase()' >/dev/null ||
        info "could not drop database ${ISABELLE_DB}"
}

# Whether anything accepts connections on the port right now.
function port_is_open() {
    if (exec 3<>"/dev/tcp/${ISABELLE_HOST}/${ISABELLE_PORT}") 2>/dev/null ; then
        exec 3<&- 2>/dev/null
        return 0
    fi

    return 1
}

# Wait until something accepts connections on the port.
function wait_for_port() {
    local attempt

    for attempt in $(seq 1 60) ; do
        port_is_open && return 0
        sleep 1
    done

    return 1
}

function sut_start() {
    if [ -f "${PIDFILE}" ] && kill -0 "$(cat "${PIDFILE}")" 2>/dev/null ; then
        info "already running with PID $(cat "${PIDFILE}")"
        return 0
    fi

    if [ ! -x "${ISABELLE_BIN}" ] ; then
        if [ ! -d "${ISABELLE_SRC}" ] ; then
            fail "neither the binary ${ISABELLE_BIN} nor the sources" \
                 "${ISABELLE_SRC} were found; set TE_ISABELLE_BIN"
        fi
        info "building ${ISABELLE_SRC}"
        (cd "${ISABELLE_SRC}" && cargo build) ||
            fail "cannot build isabelle-core"
    fi

    [ -x "${ISABELLE_BIN}" ] || fail "no binary at ${ISABELLE_BIN}"

    # A server left over from an interrupted run would keep the port, and the
    # one started here would die on bind while the tests happily talked to
    # the old one - against a data directory this script is about to replace.
    if port_is_open ; then
        fail "something is already listening on ${ISABELLE_HOST}:${ISABELLE_PORT};" \
             "stop it (or set TE_ISABELLE_PORT) before running the suite"
    fi

    drop_database

    info "seeding ${DATADIR} from ${TS_TOPDIR}/data-seed"
    rm -rf "${DATADIR}"
    mkdir -p "${RUNDIR}"
    cp -R "${TS_TOPDIR}/data-seed" "${DATADIR}"

    info "starting ${ISABELLE_BIN} on ${ISABELLE_HOST}:${ISABELLE_PORT}"
    RUST_LOG="${TE_ISABELLE_RUST_LOG:-info}" \
    RUST_BACKTRACE=1 \
    "${ISABELLE_BIN}" \
        --bind-addr "0.0.0.0" \
        --port "${ISABELLE_PORT}" \
        --pub-url "${ISABELLE_PUB_URL}" \
        --pub-fqdn "localhost" \
        --cors-origin "${ISABELLE_EXTRA_ORIGIN}" \
        --data-path "${DATADIR}" \
        --database "${ISABELLE_DB}" \
        --db-url "${ISABELLE_DB_URL}" \
        --max-payload "${ISABELLE_MAX_PAYLOAD}" \
        --py-path "" \
        --gc-path "" \
        --cookie-http-insecure \
        >"${LOGFILE}" 2>&1 &

    echo $! > "${PIDFILE}"
    info "PID $(cat "${PIDFILE}"), log in ${LOGFILE}"

    if ! wait_for_port ; then
        info "server log:"
        tail -n 40 "${LOGFILE}" >&2
        sut_stop
        fail "server did not start listening on port ${ISABELLE_PORT}"
    fi

    if ! kill -0 "$(cat "${PIDFILE}")" 2>/dev/null ; then
        info "server log:"
        tail -n 40 "${LOGFILE}" >&2
        rm -f "${PIDFILE}"
        fail "the server exited even though the port is open - something" \
             "else is answering on ${ISABELLE_HOST}:${ISABELLE_PORT}"
    fi

    info "server is up"
}

function sut_stop() {
    local pid

    [ -f "${PIDFILE}" ] || { info "not running" ; return 0 ; }

    pid="$(cat "${PIDFILE}")"
    if kill -0 "${pid}" 2>/dev/null ; then
        info "stopping PID ${pid}"
        kill "${pid}" 2>/dev/null
        for _ in $(seq 1 10) ; do
            kill -0 "${pid}" 2>/dev/null || break
            sleep 1
        done
        kill -9 "${pid}" 2>/dev/null
    fi

    rm -f "${PIDFILE}"
}

function sut_status() {
    if [ -f "${PIDFILE}" ] && kill -0 "$(cat "${PIDFILE}")" 2>/dev/null ; then
        echo "running, PID $(cat "${PIDFILE}"), port ${ISABELLE_PORT}"
        return 0
    fi

    echo "not running"
    return 1
}

case "${1:-}" in
    start)  sut_start  ;;
    stop)   sut_stop   ;;
    status) sut_status ;;
    *)
        echo "Usage: $0 start|stop|status" >&2
        exit 1
        ;;
esac
