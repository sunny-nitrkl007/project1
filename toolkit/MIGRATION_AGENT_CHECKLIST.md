# CPM AIS → ROS2 Migration Checklist

Scope: any app being ported from legacy AIS/SCS to ROS2 under this program.

A migration task delivers a **behaviorally identical** app on ROS2. Not an improved one, not a
refactored one, not one with extra capability. If a change doesn't serve "this app now runs on
ROS2 instead of AIS/SCS," it doesn't belong in a migration drop.

---

## 1. Scope

**In scope:**
- Replacing AIS/SCS transport (InterfaceDb, SCS channels) with ROS2 equivalents (topics, services,
  parameters) for the same data, at the same semantic meaning.
- QoS, queue depth, and timing settings needed so the ROS2 transport behaves like the AIS transport
  it replaces (same effective queue size, same reliability/durability characteristics).
- Wrapper/build plumbing genuinely required to compile and run on ROS2 (dependency wiring, include
  paths, CMake/SCons changes scoped to the app being migrated). A shared header/wrapper can pull in
  a dependency transitively even if this app doesn't exercise that code path directly — trace the
  include chain and wire it in explicitly rather than assuming it's already covered.
- Existing comments are preserved as-is unless the specific line they annotate actually changes;
  new changes get their own short, crisp comment wherever practical.

**Out of scope — needs its own separate task/PR, never bundled into a migration drop:**
- New features, new message types beyond what's needed to carry existing data, new capabilities
  the AIS version didn't have.
- Style cleanup: reformatting, renaming, reordering members, changing pass-by-value to
  pass-by-reference, adding `const`/`{}`-initializers — unless the ROS2 toolchain's compiler
  genuinely fails to build without it.
- Fixing unrelated pre-existing bugs you happen to notice while porting. Note them separately;
  don't fix them inline.
- Any change to existing logic, unless explicitly instructed for this migration task.

If you're unsure which list something belongs on, it belongs on the second one until a human says
otherwise.

---

## 2. Behavioral fidelity

- Code that is commented out, disabled, or guarded off in the source being ported **stays that
  way** unless the migration task explicitly says to change it.
- Default values for parameters/constants in code are not touched unless the task is specifically
  about that value.
- Hardware-facing identifiers — CAN IDs and filter masks, register/pin numbers, device/sysfs paths,
  timing thresholds tied to physical behavior — are never modified as part of a migration unless
  the task explicitly names that value.
- When the ported file's logic differs from the legacy file's logic in any way beyond the
  transport mechanism, that difference must be deliberate and explainable in one sentence, or it
  must be reverted before the drop goes out (e.g. an implicit `int` truncation in the original
  getting "fixed" with an added `static_cast<float>` — it compiles cleanly and looks like a harmless
  type correction, but it silently changes the computed result).

---

## 3. Config files (YAML, params)

- Every topic needs an explicit QoS profile reasoned from the AIS definition it replaces — pull
  the original `queueSize` (and reliability/durability intent) from the relevant `interfaces_*.rb`
  file, not a default guess. Depth 1 is almost never correct for a topic that can burst.
- Every unclear value gets a one-line comment citing where it came from (which AIS config file,
  which line, or which requirement/ticket).
- Never regenerate a config file in a way that drops existing comments.

---

## 4. Documentation per drop

Every drop includes a change list, not just a diff: file, what changed, why, in/out of migration
scope, and status.

---

## 5. When uncertain, stop — don't guess either direction

Surface it and wait rather than silently deciding, whenever you hit:
- commented-out or dead code with an ambiguous or missing reason,
- a constant/default/identifier that looks suspicious but isn't named in the task,
- a case where "finishing" the port means writing logic that didn't exist in the original,
- a new dependency, file, or library that isn't obviously forced by the port itself.

---

## 6. Definition of done (self-check before submitting a drop)

- [ ] Diffed against the immediately prior working version — every changed line can be explained
      in one sentence; anything that can't, reverted.
- [ ] No default values, hardware identifiers, or disabled code paths changed without an explicit
      instruction naming them.
- [ ] All existing comments preserved in every touched file, generated or hand-written.
- [ ] Every QoS/queue-depth value traces to a cited AIS source.
- [ ] Build verified clean on every build system this app uses.
- [ ] Any bridge/consumer of this app's output checked and updated if needed.
- [ ] Clean shutdown (SIGTERM → cleanup → exit) verified, not just process start.
- [ ] New files/dependencies, if any, each have a one-sentence "why couldn't the port happen
      without this" justification.
- [ ] Change list delivered alongside the diff.
- [ ] No open questions left unflagged — anything ambiguous is called out, not resolved by guess.
