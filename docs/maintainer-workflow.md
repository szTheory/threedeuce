# Maintainer workflow

After cloning, run `git config core.hooksPath .githooks` once. Run
`tools/check.sh` locally. GitHub Actions runs the same gate from a full
source checkout. Add the implementation's checks to this entry point when
they become available.

The hooks and CI reject reserved private paths in the source index and
reachable history. The history check also reads reachable commit messages and
all local tag messages for home directory paths and private trace lines. Hooks
can be bypassed. Require the `gate` check when
configuring branch protection. Review staged content and package contents as
well, since a path check cannot recognize private material copied to an
ordinary source file or log. Use explicit package inputs.

Keep machine-specific assets in ignored local directories or external storage.
The source-only clone contains everything needed to run the source gate.

Pull-request CI runs on Linux only. A Linux pass proves nothing about macOS or
Windows. The `Platforms` workflow runs `tools/check.sh --platform` on both,
weekly when `main` has changed and on manual dispatch. Dispatch it for changes
to platform-specific code. Before publishing anything, the publishing workflow
must call `Platforms`, list that job in `needs`, grant it `actions: read` and
`contents: read`, and run `tools/check.sh` itself. `tools/check-ci-policy.sh`
checks the `needs` and the gate run.

Each hosted job is limited to 5 minutes of run time, which the same check
enforces; observed job run times were 2 to 66 s. The preview ABI test and
RetroArch startup have their own limits. On a slow or translated host, set
`THREEDEUCE_TIMEOUT_SCALE` (1 to 10) to multiply both: set it in the shell, or
in `.env` and run the preview script through `tools/with-env.sh`.

## Releases

Every milestone ends with a GitHub Release from a green `main`.

1. Merge the milestone branch to `main` with the required `gate` check green.
2. Run `tools/check.sh` and dispatch `Platforms` on the final `main` commit if
   the release workflow has not already run it.
3. Run `tools/check-release-config.sh` locally; it checks `VERSION`, the
   `docs/releases/vX.Y.Z.md` notes, and the release workflow's shape.
4. Cut an annotated tag on the merge commit and push it:
   `git tag -a vX.Y.Z -m "Threedeuce vX.Y.Z" && git push origin vX.Y.Z`.
5. The tag-triggered `Release` workflow re-runs `tools/check.sh`, calls
   `Platforms`, verifies the tag and notes, and creates the GitHub Release.
6. Run `tools/milestone-close.sh`; it is read-only and requires a clean tree on
   `main`, a green `Public history` run, no open pull requests, and the latest
   release matching `VERSION`.

The Deck package is owner-only: it is recorded in the release notes by revision
and digest, never attached. Do not tag a milestone without a release, and do not
start the next milestone until `tools/milestone-close.sh` passes.


Measured on 2026-12-17 on an arm64 macOS host with the linux/amd64 image
translated, load average about 13, revision f86e56a with temporary timers and
the authored fixture:

| Step | Limit | Three runs |
|------|-------|------------|
| ABI test | 20 s | 0.29, 0.23, 0.33 s |
| RetroArch startup | 45 s | 2.26, 2.19, 2.26 s |

Each authored trace fixture has one transcript file in `tests/transcripts`.
Edit it by hand; there is no option that writes it from tracer output.
`Platforms` runs the transcripts on macOS and Windows.

The public tree check also refuses a private firmware trace line, in the index
and in reachable history, when it starts a line, after at most blanks, diff,
quote or list marks, line numbers or `file:` prefixes. It does not catch a line
pasted after other text or behind another prefix, such as a table bar, a comment
mark, a backtick or `authored`. It does not decode UTF-16 (the default of
Windows PowerShell redirection), skip a byte order mark or read file names.
Review staged content all the same.

The `pre-push` hook runs the history check on each pushed ref, before anything
is published. CI runs it again on every pushed branch and tag, but only after
publication: it detects a leak and does not prevent one.

`tools/check.sh --rtf` prints how many times faster than guest time the core
runs the authored fixture, with observers off. Record the figure with the
machine and its load. It is a floor for a small authored guest and says nothing
about game performance. Measured on 2026-12-17 at revision a5c1a02 on a Mac17,9
(Apple M5 Pro) host at load average 45.0: `rtf=6.0`.

`tools/try-preview.sh --stock` counts against `tools/stock-allowance`, so an
agent's stock preview launch takes a run. `--stock --owner` takes none and is
for a person only: agents and scripts never pass `--owner`. Nothing in the
script enforces this.

The allowance counts runs per working tree: the slots are in the ignored
`.local/stock-runs`, so a new worktree or clone, or `git clean -x`, starts over.
Do not use any of these to get more runs.
