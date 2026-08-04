# Seed

The file store `scripts/sut.sh` starts the server from. On an empty database
the server imports it once and then works out of MongoDB; the files are never
read again, so anything changed here only takes effect on the next run (the
database is dropped before each one).

## Accounts

Three, all sharing the password the suite defaults to:

| id | login        | role                 |
|----|--------------|----------------------|
| 1  | `tsadmin`    | administrator        |
| 2  | `tsuser`     | ordinary, active     |
| 3  | `tsinactive` | provisioned, blocked |

Each carries a `salt` alongside its Argon2 `password`, and the two match: the
salt is the one already encoded in the hash.

That is not decoration. `security_collection_read_hook` reads every account
at startup and, finding no salt, mints one *and re-hashes the stored value* -
treating the existing hash as if it were a plaintext password. The accounts
survive but no longer log in with anything, and every test that needs an
identity fails somewhere far from the cause. Plain core neither writes nor
reads the field, and `salt` matches `CREDENTIAL_MARKERS`, so it is redacted
from anyone who is not the owner exactly like `password` already was.

## Hooks

`internals.js` names the hooks the security plugin implements. Hook dispatch
is a broadcast to whatever plugin actors are registered, so with plain core
these names reach nobody and cost nothing - which is what lets one seed serve
both `--cfg=localhost` and `--cfg=security`.

Two spellings, and they are not interchangeable:

- `item_pre_edit_hook` and `item_post_edit_hook` bind per collection, so the
  value is `"collection:handler"` (or `"*:handler"` for every collection).
- `itm_list_filter_hook`, `itm_auth_hook`, `collection_read_hook` and
  `otp_hook` are flat handler lists - a value of `"user:security_..."` there
  yields a handler name no plugin answers to, and the hook silently does
  nothing.

`extra_route` is `"path:method:handler"`; the method decides whether the path
is registered for GET or POST, and nothing else parses it. It is *not* here,
though the security plugin registers two: a route with no plugin behind it
panics the worker rather than answering. See `data-seed.security/README.md`,
which is the overlay `scripts/sut.sh` merges in when the flavour calls for
it.
