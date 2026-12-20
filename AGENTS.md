# Agent instructions

Start with `docs/HANDOVER_CODEX.md`: current state, the owner's rules, the build/test/install loop and the next steps.
Short version of the rules: build only on the GTHost server (`ssh jjennison@100.87.130.114`); finish approved work end to end including installing the app;
never delete files, build trees, images or branches that were not named; check a device's model before installing to it (Razr ZP22235MHM for NIA, never the LCARS Tablet);
log every step honestly in `docs/handover/NIA_WORK_LOG.md`; do not end a turn announcing future work.

## Review-build app-menu policy — Owner directive 2026-10-29

Review builds must not register a new app-menu launcher for every commit. The
2026-10-28 cleanup found 105 side-by-side P2/P3 review entries; 103 obsolete
entries were archived. Preserve the regular installed app, accepted P2
`07f2b33`, and installed P3 review `c14a5b9` shortcuts unless a later scoped
Owner direction changes that selection.

- Build/extract review candidates and retain exact commit/artifact identity and
  separate profiles as required, but launch them through their commit-specific
  command wrappers or the existing private acceptance flow. Do not create or
  copy commit-named `.desktop` files into any XDG applications directory,
  Desktop folder, dock, or app-menu registration path as part of review setup.
- Creating a review build does not select it as the current app and does not
  authorize retargeting the accepted app shortcut. Preserve existing acceptance,
  installation, release, and profile-isolation gates.
- Only if the Owner explicitly requests a new menu-accessible review shortcut,
  use one stable desktop ID per review track (for example
  `nozzle-it-all-p3-review.desktop`), inspect the existing slot, and record its
  exact selected source/artifact/profile. Reuse that slot on an authorized
  candidate replacement; keep prior per-commit wrappers and evidence outside
  menu discovery. Do not silently replace an accepted candidate.
- Before and after review setup, enumerate visible Nozzle It All desktop entries
  through Gio/desktop discovery and record the delta in the existing work log.
  Ordinary review setup must add zero visible entries. An explicitly requested
  review slot may add at most one entry for that track. If setup accidentally
  registers a shortcut, archive only the newly created entry, refresh the desktop
  database, and recheck; do not remove unrelated or accepted entries.
- The normal package keeps its stable `nozzle-it-all.desktop` ID. This policy
  needs no watcher, scheduled cleanup, shell restart, or app/runtime change.

### Enforced review-setup entrypoint — 2026-10-29

Run **all local review-candidate extraction and launcher/wrapper setup** through:

```sh
python3 scripts/review_setup.py --candidate p3-FULL_40_CHARACTER_COMMIT -- /absolute/path/to/setup-command ARGUMENTS
```

This is the review setup entrypoint, not an application build or runtime launcher.
The setup command runs with its working directory and `NOZZLE_REVIEW_WORKSPACE`
set to `~/.local/state/nozzle-it-all/review-builds/<candidate>`. Put extracted
packages, per-commit command wrappers and isolated profiles there. Inputs and the
setup command must already exist outside `/tmp`, which is private in the sandbox.
Writes that try to register a host launcher fail with a read-only filesystem
error. A utility may mask that error with exit status zero; command success alone
does not prove its intended setup succeeded. Menu snapshots are checked separately. Only the candidate tree is writable on the host; home, XDG data
roots, Desktop and existing app/profile files stay read-only. Bubblewrap is
mandatory; namespace/setup failure never runs the command unsandboxed. Receipts
are saved outside the writable candidate tree and record exit status, menu
snapshot digests and guard identity. A failed setup is not acceptance evidence.
The guard does not create, select or replace any visible review slot. A separately
Owner-requested menu selection remains a separate scoped operation. Do not bypass
the entrypoint to resolve a failed setup. This guards ordinary setup commands;
it is not a hostile-code executor or an OS policy for unrelated shell sessions.
`python3 scripts/test_review_setup.py -v` runs focused real-filesystem checks;
`scripts/validate.sh` also runs them before application validation.

The guard pins `/usr/bin/bwrap` and requires a regular binary owned by the same system owner as `/usr/bin`, without
group/other write permission (including inside user namespaces); a PATH shim cannot replace the sandbox. Invalid
relative XDG paths are refused before setup. Receipts enumerate their actual
application/Desktop snapshot roots. Concurrent same-user replacement of state
paths and interrupted-run receipt recovery are outside this ordinary setup
boundary; a missing receipt never proves a command did not run or succeeded.

Review setup also requires system `libseccomp.so.2`: a mandatory filter denies
socket creation/connection so setup cannot register launchers indirectly through
host Unix-socket services. Fetch build inputs before setup; setup has no network
or host-service IPC. Filter construction or application failure has no unfiltered
fallback. This does not change normal application launches or reviewer transport.

The filter also denies io_uring setup/enter/register, closing asynchronous socket
IPC routes. Exit statuses: 0 = command exited zero and menu snapshot unchanged;
1 = command failed with menu unchanged; 2 = setup refused before execution;
3 = command ran but post-execution evidence failed; 4 = menu snapshot changed
(regardless of command exit). The actual command exit remains in the receipt.
Any external concurrent menu change fails closed; never roll back unrelated work.

Command output is relayed to stderr; stdout is reserved for the guard's final
receipt JSON. Unexpected guard exceptions return status 5 (execution status
unknown), not status 1. Filter validation occurs before state-directory creation.
A recognized but unsupported Desktop assignment is refused rather than omitted.

Socketpair and sendto/sendmsg/sendmmsg are also denied: a Unix datagram pair can
address a named host service without connect. Use ordinary pipes for any private
setup IPC; the guard does not permit socketpair IPC. The full denied syscall
list is recorded in each successful receipt.
