# Threedeuce

- Use portable C. Keep the machine clock, bus, cartridge, input, video and
  audio independent of wall time, UI and host adapters. Share the machine
  across native consumers and libretro.
- Keep firmware, cartridges, saves, machine paths, individual library
  inventories, logs and captures in ignored local or external storage. Use
  original redistributable fixtures and establish source and asset rights
  individually. Review staged material and package contents.
- Use the [maintainer workflow](docs/maintainer-workflow.md). If an authorized
  planning checkout is available, keep OpenGSD source commits disabled for
  planning and use its separate save command at workflow checkpoints.
- End every milestone with a release. Merge to `main` with the required checks
  green, cut an annotated `vX.Y.Z` tag on the merge commit, and let the
  tag-triggered `Release` workflow create the GitHub Release from
  `docs/releases/`. `main` CI green and a clean tree are prerequisites for the
  next milestone. The Deck package is owner-only and is not a release asset.
- At each milestone step, refresh the rolling roadmap across immediate,
  near-, mid-, and long-term horizons. Compare candidates against current
  evidence, select the next one, and use focused, inexpensive read-only
  subagents to scope and challenge it until another pass is unlikely to
  change a decision. Give OpenGSD the recommended outcome, acceptance
  evidence, prerequisites, and open decisions. Leave formal phase discussion,
  planning, execution, and verification to their downstream workflows.
- Run bounded tests in the background by default. Give refusals and the first
  guest stop path-free diagnostics. Distinguish guest progress, frame/PCM
  callbacks, actual frontend launch and observed play. Retain an authored
  positive control and a meaningful negative control.
- Use one canonical local gate in CI. Verify the actual installed package and
  record the tested revision, artifact digest, environment and scope.
- In C, make ownership, lengths, state validity and clock units explicit. Use
  fixed-width guest data, explicit endian conversion and checked arithmetic
  at serialization and media boundaries. Avoid unaligned casts, signed
  overflow and implicit host layout. Use instance-owned state and small
  dependency boundaries.
- As implementation lands, run strict compiler diagnostics and static analysis
  on the local/PR path. Use sanitizers, deterministic properties, targeted
  mutation controls and bounded fuzzing for distinct failure classes. Turn
  minimized failures into cheap normal regressions. Measure the actual CI
  critical path before adding caches, parallel jobs or larger matrices.
- Treat media and serialized state as untrusted inputs. Bound memory and guest
  execution, validate before applying changes, and preserve the active
  session on failed loads where the API promises it. Keep host access outside
  guest logic. Prefer small, flat dependencies; review licenses, provenance,
  maintenance and update cost for copied code and dependencies.
- Start verification at the cheapest useful seam. Use one-off probes for
  one-off questions, put recurring controls in CI, and leave physical or
  subjective checks for a real host when needed. Name disposable containers,
  images and volumes for the project and remove task-owned resources after use.
