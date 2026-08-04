# Addons

An addon is a test group that lives outside this repository and is compiled
into the suite as if it had always been part of it. That is what lets a
deployment keep tests for its own plugins and its own data without forking
the suite they extend.

One manifest per addon, named after it. `--addon=<name>` selects it:

```sh
./scripts/run.sh docker guess --cfg=security --addon=midair
```

`TE_ISABELLE_ADDONS=a,b` does the same, and the two are merged. Nothing is
fetched, built or run unless something selects it: the group carries the
`ADDONS` requirement, and a run that selected nothing filters it out.

## The manifest

From git, pinned:

```json
{
  "url": "https://github.com/interpretica-io/isabelle-ts-midair",
  "ref": "v1.2.0"
}
```

`ref` is a tag, branch or commit, and defaults to `main`. An existing
checkout is fetched and reset to it, because an addon left on a stale
revision reports on code nobody asked about.

From a directory, for the addon you are writing:

```json
{ "path": "../../isabelle-ts-midair" }
```

Relative paths are resolved against this directory. The checkout is used
where it is, through a symbolic link, so editing the addon and re-running the
suite needs no step in between.

## What an addon looks like

```
<addon>/
├── tests/          package.xml, meson.build, and the tests themselves
└── data-seed/      optional; laid over the suite's seed
```

`tests/` is a test package like any group of the suite - `isabelle-ts/sec` is
a working example to copy from. Its `meson.build` reads `package_dir`,
`package_tests_c` and `test_deps` from the suite's own meson files, which is
what hands the addon the suite library: the HTTP client, the Isabelle Core
helpers, the account and item plumbing. Nothing has to be declared to get it.

`data-seed/` is laid over `data-seed/` of the suite before the server starts:
files are copied in, and `internals.js` is merged key by key rather than
replaced, so an addon can declare a collection of its own without dropping
the ones already there. See `data-seed/README.md` for what belongs in that
file - in particular, an addon that registers an `extra_route` needs a plugin
behind it, or the server panics on the first request to that path.

An addon that replaces the seeded accounts rather than adding to them breaks
every helper in the suite library, and the addon group's prologue says so
rather than letting five tests fail for reasons of their own.

`examples/addon` is the smallest complete one, and `conf/addons/example.json`
selects it:

```sh
./scripts/run.sh docker guess --cfg=localhost --addon=example
```

## What is not shared

The expectation database. `conf/trc.xml` describes this suite; an addon's
iterations are unknown to it and are reported as new rather than as
regressions. Merge them in if you want an addon's results held to the same
standard as everything else.
