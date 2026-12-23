#!/bin/bash
RUNDIR="$(pwd -P)"
export TS_TOPDIR="$(cd "$(dirname "$(which "$0")")"/.. ; pwd -P)"
export TE_TS_ISABELLE=${TS_TOPDIR}/isabelle-ts

function show_usage() {
    echo "Usage:"
    echo "    $0 [parameters] ..."
    echo
    echo "For the ease of use, you can use:"
    echo "    $0 guess [parameters] ..."
    echo "This variant expect the following folder structure:"
    echo " - isabelle-ts"
    echo " - isabelle-core"
    echo " - test-environment"
    echo
    echo "Suite-specific options:"
    echo "    --cfg=<CFG>       Configuration to be used (default: localhost)"
    echo "    --no-sut          Do not start the server under test; the tests"
    echo "                      then use TE_ISABELLE_URL as it is"
    echo "    --addon=<NAME>    Run an external test subset as well; may be"
    echo "                      repeated. See conf/addons/README.md"
    echo
}

function run_fail() {
    echo "Error:" $@ >&2
    exit 1
}

if [ -f /tmp/te.dhcpd.leases ] ; then
    sudo rm /tmp/te.dhcpd*.leases
fi

is_docker="0"
if [ "$1" == "docker" ] ; then
    is_docker="1"
    shift 1
fi

if [ "$1" == "guess" ] ; then
    . ${TS_TOPDIR}/scripts/env.sh
    shift 1
fi

# The server under test runs on the host, not inside the build container: it
# needs the MongoDB the host runs and a Rust toolchain the container has no
# reason to carry. The outer invocation starts it and hands the tests a URL;
# TE_ISABELLE_URL being set is also what tells the inner invocation that
# somebody else owns the server's lifetime.
sut_started="0"
sut_wanted="1"
cfg_early="localhost"
addons_early=""
for arg in "$@" ; do
    case "${arg}" in
        --no-sut)  sut_wanted="0" ;;
        --cfg=*)   cfg_early="${arg#--cfg=}" ;;
        --addon=*) addons_early+="${arg#--addon=} " ;;
    esac
done

# A configuration that has a flavour definition of the same name asks for a
# server built with that plugin set. The name doubles as a TRC tag, so the
# expectation database can say "this iteration answers differently once the
# plugin is loaded" instead of being forked per flavour.
if [ -z "${TE_ISABELLE_FLAVOUR}" ] &&
   [ -f "${TS_TOPDIR}/conf/flavours/${cfg_early}.json" ] ; then
    export TE_ISABELLE_FLAVOUR="${cfg_early}"
fi

# Addons named on the command line join whatever the environment already
# asked for, and the union is exported so that the invocation inside the
# build container sees the same set.
TE_ISABELLE_ADDONS="${TE_ISABELLE_ADDONS:-}"
addons_list="$(echo "${TE_ISABELLE_ADDONS//,/ } ${addons_early}" | xargs -n1 2>/dev/null | sort -u | xargs)"
export TE_ISABELLE_ADDONS="${addons_list// /,}"

# Bring the addons in and regenerate the glue that makes them part of the
# suite. Once per run, outside the container: it clones from git, and the
# tree it writes into is the one the container has mounted.
if [ -z "${TE_ISABELLE_ADDONS_SYNCED}" ] ; then
    ${TS_TOPDIR}/scripts/addons.sh sync ${addons_list} ||
        run_fail "cannot prepare the addons"
    export TE_ISABELLE_ADDONS_SYNCED=1

    # Seeds of the selected addons, laid over the suite's own by sut.sh.
    TE_ISABELLE_ADDON_SEEDS="$(${TS_TOPDIR}/scripts/addons.sh seeds ${addons_list})"
    export TE_ISABELLE_ADDON_SEEDS
fi

function sut_start_if_needed() {
    local host="$1"

    [ "${sut_wanted}" == "1" ] || return 0
    [ -z "${TE_ISABELLE_URL}" ] || return 0

    "${TS_TOPDIR}"/scripts/sut.sh start || run_fail "cannot start the server under test"
    sut_started="1"
    export TE_ISABELLE_URL="http://${host}:${TE_ISABELLE_PORT:-8099}"
    # Where the server keeps its data, as the server sees it: a test that
    # names one of the server's own files needs the path.
    export TE_ISABELLE_DATADIR="${TE_ISABELLE_RUNDIR:-${TS_TOPDIR}/sut}/data"
    echo "Server under test: ${TE_ISABELLE_URL}"
}

function sut_stop_if_started() {
    [ "${sut_started}" == "1" ] || return 0
    "${TS_TOPDIR}"/scripts/sut.sh stop
}

if [ "$is_docker" == "1" ] ; then
    # Inside the container the host is reachable under a different name, so
    # the URL exported here is the one the tests will use.
    sut_start_if_needed "${TE_ISABELLE_DOCKER_HOST:-host.docker.internal}"

    export TE_DOCKER_FILE_DIR="${TS_TOPDIR}/scripts/docker/build"
    export TE_DOCKER_TAG="isabelle-ts-build"
    export TE_DOCKER_MOUNT_PATHS="${TS_TOPDIR}:${TE_BASE}"
    export TE_DOCKER_WORK_DIR="$(pwd)"
    export TE_DOCKER_ENV="TE_BASE:TS_TOPDIR:TE_ISABELLE_FLAVOUR:TE_ISABELLE_ADDONS:TE_ISABELLE_ADDONS_SYNCED:TE_ISABELLE_URL:TE_ISABELLE_DATADIR:TE_ISABELLE_ADMIN_LOGIN:TE_ISABELLE_ADMIN_EMAIL:TE_ISABELLE_ADMIN_PASSWORD:TE_ISABELLE_USER_LOGIN:TE_ISABELLE_USER_EMAIL:TE_ISABELLE_USER_PASSWORD:TE_ISABELLE_INACTIVE_LOGIN:TE_ISABELLE_COLLECTION:TE_ISABELLE_ALLOWED_ORIGIN:TE_ISABELLE_EXTRA_ORIGIN:TE_ISABELLE_DENIED_ORIGIN"
    ${TS_TOPDIR}/scripts/docker_env.sh ${TS_TOPDIR}/scripts/run.sh $@
    rc=$?
    sut_stop_if_started
    exit $rc
fi

if [ -d "${TS_TOPDIR}/../test-environment" ] ; then
    export TE_BASE="${TS_TOPDIR}/../test-environment"
fi

if test -z "${TE_BASE}" ; then
    if test -e dispatcher.sh ; then
        export TE_BASE="${RUNDIR}"
    elif test -e "${TS_TOPDIR}/dispatcher.sh" ; then
        export TE_BASE="${TS_TOPDIR}"
    else
        show_usage
        run_fail "Path to TE sources MUST be specified in TE_BASE"
    fi
fi

usage() {
    cat <<EOF
USAGE: run.sh [run.sh options] [dispatcher.sh options]
Options:
    --cfg=<CFG>             Configuration to be used
    --no-sut                Do not start the server under test
    --addon=<NAME>          Run the external test subset described by
                            conf/addons/<NAME>.json; may be repeated
EOF
${TE_BASE}/dispatcher.sh --help
exit 1
}

TS_OPTS=""
TS_CFG="localhost"
while test -n "$1" ; do
    case $1 in
        --help)
            usage
            ;;
        --cfg=*)
            TS_CFG=${1#--cfg=}
            ;;
        --no-sut)
            ;;
        --addon=*)
            ;;
        *)
            TS_OPTS+="$1 "
            ;;
    esac
    shift 1
done

sut_start_if_needed "127.0.0.1"

source "${TE_BASE}/scripts/lib.meta"

te_meta_test_suite isabelle-ts ATS
te_meta_add "CFG" "$TS_CFG"

test -z "${TS_CFG}" || TS_OPTS+="--opts=run.conf.${TS_CFG} "

echo "Config is ${TS_CFG}"

if test -z "${TE_BUILD}" ; then
    if test "${TS_TOPDIR}" = "${RUNDIR}" ; then
        TE_BUILD="${TS_TOPDIR}/build"
        mkdir -p build
    else
        TE_BUILD="${RUNDIR}"
    fi
    export TE_BUILD
fi

if [ "${TE_WORKSPACE_DIR}" == "" ] ; then
    export TE_WORKSPACE_DIR="${TE_BUILD}/workspace"
fi

TS_CONF_DIRS=
TS_CONF_DIRS+="\"${TS_TOPDIR}\"/conf:"

TS_DEFAULT_OPTS=

TS_DEFAULT_OPTS+="--conf-dirs=${TS_CONF_DIRS} "
TS_DEFAULT_OPTS+="--build-parallel "
TS_DEFAULT_OPTS+="--trc-db=\"${TS_TOPDIR}\"/conf/trc.xml "
TS_DEFAULT_OPTS+="--trc-tag=isabelle-core "

# The flavour is a TRC tag as well as a build selector: an iteration whose
# result depends on a loaded plugin is recorded once, against the tag.
test -z "${TE_ISABELLE_FLAVOUR}" ||
    TS_DEFAULT_OPTS+="--trc-tag=${TE_ISABELLE_FLAVOUR} "

# The addon group is skipped unless something was selected, so that a plain
# run neither builds nor reports on tests nobody asked for. Each selected
# addon is a TRC tag too.
if test -z "${TE_ISABELLE_ADDONS}" ; then
    TS_DEFAULT_OPTS+="--tester-req=!ADDONS "
else
    for addon in ${TE_ISABELLE_ADDONS//,/ } ; do
        TS_DEFAULT_OPTS+="--trc-tag=${addon} "
    done
    te_meta_add "ADDONS" "${TE_ISABELLE_ADDONS}"
fi

export TE_TMP="${TS_TOPDIR}/tmp"
mkdir -p "${TE_TMP}"

export TE_TS_SRC="${TS_TOPDIR}/isabelle-ts"

eval "${TE_BASE}/dispatcher.sh ${TS_DEFAULT_OPTS} ${TS_OPTS} " \
    "--script=scripts/ta-def"
rc=$?
if [ "$rc" == "0" ] ; then
    echo OK
else
    echo FAIL
fi

sut_stop_if_started

mkdir -p ${TS_TOPDIR}/meson-logs
rm -rf ${TS_TOPDIR}/meson-logs/*
cp -R /tmp/te_ws*/build/meson-logs/* ${TS_TOPDIR}/meson-logs/ 2>/dev/null

exit $rc
