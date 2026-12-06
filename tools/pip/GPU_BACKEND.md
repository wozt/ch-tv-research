# GLES2 I420 Backend

`renderer_egl.c` presents application-owned I420 through three GLES2
`GL_LUMINANCE` textures and a fragment shader. The shader receives a YUV-to-RGB
matrix and offset selected by BT.601 or BT.709 and full or limited range.

Texture storage is allocated with `glTexImage2D(..., NULL)` only at renderer
creation or after a source-size change. Each submitted frame uses
`glTexSubImage2D`. Uniform locations are found once when the program is linked;
the colour uniforms are updated only when matrix or range changes. Padded input
planes are copied into reusable, growing staging buffers, rather than a new
temporary allocation per frame.

The renderer clears black and sets a centred viewport that preserves source
aspect ratio. It therefore reports application-side timings, not panel timing:

- `read`: file read or synthetic fill;
- `upload`: CPU wall time around pitch handling and texture upload;
- `render`: CPU wall time around the GLES draw calls;
- `swap`: CPU wall time in `eglSwapBuffers`.

These are submission costs. EGL may queue work and the panel can refresh at a
different cadence; none of these measurements proves displayed-frame rate.

`CLOCK_MONOTONIC` drives pacing and FPS reporting. Deadline overruns increment
the late-frame count and resynchronise the next deadline, preventing cumulative
sleep drift. A raw I420 input ends normally only between complete frames;
partial frames are a format error and I/O errors remain distinct.

For transport validation, `--raw-i420 -` consumes standard input into the
same one-frame buffer. The reader has no unbounded queue: an incomplete frame
at EOF is rejected and looping a stream is prohibited. An external producer
can therefore send raw I420 without retaining a full sequence on the TV.
`--gpu-finish` adds `glFinish` after each draw solely to diagnose queued GPU
work; it intentionally trades throughput for a completion boundary.
