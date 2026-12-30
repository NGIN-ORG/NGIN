# Woodland butterflies

Pause near the flowers on either side of the first crystal and zoom in with
the wheel. Look for an amber, pale yellow or blue pair of wings. The same
insects visit patches of flowers outside the authored trail. Use **P** to
freeze their pose or **G** to stop the wind while they keep flying.

Each butterfly uses [an original 46-triangle mesh](../../../Packages/NGIN.Renderer.Woodland/include/NGIN/Renderer/Woodland/Butterfly.hpp).
The thorax, abdomen, antennae and both pairs of wings move together. Each
wing turns about its own shoulder. A fan of facets gives the two wings
different outlines and the shader follows those facets to draw veins,
dark margins and light spots. The markings fade as they approach a pixel.

The [flight equations](../../../Packages/NGIN.Renderer.Woodland/shaders/Butterfly.hlsli) take a position in the
rest pose, a stable per-insect seed and the scene clock. The camera route,
gameplay and live editor therefore agree at the same time. Flight combines
banked turns over the flowers with faster glides. The forewings rise and
cup inward, the hindwings follow, and the body lifts on the longer
downstroke. The wings beat about 10–12 times a second between glides.

The animation draws on [free-flight measurements of wing timing](https://pmc.ncbi.nlm.nih.gov/articles/PMC8385355/),
[measurements of butterfly lift and thrust](https://pmc.ncbi.nlm.nih.gov/articles/PMC7879755/),
[recorded wingbeat rates](https://pmc.ncbi.nlm.nih.gov/articles/PMC9959374/)
and [radar observations of flight paths](https://pmc.ncbi.nlm.nih.gov/articles/PMC1599857/).
The shapes, markings, paths and species mixes are artistic choices.

The detail stream places the insects once per page. A brush exclusion
removes the affected sites. Cell bounds include the full flight envelope.
The indexed and mesh paths, temporal vectors and live shadows evaluate
the same pose. The still-air mode caches shadows, so moving butterflies
receive shadows and omit their own in that mode.
