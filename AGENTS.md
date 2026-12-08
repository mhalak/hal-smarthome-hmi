# Repository working agreement

- Write code, documentation, issues and PRs in English. HMI on-screen text is English.
- Keep main buildable. Start each increment from current main; use short-lived branches and small PRs linked to issues. Preserve a recoverable working baseline for hardware changes.
- When working concurrently, use separate worktrees and coordinate ownership. Never overwrite another contributor's uncommitted changes. Hand off exact commit SHAs.
- Develop behavior test first (Red → Green → Refactor). Include relevant regression tests and report the commands and actual results. Cover missing, stale and malformed data, valid zero and sign boundaries where relevant. Documentation-only changes do not require manufactured tests.
- Keep shared transport contracts versioned and test the same fixtures with producers and consumers. Preserve compatible IDs, units, configuration and safe defaults. Keep unfinished equipment-control behavior disabled and unreachable by default.
- Review the exact candidate and require green applicable CI and required reviews before merging. Run the HMI reference validator, relevant behavior tests and the firmware builds that CI runs for firmware changes (bench, hwtest and live; production only on a manual run, owner decision 2026-12-08). Reference validation alone is not a firmware build. Never represent unexecuted tests as passed.
- Keep credentials, SDK installs, builds, board backups, site-specific assets and machine-specific settings out of Git. Commit source, tests, documentation and firmware dependency locks.
- For hardware validation record the commit SHA, build result, artifact digest, board revision and physical checks. A successful flash verifies a write; verify cold boot, display and applicable touch separately. Keep the last known working image recoverable.
- AI-assisted PRs include an Agent usage section with agent/model and PR-scoped input, output and total tokens, when available. Clearly label estimates and unavailable details.

## Merge-first development

- Finish, review, validate and merge each increment before starting dependent work. Parallel independent work requires non-overlapping ownership.
- Check existing PRs and CI first. Prioritize fixing failures, resolving conflicts and merging ready increments. Do not bypass checks, required reviews or explicit holds.
- Require the Code coverage workflow to pass (at least 90% line/statement coverage independently for each measured scope; no rounding or averaging).
- Before merging, verify the current base, exact head SHA and applicable green checks. Use a squash merge pinned to that head. After merge, verify it landed, update linked issues and refresh dependent work from main. Remove merged branches when permitted.
- Merge, release and physical deployment are separate actions. Merging does not authorize flashing or production deployment.

## HMI layered architecture

- Follow [the layered architecture](hmi/docs/architecture/layered-software-architecture.md) and [source layout](hmi/firmware/components/README.md). Place new firmware code in its owning component, not in main/.
- Keep application/domain code independent of communication and board drivers; use GMR and public service interfaces. GMR must not depend on communication, graphics or BSP. Separate transport and GUI; only the composition root coordinates startup.
- Declare direct build dependencies explicitly, keep private headers private, and review new cross-layer dependencies. Document transitional exceptions and do not extend them without review.
- Architecture placeholders are intentionally inactive. Do not compile them, invent fake success behavior or add public APIs before contracts are agreed.

## Privacy and safety

- Use synthetic examples and fixtures. Never commit site profiles, real entity IDs, floor plans, credentials or device-specific deployment records.
- Follow [SECURITY.md](SECURITY.md) for vulnerability reporting and preserve third-party notices.
