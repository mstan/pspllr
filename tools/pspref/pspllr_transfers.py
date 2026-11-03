# SPDX-License-Identifier: GPL-3.0-only
"""Upload matching D3D11 pixels without intermediate transfer resources.

Full unscaled RGBA frames can update their existing color framebuffer directly.
Other requests retain texture hashing/retirement and conversion/draw fallbacks.
Preserve the caller's CPU-memory copy and completion behavior.
"""
from xmb_native_leaf import replace_once

POLICY = 'd3d11-direct-framebuffer-upload-v2'


def apply_pixel_identity(files, root):
    """Keep converted-pixel cache identity valid for every owned consumer."""
    from xmb_build import git
    files = dict(files)
    name = 'GPU/Common/FramebufferManagerCommon.h'
    text = files[name].decode() if name in files else git(root, 'show', 'HEAD:' + name) + '\n'
    text = replace_once(text,
        '''struct DrawPixelsEntry {
\tDraw::Texture *tex;
\tuint64_t contentsHash;
\tint frameNumber;
};''',
        '''struct DrawPixelsEntry {
\tDraw::Texture *tex;
\tuint64_t contentsHash;
\tint frameNumber;
\tGEBufferFormat sourceFormat;
};''')
    files[name] = text.encode()

    name = 'GPU/Common/FramebufferManagerCommon.cpp'
    text = files[name].decode() if name in files else git(root, 'show', 'HEAD:' + name) + '\n'
    # Equal raw bytes in different GE formats can convert to different colors
    # even when the destination texture format and dimensions are identical.
    text = replace_once(text,
        'if (iter.contentsHash == imageHash && iter.tex->Width() == width && iter.tex->Height() == height && iter.tex->Format() == texFormat) {',
        'if (iter.contentsHash == imageHash && iter.sourceFormat == srcPixelFormat && iter.tex->Width() == width && iter.tex->Height() == height && iter.tex->Format() == texFormat) {')
    text = replace_once(text,
        '\t\titer.contentsHash = imageHash;',
        '\t\titer.contentsHash = imageHash;\n\t\titer.sourceFormat = srcPixelFormat;')
    text = replace_once(text,
        '\tDrawPixelsEntry entry{ tex, imageHash, frameNumber };',
        '\tDrawPixelsEntry entry{ tex, imageHash, frameNumber, srcPixelFormat };')
    files[name] = text.encode()
    return files


def apply(files, root):
    from xmb_build import git
    files = apply_pixel_identity(files, root)
    name = 'GPU/Common/FramebufferManagerCommon.cpp'
    text = files[name].decode()
    text = replace_once(text,
        '\tint frameNumber = draw_->GetFrameCount();',
        '''\t// Matching RGBA bytes can go straight to D3D11 with their real row
\t// pitch. Avoid allocating/mapping/copying a staging texture for each
\t// upload. Other formats/backends retain the conversion callback.
\tconst bool directUpload = PSP_CoreParameter().gpuCore == GPUCORE_DIRECTX11 &&
\t\tsrcPixelFormat == GE_FORMAT_8888 && texFormat == Draw::DataFormat::R8G8B8A8_UNORM &&
\t\twidth > 0 && height > 0 && srcStride >= width;
\tconst Draw::TextureRegionUpdate region{0, 0, width, height, srcPixels, srcStrideInBytes};
\tint frameNumber = draw_->GetFrameCount();''')
    text = replace_once(text,
        '\t\tdraw_->UpdateTextureLevels(iter.tex, &srcPixels, generateTexture, 1);',
        '''\t\tif (directUpload)
\t\t\tdraw_->UpdateTextureRegions(iter.tex, 0, &region, 1);
\t\telse
\t\t\tdraw_->UpdateTextureLevels(iter.tex, &srcPixels, generateTexture, 1);''')
    text = replace_once(text,
        '\tDraw::Texture *tex = draw_->CreateTexture(desc);',
        '''\tif (directUpload) {
\t\tdesc.initData.clear();
\t\tdesc.initDataCallback = {};
\t}
\tDraw::Texture *tex = draw_->CreateTexture(desc);''')
    text = replace_once(text,
        '\t// We don\'t need to count here, already counted by numUploads by the caller.',
        '''\tif (directUpload)
\t\tdraw_->UpdateTextureRegions(tex, 0, &region, 1);
\t// We don't need to count here, already counted by numUploads by the caller.''')
    # A full unscaled RGBA image needs no intermediate texture or raster draw.
    # The backend may refuse without side effects; all other cases keep the
    # original conversion/cache/draw path below.
    text = replace_once(text,
        '\tDraw::Texture *pixelsTex = MakePixelTexture(srcPixels, srcPixelFormat, srcStride, width, height);',
        '''\tif (useBufferedRendering_ && vfb && vfb->fbo && channel == RASTER_COLOR &&
\t\tsrcPixelFormat == GE_FORMAT_8888 && vfb->fb_format == GE_FORMAT_8888 &&
\t\tdstX == 0 && dstY == 0 && width > 0 && height > 0 &&
\t\twidth == vfb->bufferWidth && height == vfb->bufferHeight &&
\t\tvfb->renderWidth == width && vfb->renderHeight == height &&
\t\tsrcStride >= width && srcStride <= 0x1fffffff) {
\t\tconst Draw::TextureRegionUpdate region{0, 0, width, height, srcPixels, srcStride * 4};
\t\tif (draw_->UpdateFramebuffer(vfb->fbo, Draw::DataFormat::R8G8B8A8_UNORM, region)) {
\t\t\tgpuStats.perFrame.numUploads++;
\t\t\tdraw_->Invalidate(InvalidationFlags::CACHED_RENDER_STATE);
\t\t\tgstate_c.Dirty(DIRTY_ALL_RENDER_STATE);
\t\t\treturn;
\t\t}
\t}
\tDraw::Texture *pixelsTex = MakePixelTexture(srcPixels, srcPixelFormat, srcStride, width, height);''')
    files[name] = text.encode()

    name = 'Common/GPU/thin3d.h'
    text = files[name].decode() if name in files else git(root, 'show', 'HEAD:' + name) + '\n'
    text = replace_once(text,
        '\tvirtual void UpdateTextureRegions(Texture *texture, int level, const TextureRegionUpdate *regions, int numRegions) = 0;',
        '''\tvirtual void UpdateTextureRegions(Texture *texture, int level, const TextureRegionUpdate *regions, int numRegions) = 0;

\t// Ordered CPU upload into an existing color framebuffer. Source bytes may
\t// be reused on return. Unsupported requests return false without effects,
\t// allowing the caller to use its universal texture/conversion/draw path.
\tvirtual bool UpdateFramebuffer(Framebuffer *framebuffer, DataFormat format, const TextureRegionUpdate &region) {
\t\treturn false;
\t}''')
    files[name] = text.encode()

    name = 'Common/GPU/D3D11/thin3d_d3d11.cpp'
    text = files[name].decode() if name in files else git(root, 'show', 'HEAD:' + name) + '\n'
    text = replace_once(text,
        '\tvoid UpdateTextureRegions(Texture *texture, int level, const TextureRegionUpdate *regions, int numRegions) override;',
        '''\tvoid UpdateTextureRegions(Texture *texture, int level, const TextureRegionUpdate *regions, int numRegions) override;
\tbool UpdateFramebuffer(Framebuffer *framebuffer, DataFormat format, const TextureRegionUpdate &region) override;''')
    text = replace_once(text,
        'void D3D11DrawContext::UpdateTextureRegions(Texture *texture, int level, const TextureRegionUpdate *regions, int numRegions) {',
        '''bool D3D11DrawContext::UpdateFramebuffer(Framebuffer *framebuffer, DataFormat format, const TextureRegionUpdate &region) {
\tif (!framebuffer || !region.data || format != DataFormat::R8G8B8A8_UNORM ||
\t\tregion.x != 0 || region.y != 0 || region.w <= 0 || region.w > 0x1fffffff || region.h <= 0 ||
\t\tregion.byteStride < region.w * 4 || framebuffer->MultiSampleLevel() != 0 ||
\t\tframebuffer->IsSwapchain() || framebuffer->Layers() != 1) {
\t\treturn false;
\t}
\tauto fb = static_cast<D3D11Framebuffer *>(framebuffer);
\tif (!fb->colorTex || fb->colorFormat != DXGI_FORMAT_R8G8B8A8_UNORM ||
\t\tregion.w != fb->Width() || region.h != fb->Height()) {
\t\treturn false;
\t}
\t// CreateFramebuffer owns a DEFAULT, single-layer/single-sample RGBA8
\t// color texture. UpdateSubresource snapshots CPU bytes before returning
\t// and orders its upload with the preceding/following GPU commands.
\tD3D11_BOX box{0, 0, 0, (UINT)region.w, (UINT)region.h, 1};
\tcontext_->UpdateSubresource(fb->colorTex.Get(), 0, &box, region.data, region.byteStride, 0);
\treturn true;
}

void D3D11DrawContext::UpdateTextureRegions(Texture *texture, int level, const TextureRegionUpdate *regions, int numRegions) {''')
    files[name] = text.encode()
    return files
