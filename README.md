# CHIRP
Character Intermediate Representation Pipeline for GX/Flipper.

### Blender model import and export

Configure with `-DCHIRP_BUILD_BLENDER=ON` and build the `chirp-blender` target with CMake 3.26 or later and CPython development headers for 3.11 or later. Install `blender/chirp_io.zip` from disk in Blender 4.2 or later on the build platform.

Use **File → Import → CHIRM Model** to load a model into its own collection. The project root resolves `$/` texture and material references. **File → Export → CHIRM Model** writes the imported collection, or the selected meshes for a new model. Game extensions can register model material providers with `register_provider`. The base reads and writes CHIRM through Blender's Python API and the native CHIRM parser.
