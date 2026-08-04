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

## Expectations

An addon says what its tests should do in `tests/trc.xml`, the same shape as
`conf/trc.xml` but rooted at the addon's own package:

```xml
<test name="midair" type="package">
  <objective>Midair plugin tests</objective>
  <notes />
  <iter result="PASSED">
    <notes />
    <test name="booking" type="script">
      <objective>Booking lifecycle</objective>
      <notes />
      <iter result="PASSED">
        <arg name="role">admin</arg>
        <notes />
      </iter>
    </test>
  </iter>
</test>
```

The paths continue the ones in `conf/trc.xml` rather than starting again: the
root element is the package the addon becomes, so its tests sit at
`isabelle-ts/addons/<name>/...`.

It is pulled in rather than copied. `conf/trc.xml` XIncludes
`conf/trc.addons.xml`, which `scripts/addons.sh` regenerates on every run and
which XIncludes the file above; TRC resolves both when it opens the database.
An addon therefore owns its expectations - recording a known failure, or
tightening one - without touching this repository.

An addon that ships no `tests/trc.xml` has its iterations reported as new,
which is what an expectation nobody wrote should look like. The sync says so
when it notices.

`examples/addon/tests/trc.xml` is a working one.
