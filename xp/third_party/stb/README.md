# stb image codecs

Unmodified stb_image **v2.30** and stb_image_write **v1.16**, released header
versions pinned to upstream commit `f0569113c93ad095470c54bf34a17b36646bbbb5`:

- https://github.com/nothings/stb/blob/f0569113c93ad095470c54bf34a17b36646bbbb5/stb_image.h
- https://github.com/nothings/stb/blob/f0569113c93ad095470c54bf34a17b36646bbbb5/stb_image_write.h

The original MIT/public-domain dual license is preserved in each header.
OnVita's GDI+ glue is in `xp/src/gdiplus/image.c`: memory-only PNG, JPEG, BMP,
GIF (first frame), TGA decoding and callback-based PNG, BMP, JPEG encoding.
