# Flavours

A flavour is the plugin list a server build carries. `scripts/sut.sh` hands
one of these files to `isabelle-core`'s `tools/gen_shell.py`, which expands a
shell crate depending on the core library plus every plugin named here; the
resulting binary is what the suite is then run against.

The files have the same shape as the ones in `release-generator/flavours`,
because they are read by the same generator. They live here rather than there
so that a checkout of the suite is enough to build the server it tests.

- `security.json` — core plus `isabelle-plugin-security`, driven by
  `./scripts/run.sh docker guess --cfg=security`.

To build a flavour from a local plugin checkout instead of its published tag,
drop a `<flavour>.dbg` next to the JSON:

```json
{ "isabelle-plugin-security": "../../isabelle-plugin-security" }
```

Relative paths are resolved against this directory. `.dbg` files are ignored
by git on purpose: a build that used one is not a release build, and the
generator says so on stderr when it picks one up.
