# M9.10.0 · Can someone else build the editor?

**Historical design review at M9.10.0.** Implementation has reached
[M9.10.9](../../journal/m910.md). See the [public SDK guide](../../guides/ngin-editor-extensions.md)
and [Windows evidence and open checks](../measurements/m910-review.md).

At M9.9 a linked command could appear in the palette and MCP, and a
project could supply a trusted scene preview. An independent workspace
still required changes to the editor. This study set the acceptance tests.

**Proposed acceptance rule** — freeze the editor binary. Install a material
editor, a particle editor and a replacement terrain tool from outside the
repository. Remove them again. If a team needs a private header, a new menu
branch or a patch to the MCP adapter, the SDK has failed.

## Review in five minutes

1. Read the [journal](../../journal/m9100.md) for the Rowan Mere example
   and the two hidden dependencies we found.
2. Review [who owns each operation](architecture.md#ownership) and
   [what an extension author writes](architecture.md#what-an-extension-author-writes).
3. Walk through [the replacement tests](third-party.md). Start with a
   compact material inspector replacing a graph editor. Then consider a
   particle tool that needs its own file type, clock and runtime.
4. For the evidence, see the [source audit](current-editor.md),
   [comparison of five editors](research.md) and
   [package deployment trace](delivery.md#a-discrepancy-to-resolve).

## Decisions proposed for review

| Decision | Recommendation | Cost or limitation |
| --- | --- | --- |
| What must be replaceable? | Any specialized workspace, including future first-party tools. Publish services for commands, documents, panels, canvases, inspectors, menus, viewport tools and previews. | The host must give external tools enough freedom to draw their own UI and still handle focus, docking and accessibility. |
| Who owns a file? | A domain provider owns the meaning of the data. The host manages transactions and disk safety. Multiple vendors can edit the same document. | Requires stable type IDs, revisioned data contracts and migration tests. A missing provider can prevent edits. |
| How can authors ship? | Allow static composition and explicitly trusted native plugins using a small versioned C boundary with C++ wrappers. Require a matching SDK build initially. | Rebuild extensions on SDK changes and restart to change the set. Native code shares the process. |
| What does an agent get? | Discover and invoke granted semantic commands from the same registry. Use the same preview, conflict and undo rules as the UI. | Native trust and remote grants need separate controls. Presentation-only operations require a capable host. |
| Can a plugin invent new behavior? | Supply independent document, cook, preview and runtime capabilities where needed. Keep the player free of authoring code. | A new shader model or simulation needs a compatible runtime. No promise that existing players understand arbitrary assets. |

## Proposed sequence after review

Each row adds a testable capability. Keep prior controls running. Design
for external consumers from the first row and test headlessly at each step.

| Stage | Work | Evidence required to continue |
| --- | --- | --- |
| M9.10.1 | Ownership, SDK query, registration, startup, shutdown and product delivery | Stage a bounds command outside the checkout. Compare static and native results. Reject incompatible builds, duplicate IDs, cycles and unapproved code. Exercise actual named package staging separately and resolve the [binding gap](delivery.md) before advertising it. |
| M9.10.2 | Commands, nested menus, toolbars, contexts, shortcuts and palette | Bind one action in several places. Check right-click target, double-click, hover help, conflict reporting and stale actions after teardown. No extra action enum. |
| M9.10.3 | Dynamic panels, central tabs, detachable windows and layout persistence | Open more than seven panel instances. Float, move between monitors, restore a legacy layout, remove a provider and recover its placeholder. |
| M9.10.4 | Custom inspectors, properties, asset browser and editor selection | Two independently supplied views open the same mesh recipe using existing history. Edit roughness, reset it and demonstrate a custom canvas. |
| M9.10.5 | Viewport tools, gizmos, overlays, picking and preview services | Run a scene and an offscreen asset preview together. Test viewport capture, dismissal during a drag, stale picks, unavailable GPU and device recovery. |
| M9.10.6 | Custom document providers, transactions, undo, save, recovery and headless cook | Move recipe semantics behind the public contract. Check independent histories, two views, external disk edits, missing codecs, invalid nodes and failed saves. |
| M9.10.7 | Automatic MCP exposure, capability discovery and authorization | Two clients and a human share one draft safely. Exercise a large paged catalog, revoked grants, disconnect, retries, human undo and a new preview family with unchanged adapters. |
| M9.10.8 | Extract Landscape into an optional UI extension | Remove it completely. Install another spline tool. Repeat the blocked and valid bends in Rowan Mere with unchanged editor, world services, preview and player. |
| M9.10.9 | Independent SDK proof | In a clean workspace, build a small particle editor, its headless data provider and a second view. Verify a separate packaged consumer and the [three replacement tests](third-party.md). Record every private dependency as a failure. |

The period through M9.10.9 would establish the extension model. Production
shader authoring, full particle simulation, arbitrary scene components,
a stable cross-compiler ABI, live native reload and an untrusted code
sandbox need separate decisions. The existing [authoring plan](../ngin-authoring.md)
retains the larger creative goals.

## Evidence to collect during implementation

- **Correctness** — save command transcripts, schema versions, input and
  output identities, recovery outcomes and file comparisons. Verify a
  denied call leaves bytes, dirty state, preview and history unchanged.
- **Independence** — archive extension build inputs, public includes,
  link and stage inventories, host and adapter hashes, selected services
  and before/after screenshots. Test from outside the source tree.
- **Cost** — compare the same Release host with no extensions, idle
  extensions and an active canvas. Record cold and warm startup, memory,
  catalog size, p50 and p95 input-to-paint latency, allocations per frame
  and shutdown time. Use identical views and paired runs on an idle
  Windows desktop. Record background load and variability. Set budgets
  against measurements before making performance claims.

No runtime behavior changed in this review. [Return to the roadmap](../ngin-engine-forest.md#m910-third-party-editor-extensions).
