# Selection prefabs

A prefab is a regular Wicked Engine scene with one placement root. The Content Browser recognizes the suffix `.prefab.wiscene`. Each placement creates an independent copy. Editing the file later leaves prior placements untouched.

## Save

1. Select one or more entities with transforms. Children are included automatically.
2. Open **Content Browser** and choose **Save selection as prefab**.
3. Choose a file name. For example, entering `Beacon` creates `Beacon.prefab.wiscene`. To replace a file, select its exact name in the save dialog.

The placement pivot is the mean of the selected top-level transform positions. For precise placement, put the objects under a transform at the desired contact point and select that parent. A selected child of a selected ancestor is exported only once.

## Place

Open **Content Browser**. Find the file in **All** or its recent folder. Left-click the cube tile, then click a surface in the viewport. A ray that misses geometry can land on the Y=0 plane. Press **Esc** to cancel. Each placement selects its new root and is one undoable action. Right-click a tile to edit its source in a separate tab. Keep the single root when editing.

## Scope

This version copies object meshes and their subset materials, including shared assets outside the selected hierarchy. Shared assets stay shared inside one placement. Select the complete skeleton for skinned objects. Arbitrary cross-hierarchy links such as animation targets, script references and constraints are outside this version. External resource files follow normal scene serialization rules. Test with trusted local assets.

## Regression checks

- Select a parent, one of its children and a second root. Confirm that the child occurs once and the two roots retain their relative spacing.
- Place twice in a new tab. Changing the material on one instance should leave the other unchanged.
- Undo the second placement. Check selection and asset counts, then redo and check the mesh references.
- Cancel placement with Esc and switch tabs with a placement pending. Neither action should add anything.
- Verify that ordinary .wiscene files still open normally.
