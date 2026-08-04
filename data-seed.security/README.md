# Seed overlay: security

Merged into `data-seed/internals.js` by `scripts/sut.sh` when the server
under test is built with the `security` flavour. Only the sections named here
are touched; everything else in the seed is left alone.

## Why the routes are not in the shared seed

Hook names are inert without the plugin that answers to them: dispatch is a
broadcast, and with no plugins registered it reaches nobody. Routes are not.
`extra_route` makes the core register the path with actix, and a request that
then reaches no plugin comes back as `WebResponse::NotImplemented`, which
`conv_response` meets with `todo!()` - a panic in the worker, and a dropped
connection for the client.

So the hooks live in the shared seed and the routes live here: a route only
exists on a server that has something to serve it.
