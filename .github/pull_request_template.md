## What changed

## Verification

- [ ] `tools/check.sh` passes locally
- [ ] The PR title is the intended commit subject (conventional commits)
- [ ] No private paths, firmware, owner material, logs or captures
- [ ] For a milestone close: `tools/milestone-close.sh` passes after the release

## Release

- [ ] This PR is a milestone close and will be followed by an annotated `vX.Y.Z`
      tag on the merge commit; the tag-triggered `Release` workflow creates the
      GitHub Release from `docs/releases/vX.Y.Z.md`
- [ ] The Deck package is not attached (owner-only)
