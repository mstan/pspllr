#pragma once

namespace pspweb {

class GeGl;
struct TransferRect;

// Reports a CPU-owned framebuffer write through the renderer's scoped
// transfer-coherence path.  This does not change GeGl's object layout.
void after_cpu_framebuffer_write(GeGl &, const TransferRect &);

} // namespace pspweb
