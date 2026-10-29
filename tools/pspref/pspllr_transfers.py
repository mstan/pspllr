# SPDX-License-Identifier: GPL-3.0-only
"""Upload already matching D3D11 pixels without a temporary staging texture.

Keep content hashing, the existing texture retirement interval, all conversion
fallbacks and the caller's CPU-memory copy and completion behavior.
"""
from xmb_native_leaf import replace_once

POLICY = 'd3d11-raw-pixel-upload-v1'


def apply(files, root):
    from xmb_build import git
    files = dict(files)
    name = 'GPU/Common/FramebufferManagerCommon.cpp'
    text = files[name].decode() if name in files else git(root, 'show', 'HEAD:' + name) + '\n'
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
    files[name] = text.encode()
    return files
