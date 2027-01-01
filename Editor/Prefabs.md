# Selection prefabs

A prefab is a regular Wicked Engine scene with one placement root. The Content Browser recognizes the suffix `.prefab.wiscene`. Each placement has its own entities and an editor link to its source. The scene stores the expanded instance as ordinary components so a game can render it without loading the source on every frame.

## Save

1. Select one or more entities with transforms. Children are included automatically.
2. Open **Content Browser** and choose **Save selection as prefab**.
3. Choose a file name. For example, entering `Beacon` creates `Beacon.prefab.wiscene`. To replace a file, select its exact name in the save dialog.

The placement pivot is the mean of the selected top-level transform positions. For precise placement, put the objects under a transform at the desired contact point and select that parent. A selected child of a selected ancestor is exported only once.

## Place

Open **Content Browser → Prefabs** to see prefab files from recent files and folders, `Content/prefabs` and `Content/models`. The **All** view still lists ordinary scenes as well. Save an older prefab in its source tab to regenerate its preview.

Drop a `.prefab.wiscene` file from the desktop into the viewport to create a linked instance. Ordinary scene drops keep their existing behavior. Drag a tile onto the viewport or click the tile and then click a surface. The wheel rotates the preview in 15-degree steps. Toggle grid snapping with **G**, contact using the bounding box with **B**, and alignment to the surface normal with **N**. Hold **Shift** to place another copy. Large meshes use a wire box above 12,000 preview triangles. A ray that misses geometry can land on the Y=0 plane. Press **Esc** to cancel. Each placement selects its new root and is one undoable action. Right-click a tile to edit its source in a separate tab. Keep the single root when editing.

## Working with an instance

Select the cube icon in the entity tree or any of its children. The inspector displays the nearest linked root, the source path on hover, connection status and the number of instances of that source in the active scene.

- **Open** edits the source in a separate scene tab or switches to its existing tab. Save the source, then return to the scene containing its instances.
- **Reload** reads the source from disk. The root keeps its scene placement and parent. A matching source node keeps its runtime ID. A missing file, hierarchy conflict or removed override target leaves the existing instance in place.
- **Auto** checks timestamps about once per second in the active scene outside text and gizmo edits. Nested links inherit the outer refresh. Turn Auto off to freeze a placement until manual reload. If a conflict remains after a local edit, use Reload to retry.
- **Unpack** removes the chosen source link and keeps nested links. **Unpack all** detaches its whole subtree. Neither action deletes the source.
- **Apply** writes tracked changes into the linked file after confirmation. Close the source tab first. Scene undo does not roll back file writes. Keep source files under version control.
- **Revert** restores the selected override. With All selected it replaces the whole hierarchy, including added children. Scene undo can restore it.

## Overrides

Choose one property in the dropdown or leave **All overrides** selected. Values are compared with the last resolved source. A changed local value wins on reload. Returning to the baseline removes that override. Root translation, rotation and scale always belong to the placement.

Tracked fields include names, local position and scale per axis, rotation as a quaternion, base and emission colors, common PBR scalars, object colors and drawing distances, light type and parameters, camera lens values, layer masks and volume. Changes to other serialized component data are grouped at component level. The editor also tracks added and removed children, parenting and component additions and removals. If a property changes on both sides, automatic refresh stops. Use **Reload** to retain the local value or **Revert** to take the source value. Resolve missing targets before reloading.

## Source editing and instance tools

Open a source in its own tab. Use the editing trail to return to an outer prefab. Save explicitly or enable idle autosave. Discard closes the edit session without writing pending changes. A saved change is already on disk. Expose numeric fields on a source node to make them editable from the instance inspector.

The instance tools menu can select matching roots, replace a selection, relink a source, reveal its folder or list dependencies. A batch replacement has one undo step. Source writes can keep one previous revision beside the asset as a `.bak` file. Restoring it affects every placement that reads that source. Check the revision before restoring, as a later save can replace this backup.

## Prefab library

Click **Prefab library** in the Content Browser or **Library** on a linked instance. The tree groups variants under their immediate base. Nested placements count as references, without adding an inheritance edge. The header shows the chain to the selected asset. Double-click a tree entry to edit it, or use **Open base** for its immediate parent. The editing trail in the inspector returns to previously opened sources.

- Search by asset name, tag, category or component type. Press Enter to save a category or tags. Favorites and labels are local editor settings keyed by path.
- Drag the preview horizontally to orbit, scroll to zoom and right-click to reset. Mesh counts include all LODs. The GPU estimate sums mesh buffers and unique texture data, excluding render targets and driver allocations.
- **Scan folder** recursively indexes a trusted project folder. The initial search includes recent files and folders, built-in models and prefabs, and open tabs. **Refresh** picks up disk changes. **Find references** reports dependent scenes and prefabs, including indirect dependencies, plus open placements. Files outside the scan are not counted.
- Pin a prefab and select a sibling to **Compare**. The pinned values are shown first. **Rebase to pinned** replaces the selected variant's parent while retaining compatible overrides. **Make independent** removes only the source asset's base link. Both commands write to disk after confirmation. Close the source tab first. A cycle or an incompatible patch cancels the write.
- For a missing source, open **Library**, scan the new location and click **Find missing source**. The editor compares stable child keys and favors a matching filename. Confirm the proposed path. For ambiguous results use **Instance tools → Relink source**. Scene undo reverses a relink.

### Reviewing overrides

A blue line marks edited inspector controls. Right-click a marked control or click **Overrides** to review source and local values. Right-click a row for apply and revert actions. **Apply to variant** writes to the immediate source. **Apply to base** writes one inherited property to the variant's direct parent. It refuses a property already overridden by the variant. To promote such a value, edit the variant itself and apply that property to its parent.

**Copy property** or **Copy all** stores an editor-local snapshot. Select the destination instances, open **Overrides** and choose **Paste to selected**. Targets need compatible child keys. A failed batch leaves the scene untouched. A successful batch preserves placement and can be undone in one step.

## Runtime

Load a saved, expanded scene. The runtime does not watch the editor dependency graph. Reload updates the template for future spawns. Finish a background load with Wait before spawning.

```cpp
wi::scene::Prefab prefab;
prefab.LoadAsync("Beacon.prefab.wiscene");
if (prefab.Wait())
{
    auto roots = prefab.InstantiateBatch(scene, {{0, 0, 0}, {3, 0, 0}});
    for (auto root : roots)
        prefab.DestroyInstance(scene, root);
}
```

```lua
local prefab = Prefab()
local scene = Scene()
assert(prefab.Load("Beacon.prefab.wiscene"))
local root = prefab.Instantiate(scene, Vector(0, 0, 0))
assert(prefab.DestroyInstance(scene, root))
```

Compatible static batches share meshes and materials within a batch. Pass `false` as the third C++ argument for independent assets. Destroy roots with the same prefab handle and scene so shared assets can be released after the last instance.

## Nesting and variants

Place several linked assets and save the selection as another prefab. The new wrapper keeps the child links. For a **Variant**, select an existing linked instance, change its properties and click **Variant...**. Use a new filename. The original placement retains its previous source. Place the variant from the Content Browser to use it. Applying edits on a variant instance writes to the variant. Opening the variant file exposes its base link, so applying there targets the base.

Dependencies use relative paths where possible. Move the containing folder together. The editor resolves dependencies from the base upward and rejects cycles and chains beyond 24 files. V1 assets receive keys in hierarchy order on first read. Save them in this editor before reordering or restructuring them. Earlier independent placements do not automatically gain links.

## Scope

This version copies object meshes and their subset materials, including shared assets outside the selected hierarchy. Shared assets stay shared inside one placement. Select the complete skeleton for skinned objects. Arbitrary cross-hierarchy links such as animation targets, script references and constraints are outside this version. Prefab saves, including Apply and variant creation, embed registered resources so that textures imported from a GLB survive a fresh session. Re-export older prefabs with missing image data from the original model. Test with trusted local assets.

## Regression checks

- Select a parent, one of its children and a second root. Confirm that the child occurs once and the two roots retain their relative spacing.
- Place twice in a new tab. Changing the material on one instance should leave the other unchanged.
- Undo the second placement. Check selection and asset counts, then redo and check the mesh references.
- Cancel placement with Esc and switch tabs with a placement pending. Neither action should add anything.
- Verify that ordinary .wiscene files still open normally.
- Import `Content/models/DamagedHelmet.glb` and save its root as a prefab before saving any scene. Restart the editor, place the prefab in an empty scene and check the helmet textures. Repeat after applying a material change and saving a variant.

- Save and reopen a linked scene. Change a property on a source sibling and verify one local override and the instance position survive refresh.
- Apply and revert single overrides, then repeat with all selected. Check Undo and Redo after unpack.
- Save a variant and a nested pair. Change the base, move the folder as a unit, and check each variant keeps its own values.
- Remove an overridden source node. Check that refresh stops and a rejected partial Apply leaves the file unchanged.
- In the library, select a variant and search for its sibling. Verify that the selected row, preview and action target all change together. A search with no matches should clear the preview and disable file actions. Repeat by removing the last favorite in the Favorites view.
- Move a linked prefab into a subfolder. Scan the parent directory, confirm the suggested recovery and undo it. Check that the root stays in place throughout.
- Drop a file with a truncated header and a file with an unsupported version. Neither should add anything to the scene.
