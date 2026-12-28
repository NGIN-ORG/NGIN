# NGIN.Assets

[Cook and read a small asset pack](../../docs/guides/ngin-assets.md) using
the [versioned quad and tree fixtures](../../Examples/Engine.Scene/content/). The host tool
uses NGIN.Base IO and Serialization. The runtime reader links Foundation
and borrows immutable bytes from the caller. It needs no graphics SDK,
file system, source parser or editor.

The [package](NGIN.Assets.nginpkg) exports the `Assets` library and
`CookAssets` generator. The native harness runs the generator and tests
the resulting pack with the same reader a player uses.

The [optional meshlet pass](../../docs/guides/ngin-assets.md#cook-optional-meshlets)
prepares conservative bounds, border-preserving levels and matching local and
indexed draws for a single mesh revision. It leaves the original pack intact.

The [collision pass](../../docs/guides/ngin-assets.md#cook-collision-proxies)
builds query shapes from the same mesh or a custom recipe. The player can
load the revision-checked sidecar, place it and sweep a capsule against
it independently of render detail.
