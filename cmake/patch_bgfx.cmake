# Applies the engine's local fixes to the fetched bgfx source at configure
# time, before any of it compiles. Each fix is a literal replacement that is
# idempotent: an already-patched tree is left alone, and a tree holding
# neither the original nor the patched text stops the configure, because
# a bgfx update changed the code the fix targets and it must be re-checked.
# Decision 0022 records why the engine carries these and when to drop them.

# Replaces `original` with `patched` in `file`, or confirms it is already
# patched. Each text is matched within one line, so the fix applies to an
# LF and a CRLF checkout alike, and must occur exactly once.
function(engine_patch_bgfx_file file original patched description)
    file(READ "${file}" _content)
    string(FIND "${_content}" "${patched}" _patchedAt)
    string(FIND "${_content}" "${patched}" _patchedLastAt REVERSE)
    if((NOT _patchedAt EQUAL -1) AND (_patchedAt EQUAL _patchedLastAt))
        return()
    endif()
    string(FIND "${_content}" "${original}" _originalAt)
    string(FIND "${_content}" "${original}" _originalLastAt REVERSE)
    if((_originalAt EQUAL -1) OR (NOT _originalAt EQUAL _originalLastAt)
       OR (NOT _patchedAt EQUAL -1))
        message(FATAL_ERROR
            "bgfx patch '${description}' no longer applies to ${file}: the "
            "code it fixes changed. Re-check it against the new bgfx "
            "(docs/decisions/0022-the-engine-patches-bgfx-locally.md).")
    endif()
    string(REPLACE "${original}" "${patched}" _content "${_content}")
    file(WRITE "${file}" "${_content}")
    message(STATUS "bgfx patched: ${description}")
endfunction()

# Patches the bgfx tree under `bgfx_superproject_dir` (the bgfx.cmake
# checkout, whose bgfx/ and bimg/ directories hold bgfx and bimg).
function(engine_patch_bgfx bgfx_superproject_dir)
    # Direct3D 12: the command queue's fence is created at 0 and the first
    # command list signalled 0 too, a value the fence already holds, so that
    # list counted as complete at once and its upload buffers were released
    # before the GPU ran it; the next frame then read freed memory. Starting
    # the count at 1 makes 0 mean "nothing to wait for" only.
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bgfx/src/renderer_d3d12.cpp"
        "m_currentFence   = 0;"
        "m_currentFence   = 1;"
        "Direct3D 12 first command list signals fence 1")
    # The uniform ring grows by inserting a chunk where its write head is.
    # The original wrapped that position modulo the chunk count, so a ring
    # of two chunks put the new one first. That shifted every chunk's place
    # in the ring, and the next frame wrote its uniforms into the chunk the
    # previous frame was still drawing from. Direct3D 12 starts with two
    # chunks and grows on the process's second frame, so that frame drew
    # with the third frame's uniforms. Upstream fixed it in bgfx 8dbdcf4
    # ("ChunkedScratchBufferT: grow the ring where the write head is.");
    # this is that fix, kept until the pin moves past it.
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bgfx/src/renderer.h"
        "const uint32_t chunkIndex = at % bx::max(m_chunks.size(), 1);"
        "const uint32_t chunkIndex = bx::min<uint32_t>(at, uint32_t(m_chunks.size() ) );"
        "scratch ring grows at its write head")
    # bimg's bundled dav1d tests `__has_include_next` in the same `#if` as
    # `defined(__clang__)`. Under cl.exe that operator does not exist, and
    # MSVC 14.52 rejects an undefined function-like macro in `#if` (C7780)
    # where earlier releases only warned. Asking about the include only
    # inside a clang-only group leaves cl.exe nothing it cannot parse.
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bimg/3rdparty/dav1d/include/compat/msvc/stdatomic.h"
        "#if defined(__clang__) && __has_include_next(<stdatomic.h>)"
        "#if defined(__clang__)\n#  if __has_include_next(<stdatomic.h>)\n#    define ENGINE_DAV1D_CLANG_STDATOMIC 1\n#  endif\n#endif\n#if defined(ENGINE_DAV1D_CLANG_STDATOMIC)"
        "bimg dav1d stdatomic.h parses under MSVC 14.52")
    # bgfx::shutdown queues RendererShutdownBegin with the pending frame's
    # resource commands and renders that frame, but the shutdown flag set
    # before submit makes it skip submit. On Metal, creating a texture with
    # data opens a blit encoder that only submit ends, so a process that
    # shuts down before its first frame released that encoder open, and
    # Metal aborted the process ("Command encoder released without
    # endEncoding", engine_integration_texture_system_bootstrap). Rendering
    # the pending frame first, while the renderer is still up, submits
    # those commands as any frame would.
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bgfx/src/bgfx.cpp"
        "getCommandBuffer(CommandBuffer::RendererShutdownBegin);"
        "frame(); getCommandBuffer(CommandBuffer::RendererShutdownBegin);"
        "shutdown renders the pending frame before the renderer stops")
    # Direct3D 12 told a pipeline apart by the handle of the frame buffer it
    # draws into. A pipeline depends on that buffer's formats alone, which is
    # what the Vulkan and Metal backends go by. So every view's targets, and
    # every level of a blur chain, had the driver compile the same pipelines
    # again; and a frame buffer made under a destroyed one's handle was given
    # that one's pipelines, whatever its own formats. The formats named here
    # are those the pipeline's description takes a few lines further down.
    # Upstream names them too by now, but the handle as well.
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bgfx/src/renderer_d3d12.cpp"
        "murmur.add(m_fbh.idx);"
        "if (isValid(m_fbh) ) { const FrameBufferD3D12& target = m_frameBuffers[m_fbh.idx]; const bool window = NULL != target.m_swapChain; murmur.add(window ? uint8_t(1) : target.m_num); for (uint8_t ii = 0; !window && ii < target.m_num; ++ii) { murmur.add(m_textures[target.m_texture[ii].idx].m_srvd.Format); } if (window) { murmur.add(target.m_swapChainFormat); } murmur.add(!window && isValid(target.m_depth) ? s_textureFormat[m_textures[target.m_depth.idx].m_textureFormat].m_fmtDsv : DXGI_FORMAT_UNKNOWN); }"
        "Direct3D 12 pipelines are told apart by their targets' formats")
    # Vulkan: a frame that needs more descriptor sets than a pool holds
    # (1,024, one for each draw) goes on with another pool, but a debug
    # build then asserted the result of the attempt that had found the first
    # one full: an error and a call stack in the log of every such frame,
    # with nothing wrong. Upstream asserts the second attempt's since bgfx
    # fd541f05 ("Fixed 3D texture conversion of all slices, and debug
    # asserts."); these two lines are that fix, kept until the pin moves
    # past it.
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bgfx/src/renderer_vk.cpp"
        "const VkResult result = vkAllocateDescriptorSets(m_device, &dsai, &descriptorSet);"
        "VkResult result = vkAllocateDescriptorSets(m_device, &dsai, &descriptorSet); // from this pool"
        "Vulkan descriptor pool result may change")
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bgfx/src/renderer_vk.cpp"
        "VK_CHECK(vkAllocateDescriptorSets(m_device, &dsai, &descriptorSet) );"
        "result = vkAllocateDescriptorSets(m_device, &dsai, &descriptorSet); // from the next pool"
        "Vulkan descriptor pool asserts its last attempt")
    # Vulkan: a view got a timer and a name of its own only where it drew. The
    # time of one that only dispatches went to the view drawn before it, or to
    # none at the start of a frame, and a capture showed several in a row
    # under the first one's name. Direct3D and OpenGL time every view they
    # change to. With these four, so does Vulkan, and a view that dispatches
    # first and then draws keeps its one timer.
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bgfx/src/renderer_vk.cpp"
        "if (!wasCompute)"
        "if (!wasCompute || viewChanged)"
        "Vulkan names every view that dispatches")
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bgfx/src/renderer_vk.cpp"
        "if (item > 1)"
        "if (viewChanged && item > 1)"
        "Vulkan ends a view's timer at the next view")
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bgfx/src/renderer_vk.cpp"
        "profiler.begin(view);"
        "if (viewChanged) { profiler.begin(view); }"
        "Vulkan starts a view's timer once")
    engine_patch_bgfx_file(
        "${bgfx_superproject_dir}/bgfx/src/renderer_vk.cpp"
        "const RenderCompute& compute = renderItem.compute;"
        "if (viewChanged) { profiler.end(); profiler.begin(view); } const RenderCompute& compute = renderItem.compute;"
        "Vulkan times a view that only dispatches")
endfunction()
