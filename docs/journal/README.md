# NGIN development journal

A record of questions, experiments and turning points in the engine's
development. The [roadmap](../plans/ngin-engine-forest.md) sets direction.
The [measurement records](../plans/measurements/) hold the numbers and
reproduction instructions. These entries explain why we made each change.

| Chapter | Question |
| --- | --- |
| [M0 · Measuring the grove](first-forest.md#m0-measuring-the-grove) | What does a frame cost on a physical GPU? |
| [M1 · One scene, three consumers](first-forest.md#m1-one-scene-three-consumers) | Can a saved scene outlive the editor? |
| [M2 · Programming the frame](first-forest.md#m2-programming-the-frame) | Can a sprite and a 3D mesh share a frame? |
| [M3 · Visibility](first-forest.md#m3-visibility) | When is drawing less work slower? |
| [M4 · A playable forest](first-forest.md#m4-a-playable-forest) | Can the same toolkit ship two different games? |
| [M4.5 · Beyond the trail](first-forest.md#m45-beyond-the-trail) | How does the world look away from the designed path? |
| [M4.6 · Keeping the horizon](first-forest.md#m46-keeping-the-horizon) | How do distant trees keep their shape and light? |
| [M5 · Five pixels](first-forest.md#m5-five-pixels) | Can we reproduce a frame and explain the outliers? |
| [M5.1 · Who owns the next edit?](m51.md) | Can a person and two agents take turns on the same scene without losing work? |
| [M5.1 · Oak and hazel trial](m51-trees/README.md) | Can a tree pass through Blender without losing its wind data? |
| [M6 · The gate at Alder Reach](m6.md) | Can one authored scene survive three ways of playing it? |
| [M7 · Moving light](m7.md) | Can one moving sky light the slope, canopy and river convincingly? |
| [M8 · Beyond the bend](m8.md) | Can we fly down into a stand of trees without seeing their detail change? |
| [M8.5 · Below the canopy](m85.md) | What happens when the viewer walks right up to a leaf? |
| [M8.6 · Open the doors](m86.md) | How much of the light in an arcade, chapel and forest can we recover from a small set of surface samples? |
| [M8.6.3 · The striped floor](m86-stability.md) | Why did the stills pass while the live light flickered? |
| [M8.6.3 · The first two frames](m86-refinements.md) | Can we reduce noise on newly visible surfaces without leaving old light behind? |
| [M8.6.3b · Light in the shadows](m863b.md) | Can the dim atrium keep its colored light without visible flicker? |
| [Before M9 · The shadow edge and the missing tree](pre-m9.md) | What does a sharper shadow cost, and does a saved edit reach the streamed world? |
| [M8.7 · What the editor can see](m87.md) | Can the world, saved document and live diagnostics agree? |
| [M8.8 · Where the sunlight starts](m88.md) | Can a close shadow stay attached as the camera and blocker move? |
| [M8.8.1 · Light through the canopy](m881.md) | Why did nearby trees turn black and why did stationary leaves flicker? |
| [M8.8.2 · Light at a stone edge](m882.md) | Why did the aisle sparkle without lamps, and how much did the chapel settle? |
| [M8.8.3 · Exposure and colour](m883.md) | How do we compare views fairly and keep the meter stable while walking into shade? |
| [M8.9 · After Hours](m89.md) | Can a closed shutter block a work lamp while a wet window reflects a sign behind the camera? |
| [M8.9.1 · The dark side of the bin](m891.md) | How much colour returns to a shaded surface, and does it survive a change of ray tracer? |
| [M8.9.2 · The shadow under the sphere](m892.md) | How can we distinguish a coarse shadow from the grid showing through indirect light? |
| [M8.10 · One lighting choice in four scenes](m810.md) | How can the editor switch GI without uploading the room again? |
| [Sponza experiment · Revisiting the same shadow](m810-hybrid.md) | Does adding probes reduce flicker without lighting the wrong side of an arch? |
| [M8.11 · The light behind a curtain](m811.md) | How much can we share across a wall before the wrong side lights up? |
| [M8.11.4 · Can local detail fix a noisy shadow?](m8114.md) | Compare surface patch sampling with DDGI, GTAO and SSILVB. |
| [M8.11.4a · The wall changed in one step](m8114a.md) | Separate a probe grid jump from seams and patch transitions on close masonry. |
| [M8.11.5 · Looking through a crown](m8115.md) | Follow the same branch through a vertical pass and separate lighting reversals from striped sun shadows. |
| [M9.0 · The bend and the maple](m90.md) | Can an artist redirect a road without losing the tree that made the bend worth keeping? |
| [M9 · A world from a recipe](m9.md) | Follow the same bend from a CPU test through the editor, the cooker and a second landscape. |
| [M9.10.0 · Take away the Landscape tab](m9100.md) | Could an outside team replace the terrain, material or particle editor while keeping the same host and player? |
| [M9.10.1–9 · Who owns the editor?](m910.md) | Measuring a scene, sharing material edits, bending a road and replaying an effect from independent tools. |
| [M10.0 · The sparks that never appeared](m100.md) | A full emitter hid 228 rejected births. A timeline study makes the loss visible and tests two independent documents. |
| [M10.1–10.9 · Following a spark](m10.md) | Can independent tools edit the same effects, and what happens to the game when we turn every effect off? |
| [M10.10–10.11 · The same scene in three places](m1010.md) | Can a new game use the same rendering techniques? Does Play match the player? Does an idle camera improve the light estimate? |
| [Surface GI follow-up · A steady camera](gi-parity.md) | Why did Sponza flicker in the editor? How much does stationary averaging improve it? |
| [After Hours · Glass and shadows](after-hours-optics.md) | Why did the sign grow as we approached the window, and which light was missing its shadow? |

## How to keep the record

Open an entry when work begins. Update it at every meaningful experiment,
including failed attempts and scope changes. Close it in the milestone's
review commit and link it here and from the roadmap. Mark reconstructions
and uncertain provenance. Preserve earlier evidence when an approach changes.

- Give the date, question, previous limitation and a hypothesis that can fail.
  Cite papers, talks or reference implementations beside the decision they
  informed. Distinguish our measurements from claims by others.
- Record the setup, authored inputs, commands, exact build and content
  revisions, machine, driver, quality settings and control. Link raw data or
  its retained location and hash. Record repeats, variability and limitations.
- Capture the real build before and after the change from the same viewpoint.
  Save original screenshots with the milestone or link existing tracked media.
  Caption every figure with what to inspect and what it cannot prove. Retain
  motion evidence for temporal claims. Mark annotations and crops. Check
  redistribution rights and keep private workspaces out of public captures.
- Describe the unexpected result, alternatives rejected, tradeoff accepted,
  tests passed and open problems. End with the next question. For a talk,
  pick a short demonstration that lets the audience see the result directly.
  For a paper, point to the control, method and evidence behind the claim.
