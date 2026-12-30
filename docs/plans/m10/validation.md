# M10 validation and performance proposal

**Proposed targets for review.** The [existing Embers tests](evidence.md)
measured counts and hashes. The interaction study tests workflow. Neither
predicts GPU cost. Freeze these workloads and proposed thresholds before
timing a native implementation. Record any subsequent changes and why.

## Protect the game first

The [roadmap gates](../ngin-engine-forest.md#quality-and-performance-gates)
still apply to the **whole player** on the reference profile. Native
2560 × 1440 at 60 Hz, p95 frame time ≤ 16.67 ms, p99 ≤ 20 ms, CPU p95
≤ 8 ms, GPU p95 ≤ 14.5 ms. Explain every interval over 33.3 ms. Keep tracked
device allocations below the smaller of 6 GiB and 80% of usable budget on
the 8 GiB GPU. Target ≤ 6 GiB player working set on the 16 GiB system.

Proposed **incremental** allocations within those limits for one camera,
one active effect workload and its required composition passes follow.
Use a matched scene with all cosmetic effects off as the control.

| Workload at native 1440p | Pooled slots | CPU p95 | GPU p95 | Additional device high water | CPU working memory |
| --- | ---: | ---: | ---: | ---: | ---: |
| Disabled build | 0 | No effects jobs | No effects passes | 0 | No effects pools |
| Scalable CPU simulation and simple sprites | 4,096 | 0.40 ms | 0.70 ms | 16 MiB | 8 MiB |
| Balanced weather, dust and spray combined | 65,536 | 0.50 ms | 1.50 ms | 96 MiB | 24 MiB |
| Ultra stress scene with ribbons, meshes and mist | 262,144 | 0.80 ms | 3.00 ms | 256 MiB | 48 MiB |

These are initial engineering ceilings. They reserve roughly a tenth of
the Balanced GPU budget for effects. If the scene already uses 14 ms,
a 1.5 ms effect still fails the whole-frame test. Count textures added by
the effect, sorting, upload, depth copies, asynchronous queues, temporary
targets and in-flight frames. Show retained pool size, transient peak and
resident assets separately. Report peak live count, requested births/s,
visible count and projected coverage alongside capacity. Do not equate
reserved slots with throughput.

**Working arithmetic.** 65,536 slots × 64 bytes × two state buffers is
8 MiB. Two 8-byte key/index arrays add 1 MiB. A full-size RGBA16F
accumulator and R8 revealage target cost 31.64 MiB per pair before
alignment. At half width and half height they cost 7.91 MiB. A full-size
32-bit depth copy adds 14.06 MiB. Check blendability, precision and
lifetime overlap on-device. Doubling a view or retaining attachments
across frames can exhaust the allowance before adding an atlas.
A million-slot run is a scaling experiment. Even two 64-byte state buffers
at 1,048,576 slots take 128 MiB before visibility or drawing.

### Editor responsiveness

- Resident value edits and short seeks should reach a visible result
  within 100 ms p95. Measure input to displayed revision, including
  validation, scheduling, simulation and presentation. Measure opening,
  cold cook, GPU compilation and disk save separately.
- For a ten-second, 60 Hz CPU clip, try checkpoints every 30 ticks with
  a 32 MiB per-preview limit and 64 MiB total. A 65,536-slot dense state
  at 64 bytes already costs 4 MiB per snapshot. This budget cannot retain
  twenty full snapshots. Compare sparse live records, wider intervals and
  replay from zero. Report worst seek, evictions and cancelled work.
- Keep the last valid image during a long compile with its revision and a
  cancel action. Time a ten-second backwards seek separately. Reject a
  stale frame presented as current even if latency looks better.

## Fixtures to build after review

| Route | Fixed comparison | Failure to expose |
| --- | --- | --- |
| Embers and a 2D spark | Retain v1 goldens. Run the new CPU reference without a device and then with only a 2D consumer. Scrub 0 → 240 → 60 → 240. | An editor-only dependency, changed v1 semantics or a rewind that reuses the wrong random stream. |
| Rowan Mere seeds | Follow the same gust through the crossing twice. Pan, cut, turn back, cross a streaming boundary and open a second view. | Density popping, a hidden emitter that loses time, simulation advanced per view, clipping at maximum wind. |
| Footstep and impact dust | Replay the same 600 World ticks with effects removed, CPU, GPU and reduced rate. Include two impacts at the same tick, an owner destroyed and re-created and a hitch. | Reordered events, a lost or repeated footstep, cosmetic state affecting gameplay, recycled identity. |
| Spillway | Film water against dark rock, bright sky and a moving foreground pole. Look through the mist at grazing angles. Compare full and quarter pixel count. | Depth halos, intersection seams, soft edges on thin foreground detail and sudden loss at camera cuts. |
| After Hours weld | Orbit hot sparks and cool smoke crossing a glass pane. Switch off bloom, then enable it. Include a moving occluder, a thin plate and a second light rig. | Wrong depth order, missed contacts, smoke glowing additively, temporal trails and exposure pumping. |
| Controlled industrial burst | Compare flipbook, mesh fragments, ribbon trails, density injection and a short baked volume in the same footprint and camera orbit. Try an obstacle moving through the plume. | Paying for a live solver without useful interaction, flat cards at side angles, missing bricks or a discontinuity on seek. |
| Synthetic scaling | Sweep 1k, 4k, 16k, 64k, 256k and 1,024k requested live particles. Compare one emitter with 256 at equal totals. Repeat sparse dots, one screen of accumulated area and eight screens of overlap. | Confusing submission overhead, simulated count, sort cost and blended pixel cost. Limit allocation before each trial. |

The synthetic sweep uses multiples of 1,024. Record actual coverage, drop
counts and the reason a run stopped. Test each real scene at its intended
size even if a higher stress point fails. Keep the approved scene assets
and distribution rights recorded with the captures.

## What must agree

1. **Gameplay.** Extend the [replay control](../../../Examples/Engine.Replay/README.md)
   with an ordered authoritative event log and canonical gameplay state
   each tick. Require identical events and state with no effect package
   linked, linked but disabled, CPU, compute, one or two cameras and
   reduced quality. Exclude presentation IDs and floating-point padding.
   Print the first differing tick, field, producer and sequence.
2. **CPU correctness.** Pin the compiler, platform, program, fields and
   event tape. Repeat and restore at every checkpoint boundary. Verify
   exact requested ordinals, admission, retirement, drops and state digest
   for the deterministic subset. Check zero rate, zero or invalid lifetime,
   maximum capacity, full retirement and spawn on one tick, queue overflow
   and near-limit counters. Reject malformed or cyclic inputs before use.
3. **GPU parity.** For the shared integer schedule, require the same
   birth keys, lifetime ticks and overflow decisions. For collision-free
   constant acceleration, compare position to the analytic solution after
   one second, initially within 1 cm in a local coordinate frame. For
   approximate turbulence compare density grids, bounds and speed
   percentiles over 32 fixed seeds. Start with ≤ 5% relative difference
   in aggregate median and p95 speed for nonzero references, and ≤ 0.05
   total variation distance on normalized occupancy. Report outliers per
   seed. Document intentional solver differences separately. No promise
   of bitwise floating-point parity across devices.
4. **Image and motion.** Save linear HDR, displayed image, depth, effect
   coverage, motion, history validity and timings. Use locked exposure and
   fixed camera paths first. Compare small crops to per-pixel sorted
   fragments with temporal filtering and bloom off. For separated layers
   require premultiplied composition within two 8-bit display levels at
   99% of non-edge pixels under a fixed display transform. Examine edges
   separately. Compare approximation errors and review actual motion.
   Cut to a clean background and remove all emitters. Require zero valid
   history from retired IDs on the first frame. With glow and adaptation
   disabled, compare the cleared frame against the clean control.
   Reject visible streaks, pulse, halos or sorting inversions even if a
   mean error passes. Repeat with the shipping post-processing settings.
5. **Editor independence.** Freeze the host after generic SDK changes.
   Build the second tool outside the checkout. Compare local, headless
   and paired agent command results against the same source. Test two
   targets, stale revisions, draft expiry, disk conflict, missing codec,
   a cancelled cook, provider mismatch and recovery. Remove each UI and
   repeat offline cooking and player launch.
6. **Resource safety.** Check single and aliased queues, feature absence,
   disabled graphics, device loss, budget reduction, repeated open/close,
   resize, teardown during a job, streaming eviction and a 30-minute
   traversal. No unbounded growth or validation errors. Count dropped
   events, births, skipped ticks and unavailable outputs explicitly.

## Measurement protocol

Freeze the revision, build flags, staged artifact digests, device, memory,
driver, API, display settings, camera, fixed event tape, quality and seed.
Separate cold initialization and pipeline creation from resident use.
Collect five warm 10,000-frame traversals with effects on and five off,
alternating which runs first per pair. Repeat a 90-second review route and
a 30-minute reduced-budget soak on the final candidate. Run Windows D3D12
and Vulkan diagnostics separately from Release timings.

Report per-run p50, p95, p99, worst frame, intervals above 33.3 ms, CPU
submission cost, GPU timestamp intervals per pass and end-to-end, peak
bytes and missed births. For paired deltas align by camera and tick.
Use the distribution of matched differences and publish both underlying
runs. Never add overlapping pass times or subtract unrelated percentiles.
Mark missing timestamp data as unavailable. Record background load,
clock changes and user activity. Shared-PC results are exploratory.
Confirm on an idle machine before adopting a default or claiming a win.

**Stop rules.** Keep CPU for a workload when compute setup, transfers and
draw preparation erase its benefit. Keep sorted sprites when a more
expensive transparency path fails motion review. Promote an optional
volume path only if its orbit or interaction visibly beats the cheaper
control within its own declared budget. A failure at Ultra cannot change
Balanced defaults silently.
