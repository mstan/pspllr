/* SPDX-License-Identifier: GPL-3.0-only */
/* Bounded SDL compute caller. No guest/game boot, window or audio device. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) goto cleanup; } while (0)

int main(int argc, char **argv) {
    SDL_GPUDevice *dev = NULL;
    SDL_GPUComputePipeline *pipeline = NULL;
    SDL_GPUBuffer *input = NULL, *output = NULL;
    SDL_GPUTransferBuffer *upload = NULL, *download = NULL;
    SDL_GPUCommandBuffer *command = NULL;
    SDL_GPUFence *fence = NULL;
    void *code = NULL, *data = NULL, *mapped = NULL;
    size_t code_size = 0, bytes = 0;
    FILE *out = NULL;
    int result = 2;
    if (argc != 4) return 2;
    code = SDL_LoadFile(argv[1], &code_size);
    data = SDL_LoadFile(argv[2], &bytes);
    CHECK(code && data && bytes && bytes <= 33554432u && bytes % 16u == 0);
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(dev);
    SDL_GPUComputePipelineCreateInfo pi = {0};
    pi.code = code; pi.code_size = code_size; pi.entrypoint = "main";
    pi.format = SDL_GPU_SHADERFORMAT_SPIRV;
    pi.num_readonly_storage_buffers = pi.num_readwrite_storage_buffers = 1;
    pi.threadcount_x = 64; pi.threadcount_y = pi.threadcount_z = 1;
    pipeline = SDL_CreateGPUComputePipeline(dev, &pi);
    CHECK(pipeline);
    SDL_GPUBufferCreateInfo bi = {0};
    bi.size = (Uint32)bytes; bi.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
    input = SDL_CreateGPUBuffer(dev, &bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
    output = SDL_CreateGPUBuffer(dev, &bi);
    SDL_GPUTransferBufferCreateInfo ti = {0};
    ti.size = (Uint32)bytes; ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    upload = SDL_CreateGPUTransferBuffer(dev, &ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    download = SDL_CreateGPUTransferBuffer(dev, &ti);
    CHECK(input && output && upload && download);
    mapped = SDL_MapGPUTransferBuffer(dev, upload, false);
    CHECK(mapped);
    SDL_memcpy(mapped, data, bytes);
    SDL_UnmapGPUTransferBuffer(dev, upload);
    mapped = NULL;
    command = SDL_AcquireGPUCommandBuffer(dev);
    CHECK(command);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(command);
    CHECK(copy);
    SDL_GPUTransferBufferLocation up = {0}; up.transfer_buffer = upload;
    SDL_GPUBufferRegion in_region = {0}; in_region.buffer = input; in_region.size = (Uint32)bytes;
    SDL_UploadToGPUBuffer(copy, &up, &in_region, false);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUStorageBufferReadWriteBinding target = {0}; target.buffer = output;
    SDL_GPUComputePass *compute = SDL_BeginGPUComputePass(command, NULL, 0, &target, 1);
    CHECK(compute);
    SDL_BindGPUComputePipeline(compute, pipeline);
    SDL_BindGPUComputeStorageBuffers(compute, 0, &input, 1);
    SDL_DispatchGPUCompute(compute, ((Uint32)bytes / 16u + 63u) / 64u, 1, 1);
    SDL_EndGPUComputePass(compute);
    copy = SDL_BeginGPUCopyPass(command);
    CHECK(copy);
    SDL_GPUBufferRegion out_region = {0}; out_region.buffer = output; out_region.size = (Uint32)bytes;
    SDL_GPUTransferBufferLocation down = {0}; down.transfer_buffer = download;
    SDL_DownloadFromGPUBuffer(copy, &out_region, &down);
    SDL_EndGPUCopyPass(copy);
    fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command);
    command = NULL;
    CHECK(fence && SDL_WaitForGPUFences(dev, true, &fence, 1));
    mapped = SDL_MapGPUTransferBuffer(dev, download, false);
    CHECK(mapped);
    out = fopen(argv[3], "wb");
    CHECK(out);
    size_t written = fwrite(mapped, 1, bytes, out);
    int closed = fclose(out); out = NULL;
    CHECK(written == bytes && closed == 0);
    result = 0;
cleanup:
    if (out) fclose(out);
    if (mapped && download) SDL_UnmapGPUTransferBuffer(dev, download);
    if (command) SDL_CancelGPUCommandBuffer(command);
    if (fence) SDL_ReleaseGPUFence(dev, fence);
    if (pipeline) SDL_ReleaseGPUComputePipeline(dev, pipeline);
    if (input) SDL_ReleaseGPUBuffer(dev, input);
    if (output) SDL_ReleaseGPUBuffer(dev, output);
    if (upload) SDL_ReleaseGPUTransferBuffer(dev, upload);
    if (download) SDL_ReleaseGPUTransferBuffer(dev, download);
    if (dev) SDL_DestroyGPUDevice(dev);
    SDL_free(code); SDL_free(data); SDL_Quit();
    return result;
}
