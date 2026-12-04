# CHIRP
Character Intermediate Representation Pipeline for GX/Flipper.

### Blender model import and export

Configure with `-DCHIRP_BUILD_BLENDER=ON` and build the `chirp-blender` target with CMake 3.26 or later and CPython development headers for 3.11 or later. Install `blender/chirp_io.zip` from disk in Blender 4.2 or later on the build platform.

Use **File → Import → CHIRM Model** to load a model into its own collection. For `$/` texture and material references, browse to the project directory and click **Use Current Folder as Project Root**, then navigate to the model and import it. You can also type the root. An empty root uses the model’s directory, and a `//` root is relative to the saved Blender file. **File → Export → CHIRM Model** writes the imported collection, or the selected meshes for a new model. Game extensions can register model material providers with `register_provider`. The base reads and writes CHIRM through Blender's Python API and the native CHIRM parser.

A provider can build shader nodes with the extension's `MaterialRenderer` and `TextureStage` API. Pass an ordered list of stages to `renderer.material(name, stages)`. A stage carries an image, UV layer, per-axis wrap modes, magnification filter and optional `transform(tree, uv_socket)` callback. The callback returns the shader socket to sample before wrapping. Subclasses can override `coordinates`, `sample` or `combine` for game-specific rendering.

For alternate sets, the provider returned by `open` exposes ordered `set_names` and implements `material_for_set(binding, index)`. Blender keeps each set's material datablocks in the model collection. Use **Collection Properties → CHIRM Material Sets** to switch the whole model while keeping its face assignments and export bindings.

The game tool converts native assets to and from CHIRP. Its Blender plugin resolves game-specific bindings, material sets and animation and passes CHIRM state to the base renderer. The base extension reads and writes CHIRM.

The Shader Editor exposes **GX TEV Stage** and **GX Pixel Output**. Select a TEV stage and open **Sidebar → Node** to edit its color and alpha combiners independently. **File → Export → CHIRM GX Material** writes the active slot's material definition. For a setup shared between several game bindings, exporting over that setup updates every binding that references it.

The renderer implements direct TEV stages, register routing, texture and raster swaps, konst selection, color and alpha comparisons, static texture matrices, alpha tests, culling, source-alpha and additive blending. For RGB channels with an active light mask, the GX Raster Lighting group uses Blender’s diffuse BSDF and Shader to RGB to feed accumulated scene lighting into TEV in EEVEE and Material Preview. It adds the CHIRM ambient color and multiplies by the material or vertex color. Raster alpha stays independent. Cycles uses the material or vertex color for these channels. Game tools can override the raster input. The preview uses Blender’s participating lights for any nonzero GX light mask. Individual GX light slots and attenuation functions are game runtime state. Fog, indirect texture stages and framebuffer-dependent logic operations are outside the current preview.
