# Private GE renderer object builder

`build_renderer.py` creates one object from the frozen donor `ge_gl.cpp` after
an exact, private source transformation. Ordinary GE block transfers retain
the donor `GeGl::after_transfer` body byte-for-byte. The derived object also
exports the bounded bridge declared in `renderer_bridge.hpp`:

```cpp
namespace pspweb {
class GeGl;
struct TransferRect;
void after_cpu_framebuffer_write(GeGl &, const TransferRect &);
}
```

The bridge uses a scoped thread-local flag and the same ownership path only for
CPU-owned framebuffer writes. That path queues every clipped destination span
on each alive overlapping surface, including rows with no previous GPU
ownership, before retiring covered rows. Ordinary GE copies keep the donor's
narrower upload behavior. Bytes outside the actual transfer rectangle are
never queued, and the bridge does not change `GeGl`'s object layout.

The donor checkout and its header are never modified. The builder verifies the
frozen source and header hashes, the bridge header hash, donor and framework
pins, both MIT license notices, and all source hashes again after compilation.
It compiles only the derived `ge_gl.cpp` translation unit with the frozen
headers plus the private bridge include directory. Its receipt is
`native-ge-renderer-build.v2` and covers build integrity only; it is not a game
link, renderer qualification, or hardware result.

Run from PowerShell with native Python. Use a fresh output directory each time;
the builder refuses to overwrite an existing output or receipt:

```powershell
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' `
  .\tools\native_renderer\build_renderer.py `
  --output-dir F:\Projects\psprecomp\research\native-renderer-20261020\worker-public-build-v2-01
```

The emitted receipt has this launcher-facing shape (paths and hashes are filled
by the builder):

```json
{
  "schema": "native-ge-renderer-build.v2",
  "original_sources": {
    "ge_gl_cpp": {"path": "...", "sha256": "..."},
    "ge_gl_header": {"path": "...", "sha256": "..."}
  },
  "builder": {"path": "...", "sha256": "..."},
  "api_header": {"path": "...", "sha256": "..."},
  "derived_source": {"path": "...", "sha256": "..."},
  "object": {"role": "ge_gl", "path": "...", "sha256": "..."},
  "donor_commit": "37826ab881d9a593efb842fe47adfae2e9118b5d",
  "framework_commit": "6304660d9986719ed97b3b631d8e159e0716f6f2",
  "compile_command": ["/usr/bin/g++", "...", "-c", "...", "-o", "..."]
}
```

The source transformation is deliberately bounded to transfer coherence. It
does not modify donor files, add a class member, link a game, or claim that a
subsequent replay is qualified.
