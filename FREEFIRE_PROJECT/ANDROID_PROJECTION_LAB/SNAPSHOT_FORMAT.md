# Snapshot format — schema 1

The Android app is a real WindowManager overlay foreground service. It loads a JSON replay/capture snapshot and performs world-to-screen projection in the overlay renderer.

This is an offline/replay input contract. The app does not acquire memory from another process. Record the source, capture timestamp, build identity, and coordinate provenance separately for every snapshot.

## Required fields

- schema: integer 1.
- view: 16 finite floats; Unity Matrix4x4 raw column-major storage.
- projection: 16 finite floats; same storage convention.
- viewport: [x, y, width, height], normalized viewport rectangle with bottom-left origin.
- display: [width, height] in pixels, matching the capture orientation.
- entities: up to 128 controlled test entities. Each item contains label, state, color (hex), and corners.
- corners: exactly eight world-space XYZ points defining the eight corners of the entity's 3D bounds.

## Projection convention

For every corner:
1. viewPosition = View × [x,y,z,1]
2. clipPosition = Projection × viewPosition
3. ndc = clip.xy / clip.w
4. u = viewport.x + (ndc.x + 1) / 2 × viewport.width
5. vBottom = viewport.y + (ndc.y + 1) / 2 × viewport.height
6. screen = [u × display.width, (1 - vBottom) × display.height]

The renderer rejects the whole box if any corner is non-finite or has clip.w <= 0. It projects all eight supplied 3D corners and takes their screen-space min/max. It does not invent a body-height or width ratio.

## Evidence boundaries

A successful draw proves that the overlay consumed the supplied snapshot and applied this matrix convention. It does not prove that the matrices came from the intended runtime camera, that they are fresh/coherent, or that the supplied 3D bounds correspond to actual entity geometry. Those remain separate source-validation tasks.
