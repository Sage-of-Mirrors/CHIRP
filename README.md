# CHIRP
Character Intermediate Representation Pipeline for GX/Flipper.

CHIRB uses a single byte order for its numeric fields, including vertex attributes, primitive indices, offsets, and counts. The file API defaults to little-endian. Stream overloads use the stream's byte order. To select an order explicitly, pass a `ChirpBinaryIOOptions` with `SetEndianness(athena::Endian::Big)` or `SetEndianness(athena::Endian::Little)` to `Import` or `Export`. The CLI accepts `--endian big|little`. Supply the same byte order when reading the file.

FourCCs are four literal bytes. CTEX stores image and palette buffers verbatim. The consumer or producer converts those buffers when importing or exporting an external image format.
