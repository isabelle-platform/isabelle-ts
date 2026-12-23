# isabelle-ts

Test suite for [Isabelle Core](https://github.com/isabelle-platform/isabelle-core),
built on the [Test Environment](https://github.com/interpretica-io/test-environment).

The suite drives a real `isabelle-core` process over HTTP, with a real
MongoDB behind it, and checks what the API answers. There is no mocking and
no in-process harness: what the tests see is what a client sees.

## Layout

```
isabelle-ts/
├── conf/            TE configuration (tester, builder, logger, TRC database)
│   └── flavours/    Plugin sets the server under test can be built with
├── data-seed/       File-store seed the server is started from
├── data-seed.*/     Per-flavour additions to that seed
├── isabelle-ts/     Suite sources
│   ├── lib/         Suite library: HTTP client, Isabelle Core helpers, charts
│   ├── smoke/       Reachability, unauthenticated access, CORS and preflight
│   ├── auth/        Login, sessions, cookies, roles, registration
│   ├── itm/         Item storage: CRUD, listing, filters, spoofing, races
│   ├── setting/     Site settings and the encrypted secret store
│   ├── sec/         What the security plugin adds, on a build that has it
│   ├── fuzz/        Adversarial sweeps: parameters, bodies, filters, protocol
│   ├── net/         Transport-level abuse driven from a Test Agent
│   ├── stress/      Parallel load, session churn, connection floods
│   └── addons/      External test subsets, generated (ADDONS)
├── conf/addons/     Manifests naming where those subsets come from
├── examples/addon/  The smallest complete addon
└── scripts/         run.sh, sut.sh, addons.sh and the usual TE helpers
```

## Prerequisites

Three checkouts side by side:

```
<workspace>/
├── isabelle-core        # the server under test
├── isabelle-ts          # this suite
└── test-environment     # https://github.com/interpretica-io/test-environment
```

plus a MongoDB reachable at `mongodb://127.0.0.1:27017` (override with
`TE_ISABELLE_DB_URL`) and a Rust toolchain, unless a built binary is passed
via `TE_ISABELLE_BIN`.

The suite runs one Test Agent, declared in `conf/rcf.conf` with no host,
which means it is started on the engine host itself - inside the build
container, next to the Tester. Nothing has to be provisioned for it: no
remote login, no hardware.

**Every request the suite makes is made by that agent.** The HTTP client in
`isabelle-ts/lib/tsapi_http.c` is a thin layer over the agent's socket calls:
`rpc_socket`, `rpc_connect`, `rpc_send`, `rpc_recv`. The test process itself
never opens a socket to the server. That is what makes the transport tests
possible at all - a connection the test owns can be written one byte at a
time, given a receive buffer of a few hundred bytes, or torn down with a
reset - and it is what lets a test drive several clients at once by driving
several of the agent's RPC servers at once.

Two details of that arrangement are worth knowing when reading the code:

- The client keeps one RPC server per thread, so a test that starts threads
  gets genuinely parallel traffic rather than requests queued behind one
  server.
- Where requests have to arrive *together* - `itm/concurrency` - the test
  takes a fleet of RPC servers and fires every send asynchronously
  (`RCF_RPC_CALL`) before collecting any of them, so the last request leaves
  before the first answer is back.

Running a program on the agent - `stress/traffic` uses a real HTTP load
generator - needs the agent's RPC servers to carry the job calls. That is
what `TE_TA_APP([ta_rpcprovider], ...)` in `conf/builder.conf` builds and
what `/agent:Agt_A/rpcprovider:` in `conf/cs.conf.local` switches on: without
that node the agent forks RPC servers out of itself, and those know only the
socket calls.

## Running

With Docker, which is the reliable path because the build image carries every
TE dependency:

```sh
./scripts/run.sh docker guess --cfg=localhost
```

Natively, if the host has meson, openssl, zlib, libtirpc and the rest of the
TE build dependencies:

```sh
./scripts/run.sh guess --cfg=localhost
```

The `stress` group carries the `LONG_TERM` requirement, so the default
profile leaves it out. To include it:

```sh
./scripts/run.sh docker guess --cfg=stress
```

and to run nothing else:

```sh
./scripts/run.sh docker guess --cfg=stress --tester-run=isabelle-ts/stress
```

Either way `run.sh` starts the server under test before the dispatcher and
stops it afterwards, building it first: unconditionally, because a suite that
reports on whatever binary was lying around is worse than one that does not
run. Set `TE_ISABELLE_BIN` to say "test this artifact, do not rebuild it".
The server always runs on the host - it needs MongoDB and a Rust toolchain -
and the tests inside the container reach it through `host.docker.internal`.

To run against a server somebody else started, point the suite at it and skip
the lifecycle management:

```sh
TE_ISABELLE_URL=http://10.0.0.5:8090 ./scripts/run.sh guess --cfg=localhost --no-sut
```

## Plugins

Core ships as a library plus a dev binary with no plugins. A deployment is a
generated shell crate that links the library against the plugins its flavour
names, and a plugin is not a switch on the side: it takes over hooks the core
leaves unimplemented, so a flavoured server answers differently. The suite
therefore builds the server it tests.

A configuration whose name matches `conf/flavours/<name>.json` selects that
plugin set:

```sh
./scripts/run.sh docker guess --cfg=security
```

builds core against `isabelle-plugin-security` and runs everything, including
the `sec` group, which carries the `SECURITY` requirement and is skipped by
every other profile. The flavour name doubles as a TRC tag, so an iteration
that answers differently once the plugin is loaded is recorded against the
tag rather than in a second database.

What changes under `security`, and is what `sec` checks:

| | plain core | with the plugin |
|---|---|---|
| a self-read of one's own account | carries the password hash | hash and salt are stripped |
| an admin's read of any account | carries the hash | hash and salt are stripped |
| another account, read by identifier | returned, credentials redacted | not returned at all |
| a listing of the account collection | full records | names and role flags only |
| writing `password` as a field | stored | refused |
| a second account on a taken login or e-mail | created | refused |
| `/avatar`, `/avatar/upload` | no such route | served |

One seed serves both: hook dispatch is a broadcast, so hook names cost
nothing on a server with no plugin to answer them. Routes do not - a
registered path with no plugin behind it panics the worker - so the two the
plugin serves live in `data-seed.security/`, an overlay `sut.sh` merges in
when the flavour calls for it. See `data-seed/README.md`.

To build a flavour from a local plugin checkout rather than its published
tag, drop a `<flavour>.dbg` next to the JSON; `conf/flavours/README.md` has
the shape.

## Addons

A deployment usually has tests of its own: for its plugins, its collections,
its data. An addon is such a group, living in a git repository or a directory
outside this one and compiled into the suite as if it had always been part of
it.

```sh
./scripts/run.sh docker guess --cfg=security --addon=midair
```

`conf/addons/<name>.json` says where the sources come from - a `url` and a
`ref`, or a `path` for the one you are writing. An addon is `tests/` (a test
package like `isabelle-ts/sec`), an optional `data-seed/` laid over the
suite's own before the server starts, and an optional `tests/trc.xml` saying
what its tests are expected to do. All three are the addon's own: it can add
a collection, record a known failure or tighten an expectation without
touching this repository.

It is compiled into the suite rather than built beside it because every test
needs the suite library - the HTTP client, the Isabelle Core helpers, the
account and item plumbing - and a separate TE suite would have to carry a
copy of all of it. `scripts/addons.sh` fetches the sources and generates the
glue that makes the group part of the build; `isabelle-ts/addons/` is where
it lands, and everything in it but the prologue is generated.

Expectations arrive the same way: `conf/trc.xml` XIncludes a generated
`conf/trc.addons.xml`, which in turn includes the `trc.xml` of every selected
addon, so an addon's results are held to the same standard as everything else
without its expectations living here.

Nothing is fetched, built or run unless something selects it: the group
carries the `ADDONS` requirement, which every run without an addon filters
out. `examples/addon` is the smallest complete one and
`conf/addons/README.md` is the reference.

## Results

- `cat log.txt` - plain-text log, one block per iteration.
- `./scripts/html-log.sh` - HTML report.
- `./scripts/trc.sh` - TRC report; every iteration in `conf/trc.xml` is
  expected to pass, so anything else is a regression.
- `sut/isabelle-core.log` - stdout and stderr of the server under test,
  which is the first place to look when a test fails for reasons the HTTP
  answer does not explain.

## Sweeps and load

Two groups exist to make defects fall out rather than to check one statement
each.

`fuzz` throws hostile input at every parameter, body, filter and at the
protocol itself. A sweep does not stop at the first misbehaviour: it
classifies every answer and reports one verdict per class, so a run says what
kinds of thing are wrong rather than which one happened to come first. The
corpus is deterministic - the seed is `TE_ISABELLE_FUZZ_SEED`, the number of
generated cases `TE_ISABELLE_FUZZ_CASES` - so the expected verdicts in the
TRC database mean something. Change the seed to go hunting; anything new
shows up as an unexpected verdict.

`stress` runs the same operations from many clients at once and records what
it measured through the MI log, so runs can be compared. Fleet size and
duration come from `TE_ISABELLE_STRESS_WORKERS` and
`TE_ISABELLE_STRESS_ROUNDS`; the connection flood takes
`TE_ISABELLE_FLOOD_CONNECTIONS`, `TE_ISABELLE_FLOOD_HOLD` and
`TE_ISABELLE_FLOOD_BUDGET`.

`net` generates its traffic from the Test Agent, through socket calls the
test makes one at a time: a connection is opened, a byte is written, a
receive buffer is set to a few hundred bytes, a connection is torn down with
a reset rather than a close. None of that is something a client library will
do on request, and all of it is what a client on a bad link - or a client
that means harm - does routinely. The knobs are
`TE_ISABELLE_SLOW_CONNECTIONS`, `TE_ISABELLE_SLOW_ROUNDS`,
`TE_ISABELLE_SLOW_INTERVAL`, `TE_ISABELLE_SLOW_READERS`,
`TE_ISABELLE_SLOW_ITEMS` and `TE_ISABELLE_ABORTS`.

One caveat about this environment. The agent runs inside the container while
the server runs on the host, so everything measured under load includes the
container's network path. Where a test cannot tell the two apart - a connect
that stalls under a storm of resets, a probe that takes seconds while
hundreds of connections are held - it reports the number and records both
outcomes as expected, rather than attributing a stall to the server it cannot
prove caused it.

## Known issues

Thirteen iterations in the default profile, and two more under `stress`, are
expected to fail. They are recorded in `conf/trc.xml`
with their verdicts, so a run reports them as known issues rather than as
regressions - and reports it loudly if one of them starts passing.

| Iteration | What it shows |
|---|---|
| `auth/revocation` | A session cookie copied before a logout keeps working afterwards. Sessions live entirely in the cookie, so there is no server-side record to invalidate: a stolen session cannot be cut short, by the user or by an operator. |
| `auth/user_exposure` | Any logged-in account can list the `user` collection in full, stored password hashes and live one-time codes included. Redaction is supplied by plugins, so this is what a deployment gets before it installs one. |
| `itm/malformed_query` (`edit_id`, `del_id`) | `/itm/edit` and `/itm/del` parse the query string with an unwrap, so `id=abc` panics the handler. The client gets a closed connection and no status at all; the server itself survives. `/itm/list` answers 400 for the same input. |
| `itm/concurrency` | Sixteen simultaneous creations are handed two distinct identifiers between them, so fourteen items are silently lost. The identifier is read from a counter outside the lock that guards the write. |
| `itm/list_edges` (`limit_zero`) | `limit=0` - what a client sends when it wants the count and no items - reaches the database as it stands, where zero means "no limit", so the whole collection comes back. |
| `smoke/payload_limit` (`form_over`) | The maximum body size is carried by the payload configuration, which the JSON extractor consults and the multipart reader does not. The limit therefore does not cover the endpoints that accept uploads. |
| `setting/secret_fields` (`credential`) | The secret store masks a field when its name starts with `secret`. A value stored as `password`, `api_key` or `token` comes back in clear to any administrator session. |
| `fuzz/query` (`edit`, `del`), `fuzz/body` (`multipart`) | The same unwrap, found in bulk: 160 of 692 swept requests to each write endpoint died without an answer, and the server logged 322 panics over one run. |
| `fuzz/protocol` | A request carrying both `Content-Length` and `Transfer-Encoding` is accepted. Behind an intermediary that resolves the ambiguity differently, that is how one request becomes two. |
| `fuzz/hang` | A multipart body that opens a part and never closes it - framing otherwise correct - is never answered at all. The handler waits for a field that cannot arrive, and nothing on the server side cuts it short. |
| `stress/parallel_load` | Under sixteen concurrent clients, 181 of 320 items read back straight after creation held another client's data, and three were already gone. The identifier race, quantified. |
| `stress/session_churn` | Five of twenty role changes were not visible to the login that followed them. A login in flight when the account is written re-populates the account cache with what it read before the write, so a revoked role stays effective for up to the cache lifetime. |
| `net/slowloris` (`body`) | Connections whose headers are complete and whose body arrives one byte at a time are held open indefinitely - 128 of them, for the whole test, none closed. The same connections with unfinished *headers* are all closed after about twelve seconds, so the timeout exists; it just does not cover the body. |
| `stress/traffic` | A load generator sending 2000 requests, 16 at a time, gives up around request 1200: one request exceeds its 30-second socket timeout. Reproduced on both endpoints it targets. |
| `net/slow_read` (intermittent) | After sixty-four clients ask for a listing and refuse to read it, the server sometimes stops accepting new connections: one run answered the next request after 68 seconds, another answered at once. Both outcomes are recorded as expected, and the measured recovery time says which one a run saw. |

## Configuration

`scripts/sut.sh` starts the server; both it and the tests read the same
environment variables, so overriding one keeps them in agreement.

| Variable | Default | Meaning |
|---|---|---|
| `TE_ISABELLE_URL` | `http://127.0.0.1:8099` | Where the tests look for the server. Set it to skip starting one. |
| `TE_ISABELLE_SRC` | `../isabelle-core` | Sources, used when the binary has to be built |
| `TE_ISABELLE_BIN` | `${TE_ISABELLE_SRC}/target/debug/isabelle-core` | Binary to run |
| `TE_ISABELLE_PORT` | `8099` | Port the server binds |
| `TE_ISABELLE_DB` | `isabelle_ts` | Database name, dropped before every run |
| `TE_ISABELLE_DB_URL` | `mongodb://127.0.0.1:27017` | MongoDB to use |
| `TE_ISABELLE_RUNDIR` |  `sut` | Scratch directory: seeded data, PID file, server log |
| `TE_ISABELLE_DATADIR` | set by `run.sh` | Data directory of the server, as the server sees it. Tests that name a file in it are skipped when it is unset. |
| `TE_ISABELLE_ADMIN_LOGIN` / `_EMAIL` / `_PASSWORD` | `tsadmin` / `tsadmin@isabelle.test` / `adminpass123` | Seeded administrator |
| `TE_ISABELLE_USER_LOGIN` / `_EMAIL` / `_PASSWORD` | `tsuser` / `tsuser@isabelle.test` / `userpass123` | Seeded regular user |
| `TE_ISABELLE_INACTIVE_LOGIN` | `tsinactive` | Seeded account that was never activated |
| `TE_ISABELLE_COLLECTION` | `note` | Collection the item tests write to |
| `TE_ISABELLE_ALLOWED_ORIGIN` | `http://localhost:8080` | Origin derived from `--pub-url` |
| `TE_ISABELLE_EXTRA_ORIGIN` | `http://ts.isabelle.test` | Origin passed via `--cors-origin` |
| `TE_ISABELLE_DENIED_ORIGIN` | `http://evil.isabelle.test` | Origin that must get no CORS headers |

## Seed data

`data-seed/` is a file-store database: `internals.js` declares the
collections (`user`, `note`) and the site defaults, and
`collection/user/*/data.js` holds the three accounts the tests use. On start
the server finds an empty MongoDB and seeds it from this directory, so
changing an account here changes what the tests log in with.

Passwords are stored as Argon2 hashes. To change one, hash the new password
with the same parameters `isabelle-core` uses (`Argon2::default()`, i.e.
Argon2id, m=19456, t=2, p=1) and replace the `password` field.

## Adding a test

1. Drop a `<name>.c` into the group directory, following the shape of the
   tests already there.
2. Add it to `tests` in that group's `meson.build`.
3. Add a `<run>` block with its parameters to the group's `package.xml`.
4. Mirror the new iterations in `conf/trc.xml`, otherwise the report flags
   them as unexpected.

## License

MIT, like Isabelle Core itself. See `LICENSE`.
