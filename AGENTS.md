# AGENTS.md - busbar

Guide for agents and contributors. busbar shows what is plugged into a Linux computer, how each device is connected, and whether the link runs as fast as it can. It is library first: all logic is in `libbusbar-1.0`; the `busbar` binary only presents it, as a command line (default), a terminal interface (`-b tui`) or a GTK window (`-b gtk`). gnu89 C, GLib/GObject, AGPL-3.0-or-later. Longer documentation is org-mode, from `docs/index.org`.

## Hard rules

1. **Nothing that can block runs on the main thread.** No file, sysfs or directory access, no D-Bus call that waits, no child process, no sleep. Work goes through `busbar_io_run_async()` (`src/util/busbar-io-private.h`); every blocking helper calls `busbar_io_assert_worker()`, which aborts elsewhere. Public functions that need such work are `_async`/`_finish` only: never add a synchronous variant, not even "for the CLI". `make blocking-check` must pass; do not widen its exceptions. See `docs/architecture/threading.org`.
2. **busbar only reads.** It never writes to sysfs, resets a port, changes a driver or a setting, or raises its privileges. The one action is safe eject, through UDisks2, after the user agreed.
3. **Never guess.** A value the system does not give is absent, with a note that says why. An estimate is labelled as one.
4. **Private by default.** Serial numbers, OS device ids and hardware addresses stay out of every output unless the user passes `--ids`. busbar makes no network request.
5. **Names from devices are untrusted.** A USB product string can hold anything. Escape it for the output it goes to (HTML, Markdown, org, terminal, Pango markup).
6. **Parity.** What one client shows, every client shows. Pages and actions are registered in the library, and a client without a handler for one fails the tests. Add content to the library's page, not to a client.
7. **Layering.** `clients/` includes only `<busbar.h>` and its toolkit; `src/` never includes a toolkit. `make layering-check` must pass, and so must a build with `GTK=0 TUI=0`.

## Build and test

```bash
make                            # library and binary (build/release)
make check                      # layering, blocking calls, tests
make DEBUG=1 ASAN=1 UBSAN=1 tests
make GTK=0 TUI=0 MCP=0 tests    # the least there is
make gir                        # introspection; scanner warnings are errors
make print-deps                 # Fedora packages
make help                       # every target
```

Run `make clean` and `make` as separate steps, never `make -j clean all`. Zero warnings, and never by lowering the warning flags. Tests are hermetic: a private HOME, no session bus, no display but a private one for the GTK client, fixture device trees. A test never needs real hardware.

## Code style

- `-std=gnu89`, `gcc`, `/* */` comments only, TAB indentation (4 wide), declarations at the start of a block.
- Types `BusbarPascalCase`, functions `busbar_snake_case()`, macros `BUSBAR_UPPER_CASE`. Explicit casts.
- One parameter per line in declarations and definitions; the return type on its own line.
- `g_autoptr()`, `g_autofree`, `g_steal_pointer()`. An auto variable is initialised where it is declared.
- Public API has GTK-Doc comments with GObject Introspection annotations. A comment says why, who owns what, and what happens on failure.
- Every file starts with its name and purpose, the copyright line and the SPDX line. A file whose rules or wording come from Plugged also says so (see `NOTICE`).

## Layout

- `src/busbar.h` - the umbrella header, the only one consumers include
- `src/core/` - types, errors, version; `busbar-app.c`, which owns all state and is what clients talk to
- `src/config/`, `src/fleet/`, `src/action/` - settings; shared-folder summaries; the action list and safe eject
- `src/util/busbar-io.c` - worker threads, deadlines, guarded file access
- `src/model/` - speeds, devices, ports, the snapshot (public structs, immutable once scanned)
- `src/probe/` - collectors (worker threads), parsers (pure), `busbar-assemble.c` (joins them)
- `src/rules/` - `busbar-issue.c` (every judgement and its advice), `busbar-query.c` (filters)
- `src/document/` - `busbar-page.c` (what each page shows), `busbar-data.c` (JSON/YAML), `busbar-layout.c` (lines for a character grid, used by text output and the TUI), `busbar-render.c`
- `src/theme/`, `src/history/` - palettes; events, their diff and the log file
- `src/mcp/` - the pages as read-only tools for AI agents; the only file that knows mcp-glib
- `data/` - the systemd user unit, desktop entry and icon
- `clients/cli/`, `clients/tui/`, `clients/gtk/` - the clients; `clients/busbar-client.c` - what the interactive ones share
- `tests/fixtures/*.tree` - invented computers as text; anything private in them holds the word SECRET
- `clients/main.c` - options and the choice of frontend
- `config.mk`, `rules.mk`, `Makefile` - configuration, rules, source lists and targets

## Workflow

- Work happens in a git worktree under `trees/<name>` on its own branch (`git worktree add trees/<name> -b <branch> master`), never in the main checkout. Run `git submodule update --init` in a new worktree.
- Conventional Commits (`feat(probe): ...`, `fix`, `docs`, `test`, `refactor`). Docs change in the same commit as the code.
- Never change the host system to get a package: name the Fedora package and add it to `docs/building.org`.
- Do not push unless asked, except that a version bump is pushed with its tag at once (see Versioning). The remote is `origin`, `git@git-ssh.podbielniak.com:zachpodbielniak/busbar.git`.

## Versioning

The version lives in `config.mk` (`VERSION_MAJOR`, `VERSION_MINOR`, `VERSION_MICRO`) and every release on master carries an annotated tag `v<MAJOR>.<MINOR>.<MICRO>` (e.g. `v0.5.0`) on the commit that sets it.

- **Micro** (+1): every change landing on master that changes what is built: bug fixes, small features, new options, polish (`fix`, `perf`, small `feat`, `refactor`). Changes that touch only docs, tests or tooling (`docs`, `test`, `ci`, `chore`) do not bump; they ride with the next release.
- **Minor** (+1, micro back to 0): a major feature (a new subsystem, a new page in every client, a milestone in `docs/roadmap.org`), or anything that breaks compatibility: a config key, the event log or fleet file format, the C API or ABI of `libbusbar`, the GIR API, or CLI commands and output.
- **Major**: never bumped without asking the user first.

One bump per landing, the highest kind it contains: a run of commits that lands together bumps once.

- **Every landing is released at once.** Each landing on master that changes the build bumps, is tagged and is pushed immediately with its tag; nothing that changes the build waits on master untagged. Tag only after these pass, in order, with no warnings:

  ```bash
  make clean
  make
  make check
  make GTK=0 TUI=0 MCP=0 check
  make DEBUG=1 ASAN=1 UBSAN=1 check
  make gir
  ```

- **Merging a branch** (the usual case here): bump in the merge commit itself, so the tag marks the merge and the branch never carries a version:

  ```bash
  git merge --no-ff --no-commit <branch>
  $EDITOR config.mk                        # bump VERSION_MINOR or VERSION_MICRO
  # run the checks above
  git commit                               # the message names the new version
  git tag -a v0.6.0 -m 'busbar 0.6.0: what it adds'
  git push origin master v0.6.0
  ```

- Tag only a commit whose `config.mk` matches the tag, after its build and tests pass. Never move or delete a pushed tag; a broken release is fixed by the next micro.
- **Dependencies are pinned to tags.** `deps/yaml-glib` and `deps/mcp-glib` are bumped deliberately to a tagged release (`build(deps): mcp-glib vX.Y.Z -- why`), and the suite runs against the new pin before the bump lands. A change needed in one of them lands there first, tagged, and is then pinned.
- A version bump is always pushed with its tag. Anything else waits for the user to ask.
